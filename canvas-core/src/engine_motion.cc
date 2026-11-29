#include "canvas_core/canvas_engine.h"
#include "canvas_core/map_camera.h"
#include "canvas_core/native_placement.h"

#include <algorithm>
#include <functional>

namespace holodesk::canvas {
void CanvasEngine::CaptureNativeGeometry(MotionFrame& frame, Mode mode) const {
  frame.native_geometry = native_snapshot_;
  frame.native_projection = native_snapshot_
      ? std::optional(NativeProjectionContext{mode, viewport_, mode == Mode::kMap ? MapScale(viewport_) : 1})
      : std::nullopt;
  if (!native_snapshot_ ||
      (gesture_.kind != GestureKind::kDivider &&
       gesture_.kind != GestureKind::kDockDivider))
    return;
  // Size-edited/intent windows use preferred extents under current constraints.
  // Unedited windows show published app resizes immediately, without rounding
  // through world units. A changed snapshot is never applied evidence.
  auto draft = *native_snapshot_;
  const double zoom = mode == Mode::kMap ? MapScale(viewport_) : 1;
  const auto committed = LayoutPlacements(gesture_.committed_before, viewport_, policy_);
  for (const auto& pane : LayoutPlacements(layout_, viewport_, policy_)) {
    const auto* card = FindCard(layout_, pane.card);
    if (!card || !draft.windows.contains(Top(*card)) || native_refit_.contains(Top(*card))) continue;
    const Id window = Top(*card);
    const auto current = draft.observations.find(window);
    if (current == draft.observations.end()) continue;
    const auto& constraint = current->second;
    Bounds desired = card->bounds;
    if (mode != Mode::kMap) {
      const double title = mode == Mode::kMultitask && policy_.hairline_title_bars
          ? policy_.hairline_strip : MotionTitleHeight(pane.bounds, mode, policy_);
      desired.width = pane.bounds.width / zoom;
      desired.height = (pane.bounds.height - title) / zoom;
    }
    // Only a size edit or an outstanding intent authors a preferred extent.
    // Preserve unedited published numbers exactly: multiplying/dividing a
    // non-dyadic logical_to_world can otherwise change a binary64 endpoint.
    const auto* anchor = WindowCard(gesture_.committed_before, window);
    bool edited = false;
    if (anchor) {
      Bounds previous = anchor->bounds;
      if (gesture_.committed_before.mode != Mode::kMap) {
        const auto placement = std::ranges::find(committed, anchor->id, &Placement::card);
        if (placement != committed.end()) {
          const double title = gesture_.committed_before.mode == Mode::kMultitask && policy_.hairline_title_bars
              ? policy_.hairline_strip : MotionTitleHeight(placement->bounds, gesture_.committed_before.mode, policy_);
          previous.width = placement->bounds.width;
          previous.height = placement->bounds.height - title;
        }
      }
      edited = desired.width != previous.width || desired.height != previous.height;
    }
    if (!edited && !native_geometry_.HasResizeIntent(window)) continue;
    const Bounds body{desired.x, desired.y,
        constraint.geometry.extent.width * constraint.logical_to_world,
        constraint.geometry.extent.height * constraint.logical_to_world};
    const auto preferred = ClampNativeResize(constraint, body, desired);
    if (!preferred) continue;
    auto presentation = constraint;
    presentation.geometry.extent = preferred->requested;
    draft.observations.insert_or_assign(window, presentation);
  }
  // Unchanged geometry (for example a pan) is still genuine applied evidence.
  if (draft.observations != native_snapshot_->observations)
    frame.native_geometry = std::make_shared<const NativeGeometrySnapshot>(std::move(draft));
}
std::optional<CameraMotion> CanvasEngine::camera_motion() const {
  if (!vertical_returning_) return {};
  return CameraMotion{vertical_generation_,vertical_return_start_,kMapCameraReturnMs,.01,
                      {vertical_return_from_,0,0},MotionCurve::kSpring};
}
MotionFrame CanvasEngine::FrameForLayout(const Layout& layout, double now) const {
  auto frame = StaticMotionFrame(layout, viewport_, policy_, now);
  CaptureNativeGeometry(frame, layout.mode);
  if (layout.mode != Mode::kMap || map_page_shapes_.empty()) return frame;
  for (auto& sample : frame.samples) {
    const auto shape = map_page_shapes_.find(sample.window);
    if (shape == map_page_shapes_.end()) continue;
    const auto* card = FindCard(layout, sample.card);
    if (card && card->id == shape->second.card &&
        card->bounds.width == shape->second.slot_width &&
        card->bounds.height == shape->second.slot_height) {
      // A live page keeps the width Focus or Multitask laid it out at and
      // takes its Map slot's shape, so it fills the card. A retained sample
      // keeps its captured shape, fitted uniformly inside the slot.
      const auto& page = shape->second.extent;
      sample.content_extent = policy_.live_map
          ? MapPageExtent(page.width, page.height,
                          MotionContentBounds(sample.bounds, Mode::kMap, policy_))
          : page;
      sample.fit_content = true;
    }
  }
  return frame;
}
MotionFrame CanvasEngine::DestinationFrame(double now) const {
  return FrameForLayout(layout_, now);
}
MotionFrame CanvasEngine::Present(double now) const {
  const auto camera=camera_motion();
  const auto compose=[&](MotionFrame frame) {
    if (policy_.hairline_title_bars) {
      for (auto& sample : frame.samples) {
        if (layout_.mode == Mode::kMultitask && sample.role != MotionRole::kDrag)
          sample.hairline = PaneBarPhase(sample.card, now);
        else
          sample.hairline.reset();
      }
    }
    frame = layout_.mode==Mode::kMap ? ComposeMapCamera(std::move(frame),viewport_,
        SampleMapCameraPose({layout_.camera_x,layout_.camera_y},
                            camera ? &*camera : nullptr,wheel_last_ms_,now,
                            glide_ ? &*glide_ : nullptr)) : frame;
    CaptureNativeGeometry(frame, layout_.mode);
    return frame;
  };
  if (motion_.generation && (motion_.waiting || now<motion_.start_ms+motion_.duration_ms)) {
    return compose(SampleMotionPlan(motion_,now));
  }
  auto result = gesture_.floating
      ? FrameForLayout(FloatingMap(gesture_), now)
      : DestinationFrame(now);
  // A floating Map card paints, and so hits, above the cards it passes over.
  if (gesture_.floating)
    std::stable_partition(result.samples.begin(),result.samples.end(),
                          [&](const auto& s){return s.card!=gesture_.card;});
  if(layout_.mode!=Mode::kMap &&
     (gesture_.kind==GestureKind::kDivider || gesture_.kind==GestureKind::kDockDivider))
    for(auto& sample:result.samples) sample.content_policy=ContentExtentPolicy::kFollow;
  result.generation=motion_.generation;
  return compose(std::move(result));
}
CanvasEngine::MotionStart CanvasEngine::CaptureMotion(double now) const {
  auto frame=Present(now);
  const Layout* source=&layout_;
  bool presented=false;
  bool origin=false;
  bool same_endpoint=false;
  if (observed_frame_ && frame.progress==1 && observed_frame_->progress==1) {
    const auto raster=observed_pixel_scale_>0 ? QuantizeMotionBounds(frame,observed_pixel_scale_)
                                            : std::optional(frame);
    if (raster) {
      const auto changes = DiffMotionFrames(*raster, *observed_frame_);
      // Bar-only motion can still be waiting for its own presentation receipt.
      // Keep the observed phase when the pane's underlying endpoint matches.
      same_endpoint = std::all_of(changes.begin(), changes.end(),
          [](const auto& change) { return change.properties == kMotionHairline; });
    }
  }
  // Native hit geometry can lag the clock past the nominal endpoint. Keep an
  // observed in-flight pose eligible for interruption until the adapter supplies
  // its applied endpoint; elapsed time alone does not move a native hit target.
  const bool showing_glide_origin = glide_ && observed_frame_ &&
      observed_frame_->camera &&
      (observed_frame_->camera->position.x != glide_->x.to ||
       observed_frame_->camera->velocity.x != 0);
  if (observed_frame_ && observed_frame_->generation==motion_.generation &&
      observed_frame_->time_ms<=now &&
      (frame.animating || (motion_.duration_ms>0 && observed_frame_->animating) ||
       (observed_frame_->camera && observed_frame_->camera->active) ||
       showing_glide_origin || same_endpoint)) {
    frame=*observed_frame_;
    presented=true;
  } else if (pending_motion_origin_ &&
             pending_motion_origin_->generation==motion_.generation &&
             pending_motion_origin_->start.frame.time_ms<=now) {
    source=&pending_motion_origin_->start.layout;
    frame=pending_motion_origin_->start.frame;
    presented=true;
    origin=true;
  }
  std::optional<Tile> partition;
  if (origin) partition=pending_motion_origin_->start.partition;
  else if (frame.animating) partition=motion_.partition;
  if (gesture_.kind==GestureKind::kTileDrag && gesture_.moved &&
      gesture_.drop.valid && gesture_.drop.zone==DropZone::kStack) {
    const auto* card=FindCard(layout_,gesture_.card);
    if (card && card->windows.size()>1)
      for (auto& sample:frame.samples)
        if (sample.role==MotionRole::kPane && sample.card==card->id)
          sample.window=card->windows[card->windows.size()-2];
  }
  if (gesture_.moved && (gesture_.kind==GestureKind::kTileDrag ||
                         (gesture_.kind==GestureKind::kStackDrag && !spread_card_))) {
    const auto* card=FindCard(layout_,gesture_.card);
    const Id window=gesture_.window ? gesture_.window : card ? Top(*card) : 0;
    if (window) frame.samples.push_back({gesture_.card,window,MotionRole::kDrag,
        GhostAt(gesture_.current),{},{},policy_.ghost_opacity,0,false,true});
    if (window) frame.samples.back().content_policy=ContentExtentPolicy::kRetain;
  }
  return {*source,frame,presented,std::move(partition)};
}
void CanvasEngine::StartMotion(const MotionStart& before,MotionReason reason,double now) {
  last_input_ms_=now;
  const auto destination = DestinationFrame(now);
  motion_ = BuildMotionPlan(before.layout, before.frame, layout_, viewport_, policy_,
                            reason, ++motion_generation_, now,
                            before.partition ? &*before.partition : nullptr,
                            &destination);
  pending_motion_origin_=before.presented
      ? std::optional(PendingMotionOrigin{motion_.generation,before}) : std::nullopt;
  observed_frame_.reset();
  motion_surfaces_reconciled_ = false;
  if (motion_.live_map_surfaces) {
    // The native hosts can follow this motion as they paint. Never wait for
    // a capture of a page entering or leaving the overview.
    return;
  }
  if (policy_.wait_for_surfaces && motion_.duration_ms>0) {
    if (before.layout.mode != Mode::kMap)
      for (const auto& source : before.frame.samples) {
        if (source.role == MotionRole::kDrag) continue;
        const auto surface = surfaces_.surfaces().find(source.window);
        if (surface == surfaces_.surfaces().end() ||
            (source.frozen && surface->second.has_preview)) continue;
        const bool moving = std::any_of(motion_.tracks.begin(), motion_.tracks.end(),
            [&](const auto& track) {
              return track.from.window == source.window &&
                     (track.to.role == MotionRole::kOutgoing ||
                      track.from.bounds != track.to.bounds ||
                      track.from.opacity != track.to.opacity);
            });
        if (!moving) continue;
        surfaces_.RetainForMotion(source.window);
        if (std::find(motion_.required_surfaces.begin(), motion_.required_surfaces.end(),
                      source.window) == motion_.required_surfaces.end())
          motion_.required_surfaces.push_back(source.window);
      }
    for (Id window:motion_.required_surfaces) {
      const auto it=surfaces_.surfaces().find(window);
      // A Map sample render may wait for its page to load; motion never does.
      if (it!=surfaces_.surfaces().end() && !it->second.sample_render &&
          (it->second.mode==SurfaceMode::kRetainPending || it->second.mode==SurfaceMode::kResumePending))
        motion_.waiting=true;
    }
  }
}
void CanvasEngine::EndMotionEarly() {
  // An abandoned plan cannot reach its ordinary handoff. Apply the current
  // layout's surface policy so its live owners resume with fresh generations.
  if (policy_.wait_for_surfaces && motion_.generation &&
      !motion_surfaces_reconciled_) {
    ReconcileSurfaces(false);
    motion_surfaces_reconciled_ = true;
  }
  motion_ = {};
  observed_frame_.reset();
  pending_motion_origin_.reset();
}
void CanvasEngine::AdvanceMotion(double now) {
  last_input_ms_=now;
  if (!motion_.waiting) {
    if (policy_.wait_for_surfaces && motion_.generation && !motion_surfaces_reconciled_ &&
        now >= motion_.start_ms + motion_.duration_ms) {
      ReconcileSurfaces(false);
      motion_surfaces_reconciled_ = true;
    }
    return;
  }
  bool pending=false;
  for (Id window:motion_.required_surfaces) {
    const auto it=surfaces_.surfaces().find(window);
    if (it!=surfaces_.surfaces().end() && !it->second.sample_render)
      pending |= it->second.mode==SurfaceMode::kRetainPending || it->second.mode==SurfaceMode::kResumePending;
  }
  if (!pending || now-motion_.start_ms>=policy_.handoff_wait_ms) {
    motion_.waiting=false;
    motion_.start_ms=now;
    if (observed_frame_)
      pending_motion_origin_=PendingMotionOrigin{
          motion_.generation,{motion_.source,*observed_frame_,true,motion_.partition}};
    observed_frame_.reset();
  }
}
bool CanvasEngine::ObservePresentation(const MotionFrame& frame, double pixels_per_dip) {
  return ObservePresentedFrame(frame,pixels_per_dip,0);
}
bool CanvasEngine::ObservePresentationReceipt(const MotionFrame& frame,Id receipt,
                                             double pixels_per_dip) {
  if (!receipt || receipt<=observed_receipt_) return false;
  return ObservePresentedFrame(frame,pixels_per_dip,receipt);
}
bool CanvasEngine::ObservePresentedFrame(const MotionFrame& frame,double pixels_per_dip,
                                        Id receipt) {
  if (frame.native_geometry != native_snapshot_) return false;
  const auto expected_native = native_snapshot_
      ? std::optional(NativeProjectionContext{layout_.mode, viewport_,
          layout_.mode == Mode::kMap ? MapScale(viewport_) : 1})
      : std::nullopt;
  if (frame.native_projection != expected_native) return false;
  if (!std::isfinite(pixels_per_dip) || pixels_per_dip < 0) return false;
  const bool valid = ValidatePresentedFrame(motion_,frame) ||
      (pixels_per_dip>0 && ValidatePresentedFrame(motion_,frame,pixels_per_dip));
  if (!valid || frame.time_ms<motion_.start_ms ||
      (!receipt && observed_frame_ && frame.time_ms<observed_frame_->time_ms)) return false;
  auto rendered = pixels_per_dip > 0 ? QuantizeMotionBounds(frame, pixels_per_dip)
                                     : std::optional(frame);
  if (!rendered) return false;
  if (native_snapshot_) {
    const auto scene = ProjectFrame(*rendered);
    if (!scene.native_placement_ready) return false;
    // Replace the entire input-barrier set only after a complete frame actually
    // presents. Geometry publication is not presentation, and an old/invalid
    // receipt cannot resurrect a native body omitted by the current scene.
    std::map<Id, PresentedCard> barriers;
    for (const auto& card : scene.cards) {
      const auto opacity = PlacementFixed(card.opacity);
      if (!card.native_body || !opacity || *opacity <= 0) continue;
      PresentedCard barrier;
      barrier.card = card.card; barrier.window = card.window;
      barrier.bounds = card.bounds; barrier.hits = card.hits;
      barrier.native_body = card.native_body; barrier.hairline = card.hairline;
      barrier.opacity = card.opacity; barrier.interactive = false;
      barriers.emplace(card.window, std::move(barrier));
    }
    native_input_barriers_ = std::move(barriers);
  }
  observed_frame_=std::move(*rendered);
  pending_motion_origin_.reset();
  observed_pixel_scale_=pixels_per_dip;
  if (receipt) observed_receipt_=receipt;
  // A glide may have reached its clock deadline while the previous camera
  // pose was still visible. Retire it as soon as its endpoint is applied.
  if (glide_ && frame.camera &&
      frame.time_ms >= glide_->start_ms + glide_->duration_ms &&
      frame.camera->position.x == glide_->x.to && frame.camera->velocity.x == 0) {
    layout_.camera_x = glide_->x.to;
    glide_.reset();
  }
  return true;
}
bool CanvasEngine::CompleteMotion(Id generation,double now) {
  if (generation!=motion_.generation || motion_.waiting || !observed_frame_ ||
      observed_frame_->progress<1 || observed_frame_->animating ||
      vertical_returning_ || wheel_last_ms_>=0 || glide_ ||
      now<observed_frame_->time_ms) return false;
  auto destination=SampleMotionPlan(motion_,motion_.start_ms+motion_.duration_ms);
  if(observed_frame_->camera)
    destination=ComposeMapCamera(std::move(destination),viewport_,*observed_frame_->camera);
  if (observed_pixel_scale_ > 0) {
    auto rendered = QuantizeMotionBounds(destination, observed_pixel_scale_);
    if (!rendered) return false;
    destination = std::move(*rendered);
  }
  const auto changes=DiffMotionFrames(destination,*observed_frame_);
  if (std::any_of(changes.begin(),changes.end(),[](const auto& c) {
        return c.properties & (kMotionBounds|kMotionOpacity|kMotionAdded|kMotionRemoved);
      })) return false;
  motion_.duration_ms=0;
  // The endpoint is still the physical source if a new animation is replaced
  // before it presents. CaptureMotion checks it against the current layout.
  if (policy_.wait_for_surfaces && !motion_surfaces_reconciled_) {
    ReconcileSurfaces(false);
    motion_surfaces_reconciled_ = true;
  }
  return true;
}
bool CanvasEngine::MaterializeMotion(double now) {
  const auto captured=CaptureMotion(now);
  const auto& frame=captured.frame;
  if (!frame.animating) return true;
  if (!frame.edit_ready || frame.waiting) return false;
  if (layout_.mode==Mode::kMap && frame.camera) {
    layout_.camera_x=frame.camera->position.x;
    layout_.camera_y=frame.camera->position.y;
    StopCameraPan();
  }
  auto draft=layout_;
  if (draft.mode==Mode::kMap) {
    for (const auto& sample:frame.samples) {
      if (sample.role!=MotionRole::kPane) continue;
      if (auto* card=FindCard(draft,sample.card)) {
        const auto restored=RestoreMapWorldBounds(card->bounds,sample.bounds,viewport_,
            {draft.camera_x,draft.camera_y},captured.presented ? observed_pixel_scale_ : 0,
            MapCardInset(card->bounds, viewport_, policy_, card->windows.size()));
        if (!restored) return false;
        if (native_geometry_.IsNative(Top(*card))) {
          card->bounds.x = restored->x;
          card->bounds.y = std::max(0.0, restored->y);
        } else {
          card->bounds=ClampMap(*restored);
        }
      }
    }
    if (!ValidateRuntimeLayout(draft).empty()) return false;
  } else if (motion_.partition) {
    auto tree=*motion_.partition;
    // The ratios the sampler placed the presented panes with, on the plan's
    // curve and held at the sides' minimums.
    const auto ratios=SamplePartitionRatios(motion_,frame.time_ms-motion_.start_ms);
    std::function<void(Tile&)> update=[&](Tile& node) {
      if (node.leaf()) return;
      const auto it=ratios.find(node.id);
      if (it!=ratios.end()) node.ratio=it->second;
      for (auto& child:node.children) update(child);
    };
    update(tree);
    std::vector<Id> removed;
    std::function<void(const Tile&)> collect=[&](const Tile& node) {
      if (node.leaf() && !FindCard(draft,node.card)) removed.push_back(node.card);
      for (const auto& child:node.children) collect(child);
    };
    collect(tree);
    std::optional<Tile> compact=tree;
    for (Id card:removed) if (compact) compact=RemoveLeaf(*compact,card);
    if (!compact) return false;
    const auto geometry=PlaceTree(*compact,viewport_,policy_,1,
        layout_.mode==Mode::kMultitask ? MultitaskSpacing(policy_) : TileSpacing{});
    for (const auto& pane:geometry.panes) {
      const auto actual=std::find_if(frame.samples.begin(),frame.samples.end(),[&](auto& s) {
        return s.role==MotionRole::kPane && s.card==pane.card;
      });
      if (actual==frame.samples.end() || std::abs(actual->bounds.x-pane.bounds.x)>1 ||
          std::abs(actual->bounds.y-pane.bounds.y)>1 ||
          std::abs(actual->bounds.width-pane.bounds.width)>1 ||
          std::abs(actual->bounds.height-pane.bounds.height)>1) return false;
    }
    draft.tree=*compact;
    if (motion_.reason == MotionReason::kSettle && layout_.tree)
      if (const auto axis = DividerResizeAxis(*layout_.tree, *draft.tree))
        ProjectDividerResize(draft, layout_, *axis);
    if (layout_.mode==Mode::kFocus) draft.tree=layout_.tree;
  }
  layout_=std::move(draft);
  motion_={};
  observed_frame_.reset();
  pending_motion_origin_.reset();
  Reconcile();
  return true;
}
}  // namespace holodesk::canvas
