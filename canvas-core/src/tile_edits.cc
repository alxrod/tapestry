#include "canvas_core/layout_types.h"
#include "canvas_core/motion_plan.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <set>
#include <utility>

namespace holodesk::canvas {
namespace {
// The source's top window may join the target's stack.
bool TopJoins(const StackContexts& contexts, const Card& from, const Card& to) {
  return !from.windows.empty() &&
         SameStackContext(contexts, {0, {}, {Top(from)}}, to);
}

bool CanAllocateLayoutIdentities(const Layout& layout, Id count) {
  Id reserved = 0;
  for (const auto& card : layout.cards) reserved = std::max(reserved, card.id);
  for (const auto& dock : layout.map_docks) reserved = std::max(reserved, dock.id);
  std::function<void(const Tile&)> reserve = [&](const Tile& tile) {
    reserved = std::max(reserved, tile.id);
    for (const auto& child : tile.children) reserve(child);
  };
  if (layout.tree) reserve(*layout.tree);
  return layout.next_id > reserved &&
         count <= std::numeric_limits<Id>::max() - layout.next_id;
}

Tile EqualPanes(std::vector<Tile> leaves, Axis axis, double extent,
                double gutter, Id& next_id) {
  const double total = static_cast<double>(leaves.size());
  const double each = (extent - (total - 1) * gutter) / total;
  const auto build = [&](auto&& self, std::size_t first, std::size_t count) -> Tile {
    if (count == 1) return std::move(leaves[first]);
    const std::size_t leading = count / 2;
    // Both children include their internal gutters. Only the gutter between
    // them is excluded from the ratio. Halving the counts keeps the tree shallow.
    const double share = (leading * each + (leading - 1) * gutter) /
                         (count * each + (count - 2) * gutter);
    Tile split{next_id++, 0, axis, share, {}};
    split.children.push_back(self(self, first, leading));
    split.children.push_back(self(self, first + leading, count - leading));
    return split;
  };
  return build(build, 0, leaves.size());
}

template <typename Accept>
std::optional<StackTilePlan> FirstStackTilePlan(Bounds pane, std::size_t windows,
                                                const Policy& policy, Accept accepts) {
  if (windows < 2 || !AllocateCanvasViewport(pane, Mode::kMultitask).feasible ||
      !std::isfinite(policy.pane_gutter) || !std::isfinite(policy.min_width) ||
      !std::isfinite(policy.min_height) || policy.min_width <= 0 || policy.min_height <= 0)
    return {};
  const double gutter = std::max(0.0, policy.pane_gutter);
  const auto size = [&](std::size_t columns, std::size_t rows) {
    return Minimum{(pane.width - double(columns - 1) * gutter) / double(columns),
                   (pane.height - double(rows - 1) * gutter) / double(rows)};
  };
  constexpr double tolerance = 1e-6;
  const auto fits = [&](Minimum candidate) {
    return candidate.width + tolerance >= policy.min_width &&
           candidate.height + tolerance >= policy.min_height;
  };
  if (!fits(size(1, 1))) return {};
  const bool wide = pane.width >= pane.height;
  const std::size_t line_columns = wide ? windows : 1;
  const std::size_t line_rows = wide ? 1 : windows;
  const StackTilePlan line{line_columns, line_rows, false,
                           size(line_columns, line_rows)};
  if (fits(line.pane) && accepts(line)) return line;
  if (!fits(size(2, 2))) return {};

  std::vector<StackTilePlan> grids;
  for (std::size_t columns = 2; columns < windows; ++columns) {
    const std::size_t rows = 1 + (windows - 1) / columns;
    const auto candidate = size(columns, rows);
    if (candidate.width + tolerance < policy.min_width) break;
    if (fits(candidate)) grids.push_back({columns, rows, true, candidate});
  }
  const auto room = [&](const StackTilePlan& plan) {
    return std::min(plan.pane.width / policy.min_width,
                    plan.pane.height / policy.min_height);
  };
  std::stable_sort(grids.begin(), grids.end(), [&](const auto& a, const auto& b) {
    return room(a) > room(b);
  });
  for (const auto& grid : grids)
    if (accepts(grid)) return grid;
  return {};
}

Tile StackPaneTree(const std::vector<Tile>& leaves, const StackTilePlan& plan,
                   Bounds pane, double gutter, Id& next_id) {
  if (!plan.grid) {
    const bool row = plan.rows == 1;
    return EqualPanes(leaves, row ? Axis::kAcross : Axis::kDown,
                      row ? pane.width : pane.height, gutter, next_id);
  }
  std::vector<Tile> rows;
  for (auto first = leaves.begin(); first != leaves.end();) {
    const auto count = std::min(plan.columns, std::size_t(leaves.end() - first));
    const auto last = first + static_cast<std::ptrdiff_t>(count);
    rows.push_back(EqualPanes(std::vector<Tile>(first, last), Axis::kAcross,
                              pane.width, gutter, next_id));
    first = last;
  }
  return EqualPanes(std::move(rows), Axis::kDown, pane.height, gutter, next_id);
}
}  // namespace

std::optional<StackTilePlan> PlanStackTiles(Bounds pane, std::size_t windows,
                                           const Policy& policy) {
  return FirstStackTilePlan(pane, windows, policy, [](const StackTilePlan&) { return true; });
}

WindowTilingResult TileStackInPane(const Layout& current, Id card, Bounds viewport,
                                   const Policy& policy,
                                   std::optional<Bounds> map_viewport) {
  constexpr char kTooMany[] = "Too many windows to tile here.";
  if (const auto error = ValidateLayout(current, policy); !error.empty())
    return {{}, error};
  const auto* stack = FindCard(current, card);
  const auto* leaf = current.tree ? FindLeaf(*current.tree, card) : nullptr;
  if (current.mode != Mode::kMultitask || !stack || !leaf || stack->windows.size() < 2)
    return {{}, "Only a stack in a Multitask pane tiles its windows."};
  if (!AllocateCanvasViewport(viewport, Mode::kMultitask).feasible)
    return {{}, kTooMany};
  const std::size_t additional = stack->windows.size() - 1;
  if (policy.max_cards && additional > policy.max_cards - current.cards.size())
    return {{}, "Canvas card capacity exceeded."};
  constexpr Id maximum = std::numeric_limits<Id>::max();
  // Each additional window gets a card, a leaf and an enclosing split. The
  // existing leading leaf keeps its identity together with the top window.
  if (additional > maximum / 3 || !CanAllocateLayoutIdentities(current, 3 * Id(additional)))
    return {{}, "Canvas identity allocation is exhausted or invalid."};
  const auto spacing = MultitaskSpacing(policy);
  const auto before = PlaceTree(*current.tree, viewport, policy, 1, spacing);
  const auto pane = std::ranges::find(before.panes, card, &Placement::card);
  if (!before.feasible || pane == before.panes.end()) return {{}, kTooMany};

  auto draft = current;
  FindCard(draft, card)->windows = {Top(*stack)};
  std::vector<Tile> leaves{*leaf};
  for (auto window = stack->windows.rbegin() + 1; window != stack->windows.rend(); ++window) {
    const Id owner = draft.next_id++;
    draft.cards.push_back({owner, stack->bounds, {*window}});
    leaves.push_back({draft.next_id++, owner, Axis::kAcross, .5, {}});
  }
  draft.active = card;
  ReleaseMapDocksForCards(draft, {card});

  const double gutter = std::max(0.0, policy.pane_gutter);
  std::optional<Layout> tiled;
  // Try each arrangement from the same draft. Only the snapped Multitask
  // panes determine which candidate can commit.
  FirstStackTilePlan(pane->bounds, leaves.size(), policy,
      [&](const StackTilePlan& plan) {
        auto candidate = draft;
        *FindLeaf(*candidate.tree, card) =
            StackPaneTree(leaves, plan, pane->bounds, gutter, candidate.next_id);
        const auto after = PlaceTree(*candidate.tree, viewport, policy, 1, spacing);
        if (!after.feasible) return false;
        for (const auto& peer : before.panes) {
          if (peer.card == card) continue;
          const auto placed = std::ranges::find(after.panes, peer.card, &Placement::card);
          if (placed == after.panes.end() || placed->bounds != peer.bounds) return false;
        }
        candidate.cards = MapAfterMultitaskEdit(
            candidate, current.cards, viewport, policy, map_viewport,
            current.tree ? &*current.tree : nullptr);
        if (!ValidateLayout(candidate, policy).empty()) return false;
        tiled = std::move(candidate);
        return true;
      });
  if (!tiled) return {{}, kTooMany};
  return {std::move(tiled), {}};
}

bool MatchesTiledWindows(const Layout& layout, const std::vector<Id>& windows) {
  if (layout.mode != Mode::kMultitask || !layout.tree || windows.empty())
    return false;
  std::set<Id> remaining;
  for (Id window : windows) {
    const auto* card = WindowCard(layout, window);
    if (!window || !card || Top(*card) != window ||
        !remaining.insert(window).second)
      return false;
  }
  std::vector<const Tile*> pending{&*layout.tree};
  std::size_t leaves = 0;
  while (!pending.empty()) {
    const auto* tile = pending.back();
    pending.pop_back();
    if (tile->leaf()) {
      const auto* card = FindCard(layout, tile->card);
      if (!card || !remaining.erase(Top(*card))) return false;
      ++leaves;
    } else {
      for (const auto& child : tile->children) pending.push_back(&child);
    }
  }
  return leaves == windows.size() && remaining.empty();
}
WindowTilingResult TileSelectedWindows(const Layout& current,
                                       const std::vector<Id>& windows,
                                       Bounds viewport, const Policy& policy) {
  if (windows.size() < 2)
    return {{}, "Choose at least two windows to tile."};
  if (!std::isfinite(viewport.x) || !std::isfinite(viewport.y) ||
      !std::isfinite(viewport.width) || !std::isfinite(viewport.height) ||
      !std::isfinite(viewport.right()) || !std::isfinite(viewport.bottom()) ||
      !std::isfinite(viewport.width * viewport.height) ||
      viewport.width <= 0 || viewport.height <= 0)
    return {{}, "The tiling viewport must be finite and usable."};
  if (const auto error = ValidateLayout(current, policy); !error.empty())
    return {{}, error};

  std::set<Id> unique;
  std::map<Id, Id> first;
  for (Id window : windows) {
    const auto* card = WindowCard(current, window);
    if (!window || !card || !unique.insert(window).second)
      return {{}, "Choose existing, distinct canvas windows to tile."};
    first.try_emplace(card->id, window);
  }
  const auto additional = windows.size() - first.size();
  if (policy.max_cards && additional > policy.max_cards - current.cards.size())
    return {{}, "Canvas card capacity exceeded."};

  for (const auto& card : current.cards) {
    if (!std::isfinite(card.bounds.right()))
      return {{}, "Map placement exceeds finite coordinates."};
  }
  constexpr Id maximum = std::numeric_limits<Id>::max();
  if (windows.size() > maximum / 2 ||
      additional > maximum - (2 * Id(windows.size()) - 1) ||
      !CanAllocateLayoutIdentities(current, Id(additional) + (2 * Id(windows.size()) - 1)))
    return {{}, "Canvas identity allocation is exhausted or invalid."};

  auto next = current;
  std::vector<Id> sources;
  for (auto& card : next.cards) {
    const auto member = first.find(card.id);
    if (member == first.end()) continue;
    sources.push_back(card.id);
    std::erase_if(card.windows, [&](Id window) { return unique.contains(window); });
    card.windows.push_back(member->second);
  }
  // Explicit window selection must not expand to an unrequested linked peer.
  ReleaseMapDocksForCards(next, sources);
  std::vector<Id> selected;
  std::map<Id, double> right;
  for (Id window : windows) {
    const auto& source = *WindowCard(current, window);
    if (first.at(source.id) == window) {
      selected.push_back(source.id);
      continue;
    }
    const Id added = next.next_id++;
    auto bounds = source.bounds;
    const auto position =
        right.try_emplace(source.id, source.bounds.right() + policy.map_gap).first;
    bounds.x = position->second;
    position->second = bounds.right() + policy.map_gap;
    if (!std::isfinite(bounds.x) || !std::isfinite(bounds.right()))
      return {{}, "Map placement exceeds finite coordinates."};
    next.cards.push_back({added, bounds, {window}});
    selected.push_back(added);
  }
  next.cards = RepairMapGroups(next, sources.front(), policy.map_gap);
  if (const auto error = ValidateLayout(next, policy); !error.empty())
    return {{}, error};
  auto tree = BuildWorkspaceTiles(next, selected, viewport, policy, &next.next_id);
  if (!tree)
    return {{}, "These windows cannot fit usable panes. Enlarge the app or select fewer windows."};
  next.tree = std::move(tree);
  next.active = selected.front();
  next.mode = Mode::kMultitask;
  next.camera_y = 0;
  if (const auto error = ValidateLayout(next, policy); !error.empty())
    return {{}, error};
  return {std::move(next), {}};
}
bool SwapKeepsContexts(const StackContexts& contexts, const Card& a,
                       const Card& b) {
  if (a.windows.empty() || b.windows.empty()) return false;
  // Each stack moves intact, so distinct contexts can exchange slots; every
  // member must still have a context and match the other members of its stack.
  return SameStackContext(contexts, a, a) &&
         SameStackContext(contexts, b, b);
}
bool SwapStacks(Layout& l, Id source, Id target, const StackContexts& contexts) {
  auto* a = FindCard(l, source);
  auto* b = FindCard(l, target);
  if (!a || !b || a == b || a->windows.empty() || b->windows.empty() ||
      !SwapKeepsContexts(contexts, *a, *b))
    return false;
  std::swap(a->windows, b->windows);
  return true;
}
bool SplitStack(Layout& l, Id source, Id target, DropZone zone,
                Bounds viewport, const Policy& p) {
  if (!l.tree || source == target || zone == DropZone::kNone ||
      zone == DropZone::kCenter || zone == DropZone::kStack ||
      !FindCard(l, source) || !FindCard(l, target))
    return false;
  const auto* source_leaf = FindLeaf(*l.tree, source);
  if (!source_leaf || !FindLeaf(*l.tree, target)) return false;
  const Tile moved = *source_leaf;
  Layout next = l;
  // Same tree as *next.tree; GCC 15 cannot prove the copied optional is set.
  next.tree = RemoveLeaf(*l.tree, source);
  if (!next.tree) return false;
  auto* target_leaf = FindLeaf(*next.tree, target);
  if (!target_leaf) return false;
  const Tile old = *target_leaf;
  const bool across = zone == DropZone::kLeft || zone == DropZone::kRight;
  const bool before = zone == DropZone::kLeft || zone == DropZone::kTop;
  *target_leaf = {
      next.next_id++, 0, across ? Axis::kAcross : Axis::kDown, .5,
      before ? std::vector<Tile>{moved, old} : std::vector<Tile>{old, moved}};
  if (!PlaceTree(*next.tree, viewport, p, 1, MultitaskSpacing(p)).feasible)
    return false;
  next.active = source;
  l = std::move(next);
  return true;
}
bool SplitTop(Layout& l, Id source, Id target, DropZone zone, Bounds viewport,
              const Policy& p) {
  if (!l.tree || source == target || zone == DropZone::kNone ||
      zone == DropZone::kCenter)
    return false;
  const auto* source_card = FindCard(l, source);
  const auto* target_card = FindCard(l, target);
  if (!source_card || !target_card || !FindLeaf(*l.tree, target)) return false;
  Layout next = l;
  auto* from = FindCard(next, source);
  const Id window = Top(*from);
  const auto bounds = from->bounds;
  Id moved = source;
  if (from->windows.size() > 1) {
    from->windows.pop_back();
    moved = next.next_id++;
    auto map_bounds = bounds;
    map_bounds.x = target_card->bounds.right() + p.map_gap;
    next.cards.push_back({moved, map_bounds, {window}});
    next.cards = RepairMap(next.cards, moved, map_bounds, p.map_gap);
  } else {
    next.tree = RemoveLeaf(*next.tree, source);
  }
  if (!next.tree) return false;
  auto* leaf = FindLeaf(*next.tree, target);
  if (!leaf) return false;
  const Tile old = *leaf;
  Tile added{next.next_id++, moved, Axis::kAcross, .5, {}};
  const bool across = zone == DropZone::kLeft || zone == DropZone::kRight;
  const bool before = zone == DropZone::kLeft || zone == DropZone::kTop;
  *leaf = {
      next.next_id++, 0, across ? Axis::kAcross : Axis::kDown, .5,
      before ? std::vector<Tile>{added, old} : std::vector<Tile>{old, added}};
  if (!PlaceTree(*next.tree, viewport, p, 1, MultitaskSpacing(p)).feasible)
    return false;
  next.active = moved;
  l = std::move(next);
  return true;
}
bool StackTop(Layout& l, Id source, Id target, Bounds viewport, const Policy& p,
              const StackContexts& contexts) {
  if (!l.tree || source == target || !FindLeaf(*l.tree, source) ||
      !FindLeaf(*l.tree, target))
    return false;
  const auto* from = FindCard(l, source);
  const auto* to = FindCard(l, target);
  if (!from || !to || !TopJoins(contexts, *from, *to)) return false;
  Layout next = l;
  ReleaseMapDocksForCards(next, {source, target});
  auto* src = FindCard(next, source);
  const Id window = Top(*src);
  if (src->windows.size() > 1) {
    src->windows.pop_back();
  } else {
    next.tree = RemoveLeaf(*next.tree, source);
    std::erase_if(next.cards, [&](const Card& c) { return c.id == source; });
  }
  if (!next.tree) return false;
  FindCard(next, target)->windows.push_back(window);
  if (!PlaceTree(*next.tree, viewport, p, 1, MultitaskSpacing(p)).feasible)
    return false;
  next.active = target;
  l = std::move(next);
  return true;
}
const Placement* PaneAt(const std::vector<Placement>& panes, Point point,
                        const Policy& p) {
  const Placement* nearest = nullptr;
  double best = std::max(p.pane_gutter, p.pane_inset);
  for (const auto& pane : panes) {
    const auto r = pane.bounds;
    if (r.contains(point)) return &pane;
    const double dx = std::max({r.x - point.x, 0.0, point.x - r.right()});
    const double dy = std::max({r.y - point.y, 0.0, point.y - r.bottom()});
    const double distance = std::max(dx, dy);
    if (distance <= best) {
      best = distance;
      nearest = &pane;
    }
  }
  return nearest;
}
Bounds TileDropTitleBand(Bounds pane, const Policy& policy, double drop) {
  double height = MotionTitleHeight(pane, Mode::kMultitask, policy);
  if (policy.hairline_title_bars) {
    const auto bar = MotionHairlineBar(pane, policy, false, drop);
    height = std::clamp(bar.bar.bottom() - pane.y, bar.strip.height, pane.height);
  }
  return {pane.x, pane.y, pane.width, height};
}
Bounds SplitDropHighlight(Bounds pane, DropZone zone) {
  if (zone == DropZone::kLeft || zone == DropZone::kRight) {
    pane.width /= 2;
    if (zone == DropZone::kRight) pane.x += pane.width;
  } else if (zone == DropZone::kTop || zone == DropZone::kBottom) {
    pane.height /= 2;
    if (zone == DropZone::kBottom) pane.y += pane.height;
  }
  return pane;
}
Drop PreviewDrop(const Layout& l, Id source, Point point, Bounds viewport,
                 const Policy& p, Drop previous, const StackContexts& contexts,
                 const std::map<Id, double>& bar_drops) {
  if (!l.tree) return {};
  const auto panes = PlaceTree(*l.tree, viewport, p, 1, MultitaskSpacing(p)).panes;
  const auto can_drop = [&](Id target, DropZone zone) {
    auto draft = l;
    if (zone == DropZone::kCenter)
      return SwapStacks(draft, source, target, contexts);
    if (zone == DropZone::kStack)
      return StackTop(draft, source, target, viewport, p, contexts);
    return SplitStack(draft, source, target, zone, viewport, p);
  };
  const auto* found = PaneAt(panes, point, p);
  if (found && viewport.contains(point) && !found->bounds.contains(point) &&
      previous.card && previous.card != source) {
    // In the gutter the named target holds. Revalidation can hide it while
    // the pointer stays there, for example after a context change.
    previous.valid = can_drop(previous.card, previous.zone);
    return previous;
  }
  if (found && found->card != source) {
    const auto& pane = *found;
    const auto r = pane.bounds;
    // A gutter or the inset may reach a pane from outside the canvas; only a
    // pointer on the canvas names a stack-onto target.
    const bool on_canvas = viewport.contains(point);
    point = {std::clamp(point.x, r.x, r.right()), std::clamp(point.y, r.y, r.bottom())};
    // The title-bar band stacks onto the target when its context allows;
    // below it the top zone still splits.
    const auto drop = bar_drops.find(pane.card);
    const auto band =
        TileDropTitleBand(r, p, drop == bar_drops.end() ? 0 : drop->second);
    const auto* from = FindCard(l, source);
    const auto* to = FindCard(l, pane.card);
    const bool held = previous.card == pane.card && previous.valid &&
                      previous.zone == DropZone::kStack &&
                      point.y < band.bottom() + p.hotspot_hysteresis;
    // The clamp keeps the pointer's x inside the pane, so the band is a
    // matter of its depth: the gutter and inset beside it count too.
    if (on_canvas && from && to && TopJoins(contexts, *from, *to) &&
        (point.y < band.bottom() || held)) {
      return {pane.card, DropZone::kStack, band,
              can_drop(pane.card, DropZone::kStack)};
    }
    const Bounds zones{r.x, band.bottom(), r.width,
                       std::max(1.0, r.bottom() - band.bottom())};
    const double x = (point.x - zones.x) / zones.width;
    const double y = (point.y - zones.y) / zones.height;
    DropZone zone = DropZone::kCenter;
    const double nearest = std::min({x, 1 - x, y, 1 - y});
    if (nearest < p.hotspot_fraction) {
      if (nearest == x)
        zone = DropZone::kLeft;
      else if (nearest == 1 - x)
        zone = DropZone::kRight;
      else if (nearest == y)
        zone = DropZone::kTop;
      else
        zone = DropZone::kBottom;
    }
    // Retain the current target inside a small screen-space expansion.
    auto expanded = zones;
    const double fraction = p.hotspot_fraction;
    if (previous.zone == DropZone::kCenter) {
      expanded.x += zones.width * fraction;
      expanded.y += zones.height * fraction;
      expanded.width *= 1 - 2 * fraction;
      expanded.height *= 1 - 2 * fraction;
    } else if (previous.zone == DropZone::kLeft)
      expanded.width *= fraction;
    else if (previous.zone == DropZone::kRight) {
      expanded.x += zones.width * (1 - fraction);
      expanded.width *= fraction;
    } else if (previous.zone == DropZone::kTop)
      expanded.height *= fraction;
    else if (previous.zone == DropZone::kBottom) {
      expanded.y += zones.height * (1 - fraction);
      expanded.height *= fraction;
    }
    expanded.x -= p.hotspot_hysteresis;
    expanded.y -= p.hotspot_hysteresis;
    expanded.width += 2 * p.hotspot_hysteresis;
    expanded.height += 2 * p.hotspot_hysteresis;
    // A held title-band target only lingers within the band's own hysteresis.
    if (previous.card == pane.card && previous.valid &&
        previous.zone != DropZone::kStack && expanded.contains(point))
      zone = previous.zone;
    return {pane.card, zone, SplitDropHighlight(r, zone),
            can_drop(pane.card, zone)};
  }
  return {};
}
}  // namespace holodesk::canvas
