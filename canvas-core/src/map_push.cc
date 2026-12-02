#include <cmath>
#include <numeric>

#include "canvas_core/map_push.h"

namespace holodesk::canvas {
namespace {
enum class Direction { kRight, kLeft, kDown, kUp };
Direction EntrySide(Bounds origin, Bounds desired, Bounds target) {
  const double dx = desired.x - origin.x, dy = desired.y - origin.y;
  Direction side = Direction::kRight;
  double entry = -1;
  auto consider = [&](bool eligible, double time, Direction direction) {
    if (eligible && time >= entry && time <= 1 + 1e-7) {
      entry = time;
      side = direction;
    }
  };
  if (dx > 0)
    consider(origin.right() <= target.x + 1e-7,
             (target.x - origin.right()) / dx, Direction::kRight);
  if (dx < 0)
    consider(origin.x >= target.right() - 1e-7,
             (target.right() - origin.x) / dx, Direction::kLeft);
  if (dy > 0)
    consider(origin.bottom() <= target.y + 1e-7,
             (target.y - origin.bottom()) / dy, Direction::kDown);
  if (dy < 0)
    consider(origin.y >= target.bottom() - 1e-7,
             (target.bottom() - origin.y) / dy, Direction::kUp);
  if (entry >= -1e-7) return side;
  const std::vector<std::pair<double, Direction>> distances = {
      {std::abs(desired.right() - target.x), Direction::kRight},
      {std::abs(target.right() - desired.x), Direction::kLeft},
      {std::abs(desired.bottom() - target.y), Direction::kDown},
      {std::abs(target.bottom() - desired.y), Direction::kUp}};
  return std::min_element(distances.begin(), distances.end(),
                          [](auto a, auto b) { return a.first < b.first; })
      ->second;
}
// The side needing the shortest move to clear the pin, so a drop nudges a
// neighbour instead of shoving it along the drag path.
Direction NearestClearSide(Bounds pin, Bounds target, double gap) {
  const std::vector<std::pair<double, Direction>> moves = {
      {pin.right() + gap - target.x, Direction::kRight},
      {target.right() + gap - pin.x, Direction::kLeft},
      {pin.bottom() + gap - target.y, Direction::kDown},
      {target.bottom() + gap - pin.y, Direction::kUp}};
  return std::min_element(moves.begin(), moves.end(),
                          [](auto a, auto b) { return a.first < b.first; })
      ->second;
}
// The smallest move that clears the pin, as a share of the moved dimension.
// Width is unbounded; a vertical move must stay within the band.
// `target` is a footprint holding `reserve` DIP of stack edges below its card:
// the card's own height is the dimension moved, and its bottom meets the band.
double MoveShare(Bounds pin, Bounds target, double reserve, double gap) {
  const double down = pin.bottom() + gap - target.y;
  const double up = target.bottom() + gap - pin.y;
  const double height = target.height - reserve;
  double share = std::min(pin.right() + gap - target.x,
                          target.right() + gap - pin.x) / target.width;
  if (target.bottom() - reserve + down <= kBandHeight)
    share = std::min(share, down / height);
  if (target.y - up >= 0) share = std::min(share, up / height);
  return share;
}
// Trim the target's edge facing the pin when that clears it within the limit,
// above the Map minimum, and by no larger share than the smallest move. Per
// edge a trim and a move clear the same distance; trimming wins the tie since
// it disturbs no other card. `target` is the neighbour's footprint, whose
// bottom `reserve` DIP are a stack's layered edges: the share and the minimum
// measure the card's own height.
std::optional<Bounds> TrimClear(Bounds pin, Bounds target, double reserve,
                                const Policy& p) {
  const double gap = p.map_gap;
  const double left = pin.right() + gap - target.x;
  const double right = target.right() + gap - pin.x;
  const double top = pin.bottom() + gap - target.y;
  const double bottom = target.bottom() + gap - pin.y;
  const auto t = target;
  const double height = t.height - reserve;
  const std::array<std::pair<double, Bounds>, 4> trims = {{
      {left / t.width, {t.x + left, t.y, t.width - left, t.height}},
      {right / t.width, {t.x, t.y, t.width - right, t.height}},
      {top / height, {t.x, t.y + top, t.width, t.height - top}},
      {bottom / height, {t.x, t.y, t.width, t.height - bottom}}}};
  std::optional<Bounds> best;
  double limit =
      std::min(p.map_drop_shrink_limit, MoveShare(pin, t, reserve, gap));
  for (const auto& [share, trimmed] : trims)
    if (share <= limit + 1e-9 && trimmed.width >= p.map_min_width - 1e-9 &&
        trimmed.height - reserve >= p.map_min_height - 1e-9) {
      limit = share;
      best = trimmed;
    }
  return best;
}
enum class MapEdit { kMove, kResize, kDrop };
std::vector<Card> PushMapEdit(const std::vector<Card>& input, Id edited,
                              Bounds desired, double gap, MapEdit edit,
                              const MapReserves& reserves) {
  auto out = input;
  auto reserve = [&](Id id) {
    const auto found = reserves.find(id);
    return found == reserves.end() ? 0.0 : found->second;
  };
  const auto found = std::find_if(
      out.begin(), out.end(), [&](const auto& c) { return c.id == edited; });
  if (found == out.end())
    return RepairMap(input, edited, desired, gap, -1, reserves);
  const std::size_t active = found - out.begin();
  if (edit != MapEdit::kResize) {
    desired.width = input[active].bounds.width;
    desired.height = input[active].bounds.height;
  }
  const double active_gap = edit == MapEdit::kMove ? 0 : gap;
  out[active].bounds = ClampMap(desired, reserve(edited));
  std::vector<std::size_t> order(out.size());
  std::iota(order.begin(), order.end(), 0);
  std::sort(order.begin(), order.end(),
            [&](auto a, auto b) { return out[a].id < out[b].id; });
  std::vector<std::pair<std::size_t, Direction>> queue{
      {active, Direction::kRight}};
  std::size_t moves = 0;
  const std::size_t budget = out.size() * 4;
  for (std::size_t cursor = 0; cursor < queue.size() && moves < budget;
       ++cursor) {
    const auto [pin, inherited] = queue[cursor];
    for (auto other : order) {
      if (other == active || other == pin) continue;
      const double spacing = pin == active ? active_gap : gap;
      const auto a = out[pin].bounds;
      auto b = out[other].bounds;
      if (!Intersects(a, b, spacing)) continue;
      auto direction = pin != active ? inherited
                       : edit == MapEdit::kDrop
                           ? NearestClearSide(a, b, spacing)
                           : EntrySide(input[active].bounds, a, b);
      switch (direction) {
        case Direction::kRight:
          b.x = a.right() + spacing;
          break;
        case Direction::kLeft:
          b.x = a.x - spacing - b.width;
          break;
        case Direction::kDown:
          b.y = a.bottom() + spacing;
          break;
        case Direction::kUp:
          b.y = a.y - spacing - b.height;
          break;
      }
      if (b.y < 0 || b.bottom() - reserve(out[other].id) > kBandHeight) {
        // At a vertical boundary route around the pushed block horizontally.
        // Width is unbounded; never stop the pointer or squash a passive card.
        b = out[other].bounds;
        auto right = b, left = b;
        right.x = a.right() + spacing;
        left.x = a.x - spacing - b.width;
        if (Intersects(right, out[active].bounds, active_gap))
          right.x = out[active].bounds.right() + active_gap;
        if (Intersects(left, out[active].bounds, active_gap))
          left.x = out[active].bounds.x - active_gap - left.width;
        const bool go_right = std::abs(right.x - b.x) <= std::abs(left.x - b.x);
        b = go_right ? right : left;
        direction = go_right ? Direction::kRight : Direction::kLeft;
      }
      out[other].bounds = b;
      queue.push_back({other, direction});
      if (++moves >= budget) break;
    }
  }
  // Shared bounded repair supplies the guarantee for dense/cyclic cascades.
  // Dragging can touch neighbours; resizing and dropping retain the ordinary
  // Map gutter.
  return RepairMap(out, edited, out[active].bounds, gap, active_gap, reserves);
}
}  // namespace
std::vector<Card> PushMap(const std::vector<Card>& input, Id edited,
                          Bounds desired, double gap,
                          const MapReserves& reserves) {
  return PushMapEdit(input, edited, desired, gap, MapEdit::kMove, reserves);
}
std::vector<Card> NudgeMap(const std::vector<Card>& input, Id edited,
                           Bounds desired, double gap,
                           const MapReserves& reserves) {
  return PushMapEdit(input, edited, desired, gap, MapEdit::kDrop, reserves);
}
std::vector<Card> ResizeMapPeers(const std::vector<Card>& input, Id edited,
                                 Bounds desired, double gap,
                                 const MapReserves& reserves) {
  return PushMapEdit(input, edited, desired, gap, MapEdit::kResize, reserves);
}
std::optional<std::vector<Card>> RepairMapOnAxis(
    const Layout& reference, const std::vector<Card>& desired, Axis axis,
    double gap) {
  struct Member {
    Id id;
    Bounds original, desired, footprint;
  };
  struct Separation {
    std::size_t leading, trailing;
    double distance;
  };
  const bool across = axis == Axis::kAcross;
  auto coordinate = [across](Bounds bounds) {
    return across ? bounds.x : bounds.y;
  };
  auto extent = [across](Bounds bounds) {
    return across ? bounds.width : bounds.height;
  };
  std::vector<Member> members;
  for (const auto& card : desired) {
    const auto* original = FindCard(reference, card.id);
    if (!original || original->windows != card.windows) return {};
    auto footprint = card.bounds;
    footprint.height += MapCardFootprint(reference, *original).height -
                        original->bounds.height;
    members.push_back({card.id, original->bounds, card.bounds, footprint});
  }
  std::sort(members.begin(), members.end(), [&](const auto& first,
                                               const auto& second) {
    const double leading = coordinate(first.original);
    const double trailing = coordinate(second.original);
    return leading == trailing ? first.id < second.id : leading < trailing;
  });
  const auto count = members.size();
  std::vector<Separation> constraints;
  for (std::size_t leading = 0; leading < count; ++leading)
    for (std::size_t trailing = leading + 1; trailing < count; ++trailing) {
      const auto first = members[leading].footprint;
      const auto second = members[trailing].footprint;
      const bool overlap = across
          ? first.y < second.bottom() + gap - 1e-7 &&
                second.y < first.bottom() + gap - 1e-7
          : first.x < second.right() + gap - 1e-7 &&
                second.x < first.right() + gap - 1e-7;
      if (overlap)
        constraints.push_back({leading, trailing, extent(first) + gap});
    }
  std::vector<double> origin, earliest(count, across ? -INFINITY : 0),
      latest(count, INFINITY);
  for (const auto& member : members) origin.push_back(coordinate(member.original));
  if (!across) {
    for (std::size_t index = 0; index < count; ++index)
      latest[index] = kBandHeight - members[index].desired.height;
    for (std::size_t index = 0; index < count; ++index)
      for (const auto& edge : constraints)
        if (edge.leading == index)
          earliest[edge.trailing] = std::max(earliest[edge.trailing],
                                            earliest[index] + edge.distance);
    for (std::size_t cursor = count; cursor > 0; --cursor)
      for (const auto& edge : constraints)
        if (edge.trailing == cursor - 1)
          latest[edge.leading] = std::min(latest[edge.leading],
              latest[edge.trailing] - edge.distance);
    for (std::size_t index = 0; index < count; ++index)
      if (earliest[index] > latest[index] + 1e-7) return {};
  }
  auto legal = [&](const std::vector<double>& positions) {
    for (std::size_t index = 0; index < count; ++index)
      if (!std::isfinite(positions[index]) ||
          (!across && (positions[index] < -1e-7 ||
                       positions[index] + members[index].desired.height >
                           kBandHeight + 1e-7))) return false;
    for (const auto& edge : constraints)
      if (positions[edge.leading] + edge.distance >
          positions[edge.trailing] + 1e-7) return false;
    return true;
  };
  if (legal(origin)) return desired;
  auto forward = origin, backward = origin;
  for (std::size_t index = 0; index < count; ++index) {
    forward[index] = std::clamp(origin[index], earliest[index],
                                std::max(earliest[index], latest[index]));
    backward[index] = forward[index];
  }
  for (std::size_t index = 0; index < count; ++index)
    for (const auto& edge : constraints)
      if (edge.leading == index)
        forward[edge.trailing] = std::max(forward[edge.trailing],
                                          forward[index] + edge.distance);
  for (std::size_t cursor = count; cursor > 0; --cursor)
    for (const auto& edge : constraints)
      if (edge.trailing == cursor - 1)
        backward[edge.leading] = std::min(backward[edge.leading],
            backward[edge.trailing] - edge.distance);
  std::vector<double> balanced(count);
  std::vector<std::size_t> components(count);
  std::iota(components.begin(), components.end(), 0);
  for (std::size_t index = 0; index < count; ++index)
    balanced[index] = (forward[index] + backward[index]) / 2;
  for (const auto& edge : constraints) {
    const bool moved = forward[edge.leading] != origin[edge.leading] ||
        backward[edge.leading] != origin[edge.leading] ||
        forward[edge.trailing] != origin[edge.trailing] ||
        backward[edge.trailing] != origin[edge.trailing];
    const bool touching =
        forward[edge.leading] + edge.distance >= forward[edge.trailing] - 1e-7 ||
        backward[edge.leading] + edge.distance >= backward[edge.trailing] - 1e-7;
    if (!moved || !touching) continue;
    const auto from = components[edge.trailing], to = components[edge.leading];
    for (auto& component : components) if (component == from) component = to;
  }
  for (std::size_t component = 0; component < count; ++component) {
    double shift = 0, low = -INFINITY, high = INFINITY;
    std::size_t size = 0;
    for (std::size_t index = 0; index < count; ++index) {
      if (components[index] != component) continue;
      shift += origin[index] - balanced[index];
      ++size;
      if (!across) {
        low = std::max(low, -balanced[index]);
        high = std::min(high, kBandHeight - members[index].desired.height -
                                  balanced[index]);
      }
    }
    if (!size) continue;
    for (const auto& edge : constraints) {
      const bool inside_leading = components[edge.leading] == component;
      const bool inside_trailing = components[edge.trailing] == component;
      if (inside_leading && !inside_trailing)
        high = std::min(high, balanced[edge.trailing] -
                                 balanced[edge.leading] - edge.distance);
      if (!inside_leading && inside_trailing)
        low = std::max(low, balanced[edge.leading] + edge.distance -
                               balanced[edge.trailing]);
    }
    if (low > high) continue;
    shift = std::clamp(shift / size, low, high);
    for (std::size_t index = 0; index < count; ++index)
      if (components[index] == component) balanced[index] += shift;
  }
  auto cost = [&](const std::vector<double>& positions) {
    double total = 0;
    for (std::size_t index = 0; index < count; ++index) {
      const double delta = positions[index] - origin[index];
      total += delta * delta;
    }
    return total;
  };
  std::optional<std::vector<double>> best;
  for (const auto& candidate : {forward, backward, balanced}) {
    if (!legal(candidate)) continue;
    if (!best || cost(candidate) < cost(*best) - 1e-7 ||
        (std::abs(cost(candidate) - cost(*best)) <= 1e-7 && candidate < *best))
      best = candidate;
  }
  if (!best) return {};
  auto result = desired;
  for (auto& card : result)
    for (std::size_t index = 0; index < count; ++index)
      if (card.id == members[index].id) {
        if (across) card.bounds.x = (*best)[index];
        else card.bounds.y = std::clamp((*best)[index], 0.0,
                                        kBandHeight - card.bounds.height);
      }
  return result;
}
std::vector<Card> DropMap(const std::vector<Card>& input, Id dropped,
                          Bounds released, const Policy& policy) {
  // Place footprints, so stacked cards' edges stay clear, then restore each
  // card's own height from its footprint.
  auto cards = input;
  MapReserves reserves;
  for (auto& card : cards) {
    reserves[card.id] = MapStackReserve(card);
    card.bounds.height += reserves[card.id];
  }
  const auto found = std::find_if(cards.begin(), cards.end(),
                                  [&](const auto& c) { return c.id == dropped; });
  if (found != cards.end()) {
    const auto pin = ClampMap(
        {released.x, released.y, found->bounds.width, found->bounds.height},
        reserves[dropped]);
    for (auto& card : cards)
      if (card.id != dropped && Intersects(pin, card.bounds, policy.map_gap))
        if (const auto trimmed =
                TrimClear(pin, card.bounds, reserves[card.id], policy))
          card.bounds = *trimmed;
  }
  auto placed = PushMapEdit(cards, dropped, released, policy.map_gap,
                            MapEdit::kDrop, reserves);
  for (auto& card : placed) card.bounds.height -= reserves[card.id];
  return placed;
}
}  // namespace holodesk::canvas
