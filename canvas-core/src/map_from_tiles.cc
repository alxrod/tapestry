#include <functional>
#include <set>

#include "canvas_core/layout_types.h"
#include "canvas_core/map_push.h"

namespace holodesk::canvas {
namespace {
constexpr double kPackEpsilon = 1e-6;

struct PackedTile {
  Id card = 0;
  Axis axis = Axis::kAcross;
  double width = 0, height = 0;
  std::vector<PackedTile> children;
};

struct PackLimits {
  Policy policy;
  double scale, gap_x, gap_y, min_width;
};

bool FiniteSize(const PackedTile& tile) {
  return std::isfinite(tile.width) && std::isfinite(tile.height) &&
         tile.width > 0 && tile.height > 0 && tile.height <= kBandHeight +
                                                        kPackEpsilon;
}

// Grow one side at a time. A chrome minimum or the opposite aspect bound may
// require the other side to grow too; no pass makes a card smaller.
bool ClampLeaf(PackedTile& tile, const PackLimits& limits) {
  for (int pass = 0; pass < 3; ++pass) {
    tile.width = std::max({tile.width, limits.min_width,
                           kMapProjectedMinAspect * tile.height});
    tile.height = std::max({tile.height, limits.policy.map_min_height,
                            tile.width / kMapProjectedMaxAspect,
                            (MapTitleHeight(tile.width * limits.scale - 1e-6,
                                            limits.policy) +
                             limits.policy.resize_target) /
                                limits.scale});
  }
  return FiniteSize(tile);
}

bool Normalize(PackedTile& tile, const PackLimits& limits);

bool GrowWidth(PackedTile& tile, double width, const PackLimits& limits) {
  if (width <= tile.width + kPackEpsilon) return true;
  if (tile.children.empty()) {
    tile.width = width;
    return ClampLeaf(tile, limits);
  }
  if (tile.axis == Axis::kAcross) {
    const double extra = width - tile.width;
    const double total = tile.children[0].width + tile.children[1].width;
    if (!GrowWidth(tile.children[0],
                   tile.children[0].width + extra * tile.children[0].width /
                                                total, limits) ||
        !GrowWidth(tile.children[1],
                   tile.children[1].width + extra * tile.children[1].width /
                                                total, limits))
      return false;
  } else {
    for (auto& child : tile.children)
      if (!GrowWidth(child, width, limits)) return false;
  }
  return Normalize(tile, limits);
}

bool GrowHeight(PackedTile& tile, double height, const PackLimits& limits) {
  if (height <= tile.height + kPackEpsilon) return true;
  if (tile.children.empty()) {
    tile.height = height;
    return ClampLeaf(tile, limits);
  }
  if (tile.axis == Axis::kDown) {
    const double extra = height - tile.height;
    const double total = tile.children[0].height + tile.children[1].height;
    if (!GrowHeight(tile.children[0],
                    tile.children[0].height + extra * tile.children[0].height /
                                                  total, limits) ||
        !GrowHeight(tile.children[1],
                    tile.children[1].height + extra * tile.children[1].height /
                                                  total, limits))
      return false;
  } else {
    for (auto& child : tile.children)
      if (!GrowHeight(child, height, limits)) return false;
  }
  return Normalize(tile, limits);
}

bool Normalize(PackedTile& tile, const PackLimits& limits) {
  if (tile.children.empty()) return ClampLeaf(tile, limits);
  if (tile.children.size() != 2) return false;
  auto& first = tile.children[0];
  auto& second = tile.children[1];
  for (int pass = 0; pass < 64; ++pass) {
    if (tile.axis == Axis::kAcross) {
      const double height = std::max(first.height, second.height);
      if (!GrowHeight(first, height, limits) ||
          !GrowHeight(second, height, limits))
        return false;
      tile.width = first.width + limits.gap_x + second.width;
      tile.height = std::max(first.height, second.height);
      if (FiniteSize(tile) &&
          std::abs(first.height - second.height) <= kPackEpsilon)
        return true;
    } else {
      const double width = std::max(first.width, second.width);
      if (!GrowWidth(first, width, limits) ||
          !GrowWidth(second, width, limits))
        return false;
      tile.width = std::max(first.width, second.width);
      tile.height = first.height + limits.gap_y + second.height;
      if (FiniteSize(tile) &&
          std::abs(first.width - second.width) <= kPackEpsilon)
        return true;
    }
    if (!FiniteSize(tile)) return false;
  }
  return false;
}

// Divider ratios change the partition without changing which Map cards share a
// row or column. A drop changes that topology, so its previous bounding box is
// only a placement anchor, not a minimum size for every new pane.
bool SameTopology(const Tile& a, const Tile& b) {
  if (a.id != b.id) return false;
  if (a.leaf() || b.leaf()) return a.leaf() && b.leaf() && a.card == b.card;
  return a.axis == b.axis && a.children.size() == b.children.size() &&
         std::equal(a.children.begin(), a.children.end(), b.children.begin(),
                    SameTopology);
}

bool SameArrangement(const Tile& reference, const Tile& edited) {
  if (reference.leaf() || edited.leaf())
    return reference.leaf() && edited.leaf() && reference.card == edited.card;
  return reference.axis == edited.axis &&
      reference.children.size() == edited.children.size() &&
      std::equal(reference.children.begin(), reference.children.end(),
                 edited.children.begin(), SameArrangement);
}

std::optional<PackedTile> Pack(const Tile& tree,
                               const std::map<Id, Bounds>& guesses,
                               const PackLimits& limits) {
  PackedTile packed;
  packed.card = tree.card;
  packed.axis = tree.axis;
  if (tree.leaf()) {
    const auto guess = guesses.find(tree.card);
    if (guess == guesses.end()) return {};
    packed.width = guess->second.width;
    packed.height = guess->second.height;
  } else {
    if (tree.children.size() != 2) return {};
    for (const auto& child : tree.children) {
      auto nested = Pack(child, guesses, limits);
      if (!nested) return {};
      packed.children.push_back(std::move(*nested));
    }
  }
  if (!Normalize(packed, limits)) return {};
  return packed;
}

void PlacePacked(const PackedTile& tile, double x, double y,
                 std::map<Id, Bounds>& placed, const PackLimits& limits) {
  if (tile.children.empty()) {
    placed[tile.card] = {x, y, tile.width, tile.height};
    return;
  }
  PlacePacked(tile.children[0], x, y, placed, limits);
  if (tile.axis == Axis::kAcross)
    PlacePacked(tile.children[1], x + tile.children[0].width + limits.gap_x,
                y, placed, limits);
  else
    PlacePacked(tile.children[1], x,
                y + tile.children[0].height + limits.gap_y, placed, limits);
}
// A deep new split can be taller than the Map cap if its opposite branch
// must share the full height. Preserve the split's order and gaps, letting
// shorter branches leave empty space instead of enlarging a page past its cap.
std::optional<Bounds> PlaceLoose(const Tile& tree, const Layout& layout,
                                 Point at, const PackLimits& limits,
                                 std::map<Id, Bounds>& placed) {
  if (tree.leaf()) {
    const auto* card = FindCard(layout, tree.card);
    if (!card || card->bounds.height <= 0) return std::nullopt;
    const double ceiling = MapMaxCardHeight(limits.policy);
    const double height = std::min(card->bounds.height, ceiling);
    const double width = std::min(ceiling * kMapProjectedMaxAspect,
        card->bounds.width * height / card->bounds.height);
    PackedTile leaf{tree.card, tree.axis, width, height, {}};
    if (!ClampLeaf(leaf, limits) || leaf.height > ceiling + kPackEpsilon)
      return std::nullopt;
    const Bounds bounds{at.x, at.y, leaf.width, leaf.height};
    placed[tree.card] = bounds;
    return bounds;
  }
  if (tree.children.size() != 2) return std::nullopt;
  const auto first = PlaceLoose(tree.children[0], layout, at, limits, placed);
  if (!first) return std::nullopt;
  Point next = at;
  if (tree.axis == Axis::kAcross)
    next.x = first->right() + limits.gap_x;
  else
    next.y = first->bottom() + limits.gap_y;
  const auto second = PlaceLoose(tree.children[1], layout, next, limits, placed);
  if (!second) return std::nullopt;
  return {Bounds{at.x, at.y,
      std::max(first->right(), second->right()) - at.x,
      std::max(first->bottom(), second->bottom()) - at.y}};
}

std::optional<std::map<Id, Bounds>> PlaceStructuralBranch(
    const Tile& branch, const Layout& reference, double fraction,
    double scale, const Policy& policy) {
  std::map<Id, Bounds> placed;
  std::function<std::optional<Bounds>(const Tile&, Point)> place =
      [&](const Tile& tile, Point origin) -> std::optional<Bounds> {
    if (tile.leaf()) {
      const auto* card = FindCard(reference, tile.card);
      if (!card) return {};
      const double ceiling = MapMaxCardHeight(policy);
      const double minimum_width = std::max({policy.map_min_width,
          policy.window_min_width, (48 + policy.control_size) / scale});
      double height = std::max({policy.map_min_height, policy.window_min_height,
                                card->bounds.height * fraction});
      double width = std::max(minimum_width, card->bounds.width * fraction);
      width = std::min(width, ceiling * kMapResizeMaxAspect);
      height = std::max({height, width / kMapResizeMaxAspect,
          (MapTitleHeight(width * scale - 1e-6, policy) +
           policy.resize_target) / scale});
      if (height > ceiling + kPackEpsilon || width < minimum_width)
        return {};
      placed[card->id] = {origin.x, origin.y, width, height};
      return Bounds{origin.x, origin.y, width, height + MapStackReserve(*card)};
    }
    if (tile.children.size() != 2) return {};
    const auto first = place(tile.children[0], origin);
    if (!first) return {};
    auto next = origin;
    if (tile.axis == Axis::kAcross) next.x = first->right() + policy.map_gap;
    else next.y = first->bottom() + policy.map_gap;
    const auto second = place(tile.children[1], next);
    if (!second) return {};
    return Bounds{origin.x, origin.y,
        std::max(first->right(), second->right()) - origin.x,
        std::max(first->bottom(), second->bottom()) - origin.y};
  };
  if (!place(branch, {0, 0})) return {};
  if (std::any_of(placed.begin(), placed.end(), [](const auto& entry) {
        return entry.second.bottom() > kBandHeight + kPackEpsilon;
      })) return {};
  return placed;
}

std::optional<std::vector<Card>> MapFromStructuralEdit(
    const Layout& layout, const std::vector<Card>& previous,
    const Tile& previous_tree, double scale, const Policy& policy) {
  auto reference = layout;
  for (auto& card : reference.cards) {
    auto original = std::find_if(previous.begin(), previous.end(),
        [&](const auto& candidate) { return candidate.id == card.id; });
    if (original == previous.end())
      original = std::find_if(previous.begin(), previous.end(),
          [&](const auto& candidate) {
            return !card.windows.empty() && std::all_of(card.windows.begin(),
                card.windows.end(), [&](Id window) {
                  return std::find(candidate.windows.begin(),
                      candidate.windows.end(), window) != candidate.windows.end();
                });
          });
    if (original != previous.end()) card.bounds = original->bounds;
  }
  if (SameArrangement(previous_tree, *layout.tree))
    return RepairMapGroupsOnAxis(reference, Axis::kAcross, policy.map_gap);
  std::vector<const Tile*> branches;
  std::function<void(const Tile&)> collect = [&](const Tile& tile) {
    if (tile.leaf()) return;
    const auto* original = FindTile(previous_tree, tile.id);
    if (original && SameTopology(*original, tile)) return;
    if (!original || original->leaf() || original->axis != tile.axis) {
      branches.push_back(&tile);
      return;
    }
    for (const auto& child : tile.children) collect(child);
  };
  collect(*layout.tree);
  auto projected = reference;
  for (const auto* branch : branches) {
    auto placed = PlaceStructuralBranch(*branch, reference, 1, scale, policy);
    if (!placed) {
      placed = PlaceStructuralBranch(*branch, reference, 0, scale, policy);
      if (!placed) return {};
      double low = 0, high = 1;
      for (int pass = 0; pass < 40; ++pass) {
        const double middle = (low + high) / 2;
        if (auto candidate = PlaceStructuralBranch(*branch, reference, middle,
                                                   scale, policy)) {
          placed = std::move(candidate);
          low = middle;
        } else high = middle;
      }
    }
    double shift_x = 0, shift_y = 0, bottom = 0;
    std::size_t anchors = 0;
    for (const auto& [id, bounds] : *placed) {
      bottom = std::max(bottom, bounds.bottom());
      const auto original = std::find_if(previous.begin(), previous.end(),
          [&](const auto& card) { return card.id == id; });
      if (original == previous.end()) continue;
      shift_x += original->bounds.x - bounds.x;
      shift_y += original->bounds.y - bounds.y;
      ++anchors;
    }
    if (!anchors) return {};
    shift_x /= anchors;
    shift_y = std::clamp(shift_y / anchors, 0.0,
                         std::max(0.0, kBandHeight - bottom));
    for (const auto& [id, bounds] : *placed) {
      auto& target = FindCard(projected, id)->bounds;
      target = bounds;
      target.x += shift_x;
      target.y += shift_y;
    }
  }
  return RepairMapGroupsOnAxis(projected, Axis::kAcross, policy.map_gap);
}
}  // namespace

Minimum MapSpacing(const std::vector<Card>& cards, double minimum) {
  std::vector<double> horizontal, vertical;
  for (const auto& a : cards) {
    double right = INFINITY, below = INFINITY;
    for (const auto& b : cards) {
      if (a.id == b.id) continue;
      const double dx = b.bounds.x - a.bounds.right();
      const double dy = b.bounds.y - a.bounds.bottom();
      if (dx >= minimum - 1e-6 && a.bounds.y < b.bounds.bottom() &&
          b.bounds.y < a.bounds.bottom())
        right = std::min(right, dx);
      if (dy >= minimum - 1e-6 && a.bounds.x < b.bounds.right() &&
          b.bounds.x < a.bounds.right())
        below = std::min(below, dy);
    }
    if (std::isfinite(right)) horizontal.push_back(right);
    if (std::isfinite(below)) vertical.push_back(below);
  }
  auto median = [minimum](std::vector<double> values) {
    if (values.empty()) return minimum;
    std::sort(values.begin(), values.end());
    return std::max(minimum, values[values.size() / 2]);
  };
  return {median(horizontal), median(vertical)};
}
std::optional<Axis> DividerResizeAxis(const Tile& reference, const Tile& edited) {
  if (!SameTopology(reference, edited)) return {};
  std::optional<Axis> result;
  bool mixed = false;
  std::function<void(const Tile&, const Tile&)> visit =
      [&](const Tile& before, const Tile& after) {
    if (before.leaf()) return;
    if (std::abs(before.ratio - after.ratio) > 1e-12) {
      if (result && *result != after.axis) mixed = true;
      result = after.axis;
    }
    for (std::size_t index = 0; index < before.children.size(); ++index)
      visit(before.children[index], after.children[index]);
  };
  visit(reference, edited);
  return mixed ? std::nullopt : result;
}

std::optional<std::vector<Card>> MapFromDividerResize(
    const Layout& layout, const Layout& reference, Axis axis, Bounds viewport,
    const Policy& policy, std::optional<Bounds> map_viewport) {
  if (!layout.tree || !reference.tree ||
      !SameTopology(*layout.tree, *reference.tree) ||
      layout.cards.size() != reference.cards.size()) return {};
  const auto spacing = MultitaskSpacing(policy);
  const auto before = PlaceTree(*reference.tree, viewport, policy, 1, spacing);
  const auto after = PlaceTree(*layout.tree, viewport, policy, 1, spacing);
  const double scale = MapScale(map_viewport.value_or(viewport));
  if (!before.feasible || !after.feasible || !std::isfinite(scale) || scale <= 0)
    return {};
  for (const auto& card : reference.cards) {
    const auto* current = FindCard(layout, card.id);
    if (!current || current->windows != card.windows ||
        card.bounds.height > MapMaxCardHeight(policy) + kPackEpsilon)
      return {};
  }
  if (*reference.tree == *layout.tree) return reference.cards;
  const bool across = axis == Axis::kAcross;
  std::map<Id, double> sizes;
  std::map<Id, MapAxisRange> ranges;
  for (const auto& pane : after.panes) {
    const auto old_pane = std::find_if(before.panes.begin(), before.panes.end(),
        [&](const Placement& previous) { return previous.card == pane.card; });
    const auto* card = FindCard(reference, pane.card);
    if (!card || old_pane == before.panes.end()) return {};
    const double old_span = across ? old_pane->bounds.width : old_pane->bounds.height;
    const double new_span = across ? pane.bounds.width : pane.bounds.height;
    if (old_span <= 0 || !std::isfinite(new_span)) return {};
    if (std::abs(old_span - new_span) < kPackEpsilon) continue;
    const auto bounds = card->bounds;
    const double desired = (across ? bounds.width : bounds.height) * new_span / old_span;
    double floor, ceiling;
    if (across) {
      floor = std::max({policy.map_min_width, policy.window_min_width,
                        (48 + policy.control_size) / scale});
      ceiling = bounds.height * kMapResizeMaxAspect;
      const auto usable = [&](double width) {
        return MapTitleHeight(width * scale - 1e-6, policy) +
                   policy.resize_target <= bounds.height * scale + kPackEpsilon;
      };
      if (!usable(floor) && usable(ceiling)) {
        double low = floor, high = ceiling;
        for (int pass = 0; pass < 40; ++pass) {
          const double middle = (low + high) / 2;
          if (usable(middle)) high = middle;
          else low = middle;
        }
        floor = high;
      }
      if (!usable(ceiling)) continue;
    } else {
      floor = std::max({policy.map_min_height, policy.window_min_height,
          bounds.width / kMapResizeMaxAspect,
          (MapTitleHeight(bounds.width * scale - 1e-6, policy) +
           policy.resize_target) / scale});
      ceiling = MapMaxCardHeight(policy);
    }
    if (floor > ceiling + kPackEpsilon) continue;
    sizes[card->id] = std::clamp(desired, std::min(floor, ceiling), ceiling);
    ranges[card->id] = {std::min(floor, ceiling), ceiling};
  }
  const auto attempt = [&](double fraction) {
    auto desired = reference.cards;
    for (auto& card : desired) {
      const auto size = sizes.find(card.id);
      if (size == sizes.end()) continue;
      auto& extent = across ? card.bounds.width : card.bounds.height;
      extent += (size->second - extent) * fraction;
    }
    return ResizeMapGroupsOnAxis(reference, desired, axis, ranges, policy.map_gap);
  };
  if (auto desired = attempt(1)) return desired;
  if (across) return {};
  auto best = attempt(0);
  if (!best) return {};
  double low = 0, high = 1;
  for (int pass = 0; pass < 40; ++pass) {
    const double middle = (low + high) / 2;
    if (auto candidate = attempt(middle)) {
      best = std::move(candidate);
      low = middle;
    } else high = middle;
  }
  return best;
}
std::optional<std::vector<Card>> MapFromTiles(const Layout& layout,
                                              const std::vector<Card>& previous,
                                              Bounds viewport,
                                              const Policy& policy,
                                              std::optional<Bounds> map_viewport,
                                              const Tile* previous_tree) {
  if (!layout.tree || viewport.width <= 0 || viewport.height <= 0 ||
      !std::isfinite(viewport.x) || !std::isfinite(viewport.y) ||
      !std::isfinite(viewport.width) || !std::isfinite(viewport.height))
    return std::nullopt;
  const double map_scale = MapScale(map_viewport.value_or(viewport));
  if (!std::isfinite(map_scale) || map_scale <= 0) return std::nullopt;
  if (previous_tree)
    if (const auto axis = DividerResizeAxis(*previous_tree, *layout.tree)) {
      auto reference = layout;
      reference.cards = previous;
      reference.tree = *previous_tree;
      if (auto resized = MapFromDividerResize(layout, reference, *axis, viewport,
                                              policy, map_viewport))
        return resized;
    }
  const auto geometry = PlaceTree(*layout.tree, viewport, policy);
  if (!geometry.feasible || geometry.panes.empty()) return std::nullopt;
  // A repeated projection of the same committed partition must preserve its
  // authored Map geometry. In particular, using a previous packed group's
  // larger bounds as a new starting footprint would grow it on every pass.
  if (previous_tree && layout.tree && *previous_tree == *layout.tree &&
      layout.cards.size() == previous.size()) {
    bool unchanged = true;
    for (const auto& card : layout.cards) {
      const auto old = std::find_if(previous.begin(), previous.end(),
                                    [&](const auto& c) { return c.id == card.id; });
      if (old == previous.end() || old->windows != card.windows ||
          old->bounds != card.bounds) {
        unchanged = false;
        break;
      }
    }
    if (unchanged && std::all_of(previous.begin(), previous.end(),
        [&](const Card& card) {
          return card.bounds.height <= MapMaxCardHeight(policy) + kPackEpsilon;
        })) return previous;
  }
  const bool membership_changed = layout.cards.size() != previous.size() ||
      std::any_of(layout.cards.begin(), layout.cards.end(), [&](const auto& card) {
        const auto original = std::find_if(previous.begin(), previous.end(),
            [&](const auto& candidate) { return candidate.id == card.id; });
        return original == previous.end() || original->windows != card.windows;
      });
  if (previous_tree &&
      (!SameTopology(*previous_tree, *layout.tree) || membership_changed))
    return MapFromStructuralEdit(layout, previous, *previous_tree, map_scale,
                                  policy);

  for (const auto& card : layout.cards)
    if (FindLeaf(*layout.tree, card.id) && FindMapDock(layout, card.id))
      return MapGroupsFromTiles(layout, previous, viewport, policy, map_viewport);

  std::set<Id> members;
  Bounds group;
  bool anchored = false;
  for (const auto& pane : geometry.panes) {
    if (!pane.card || !FindCard(layout, pane.card) ||
        !members.insert(pane.card).second)
      return std::nullopt;
    const auto old =
        std::find_if(previous.begin(), previous.end(),
                     [&](const auto& c) { return c.id == pane.card; });
    if (old == previous.end()) continue;  // A detached stack top is a new card.
    const auto r = old->bounds;
    if (!anchored) {
      group = r;
      anchored = true;
    } else {
      const double right = std::max(group.right(), r.right());
      const double bottom = std::max(group.bottom(), r.bottom());
      group.x = std::min(group.x, r.x);
      group.y = std::min(group.y, r.y);
      group.width = right - group.x;
      group.height = bottom - group.y;
    }
  }
  if (!anchored || group.width <= 0 || group.height <= 0 ||
      !std::isfinite(group.x) || !std::isfinite(group.y) ||
      !std::isfinite(group.width) || !std::isfinite(group.height))
    return std::nullopt;

  std::vector<Card> old_members;
  for (const auto& card : previous)
    if (members.contains(card.id)) old_members.push_back(card);
  const bool new_topology =
      previous_tree && !SameTopology(*previous_tree, *layout.tree);
  const auto spacing = MapSpacing(old_members, std::max(0.0, policy.map_gap));
  // Old gaps describe the old neighbours. An edge drop creates new neighbours;
  // using a former distant separation as their gap inflates the whole group.
  const double gap_x = new_topology ? std::max(0.0, policy.map_gap)
                                    : spacing.width;
  // A stacked pane keeps its layered edges clear of the pane below it, and a
  // stacked bottom row keeps them clear of other Map cards.
  double reserve_above = 0, reserve_below = 0;
  for (const auto& pane : geometry.panes)
    if (const auto* card = FindCard(layout, pane.card)) {
      auto& reserve = pane.bounds.bottom() < viewport.bottom() - 1e-6
                          ? reserve_above : reserve_below;
      reserve = std::max(reserve, MapStackReserve(*card));
    }
  const double min_gap_y = std::max(0.0, policy.map_gap) + reserve_above;
  double gap_y = new_topology ? min_gap_y
                              : std::max(spacing.height, min_gap_y);
  // Keep the enlarged controls usable even for a small subdivided pane.
  const double min_width =
      std::max(policy.map_min_width, (48 + policy.control_size) / map_scale);
  auto pack_with = [&](double width_floor, double vertical_gap,
                       double size_fraction = 1.0) {
    const PackLimits attempt{policy, map_scale, gap_x, vertical_gap,
                             width_floor};
    std::map<Id, Bounds> guesses;
    for (const auto& pane : geometry.panes) {
      const auto r = pane.bounds;
      guesses[pane.card] = {
          0, 0,
          std::max(0.0, r.width * (group.width + gap_x) / viewport.width -
                            gap_x) * size_fraction,
          std::max(0.0, r.height * (group.height + vertical_gap) /
                            viewport.height - vertical_gap) * size_fraction};
    }
    return Pack(*layout.tree, guesses, attempt);
  };
  auto packed = pack_with(min_width, gap_y);
  if (!packed) {
    // Wider cards can collapse wrapped controls to one row and recover enough
    // height to fit, even after the aspect ceiling grows their page height.
    const double one_row_width =
        std::max(min_width, (policy.min_width + 1) / map_scale);
    packed = pack_with(one_row_width, gap_y);
  }
  if (!packed && gap_y > min_gap_y + kPackEpsilon) {
    gap_y = min_gap_y;
    packed = pack_with(min_width, gap_y);
    if (!packed)
      packed = pack_with(std::max(min_width,
                                  (policy.min_width + 1) / map_scale), gap_y);
  }
  if (new_topology) {
    // The former selected cards' total page area is a size budget, not an
    // extra minimum. Search down from the projected shares until the new
    // row/column shape fits near that budget. Chrome and aspect minimums can
    // exceed it, in which case the smallest feasible pack wins. A divider
    // keeps the existing topology and continues to use its authored footprint.
    double area_budget = 0;
    for (const auto& card : old_members)
      area_budget += card.bounds.width * card.bounds.height;
    const double one_row_width =
        std::max(min_width, (policy.min_width + 1) / map_scale);
    auto fit_at = [&](double fraction) {
      auto attempt = pack_with(min_width, gap_y, fraction);
      if (!attempt) attempt = pack_with(one_row_width, gap_y, fraction);
      return attempt;
    };
    auto within_budget = [&](const PackedTile& tile) {
      return tile.height <= kBandHeight + kPackEpsilon &&
             tile.width * tile.height <= area_budget + kPackEpsilon;
    };
    if (!packed || !within_budget(*packed)) {
      auto smallest = fit_at(0);
      if (smallest) {
        packed = smallest;
        if (within_budget(*smallest)) {
          double lo = 0, hi = 1;
          for (int pass = 0; pass < 32; ++pass) {
            const double mid = (lo + hi) / 2;
            auto candidate = fit_at(mid);
            if (candidate && within_budget(*candidate)) {
              packed = std::move(candidate);
              lo = mid;
            } else {
              hi = mid;
            }
          }
        }
      }
    }
  }
  // A changed Multitask partition may produce a card taller than Map allows.
  // Search the original pane shares down to their chrome minimum, preserving
  // tile order, shared edges, aspect, and the old group's placement anchor.
  const auto height_fits = [&](const PackedTile& root) {
    std::function<bool(const PackedTile&)> visit = [&](const PackedTile& tile) {
      if (tile.children.empty())
        return tile.height <= MapMaxCardHeight(policy) + kPackEpsilon;
      return std::all_of(tile.children.begin(), tile.children.end(), visit);
    };
    return visit(root);
  };
  if (!packed || !height_fits(*packed)) {
    const double one_row_width =
        std::max(min_width, (policy.min_width + 1) / map_scale);
    auto fit_at = [&](double fraction) -> std::optional<PackedTile> {
      auto candidate = pack_with(min_width, gap_y, fraction);
      if (candidate && height_fits(*candidate)) return candidate;
      candidate = pack_with(one_row_width, gap_y, fraction);
      return candidate && height_fits(*candidate) ? candidate : std::nullopt;
    };
    auto smallest = fit_at(0);
    if (smallest) {
      packed = std::move(smallest);
      double area_budget = 0;
      if (new_topology)
        for (const auto& card : old_members)
          area_budget += card.bounds.width * card.bounds.height;
      const bool area_feasible = !new_topology ||
          packed->width * packed->height <= area_budget + kPackEpsilon;
      if (area_feasible) {
        double lo = 0, hi = 1;
        for (int pass = 0; pass < 32; ++pass) {
          const double mid = (lo + hi) / 2;
          auto candidate = fit_at(mid);
          if (candidate && (!new_topology ||
              candidate->width * candidate->height <= area_budget + kPackEpsilon)) {
            packed = std::move(candidate);
            lo = mid;
          } else {
            hi = mid;
          }
        }
      }
    } else {
      packed.reset();
    }
  }
  const PackLimits limits{policy, map_scale, gap_x, gap_y, min_width};
  std::map<Id, Bounds> placed;
  if (packed && packed->height <= kBandHeight) {
    group.width = packed->width;
    group.height = packed->height;
    group.y = std::clamp(group.y, 0.0, kBandHeight - group.height);
    PlacePacked(*packed, group.x, group.y, placed, limits);
  } else {
    if (!new_topology) return std::nullopt;
    const auto loose = PlaceLoose(*layout.tree, layout, {0, 0}, limits, placed);
    if (!loose || loose->height > kBandHeight) return std::nullopt;
    group.width = loose->width;
    group.height = loose->height;
    group.y = std::clamp(group.y, 0.0, kBandHeight - group.height);
    for (auto& [id, bounds] : placed) {
      bounds.x += group.x;
      bounds.y += group.y;
    }
  }
  auto cards = layout.cards;
  for (auto& card : cards)
    if (const auto found = placed.find(card.id); found != placed.end())
      card.bounds = found->second;

  // Repair other cards against one pinned group obstacle. Individual mirrored
  // panes must never be nudged out of their packed group by collision repair.
  auto obstacles = layout;
  obstacles.cards.clear();
  ReleaseMapDocksForTiles(obstacles);
  for (auto& card : cards) {
    if (members.contains(card.id)) continue;
    const auto old =
        std::find_if(previous.begin(), previous.end(),
                     [&](const auto& c) { return c.id == card.id; });
    if (old != previous.end()) card.bounds = old->bounds;
    obstacles.cards.push_back(card);
  }
  // The group is one obstacle; two placeholder windows give it a stack's
  // reserve when its bottom row is stacked.
  obstacles.cards.push_back({0, group, reserve_below > 0 ? std::vector<Id>{0, 0}
                                                         : std::vector<Id>{}});
  for (const auto& repaired : RepairMapGroups(obstacles, 0, policy.map_gap)) {
    if (!repaired.id) continue;
    for (auto& card : cards)
      if (card.id == repaired.id) card.bounds = repaired.bounds;
  }
  return cards;
}

std::vector<Card> MapAfterMultitaskEdit(
    const Layout& layout, const std::vector<Card>& previous, Bounds viewport,
    const Policy& policy, std::optional<Bounds> map_viewport,
    const Tile* previous_tree) {
  if (auto projected = MapFromTiles(layout, previous, viewport, policy,
                                    map_viewport, previous_tree))
    return *projected;

  // An impossible Map pack never vetoes a feasible Multitask edit. Dividers
  // leave every Map card exactly where it was. Changes in membership can
  // alter a stack's collision reserve, so repair those independently.
  auto cards = layout.cards;
  bool membership_changed = cards.size() != previous.size();
  double right = 0;
  for (const auto& card : cards) {
    const auto old = std::find_if(previous.begin(), previous.end(),
                                  [&](const Card& c) { return c.id == card.id; });
    if (old == previous.end()) continue;
    membership_changed |= card.windows != old->windows;
    right = std::max(right, MapCardFootprint(layout, card).right());
  }
  if (!membership_changed) return cards;
  for (auto& card : cards) {
    if (std::any_of(previous.begin(), previous.end(),
                    [&](const Card& old) { return old.id == card.id; }))
      continue;
    card.bounds.x = right + policy.map_gap;
    right = card.bounds.right();
  }
  auto fallback = layout;
  fallback.cards = std::move(cards);
  return RepairMapGroups(fallback, layout.active, policy.map_gap);
}

}  // namespace holodesk::canvas
