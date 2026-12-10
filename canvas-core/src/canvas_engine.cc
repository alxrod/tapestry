#include "canvas_core/canvas_engine.h"
#include "canvas_core/map_pointer.h"
#include "canvas_core/map_camera.h"
#include "canvas_core/map_push.h"
#include "canvas_core/motion_layer.h"
#include "canvas_core/native_placement.h"
#include "canvas_core/workspace_layout.h"

#include <cmath>
#include <functional>
#include <limits>
#include <set>
#include <utility>

namespace holodesk::canvas {
namespace {
std::set<Id> ChangedNativeObservations(const NativeGeometrySnapshot& before,
                                      const NativeGeometrySnapshot& after) {
  std::set<Id> changed;
  for (const auto& [window, value] : after.observations) {
    const auto old = before.observations.find(window);
    if (old == before.observations.end() || old->second != value ||
        before.dip_to_logical != after.dip_to_logical) changed.insert(window);
  }
  for (const auto& [window, value] : before.observations)
    if (!after.observations.contains(window)) changed.insert(window);
  return changed;
}
Id VisibleStackSheetAt(const Presentation& presentation, Mode mode,
                       const Policy& policy, Point point) {
  for (auto pane = presentation.cards.rbegin(); pane != presentation.cards.rend();
       ++pane) {
    // Foreground page bodies cover any sheet behind them.
    if (pane->opacity <= 0) continue;
    if (pane->bounds.contains(point)) return 0;
    if (!pane->interactive || pane->retiring) continue;
    if (mode == Mode::kMap &&
        MapResizeCornerAt(pane->hits, point, policy) != ResizeCorner::kNone) {
      return 0;
    }
    for (std::size_t i = 0; i < pane->stack_cue.edges; ++i)
      if (pane->stack_cue.edge_bounds[i].contains(point)) return pane->card;
  }
  return 0;
}

// Rebuild a map of channels for `ids`: each keeps the channel it had, a new one
// starts as `fresh`, and `retarget(id, channel)` sets where it goes; the
// channels of ids no longer named are dropped.
template <typename Channels, typename Retarget>
void SyncChannels(std::map<Id, Channels>& channels, const std::vector<Id>& ids,
                  const Channels& fresh, Retarget retarget) {
  std::map<Id, Channels> kept;
  for (Id id : ids) {
    const auto old = channels.find(id);
    retarget(id, kept.emplace(id, old != channels.end() ? old->second : fresh)
                     .first->second);
  }
  channels = std::move(kept);
}

}  // namespace
CanvasEngine::~CanvasEngine() = default;
CanvasEngine::CanvasEngine(const CanvasEngine&) = default;
CanvasEngine& CanvasEngine::operator=(const CanvasEngine&) = default;
CanvasEngine::CanvasEngine(CanvasEngine&&) noexcept = default;
CanvasEngine& CanvasEngine::operator=(CanvasEngine&&) noexcept = default;
CanvasEngine::CanvasEngine(Layout l, Policy p, HistoryOwner history)
    : layout_(std::move(l)), policy_(p), history_owner_(history),
      surfaces_(p.live_map) {
  if (!policy_.linking_enabled) layout_.map_docks.clear();
  layout_.cards = RepairMapGroups(layout_, 0, policy_.map_gap);
  if (!layout_.cards.empty() && !FindCard(layout_, layout_.active))
    layout_.active = layout_.cards.front().id;
  Reconcile();
}
Id CanvasEngine::active_window() const {
  const auto* c = FindCard(layout_, layout_.active);
  return c ? Top(*c) : 0;
}
void CanvasEngine::RefreshNativeGeometry() {
  auto snapshot = native_geometry_.Snapshot(native_dip_to_logical_);
  std::erase_if(native_input_barriers_, [&](const auto& entry) {
    return !snapshot.windows.contains(entry.first);
  });
  for (Id window : native_refit_) snapshot.observations.erase(window);
  native_snapshot_ = std::make_shared<const NativeGeometrySnapshot>(std::move(snapshot));
  // A submitted older frame can still present, but it cannot restore input
  // authority or become the source of a new resize under this geometry epoch.
  observed_frame_.reset();
  pending_motion_origin_.reset();
}
bool CanvasEngine::TrackNativeWindow(Id window) {
  if (!WindowCard(layout_, window)) return false;
  if (native_geometry_.IsNative(window)) return true;
  if (!native_geometry_.Track(window)) return false;
  RefreshNativeGeometry();
  return true;
}
bool CanvasEngine::PublishNativeGeometry(NativeGeometryEpoch epoch,
    std::map<Id, NativeWindowConstraint> observations, double dip_to_logical) {
  const auto before = native_geometry_.Snapshot(native_dip_to_logical_);
  const auto unsent = native_geometry_.Pending();
  std::set<Id> dispatched;
  for (const auto& [window, value] : before.observations)
    if (native_geometry_.HasResizeIntent(window)) dispatched.insert(window);
  for (const auto& intent : unsent) dispatched.erase(intent.window);
  if (!std::isfinite(dip_to_logical) || dip_to_logical <= 0 ||
      !native_geometry_.Publish(epoch, std::move(observations))) return false;
  native_dip_to_logical_ = dip_to_logical;
  const auto changed = ChangedNativeObservations(before,
      native_geometry_.Snapshot(native_dip_to_logical_));
  if (NativeGestureActive()) {
    if (!native_gesture_observations_)
      native_gesture_observations_ = std::make_shared<const NativeGeometrySnapshot>(before);
  } else if (interactive_native_resize_) {
    // Mixed-scene rule (e): a non-topology configure bump caused by an
    // unrelated or unplaced window never aborts an active interactive resize
    // or shifts neighbors around the grabbed card mid-drag.
    auto targets = changed;
    targets.erase(interactive_native_resize_->window);
    if (!targets.empty())
      AdoptNativeExtents(&targets);
  } else {
    auto targets = changed;
    targets.insert(native_refit_.begin(), native_refit_.end());
    // Clearing a sent intent is also an observation boundary: a refusal or
    // ignored request must not leave authored bounds detached from app pixels.
    for (Id window : dispatched) {
      const auto value = native_geometry_.Constraint(window);
      const auto* card = WindowCard(layout_, window);
      if (value && value->geometry.available && card &&
          (card->bounds.width != value->geometry.extent.width * value->logical_to_world ||
           card->bounds.height != value->geometry.extent.height * value->logical_to_world))
        targets.insert(window);
    }
    // The application may be acknowledging an earlier sample after release.
    // The final unsent drop still owns its preference in the new configuration.
    for (const auto& intent : unsent) targets.erase(intent.window);
    AdoptNativeExtents(&targets);
  }
  RefreshNativeGeometry();
  if (!interactive_native_resize_) {
    // Publication invalidates old-configuration intents. Recompute only the
    // unsent intents of this still-active gesture, never a dispatched request.
    // The same unsent intent retains priority even if its observation changed.
    std::set<Id> refresh;
    for (const auto& intent : unsent) refresh.insert(intent.window);
    ReconcileNativeResizeIntents({}, refresh);
    if (layout_.mode == Mode::kMap) {
      for (const auto& intent : unsent) {
        if (native_geometry_.HasResizeIntent(intent.window) ||
            native_refit_.contains(intent.window) || changed.contains(intent.window))
          continue;
        if (const auto* card = WindowCard(layout_, intent.window);
            card && Top(*card) == intent.window)
          native_geometry_.Request(intent.window, card->bounds,
                                   intent.resize.body_world, intent.from_left);
      }
    }
  }
  return true;
}
bool CanvasEngine::RefitNativeCards() {
  if (!NativeGestureActive()) {
    AdoptNativeExtents();
    RefreshNativeGeometry();
  }
  for (const auto& card : layout_.cards) {
    const Id window = Top(card);
    if (!native_geometry_.IsNative(window)) continue;
    const auto value = native_geometry_.Constraint(window);
    if (!value || !value->geometry.available) continue;
    if (std::abs(card.bounds.width - value->geometry.extent.width * value->logical_to_world) > 1e-6 ||
        std::abs(card.bounds.height - value->geometry.extent.height * value->logical_to_world) > 1e-6)
      return false;
  }
  return true;
}
void CanvasEngine::AdoptSingleNativeObservation(
    Id window, const NativeGeometrySnapshot& before) {
  if (NativeGestureActive()) {
    if (!native_gesture_observations_)
      native_gesture_observations_ =
          std::make_shared<const NativeGeometrySnapshot>(before);
  } else if (!interactive_native_resize_ ||
             window != interactive_native_resize_->window) {
    auto targets = native_refit_;
    targets.insert(window);
    if (interactive_native_resize_)
      targets.erase(interactive_native_resize_->window);
    for (const auto& intent : native_geometry_.Pending())
      targets.erase(intent.window);
    AdoptNativeExtents(&targets);
  }
  RefreshNativeGeometry();
}
bool CanvasEngine::BindNativeGeometry(NativeGeometryEpoch epoch, Id window,
                                      NativeWindowConstraint constraint) {
  if (epoch == native_geometry_.epoch() && native_geometry_.Constraint(window) == constraint) return true;
  const auto before = native_geometry_.Snapshot(native_dip_to_logical_);
  if (!native_geometry_.Bind(epoch, window, constraint)) return false;
  AdoptSingleNativeObservation(window, before);
  return true;
}
bool CanvasEngine::UpdateNativeWindowGeometry(
    NativeGeometryEpoch epoch, Id window, NativeWindowConstraint constraint) {
  if (epoch != native_geometry_.epoch())
    return false;
  if (native_geometry_.Constraint(window) == constraint)
    return true;
  const auto before = native_geometry_.Snapshot(native_dip_to_logical_);
  if (!native_geometry_.UpdateObservation(epoch, window, constraint))
    return false;
  AdoptSingleNativeObservation(window, before);
  return true;
}
bool CanvasEngine::BeginInteractiveNativeResize(Id window, bool from_left,
                                                Point anchor_dip) {
  if (!window || gesture_.kind != GestureKind::kMapResize ||
      gesture_.window != window || !native_geometry_.IsNative(window) ||
      interactive_native_resize_.has_value()) {
    return false;
  }
  const auto constraint = native_geometry_.Constraint(window);
  if (!constraint || !constraint->geometry.available)
    return false;
  InteractiveNativeResize state;
  state.window = window;
  state.card = gesture_.card;
  state.from_left = from_left;
  state.anchor_dip = anchor_dip;
  state.before = gesture_.before;
  state.committed_before = gesture_.committed_before;
  state.applied_extent = constraint->geometry.extent;
  interactive_native_resize_ = std::move(state);
  native_geometry_.DiscardIntent(window);
  return true;
}
bool CanvasEngine::OnInteractiveNativeResizeStarted(Id window,
                                                    NativeExtent extent,
                                                    Bounds body_dip) {
  if (!interactive_native_resize_ || interactive_native_resize_->window != window ||
      interactive_native_resize_->started || extent.width <= 0 ||
      extent.height <= 0 || body_dip.width <= 0 || body_dip.height <= 0) {
    return false;
  }
  interactive_native_resize_->started = true;
  interactive_native_resize_->applied_extent = extent;
  interactive_native_resize_->live_body_dip = body_dip;
  return true;
}
bool CanvasEngine::OnInteractiveNativeResizeGeometry(
    Id window, const InteractiveResizeGeometry& geometry, Bounds body_dip,
    Point pointer_dip) {
  if (!interactive_native_resize_ || interactive_native_resize_->window != window ||
      !interactive_native_resize_->started ||
      geometry.sequence <= interactive_native_resize_->last_sequence ||
      geometry.applied.width <= 0 || geometry.applied.height <= 0 ||
      body_dip.width <= 0 || body_dip.height <= 0) {
    return false;
  }
  interactive_native_resize_->last_sequence = geometry.sequence;
  interactive_native_resize_->applied_extent = geometry.applied;
  interactive_native_resize_->live_body_dip = body_dip;
  interactive_native_resize_->pointer_dip = pointer_dip;
  if (gesture_.kind == GestureKind::kMapResize && gesture_.window == window)
    gesture_.moved = true;
  return true;
}
bool CanvasEngine::OnInteractiveNativeResizeEnded(
    Id window, const InteractiveResizeEnd& end, double now) {
  if (!interactive_native_resize_ || interactive_native_resize_->window != window)
    return false;
  const auto sync = SyncOnReturn(now);
  const auto drag = std::move(*interactive_native_resize_);
  interactive_native_resize_.reset();
  if (gesture_.kind == GestureKind::kMapResize && gesture_.window == window)
    gesture_ = {};

  const bool adopt_extent =
      end.reason != InteractiveResizeEndReason::kRefused &&
      end.reason != InteractiveResizeEndReason::kWindowClosed &&
      end.reason != InteractiveResizeEndReason::kUnavailable &&
      end.reason != InteractiveResizeEndReason::kSessionEnded &&
      end.final_extent.width > 0 && end.final_extent.height > 0;

  if (adopt_extent) {
    if (auto constraint = native_geometry_.Constraint(window);
        constraint && constraint->geometry.available) {
      auto updated = *constraint;
      updated.geometry.extent = end.final_extent;
      if (NativeExtentWithinLimits(updated.geometry, updated.geometry.extent)) {
        native_geometry_.UpdateObservation(native_geometry_.epoch(), window,
                                           updated);
        const auto* anchor = FindCard(drag.before, drag.card);
        auto draft = layout_;
        auto* card = FindCard(draft, drag.card);
        bool layout_adopted = false;
        if (anchor && card) {
          const double final_w =
              end.final_extent.width * updated.logical_to_world;
          const double final_h =
              end.final_extent.height * updated.logical_to_world;
          if (std::isfinite(final_w) && final_w > 0 && std::isfinite(final_h) &&
              final_h > 0) {
            const double target_x =
                drag.from_left ? anchor->bounds.right() - final_w
                               : anchor->bounds.x;
            card->bounds = {target_x, anchor->bounds.y, final_w, final_h};
            auto reference = draft;
            if (const auto repaired = RepairMapOnAxis(
                    reference, draft.cards, Axis::kAcross, policy_.map_gap)) {
              draft.cards = *repaired;
              const double shift = target_x - FindCard(draft, drag.card)->bounds.x;
              for (auto& member : draft.cards)
                member.bounds.x += shift;
              if (ValidateRuntimeLayout(draft).empty()) {
                if (draft.cards != drag.committed_before.cards)
                  Remember(drag.committed_before);
                layout_ = std::move(draft);
                native_refit_.erase(window);
                layout_adopted = true;
              }
            }
            if (!layout_adopted) {
              native_refit_.insert(window);
              native_geometry_.DiscardIntent(window);
            }
          }
        }
        // Post-release 24 px grid snap on normal release only: check per-axis
        // boundary clamping against [min, max] before rounding so an axis at
        // its app limit stays clamped instead of snapping off-limit.
        if (layout_adopted &&
            end.reason == InteractiveResizeEndReason::kReleased) {
          const auto* current_card = FindCard(layout_, drag.card);
          const auto current_constraint = native_geometry_.Constraint(window);
          if (current_card && current_constraint &&
              current_constraint->geometry.available) {
            const auto& geom = current_constraint->geometry;
            constexpr double kLimitEps = 1e-6;
            const auto at_limit = [](double v, double lo, double hi) {
              return (lo > 0 && std::abs(v - lo) <= kLimitEps) ||
                     (hi > 0 && std::abs(v - hi) <= kLimitEps);
            };
            const double grid = std::max(1., policy_.resize_grid);
            Bounds desired = current_card->bounds;
            if (!at_limit(geom.extent.width, geom.minimum.width,
                          geom.maximum.width)) {
              desired.width = std::round(desired.width / grid) * grid;
            }
            if (!at_limit(geom.extent.height, geom.minimum.height,
                          geom.maximum.height)) {
              desired.height = std::round(desired.height / grid) * grid;
            }
            if (const auto clamped = ClampNativeResize(
                    *current_constraint, current_card->bounds, desired,
                    drag.from_left);
                clamped &&
                clamped->requested != current_constraint->geometry.extent) {
              native_geometry_.Request(window, current_card->bounds, desired,
                                       drag.from_left);
              native_size_preferences_[window] = {clamped->body_world.width,
                                                  clamped->body_world.height};
            } else {
              native_size_preferences_[window] = {current_card->bounds.width,
                                                  current_card->bounds.height};
            }
          }
        }
      } else {
        native_refit_.insert(window);
        native_geometry_.DiscardIntent(window);
      }
    }
  }
  RefreshNativeGeometry();
  return true;
}
bool CanvasEngine::ConsumeNativeResizeIntent(Id window,
                                             std::uint64_t sequence) {
  return native_geometry_.ConsumeIntent(window, sequence);
}
bool CanvasEngine::RestoreNativeResizeIntent(Id window,
                                             std::uint64_t sequence) {
  return native_geometry_.RestoreIntent(window, sequence);
}
void CanvasEngine::EndNativeGeometry() {
  native_geometry_.End();
  interactive_native_resize_.reset();
  native_refit_.clear();
  native_gesture_observations_.reset();
  native_size_preferences_.clear();
  if (native_geometry_.IsNative(gesture_.window)) gesture_ = {};
  RefreshNativeGeometry();
}
bool CanvasEngine::WindowInputReady(Id window) const {
  if (!native_geometry_.IsNative(window)) return true;
  const auto value = native_geometry_.Constraint(window);
  if (!value || !value->geometry.available || native_refit_.contains(window)) return false;
  if (NativeGestureActive() && native_gesture_observations_) {
    const auto known = native_gesture_observations_->observations.find(window);
    if (known != native_gesture_observations_->observations.end() &&
        known->second.geometry.available &&
        NativeExtentWithinLimits(known->second.geometry, known->second.geometry.extent)) return true;
  }
  return NativeExtentWithinLimits(value->geometry, value->geometry.extent);
}
std::vector<Id> CanvasEngine::NativeWindows() const {
  std::vector<Id> result;
  if (!native_snapshot_) return result;
  for (const auto& card : layout_.cards)
    for (Id window : card.windows)
      if (native_geometry_.IsNative(window)) result.push_back(window);
  return result;
}
std::string CanvasEngine::ValidateRuntimeLayout(const Layout& layout) const {
  return ValidateLayout(layout, policy_, true, NativeWindows());
}
bool CanvasEngine::NativeGestureActive() const {
  return native_refit_hold_depth_ ||
      (gesture_.kind != GestureKind::kIdle && gesture_.kind != GestureKind::kMapResize);
}
bool CanvasEngine::FinishNativeGesture(bool cancelled) {
  if (NativeGestureActive() || !native_gesture_observations_) return false;
  const auto before = std::exchange(native_gesture_observations_, {});
  if (cancelled) {
    std::set<Id> refresh;
    for (const auto& intent : native_geometry_.Pending()) refresh.insert(intent.window);
    ++native_refit_hold_depth_;
    ReconcileNativeResizeIntents({}, refresh); // Cancel has already restored committed_before.
    --native_refit_hold_depth_;
  }
  auto changed = ChangedNativeObservations(*before,
      native_geometry_.Snapshot(native_dip_to_logical_));
  changed.insert(native_refit_.begin(), native_refit_.end());
  if (!cancelled)
    std::erase_if(changed, [&](Id window) { return native_geometry_.HasResizeIntent(window); });
  AdoptNativeExtents(&changed);
  RefreshNativeGeometry();
  return true;
}
void CanvasEngine::AdoptNativeExtents(const std::set<Id>* targets) {
  // A non-resize gesture owns its draft, even when an app applies an earlier
  // sample or independently changes size. No queue or hide flag is produced.
  if (NativeGestureActive()) return;
  const auto before = layout_;
  auto draft = before;
  std::set<Id> changed;
  std::set<Id> adopted;
  const double zoom = layout_.mode == Mode::kMap ? MapScale(viewport_) : 1;
  bool finite = true;
  for (auto& card : draft.cards) {
    const Id window = Top(card);
    if (targets && !targets->contains(window)) continue;
    const auto constraint = native_geometry_.Constraint(window);
    if (!constraint || !constraint->geometry.available) continue;
    const auto extent = constraint->geometry.extent;
    const double width = extent.width * constraint->logical_to_world;
    const double height = extent.height * constraint->logical_to_world;
    // Keep the last authored rectangle when the app cannot be drawn at its
    // native size or at the current output scale. Moving neighbours first
    // would persist a collision repair for a body the compositor never sees.
    const auto scale = PlacementFixed(constraint->logical_to_world * zoom * native_dip_to_logical_);
    if (!scale || !ProjectNativeDimension(extent.width, 256) ||
        !ProjectNativeDimension(extent.height, 256) ||
        !ProjectNativeDimension(extent.width, *scale) ||
        !ProjectNativeDimension(extent.height, *scale) ||
        !std::isfinite(width) || !std::isfinite(height)) {
      native_refit_.insert(window);
      native_geometry_.DiscardIntent(window);
      continue;
    }
    adopted.insert(window);
    if (card.bounds.width != width || card.bounds.height != height) changed.insert(window);
    card.bounds.width = width;
    card.bounds.height = height;
  }
  if (targets && adopted.empty()) return;
  // Native leaves are fixed at their observed extent. A web dock partner can
  // share the new cross-axis span within its existing Map policy. Never resize
  // another native leaf to manufacture a flush dock or a successful fit.
  for (Axis axis : {Axis::kAcross, Axis::kDown}) {
    if (!finite) break;
    std::map<Id, MapAxisRange> ranges;
    for (const auto& card : draft.cards) {
      const bool across = axis == Axis::kAcross;
      const double extent = across ? card.bounds.width : card.bounds.height;
      if (native_geometry_.IsNative(Top(card))) ranges[card.id] = {extent, extent};
      else ranges[card.id] = across
          ? MapAxisRange{std::min(extent, std::max(policy_.map_min_width, policy_.window_min_width)),
                         std::max(extent, card.bounds.height * kMapResizeMaxAspect)}
          : MapAxisRange{std::min(extent, std::max(policy_.map_min_height, policy_.window_min_height)),
                         std::max(extent, MapMaxCardHeight(policy_))};
    }
    const auto reflowed = ReflowMapGroupsOnAxis(before, draft.cards, axis, ranges);
    if (reflowed) draft.cards = *reflowed;
    else finite = false;
  }
  for (const auto& card : draft.cards) {
    const auto bounds = card.bounds;
    finite &= std::isfinite(bounds.x) && std::isfinite(bounds.y) &&
              std::isfinite(bounds.width) && bounds.width > 0 &&
              std::isfinite(bounds.height) && bounds.height > 0 &&
              std::isfinite(bounds.right()) && std::isfinite(bounds.bottom());
    if (const auto value = native_geometry_.Constraint(Top(card));
        value && value->geometry.available && adopted.contains(Top(card))) {
      finite &= bounds.width == value->geometry.extent.width * value->logical_to_world &&
                bounds.height == value->geometry.extent.height * value->logical_to_world;
    }
  }
  // Translation happens after the complete dock reflow. Native leaves may be
  // taller than the web band, so collision repair stays on the unbounded axis.
  const auto repaired = finite
      ? RepairMapGroupsOnAxis(draft, Axis::kAcross, policy_.map_gap) : std::nullopt;
  if (repaired) draft.cards = *repaired;
  if (repaired && ValidateRuntimeLayout(draft).empty()) {
    layout_ = std::move(draft);
    for (Id window : adopted) native_refit_.erase(window);
    for (Id window : adopted) native_geometry_.DiscardPending(window);
    if (gesture_.kind == GestureKind::kMapResize &&
        !native_geometry_.IsNative(gesture_.window)) {
      // Preserve a held web-card resize's pre-gesture undo anchor when an
      // unrelated native card finishes a deferred refit.
      std::set<Id> held{gesture_.card};
      const auto* dock = FindMapDock(before, gesture_.card);
      if (dock)
        for (Id member : MapDockMembers(before, *dock)) held.insert(member);
      const auto shift = [](double anchor, double original, double fitted) {
        return anchor == original ? fitted : anchor + (fitted - original);
      };
      const auto rebase_peers = [&](Layout& anchor) {
        for (auto& peer : anchor.cards) {
          if (held.contains(peer.id)) continue;
          const auto* original = FindCard(before, peer.id);
          const auto* fitted = FindCard(layout_, peer.id);
          if (!original || !fitted || original->bounds == fitted->bounds) continue;
          const auto a = peer.bounds, b = original->bounds, c = fitted->bounds;
          peer.bounds = {shift(a.x, b.x, c.x), shift(a.y, b.y, c.y),
                         shift(a.width, b.width, c.width), shift(a.height, b.height, c.height)};
        }
      };
      rebase_peers(gesture_.committed_before);
      rebase_peers(gesture_.before);
    }
  } else {
    // No partial sizes/overlaps become authored state. The applied observations
    // remain in NativeGeometryState; only their new scene/input eligibility is
    // withheld until an edit or a newer observation makes a complete fit.
    native_refit_.insert(changed.begin(), changed.end());
    for (Id window : changed) native_geometry_.DiscardIntent(window);
    notice_ = "The native window needs to be re-fitted to this layout.";
  }
  ReconcileNativeResizeIntents(adopted);
}
void CanvasEngine::ReconcileNativeResizeIntents(const std::set<Id>& baseline,
                                               const std::set<Id>& refresh) {
  if (!native_snapshot_) return;
  // Restore, mode/viewport, divider and membership projections all reach this
  // one conversion and clamp. Stage the entire set before publishing intents.
  // A repeated preference is not a retry after native_size or an app alternate.
  auto staged = native_geometry_;
  auto preferences = native_size_preferences_;
  std::vector<std::pair<Id, Bounds>> shortened;
  const double zoom = layout_.mode == Mode::kMap ? MapScale(viewport_) : 1;
  if (!std::isfinite(zoom) || zoom <= 0) return;
  for (const auto& pane : LayoutPlacements(layout_, viewport_, policy_)) {
    const auto* card = FindCard(layout_, pane.card);
    if (!card || !native_geometry_.IsNative(Top(*card))) continue;
    const Id window = Top(*card);
    const auto constraint = native_geometry_.Constraint(window);
    if (!constraint || !constraint->geometry.available || native_refit_.contains(window)) continue;
    const auto previous = preferences.find(window);
    const bool first_placement = previous == preferences.end();
    if (first_placement &&
        (NativeGestureActive() ||
         !NativeExtentWithinLimits(constraint->geometry, constraint->geometry.extent)))
      continue;
    Bounds desired = card->bounds;
    bool shorten_first_map = false;
    if (layout_.mode != Mode::kMap) {
      const double title = layout_.mode == Mode::kMultitask && policy_.hairline_title_bars
          ? policy_.hairline_strip : MotionTitleHeight(pane.bounds, layout_.mode, policy_);
      desired.width = pane.bounds.width / zoom;
      desired.height = (pane.bounds.height - title) / zoom;
    } else if (first_placement && !FindMapDock(layout_, card->id)) {
      const double ceiling = MapMaxCardHeight(policy_);
      if (desired.height > ceiling + 1e-6) {
        const double scale = ceiling / desired.height;
        desired.width = std::min(
            desired.width, std::max(policy_.map_min_width, desired.width * scale));
        desired.height = ceiling;
        shorten_first_map = true;
      }
    }
    const NativeExtent preference{desired.width, desired.height};
    const Bounds before{desired.x, desired.y,
        constraint->geometry.extent.width * constraint->logical_to_world,
        constraint->geometry.extent.height * constraint->logical_to_world};
    if (first_placement
            ? (desired.width == before.width && desired.height == before.height)
            : baseline.contains(window)) {
      preferences[window] = preference;
      continue;
    }
    if (!first_placement && previous->second == preference && !refresh.contains(window)) continue;
    const auto resized = staged.Request(window, before, desired);
    if (!resized) {
      notice_ = "The native size preference cannot be represented within the app limits.";
      return;
    }
    if (shorten_first_map) {
      if (resized->requested != constraint->geometry.extent)
        shortened.emplace_back(card->id, resized->body_world);
      preferences[window] = {resized->body_world.width, resized->body_world.height};
    } else {
      preferences[window] = preference;
    }
  }
  for (const auto& [id, bounds] : shortened)
    if (auto* card = FindCard(layout_, id)) card->bounds = bounds;
  if (!shortened.empty() && gesture_.kind == GestureKind::kMapResize) {
    for (Layout* anchor : {&gesture_.before, &gesture_.committed_before}) {
      auto draft = *anchor;
      for (const auto& [id, bounds] : shortened) {
        if (id == gesture_.card) continue;
        if (auto* card = FindCard(draft, id))
          card->bounds = {card->bounds.x, card->bounds.y, bounds.width,
                          bounds.height};
      }
      if (ValidateRuntimeLayout(draft).empty()) *anchor = std::move(draft);
    }
  }
  native_geometry_ = std::move(staged);
  native_size_preferences_ = std::move(preferences);
}
std::optional<Layout> CanvasEngine::PlaceNativeMapWindow(
    const Layout& initial, Id id, Bounds desired, bool from_left) {
  const auto* card = FindCard(initial, id);
  if (!card || native_refit_.contains(Top(*card)) || FindMapDock(initial, id))
    return {};
  auto staged = native_geometry_;
  const auto resized = staged.Request(Top(*card), card->bounds, desired, from_left);
  if (!resized) return {};
  auto draft = initial;
  FindCard(draft, id)->bounds = resized->body_world;
  FindCard(draft, id)->bounds.y = std::max(0., resized->body_world.y);
  // The native body may exceed the web band. Move neighbours horizontally;
  // never trim a native body, a web neighbour, or the requested app extent.
  auto reference = initial;
  FindCard(reference, id)->bounds = FindCard(draft, id)->bounds;
  const auto repaired = RepairMapOnAxis(reference, draft.cards, Axis::kAcross, policy_.map_gap);
  if (!repaired) return {};
  draft.cards = *repaired;
  const double shift = resized->body_world.x - FindCard(draft, id)->bounds.x;
  for (auto& member : draft.cards) member.bounds.x += shift;
  if (!ValidateRuntimeLayout(draft).empty()) return {};
  native_geometry_ = std::move(staged);
  native_size_preferences_[Top(*card)] = {resized->body_world.width, resized->body_world.height};
  return draft;
}
std::optional<Layout> CanvasEngine::ResizeNativeMapWindow(
    const Layout& initial, Id id, Point delta, bool from_left) {
  const auto* card = FindCard(initial, id);
  if (!card) return {};
  auto desired = card->bounds;
  desired.width += from_left ? -delta.x : delta.x;
  desired.height += delta.y;
  return PlaceNativeMapWindow(initial, id, desired, from_left);
}
NativeFramePreparation::NativeFramePreparation() = default;
NativeFramePreparation::~NativeFramePreparation() = default;
NativeFramePreparation::NativeFramePreparation(const NativeFramePreparation&) =
    default;
NativeFramePreparation& NativeFramePreparation::operator=(
    const NativeFramePreparation&) = default;
NativeFramePreparation::NativeFramePreparation(
    NativeFramePreparation&&) noexcept = default;
NativeFramePreparation& NativeFramePreparation::operator=(
    NativeFramePreparation&&) noexcept = default;

std::optional<NativeFramePreparation> CanvasEngine::PrepareNativeFrame(double now) const {
  if (!std::isfinite(now) || !native_snapshot_) return {};
  NativeFramePreparation prepared;
  prepared.frame = Present(now);
  prepared.presentation = ProjectFrame(prepared.frame);
  if (!prepared.presentation.native_placement_ready ||
      !prepared.frame.native_geometry) return {};
  const auto& snapshot = *prepared.frame.native_geometry;
  std::set<Id> preview_cards;
  if (prepared.presentation.stack_spread)
    preview_cards.insert(prepared.presentation.stack_spread->card);
  for (const auto& spread : prepared.presentation.gathering_spreads)
    preview_cards.insert(spread.card);
  for (const auto& intent : native_geometry_.Pending()) {
    if (intent.epoch != snapshot.epoch) continue;
    if (interactive_native_resize_ &&
        interactive_native_resize_->window == intent.window)
      continue;
    const auto card = std::ranges::find_if(prepared.presentation.cards, [&](const auto& c) {
      return c.window == intent.window && !c.retiring && c.opacity > 0 &&
             !preview_cards.contains(c.card);
    });
    if (card == prepared.presentation.cards.end()) continue;
    const auto found = snapshot.observations.find(intent.window);
    if (found == snapshot.observations.end() ||
        !NativeExtentWithinLimits(found->second.geometry, intent.resize.requested)) continue;
    prepared.resizes.push_back(intent);
  }
  return prepared;
}
bool CanvasEngine::TileWindows(const std::vector<Id>& windows, double now) {
  const auto sync = SyncOnReturn(now);
  if (!std::isfinite(now)) {
    notice_ = "The tiling input time must be finite.";
    return false;
  }
  // Cancel restores this same base on success. Rejected input must not cancel
  // a drag, consume identities, alter history or replace a presented motion.
  const auto& base = gesture_.kind == GestureKind::kIdle
                         ? layout_ : gesture_.committed_before;
  auto tiled = TileSelectedWindows(base, windows, host_viewport_, policy_);
  if (!tiled.value) {
    notice_ = std::move(tiled.error);
    return false;
  }
  const auto before = CaptureMotion(now);
  Cancel(now);
  tap_.OtherInput();
  notice_.clear();
  Remember(layout_);
  layout_ = std::move(*tiled.value);
  ChangeMode(Mode::kMultitask, now, &before);
  return true;
}
WindowTilingResult CanvasEngine::TileStackLayout(const Layout& base, Id card) const {
  return TileStackInPane(base, card, host_viewport_, policy_,
                         AllocateCanvasViewport(host_viewport_, Mode::kMap).bounds);
}
bool CanvasEngine::PerformTileStack(Id window, double now) {
  if (!std::isfinite(now)) return false;
  const auto& base = gesture_.kind == GestureKind::kIdle
                         ? layout_ : gesture_.committed_before;
  const auto* card = WindowCard(base, window);
  if (!card || Top(*card) != window) return false;
  auto tiled = TileStackLayout(base, card->id);
  // An offered command is handled even if it cannot commit. Leave the open
  // spread, active pane, gesture and history intact so it can explain why.
  if (!tiled.value) {
    notice_ = std::move(tiled.error);
    return true;
  }
  const auto before = CaptureMotion(now);
  Cancel(now);
  tap_.OtherInput();
  notice_.clear();
  Remember(layout_);
  layout_ = std::move(*tiled.value);
  Reconcile();
  StartMotion(before, MotionReason::kTile, now);
  return true;
}
void CanvasEngine::Remember(const Layout& l) {
  if (history_owner_ == HistoryOwner::kWorkspace) return;
  undo_.push_back(l);
  if (undo_.size() > 100) undo_.erase(undo_.begin());
  redo_.clear();
}
void CanvasEngine::Reconcile(bool cancelled_native_gesture) {
  const auto allocate = [&] {
    const auto result = AllocateCanvasViewport(host_viewport_, layout_.mode);
    viewport_ = result.bounds;
    viewport_feasible_ = result.feasible;
  };
  allocate();
  if (!policy_.linking_enabled) layout_.map_docks.clear();
  if (layout_.cards.empty()) {
    layout_.mode = Mode::kMap;
    layout_.active = 0;
    layout_.tree.reset();
  } else if (!FindCard(layout_, layout_.active))
    layout_.active = layout_.cards.front().id;
  if (layout_.mode == Mode::kFocus)
    if (const auto* group = FindMapDock(layout_, layout_.active))
      if (!PlaceMapDock(layout_, *group, viewport_, policy_).feasible) {
        layout_.mode = Mode::kMap;
        notice_ =
            "This linked set needs a larger working area. The links are "
            "retained in Map.";
      }
  if (layout_.mode == Mode::kMultitask && layout_.tree &&
      !layout_.map_docks.empty()) {
    bool missing = false;
    for (const auto& card : layout_.cards)
      if (FindLeaf(*layout_.tree, card.id)) {
        if (const auto* group = FindMapDock(layout_, card.id)) {
          const auto* node = FindTile(*layout_.tree, group->id);
          auto expected = MapDockMembers(layout_, *group);
          std::vector<Id> actual;
          std::function<void(const Tile&)> collect = [&](const Tile& t) {
            if (t.leaf()) actual.push_back(t.card);
            for (const auto& child : t.children) collect(child);
          };
          if (node) collect(*node);
          std::sort(expected.begin(), expected.end());
          std::sort(actual.begin(), actual.end());
          missing |= !node || actual != expected;
        }
      }
    if (missing) {
      std::vector<Id> selected;
      for (const auto& card : layout_.cards)
        if (FindLeaf(*layout_.tree, card.id)) selected.push_back(card.id);
      if (auto tree = BuildWorkspaceTiles(layout_, selected, viewport_, policy_,
                                          &layout_.next_id))
        layout_.tree = std::move(tree);
      else {
        layout_.mode = Mode::kMap;
        notice_ = "The linked group needs a larger working area.";
      }
    }
  }
  if (layout_.mode == Mode::kMultitask && layout_.tree &&
      !FindLeaf(*layout_.tree, layout_.active)) {
    const auto panes = PlaceTree(*layout_.tree, viewport_, policy_, 1,
                                  MultitaskSpacing(policy_)).panes;
    if (!panes.empty()) layout_.active = panes.front().card;
  }
  if (layout_.mode == Mode::kMultitask &&
      (!layout_.tree ||
       !PlaceTree(*layout_.tree, viewport_, policy_, 1, MultitaskSpacing(policy_))
            .feasible)) {
    layout_.mode = Mode::kMap;
    notice_ = "This tile layout needs a larger window. The layout is retained.";
  }
  allocate();  // Infeasible Focus/Multitask can have fallen back to Map.
  // Divider focus belongs to a split that Multitask still shows.
  if (focused_divider_ &&
      (layout_.mode != Mode::kMultitask || !layout_.tree ||
       !MeasureSplit(*layout_.tree, focused_divider_, viewport_, policy_)))
    focused_divider_ = 0;
  std::erase_if(map_page_shapes_, [&](const auto& entry) {
    const auto& [window, shape] = entry;
    const auto* card = WindowCard(layout_, window);
    return !card || card->id != shape.card ||
        card->bounds.width != shape.slot_width ||
        card->bounds.height != shape.slot_height;
  });
  if (!FinishNativeGesture(cancelled_native_gesture) && !native_refit_.empty()) {
    const auto refitting = native_refit_;
    AdoptNativeExtents(&refitting);
    RefreshNativeGeometry();
  }
  ReconcileNativeResizeIntents();
  RefreshStackTilingOffers();
  ReconcileSurfaces();
  if (divider_resize_reference_ &&
      (layout_.cards != divider_resize_reference_->accepted.cards ||
       layout_.tree != divider_resize_reference_->accepted.tree ||
       layout_.map_docks != divider_resize_reference_->accepted.map_docks ||
       host_viewport_ != divider_resize_reference_->host))
    divider_resize_reference_.reset();
}
void CanvasEngine::RefreshStackTilingOffers() {
  stack_tilings_.clear();
  if (layout_.mode != Mode::kMultitask || !layout_.tree) return;
  for (const auto& card : layout_.cards) {
    if (card.windows.size() > 1 && FindLeaf(*layout_.tree, card.id)) {
      stack_tilings_.emplace(
          card.id, TileStackLayout(layout_, card.id).value.has_value());
    }
  }
}
void CanvasEngine::ReconcileSurfaces(bool retry_unavailable) {
  if (policy_.live_map) {
    surfaces_.Reconcile(layout_, retry_unavailable);
    return;
  }
  const auto* card = gesture_.kind == GestureKind::kMapResize && gesture_.resized &&
      layout_.mode == Mode::kMap ? FindCard(layout_, gesture_.card) : nullptr;
  surfaces_.SetInteraction(card ? Top(*card) : 0);
  // The viewport each Map window's page lays out at, to tell a capture made
  // at that size from one of a page shaped for Focus or Multitask.
  std::map<Id, Bounds> extents;
  if (layout_.mode == Mode::kMap)
    for (const auto& sample : DestinationFrame(0).samples)
      extents[sample.window] = sample.content_extent;
  surfaces_.SetMapExtents(std::move(extents));
  surfaces_.Reconcile(layout_, retry_unavailable);
}
void CanvasEngine::UpdateMapSurfaces(double now) {
  const auto page_visible = [&](const MotionSample& sample) {
    auto page = sample;
    page.bounds = MotionSampleContentBounds(sample, Mode::kMap, policy_);
    return MotionSampleVisible(page, viewport_);
  };
  if (policy_.live_map) {
    if (layout_.mode != Mode::kMap) return;
    std::set<Id> visible;
    for (const auto& sample : Present(now).samples)
      if (sample.role == MotionRole::kPane && page_visible(sample))
        visible.insert(sample.window);
    surfaces_.SetMapVisibility(layout_, std::move(visible));
    return;
  }
  // Captures wait for a settled Map: no gesture, motion, glide or wheel.
  if (layout_.mode != Mode::kMap || animating(now) ||
      gesture_.kind != GestureKind::kIdle) {
    surfaces_.MapUnsettled();
    return;
  }
  std::set<Id> visible;
  for (const auto& sample : DestinationFrame(now).samples)
    if (page_visible(sample)) visible.insert(sample.window);
  surfaces_.MapSettled(std::move(visible));
}
bool CanvasEngine::ExplainsMissingPreview(Id window, double now) const {
  if (layout_.mode != Mode::kMap || !surfaces_.SampleUnavailable(window))
    return false;
  const bool transition = motion_.generation && motion_.source.mode != Mode::kMap &&
      (motion_.waiting || now < motion_.start_ms + motion_.duration_ms);
  return !transition;
}
void CanvasEngine::SetViewport(Bounds v, double now, Bounds map_hud) {
  const auto sync = SyncOnReturn(now);
  const auto finite = [](Bounds r) {
    return std::isfinite(r.x) && std::isfinite(r.y) &&
        std::isfinite(r.width) && std::isfinite(r.height) &&
        std::isfinite(r.right()) && std::isfinite(r.bottom());
  };
  if (!finite(v) || v.width <= 0 || v.height <= 0 || !finite(map_hud) ||
      map_hud.width < 0 || map_hud.height < 0) return;
  // The HUD only filters presses; it never moves the band.
  map_hud_ = map_hud;
  if (v == host_viewport_) return;
  Cancel(now);
  motion_ = {};
  observed_frame_.reset();
  pending_motion_origin_.reset();
  host_viewport_ = v;
  Reconcile();
}
void CanvasEngine::ChangeMode(Mode mode, double now, const MotionStart* start,
                              MotionReason reason) {
  const auto before=start ? *start : CaptureMotion(now);
  const Id requested_active = layout_.active;
  Cancel(now);
  // Cancel reconciles the old working set. That must not replace an explicit
  // target outside its split tree before the requested Focus mode is applied.
  if (FindCard(layout_, requested_active)) layout_.active = requested_active;
  // The pages Focus or Multitask shows, at the sizes they are laid out at.
  const bool leaving = mode == Mode::kMap && layout_.mode != Mode::kMap;
  const auto shown = leaving ? StaticMotionFrame(layout_, viewport_, policy_, now)
                             : MotionFrame{};
  if (leaving) {
    layout_.return_mode = layout_.mode;
    for (const auto& card : layout_.cards) {
      for (Id window : card.windows) {
        if (native_geometry_.IsNative(window))
          native_geometry_.DiscardPending(window);
      }
    }
  }
  layout_.mode = mode;
  if (mode != Mode::kMap) {
    StopCameraPan();
    layout_.camera_y = 0;
  }
  if (leaving || mode != Mode::kMap) map_page_shapes_.clear();
  if (mode == Mode::kMap) {
    if (leaving) {
      const double ceiling = MapMaxCardHeight(policy_);
      const auto oversized = [&](const Card& card) {
        return card.bounds.height > ceiling + 1e-6;
      };
      if (std::any_of(layout_.cards.begin(), layout_.cards.end(), oversized)) {
        // Repack a previously authored tall tile as one group, keeping its
        // shared edges and page aspect. Impossible packs retain their slots;
        // a legacy oversize card still gets shortened on Map entry.
        const auto map_viewport =
            AllocateCanvasViewport(host_viewport_, Mode::kMap).bounds;
        layout_.cards = MapAfterMultitaskEdit(
            layout_, layout_.cards, viewport_, policy_, map_viewport,
            layout_.tree ? &*layout_.tree : nullptr);
        for (auto& card : layout_.cards) {
          if (!oversized(card)) continue;
          const double scale = ceiling / card.bounds.height;
          card.bounds.width = std::max(policy_.map_min_width,
                                       card.bounds.width * scale);
          card.bounds.height = ceiling;
        }
      }
    }
    layout_.cards = RepairMapGroups(layout_, 0, policy_.map_gap);
    if (leaving) {
      // Keep the Blink viewport this mode laid each page out at. In Map a
      // retained sample is fitted into its saved slot; a live page keeps the
      // width and takes the slot's shape (MapPageExtent). A mode change alone
      // must not rewrite the size or position the user chose.
      for (const auto& sample : shown.samples) {
        if (sample.role != MotionRole::kPane ||
            sample.content_extent.width <= 0 ||
            sample.content_extent.height <= 0 ||
            FindMapDock(layout_, sample.card))
          continue;
        if (const auto* card = FindCard(layout_, sample.card))
          map_page_shapes_.emplace(
              sample.window, MapPageShape{card->id, card->bounds.width,
                                        card->bounds.height, sample.content_extent});
      }
    }
  }
  Reconcile();
  StartMotion(before, reason, now);
}
void CanvasEngine::RestoreHistory(std::vector<Layout>& from,
                                  std::vector<Layout>& into,double now) {
  const auto before=CaptureMotion(now);
  Cancel(now);
  if (from.empty()) return;
  auto next = RestoreLiveLayout(from.back(), layout_, policy_);
  if (!next) {
    notice_ = "Canvas identity allocation is exhausted; history is unchanged.";
    return;
  }
  from.pop_back();
  into.push_back(layout_);
  layout_ = std::move(*next);
  divider_resize_reference_.reset();
  motion_ = {};
  Reconcile();
  StartMotion(before,MotionReason::kUndo,now);
}
void CanvasEngine::SetReducedMotion(bool reduced, double now) {
  if (policy_.reduced_motion == reduced) return;
  policy_.reduced_motion = reduced;
  if (!reduced) return;
  const auto sync = SyncOnReturn(now);
  if (glide_) layout_.camera_x = glide_->x.to;
  if (vertical_returning_ || wheel_last_ms_ >= 0) layout_.camera_y = 0;
  StopCameraPan();
  EndMotionEarly();
}
void CanvasEngine::Perform(Action a, double now) {
  if (a == Action::kToggleMotion) {
    SetReducedMotion(!policy_.reduced_motion, now);
    return;
  }
  const auto sync = SyncOnReturn(now);
  if (a == Action::kTileStack) {
    PerformTileStack(active_window(), now);
    return;
  }
  last_input_ms_=now;
  const auto before=CaptureMotion(now);
  if (gesture_.kind == GestureKind::kStackDrag ||
      gesture_.kind == GestureKind::kStackScroll) Cancel(now);
  tap_.OtherInput();
  notice_.clear();
  if (a == Action::kStackSpread) {
    ToggleStackSpread(layout_.active, now);
    return;
  }
  spread_card_ = 0;
  if (a == Action::kUnlink) {
    Cancel();
    if (const auto* dock = FindMapDock(layout_, layout_.active)) {
      auto draft = layout_;
      if (UnlinkMapDock(draft, dock->id, policy_, layout_.active)) {
        Remember(layout_);
        layout_ = std::move(draft);
        Reconcile();
        StartMotion(before,MotionReason::kUnlink,now);
      }
    }
    return;
  }
  if (a == Action::kMap) {
    if (layout_.mode == Mode::kMap) {
      if (!layout_.cards.empty()) ChangeMode(layout_.return_mode, now,&before);
    } else
      ChangeMode(Mode::kMap, now,&before);
    return;
  }
  if (a == Action::kFocus) {
    if (active_window()) ChangeMode(Mode::kFocus, now,&before);
    return;
  }
  if (a == Action::kReturn) {
    if (layout_.tree) ChangeMode(Mode::kMultitask, now,&before);
    return;
  }
  if (a == Action::kTileAll) {
    Cancel();
    Id ids = layout_.next_id;
    std::vector<Id> selected;
    for (const auto& card : layout_.cards) selected.push_back(card.id);
    auto tree =
        BuildWorkspaceTiles(layout_, selected, host_viewport_, policy_, &ids);
    if (!tree) {
      notice_ =
          "These windows cannot fit usable panes. Resize the app or select "
          "fewer cards.";
      return;
    }
    Remember(layout_);
    layout_.tree = std::move(tree);
    layout_.next_id = ids;
    ChangeMode(layout_.cards.size() == 1 ? Mode::kFocus : Mode::kMultitask,
               now,&before);
    return;
  }
  if (a == Action::kUndo) {
    if (history_owner_ == HistoryOwner::kWorkspace) {
      Cancel(now);
      effects_.push_back({EffectKind::kUndo});
      return;
    }
    RestoreHistory(undo_, redo_,now);
    return;
  }
  if (a == Action::kRedo) {
    if (history_owner_ == HistoryOwner::kWorkspace) {
      Cancel(now);
      effects_.push_back({EffectKind::kRedo});
      return;
    }
    RestoreHistory(redo_, undo_,now);
    return;
  }
  if (a == Action::kNextStack) {
    Cancel();
    if (auto* c = FindCard(layout_, layout_.active);
        c && c->windows.size() > 1) {
      Remember(layout_);
      std::rotate(c->windows.begin(), c->windows.end() - 1, c->windows.end());
      Reconcile();
      StartMotion(before,MotionReason::kStack,now);
    }
    return;
  }
  if (a == Action::kNew || a == Action::kChild ||
      a == Action::kBackgroundChild) {
    effects_.push_back({EffectKind::kCreateWindow,
                        a == Action::kNew ? 0 : active_window(),
                        a == Action::kBackgroundChild});
    return;
  }
  if (a == Action::kClose) {
    if (active_window())
      effects_.push_back({EffectKind::kCloseWindow, active_window(), false});
    return;
  }
  if (a == Action::kNavigate) {
    if (active_window())
      effects_.push_back({EffectKind::kNavigate, active_window(), false});
    return;
  }
  effects_.push_back(
      {a == Action::kSave ? EffectKind::kSave : EffectKind::kLoad, 0, false});
}
void CanvasEngine::SetStackContexts(StackContexts contexts, double now) {
  const auto sync = SyncOnReturn(now);
  stack_contexts_ = std::move(contexts);
  if (gesture_.kind == GestureKind::kMapMove && gesture_.moved && gesture_.floating)
    gesture_.drop = PreviewMapMerge(gesture_.card, gesture_.current);
  else if (gesture_.moved && (gesture_.kind == GestureKind::kTileDrag ||
                             gesture_.kind == GestureKind::kStackDrag))
    gesture_.drop = PreviewDragDrop(now);
  // A target the new values re-offer or withdraw appears or goes at `now`,
  // where the pointer last was.
}
Drop CanvasEngine::PreviewMapMerge(Id source, Point p) const {
  const auto* from = FindCard(layout_, source);
  if (!from || layout_.mode != Mode::kMap) return {};
  // Only a pointer on the canvas names a target: a culled card's title lies
  // outside the window, and the Map HUD floats above the cards.
  if (!viewport_.contains(p) || map_hud_.contains(p)) return {};
  for (const auto& card : layout_.cards) {
    if (card.id == source) continue;
    const auto bounds = ProjectMapCard(card.bounds, viewport_,
        layout_.camera_x, layout_.camera_y,
        MapCardInset(card.bounds, viewport_, policy_, card.windows.size()));
    const auto title = MotionHitRegions(bounds, Mode::kMap, policy_).title;
    if (title.contains(p) && SameStackContext(stack_contexts_, *from, card)) {
      auto draft = layout_;
      return {card.id, DropZone::kStack, title,
              MergeStacks(draft, source, card.id, stack_contexts_, policy_)};
    }
  }
  return {};
}
void CanvasEngine::ToggleStackSpread(Id id, double now) {
  const Id previous = spread_card_;
  spread_card_ = 0;
  const auto* card = FindCard(layout_, id);
  // Only a stack spreads; a single window has nothing to show.
  if (previous == id || !card || card->windows.size() < 2) return;
  const auto shown = Project(now);
  const auto pane = std::find_if(shown.cards.begin(), shown.cards.end(),
                                  [id](const auto& c) {
                                    return c.card == id && !c.retiring;
                                  });
  if (pane == shown.cards.end()) return;
  spread_card_ = id;
  ++spread_generation_;
  spread_highlight_ = Top(*card);
  // Open at the current top's title and preview strip. Scroll is immediate;
  // the opening offsets still spring out from the tucked stack.
  spread_scroll_ = RevealSpreadMember(
      *card, ProjectStackSpread(*card, pane->bounds, viewport_, 0, policy_),
      spread_highlight_, policy_);
  spread_scrolls_[id] = {{spread_scroll_, spread_scroll_, 0}, now, 0,
                         MotionCurve::kSettlingSpring};
  lifted_ = 0;
}
void CanvasEngine::ScrubSpread(const StackSpread& spread, Point pointer, double now) {
  const double travel = spread.track.height - spread.thumb.height;
  spread_scroll_ = travel > 0
                       ? std::clamp((pointer.y - spread.track.y - spread.thumb.height / 2) /
                                        travel, 0.0, 1.0) * spread.max_scroll
                       : 0;
  spread_scrolls_[spread.card] = {{spread_scroll_, spread_scroll_, 0}, now, 0,
                                  MotionCurve::kSettlingSpring};
  lifted_ = 0;
}
CanvasEngine::SpreadBasis CanvasEngine::CurrentBasis(const Card& card,
                                                     bool open) const {
  const auto* live = FindCard(layout_, card.id);
  const bool flush = layout_.mode == Mode::kMap && live && MapDockCoversBelow(layout_, *live);
  return {card.id, open, card.windows, spread_scroll_, layout_.mode, viewport_, flush,
          open ? spread_generation_ : 0};
}
std::map<Id, Bounds> CanvasEngine::SpreadRest(const SpreadBasis& basis,
                                              Bounds pane) const {
  Card card;
  card.id = basis.card;
  card.windows = basis.order;
  std::map<Id, Bounds> rest;
  if (basis.open) {
    const auto spread = ProjectStackSpread(card, pane, basis.viewport,
                                            basis.scroll, policy_);
    if (spread.bounds.width <= 0) return rest;
    // Keep offsets for every member, including those scrolling into view.
    for (std::size_t i = 0; i < card.windows.size(); ++i)
      rest[card.windows[i]] = {spread.bounds.x,
                               spread.bounds.y + i * spread.step - basis.scroll,
                               spread.bounds.width, pane.height};
  } else {
    for (std::size_t i = 0; i < card.windows.size(); ++i)
      rest[card.windows[i]] =
          basis.flush ? pane : TuckedPlace(pane, card.windows.size() - 1 - i,
                                           basis.mode, basis.viewport, policy_);
  }
  return rest;
}
bool CanvasEngine::SpreadMoving(double now) const {
  for (const auto& [window, axes] : spread_offsets_)
    for (const auto& axis : axes)
      if (ChannelMoving(axis, now)) return true;
  for (const auto& [window, lift] : lifts_)
    if (ChannelMoving(lift, now)) return true;
  for (const auto& [window, face] : faces_)
    if (ChannelMoving(face, now)) return true;
  for (const auto& [card, scroll] : spread_scrolls_)
    if (ChannelMoving(scroll, now)) return true;
  return false;
}
double CanvasEngine::ShownScroll(Id card, double now) const {
  if (const auto it = spread_scrolls_.find(card); it != spread_scrolls_.end())
    return SampleChannel(it->second, now).value;
  if (const auto it = spreads_shown_.find(card); it != spreads_shown_.end())
    return it->second.scroll;
  return spread_scroll_;
}
bool CanvasEngine::StackMoving(const SpreadBasis& basis, double now) const {
  now = basis.SampleTime(now);
  for (Id window : basis.order) {
    if (const auto it = spread_offsets_.find(window); it != spread_offsets_.end())
      for (const auto& axis : it->second)
        if (ChannelMoving(axis, now)) return true;
    if (const auto it = lifts_.find(window);
        it != lifts_.end() && ChannelMoving(it->second, now)) return true;
    if (const auto it = faces_.find(window);
        it != faces_.end() && ChannelMoving(it->second, now)) return true;
  }
  return false;
}
bool CanvasEngine::PresentationMoving(double now) const {
  if (SpreadMoving(now)) return true;
  if (PaneBarsMoving(now)) return true;
  for (const auto& [card, dim] : dims_)
    if (ChannelMoving(dim, now)) return true;
  for (const auto& [card, bounds] : selection_preview_channels_)
    for (const auto& axis : bounds)
      if (ChannelMoving(axis, now)) return true;
  for (const auto& slide : drop_slide_)
    if (ChannelMoving(slide, now)) return true;
  for (const auto& slide : drop_target_slide_)
    if (ChannelMoving(slide, now)) return true;
  return ChannelMoving(drop_appear_, now) || ChannelMoving(drop_reveal_, now) ||
         ChannelMoving(ghost_outline_, now);
}
double CanvasEngine::DimTarget(Id card) const {
  bool dim = spread_card_ && card != spread_card_;
  if (gesture_.moved) {
    // A pick spotlights the cards it touches (none dims them all), a divider
    // drag the panes it moves, and a title drag its own window and its target.
    if (gesture_.kind == GestureKind::kSelection)
      dim |= std::find(gesture_.selection.begin(), gesture_.selection.end(), card) ==
             gesture_.selection.end();
    if (gesture_.kind == GestureKind::kDivider && layout_.tree)
      if (const auto* split = FindTile(*layout_.tree, gesture_.node))
        dim |= !FindLeaf(*split, card);
    if (gesture_.kind == GestureKind::kTileDrag)
      dim |= card != gesture_.card &&
             !(gesture_.drop.valid && card == gesture_.drop.card);
  }
  return dim ? policy_.dim_opacity : 1;
}
double CanvasEngine::Dim(Id card, double now) const {
  const auto it = dims_.find(card);
  return it == dims_.end() ? 1 : SampleOpacity(it->second, now);
}
SelectionOutcome CanvasEngine::OutcomeForSelection(const Gesture& gesture) {
  if (gesture.selection.empty()) return SelectionOutcome::kNone;
  if (!gesture.selection_tree) return SelectionOutcome::kTooMany;
  return gesture.selection.size() == 1 ? SelectionOutcome::kFocus
                                       : SelectionOutcome::kTile;
}

void CanvasEngine::RetargetSelectionPreview(double now) {
  decltype(selection_preview_channels_) next;
  if (gesture_.selection_tree) {
    const auto layout = PlaceTree(*gesture_.selection_tree, host_viewport_, policy_);
    const double duration = policy_.reduced_motion ? 0 : policy_.motion_ms;
    for (const auto& pane : layout.panes) {
      const auto& box = pane.bounds;
      const std::array to{box.x, box.y, box.width, box.height};
      const auto previous = selection_preview_channels_.find(pane.card);
      auto& axes = next[pane.card];
      if (previous != selection_preview_channels_.end()) {
        axes = previous->second;
        for (std::size_t i = 0; i < to.size(); ++i)
          RetargetChannel(axes[i], to[i], now, duration, MotionCurve::kSettlingSpring);
      } else {
        for (std::size_t i = 0; i < to.size(); ++i)
          axes[i] = {{to[i], to[i], 0}, now, 0, MotionCurve::kSettlingSpring};
      }
    }
  }
  selection_preview_channels_ = std::move(next);
}

Drop CanvasEngine::ShownDrop() const {
  if (!gesture_.moved || !gesture_.drop.valid) return {};
  const bool pulled = gesture_.kind == GestureKind::kStackDrag && !spread_card_;
  if (gesture_.kind != GestureKind::kTileDrag && !pulled &&
      gesture_.kind != GestureKind::kMapMove) return {};
  return gesture_.drop;
}
Bounds CanvasEngine::DropTargetBox(const Drop& drop) const {
  const double inset = policy_.drop_target_inset;
  const double left = drop.zone == DropZone::kRight ? 0 : inset;
  const double right = drop.zone == DropZone::kLeft ? 0 : inset;
  const double top = drop.zone == DropZone::kBottom ? 0 : inset;
  const double bottom = drop.zone == DropZone::kTop ? 0 : inset;
  const Bounds& box = drop.highlight;
  return {box.x + left, box.y + top,
          std::max(0.0, box.width - left - right),
          std::max(0.0, box.height - top - bottom)};
}
bool CanvasEngine::Ghosting() const {
  return gesture_.moved && (gesture_.kind == GestureKind::kTileDrag ||
                            (gesture_.kind == GestureKind::kStackDrag && !spread_card_));
}
Bounds CanvasEngine::GhostAt(Point p) const {
  return {p.x - policy_.ghost_width / 2, p.y - policy_.ghost_pointer_offset,
          policy_.ghost_width, policy_.ghost_height};
}
MotionChannel CanvasEngine::PaneBarDropAt(const PaneBar& bar, double now) const {
  auto drop = bar.drop;
  if (bar.deadline && now >= *bar.deadline) {
    const double duration = policy_.reduced_motion ? 0
        : bar.wanted ? policy_.motion_ms : policy_.motion_fast_ms;
    RetargetChannel(drop, bar.wanted ? 1 : 0, *bar.deadline, duration,
                    bar.wanted ? MotionCurve::kSettlingSpring : MotionCurve::kEase);
  }
  return drop;
}

HairlinePhase CanvasEngine::PaneBarPhase(Id card, double now) const {
  const auto bar = pane_bars_.find(card);
  if (bar == pane_bars_.end()) return {};
  const auto drop = PaneBarDropAt(bar->second, now);
  return {drop.track.to == 1, std::max(0.0, SampleChannel(drop, now).value)};
}

bool CanvasEngine::PaneBarsMoving(double now) const {
  return layout_.mode == Mode::kMultitask &&
      std::ranges::any_of(pane_bars_, [&](const auto& entry) {
        const auto& bar = entry.second;
        return (bar.deadline && now < *bar.deadline) ||
            ChannelMoving(PaneBarDropAt(bar, now), now);
      });
}

bool CanvasEngine::CanHoldHairlinePose(const MotionFrame& applied, double now) const {
  if (layout_.mode != Mode::kMultitask || !policy_.hairline_title_bars) return true;
  return !PaneBarsMoving(now) &&
      std::ranges::all_of(applied.samples, [&](const auto& sample) {
        return sample.role == MotionRole::kDrag ||
            sample.hairline == PaneBarPhase(sample.card, now);
      });
}

void CanvasEngine::SyncPaneBars(double now) {
  if (!policy_.hairline_title_bars || layout_.mode != Mode::kMultitask || !layout_.tree) {
    pane_bars_.clear();
    return;
  }
  auto panes = LayoutPlacements(layout_, viewport_, policy_);
  const auto native_presentation = native_snapshot_ ? std::optional(Project(now)) : std::nullopt;
  if (native_presentation) {
    panes.clear();
    for (const auto& card : native_presentation->cards)
      if (!card.retiring) panes.push_back({card.card, card.bounds});
  }
  const bool dragging = gesture_.moved && (gesture_.kind == GestureKind::kTileDrag ||
      (gesture_.kind == GestureKind::kStackDrag && !spread_card_));
  const auto* target = dragging && pane_pointer_
                           ? PaneAt(panes, *pane_pointer_, policy_)
                           : nullptr;
  Id hovered = 0;
  if (target) {
    hovered = target->card;
    if (!target->bounds.contains(*pane_pointer_) && gesture_.drop.valid)
      hovered = gesture_.drop.card;
  }
  std::map<Id, PaneBar> next;
  for (const auto& pane : panes) {
    auto& bar = next[pane.card];
    if (const auto old = pane_bars_.find(pane.card); old != pane_bars_.end())
      bar = old->second;
    bar.drop = PaneBarDropAt(bar, now);
    if (bar.deadline && now >= *bar.deadline) bar.deadline.reset();

    const auto* owner = FindCard(layout_, pane.card);
    const Id window = owner ? Top(*owner) : 0;
    bool wanted = window && (window == focused_pane_window_ || window == menu_pane_window_);
    if (hovered == pane.card &&
        (gesture_.kind == GestureKind::kStackDrag || gesture_.card != pane.card))
      wanted = true;
    if (pane_pointer_ && gesture_.kind == GestureKind::kIdle && pane.bounds.contains(*pane_pointer_)) {
      const auto shown = MotionHairlineBar(pane.bounds, policy_, bar.drop.track.to == 1,
                                           SampleChannel(bar.drop, now).value);
      if (native_presentation && native_geometry_.IsNative(window)) {
        const auto shown_card = std::ranges::find(native_presentation->cards, window, &PresentedCard::window);
        wanted |= shown_card != native_presentation->cards.end() && NativeChromeInputHit(*shown_card, *pane_pointer_);
      } else wanted |= shown.strip.contains(*pane_pointer_) || shown.tab.contains(*pane_pointer_) ||
                       shown.bar.contains(*pane_pointer_);
    }
    if (wanted != bar.wanted) {
      bar.wanted = wanted;
      bar.deadline.reset();
      if (bar.drop.track.to != (wanted ? 1 : 0))
        bar.deadline = now + (wanted ? policy_.hairline_intent_ms : policy_.hairline_fold_ms);
    }
    if (policy_.reduced_motion && ChannelMoving(bar.drop, now))
      RetargetChannel(bar.drop, bar.drop.track.to, now, 0, bar.drop.curve);
  }
  pane_bars_ = std::move(next);
}

Drop CanvasEngine::PreviewDragDrop(double now) const {
  std::map<Id, double> bar_drops;
  if (policy_.hairline_title_bars) {
    for (const auto& [card, bar] : pane_bars_)
      bar_drops.emplace(card, SampleChannel(PaneBarDropAt(bar, now), now).value);
  }
  if (gesture_.kind == GestureKind::kStackDrag) {
    return PreviewStackDrop(
        layout_, gesture_.card, gesture_.window, gesture_.current, viewport_,
        policy_, AllocateCanvasViewport(host_viewport_, Mode::kMap).bounds,
        gesture_.drop, stack_contexts_, bar_drops);
  }
  return PreviewDrop(layout_, gesture_.card, gesture_.current, viewport_, policy_,
                     gesture_.drop, stack_contexts_, bar_drops);
}

void CanvasEngine::PointerLeave(double now) {
  const auto sync = SyncOnReturn(now);
  pane_pointer_.reset();
}

void CanvasEngine::FocusPane(Id window, double now) {
  const auto sync = SyncOnReturn(now);
  focused_pane_window_ = window;
}

void CanvasEngine::OpenWindowMenu(Id window, double now) {
  const auto sync = SyncOnReturn(now);
  menu_pane_window_ = window;
}

void CanvasEngine::SyncPresentationMotion(double now) {
  SyncPaneBars(now);
  if (policy_.hairline_title_bars && layout_.mode == Mode::kMultitask &&
      gesture_.moved && (gesture_.kind == GestureKind::kTileDrag ||
                         gesture_.kind == GestureKind::kStackDrag))
    gesture_.drop = PreviewDragDrop(now);
  SyncSpreadMotion(now);
  SyncFadeMotion(now);
  if (gesture_.kind != GestureKind::kSelection) {
    selection_preview_channels_.clear();
  } else if (policy_.reduced_motion) {
    for (auto& [card, axes] : selection_preview_channels_)
      for (auto& axis : axes)
        RetargetChannel(axis, axis.track.to, now, 0, axis.curve);
  }
}
// The fades and the drop target, all on the ease over motion_fast_ms.
void CanvasEngine::SyncFadeMotion(double now) {
  const double fast = policy_.reduced_motion ? 0 : policy_.motion_fast_ms;
  // Dimming: an opacity channel per card, independent of geometry motion.
  std::vector<Id> cards;
  for (const auto& c : layout_.cards) cards.push_back(c.id);
  MotionChannel undimmed;
  undimmed.track = {1, 1, 0};
  SyncChannels(dims_, cards, undimmed, [&](Id card, MotionChannel& dim) {
    RetargetChannel(dim, DimTarget(card), now, fast, MotionCurve::kEase);
  });
  // The drop target appears where it is, and slides when another target takes
  // over; its rectangle only follows the pointer where the target is the same.
  const Drop drop = ShownDrop();
  if (!drop.valid) {
    drop_shown_ = false;
    drop_slide_ = {};
    drop_target_slide_ = {};
    drop_appear_ = {};
  } else {
    const bool same_target = drop_shown_ && drop.card == drop_card_ && drop.zone == drop_zone_;
    const auto retarget = [&](std::array<MotionChannel, 4>& channels,
                              Bounds box) {
      const std::array to{box.x, box.y, box.width, box.height};
      for (std::size_t i = 0; i < to.size(); ++i) {
        auto& slide = channels[i];
        if (!drop_shown_ || (same_target && !ChannelMoving(slide, now)))
          slide = {{to[i], to[i], 0, false}, now, 0, MotionCurve::kEase};
        else
          RetargetChannel(slide, to[i], now, fast, MotionCurve::kEase,
                          same_target ? to[i] - slide.track.to : 0);
      }
    };
    retarget(drop_slide_, drop.highlight);
    retarget(drop_target_slide_, DropTargetBox(drop));
    // It fades in from nothing where it appears; retargeted on every sync, a
    // fade in flight jumps to its end under reduced motion.
    if (!drop_shown_) drop_appear_ = {};
    RetargetChannel(drop_appear_, 1, now, fast, MotionCurve::kEase);
    drop_shown_ = true;
    drop_card_ = drop.card;
    drop_zone_ = drop.zone;
  }
  // A stack-onto target's preview edge fades in from nothing.
  const bool stacking = drop.valid && drop.zone == DropZone::kStack;
  if (!stacking || drop_reveal_card_ != drop.card) {
    drop_reveal_ = {};
    drop_reveal_card_ = stacking ? drop.card : 0;
  }
  if (stacking) RetargetChannel(drop_reveal_, 1, now, fast, MotionCurve::kEase);
  // The ghost gains its outline over a target that takes it, and loses it as
  // that goes; one that appears starts without, whatever the last was fading
  // out of.
  if (Ghosting() && !ghosting_) ghost_outline_ = {};
  ghosting_ = Ghosting();
  RetargetChannel(ghost_outline_,
                  drop.valid && drop.zone != DropZone::kNone ? 1 : 0, now, fast,
                  MotionCurve::kEase);
}
void CanvasEngine::SyncSpreadMotion(double now) {
  for (auto& [id, basis] : spreads_shown_) {
    if (!basis.promotion_wait ||
        (motion_.waiting && motion_.generation == basis.promotion_wait->generation &&
         spread_card_ != id)) {
      continue;
    }
    // Resume this gather from the pose held at promotion. Older gathers keep
    // their own clocks, including when the pane handoff times out or reverses.
    const double elapsed = std::max(0.0, now - basis.promotion_wait->time_ms);
    for (Id window : basis.order) {
      if (auto axes = spread_offsets_.find(window); axes != spread_offsets_.end())
        for (auto& axis : axes->second) axis.start_ms += elapsed;
      if (auto lift = lifts_.find(window); lift != lifts_.end())
        lift->second.start_ms += elapsed;
      if (auto face = faces_.find(window); face != faces_.end())
        face->second.start_ms += elapsed;
    }
    basis.promotion_wait.reset();
  }
  std::erase_if(spreads_shown_, [&](const auto& entry) {
    return !entry.second.open && !StackMoving(entry.second, now);
  });
  if (!spread_card_ && spreads_shown_.empty()) {
    spread_offsets_.clear();
    lifts_.clear();
    faces_.clear();
    spread_scrolls_.clear();
    lifted_ = 0;
    return;
  }
  const double duration = policy_.reduced_motion ? 0 : policy_.motion_ms;
  const double fast = policy_.reduced_motion ? 0 : policy_.motion_fast_ms;
  std::vector<Id> ids;
  for (const auto& [id, basis] : spreads_shown_) ids.push_back(id);
  if (spread_card_ && !spreads_shown_.contains(spread_card_)) ids.push_back(spread_card_);
  const auto presented = Project(now).cards;
  std::map<Id, SpreadBasis> bases;
  std::map<Id, std::array<MotionChannel, 4>> offsets;
  std::map<Id, MotionChannel> lifts, faces, scrolls;
  for (Id id : ids) {
    const bool open = id == spread_card_;
    const auto* card = FindCard(layout_, id);
    const auto* anchor = card && card->windows.size() > 1
                             ? SpreadAnchor(presented, id) : nullptr;
    if (!anchor) continue;
    const auto was = spreads_shown_.find(id);
    auto basis = CurrentBasis(*card, open);
    if (!open && was != spreads_shown_.end()) {
      basis.generation = was->second.generation;
      basis.promotion_wait = was->second.promotion_wait;
    }
    const bool closing = !open && was != spreads_shown_.end() && was->second.open;
    // A promotion hands off the chosen live page as well as its spread.
    // Keep its spring at the opening pose until that same pane plan starts.
    if (closing && motion_.waiting && motion_.reason == MotionReason::kStack &&
        was->second.order.back() != Top(*card)) {
      basis.promotion_wait = SpreadBasis::PromotionWait{motion_.generation, now};
    }
    const double spread_now = basis.SampleTime(now);
    auto at_rest = basis;
    at_rest.scroll = ShownScroll(id, spread_now);
    const auto rest = SpreadRest(at_rest, anchor->bounds);
    std::map<Id, Bounds> before;
    if (was == spreads_shown_.end()) {
      auto tucked = basis;
      tucked.open = false;
      before = SpreadRest(tucked, anchor->bounds);
    } else if (was->second.open != open || was->second.order != basis.order ||
               was->second.mode != basis.mode || was->second.viewport != basis.viewport ||
               was->second.flush != basis.flush) {
      auto drawn = was->second;
      drawn.scroll = at_rest.scroll;
      before = SpreadRest(drawn, anchor->bounds);
    }
    // Closing transfers the scroll's velocity into each member's gather.
    double scroll_velocity = 0;
    if (closing)
      if (const auto old = spread_scrolls_.find(id); old != spread_scrolls_.end())
        scroll_velocity = SampleChannel(old->second, spread_now).velocity;
    for (const auto& [window, to] : rest) {
      auto& axes = offsets[window];
      if (const auto old = spread_offsets_.find(window); old != spread_offsets_.end())
        axes = old->second;
      const auto from = before.find(window);
      const Bounds start = from == before.end() ? to : from->second;
      const std::array<double, 4> jump{start.x - to.x, start.y - to.y,
                                       start.width - to.width, start.height - to.height};
      for (std::size_t i = 0; i < axes.size(); ++i) {
        if (closing && i == 1 && scroll_velocity != 0) {
          const auto shown = SampleChannel(axes[i], spread_now);
          axes[i] = {{shown.value + jump[i], 0, shown.velocity - scroll_velocity},
                      spread_now, duration, MotionCurve::kSettlingSpring};
        } else {
          RetargetChannel(axes[i], 0, spread_now, duration,
                          MotionCurve::kSettlingSpring, jump[i]);
        }
      }
    }
    for (Id window : card->windows) {
      auto& lift = lifts[window];
      if (const auto old = lifts_.find(window); old != lifts_.end()) lift = old->second;
      RetargetChannel(lift, open && window == lifted_ ? policy_.stack_lift : 0, spread_now,
                      duration, MotionCurve::kSettlingSpring);
      auto& face = faces[window];
      if (const auto old = faces_.find(window); old != faces_.end()) face = old->second;
      RetargetChannel(face, open ? 1 : 0, spread_now, open ? fast : 0,
                      MotionCurve::kEase);
    }
    if (open) {
      auto& scroll = scrolls[id];
      if (const auto old = spread_scrolls_.find(id); old != spread_scrolls_.end())
        scroll = old->second;
      else
        scroll = {{spread_scroll_, spread_scroll_, 0}, now, 0, MotionCurve::kSettlingSpring};
      RetargetChannel(scroll, spread_scroll_, now, duration, MotionCurve::kSettlingSpring);
    }
    bases[id] = std::move(basis);
  }
  spread_offsets_ = std::move(offsets);
  lifts_ = std::move(lifts);
  faces_ = std::move(faces);
  spread_scrolls_ = std::move(scrolls);
  std::erase_if(bases, [&](const auto& entry) {
    return !entry.second.open && !StackMoving(entry.second, now);
  });
  spreads_shown_ = std::move(bases);
  std::set<Id> kept;
  for (const auto& [id, basis] : spreads_shown_)
    kept.insert(basis.order.begin(), basis.order.end());
  const auto gone = [&](const auto& entry) { return !kept.contains(entry.first); };
  std::erase_if(spread_offsets_, gone);
  std::erase_if(lifts_, gone);
  std::erase_if(faces_, gone);
  if (!spread_card_) lifted_ = 0;
}
bool CanvasEngine::StackSpreadKey(SpreadKey key, double now) {
  const auto sync = SyncOnReturn(now);
  if (!std::isfinite(now) || gesture_.kind != GestureKind::kIdle) return false;
  if (key == SpreadKey::kToggle) {
    const bool open = spread_card_ != 0;
    const auto* card = FindCard(layout_, layout_.active);
    if (!open && (!card || card->windows.size() < 2)) return false;
    tap_.OtherInput();
    ToggleStackSpread(open ? spread_card_ : layout_.active, now);
    // Used only if it opened or gathered; an active card the canvas is not
    // showing has no spread to open.
    return (spread_card_ != 0) != open;
  }
  const auto* card = FindCard(layout_, spread_card_);
  if (!card) return false;
  tap_.OtherInput();
  if (key == SpreadKey::kGather) {
    spread_card_ = 0;
    return true;
  }
  const auto& windows = card->windows;
  auto at = std::find(windows.begin(), windows.end(), spread_highlight_);
  if (at == windows.end()) at = windows.end() - 1;
  if (key == SpreadKey::kPrevious || key == SpreadKey::kNext) {
    if (key == SpreadKey::kPrevious && at != windows.begin()) --at;
    if (key == SpreadKey::kNext && at + 1 != windows.end()) ++at;
    spread_highlight_ = lifted_ = *at;
    if (const auto shown = Project(now).stack_spread)
      spread_scroll_ = RevealSpreadMember(*card, *shown, spread_highlight_, policy_);
    return true;
  }
  // Promote: the highlighted member becomes the top and the spread gathers.
  const Id id = card->id, window = *at;
  spread_card_ = 0;
  auto draft = layout_;
  if (!ActivateStackWindow(draft, id, window)) return true;
  const auto before = CaptureMotion(now);
  Remember(layout_);
  layout_ = std::move(draft);
  Reconcile();
  StartMotion(before, MotionReason::kStack, now);
  return true;
}
bool CanvasEngine::PerformForWindow(Id window, Action action, double now) {
  const auto sync = SyncOnReturn(now);
  if (action == Action::kTileStack) return PerformTileStack(window, now);
  const auto* card = WindowCard(layout_, window);
  if (!card || Top(*card) != window) return false;
  if (action == Action::kFocus && layout_.mode == Mode::kFocus &&
      layout_.active == card->id && gesture_.kind == GestureKind::kIdle &&
      !spread_card_) {
    const auto surface = surfaces_.surfaces().find(window);
    // Selecting the page already in Focus must not interrupt its opening
    // motion or capture and resume the same live document.
    if (surface != surfaces_.surfaces().end() &&
        surface->second.mode == SurfaceMode::kLive)
      return true;
  }
  const auto before = CaptureMotion(now);
  const auto card_id = card->id;
  const Id open_spread = spread_card_;
  Cancel(now);
  card = FindCard(layout_, card_id);
  if (!card || Top(*card) != window) return false;
  layout_.active = card_id;
  if (action == Action::kFocus) ChangeMode(Mode::kFocus, now, &before);
  else {
    // Cancel gathers the spread for every other command. The stack control
    // toggles the spread that was open when it was pressed, so a second press
    // gathers it instead of reopening it.
    if (action == Action::kStackSpread) spread_card_ = open_spread;
    Perform(action, now);
  }
  return true;
}
bool CanvasEngine::RevealWindow(Id window, double now) {
  const auto sync = SyncOnReturn(now);
  if (!WindowCard(layout_, window)) return false;
  const auto before = CaptureMotion(now);
  Cancel(now);
  const auto* card = WindowCard(layout_, window);
  if (!card) return false;
  const Id id = card->id;
  ActivateStackWindow(layout_, id, window);
  layout_.active = id;
  spread_card_ = 0;
  tap_.OtherInput();
  if (layout_.mode == Mode::kMap ||
      (layout_.mode == Mode::kMultitask &&
       (!layout_.tree || !FindLeaf(*layout_.tree, id)))) {
    ChangeMode(Mode::kFocus, now, &before);
  } else {
    Reconcile();
    if (layout_ != before.layout)
      StartMotion(before, MotionReason::kStack, now);
  }
  return true;
}
bool CanvasEngine::FrameWindow(Id window, double now) {
  if (!std::isfinite(now) || !WindowCard(layout_, window)) return false;
  if (layout_.mode != Mode::kMap) return RevealWindow(window, now);

  const auto sync = SyncOnReturn(now);
  const auto before = CaptureMotion(now);
  Cancel(now);
  const auto* card = WindowCard(layout_, window);
  if (!card) return false;
  if (layout_.mode != Mode::kMap) return RevealWindow(window, now);

  tap_.OtherInput();
  const Id id = card->id;
  const auto& shown = before.frame.camera;
  const double from = shown ? shown->position.x : layout_.camera_x;
  const double velocity = shown ? shown->velocity.x : 0;
  layout_.camera_x = from;
  if (shown) layout_.camera_y = shown->position.y;
  layout_.active = id;
  if (ActivateStackWindow(layout_, id, window)) {
    Reconcile();
    StartMotion(before, MotionReason::kStack, now);
  }

  const double scale = MapScale(viewport_);
  if (!(scale > 0)) return true;
  const auto& bounds = FindCard(layout_, id)->bounds;
  const double target =
      bounds.x + bounds.width / 2 - viewport_.width / (2 * scale);
  if (policy_.reduced_motion || (from == target && velocity == 0)) {
    layout_.camera_x = target;
    return true;
  }
  glide_ = CameraGlide{now, kMapFrameWindowMs, {from, target, velocity},
                      MotionCurve::kEase};
  EnsureMapCameraPlan(now);
  return true;
}
bool CanvasEngine::ResizeWindowByKeyboard(Id window, Point delta, double now) {
  const auto sync = SyncOnReturn(now);
  if (layout_.mode != Mode::kMap || gesture_.kind != GestureKind::kIdle ||
      !std::isfinite(delta.x) || !std::isfinite(delta.y) || !std::isfinite(now))
    return false;
  const auto* card = WindowCard(layout_, window);
  if (!card || Top(*card) != window) return false;
  const Id id = card->id;
  if (native_geometry_.IsNative(window)) {
    const auto constraint = native_geometry_.Constraint(window);
    if (!constraint || NativeResizableAxes(constraint->geometry) == NativeResizeAxes{}) return false;
  }
  AdvanceMotion(now);
  if (Present(now).animating && !MaterializeMotion(now)) return false;
  auto draft = native_geometry_.IsNative(window)
      ? ResizeNativeMapWindow(layout_, id, delta, false)
      : ResizeMapWindow(layout_, id, delta, false, viewport_, policy_);
  if (!draft || !ValidateRuntimeLayout(*draft).empty()) return false;
  draft->active = id;
  const auto before = CaptureMotion(now);
  tap_.OtherInput();
  if (*draft == layout_) return true;
  Remember(layout_);
  layout_ = *draft;
  spread_card_ = 0;
  Reconcile();
  StartMotion(before, MotionReason::kSettle, now);
  return true;
}
void CanvasEngine::ProjectDividerResize(Layout& draft, const Layout& before,
                                         Axis axis) {
  if (!divider_resize_reference_ || divider_resize_reference_->axis != axis ||
      divider_resize_reference_->host != host_viewport_ ||
      divider_resize_reference_->accepted.cards != before.cards ||
      divider_resize_reference_->accepted.tree != before.tree ||
      divider_resize_reference_->accepted.map_docks != before.map_docks)
    divider_resize_reference_ = DividerResizeReference{before, before, axis,
                                                       host_viewport_};
  const auto map_viewport =
      AllocateCanvasViewport(host_viewport_, Mode::kMap).bounds;
  if (auto projected = MapFromDividerResize(
          draft, divider_resize_reference_->layout, axis, viewport_, policy_,
          map_viewport))
    draft.cards = std::move(*projected);
  else
    draft.cards = MapAfterMultitaskEdit(draft, before.cards, viewport_, policy_,
        map_viewport, before.tree ? &*before.tree : nullptr);
  divider_resize_reference_->accepted = draft;
}
bool CanvasEngine::CommitDividerExtent(Id node, double extent,
                                       const Layout& committed, double now) {
  if (layout_.mode != Mode::kMultitask || !layout_.tree) return false;
  const auto split = MeasureSplit(*layout_.tree, node, viewport_, policy_);
  if (!split || !std::isfinite(extent)) return false;
  auto draft = layout_;
  FindTile(*draft.tree, node)->ratio =
      std::clamp(extent, split->lo, split->hi) / split->length;
  if (draft == layout_) return true;
  ProjectDividerResize(draft, layout_, split->axis);
  const auto before = CaptureMotion(now);
  tap_.OtherInput();
  Remember(committed);
  layout_ = std::move(draft);
  Reconcile();
  StartMotion(before, MotionReason::kSettle, now);
  return true;
}
bool CanvasEngine::MoveDividerByKeyboard(Id node, double delta, double now) {
  const auto sync = SyncOnReturn(now);
  if (layout_.mode != Mode::kMultitask || !layout_.tree ||
      gesture_.kind != GestureKind::kIdle || !std::isfinite(delta) ||
      !std::isfinite(now))
    return false;
  AdvanceMotion(now);
  // A step adds to the committed position, so measure it before a settle in
  // flight is frozen where it is drawn: rapid steps then add up.
  const auto committed = layout_;
  if (!committed.tree) return false;
  const auto split = MeasureSplit(*committed.tree, node, viewport_, policy_);
  if (!split) return false;
  focused_divider_ = node;
  // At a limit nothing changes, so a settle in flight is left alone.
  if (std::clamp(split->leading + delta, split->lo, split->hi) == split->leading)
    return true;
  if (Present(now).animating && !MaterializeMotion(now)) return false;
  return CommitDividerExtent(node, split->leading + delta, committed, now);
}
bool CanvasEngine::PlaceMapWindow(Id window, Bounds desired, double now) {
  const auto sync = SyncOnReturn(now);
  if (gesture_.kind != GestureKind::kIdle || !std::isfinite(desired.x) ||
      !std::isfinite(desired.y) || !std::isfinite(desired.width) ||
      !std::isfinite(desired.height) || !std::isfinite(now))
    return false;
  const auto* card = WindowCard(layout_, window);
  if (!card || FindMapDock(layout_, card->id)) return false;
  const Id id = card->id;
  // An absolute placement needs no materialized frame: like a mode change, it
  // starts from whatever is presented, even mid-transition.
  AdvanceMotion(now);
  if (native_geometry_.IsNative(window)) {
    auto draft = PlaceNativeMapWindow(layout_, id, desired);
    if (!draft) return false;
    const auto before = CaptureMotion(now);
    tap_.OtherInput();
    if (*draft == layout_) return true;
    Remember(layout_);
    layout_ = std::move(*draft);
    Reconcile();
    StartMotion(before, MotionReason::kSettle, now);
    return true;
  }
  desired.width = std::max(desired.width, policy_.map_min_width);
  desired.height = std::max(desired.height, policy_.map_min_height);
  desired = ClampMap(desired);
  // A drop keeps the dropped card's size, so take the requested size first.
  auto draft = layout_;
  auto sized = layout_.cards;
  for (auto& c : sized)
    if (c.id == id) c.bounds = {c.bounds.x, c.bounds.y, desired.width, desired.height};
  draft.cards = DropMap(sized, id, desired, policy_);
  if (!ValidateRuntimeLayout(draft).empty()) return false;
  const auto before = CaptureMotion(now);
  tap_.OtherInput();
  if (draft == layout_) return true;
  Remember(layout_);
  layout_ = std::move(draft);
  spread_card_ = 0;
  Reconcile();
  StartMotion(before, MotionReason::kSettle, now);
  // The card may cross its neighbours on the way; like a drop, it travels
  // straight and stays above them rather than being repaired every frame.
  motion_.overlapping_start = true;
  std::stable_partition(motion_.tracks.begin(), motion_.tracks.end(),
                        [&](const auto& t) { return t.to.card != id; });
  return true;
}
bool CanvasEngine::StaleNativeInputHit(const Presentation& scene, Point point) const {
  for (auto it = scene.cards.rbegin(); it != scene.cards.rend(); ++it) {
    if (it->opacity <= 0 || (!it->bounds.contains(point) &&
        MapResizeCornerAt(it->hits, point, policy_) == ResizeCorner::kNone)) continue;
    if (!WindowInputReady(it->window) && !native_input_barriers_.contains(it->window)) continue;
    return !WindowInputReady(it->window);
  }
  return false;
}
bool CanvasEngine::PointerDown(Point p, int button, int clicks, double now,
                               const Presentation* installed_overlay) {
  const auto sync = SyncOnReturn(now);
  pane_pointer_ = p;
  // A press is new input: a trackpad scroll neither continues past it nor
  // measures a continuation across it.
  scroll_velocity_ = {};
  scroll_travel_ = 0;
  StopScrollInertia(now);
  if (layout_.mode == Mode::kMap && map_hud_.contains(p)) return false;
  AdvanceMotion(now);
  const auto committed=layout_;
  tap_.OtherInput();
  notice_.clear();
  if (gesture_.kind != GestureKind::kIdle) return true;
  // Views may still hold the last installed chrome while a native session is
  // ending or an applied size needs re-fit. That pose cannot claim new input.
  // Stop at the frontmost hit so a stale back card never blocks a live front.
  if (installed_overlay && StaleNativeInputHit(*installed_overlay, p)) return false;
  const Id clicked = std::exchange(divider_click_, 0);
  const auto frame=CaptureMotion(now).frame;
  const auto current_input = ProjectInputFrame(frame);
  if (StaleNativeInputHit(current_input, p)) return false;
  if (frame.animating) {
    const auto& shown=current_input;
    std::optional<MapPointerHit> map_hit;
    if (layout_.mode==Mode::kMap) {
      if (frame.native_geometry) {
        for (const auto& card : shown.cards) map_hit = ChooseMapPointerHit(map_hit, card, p, policy_);
      } else for (const auto& sample:frame.samples)
        map_hit=ChooseMapPointerHit(map_hit,sample,p,policy_);
    }
    // The window keeps the ignored press, so a double-click that began during
    // the motion still focuses once the window can be edited.
    if(!frame.edit_ready && std::any_of(shown.cards.begin(),shown.cards.end(),
                                       [&](auto& c){return c.bounds.contains(p);})) return true;
    const bool divider_hit = std::ranges::any_of(shown.dividers,
        [p](const Divider& divider) { return divider.hit.contains(p); });
    bool control = !divider_hit && VisibleStackSheetAt(shown, layout_.mode, policy_, p);
    bool direct = divider_hit;
    for (const auto& c:shown.cards) {
      if (layout_.mode==Mode::kMap && (!map_hit || c.window!=map_hit->window)) continue;
      const bool resize = layout_.mode==Mode::kMap &&
          MapResizeCornerAt(c.hits, p, policy_) != ResizeCorner::kNone;
      if (!c.interactive || (!c.bounds.contains(p) && !resize)) continue;
      control |= c.hits.close.contains(p) || c.hits.stack.contains(p) ||
                 c.hits.child.contains(p) || c.hits.focus.contains(p) ||
                 c.hits.back.contains(p) || c.hits.forward.contains(p) || c.hits.menu.contains(p);
      direct |= c.hits.title.contains(p) || c.hairline.tab.contains(p) || resize;
    }
    for (const auto& hit:shown.link_controls) control |= hit.bounds.contains(p);
    for (const auto& hit:shown.unlink_controls) control |= hit.bounds.contains(p);
    if (button==1 && direct && !control) {
      if (!MaterializeMotion(now)) return true;
    } else if (!frame.edit_ready && motion_.constraint!=MotionConstraint::kMap)
      return control || direct;
  }
  // Stop at the physical camera used by the hit, before converting any pane
  // back to world coordinates. A newer clock must not move authored cards.
  if (layout_.mode==Mode::kMap && frame.camera) {
    layout_.camera_x=frame.camera->position.x;
    layout_.camera_y=frame.camera->position.y;
  } else {
    AdvanceCamera(now);
  }
  StopCameraPan();
  gesture_ = {};
  gesture_.start = gesture_.current = p;
  gesture_.before = layout_;
  gesture_.committed_before=committed;
  gesture_.world_start =
      ToWorld(p, viewport_, layout_.camera_x, layout_.camera_y);
  gesture_.button = button;
  // A middle drag pans Map from anywhere on it, over windows too. A mouse's
  // primary drag pans from the ground and window bodies (SetPrimaryDragPans).
  if (button == 2 && layout_.mode == Mode::kMap && host_viewport_.contains(p)) {
    spread_card_ = 0;
    gesture_.kind = GestureKind::kMapPan;
    return true;
  }
  // A secondary press (a right click, or a two-finger trackpad click) on the
  // Map draws the selection rectangle from where a primary drag would: the
  // bare ground or a window's body. Anywhere else, and outside the Map, it is
  // the platform's own and starts no gesture.
  const bool secondary = button == 3;
  if (button != 1 && !(secondary && layout_.mode == Mode::kMap)) return false;
  const auto input_frame=CaptureMotion(now).frame;
  const auto presented = ProjectInputFrame(input_frame);
  if (StaleNativeInputHit(presented, p)) return false;
  std::optional<MapPointerHit> map_hit;
  if (layout_.mode==Mode::kMap) {
    if (input_frame.native_geometry) {
      for (const auto& card : presented.cards) map_hit = ChooseMapPointerHit(map_hit, card, p, policy_);
    } else for (const auto& sample:input_frame.samples)
      map_hit=ChooseMapPointerHit(map_hit,sample,p,policy_);
  }
  const auto before_motion=CaptureMotion(now);
  // The pane receipt may predate a scroll or gather that only changed Views
  // above the panes. Hit the same stack strips that the host installed.
  const auto& stack_geometry = installed_overlay ? *installed_overlay : presented;
  if (stack_geometry.stack_spread) {
    const auto& spread = *stack_geometry.stack_spread;
    // While the members gather, a press on one where it is shown (the count
    // rides the top member's frame) belongs to the stack, which spreads again
    // from there, as a press on a sheet does on the card; so a double-click's
    // second press, while the member is still under it, never reaches the card
    // it covers. Anywhere else the press goes to what is drawn there.
    if (spread.gathering) {
      for (const auto& member : spread.members)
        if (spread.clip.contains(p) && member.frame.contains(p)) {
          if (secondary) return false;
          layout_.active = gesture_.before.active = gesture_.committed_before.active =
              spread.card;
          ToggleStackSpread(spread.card, now);
          return true;
        }
    } else {
      // Track reach wins over the member strips, including outside the view.
      if (spread.track_hit.contains(p)) {
        if (secondary) return false;
        gesture_.kind = GestureKind::kStackScroll;
        gesture_.card = spread.card;
        ScrubSpread(spread, p, now);
        return true;
      }
      // The count on the top member's bar gathers the stack with nothing
      // reordered, wherever the opening has the top member; any other member
      // promotes.
      if (spread.count_hit.contains(p)) {
        if (secondary) return false;
        spread_card_ = 0;
        return true;
      }
      for (const auto& member : spread.members)
        if (member.bounds.contains(p)) {
          if (secondary) return false;
          gesture_.kind = GestureKind::kStackDrag;
          gesture_.card = spread.card;
          gesture_.window = member.window;
          return true;
        }
    }
  }
  // Inspect older gathers front to back; their painted sheets own presses
  // only where the spread's clip actually shows them.
  for (auto it = stack_geometry.gathering_spreads.rbegin();
       it != stack_geometry.gathering_spreads.rend(); ++it)
    if (it->clip.contains(p))
      for (const auto& member : it->members)
        if (member.frame.contains(p)) {
          if (secondary) return false;
          layout_.active = gesture_.before.active = gesture_.committed_before.active = it->card;
          ToggleStackSpread(it->card, now);
          return true;
        }
  const Id old_spread = spread_card_;
  // A primary press past the spread gathers it; a secondary one only once it
  // starts the selection rectangle, below.
  if (!secondary) spread_card_ = 0;
  for (const auto& control : presented.unlink_controls)
    if (control.bounds.contains(p)) {
      if (secondary) return false;
      auto draft = layout_;
      if (UnlinkMapDock(draft, control.dock, policy_)) {
        Remember(layout_);
        layout_ = std::move(draft);
        Reconcile();
        StartMotion(before_motion,MotionReason::kUnlink,now);
      }
      return true;
    }
  for (const auto& control : presented.link_controls)
    if (control.bounds.contains(p)) {
      if (secondary) return false;
      auto draft = layout_;
      std::vector<Id> selected;
      if (draft.tree) {
        std::function<void(const Tile&)> collect = [&](const Tile& t) {
          if (t.leaf()) selected.push_back(t.card);
          for (const auto& child : t.children) collect(child);
        };
        collect(*draft.tree);
      }
      if (JoinMapDock(draft, control.source,
                      {control.target, control.zone, {}, true}, policy_)) {
        auto tree = BuildWorkspaceTiles(draft, selected, viewport_, policy_,
                                        &draft.next_id);
        if (tree) {
          Remember(layout_);
          draft.tree = std::move(tree);
          layout_ = std::move(draft);
          Reconcile();
          StartMotion(before_motion,MotionReason::kSnap,now);
        } else
          notice_ = "The linked group needs a larger working area.";
      } else
        notice_ =
            "These groups cannot link on that side within the Map height.";
      return true;
    }
  if (layout_.mode == Mode::kMap || layout_.mode == Mode::kFocus) {
    bool control = false;
    for (const auto& card : presented.cards) {
      const auto h = card.hits;
      control |= h.close.contains(p) || h.stack.contains(p) ||
                 h.focus.contains(p) || h.child.contains(p) || h.back.contains(p) ||
                 h.forward.contains(p) || h.menu.contains(p) ||
                 (layout_.mode == Mode::kMap &&
                  MapResizeCornerAt(h, p, policy_) != ResizeCorner::kNone);
    }
    if (!control)
      for (const auto& d : presented.dividers)
        if (d.hit.contains(p)) {
          if (secondary) return false;
          gesture_.kind = GestureKind::kDockDivider;
          gesture_.node = d.node;
          return true;
        }
  }
  if (layout_.mode == Mode::kMultitask) {
    // A divider's band reaches into the gutters it meets, so a press inside a
    // gutter belongs to that gutter's divider before any band.
    const auto& ds = presented.dividers;
    auto grabbed = std::find_if(ds.begin(), ds.end(),
                                [&](const auto& d) { return d.gutter.contains(p); });
    if (grabbed == ds.end())
      grabbed = std::find_if(ds.begin(), ds.end(),
                             [&](const auto& d) { return d.hit.contains(p); });
    if (grabbed != ds.end()) {
      // A double-click shares the split equally, within minimums. The host
      // also counts a press after a drag as a second click, so it pairs only
      // with a first click on this divider that released without moving.
      if (clicks >= 2 && clicked == grabbed->node) {
        if (layout_.tree)
          if (const auto split =
                  MeasureSplit(*layout_.tree, grabbed->node, viewport_, policy_))
            CommitDividerExtent(grabbed->node, split->length / 2, committed,
                                now);
        return true;
      }
      gesture_.kind = GestureKind::kDivider;
      gesture_.node = grabbed->node;
      // The pointer keeps its offset from the gutter's center line.
      gesture_.divider_grab =
          grabbed->axis == Axis::kAcross
              ? p.x - (grabbed->gutter.x + grabbed->gutter.width / 2)
              : p.y - (grabbed->gutter.y + grabbed->gutter.height / 2);
      return true;
    }
  }
  if (const Id stack = VisibleStackSheetAt(presented, layout_.mode, policy_, p)) {
    if (secondary) return false;
    layout_.active = gesture_.before.active = gesture_.committed_before.active = stack;
    if (old_spread != stack) ToggleStackSpread(stack, now);
    return true;
  }
  bool live_front_body = false;
  for (auto it = presented.cards.rbegin(); it != presented.cards.rend(); ++it) {
    // In a native session a live front body remains the input boundary even
    // when its chrome is filtered below. Web-only Map keeps its sample-based
    // outgoing/noninteractive hit policy and empty-canvas selection behavior.
    if (live_front_body) return false;
    if (!WindowInputReady(it->window)) {
      if (!native_input_barriers_.contains(it->window)) continue;
      if (it->opacity > 0 && (it->bounds.contains(p) ||
          MapResizeCornerAt(it->hits, p, policy_) != ResizeCorner::kNone)) return false;
      continue;
    }
    live_front_body = input_frame.native_geometry && it->opacity > 0 && it->bounds.contains(p);
    if (input_frame.native_geometry && it->opacity > 0 && it->bounds.contains(p) &&
        (!it->interactive || it->retiring)) return true;
    if (layout_.mode==Mode::kMap && (!map_hit || it->window!=map_hit->window)) continue;
    const auto corner = layout_.mode == Mode::kMap
        ? MapResizeCornerAt(it->hits, p, policy_) : ResizeCorner::kNone;
    if (!it->interactive ||
        (!it->bounds.contains(p) && corner == ResizeCorner::kNone)) continue;
    if (it->native_body &&
        (it->hits.title.contains(p) || it->hairline.tab.contains(p) || corner != ResizeCorner::kNone) &&
        !NativeChromeInputHit(*it, p)) continue;
    gesture_.card = it->card;
    gesture_.window = it->window;
    const auto h = it->hits;
    if (policy_.live_map && layout_.mode == Mode::kMap &&
        corner == ResizeCorner::kNone && h.content.contains(p)) {
      spread_card_ = 0;
      gesture_.kind = GestureKind::kMapOpen;
      return true;
    }
    // A secondary press on a window's title bar, corner or controls starts
    // nothing and selects nothing.
    if (secondary) {
      gesture_.card = gesture_.window = 0;
      return false;
    }
    layout_.active = it->card;
    gesture_.before.active = it->card;
    gesture_.committed_before.active=it->card;
    if (h.close.contains(p)) {
      Perform(Action::kClose, now);
      return true;
    }
    if (h.stack.contains(p)) {
      if (old_spread != it->card) ToggleStackSpread(it->card, now);
      return true;
    }
    if (h.focus.contains(p)) {
      Perform(Action::kFocus, now);
      return true;
    }
    if (h.child.contains(p)) {
      Perform(Action::kChild, now);
      return true;
    }
    // Native navigation/menu controls keep their browser-owned command path.
    if (h.back.contains(p) || h.forward.contains(p) || h.menu.contains(p))
      return true;
    if (clicks >= 2 && corner == ResizeCorner::kNone) {
      Perform(Action::kFocus, now);
      return true;
    }
    if (layout_.mode == Mode::kMap) {
      if (corner != ResizeCorner::kNone) {
        gesture_.kind = GestureKind::kMapResize;
        gesture_.resize_from_left = corner == ResizeCorner::kBottomLeft;
      } else if (h.title.contains(p))
        gesture_.kind = GestureKind::kMapMove;
      if (gesture_.kind == GestureKind::kMapMove) UpdateDockHold(now);
    } else if (layout_.mode == Mode::kMultitask &&
               (h.title.contains(p) || it->hairline.tab.contains(p)))
      gesture_.kind = GestureKind::kTileDrag;
    // Even an inert press selects this window and may begin a double-click.
    return true;
  }
  if (live_front_body) return false;
  // A drag on empty Map canvas draws the selection rectangle (a mouse's
  // primary drag pans instead: PointerMove).
  if (layout_.mode == Mode::kMap && host_viewport_.contains(p)) {
    spread_card_ = 0;
    gesture_.kind = GestureKind::kSelection;
    return true;
  }
  return false;
}
void CanvasEngine::SetPrimaryDragPans(bool pans) {
  if (!gesture_.moved) gesture_.primary_drag_pans = pans;
}
void CanvasEngine::PointerMove(Point p, double now) {
  const auto sync = SyncOnReturn(now);
  pane_pointer_ = p;
  last_input_ms_=now;
  gesture_.current = p;
  if (gesture_.kind == GestureKind::kStackScroll) {
    gesture_.moved |= p.x != gesture_.start.x || p.y != gesture_.start.y;
    if (const auto spread = Project(now).stack_spread;
        spread && !spread->gathering && spread->card == gesture_.card)
      ScrubSpread(*spread, p, now);
    return;
  }
  if (gesture_.kind == GestureKind::kIdle) {
    // Hovering a spread member lifts it; leaving every member settles it.
    if (spread_card_)
      if (const auto spread = Project(now).stack_spread) {
        lifted_ = 0;
        for (const auto& member : spread->members)
          if (member.bounds.contains(p)) lifted_ = spread_highlight_ = member.window;
      }
    return;
  }
  const double dx = p.x - gesture_.start.x, dy = p.y - gesture_.start.y;
  if (std::hypot(dx, dy) < policy_.drag_threshold && !gesture_.moved) return;
  // A press on the bare ground or a Map window's content (which opens it on
  // release) that is dragged instead: a mouse's primary drag pans the Map; a
  // trackpad's, or a secondary drag from either, draws the selection rectangle.
  if (!gesture_.moved && (gesture_.kind == GestureKind::kMapOpen ||
                          gesture_.kind == GestureKind::kSelection)) {
    gesture_.kind = gesture_.button == 1 && gesture_.primary_drag_pans
                        ? GestureKind::kMapPan
                        : GestureKind::kSelection;
    gesture_.card = gesture_.window = 0;
  }
  if (gesture_.kind == GestureKind::kMapPan && !gesture_.moved) pan_velocity_ = {};
  gesture_.moved = true;
  if (gesture_.kind == GestureKind::kStackDrag) {
    // Past the drag threshold the member detaches: the spread gathers and the
    // ordinary drop targets apply.
    spread_card_ = 0;
    gesture_.drop = PreviewDragDrop(now);
  } else if (gesture_.kind == GestureKind::kMapPan) {
    pan_velocity_.Sample(p, now);
    layout_.camera_x =
        gesture_.before.camera_x - dx / std::max(.01, MapScale(viewport_));
    layout_.camera_y =
        ResistMapCameraY(UnresistedMapCameraY(gesture_.before.camera_y) -
                         dy / std::max(.01, MapScale(viewport_)));
  } else if (gesture_.kind == GestureKind::kMapMove ||
             gesture_.kind == GestureKind::kMapResize) {
    const auto* before = FindCard(gesture_.before, gesture_.card);
    if (!before) return;
    auto r = before->bounds;
    const auto world =
        ToWorld(p, viewport_, layout_.camera_x, layout_.camera_y);
    const double wx = world.x - gesture_.world_start.x,
                 wy = world.y - gesture_.world_start.y;
    if (gesture_.kind == GestureKind::kMapResize) {
      if (native_geometry_.IsNative(gesture_.window)) {
        // Compositor-driven interactive resize owns native configures and
        // derived rects; neighbors stay stationary until ended.
        return;
      }
      auto resized = ResizeMapWindow(gesture_.before, gesture_.card, {wx, wy},
          gesture_.resize_from_left, viewport_, policy_);
      if (!resized) return;
      resized->camera_x = layout_.camera_x;
      resized->camera_y = layout_.camera_y;
      layout_ = std::move(*resized);
      const auto* card = FindCard(layout_, gesture_.card);
      if (!policy_.live_map && !gesture_.resized && card &&
          (card->bounds.width != before->bounds.width ||
           card->bounds.height != before->bounds.height)) {
        // The page renders live from its first new size, at each one after.
        gesture_.resized = true;
        ReconcileSurfaces();
      }
      UpdateDockHold(now);
      return;
    } else {
      r.x += wx;
      r.y += wy;
    }
    // Linking pushes on contact to arm a hold; otherwise the card floats over
    // its neighbours and PointerUp nudges them clear.
    if (!policy_.linking_enabled && policy_.map_drag_floats &&
        !FindMapDock(layout_, gesture_.card)) {
      gesture_.floating = ClampMap(r);
      gesture_.drop = PreviewMapMerge(gesture_.card, p);
      return;
    }
    auto draft = gesture_.before;
    draft.camera_x = layout_.camera_x;
    draft.camera_y = layout_.camera_y;
    const auto* dock = FindMapDock(draft, gesture_.card);
    if (dock) {
      const auto joined = *dock;
      auto group = MapDockBounds(gesture_.before, joined);
      group.x += wx;
      group.y += wy;
      draft = layout_;
      draft.cards = PushMapGroups(draft, gesture_.card, ClampMap(group),
                                  policy_.map_gap);
    } else if (!policy_.linking_enabled) {
      // Cards that never overlap: each step starts again from the layout the
      // drag began with, and every card met moves the least it can from its
      // own place, out whichever side is nearest. A card pushed far ahead
      // flips back past the dragged one, near home, once that is the shorter
      // move.
      draft.cards =
          NudgeMapGroups(draft, gesture_.card, ClampMap(r), policy_.map_gap);
    } else {
      draft = layout_;
      draft.cards =
          PushMapGroups(draft, gesture_.card, ClampMap(r), policy_.map_gap);
    }
    // The push lets the dragged card touch its neighbours, for linking's
    // contact. Without linking, they keep the whole Map gap from it.
    if (!policy_.linking_enabled)
      draft.cards = RepairMapGroups(draft, gesture_.card, policy_.map_gap);
    layout_ = std::move(draft);
    UpdateDockHold(now);
  } else if (gesture_.kind == GestureKind::kSelection) {
    const auto end = ToWorld(p, viewport_, layout_.camera_x, layout_.camera_y);
    const auto region = SelectionBounds(gesture_.world_start, end);
    auto touched = SelectRectangle(layout_.cards, region);
    // Any overlap with a window as drawn picks it: a native card's title bar
    // sits above its window, which reaches past the card's world bounds.
    const auto box =
        ProjectMap(region, viewport_, layout_.camera_x, layout_.camera_y);
    if (box.width > 0 && box.height > 0)
      for (const auto& shown : Project(now).cards)
        if (!shown.retiring && Intersects(shown.bounds, box) &&
            std::ranges::find(touched, shown.card) == touched.end() &&
            FindCard(layout_, shown.card))
          touched.push_back(shown.card);
    auto ids = ExpandMapSelection(layout_, touched);
    if (ids != gesture_.selection) {
      gesture_.selection = ids;
      Id next = layout_.next_id;
      gesture_.selection_tree =
          BuildWorkspaceTiles(layout_, ids, host_viewport_, policy_, &next);
      RetargetSelectionPreview(now);
    }
  } else if (gesture_.kind == GestureKind::kDivider && layout_.tree) {
    const auto split =
        MeasureSplit(*layout_.tree, gesture_.node, viewport_, policy_);
    if (!split) return;
    const double center =
        (split->axis == Axis::kAcross ? p.x : p.y) - gesture_.divider_grab;
    const double extent =
        SnapDivider(*split, center - split->origin - split->gutter / 2,
                    gesture_.divider_detent, policy_);
    // A held detent is exactly its fraction, not the product's round trip.
    FindTile(*layout_.tree, gesture_.node)->ratio =
        gesture_.divider_detent ? gesture_.divider_detent
                                : extent / split->length;
  } else if (gesture_.kind == GestureKind::kDockDivider) {
    auto draft = gesture_.before;
    auto world = ToWorld(p, viewport_, layout_.camera_x, layout_.camera_y);
    if (layout_.mode == Mode::kFocus) {
      const auto* dock = FindMapDock(draft, draft.active);
      if (!dock) return;
      const auto group = MapDockBounds(draft, *dock);
      world = {group.x + (p.x - viewport_.x) * group.width / viewport_.width,
               group.y + (p.y - viewport_.y) * group.height / viewport_.height};
    }
    ResizeMapDockDivider(draft, gesture_.node, world, policy_);
    layout_ = std::move(draft);
  } else if (gesture_.kind == GestureKind::kTileDrag) {
    gesture_.drop = PreviewDragDrop(now);
  }
  // Divider samples edit projected/native preferences without an observation
  // or full layout adoption. Keep their live request stream in the shared clamp.
  if (gesture_.kind == GestureKind::kDivider || gesture_.kind == GestureKind::kDockDivider)
    ReconcileNativeResizeIntents();
}
void CanvasEngine::PointerUp(Point p, int button, double now) {
  const auto sync = SyncOnReturn(now);
  const bool hold_refit = gesture_.kind != GestureKind::kIdle &&
                          gesture_.kind != GestureKind::kMapResize;
  if (hold_refit) ++native_refit_hold_depth_;
  const auto finish_refit = ScopeExit([this, now, hold_refit] {
    if (!hold_refit) return;
    --native_refit_hold_depth_;
    if (native_refit_hold_depth_ || gesture_.kind != GestureKind::kIdle ||
        (!native_gesture_observations_ && native_refit_.empty())) return;
    const auto before = CaptureMotion(now);
    const auto committed = layout_;
    Reconcile();
    if (layout_ != committed) StartMotion(before, MotionReason::kSettle, now);
  });
  PointerMove(p, now);
  if (gesture_.kind == GestureKind::kMapMove) Tick(now);
  const auto before_motion=CaptureMotion(now);
  const auto g = gesture_;
  gesture_ = {};
  if (g.kind == GestureKind::kMapOpen) {
    if (button != 1 || g.moved || layout_.mode != Mode::kMap) return;
    std::optional<MapPointerHit> hit;
    const auto shown = ProjectFrame(before_motion.frame);
    if (before_motion.frame.native_geometry) {
      for (const auto& card : shown.cards) hit = ChooseMapPointerHit(hit, card, p, policy_);
    } else for (const auto& sample : before_motion.frame.samples)
      hit = ChooseMapPointerHit(hit, sample, p, policy_);
    if (!hit || hit->window != g.window || hit->corner != ResizeCorner::kNone ||
        map_hud_.contains(p))
      return;
    const auto pane = std::ranges::find(shown.cards, g.window, &PresentedCard::window);
    if (pane != shown.cards.end() && pane->hits.content.contains(p))
      PerformForWindow(g.window, Action::kFocus, now);
    return;
  }
  if (g.kind == GestureKind::kStackScroll) return;
  if (g.kind == GestureKind::kDivider && !g.moved) divider_click_ = g.node;
  if (g.kind == GestureKind::kMapResize) {
    if (native_geometry_.IsNative(g.window)) {
      if (interactive_native_resize_ &&
          interactive_native_resize_->window == g.window) {
        // Physical button release arrived ahead of interactive_resize.ended:
        // keep active state until ended delivers final applied extent & settle.
        return;
      }
      return;
    }
    if (g.moved) {
      if (auto settled = SettleMapResize(g.before, layout_, g.card,
                                         g.resize_from_left, viewport_, policy_))
        layout_ = std::move(*settled);
    }
    // A finished resize captures the page at its settled size and returns it
    // to the retained sample when the Map does not keep it live.
    if (g.resized) ReconcileSurfaces();
  }
  if (g.kind == GestureKind::kStackDrag) {
    auto draft = layout_;
    const bool changed =
        g.moved ? DetachStackWindow(draft, g.card, g.window, g.drop, viewport_,
                                   policy_, AllocateCanvasViewport(
                                       host_viewport_, Mode::kMap).bounds,
                                   stack_contexts_)
                : ActivateStackWindow(draft, g.card, g.window);
    if (changed) {
      Remember(g.committed_before);
      layout_ = std::move(draft);
      Reconcile();
      const auto reason = !g.moved || g.drop.zone == DropZone::kStack
          ? MotionReason::kStack
          : g.committed_before.mode == Mode::kMap ? MotionReason::kPullOut
                                                 : MotionReason::kSplit;
      StartMotion(before_motion, reason, now);
    }
    // An invalid drop springs the member back to its slot.
    else if (g.moved) StartMotion(before_motion,MotionReason::kPullOut,now);
    spread_card_ = 0;
    if (g.moved && g.drop.card && !g.drop.valid)
      notice_ = "This split needs more space. The tab remains in its stack.";
    return;
  }
  if (g.kind == GestureKind::kMapPan) {
    BeginVerticalReturn(now);
    if (g.moved) BeginHorizontalGlide(now);
  }
  if (!g.moved) return;
  // Released off every detent, the leading side rounds to the release grid,
  // then clamps: a release near the maximum settles on the grid short of it,
  // where the keyboard can reach the limit itself.
  if (g.kind == GestureKind::kDivider && !g.divider_detent && layout_.tree)
    if (const auto split =
            MeasureSplit(*layout_.tree, g.node, viewport_, policy_))
      FindTile(*layout_.tree, g.node)->ratio =
          SettleDivider(*split, split->leading, policy_) / split->length;
  // Released over an eligible card's title bar, the dragged stack merges onto
  // it as one transaction; elsewhere the float is placed and nudged.
  if (g.floating && g.drop.valid && g.drop.zone == DropZone::kStack) {
    auto draft = layout_;
    if (MergeStacks(draft, g.card, g.drop.card, stack_contexts_, policy_)) {
      Remember(g.committed_before);
      layout_ = std::move(draft);
      // The merge removes one stack and grows the other: no spread open on
      // either keeps showing members that have moved.
      spread_card_ = 0;
      Reconcile();
      StartMotion(before_motion, MotionReason::kStack, now);
      // The dropped window springs onto the stack above the covered top,
      // which fades out beneath it.
      if (const auto* merged = FindCard(layout_, g.drop.card))
        std::stable_partition(motion_.tracks.begin(), motion_.tracks.end(),
                              [&](const auto& t) {
                                return t.to.window != Top(*merged);
                              });
      return;
    }
  }
  if (g.floating)
    layout_.cards = DropMap(layout_.cards, g.card, *g.floating, policy_);
  if (g.kind == GestureKind::kSelection) {
    const auto outcome = OutcomeForSelection(g);
    if (outcome == SelectionOutcome::kNone) return;
    if (outcome == SelectionOutcome::kTooMany) {
      notice_ =
          "Selection cannot fit usable panes. Choose fewer windows or enlarge "
          "the app.";
      return;
    }
    Remember(g.committed_before);
    layout_.tree = g.selection_tree;
    // The preview builder's IDs are reserved only on commit.
    std::function<Id(const Tile&)> max_id = [&](const Tile& t) {
      Id id = t.id;
      for (const auto& c : t.children) id = std::max(id, max_id(c));
      return id;
    };
    layout_.next_id = std::max(layout_.next_id, max_id(*layout_.tree) + 1);
    layout_.active = g.selection.front();
    ChangeMode(outcome == SelectionOutcome::kFocus ? Mode::kFocus : Mode::kMultitask,
               now, &before_motion, MotionReason::kSelection);
  } else if (g.kind == GestureKind::kTileDrag) {
    if (!g.drop.valid) {
      StartMotion(before_motion,MotionReason::kCancel,now);
      return;
    }
    auto draft = layout_;
    if (g.drop.zone != DropZone::kCenter)
      ReleaseMapDocksForCards(draft, {g.card, g.drop.card});
    const bool ok =
        g.drop.zone == DropZone::kCenter
            ? SwapStacks(draft, g.card, g.drop.card, stack_contexts_)
        : g.drop.zone == DropZone::kStack
            ? StackTop(draft, g.card, g.drop.card, viewport_, policy_,
                       stack_contexts_)
            : SplitStack(draft, g.card, g.drop.card, g.drop.zone, viewport_,
                         policy_);
    if (ok) {
      if (g.drop.zone == DropZone::kCenter) {
        // A stack moving into a singleton's Map slot can put its layered
        // bottom edge over a neighbour. Repair the changed collision reserve
        // without reprojecting the unchanged partition or resizing its cards.
        const auto* old_source = FindCard(g.before, g.card);
        const auto* old_target = FindCard(g.before, g.drop.card);
        if (old_source && old_target &&
            MapStackReserve(*old_source) != MapStackReserve(*old_target))
          draft.cards = RepairMapGroups(draft, 0, policy_.map_gap);
      } else {
        draft.cards = MapAfterMultitaskEdit(
            draft, g.before.cards, viewport_, policy_,
            AllocateCanvasViewport(host_viewport_, Mode::kMap).bounds,
            g.before.tree ? &*g.before.tree : nullptr);
      }
      Remember(g.committed_before);
      layout_ = std::move(draft);
      // Only the dragged stack can have a spread open here; a committed drop
      // changes its members, so gather it.
      spread_card_ = 0;
      Reconcile();
      StartMotion(before_motion,
                  g.drop.zone == DropZone::kCenter  ? MotionReason::kSwap
                  : g.drop.zone == DropZone::kStack ? MotionReason::kStack
                                                    : MotionReason::kSplit,
                  now);
    }
  } else if (g.kind != GestureKind::kMapPan && layout_ != g.before) {
    if (g.kind == GestureKind::kDivider) {
      if (g.before.tree)
        if (const auto* split = FindTile(*g.before.tree, g.node))
          ProjectDividerResize(layout_, g.before, split->axis);
    }
    Remember(g.committed_before);
    Reconcile();
    StartMotion(before_motion,MotionReason::kSettle,now);
    // The dropped card stays above neighbours while they slide out from under.
    if (g.floating)
      std::stable_partition(motion_.tracks.begin(), motion_.tracks.end(),
                            [&](const auto& t) { return t.to.card != g.card; });
  }
}
void CanvasEngine::Wheel(double dx, double dy, double now, WheelSource source) {
  const auto sync = SyncOnReturn(now);
  AdvanceMotion(now);
  tap_.OtherInput();
  // Only precise deltas that pan Map measure a lift-off continuation.
  auto scroll = std::exchange(scroll_velocity_, {});
  const double travel = std::exchange(scroll_travel_, 0);
  if (gesture_.kind == GestureKind::kStackDrag) return;
  if (interactive_native_resize_.has_value()) return;
  if (spread_card_) {
    if (gesture_.kind != GestureKind::kIdle) return;
    const auto shown = Project(now).stack_spread;
    if (shown)
      spread_scroll_ = std::clamp(spread_scroll_ - dy * policy_.spread_wheel_step,
                                  0.0, shown->max_scroll);
    return;
  }
  if (layout_.mode != Mode::kMap) return;
  if (!Present(now).edit_ready && motion_.constraint!=MotionConstraint::kMap) return;
  const auto shown = glide_ ? CaptureMotion(now).frame.camera : std::nullopt;
  AdvanceCamera(now);
  EnsureMapCameraPlan(now);
  // Wheel input, including platform momentum, takes over the shown glide.
  if (shown) layout_.camera_x = shown->position.x;
  glide_.reset();
  const double scale = std::max(.05, MapScale(viewport_));
  layout_.camera_x -= dx * kMapWheelNotchDips / scale;
  if (dy) {
    vertical_returning_ = false;
    wheel_last_ms_ = now;
    layout_.camera_y = ResistMapCameraY(UnresistedMapCameraY(layout_.camera_y) -
                                        dy * kMapWheelNotchDips / scale);
  }
  if (source == WheelSource::kPrecise) {
    // The camera moves as a drag of this many screen DIPs would move it.
    scroll_travel_ = travel + dx * kMapWheelNotchDips;
    scroll.Sample({scroll_travel_, 0}, now);
    scroll_velocity_ = std::move(scroll);
  }
}
bool CanvasEngine::ScrollLifted(double now) {
  const auto sync = SyncOnReturn(now);
  const double velocity = scroll_velocity_.ReleaseX(now);
  scroll_velocity_ = {};
  scroll_travel_ = 0;
  if (layout_.mode != Mode::kMap || spread_card_ ||
      gesture_.kind != GestureKind::kIdle || glide_ || policy_.reduced_motion)
    return false;
  AdvanceMotion(now);
  glide_ = PlanMapScrollInertia(layout_.camera_x, velocity, viewport_, now,
                                policy_.map_scroll_inertia_decay_ms);
  if (!glide_) return false;
  EnsureMapCameraPlan(now);
  return true;
}
bool CanvasEngine::ScrollHeld(double now) {
  const auto sync = SyncOnReturn(now);
  scroll_velocity_ = {};
  scroll_travel_ = 0;
  return StopScrollInertia(now);
}
bool CanvasEngine::StopScrollInertia(double now) {
  if (!glide_ || !glide_->scroll_inertia()) return false;
  AdvanceMotion(now);
  // Stop at the camera last presented, as a press stops any glide.
  const auto shown = CaptureMotion(now).frame.camera;
  layout_.camera_x =
      shown ? shown->position.x : SampleCameraGlide(*glide_, now).value;
  glide_.reset();
  return true;
}
void CanvasEngine::Tick(double now) {
  const auto sync = SyncOnReturn(now);
  AdvanceMotion(now);
  AdvanceCamera(now);
  const double dt = previous_tick_ > 0
                        ? std::clamp((now - previous_tick_) / 1000, 0.0, .05)
                        : 0;
  previous_tick_ = now;
  if (gesture_.kind != GestureKind::kMapMove &&
      gesture_.kind != GestureKind::kMapResize &&
      gesture_.kind != GestureKind::kSelection &&
      !(gesture_.kind == GestureKind::kStackDrag && !spread_card_ &&
        layout_.mode == Mode::kMap))
    return;
  if (interactive_native_resize_.has_value())
    return;
  double direction = 0;
  const double x = gesture_.current.x;
  if (x < viewport_.x + policy_.edge_zone)
    direction = -std::clamp(
        (viewport_.x + policy_.edge_zone - x) / policy_.edge_zone, 0.0, 1.0);
  if (x > viewport_.right() - policy_.edge_zone)
    direction = std::clamp(
        (x - viewport_.right() + policy_.edge_zone) / policy_.edge_zone, 0.0,
        1.0);
  if (direction && gesture_.moved) {
    layout_.camera_x += direction * policy_.edge_speed * dt;
    PointerMove(gesture_.current, now);
  }
  UpdateDockHold(now);
  if (DockHoldProgress(gesture_.dock_hold, now, policy_.dock_hold_ms) >= 1) {
    const auto before_motion=CaptureMotion(now);
    auto draft = layout_;
    if (JoinMapDock(draft, gesture_.card, gesture_.dock_hold.contact,
                    policy_)) {
      Remember(gesture_.committed_before);
      layout_ = std::move(draft);
      gesture_ = {};
      notice_ =
          "Windows linked. Drag either title to move both; Unlink separates "
          "them.";
      Reconcile();
      StartMotion(before_motion,MotionReason::kSnap,now);
    }
  }
}
void CanvasEngine::UpdateDockHold(double now) {
  if (!policy_.linking_enabled || gesture_.kind != GestureKind::kMapMove) {
    gesture_.dock_hold = {};
    return;
  }
  const auto* source = FindCard(layout_, gesture_.card);
  if (!source) {
    gesture_.dock_hold = {};
    return;
  }
  const auto* source_group = FindMapDock(layout_, gesture_.card);
  const auto source_bounds =
      source_group ? MapDockBounds(layout_, *source_group) : source->bounds;
  const auto contact = FindMapDockTarget(layout_, gesture_.card, source_bounds,
                                         gesture_.dock_hold.contact);
  const auto* target = FindCard(layout_, contact.card);
  gesture_.dock_hold = ObserveDockHold(
      gesture_.dock_hold, contact, gesture_.current,
      {layout_.camera_x, layout_.camera_y}, source_bounds,
      target ? (FindMapDock(layout_, target->id)
                    ? MapDockBounds(layout_, *FindMapDock(layout_, target->id))
                    : target->bounds)
             : Bounds{},
      now);
}
Layout CanvasEngine::FloatingMap(const Gesture& g) const {
  auto floated = layout_;
  if (auto* card = FindCard(floated, g.card); card && g.floating)
    card->bounds = *g.floating;
  return floated;
}
void CanvasEngine::StopCameraPan() {
  vertical_returning_ = false;
  wheel_last_ms_ = -1;
  glide_.reset();
}
void CanvasEngine::EnsureMapCameraPlan(double now) {
  if (motion_.generation && motion_.target.mode==Mode::kMap) return;
  const auto destination = DestinationFrame(now);
  motion_ = BuildMotionPlan(layout_, destination, layout_, viewport_, policy_,
                            MotionReason::kSettle, ++motion_generation_, now,
                            nullptr, &destination);
  motion_.duration_ms=0;
  observed_frame_.reset();
  pending_motion_origin_.reset();
}
void CanvasEngine::BeginVerticalReturn(double now) {
  wheel_last_ms_ = -1;
  if (policy_.reduced_motion) {
    layout_.camera_y = 0;
    vertical_returning_ = false;
    return;
  }
  EnsureMapCameraPlan(now);
  vertical_return_from_ = layout_.camera_y;
  vertical_generation_=++motion_generation_;
  vertical_return_start_ = now;
  vertical_returning_ = std::abs(layout_.camera_y) > 1e-7;
}
void CanvasEngine::BeginHorizontalGlide(double now) {
  const double velocity = pan_velocity_.ReleaseX(now);
  pan_velocity_ = {};
  if (policy_.reduced_motion) return;
  glide_ = PlanMapCameraGlide(layout_.camera_x, velocity, viewport_, now);
  if (glide_) EnsureMapCameraPlan(now);
}
void CanvasEngine::AdvanceCamera(double now) {
  if (layout_.mode != Mode::kMap) {
    StopCameraPan();
    return;
  }
  if (glide_) {
    layout_.camera_x = SampleCameraGlide(*glide_, now).value;
    if (now >= glide_->start_ms + glide_->duration_ms) {
      // The clock can finish before the renderer presents the endpoint. Keep
      // the glide available while an applied pose, including a retarget's
      // pending origin, still shows a different camera position.
      const auto applied = CaptureMotion(now);
      const auto& camera = applied.frame.camera;
      if (!applied.presented || !camera ||
          (camera->position.x == glide_->x.to && camera->velocity.x == 0))
        glide_.reset();
    }
  }
  if (wheel_last_ms_ >= 0) {
    if (now - wheel_last_ms_ < kMapCameraQuietMs) return;
    BeginVerticalReturn(now);
  }
  if (!vertical_returning_ && gesture_.kind == GestureKind::kIdle &&
      std::abs(layout_.camera_y) > 1e-7)
    BeginVerticalReturn(now);
  if (vertical_returning_) {
    layout_.camera_y = SampleCameraMotion(*camera_motion(),now).value;
    if (layout_.camera_y == 0) vertical_returning_ = false;
  }
}
void CanvasEngine::Cancel(double now) {
  if (now<0) now=last_input_ms_;
  const auto sync = SyncOnReturn(now);
  const auto before=CaptureMotion(now);
  const bool changed=gesture_.kind!=GestureKind::kIdle || Present(now).animating;
  // Escape during a pull-out springs the member back to its slot.
  const bool pulled=gesture_.kind==GestureKind::kStackDrag && gesture_.moved;
  spread_card_ = 0;
  // A glide stops at the camera last presented, not its previous clock sample.
  if (glide_ && before.frame.camera) layout_.camera_x = before.frame.camera->position.x;
  StopCameraPan();
  if (gesture_.kind == GestureKind::kMapResize &&
      native_geometry_.IsNative(gesture_.window)) {
    native_geometry_.DiscardIntent(gesture_.window);
  }
  interactive_native_resize_.reset();
  if (gesture_.kind != GestureKind::kIdle) layout_ = gesture_.committed_before;
  gesture_ = {};
  Reconcile(true);
  if (changed) StartMotion(before,pulled ? MotionReason::kPullOut : MotionReason::kCancel,now);
}
void CanvasEngine::Deactivate(double now) {
  tap_.Cancel();
  focused_divider_ = 0;
  pane_pointer_.reset();
  focused_pane_window_ = menu_pane_window_ = 0;
  Cancel(now);
  EndMotionEarly();
}
void CanvasEngine::Key(bool map_key, bool down, bool repeat, bool modified,
                       double now) {
  if (down && glide_ && glide_->scroll_inertia()) {
    const auto sync = SyncOnReturn(now);
    StopScrollInertia(now);
  }
  if (tap_.Key(map_key, down, repeat, modified)) Perform(Action::kMap, now);
}
void CanvasEngine::AdmitWindow(Id id, Id opener, bool background, double now) {
  const auto sync = SyncOnReturn(now);
  const auto before=CaptureMotion(now);
  if (!id || WindowCard(layout_, id)) {
    notice_ = "Window identity is missing or already admitted.";
    return;
  }
  Cancel();
  motion_ = {};
  const bool first = layout_.cards.empty();
  if (!AdmitLayoutWindow(layout_, id, opener, background,
                         NewWindowBounds(layout_, host_viewport_, policy_), policy_)) {
    notice_ = "Workspace card or identity limit reached.";
    return;
  }
  if (first && !background) ChangeMode(Mode::kFocus, now);
  Reconcile();
  StartMotion(before,MotionReason::kOpen,now);
}
void CanvasEngine::PruneWindow(Layout& l, Id id) {
  PruneLayoutWindow(l, id);
}
void CanvasEngine::ClosedWindow(Id id, bool approved, double now) {
  const auto sync = SyncOnReturn(now);
  const auto before=CaptureMotion(now);
  Cancel(now);
  if (!approved) {
    notice_ = "The page refused to close. Its stack and layout are unchanged.";
    return;
  }
  PruneWindow(layout_, id);
  if (native_geometry_.IsNative(id)) {
    native_geometry_.Retire(id);
    native_refit_.erase(id);
    native_size_preferences_.erase(id);
    RefreshNativeGeometry();
  }
  for (auto& l : undo_) PruneWindow(l, id);
  for (auto& l : redo_) PruneWindow(l, id);
  motion_ = {};
  Reconcile();
  StartMotion(before,MotionReason::kClose,now);
}
bool CanvasEngine::Replace(Layout l, double now) {
  const auto sync = SyncOnReturn(now);
  if (!policy_.linking_enabled) l.map_docks.clear();
  const auto before=CaptureMotion(now);
  const auto error = ValidateRuntimeLayout(l);
  if (!error.empty()) {
    notice_ = error;
    return false;
  }
  Cancel();
  layout_ = std::move(l);
  divider_resize_reference_.reset();
  map_page_shapes_.clear();
  undo_.clear();
  redo_.clear();
  motion_ = {};
  surfaces_.Reset(layout_);
  Reconcile();
  StartMotion(before,MotionReason::kUndo,now);
  return true;
}
bool CanvasEngine::ObserveLayout(Layout accepted, double now, MotionReason reason) {
  const auto sync = SyncOnReturn(now);
  if (!policy_.linking_enabled) accepted.map_docks.clear();
  // Where cards keep a screen gap, a host's layout gets the Map gap too.
  if ((!policy_.map_drag_floats || policy_.map_min_screen_gap > 0) && !policy_.linking_enabled &&
      MapCardsCrowded(accepted.cards, policy_.map_gap))
    accepted.cards = RepairMapGroups(accepted, accepted.active, policy_.map_gap);
  if (const auto error = ValidateRuntimeLayout(accepted); !error.empty()) {
    notice_ = error;
    return false;
  }
  if (accepted == layout_) return true;
  const auto before = CaptureMotion(now);
  Cancel(now);
  layout_ = std::move(accepted);
  divider_resize_reference_.reset();
  map_page_shapes_.clear();
  undo_.clear();
  redo_.clear();
  motion_ = {};
  Reconcile();
  StartMotion(before, reason, now);
  return true;
}
bool CanvasEngine::ObserveMembership(const Layout& incoming, double now) {
  const auto sync = SyncOnReturn(now);
  std::optional<Layout> independent;
  if (!policy_.linking_enabled && !incoming.map_docks.empty()) {
    independent = incoming;
    independent->map_docks.clear();
  }
  const auto& accepted = independent ? *independent : incoming;
  if (const auto error = ValidateRuntimeLayout(accepted); !error.empty()) {
    notice_ = error;
    return false;
  }
  auto windows = [](const Layout& layout) {
    std::set<Id> result;
    for (const auto& card : layout.cards)
      result.insert(card.windows.begin(), card.windows.end());
    return result;
  };
  auto reserve = [](const Layout& layout, std::set<Id>& ids) {
    for (const auto& card : layout.cards) ids.insert(card.id);
    for (const auto& dock : layout.map_docks) ids.insert(dock.id);
    std::function<void(const Tile&)> visit = [&](const Tile& tile) {
      ids.insert(tile.id);
      for (const auto& child : tile.children) visit(child);
    };
    if (layout.tree) visit(*layout.tree);
  };
  std::set<Id> accepted_ids;
  reserve(accepted, accepted_ids);
  if (!accepted.next_id ||
      (!accepted_ids.empty() && accepted.next_id <= *accepted_ids.rbegin())) {
    notice_ = "Canvas membership has an invalid identity watermark.";
    return false;
  }
  const auto previous_windows = windows(layout_);
  const auto live_windows = windows(accepted);
  const bool interacting = gesture_.kind != GestureKind::kIdle;
  Id next = std::max(layout_.next_id, accepted.next_id);
  if (interacting)
    next = std::max({next, gesture_.before.next_id,
                     gesture_.committed_before.next_id});
  if (previous_windows == live_windows) {
    // A late layout acknowledgement is not permission to replace newer input.
    // It can still reserve IDs allocated by an accepted transaction.
    const bool allocation_changed = layout_.next_id != next;
    layout_.next_id = next;
    if (interacting) {
      gesture_.before.next_id = next;
      gesture_.committed_before.next_id = next;
    }
    if (allocation_changed) RefreshStackTilingOffers();
    return true;
  }

  // A worker may allocate a new card with an ID that a newer local split has
  // already reserved. Use one remapping for the draft and both cancel bases;
  // otherwise Cancel or the next resize sample could change the new page's ID.
  auto membership = accepted;
  std::set<Id> reserved;
  reserve(layout_, reserved);
  if (interacting) {
    reserve(gesture_.before, reserved);
    reserve(gesture_.committed_before, reserved);
  }
  std::map<Id, Id> remapped;
  for (auto& card : membership.cards) {
    const bool new_card = std::none_of(
        card.windows.begin(), card.windows.end(),
        [&](Id window) { return previous_windows.contains(window); });
    if (!new_card || !reserved.contains(card.id)) continue;
    if (next == std::numeric_limits<Id>::max()) {
      notice_ = "Canvas identity allocation is exhausted; membership is unchanged.";
      return false;
    }
    remapped.emplace(card.id, next);
    card.id = next++;
  }
  auto remap_card = [&](Id id) {
    const auto found = remapped.find(id);
    return found == remapped.end() ? id : found->second;
  };
  membership.active = remap_card(membership.active);
  for (auto& dock : membership.map_docks) {
    dock.first = remap_card(dock.first);
    dock.second = remap_card(dock.second);
    dock.attached = remap_card(dock.attached);
  }
  std::function<void(Tile&)> remap_tree = [&](Tile& tile) {
    if (tile.leaf()) tile.card = remap_card(tile.card);
    for (auto& child : tile.children) remap_tree(child);
  };
  if (membership.tree) remap_tree(*membership.tree);
  membership.next_id = next;
  const LiveLayoutOptions options{interacting ? gesture_.card : 0, !interacting};
  auto merged = RestoreLiveLayout(layout_, membership, policy_, options);
  auto gesture = gesture_;
  if (interacting) {
    auto before = RestoreLiveLayout(gesture.before, membership, policy_, options);
    auto committed = RestoreLiveLayout(gesture.committed_before, membership,
                                        policy_, options);
    if (!before || !committed ||
        !ValidateRuntimeLayout(*before).empty() ||
        !ValidateRuntimeLayout(*committed).empty()) {
      notice_ = "Canvas membership could not reconcile the active interaction.";
      return false;
    }
    gesture.before = std::move(*before);
    gesture.committed_before = std::move(*committed);
  }
  if (!merged || !ValidateRuntimeLayout(*merged).empty()) {
    notice_ = "Canvas membership could not preserve the current layout.";
    return false;
  }
  bool keep_gesture = interacting && merged->mode == layout_.mode;
  if (gesture.kind == GestureKind::kMapMove ||
      gesture.kind == GestureKind::kMapResize)
    keep_gesture &= FindCard(*merged, gesture.card) != nullptr;
  if (gesture.kind == GestureKind::kTileDrag) {
    const auto* card = FindCard(*merged, gesture.card);
    keep_gesture &= card && Top(*card) == gesture.window;
  }
  if (gesture.kind == GestureKind::kStackDrag) {
    const auto* card = FindCard(*merged, gesture.card);
    keep_gesture &= card && card->windows.size() > 1 &&
                    std::find(card->windows.begin(), card->windows.end(),
                               gesture.window) != card->windows.end();
  }
  if (gesture.kind == GestureKind::kStackScroll) {
    const auto* card = FindCard(*merged, gesture.card);
    keep_gesture &= card && card->windows.size() > 1 && spread_card_ == gesture.card;
  }
  if (gesture.kind == GestureKind::kDivider)
    keep_gesture &= merged->tree && FindTile(*merged->tree, gesture.node);
  if (gesture.kind == GestureKind::kDockDivider)
    keep_gesture &= FindMapDockNode(*merged, gesture.node) != nullptr;

  const auto before_motion = CaptureMotion(now);
  if (interacting && !keep_gesture)
    merged = gesture.committed_before;
  layout_ = std::move(*merged);
  motion_ = {};
  observed_frame_.reset();
  if (keep_gesture) {
    gesture_ = std::move(gesture);
    gesture_.dock_hold = {};
    gesture_.drop = {};
    gesture_.selection.clear();
    gesture_.selection_tree.reset();
  } else {
    if (gesture.kind == GestureKind::kMapResize &&
        native_geometry_.IsNative(gesture.window)) {
      native_geometry_.DiscardIntent(gesture.window);
      if (interactive_native_resize_ &&
          interactive_native_resize_->window == gesture.window) {
        interactive_native_resize_.reset();
      }
    }
    gesture_ = {};
    if (interacting) spread_card_ = 0;
  }
  if (spread_card_) {
    const auto* card = FindCard(layout_, spread_card_);
    if (!card || card->windows.size() < 2) {
      spread_card_ = 0;
    } else if (std::find(card->windows.begin(), card->windows.end(),
                         spread_highlight_) == card->windows.end()) {
      // A highlight on a window that closed moves to the top.
      spread_highlight_ = Top(*card);
    }
    ++spread_generation_;
  }
  Reconcile();
  // The cascade may have shrunk: the stored scroll lands in its new range, so
  // the next wheel notch moves from where the spread is shown.
  if (spread_card_)
    if (const auto shown = Project(now).stack_spread) spread_scroll_ = shown->scroll;
  if (keep_gesture) {
    // Recompute contact, selection and drop feasibility at the same pointer;
    // do not replay PointerDown against a potentially different native owner.
    if (gesture_.moved || gesture_.kind == GestureKind::kStackScroll)
      PointerMove(gesture_.current, now);
    else UpdateDockHold(now);
  } else {
    const bool added = std::any_of(live_windows.begin(), live_windows.end(),
                                  [&](Id id) { return !previous_windows.contains(id); });
    StartMotion(before_motion, added ? MotionReason::kOpen : MotionReason::kClose,
                 now);
  }
  return true;
}
std::vector<Effect> CanvasEngine::TakeEffects() {
  auto result = std::move(effects_);
  effects_.clear();
  return result;
}
}  // namespace holodesk::canvas
