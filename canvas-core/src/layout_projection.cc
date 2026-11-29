#include "canvas_core/canvas_engine.h"
#include "canvas_core/motion_layer.h"
namespace holodesk::canvas {
namespace {

Bounds SampleRectangle(const std::array<MotionChannel, 4>& channels, double now) {
  const auto at = [&](std::size_t i) {
    return SampleChannel(channels[i], now).value;
  };
  return {at(0), at(1), std::max(0.0, at(2)), std::max(0.0, at(3))};
}

}  // namespace

Presentation CanvasEngine::Project(double now) const {
  return ProjectFrame(Present(now));
}
const PresentedCard* CanvasEngine::SpreadAnchor(
    const std::vector<PresentedCard>& cards, Id card) {
  // A card fading out beside its replacement is not the one it spreads at,
  // unless the replacement is not yet visible.
  const PresentedCard* retiring = nullptr;
  for (const auto& shown : cards) {
    if (shown.card != card) continue;
    if (!shown.retiring) return &shown;
    if (!retiring) retiring = &shown;
  }
  return retiring;
}
StackSpread CanvasEngine::PresentSpread(const Card& card, const PresentedCard& pane,
                                        bool open, double now) const {
  const auto basis = spreads_shown_.find(card.id);
  if (!open && basis != spreads_shown_.end()) now = basis->second.SampleTime(now);
  auto shown = ProjectStackSpread(card, pane.bounds, viewport_,
                                  open ? spread_scroll_ : 0, policy_,
                                  open ? spread_highlight_ : 0,
                                  open ? ShownScroll(card.id, now) : 0.0,
                                  layout_.mode);
  if (open) shown.generation = spread_generation_;
  else if (basis != spreads_shown_.end())
    shown.generation = basis->second.generation;
  // A member behind the top is a sheet until its face has faded in.
  const auto face = [&](Id window, bool top) {
    const auto it = faces_.find(window);
    return top ? 1.0
               : !open || it == faces_.end()
                     ? 0.0
                     : SampleOpacity(it->second, now);
  };
  if (!open) {
    // Gathering: the members spring back to their tucked places, which take
    // no input. Only the top window still shows its page.
    shown.gathering = true;
    shown.members.clear();
    shown.track = shown.thumb = shown.track_hit = {};
    const std::size_t count = card.windows.size();
    const auto tucked = SpreadRest(CurrentBasis(card, false), pane.bounds);
    for (std::size_t i = 0; i < count; ++i) {
      const auto slot = tucked.at(card.windows[i]);
      const double title = std::min(policy_.title_height, slot.height);
      const bool top = i + 1 == count;
      shown.members.push_back({card.windows[i], {}, slot,
                               {slot.x, slot.y, slot.width, title},
                               {slot.x, slot.y + title, slot.width,
                                top ? std::max(0.0, slot.height - title) : 0},
                               top, false, 0, false, face(card.windows[i], top)});
    }
  }
  // A cascade member has one title row with the count immediately before
  // its only action, the window menu. The collapsed pane may instead put its
  // controls on a second row with navigation; its count position does not
  // describe the expanded member.
  const auto fallback = MotionHitRegions(pane.bounds, layout_.mode, policy_, {},
                                         card.windows.size()).stack;
  const auto within = [](Bounds r, Bounds outer) {
    return r.x >= outer.x - 1e-6 && r.y >= outer.y - 1e-6 &&
           r.right() <= outer.right() + 1e-6 && r.bottom() <= outer.bottom() + 1e-6;
  };
  const auto place_count = [&](const SpreadMember& top, Bounds outer) {
    Bounds count{fallback.x + top.frame.x - pane.bounds.x, top.title.y,
                 fallback.width, fallback.height};
    if (const auto& m = policy_.window_chrome; m && m->stack_count_digit_width > 0) {
      count.width = StackCountWidth(card.windows.size(), *m);
      count.height = m->stack_count_height;
      count.x = top.title.right() - m->padding_right - m->action_size -
                m->action_gap - count.width;
      const double lights_right =
          top.title.x + m->padding_left + m->lights_margin_left + 3 * m->light_size;
      if (count.x < lights_right + 2 * m->gap + m->spread_favicon_width)
        return Bounds{};
    }
    count.y = top.title.y + (top.title.height - count.height) / 2;
    return count.width > 0 && count.height > 0 && within(count, top.title) &&
                   within(count, outer) ? count : Bounds{};
  };
  const bool show_count = !shown.members.empty() && shown.members.back().active;
  // A press lands at the resting position even while the members are moving.
  if (open && show_count)
    shown.count_hit = place_count(shown.members.back(), shown.bounds);

  // A member is its rest frame plus its springing offset, raised by its
  // lift. The hit strip follows the shown scroll, independent of the opening
  // offset as before; the painted extent grows to hold opening/lifting members.
  for (auto& member : shown.members) {
    std::array<double, 4> shift{};
    if (const auto it = spread_offsets_.find(member.window); it != spread_offsets_.end())
      for (std::size_t i = 0; i < 4; ++i) shift[i] = SampleChannel(it->second[i], now).value;
    const auto lift = lifts_.find(member.window);
    member.face = face(member.window, member.active);
    member.lift = lift == lifts_.end() ? 0 : SampleChannel(lift->second, now).value;
    member.lifted = open && member.window == lifted_;
    const double dy = shift[1] - member.lift;
    member.frame = {member.frame.x + shift[0], member.frame.y + dy,
                    member.frame.width + shift[2], member.frame.height + shift[3]};
    member.title = {member.frame.x, member.title.y + dy, member.frame.width,
                    member.title.height};
    member.preview = {member.frame.x, member.preview.y + dy, member.frame.width,
                      std::max(0.0, member.preview.height + shift[3])};
    const Bounds strip = open ? Bounds{member.bounds.x + shift[0], member.bounds.y + dy,
                                       member.bounds.width + shift[2],
                                       member.bounds.height}
                              : member.frame;
    if (strip.width > 0 && strip.height > 0) {
      const double left = std::min(shown.clip.x, strip.x),
                   upper = std::min(shown.clip.y, strip.y);
      shown.clip = {left, upper, std::max(shown.clip.right(), strip.right()) - left,
                    std::max(shown.clip.bottom(), strip.bottom()) - upper};
    }
  }
  if (show_count) {
    shown.count = place_count(shown.members.back(), shown.clip);
    shown.count_pressed = open && shown.count.width > 0;
  }
  if (open && stack_tilings_.contains(card.id))
    shown.footer = {shown.bounds.x,
                    shown.bounds.bottom() - policy_.spread_footer_inset - policy_.control_size,
                    shown.bounds.width, policy_.control_size};
  return shown;
}
Presentation CanvasEngine::ProjectFrame(const MotionFrame& frame, bool include_native_offscreen) const {
  return ProjectFrameImpl(frame, include_native_offscreen, false);
}
Presentation CanvasEngine::ProjectInputFrame(const MotionFrame& frame) const {
  return ProjectFrameImpl(frame, false, true);
}
Presentation CanvasEngine::ProjectFrameImpl(const MotionFrame& frame, bool include_native_offscreen,
                                          bool include_native_input_barriers) const {
  const double now=frame.time_ms;
  Presentation out;
  std::vector<Placement> panes;
  for (const auto& sample:frame.samples)
    if (sample.role==MotionRole::kPane) panes.push_back({sample.card,sample.bounds});
  if (layout_.mode == Mode::kMultitask && layout_.tree) {
    auto g = PlaceTree(*layout_.tree, viewport_, policy_, 1, MultitaskSpacing(policy_));
    out.dividers = g.dividers;
    out.feasible = g.feasible;
  }
  if (layout_.mode == Mode::kFocus)
    if (const auto* dock = FindMapDock(layout_, layout_.active)) {
      const auto geometry = PlaceMapDock(layout_, *dock, viewport_, policy_);
      out.dividers = geometry.dividers;
      out.feasible = geometry.feasible;
    }
  if (frame.animating && layout_.mode!=Mode::kMap) out.dividers=frame.dividers;
  auto members = [&](Id ref) {
    if (const auto* node = FindMapDockNode(layout_, ref))
      return MapDockMembers(layout_, *node);
    return std::vector<Id>{ref};
  };
  auto pose = [&](Id ref, bool world) -> std::optional<Bounds> {
    const auto ids = members(ref);
    std::optional<Bounds> result;
    for (Id id : ids) {
      Bounds r;
      if (world) {
        const auto* card = FindCard(layout_, id);
        if (!card) return {};
        r = card->bounds;
      } else {
        const auto it =
            std::find_if(panes.begin(), panes.end(),
                         [&](const auto& pane) { return pane.card == id; });
        if (it == panes.end()) return {};
        r = it->bounds;
      }
      if (!result)
        result = r;
      else {
        const double right = std::max(result->right(), r.right()),
                     bottom = std::max(result->bottom(), r.bottom());
        result->x = std::min(result->x, r.x);
        result->y = std::min(result->y, r.y);
        result->width = right - result->x;
        result->height = bottom - result->y;
      }
    }
    return result;
  };
  // Multitask neighbours share a gutter rather than an edge.
  const double gutter = layout_.mode == Mode::kMultitask ? policy_.pane_gutter : 0;
  auto shared = [&](Bounds a, Bounds b, Axis axis) -> std::optional<Bounds> {
    const bool across = axis == Axis::kAcross;
    const double gap = across ? b.x - a.right() : b.y - a.bottom();
    if (!GapMatchesGutter(gap, gutter, 1e-6)) return {};
    const double low = across ? std::max(a.y, b.y) : std::max(a.x, b.x);
    const double high = across ? std::min(a.bottom(), b.bottom())
                               : std::min(a.right(), b.right());
    if (high <= low) return {};
    const Point center =
        across ? Point{b.x - gap / 2, (low + high) / 2}
               : Point{(low + high) / 2, b.y - gap / 2};
    return Bounds{center.x - 36, center.y - 14, 72, 28};
  };
  for (const auto& node : layout_.map_docks) {
    const auto a = pose(node.first, false), b = pose(node.second, false);
    if (a && b)
      if (auto button = shared(*a, *b, node.axis))
        out.unlink_controls.push_back({node.id, *button});
  }
  if (policy_.linking_enabled && layout_.mode == Mode::kMultitask) {
    std::vector<Id> roots;
    for (const auto& pane : panes) {
      const auto* group = FindMapDock(layout_, pane.card);
      const Id root = group ? group->id : pane.card;
      if (std::find(roots.begin(), roots.end(), root) == roots.end())
        roots.push_back(root);
    }
    for (Id a : roots)
      for (Id b : roots)
        if (a != b) {
          const auto x = pose(a, false), y = pose(b, false);
          if (!x || !y) continue;
          for (auto axis : {Axis::kAcross, Axis::kDown})
            if (auto button = shared(*x, *y, axis)) {
              const bool target_first = members(a).size() > members(b).size();
              out.link_controls.push_back(
                  {members(target_first ? b : a).front(),
                   members(target_first ? a : b).front(),
                   axis == Axis::kAcross
                       ? (target_first ? DropZone::kRight : DropZone::kLeft)
                       : (target_first ? DropZone::kBottom : DropZone::kTop),
                   *button});
            }
        }
  }
  if (layout_.mode == Mode::kMap) {
    for (const auto& dock : layout_.map_docks) {
      const auto first = pose(dock.first, true);
      if (!first) continue;
      const auto r =
          ProjectMap(*first, viewport_, layout_.camera_x, layout_.camera_y);
      const bool across = dock.axis == Axis::kAcross;
      const Bounds line = across ? Bounds{r.right(), r.y, 0, r.height}
                                 : Bounds{r.x, r.bottom(), r.width, 0};
      const Bounds hit = across ? Bounds{line.x - 6, line.y, 12, line.height}
                                : Bounds{line.x, line.y - 6, line.width, 12};
      out.dividers.push_back({dock.id, dock.axis, line, hit, line});
    }
    if (gesture_.dock_hold.armed) {
      const auto& drop = gesture_.dock_hold.contact;
      const auto* target = FindCard(layout_, drop.card);
      if (target) {
        const auto* group = FindMapDock(layout_, target->id);
        auto r =
            ProjectMap(group ? MapDockBounds(layout_, *group) : target->bounds,
                       viewport_, layout_.camera_x, layout_.camera_y);
        if (drop.zone == DropZone::kLeft) r.width = 5;
        if (drop.zone == DropZone::kRight) {
          r.x = r.right() - 5;
          r.width = 5;
        }
        if (drop.zone == DropZone::kTop) r.height = 5;
        if (drop.zone == DropZone::kBottom) {
          r.y = r.bottom() - 5;
          r.height = 5;
        }
        out.dock_preview = r;
        out.dock_progress =
            DockHoldProgress(gesture_.dock_hold, now, policy_.dock_hold_ms);
      }
    }
  }
  out.drop = ShownDrop();
  for (const auto& sample:frame.samples) {
    if (sample.role==MotionRole::kDrag) {
      out.ghost=sample.bounds;out.ghost_window=sample.window;
      out.ghost_opacity=sample.opacity;
      continue;
    }
    const Card retired{sample.card,{}, {sample.window}};
    const auto* c = FindCard(layout_, sample.card);
    if (!c) c=&retired;
    const auto r = sample.bounds;
    const bool native = frame.native_geometry && frame.native_geometry->windows.contains(sample.window);
    const Mode shown_mode = native && frame.native_projection ? frame.native_projection->mode : layout_.mode;
    if (!native && !MotionSampleVisible(sample, viewport_)) continue;
    HairlineBar hairline;
    if (policy_.hairline_title_bars && shown_mode == Mode::kMultitask) {
      // Older replay frames have no separate title-bar pose.
      const auto phase =
          sample.hairline ? *sample.hairline : PaneBarPhase(c->id, now);
      hairline = MotionHairlineBar(r, policy_, phase.open, phase.drop);
    }
    const bool stack_target = sample.role == MotionRole::kPane &&
        out.drop.zone == DropZone::kStack && out.drop.card == c->id;
    auto h = MotionHitRegions(r, shown_mode, policy_, hairline,
                              c->windows.size() + stack_target);
    if (sample.fit_content)
      h.content = MotionSampleContentBounds(sample, layout_.mode, policy_);
    const bool selected =
        std::find(gesture_.selection.begin(), gesture_.selection.end(),
                  c->id) != gesture_.selection.end();
    Id top = sample.window;
    if (gesture_.kind == GestureKind::kTileDrag && gesture_.card == c->id &&
        gesture_.moved && gesture_.drop.valid &&
        gesture_.drop.zone == DropZone::kStack && c->windows.size() > 1)
      top = c->windows[c->windows.size() - 2];
    // A Map card with a linked partner flush below it has no room for edges.
    const std::size_t cue_members =
        layout_.mode == Mode::kMap && MapDockCoversBelow(layout_, *c)
            ? 1 : c->windows.size();
    out.cards.push_back({c->id, top, r, h, selected, layout_.active == c->id,
                         c->windows.size(),
                         FindMapDock(layout_, c->id) != nullptr,
                         sample.opacity,sample.interactive,sample.frozen,
                         sample.content_extent, sample.role == MotionRole::kOutgoing,
                         PlaceStackCue(r, cue_members, layout_.mode, viewport_,
                                       policy_),
                         DimTarget(c->id) < 1, Dim(c->id, now)});
    out.cards.back().hairline = hairline;
    if (native) {
      const auto observed = frame.native_geometry->observations.find(top);
      if (!frame.native_projection) { out.cards.pop_back(); continue; }
      const auto& context = *frame.native_projection;
      auto body = observed == frame.native_geometry->observations.end()
          ? std::optional<PresentedCard>{}
          : ResolveNativeCard(out.cards.back(), observed->second, context.mode,
              policy_, context.world_to_dip, frame.native_geometry->dip_to_logical);
      if (!body && include_native_input_barriers) {
        const auto barrier = native_input_barriers_.find(top);
        if (barrier != native_input_barriers_.end()) body = barrier->second;
      }
      // Input-only barriers cannot become browser holes or native placements.
      if (!body) { out.cards.pop_back(); continue; }
      if (!native_interactive_resize_supported_ && body->native_body) {
        // Without compositor interactive resize support (interface version 1),
        // do not offer resize handles on native cards.
        body->native_body->resize_width = false;
        body->native_body->resize_height = false;
        body->hits.resize = body->hits.resize_left = {};
      }
      if (interactive_native_resize_ &&
          interactive_native_resize_->window == top) {
        body->interactive_native_resizing = true;
        body->interactive_resize_pointer = interactive_native_resize_->pointer_dip;
        if (interactive_native_resize_->live_body_dip && body->native_body) {
          const Bounds live_body = *interactive_native_resize_->live_body_dip;
          const double title = MotionTitleHeight(
              {live_body.x, live_body.y, live_body.width,
               std::numeric_limits<double>::infinity()},
              context.mode, policy_);
          body->bounds = {live_body.x, live_body.y - title, live_body.width,
                          live_body.height + title};
          body->native_body->bounds = live_body;
          body->native_body->logical_extent = {
              0, 0, interactive_native_resize_->applied_extent.width,
              interactive_native_resize_->applied_extent.height};
          body->hits = MotionHitRegions(body->bounds, context.mode, policy_,
                                        body->hairline, body->stack_size);
          body->hits.content = live_body;
        }
      }
      out.cards.back() = *body;
      auto visibility = sample;
      visibility.bounds = body->bounds;
      if (!include_native_offscreen && !MotionSampleVisible(visibility, context.viewport)) {
        out.cards.pop_back(); continue;
      }
      out.cards.back().stack_cue = PlaceStackCue(body->bounds, cue_members,
          context.mode, context.viewport, policy_);
    }
    if (sample.role == MotionRole::kPane && top == Top(*c))
      if (const auto tiling = stack_tilings_.find(c->id); tiling != stack_tilings_.end())
        out.cards.back().tiling = {
            c->windows.size(), tiling->second, !tiling->second,
            tiling->second ? TileBlock::kNone : TileBlock::kTooManyWindows};
  }
  if (gesture_.kind == GestureKind::kSelection && gesture_.moved) {
    const auto end = ToWorld(gesture_.current, viewport_, layout_.camera_x,
                             layout_.camera_y);
    const auto a = ProjectMap(SelectionBounds(gesture_.world_start, end),
                              viewport_, layout_.camera_x, layout_.camera_y);
    out.selection_box = a;
    const auto outcome = OutcomeForSelection(gesture_);
    out.feasible = outcome != SelectionOutcome::kTooMany;
    const Bounds mini{viewport_.right() - 240, viewport_.bottom() - 170, 220, 140};
    SelectionProposal proposal{
        .outcome = outcome,
        .count = gesture_.selection.size(),
        .frame = mini,
        .aspect = host_viewport_.width / host_viewport_.height};
    if (outcome == SelectionOutcome::kFocus) {
      if (const auto* card = FindCard(layout_, gesture_.selection.front()))
        proposal.focus_window = Top(*card);
    }
    out.selection_proposal = proposal;
    for (const auto& [card, axes] : selection_preview_channels_) {
      const auto r = SampleRectangle(axes, now);
      out.selection_preview.push_back(
          {card,
           {mini.x + (r.x - host_viewport_.x) * mini.width / host_viewport_.width,
            mini.y + (r.y - host_viewport_.y) * mini.height / host_viewport_.height,
            r.width * mini.width / host_viewport_.width,
            r.height * mini.height / host_viewport_.height}});
    }
  }
  // Every dragged window is the same ghost, directly under the pointer.
  if (Ghosting()) {
    out.ghost = GhostAt(gesture_.current);
    out.ghost_opacity = policy_.ghost_opacity;
    out.ghost_window = gesture_.window;
  }
  if (out.ghost) out.ghost_outline = SampleOpacity(ghost_outline_, now);
  // Only feasible hotspots are shown: an invalid target is never reported. It
  // slides between targets and fades in where it first appears; a rectangle
  // that follows the pointer (a pulled-out member's place on open Map) does so
  // at once.
  if (out.drop.valid) {
    out.drop_target_box = DropTargetBox(out.drop);
    out.drop_opacity = 1;
    if (drop_shown_) {
      out.drop.highlight = SampleRectangle(drop_slide_, now);
      out.drop_target_box = SampleRectangle(drop_target_slide_, now);
      out.drop_opacity = SampleOpacity(drop_appear_, now);
    }
  }
  // A dragged or focused divider reports its extents and detents.
  const Id readout = gesture_.kind == GestureKind::kDivider ? gesture_.node
                                                             : focused_divider_;
  if (readout && layout_.mode == Mode::kMultitask && layout_.tree)
    if (const auto split =
            MeasureSplit(*layout_.tree, readout, viewport_, policy_)) {
      const auto shown =
          std::find_if(out.dividers.begin(), out.dividers.end(),
                       [&](const auto& d) { return d.node == readout; });
      if (shown != out.dividers.end()) {
        const bool dragging = gesture_.kind == GestureKind::kDivider;
        out.divider_readout = DividerReadout{
            readout, split->axis, shown->gutter, split->leading,
            split->length - split->leading,
            SplitDetents(*split, dragging ? gesture_.divider_detent : 0),
            dragging};
      }
    }
  // Retain older gathers beneath the open spread. With no open spread the
  // newest gather keeps the original stack_spread slot for existing adapters.
  std::vector<std::pair<Id, bool>> spreads;
  for (const auto& [id, basis] : spreads_shown_)
    if (id != spread_card_ && !basis.open && StackMoving(basis, now))
      spreads.push_back({id, false});
  std::sort(spreads.begin(), spreads.end(), [&](const auto& a, const auto& b) {
    return spreads_shown_.at(a.first).generation < spreads_shown_.at(b.first).generation;
  });
  if (spread_card_) spreads.push_back({spread_card_, true});
  std::vector<StackSpread> shown_spreads;
  for (const auto& [id, open] : spreads) {
    const auto* card = FindCard(layout_, id);
    const auto* anchor = SpreadAnchor(out.cards, id);
    if (!card || !anchor) continue;
    shown_spreads.push_back(PresentSpread(*card, *anchor, open, now));
    for (auto& copy : out.cards)
      if (copy.card == id) copy.stack_cue = {0, {}, copy.bounds};
  }
  if (!shown_spreads.empty()) {
    out.stack_spread = std::move(shown_spreads.back());
    shown_spreads.pop_back();
  }
  out.gathering_spreads = std::move(shown_spreads);
  // A stack-onto target previews its next layered edge, fading in.
  if (out.drop.zone == DropZone::kStack)
    if (const auto* target = FindCard(layout_, out.drop.card)) {
      const auto shown = std::find_if(out.cards.begin(), out.cards.end(), [&](const auto& c) {
        return c.card == target->id && !c.retiring;
      });
      if (shown != out.cards.end()) {
        const std::size_t layer = std::min<std::size_t>(target->windows.size(), 2);
        out.drop_edge = PlaceStackCue(shown->bounds, layer + 1, layout_.mode, viewport_,
                                      policy_).edge_bounds[layer - 1];
        out.drop_reveal = drop_reveal_card_ == target->id
            ? SampleOpacity(drop_reveal_, now) : 0;
      }
    }
  const Bounds native_viewport = frame.native_projection ? frame.native_projection->viewport : viewport_;
  if (frame.native_geometry)
    out.native_placement_ready = ResolveNativeChromeOverlays(out.cards, native_viewport, 4096, policy_);
  return out;
}
}  // namespace holodesk::canvas
