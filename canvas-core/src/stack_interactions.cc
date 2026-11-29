#include "canvas_core/layout_types.h"

#include <algorithm>
#include <array>
#include <utility>

#include "canvas_core/motion_plan.h"

namespace holodesk::canvas {
namespace {
// A cascade compressed to fit exactly can round a hair past its room; that
// is no distance to scroll.
constexpr double kScrollTolerance = 1e-6;
Bounds Clip(Bounds a, Bounds b) {
  const double x = std::max(a.x, b.x), y = std::max(a.y, b.y);
  return {x, y, std::max(0.0, std::min(a.right(), b.right()) - x),
          std::max(0.0, std::min(a.bottom(), b.bottom()) - y)};
}
bool HasMember(const Card* card, Id window) {
  return card && card->windows.size() > 1 &&
         std::find(card->windows.begin(), card->windows.end(), window) !=
             card->windows.end();
}
bool PrepareStackTiles(Layout& layout, Bounds viewport, const Policy& policy) {
  if (layout.mode != Mode::kFocus) return true;
  const auto* group = FindMapDock(layout, layout.active);
  const auto selected = group ? MapDockMembers(layout, *group)
                               : std::vector<Id>{layout.active};
  auto tree = BuildWorkspaceTiles(layout, selected, viewport, policy,
                                   &layout.next_id);
  if (!tree) return false;
  layout.tree = std::move(tree);
  layout.mode = Mode::kMultitask;
  return true;
}
}  // namespace
StackSpread ProjectStackSpread(const Card& card, Bounds anchor, Bounds viewport,
                               double scroll, const Policy& p, Id highlight,
                               std::optional<double> shown_scroll, Mode mode) {
  StackSpread out;
  out.card = card.id;
  const std::size_t count = card.windows.size();
  if (count < 2 || anchor.width <= 0 || anchor.height <= 0 ||
      viewport.width <= 0 || viewport.height <= 2 * p.spread_margin)
    return out;
  // The cascade stays inside the viewport less its top and bottom margins.
  const double room = viewport.height - 2 * p.spread_margin;
  const double top_limit = viewport.y + p.spread_margin;
  const double height = anchor.height;
  double step = p.spread_step;
  if ((count - 1) * step + height > room)
    step = std::max(p.spread_min_step, (room - height) / double(count - 1));
  const double total = (count - 1) * step + height;
  const double shown = std::min(total, room);
  out.step = step;
  out.max_scroll = total - room > kScrollTolerance ? total - room : 0;
  out.scroll = std::clamp(scroll, 0.0, out.max_scroll);
  out.shown_scroll = shown_scroll.value_or(out.scroll);
  // Anchored at the card's on-screen top-left, moved only as far as the
  // viewport and its margins require.
  const double width = std::min(anchor.width, viewport.width);
  const double x = std::clamp(anchor.x, viewport.x, viewport.right() - width);
  const double y = out.max_scroll > 0
      ? top_limit : std::max(top_limit, std::min(anchor.y, top_limit + room - shown));
  out.bounds = out.clip = {x, y, width, shown};
  if (out.max_scroll > 0) {
    const double gap = mode == Mode::kMultitask
                           ? (p.pane_gutter - p.spread_track_width) / 2
                           : p.spread_track_gap;
    double rail = out.bounds.right() + gap;
    if (rail + p.spread_track_width > viewport.right())
      rail = out.bounds.right() - gap - p.spread_track_width;
    rail = std::clamp(rail, viewport.x,
                     std::max(viewport.x, viewport.right() - p.spread_track_width));
    out.track = {rail, out.bounds.y, p.spread_track_width, out.bounds.height};
    out.track_hit = Clip({rail - p.spread_track_band, out.bounds.y,
                          p.spread_track_width + 2 * p.spread_track_band,
                          out.bounds.height}, viewport);
    const double thumb_height =
        std::min(out.track.height,
                 std::max(p.control_size, out.bounds.height * out.bounds.height /
                                             (out.max_scroll + out.bounds.height)));
    out.thumb = {out.track.x,
                 out.track.y + std::clamp(out.shown_scroll, 0.0, out.max_scroll) /
                                   out.max_scroll *
                                   (out.track.height - thumb_height),
                 out.track.width, thumb_height};
  }
  const double title = std::min(p.title_height, step);
  for (std::size_t i = 0; i < count; ++i) {
    const bool top = i + 1 == count;
    const Bounds frame{x, y + i * step - out.shown_scroll, width, height};
    const Bounds strip{frame.x, frame.y, width, top ? height : step};
    const auto hit = Clip(strip, out.bounds);
    if (hit.width <= 0 || hit.height <= 0) continue;
    out.members.push_back({card.windows[i], hit, frame,
                           {frame.x, frame.y, width, title},
                           {frame.x, frame.y + title, width,
                            std::max(0.0, strip.height - title)},
                           top, card.windows[i] == highlight, 0, false});
  }
  return out;
}
double RevealSpreadMember(const Card& card, const StackSpread& spread,
                          Id window, const Policy& p) {
  const auto it = std::find(card.windows.begin(), card.windows.end(), window);
  if (it == card.windows.end() || spread.max_scroll <= 0) return spread.scroll;
  // Card intoView: make room for the lift above the whole strip. For the
  // top member expose its title plus a strip of the page, not its whole page.
  const auto index = static_cast<std::size_t>(it - card.windows.begin());
  const double at = index * spread.step;
  const double start = at - p.stack_lift;
  const double end = at + (index + 1 == card.windows.size()
                              ? p.spread_step
                              : std::max(spread.step, p.title_height));
  double scroll = spread.scroll;
  if (end - scroll > spread.bounds.height) scroll = end - spread.bounds.height;
  if (start < scroll) scroll = start;
  return std::clamp(scroll, 0.0, spread.max_scroll);
}
bool SameStackContext(const StackContexts& contexts, const Card& a,
                      const Card& b) {
  if (contexts.empty()) return true;
  const std::string* expected = nullptr;
  for (const auto* card : {&a, &b})
    for (Id window : card->windows) {
      const auto it = contexts.find(window);
      if (it == contexts.end() || (expected && it->second != *expected))
        return false;
      expected = &it->second;
    }
  return true;
}
bool MergeStacks(Layout& layout, Id source, Id target,
                 const StackContexts& contexts, const Policy& policy) {
  const auto* from = FindCard(layout, source);
  const auto* to = FindCard(layout, target);
  // Linked cards never join a stack this way; their link would have to break.
  if (source == target || !from || !to || FindMapDock(layout, source) ||
      FindMapDock(layout, target) || !SameStackContext(contexts, *from, *to))
    return false;
  auto next = layout;
  const auto members = from->windows;
  auto* card = FindCard(next, target);
  card->windows.insert(card->windows.end(), members.begin(), members.end());
  std::erase_if(next.cards, [&](const Card& c) { return c.id == source; });
  if (next.tree) next.tree = RemoveLeaf(*next.tree, source);
  next.active = target;
  // The merged stack now shows edges, which collision keeps clear as the
  // stack's own reserve; nudge its neighbours out of them.
  next.cards = RepairMapGroups(next, target, policy.map_gap);
  if (!ValidateLayout(next, policy).empty()) return false;
  layout = std::move(next);
  return true;
}
bool ActivateStackWindow(Layout& layout, Id source, Id window) {
  auto* card = FindCard(layout, source);
  if (!HasMember(card, window) || Top(*card) == window) return false;
  std::erase(card->windows, window);
  card->windows.push_back(window);
  layout.active = source;
  return true;
}
bool StackWindowOnto(Layout& layout, Id source, Id window, Id target,
                     const Policy& policy, const StackContexts& contexts) {
  const auto* from = FindCard(layout, source);
  const auto* to = FindCard(layout, target);
  if (!HasMember(from, window) || !to || source == target ||
      !SameStackContext(contexts, {0, {}, {window}}, *to))
    return false;
  if (layout.mode != Mode::kMap &&
      (layout.mode != Mode::kMultitask || !layout.tree ||
       !FindLeaf(*layout.tree, source) || !FindLeaf(*layout.tree, target)))
    return false;

  auto next = layout;
  std::erase(FindCard(next, source)->windows, window);
  FindCard(next, target)->windows.push_back(window);
  next.active = target;
  if (!ValidateLayout(next, policy).empty()) return false;
  layout = std::move(next);
  return true;
}

bool DetachStackWindow(Layout& layout, Id source, Id window, const Drop& drop,
                       Bounds viewport, const Policy& policy,
                       std::optional<Bounds> map_viewport,
                       const StackContexts& contexts) {
  if (!drop.valid) return false;
  if (drop.zone == DropZone::kStack)
    return StackWindowOnto(layout, source, window, drop.card, policy, contexts);
  const auto* original = FindCard(layout, source);
  if (!HasMember(original, window) ||
      (policy.max_cards && layout.cards.size() >= policy.max_cards))
    return false;
  auto next = layout;
  if (!PrepareStackTiles(next, viewport, policy)) return false;
  const Id added = next.next_id++;
  const auto original_bounds = original->bounds;
  std::erase(FindCard(next, source)->windows, window);
  next.cards.push_back({added, original_bounds, {window}});
  if (layout.mode == Mode::kMap) {
    const auto world = UnprojectMapCard(drop.highlight, viewport,
        layout.camera_x, layout.camera_y, MapCardInset(original_bounds, viewport, policy));
    const auto desired = ClampMap({world.x, world.y, original_bounds.width,
                                    original_bounds.height});
    FindCard(next, added)->bounds = desired;
    next.cards = RepairMapGroups(next, added, policy.map_gap);
  } else if (next.mode == Mode::kMultitask) {
    if (drop.zone == DropZone::kNone || drop.zone == DropZone::kCenter)
      return false;
    ReleaseMapDocksForCards(next, {drop.card});
    if (!SplitTop(next, added, drop.card, drop.zone, viewport, policy))
      return false;
    next.cards = MapAfterMultitaskEdit(
        next, layout.cards, viewport, policy, map_viewport,
        layout.tree ? &*layout.tree : nullptr);
  } else
    return false;
  next.active = added;
  if (!ValidateLayout(next, policy).empty()) return false;
  layout = std::move(next);
  return true;
}
Drop PreviewStackDrop(const Layout& layout, Id source, Id window, Point point,
                      Bounds viewport, const Policy& policy,
                      std::optional<Bounds> map_viewport, Drop previous,
                      const StackContexts& contexts,
                      const std::map<Id, double>& bar_drops) {
  const auto* card = FindCard(layout, source);
  if (!HasMember(card, window) || !viewport.contains(point)) return {};
  const auto validate = [&](Id target, DropZone zone, Bounds highlight) {
    Drop drop{target, zone, highlight, true};
    auto draft = layout;
    drop.valid = DetachStackWindow(draft, source, window, drop, viewport, policy,
                                   map_viewport, contexts);
    return drop;
  };

  if (layout.mode == Mode::kMap) {
    for (const auto& other : layout.cards) {
      if (other.id == source) continue;
      const auto title = MotionHitRegions(
          ProjectMapCard(other.bounds, viewport, layout.camera_x,
                         layout.camera_y, MapCardInset(other.bounds, viewport, policy,
                                                       other.windows.size())),
          Mode::kMap, policy).title;
      if (!title.contains(point)) continue;
      const auto onto = validate(other.id, DropZone::kStack, title);
      if (onto.valid) return onto;
    }
    const double scale = MapScale(viewport);
    const auto world = ToWorld(point, viewport, layout.camera_x, layout.camera_y);
    // The card lands where its ghost was, its title bar under the pointer.
    const auto desired = ClampMap({world.x - card->bounds.width / 2,
                                   world.y - (policy.ghost_pointer_offset +
                                              MapCardInset(card->bounds, viewport, policy)) / scale,
                                   card->bounds.width, card->bounds.height});
    return validate(source, DropZone::kNone,
                    ProjectMapCard(desired, viewport, layout.camera_x,
                                   layout.camera_y, MapCardInset(desired, viewport, policy)));
  }

  auto tiled = layout;
  if (!PrepareStackTiles(tiled, viewport, policy) || !tiled.tree) return {};
  const auto panes =
      PlaceTree(*tiled.tree, viewport, policy, 1, MultitaskSpacing(policy)).panes;
  const auto* pane = PaneAt(panes, point, policy);
  if (!pane) return {};
  if (!pane->bounds.contains(point) && previous.card)
    return validate(previous.card, previous.zone, previous.highlight);

  const auto r = pane->bounds;
  if (layout.mode == Mode::kMultitask && pane->card != source) {
    const auto drop = bar_drops.find(pane->card);
    const auto title = TileDropTitleBand(
        r, policy, drop == bar_drops.end() ? 0 : drop->second);
    auto reach = title;
    if (previous.valid && previous.card == pane->card &&
        previous.zone == DropZone::kStack)
      reach.height += policy.hotspot_hysteresis;
    if (reach.contains(point)) {
      const auto onto = validate(pane->card, DropZone::kStack, title);
      if (onto.valid) return onto;
    }
  }

  const double x = std::clamp((point.x - r.x) / r.width, 0.0, 1.0);
  const double y = std::clamp((point.y - r.y) / r.height, 0.0, 1.0);
  std::array sides{std::pair{x, DropZone::kLeft},
                   std::pair{1 - x, DropZone::kRight},
                   std::pair{y, DropZone::kTop},
                   std::pair{1 - y, DropZone::kBottom}};
  std::stable_sort(sides.begin(), sides.end(), [](auto a, auto b) {
    return a.first < b.first;
  });
  Drop closest;
  for (const auto& side : sides) {
    const auto zone = side.second;
    const auto candidate = validate(pane->card, zone, SplitDropHighlight(r, zone));
    if (candidate.valid) return candidate;
    if (!closest.card) closest = candidate;
  }
  return closest;
}
}  // namespace holodesk::canvas
