#include <algorithm>
#include <cmath>
#include <functional>
#include <set>

#include "canvas_core/layout_types.h"
#include "canvas_core/map_push.h"

namespace holodesk::canvas {
const MapDock* FindMapDockNode(const Layout& l, Id id) {
  for (const auto& node : l.map_docks)
    if (node.id == id) return &node;
  return nullptr;
}
const MapDock* FindMapDock(const Layout& l, Id card) {
  Id root = card;
  for (std::size_t depth = 0; depth <= l.map_docks.size(); ++depth) {
    const auto parent = std::find_if(
        l.map_docks.begin(), l.map_docks.end(),
        [&](const auto& d) { return d.first == root || d.second == root; });
    if (parent == l.map_docks.end()) return FindMapDockNode(l, root);
    root = parent->id;
  }
  return nullptr;
}
namespace {
Bounds Union(Bounds a, Bounds b) {
  const double x = std::min(a.x, b.x), y = std::min(a.y, b.y);
  return {x, y, std::max(a.right(), b.right()) - x,
          std::max(a.bottom(), b.bottom()) - y};
}
Bounds NodeBounds(const Layout& l, Id id, int depth = 0) {
  if (const auto* card = FindCard(l, id)) return card->bounds;
  const auto* node = FindMapDockNode(l, id);
  return node && depth < 100 ? Union(NodeBounds(l, node->first, depth + 1),
                                     NodeBounds(l, node->second, depth + 1))
                             : Bounds{};
}
// The block's collision footprint: its members' footprints united, so a stacked
// member's layered edges stay clear of other cards.
Bounds NodeFootprint(const Layout& l, Id id, int depth = 0) {
  if (const auto* card = FindCard(l, id)) return MapCardFootprint(l, *card);
  const auto* node = FindMapDockNode(l, id);
  return node && depth < 100 ? Union(NodeFootprint(l, node->first, depth + 1),
                                     NodeFootprint(l, node->second, depth + 1))
                             : Bounds{};
}
std::vector<Id> Members(const Layout& l, Id id) {
  std::vector<Id> out;
  std::set<Id> visited;
  std::function<void(Id)> visit = [&](Id ref) {
    if (!visited.insert(ref).second) return;
    if (FindCard(l, ref))
      out.push_back(ref);
    else if (const auto* node = FindMapDockNode(l, ref)) {
      visit(node->first);
      visit(node->second);
    }
  };
  visit(id);
  return out;
}
std::vector<Id> Roots(const Layout& l) {
  std::set<Id> children;
  for (const auto& n : l.map_docks) {
    children.insert(n.first);
    children.insert(n.second);
  }
  std::vector<Id> roots;
  for (const auto& n : l.map_docks)
    if (!children.contains(n.id)) roots.push_back(n.id);
  return roots;
}
Tile Shape(const Layout& l, Id id, int depth = 0) {
  if (FindCard(l, id)) return {id, id, Axis::kAcross, .5, {}};
  const auto* node = FindMapDockNode(l, id);
  if (!node || depth > 100) return {};
  const auto a = NodeBounds(l, node->first), all = NodeBounds(l, id);
  const double ratio =
      node->axis == Axis::kAcross ? a.width / all.width : a.height / all.height;
  return {
      id,
      0,
      node->axis,
      std::clamp(ratio, .000001, .999999),
      {Shape(l, node->first, depth + 1), Shape(l, node->second, depth + 1)}};
}
Policy MapPolicy(const Policy& p) {
  auto out = p;
  out.min_width = p.map_min_width;
  out.min_height = p.map_min_height;
  return out;
}
void Apply(Layout& l, const Tile& tree, Bounds r, const Policy& p,
           bool minimums = true) {
  if (tree.leaf()) {
    if (auto* card = FindCard(l, tree.card)) card->bounds = r;
    return;
  }
  auto a = r, b = r;
  const bool across = tree.axis == Axis::kAcross;
  const double length = across ? r.width : r.height;
  double split = length * tree.ratio;
  if (minimums) {
    const auto x = TreeMinimum(tree.children[0], p),
               y = TreeMinimum(tree.children[1], p);
    split = std::clamp(split, across ? x.width : x.height,
                       length - (across ? y.width : y.height));
  }
  if (across) {
    a.width = split;
    b.x += split;
    b.width -= split;
  } else {
    a.height = split;
    b.y += split;
    b.height -= split;
  }
  Apply(l, tree.children[0], a, p, minimums);
  Apply(l, tree.children[1], b, p, minimums);
}
enum class Positioning { kRepair, kMove, kNudge, kResize };
std::vector<Card> PositionGroups(const Layout& l, Id pinned, double gap,
                                 Positioning positioning, Bounds pushed = {}) {
  std::vector<Card> blocks;
  MapReserves reserves;
  std::set<Id> seen;
  Id pin = pinned;
  for (const auto& card : l.cards) {
    const auto* group = FindMapDock(l, card.id);
    const Id block = group ? group->id : card.id;
    // A stacked card's edges are part of its footprint; only the position
    // deltas of these blocks reach the cards.
    if (seen.insert(block).second) {
      const auto footprint = NodeFootprint(l, block);
      blocks.push_back({block, footprint, {}});
      reserves[block] = footprint.bottom() - NodeBounds(l, block).bottom();
    }
    if (card.id == pinned) pin = block;
  }
  Bounds desired;
  for (const auto& b : blocks)
    if (b.id == pin) desired = b.bounds;
  const auto positioned = positioning == Positioning::kMove
      ? PushMap(blocks, pin, pushed, gap, reserves)
      : positioning == Positioning::kNudge
      ? NudgeMap(blocks, pin, pushed, gap, reserves)
      : positioning == Positioning::kResize
          ? ResizeMapPeers(blocks, pin, desired, gap, reserves)
          : RepairMap(blocks, pin, desired, gap, -1, reserves);
  auto out = l.cards;
  for (auto& card : out) {
    const auto* group = FindMapDock(l, card.id);
    const Id block = group ? group->id : card.id;
    const auto before =
        std::find_if(blocks.begin(), blocks.end(),
                     [&](const auto& b) { return b.id == block; });
    const auto after =
        std::find_if(positioned.begin(), positioned.end(),
                     [&](const auto& b) { return b.id == block; });
    if (before != blocks.end() && after != positioned.end()) {
      card.bounds.x += after->bounds.x - before->bounds.x;
      card.bounds.y += after->bounds.y - before->bounds.y;
    }
  }
  return out;
}
// Rebuild the forest, collapsing unary nodes and retaining an explicitly cut
// subtree as its own group. Ancestors keep their remaining links.
Id PruneRef(const Layout& old, Id ref, Id cut, std::vector<MapDock>& nodes,
            int depth = 0) {
  if (ref == cut || depth > 100) return 0;
  if (FindCard(old, ref)) return ref;
  const auto* node = FindMapDockNode(old, ref);
  if (!node) return 0;
  const Id a = PruneRef(old, node->first, cut, nodes, depth + 1);
  const Id b = PruneRef(old, node->second, cut, nodes, depth + 1);
  if (!a || !b) return a ? a : b;
  auto copy = *node;
  copy.first = a;
  copy.second = b;
  copy.attached = node->attached == node->first ? a : b;
  nodes.push_back(copy);
  return ref;
}
}  // namespace
std::vector<Id> MapDockMembers(const Layout& l, const MapDock& group) {
  return Members(l, group.id);
}
Bounds MapDockBounds(const Layout& l, const MapDock& group) {
  return NodeBounds(l, group.id);
}
bool MapDockCoversBelow(const Layout& l, const Card& card) {
  const auto* group = FindMapDock(l, card.id);
  if (!group) return false;
  for (Id id : Members(l, group->id)) {
    const auto* other = FindCard(l, id);
    if (other && other->id != card.id &&
        std::abs(other->bounds.y - card.bounds.bottom()) < 1e-5 &&
        other->bounds.x < card.bounds.right() &&
        card.bounds.x < other->bounds.right())
      return true;
  }
  return false;
}
Bounds MapCardFootprint(const Layout& l, const Card& card) {
  return MapDockCoversBelow(l, card) ? card.bounds : MapCollisionFootprint(card);
}
std::vector<Card> RepairMapGroups(const Layout& l, Id pin, double gap) {
  return PositionGroups(l, pin, gap, Positioning::kRepair);
}
std::vector<Card> PushMapGroups(const Layout& l, Id pin, Bounds r, double gap) {
  return PositionGroups(l, pin, gap, Positioning::kMove, r);
}
std::vector<Card> NudgeMapGroups(const Layout& l, Id pin, Bounds r, double gap) {
  return PositionGroups(l, pin, gap, Positioning::kNudge, r);
}
TileGeometry PlaceMapDock(const Layout& l, const MapDock& group,
                          Bounds viewport, const Policy& p) {
  return PlaceTree(Shape(l, group.id), viewport, p);
}
bool ResizeMapDock(Layout& l, Id id, Bounds r, const Policy& p) {
  if (!FindMapDockNode(l, id)) return false;
  const auto tree = Shape(l, id);
  const auto policy = MapPolicy(p);
  const auto minimum = TreeMinimum(tree, policy);
  if (minimum.height > kBandHeight) return false;
  r.width = std::max(r.width, minimum.width);
  r.height = std::clamp(r.height, minimum.height, kBandHeight);
  r.y = std::clamp(r.y, 0.0, kBandHeight - r.height);
  Apply(l, tree, r, policy);
  return true;
}
std::optional<Layout> ResizeMapWindow(const Layout& initial, Id id, Point delta,
                                      bool from_left, Bounds viewport,
                                      const Policy& policy) {
  const auto* card = FindCard(initial, id);
  if (!card || !std::isfinite(delta.x) || !std::isfinite(delta.y)) return {};
  auto draft = initial;
  if (const auto* dock = FindMapDock(initial, id)) {
    auto group = MapDockBounds(initial, *dock);
    const double right = group.right();
    const double fraction_x = from_left
        ? (group.right() - card->bounds.x) / group.width
        : (card->bounds.right() - group.x) / group.width;
    const double fraction_y = (card->bounds.bottom() - group.y) / group.height;
    if (fraction_x <= 0 || fraction_y <= 0) return {};
    group.width += (from_left ? -delta.x : delta.x) / fraction_x;
    group.height += delta.y / fraction_y;
    if (from_left) group.x = right - group.width;
    if (!std::isfinite(group.x) || !std::isfinite(group.width) ||
        !std::isfinite(group.height)) return {};
    const auto tree = Shape(initial, dock->id);
    const auto map_policy = MapPolicy(policy);
    const auto minimum = TreeMinimum(tree, map_policy);
    if (minimum.height > kBandHeight) return {};
    group.width = std::max(group.width, minimum.width);
    group.height = std::clamp(group.height, minimum.height, kBandHeight);
    const auto members = Members(initial, dock->id);
    const double max_height = MapMaxCardHeight(policy);
    auto sample = initial;
    auto fits = [&](Bounds candidate, bool check_aspect) {
      Apply(sample, tree, candidate, map_policy);
      return std::all_of(members.begin(), members.end(), [&](Id member) {
        const auto* pane = FindCard(sample, member);
        return pane && pane->bounds.height <= max_height + 1e-6 &&
               (!check_aspect || pane->bounds.width <=
                    pane->bounds.height * kMapResizeMaxAspect + 1e-6);
      });
    };
    // Linked groups may occupy more than half the canvas, provided each
    // member stays below its own height and aspect ceiling.
    if (!fits(group, false)) {
      if (!fits({group.x, group.y, group.width, minimum.height}, false))
        return {};
      double low = minimum.height, high = group.height;
      for (int pass = 0; pass < 48; ++pass) {
        const double mid = (low + high) / 2;
        if (fits({group.x, group.y, group.width, mid}, false)) low = mid;
        else high = mid;
      }
      group.height = low;
    }
    if (!fits(group, true)) {
      // At minimum width a taller group may be needed to keep every member
      // within its page aspect. Otherwise shrink the requested width.
      if (!fits({group.x, group.y, minimum.width, group.height}, true)) {
        double low = group.height, high = kBandHeight;
        if (!fits({group.x, group.y, minimum.width, high}, true)) return {};
        for (int pass = 0; pass < 48; ++pass) {
          const double mid = (low + high) / 2;
          if (fits({group.x, group.y, minimum.width, mid}, true)) high = mid;
          else low = mid;
        }
        group.height = high;
        if (!fits(group, false)) return {};
      }
      if (!fits(group, true)) {
        double low = minimum.width, high = group.width;
        for (int pass = 0; pass < 48; ++pass) {
          const double mid = (low + high) / 2;
          if (fits({group.x, group.y, mid, group.height}, true)) low = mid;
          else high = mid;
        }
        group.width = low;
      }
    }
    if (from_left) group.x = right - group.width;
    if (!ResizeMapDock(draft, dock->id, group, policy)) return {};
    if (from_left) {
      const double shift = right - MapDockBounds(draft, *dock).right();
      for (Id member : MapDockMembers(draft, *dock))
        FindCard(draft, member)->bounds.x += shift;
    }
  } else {
    const double scale = std::max(.01, MapScale(viewport));
    const Minimum minimum{
        std::max({policy.map_min_width, policy.min_width / scale,
                  policy.window_min_width}),
        std::max({policy.map_min_height, policy.min_height / scale,
                  policy.window_min_height})};
    auto bounds = ResizeMapBounds(card->bounds, delta, from_left, minimum);
    // Limit authored Map resizing in world coordinates so changing the host
    // size cannot change a saved card. The bound is relative to the full
    // canvas, including the margins outside the 90% Map band.
    bounds.height = std::min(bounds.height, MapMaxCardHeight(policy));
    bounds.width = std::min(bounds.width,
                            bounds.height * kMapResizeMaxAspect);
    if (from_left) bounds.x = card->bounds.right() - bounds.width;
    if (!std::isfinite(bounds.x) || !std::isfinite(bounds.width) ||
        !std::isfinite(bounds.height)) return {};
    FindCard(draft, id)->bounds = bounds;
  }
  draft.cards = PositionGroups(draft, id, policy.map_gap, Positioning::kResize);
  return draft;
}
std::optional<Layout> SettleMapResize(const Layout& before,
                                     const Layout& dragged, Id id,
                                     bool from_left, Bounds viewport,
                                     const Policy& policy) {
  const auto* start = FindCard(before, id);
  const auto* end = FindCard(dragged, id);
  if (!start || !end || start->bounds == end->bounds || FindMapDock(before, id)) {
    return std::nullopt;
  }
  const double grid = std::max(1.0, policy.resize_grid);
  const double width = std::round(end->bounds.width / grid) * grid;
  const double height = std::round(end->bounds.height / grid) * grid;
  const Point delta{(from_left ? -1 : 1) * (width - start->bounds.width),
                    height - start->bounds.height};
  auto settled = ResizeMapWindow(before, id, delta, from_left, viewport, policy);
  if (settled) {
    settled->camera_x = dragged.camera_x;
    settled->camera_y = dragged.camera_y;
  }
  return settled;
}
bool ResizeMapDockDivider(Layout& l, Id id, Point point, const Policy& p) {
  if (!FindMapDockNode(l, id)) return false;
  auto tree = Shape(l, id);
  const auto r = NodeBounds(l, id);
  const auto policy = MapPolicy(p);
  const auto a = TreeMinimum(tree.children[0], policy),
             b = TreeMinimum(tree.children[1], policy);
  const bool across = tree.axis == Axis::kAcross;
  const double length = across ? r.width : r.height;
  const double lo = across ? a.width : a.height,
               hi = length - (across ? b.width : b.height);
  if (lo > hi) return false;
  tree.ratio =
      std::clamp(across ? point.x - r.x : point.y - r.y, lo, hi) / length;
  Apply(l, tree, r, policy);
  return true;
}
bool JoinMapDock(Layout& l, Id source, const Drop& contact, const Policy& p) {
  if (!contact.valid || !FindCard(l, source) || !FindCard(l, contact.card))
    return false;
  const auto* source_group = FindMapDock(l, source);
  const auto* target_group = FindMapDock(l, contact.card);
  const Id source_ref = source_group ? source_group->id : source;
  const Id target_ref = target_group ? target_group->id : contact.card;
  if (source_ref == target_ref) return false;
  const bool across =
      contact.zone == DropZone::kLeft || contact.zone == DropZone::kRight;
  if (!across && contact.zone != DropZone::kTop &&
      contact.zone != DropZone::kBottom)
    return false;
  const bool before =
      contact.zone == DropZone::kLeft || contact.zone == DropZone::kTop;
  const auto source_tree = Shape(l, source_ref),
             target_tree = Shape(l, target_ref);
  const auto policy = MapPolicy(p);
  const auto amin = TreeMinimum(source_tree, policy),
             bmin = TreeMinimum(target_tree, policy);
  auto a = NodeBounds(l, source_ref), b = NodeBounds(l, target_ref);
  if (across) {
    const double height = std::max({b.height, amin.height, bmin.height});
    if (height > kBandHeight) return false;
    a.width = std::max(a.width, amin.width);
    b.width = std::max(b.width, bmin.width);
    a.height = b.height = height;
    a.y = b.y = std::clamp(b.y, 0.0, kBandHeight - height);
    if (before)
      a.x = b.x - a.width;
    else
      a.x = b.right();
  } else {
    if (amin.height + bmin.height > kBandHeight) return false;
    const double width = std::max({b.width, amin.width, bmin.width});
    a.width = b.width = width;
    a.x = b.x;
    a.height = std::max(a.height, amin.height);
    b.height = std::max(b.height, bmin.height);
    if (a.height + b.height > kBandHeight) {
      a.height = std::clamp(kBandHeight * a.height / (a.height + b.height),
                            amin.height, kBandHeight - bmin.height);
      b.height = kBandHeight - a.height;
    }
    const double y = std::clamp(before ? b.y - a.height : b.y, 0.0,
                                kBandHeight - a.height - b.height);
    if (before) {
      a.y = y;
      b.y = a.bottom();
    } else {
      b.y = y;
      a.y = b.bottom();
    }
  }
  Apply(l, source_tree, a, policy);
  Apply(l, target_tree, b, policy);
  l.map_docks.push_back({l.next_id++, before ? source_ref : target_ref,
                         before ? target_ref : source_ref,
                         across ? Axis::kAcross : Axis::kDown, source_ref});
  l.cards = RepairMapGroups(l, source, p.map_gap);
  return true;
}
void PruneMapDocks(Layout& l) {
  const auto old = l;
  std::vector<MapDock> nodes;
  for (Id root : Roots(old)) PruneRef(old, root, 0, nodes);
  l.map_docks = std::move(nodes);
  for (Id root : Roots(l))
    Apply(l, Shape(l, root), NodeBounds(l, root), Policy{}, false);
}
bool UnlinkMapDock(Layout& l, Id id, const Policy& p, Id detach) {
  const auto* node = FindMapDockNode(l, id);
  if (!node) return false;
  const Id cut = detach           ? detach
                 : node->attached ? node->attached
                                  : node->second;
  const auto members = Members(l, id);
  const auto cut_members = Members(l, cut);
  if (cut == id || cut_members.empty() ||
      !std::all_of(cut_members.begin(), cut_members.end(), [&](Id card) {
        return std::find(members.begin(), members.end(), card) != members.end();
      }))
    return false;
  const auto old = l;
  const auto* root = FindMapDock(old, members.front());
  std::vector<MapDock> nodes;
  Id remaining = 0;
  for (Id ref : Roots(old)) {
    const Id next = PruneRef(old, ref, cut, nodes);
    if (root && ref == root->id) remaining = next;
  }
  if (FindMapDockNode(old, cut)) PruneRef(old, cut, 0, nodes);
  l.map_docks = std::move(nodes);
  if (FindMapDockNode(l, remaining))
    ResizeMapDock(l, remaining, NodeBounds(l, remaining), p);
  l.cards = RepairMapGroups(l, l.active, p.map_gap);
  return true;
}
void ReleaseMapDocksForCards(Layout& l, const std::vector<Id>& selected) {
  std::set<Id> remove;
  for (Id root : Roots(l)) {
    const auto members = Members(l, root);
    if (std::any_of(members.begin(), members.end(), [&](Id id) {
          return std::find(selected.begin(), selected.end(), id) !=
                 selected.end();
        }))
      for (const auto& n : l.map_docks) {
        const auto leaves = Members(l, n.id);
        if (!leaves.empty() && std::find(members.begin(), members.end(),
                                         leaves.front()) != members.end())
          remove.insert(n.id);
      }
  }
  std::erase_if(l.map_docks,
                [&](const auto& n) { return remove.contains(n.id); });
}
void ReleaseMapDocksForTiles(Layout& l) {
  if (!l.tree) return;
  std::vector<Id> selected;
  for (const auto& card : l.cards)
    if (FindLeaf(*l.tree, card.id)) selected.push_back(card.id);
  ReleaseMapDocksForCards(l, selected);
}
std::vector<Id> ExpandMapSelection(const Layout& l,
                                   const std::vector<Id>& selected) {
  std::set<Id> ids(selected.begin(), selected.end());
  for (Id id : selected)
    if (const auto* group = FindMapDock(l, id))
      for (Id member : Members(l, group->id)) ids.insert(member);
  std::vector<Id> out;
  for (const auto& card : l.cards)
    if (ids.contains(card.id)) out.push_back(card.id);
  return out;
}
std::optional<Tile> BuildWorkspaceTiles(const Layout& l,
                                        const std::vector<Id>& selected,
                                        Bounds viewport, const Policy& p,
                                        Id* next) {
  const auto members = ExpandMapSelection(l, selected);
  std::set<Id> seen;
  std::vector<Card> blocks;
  for (Id id : members) {
    const auto* group = FindMapDock(l, id);
    const Id ref = group ? group->id : id;
    if (seen.insert(ref).second)
      blocks.push_back({ref, NodeBounds(l, ref), {ref}});
  }
  Id ids = *next;
  auto tree = BuildTiles(blocks, viewport, p, &ids);
  if (!tree) return {};
  std::function<void(Tile&)> expand = [&](Tile& t) {
    if (t.leaf()) {
      if (FindMapDockNode(l, t.card)) t = Shape(l, t.card);
      return;
    }
    for (auto& child : t.children) expand(child);
  };
  expand(*tree);
  // The tree is placed in Multitask, so its gutters must fit too.
  if (!PlaceTree(*tree, viewport, p, 1, MultitaskSpacing(p)).feasible) return {};
  *next = ids;
  return tree;
}
std::optional<std::vector<Card>> RepairMapGroupsOnAxis(
    const Layout& layout, Axis axis, double gap) {
  if (layout.map_docks.empty())
    return RepairMapOnAxis(layout, layout.cards, axis, gap);
  auto blocks = layout;
  blocks.cards.clear();
  blocks.map_docks.clear();
  std::set<Id> seen;
  for (const auto& card : layout.cards) {
    const auto* dock = FindMapDock(layout, card.id);
    const Id root = dock ? dock->id : card.id;
    if (!seen.insert(root).second) continue;
    const auto bounds = NodeBounds(layout, root);
    const bool reserved = NodeFootprint(layout, root).bottom() >
                          bounds.bottom() + 1e-7;
    blocks.cards.push_back({root, bounds, reserved ? std::vector<Id>{root, root}
                                                 : std::vector<Id>{root}});
  }
  const auto repaired = RepairMapOnAxis(blocks, blocks.cards, axis, gap);
  if (!repaired) return {};
  auto result = layout.cards;
  for (auto& card : result) {
    const auto* dock = FindMapDock(layout, card.id);
    const Id root = dock ? dock->id : card.id;
    const auto before = NodeBounds(layout, root);
    const auto after = std::find_if(repaired->begin(), repaired->end(),
        [&](const auto& block) { return block.id == root; });
    card.bounds.x += after->bounds.x - before.x;
    card.bounds.y += after->bounds.y - before.y;
  }
  return result;
}

std::optional<std::vector<Card>> ReflowMapGroupsOnAxis(
    const Layout& reference, const std::vector<Card>& desired, Axis axis,
    const std::map<Id, MapAxisRange>& ranges) {
  if (reference.map_docks.empty()) return desired;
  if (desired == reference.cards) return desired;
  auto result = reference;
  result.cards = desired;
  const bool across = axis == Axis::kAcross;
  struct SizedGroup {
    Id id;
    bool along;
    double desired, minimum, maximum;
    std::vector<SizedGroup> children;
  };
  std::function<std::optional<SizedGroup>(const Tile&)> measure =
      [&](const Tile& tile) -> std::optional<SizedGroup> {
    if (tile.leaf()) {
      const auto bounds = FindCard(result, tile.card)->bounds;
      const double extent = across ? bounds.width : bounds.height;
      const auto found = ranges.find(tile.card);
      const auto limits = found == ranges.end() ? MapAxisRange{extent, extent}
                                                 : found->second;
      return SizedGroup{tile.card, false, extent, limits.minimum,
                         limits.maximum, {}};
    }
    auto first = measure(tile.children[0]), second = measure(tile.children[1]);
    if (!first || !second) return {};
    const bool along = tile.axis == axis;
    const double minimum = along ? first->minimum + second->minimum
                                 : std::max(first->minimum, second->minimum);
    const double maximum = along ? first->maximum + second->maximum
                                 : std::min(first->maximum, second->maximum);
    if (minimum > maximum + 1e-7) return {};
    const double extent = along ? first->desired + second->desired
                                 : std::max(first->desired, second->desired);
    if (!std::isfinite(minimum) || !std::isfinite(extent)) return {};
    return SizedGroup{tile.id, along, std::clamp(extent, minimum,
                                               std::max(minimum, maximum)),
                       minimum, std::max(minimum, maximum), {*first, *second}};
  };
  std::function<bool(const SizedGroup&, double, double)> place =
      [&](const SizedGroup& group, double origin, double extent) {
    if (!std::isfinite(origin) || !std::isfinite(extent) || extent <= 0 ||
        extent < group.minimum || extent > group.maximum) return false;
    if (group.children.empty()) {
      auto& bounds = FindCard(result, group.id)->bounds;
      if (across) { bounds.x = origin; bounds.width = extent; }
      else { bounds.y = origin; bounds.height = extent; }
      return true;
    }
    const auto& first = group.children[0];
    const auto& second = group.children[1];
    if (group.along) {
      const bool first_fixed = first.minimum == first.maximum;
      const bool second_fixed = second.minimum == second.maximum;
      if (first_fixed || second_fixed) {
        // Sum the fixed extents, never recover either one by subtracting from
        // a rounded total. In particular fl(fl(E1 + E2) - E2) need not be E1.
        const double leading = first_fixed ? first.minimum : extent - second.minimum;
        const double trailing = second_fixed ? second.minimum : extent - leading;
        return place(first, origin, leading) && place(second, origin + leading, trailing);
      }
      const double minimum = std::max(first.minimum, extent - second.maximum);
      const double maximum = std::min(first.maximum, extent - second.minimum);
      // Fractional fixed leaves may not admit a shared representable split.
      // Refuse instead of passing inverted bounds to clamp or resizing a leaf.
      if (minimum > maximum) return false;
      const double product = extent * first.desired;
      const double desired = std::isfinite(product)
          ? product / (first.desired + second.desired)
          : extent * (first.desired / (first.desired + second.desired));
      const double leading = std::clamp(desired, minimum, maximum);
      return place(first, origin, leading) && place(second, origin + leading, extent - leading);
    }
    return place(first, origin, extent) && place(second, origin, extent);
  };
  for (Id root : Roots(reference)) {
    const auto group = measure(Shape(reference, root));
    if (!group) return {};
    const auto bounds = NodeBounds(reference, root);
    if (!place(*group, across ? bounds.x : bounds.y, group->desired)) return {};
  }
  return result.cards;
}

std::optional<std::vector<Card>> ResizeMapGroupsOnAxis(
    const Layout& reference, const std::vector<Card>& desired, Axis axis,
    const std::map<Id, MapAxisRange>& ranges, double gap) {
  if (reference.map_docks.empty())
    return RepairMapOnAxis(reference, desired, axis, gap);
  if (desired == reference.cards) return desired;
  const auto reflowed = ReflowMapGroupsOnAxis(reference, desired, axis, ranges);
  if (!reflowed) return {};
  auto result = reference;
  result.cards = *reflowed;
  auto blocks = reference;
  blocks.cards.clear();
  blocks.map_docks.clear();
  std::vector<Card> new_blocks;
  std::set<Id> seen;
  for (const auto& card : reference.cards) {
    const auto* group = FindMapDock(reference, card.id);
    const Id root = group ? group->id : card.id;
    if (!seen.insert(root).second) continue;
    const auto old_bounds = NodeBounds(reference, root);
    const auto new_bounds = NodeBounds(result, root);
    const bool reserved = NodeFootprint(reference, root).bottom() >
                          old_bounds.bottom() + 1e-7;
    const auto membership = reserved ? std::vector<Id>{root, root}
                                     : std::vector<Id>{root};
    blocks.cards.push_back({root, old_bounds, membership});
    new_blocks.push_back({root, new_bounds, membership});
  }
  const auto repaired = RepairMapOnAxis(blocks, new_blocks, axis, gap);
  if (!repaired) return {};
  for (const auto& block : *repaired) {
    const auto bounds = NodeBounds(result, block.id);
    for (Id member : Members(reference, block.id)) {
      auto& target = FindCard(result, member)->bounds;
      target.x += block.bounds.x - bounds.x;
      target.y += block.bounds.y - bounds.y;
    }
  }
  return result.cards;
}

std::optional<std::vector<Card>> MapGroupsFromTiles(
    const Layout& l, const std::vector<Card>& previous, Bounds viewport,
    const Policy& p, std::optional<Bounds> map_viewport) {
  if (!l.tree) return {};
  const auto geometry = PlaceTree(*l.tree, viewport, p);
  if (!geometry.feasible) return {};
  Layout old = l;
  old.cards = previous;
  Layout blocks = l;
  blocks.map_docks.clear();
  blocks.cards.clear();
  std::vector<Card> old_blocks;
  std::set<Id> seen;
  for (const auto& card : l.cards) {
    const auto* group = FindMapDock(l, card.id);
    const Id ref = group ? group->id : card.id;
    if (!seen.insert(ref).second) continue;
    blocks.cards.push_back({ref, NodeBounds(l, ref), {ref}});
    if (group || FindCard(old, ref))
      old_blocks.push_back({ref, NodeBounds(old, ref), {ref}});
  }
  std::function<Tile(const Tile&)> compress = [&](const Tile& t) -> Tile {
    if (FindMapDockNode(l, t.id)) {
      const auto leaves = Members(l, t.id);
      const auto* root =
          leaves.empty() ? nullptr : FindMapDock(l, leaves.front());
      if (root && root->id == t.id) return {t.id, t.id, Axis::kAcross, .5, {}};
    }
    auto out = t;
    for (auto& child : out.children) child = compress(child);
    return out;
  };
  blocks.tree = compress(*l.tree);
  const auto projected = MapFromTiles(blocks, old_blocks, viewport, p, map_viewport);
  if (!projected) return {};
  auto result = l;
  for (const auto& block : *projected) {
    const auto* group = FindMapDockNode(l, block.id);
    if (!group) {
      FindCard(result, block.id)->bounds = block.bounds;
      continue;
    }
    const auto members = Members(l, group->id);
    Bounds working;
    bool first = true;
    std::vector<Placement> panes;
    for (const auto& pane : geometry.panes)
      if (std::find(members.begin(), members.end(), pane.card) !=
          members.end()) {
        working = first ? pane.bounds : Union(working, pane.bounds);
        first = false;
        panes.push_back(pane);
      }
    auto frame = block.bounds;
    if (panes.empty()) {
      const auto original = NodeBounds(l, group->id);
      for (Id id : members) {
        auto& r = FindCard(result, id)->bounds;
        r.x += frame.x - original.x;
        r.y += frame.y - original.y;
      }
      continue;
    }
    const double scale = MapScale(map_viewport.value_or(viewport));
    for (const auto& pane : panes)
      frame.width =
          std::max(frame.width,
                   std::max(p.map_min_width, (48 + p.control_size) / scale) *
                       working.width / pane.bounds.width);
    auto height_needed = [&] {
      double height = frame.height;
      for (const auto& pane : panes) {
        const double width = pane.bounds.width * frame.width / working.width;
        height = std::max(height,
                          (MapTitleHeight(width * scale, p) + p.resize_target) /
                              scale * working.height / pane.bounds.height);
      }
      return height;
    };
    double height = height_needed();
    if (height > kBandHeight) {
      for (const auto& pane : panes)
        frame.width =
            std::max(frame.width, (p.min_width + 1) / scale * working.width /
                                      pane.bounds.width);
      height = height_needed();
    }
    if (height > kBandHeight + 1e-6) return {};
    frame.height = std::min(kBandHeight, height);
    frame.y = std::clamp(frame.y, 0.0, kBandHeight - frame.height);
    for (const auto& pane : panes)
      FindCard(result, pane.card)->bounds = {
          frame.x + (pane.bounds.x - working.x) * frame.width / working.width,
          frame.y + (pane.bounds.y - working.y) * frame.height / working.height,
          pane.bounds.width * frame.width / working.width,
          pane.bounds.height * frame.height / working.height};
  }
  result.cards = RepairMapGroups(result, 0, p.map_gap);
  return result.cards;
}
}  // namespace holodesk::canvas
