#include <functional>
#include <limits>
#include <numeric>
#include <tuple>

#include "canvas_core/layout_types.h"

namespace holodesk::canvas {
namespace {
double Weight(const Card& c) { return c.bounds.width * c.bounds.height; }
Tile SplitGroups(std::vector<Card> cards, Bounds r, Id* next) {
  if (cards.size() == 1) return {(*next)++, cards[0].id, Axis::kAcross, .5, {}};
  double minx = 1e100, maxx = -1e100, miny = 1e100, maxy = -1e100;
  for (const auto& c : cards) {
    const auto b = c.bounds;
    minx = std::min(minx, b.x + b.width / 2);
    maxx = std::max(maxx, b.x + b.width / 2);
    miny = std::min(miny, b.y + b.height / 2);
    maxy = std::max(maxy, b.y + b.height / 2);
  }
  const bool across = (maxx - minx) / std::max(1.0, r.width) >=
                      (maxy - miny) / std::max(1.0, r.height);
  std::sort(cards.begin(), cards.end(), [&](const Card& a, const Card& b) {
    const auto ca = across ? a.bounds.x + a.bounds.width / 2
                           : a.bounds.y + a.bounds.height / 2;
    const auto cb = across ? b.bounds.x + b.bounds.width / 2
                           : b.bounds.y + b.bounds.height / 2;
    return ca != cb ? ca < cb : a.id < b.id;
  });
  double total = 0;
  for (const auto& c : cards) total += Weight(c);
  double sum = 0, best = 1e100;
  std::size_t cut = 1;
  for (std::size_t i = 1; i < cards.size(); ++i) {
    sum += Weight(cards[i - 1]);
    const double cost = std::abs(sum / total - .5);
    if (cost < best) {
      best = cost;
      cut = i;
    }
  }
  double first_weight = 0;
  for (std::size_t i = 0; i < cut; ++i) first_weight += Weight(cards[i]);
  const double ratio = first_weight / total;
  Bounds a = r, b = r;
  if (across) {
    a.width *= ratio;
    b.x += a.width;
    b.width -= a.width;
  } else {
    a.height *= ratio;
    b.y += a.height;
    b.height -= a.height;
  }
  Tile t{(*next)++, 0, across ? Axis::kAcross : Axis::kDown, ratio, {}};
  t.children.push_back(
      SplitGroups({cards.begin(), cards.begin() + cut}, a, next));
  t.children.push_back(
      SplitGroups({cards.begin() + cut, cards.end()}, b, next));
  return t;
}
Tile Join(std::vector<Tile> nodes, std::vector<double> weights, Axis axis,
          Id* next) {
  if (nodes.size() == 1) return nodes.front();
  const std::size_t cut = nodes.size() / 2;
  double total = std::accumulate(weights.begin(), weights.end(), 0.0);
  double first = std::accumulate(weights.begin(), weights.begin() + cut, 0.0);
  Tile t{(*next)++, 0, axis, first / total, {}};
  t.children.push_back(Join({nodes.begin(), nodes.begin() + cut},
                            {weights.begin(), weights.begin() + cut}, axis,
                            next));
  t.children.push_back(Join({nodes.begin() + cut, nodes.end()},
                            {weights.begin() + cut, weights.end()}, axis,
                            next));
  return t;
}
// Preserve the Map's separating gutters before considering area entitlement.
// The split topology depends only on spatial separation. Size weights set the
// ratios after this choice, so a large page cannot move a neighbor to a new
// row.
Tile SpatialGroups(std::vector<Card> cards, Bounds viewport, Id* next,
                   bool area, std::optional<Axis> root_axis = {}) {
  if (cards.size() == 1)
    return {(*next)++, cards.front().id, Axis::kAcross, .5, {}};
  double best = -1;
  double spatial_ratio = .5;
  Axis axis = Axis::kAcross;
  std::size_t cut = 0;
  std::vector<Card> ordered;
  for (auto candidate : {Axis::kAcross, Axis::kDown}) {
    if (root_axis && candidate != *root_axis) continue;
    auto sorted = cards;
    const bool across = candidate == Axis::kAcross;
    auto begin = [across](const Card& c) {
      return across ? c.bounds.x : c.bounds.y;
    };
    auto end = [across](const Card& c) {
      return across ? c.bounds.right() : c.bounds.bottom();
    };
    std::sort(sorted.begin(), sorted.end(), [&](const auto& a, const auto& b) {
      return begin(a) != begin(b) ? begin(a) < begin(b) : a.id < b.id;
    });
    double low = begin(sorted.front()), high = end(sorted.front());
    for (const auto& c : sorted) high = std::max(high, end(c));
    double last = end(sorted.front());
    for (std::size_t i = 1; i < sorted.size(); ++i) {
      const double gap = begin(sorted[i]) - last;
      if (gap >= -1e-6) {
        const double balance =
            static_cast<double>(std::min(i, sorted.size() - i)) / sorted.size();
        const double score =
            (std::max(0.0, gap) / std::max(1.0, high - low) + .01) * balance;
        if (score > best) {
          best = score;
          axis = candidate;
          cut = i;
          ordered = sorted;
          spatial_ratio = (last + gap / 2 - low) / (high - low);
        }
      }
      last = std::max(last, end(sorted[i]));
    }
  }
  // Non-slicing arrangements still use the bounded candidate family below.
  if (!cut) return SplitGroups(cards, viewport, next);
  std::vector<Card> first(ordered.begin(), ordered.begin() + cut),
      second(ordered.begin() + cut, ordered.end());
  double a = 0, total = 0;
  for (const auto& c : first) a += Weight(c);
  for (const auto& c : ordered) total += Weight(c);
  Tile result{(*next)++, 0, axis, area ? a / total : spatial_ratio, {}};
  result.children.push_back(SpatialGroups(first, viewport, next, area));
  result.children.push_back(SpatialGroups(second, viewport, next, area));
  return result;
}
using Rank = std::tuple<int, int, double>;
Rank Score(const TileGeometry& g, const std::vector<Card>& cards) {
  if (!g.feasible) return {std::numeric_limits<int>::max(), 0, 0};
  double total = 0, area = 0;
  for (auto& c : cards) total += Weight(c);
  for (auto& p : g.panes) area += p.bounds.width * p.bounds.height;
  double score = 0;
  std::vector<const Card*> sources;
  for (const auto& p : g.panes) {
    auto c = std::find_if(cards.begin(), cards.end(),
                          [&](auto& x) { return x.id == p.card; });
    if (c == cards.end() || p.bounds.height <= 0)
      return {std::numeric_limits<int>::max(), 0, 0};
    sources.push_back(&*c);
    score += std::abs(std::log((p.bounds.width / p.bounds.height) /
                               (c->bounds.width / c->bounds.height)));
    score += 4 * std::abs(p.bounds.width * p.bounds.height / area -
                          Weight(*c) / total);
  }
  int inversions = 0, lost_separations = 0;
  auto relation = [&](double old_end, double old_start, double new_end,
                      double new_start, double new_center, double other_center,
                      bool adjacent) {
    if (old_end > old_start + 1e-6) return;
    if (new_center > other_center + 1e-6) ++inversions;
    // A diagonal pair has two possible directions. Preserving both as hard
    // boundaries manufactures empty columns/rows. Keep its relative center
    // order, but reserve separation priority for neighbors with overlapping
    // spans on the perpendicular axis.
    if (adjacent && new_end > new_start + 1e-6) ++lost_separations;
  };
  for (std::size_t i = 0; i < g.panes.size(); ++i)
    for (std::size_t j = i + 1; j < g.panes.size(); ++j) {
      const auto* a = sources[i];
      const auto* b = sources[j];
      const auto x = g.panes[i].bounds, y = g.panes[j].bounds;
      const bool overlap_y = a->bounds.y < b->bounds.bottom() - 1e-6 &&
                             b->bounds.y < a->bounds.bottom() - 1e-6;
      const bool overlap_x = a->bounds.x < b->bounds.right() - 1e-6 &&
                             b->bounds.x < a->bounds.right() - 1e-6;
      relation(a->bounds.right(), b->bounds.x, x.right(), y.x,
               x.x + x.width / 2, y.x + y.width / 2, overlap_y);
      relation(b->bounds.right(), a->bounds.x, y.right(), x.x,
               y.x + y.width / 2, x.x + x.width / 2, overlap_y);
      relation(a->bounds.bottom(), b->bounds.y, x.bottom(), y.y,
               x.y + x.height / 2, y.y + y.height / 2, overlap_x);
      relation(b->bounds.bottom(), a->bounds.y, y.bottom(), x.y,
               y.y + y.height / 2, x.y + x.height / 2, overlap_x);
    }
  // Lexicographic priority: spatial reversals, lost directions, then sizing.
  // There is deliberately no numeric weight that lets size buy a reversal.
  return {inversions, lost_separations, score};
}
}  // namespace
std::optional<Tile> BuildTiles(const std::vector<Card>& cards, Bounds viewport,
                               const Policy& p, Id* next) {
  if (cards.empty() || viewport.width <= 0 || viewport.height <= 0)
    return std::nullopt;
  for (const auto& c : cards)
    if (!std::isfinite(Weight(c)) || Weight(c) <= 0) return std::nullopt;
  // Candidates compete on the Multitask geometry they will occupy, gutters
  // included, so a tree that only fits without gutters never wins.
  const auto spacing = MultitaskSpacing(p);
  Id ids = *next;
  auto best = SpatialGroups(cards, viewport, &ids, false);
  auto score = Score(PlaceTree(best, viewport, p, 1, spacing), cards);
  Id best_next = ids;
  ids = *next;
  auto area_tree = SpatialGroups(cards, viewport, &ids, true);
  const auto area_score = Score(PlaceTree(area_tree, viewport, p, 1, spacing), cards);
  if (area_score < score) {
    best = std::move(area_tree);
    score = area_score;
    best_next = ids;
  }
  // A large empty gutter is not evidence that its column should span the
  // viewport. Consider both outer split directions before comparing size fit.
  for (auto axis : {Axis::kAcross, Axis::kDown}) {
    for (bool area : {false, true}) {
      ids = *next;
      auto candidate = SpatialGroups(cards, viewport, &ids, area, axis);
      const auto cost = Score(PlaceTree(candidate, viewport, p, 1, spacing), cards);
      if (cost < score) {
        score = cost;
        best = std::move(candidate);
        best_next = ids;
      }
    }
  }
  ids = *next;
  auto recursive = SplitGroups(cards, viewport, &ids);
  const auto recursive_score = Score(PlaceTree(recursive, viewport, p, 1, spacing), cards);
  if (recursive_score < score) {
    best = std::move(recursive);
    score = recursive_score;
    best_next = ids;
  }
  auto ordered = cards;
  std::sort(ordered.begin(), ordered.end(), [](auto& a, auto& b) {
    if (a.bounds.y != b.bounds.y) return a.bounds.y < b.bounds.y;
    return a.bounds.x != b.bounds.x ? a.bounds.x < b.bounds.x : a.id < b.id;
  });
  for (std::size_t rows = 1; rows <= cards.size(); ++rows) {
    ids = *next;
    std::vector<Tile> row_nodes;
    std::vector<double> row_weights;
    for (std::size_t row = 0; row < rows; ++row) {
      const auto begin = row * ordered.size() / rows,
                 end = (row + 1) * ordered.size() / rows;
      std::vector<Tile> cells;
      std::vector<double> weights;
      for (std::size_t i = begin; i < end; ++i) {
        cells.push_back({ids++, ordered[i].id, Axis::kAcross, .5, {}});
        weights.push_back(Weight(ordered[i]));
      }
      row_nodes.push_back(Join(cells, weights, Axis::kAcross, &ids));
      row_weights.push_back(
          std::accumulate(weights.begin(), weights.end(), 0.0));
    }
    auto candidate = Join(row_nodes, row_weights, Axis::kDown, &ids);
    const auto cost = Score(PlaceTree(candidate, viewport, p, 1, spacing), cards);
    if (cost < score) {
      score = cost;
      best = std::move(candidate);
      best_next = ids;
    }
  }
  if (std::get<0>(score) == std::numeric_limits<int>::max())
    return std::nullopt;
  *next = best_next;
  return best;
}
}  // namespace holodesk::canvas
