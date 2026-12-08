#include <algorithm>
#include <limits>
#include <numeric>

#include "canvas_core/layout_types.h"

namespace holodesk::canvas {
bool MapCardsCrowded(const std::vector<Card>& cards, double gap) {
  for (std::size_t i = 0; i < cards.size(); ++i)
    for (std::size_t j = i + 1; j < cards.size(); ++j)
      if (Intersects(MapCollisionFootprint(cards[i]), MapCollisionFootprint(cards[j]),
                     gap - 1e-6))
        return true;
  return false;
}
std::vector<Card> CompactMapGaps(const std::vector<Card>& cards, double max_gap,
                                 double anchor_x) {
  if (cards.size() < 2 || !(max_gap >= 0)) return cards;
  std::vector<std::size_t> order(cards.size());
  std::iota(order.begin(), order.end(), std::size_t{0});
  std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
    return cards[a].bounds.x < cards[b].bounds.x;
  });
  // Runs: cards whose x-extents touch or overlap, left to right.
  struct Run { double x, right; };
  std::vector<Run> runs;
  std::vector<std::size_t> run_of(cards.size());
  for (const std::size_t i : order) {
    const Bounds& b = cards[i].bounds;
    if (runs.empty() || b.x > runs.back().right) runs.push_back({b.x, b.right()});
    else runs.back().right = std::max(runs.back().right, b.right());
    run_of[i] = runs.size() - 1;
  }
  std::size_t anchor = 0;
  // With anchor_x of +/-infinity every distance is infinite, none beats this
  // initial value, and the leftmost run (index 0) stays.
  double nearest = std::numeric_limits<double>::infinity();
  // Each run's shift if the leftmost stayed: every stretch before it closed to the cap.
  std::vector<double> shift(runs.size(), 0.0);
  for (std::size_t r = 0; r < runs.size(); ++r) {
    // A stretch already at the cap stays: without the tolerance, rounding leaves ~1e-11 to close
    // on every open, which would make each open a layout change (cancelling gestures, motion).
    if (r) {
      const double gap = runs[r].x - runs[r - 1].right;
      shift[r] = shift[r - 1] - (gap > max_gap + 1e-6 ? gap - max_gap : 0.0);
    }
    const double d = std::max({runs[r].x - anchor_x, anchor_x - runs[r].right, 0.0});
    if (d < nearest) { nearest = d; anchor = r; }
  }
  auto out = cards;
  for (std::size_t i = 0; i < out.size(); ++i)
    out[i].bounds.x += shift[run_of[i]] - shift[anchor];
  return out;
}
std::vector<Card> CompactMapGaps(const std::vector<Card>& cards, double max_gap,
                                 double anchor_x,
                                 const std::vector<Id>& pinned) {
  if (pinned.empty()) return CompactMapGaps(cards, max_gap, anchor_x);
  if (cards.size() < 2 || !(max_gap >= 0)) return cards;
  std::vector<std::size_t> order(cards.size());
  std::iota(order.begin(), order.end(), std::size_t{0});
  std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
    return cards[a].bounds.x < cards[b].bounds.x;
  });
  struct Run { double x, right; bool pinned; };
  std::vector<Run> runs;
  std::vector<std::size_t> run_of(cards.size());
  for (const std::size_t i : order) {
    const Bounds& b = cards[i].bounds;
    const bool pin = std::find(pinned.begin(), pinned.end(), cards[i].id) != pinned.end();
    if (runs.empty() || b.x > runs.back().right) runs.push_back({b.x, b.right(), pin});
    else {
      runs.back().right = std::max(runs.back().right, b.right());
      runs.back().pinned = runs.back().pinned || pin;
    }
    run_of[i] = runs.size() - 1;
  }
  std::size_t anchor = 0;
  double nearest = std::numeric_limits<double>::infinity();
  for (std::size_t r = 0; r < runs.size(); ++r) {
    const double d = std::max({runs[r].x - anchor_x, anchor_x - runs[r].right, 0.0});
    if (d < nearest) { nearest = d; anchor = r; }
  }
  // Away from the anchor, each run shifts by the stretches closed between it and the nearest run
  // that stays (the anchor's, or a pinned one); a stretch beside a pinned run stays open.
  auto closed = [&](std::size_t left, std::size_t right) {
    if (runs[left].pinned || runs[right].pinned) return 0.0;
    const double gap = runs[right].x - runs[left].right;
    return gap > max_gap + 1e-6 ? gap - max_gap : 0.0;
  };
  std::vector<double> shift(runs.size(), 0.0);
  double acc = 0;
  for (std::size_t r = anchor + 1; r < runs.size(); ++r) {
    acc = runs[r].pinned ? 0.0 : acc - closed(r - 1, r);
    shift[r] = acc;
  }
  acc = 0;
  for (std::size_t r = anchor; r-- > 0;) {
    acc = runs[r].pinned ? 0.0 : acc + closed(r, r + 1);
    shift[r] = acc;
  }
  auto out = cards;
  for (std::size_t i = 0; i < out.size(); ++i) out[i].bounds.x += shift[run_of[i]];
  return out;
}
std::vector<Card> RepairMap(const std::vector<Card>& input, Id edited,
                            Bounds desired, double gap, double edited_gap,
                            const MapReserves& reserves) {
  auto out = input;
  // The band bounds a footprint's card, not the reserve hanging below it.
  auto reserve = [&](Id id) {
    const auto found = reserves.find(id);
    return found == reserves.end() ? 0.0 : found->second;
  };
  for (auto& c : out)
    c.bounds = ClampMap(c.id == edited ? desired : c.bounds, reserve(c.id));
  if (out.empty()) return out;
  auto spacing = [&](std::size_t a, std::size_t b) {
    return edited_gap >= 0 && (out[a].id == edited || out[b].id == edited)
               ? edited_gap
               : gap;
  };
  // Keep legal scenes byte-stable; bounded local nudges usually preserve the
  // desk.
  auto legal = [&] {
    for (std::size_t i = 0; i < out.size(); ++i)
      for (std::size_t j = i + 1; j < out.size(); ++j)
        if (Intersects(out[i].bounds, out[j].bounds, spacing(i, j)))
          return false;
    return true;
  };
  if (legal()) return out;
  std::vector<std::size_t> stable(out.size());
  std::iota(stable.begin(), stable.end(), 0);
  std::sort(stable.begin(), stable.end(),
            [&](auto a, auto b) { return out[a].id < out[b].id; });
  std::size_t moves = 0;
  const auto move_budget = out.size() * 4;
  for (std::size_t pass = 0; pass < out.size() * 4 && moves < move_budget;
       ++pass) {
    bool moved = false;
    for (std::size_t a_index = 0; a_index < out.size() && moves < move_budget;
         ++a_index) {
      for (std::size_t b_index = a_index + 1;
           b_index < out.size() && moves < move_budget; ++b_index) {
        const auto i = stable[a_index], j = stable[b_index];
        const double pair_gap = spacing(i, j);
        if (!Intersects(out[i].bounds, out[j].bounds, pair_gap)) continue;
        const auto pin = out[j].id == edited ? j : i;
        const auto move = pin == i ? j : i;
        const auto a = out[pin].bounds, b = out[move].bounds;
        std::vector<Bounds> options = {
            {a.right() + pair_gap, b.y, b.width, b.height},
            {a.x - pair_gap - b.width, b.y, b.width, b.height},
            {b.x, a.bottom() + pair_gap, b.width, b.height},
            {b.x, a.y - pair_gap - b.height, b.width, b.height}};
        double best = 1e100;
        Bounds chosen = b;
        for (auto c : options) {
          if (c.y < 0 || c.bottom() - reserve(out[move].id) > kBandHeight)
            continue;
          int collisions = 0;
          for (std::size_t k = 0; k < out.size(); ++k)
            if (k != move && Intersects(c, out[k].bounds, spacing(move, k)))
              ++collisions;
          const auto original = input[move].bounds;
          const double cost = collisions * 1e8 + std::abs(c.x - original.x) +
                              std::abs(c.y - original.y);
          if (cost < best) {
            best = cost;
            chosen = c;
          }
        }
        out[move].bounds = chosen;
        ++moves;
        moved = true;
      }
    }
    if (!moved || legal()) return out;
  }
  // Guaranteed horizontal DAG repair. All constraints follow this total order.
  std::vector<std::size_t> order(out.size());
  std::iota(order.begin(), order.end(), 0);
  std::sort(order.begin(), order.end(), [&](auto a, auto b) {
    const double ca = out[a].bounds.x + out[a].bounds.width / 2;
    const double cb = out[b].bounds.x + out[b].bounds.width / 2;
    return ca != cb ? ca < cb : out[a].id < out[b].id;
  });
  auto anchor = std::find_if(order.begin(), order.end(),
                             [&](auto i) { return out[i].id == edited; });
  const std::size_t mid =
      anchor == order.end() ? 0
                            : static_cast<std::size_t>(anchor - order.begin());
  auto conflict_y = [&](std::size_t a, std::size_t b) {
    return out[a].bounds.y < out[b].bounds.bottom() + spacing(a, b) &&
           out[b].bounds.y < out[a].bounds.bottom() + spacing(a, b);
  };
  for (std::size_t p = mid + 1; p < order.size(); ++p)
    for (std::size_t q = mid; q < p; ++q)
      if (conflict_y(order[p], order[q]))
        out[order[p]].bounds.x =
            std::max(out[order[p]].bounds.x, out[order[q]].bounds.right() +
                                                 spacing(order[p], order[q]));
  for (std::size_t p = mid; p > 0;) {
    --p;
    for (std::size_t q = p + 1; q < order.size(); ++q)
      if (conflict_y(order[p], order[q]))
        out[order[p]].bounds.x =
            std::min(out[order[p]].bounds.x, out[order[q]].bounds.x -
                                                 spacing(order[p], order[q]) -
                                                 out[order[p]].bounds.width);
  }
  return out;
}
}  // namespace holodesk::canvas
