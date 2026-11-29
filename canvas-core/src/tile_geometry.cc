#include <functional>

#include "canvas_core/layout_types.h"

namespace holodesk::canvas {
Minimum TreeMinimum(const Tile& t, const Policy& p, double gutter) {
  if (t.leaf()) return {p.min_width, p.min_height};
  if (t.children.size() != 2) return {1e100, 1e100};
  auto a = TreeMinimum(t.children[0], p, gutter),
       b = TreeMinimum(t.children[1], p, gutter);
  return t.axis == Axis::kAcross
             ? Minimum{a.width + gutter + b.width, std::max(a.height, b.height)}
             : Minimum{std::max(a.width, b.width), a.height + gutter + b.height};
}
Bounds InsetBounds(Bounds b, TileSpacing spacing) {
  const double inset = std::max(0.0, spacing.inset);
  const double bottom_reserve = std::max(0.0, spacing.bottom_reserve);
  return {b.x + inset, b.y + inset, std::max(0.0, b.width - 2 * inset),
          std::max(0.0, b.height - 2 * inset - bottom_reserve)};
}
Bounds DividerHit(Axis axis, Bounds band, double outset) {
  return axis == Axis::kAcross
             ? Bounds{band.x - outset, band.y, band.width + 2 * outset,
                      band.height}
             : Bounds{band.x, band.y - outset, band.width,
                      band.height + 2 * outset};
}
TileGeometry PlaceTree(const Tile& tree, Bounds viewport, const Policy& policy,
                       double scale, TileSpacing spacing) {
  TileGeometry out;
  scale = std::max(.1, scale);
  const double gutter = std::max(0.0, spacing.gutter);
  // Absorbs the floating-point noise of products such as 180 * 1.1.
  constexpr double kPixelEpsilon = 1e-9;
  std::function<void(const Tile&, Bounds)> place = [&](const Tile& t,
                                                       Bounds r) {
    const auto m = TreeMinimum(t, policy, gutter);
    if (r.width + 1e-6 < m.width || r.height + 1e-6 < m.height)
      out.feasible = false;
    if (t.leaf()) {
      out.panes.push_back({t.card, r});
      return;
    }
    if (t.children.size() != 2) {
      out.feasible = false;
      return;
    }
    auto a = TreeMinimum(t.children[0], policy, gutter),
         b = TreeMinimum(t.children[1], policy, gutter);
    const bool across = t.axis == Axis::kAcross;
    const double extent = across ? r.width : r.height,
                 origin = across ? r.x : r.y;
    // The ratio shares the pane extents; the gutter is not a pane.
    const double length = std::max(0.0, extent - gutter),
                 lo = across ? a.width : a.height,
                 trailing = across ? b.width : b.height,
                 hi = length - trailing;
    // The gutter as it lands on the device grid: the nearest whole pixel.
    double gap = gutter > 0 ? std::round(gutter * scale) / scale : 0;
    double split = length * t.ratio;
    if (lo <= hi) split = std::clamp(split, lo, hi);
    split = std::clamp(std::round((origin + split) * scale) / scale - origin,
                       0.0, length);
    // One rounded boundary, one exact remainder: no independent pane rounding.
    // The trailing child starts a gutter after the boundary, so the gutter as
    // it rounds bounds the boundary too: the nearest whole pixel, or the exact
    // gutter rounded down when rounding up would break a minimum.
    if (lo <= hi) {
      const auto limits = [&](double gutter_on_grid) {
        return std::pair{
            std::ceil((origin + lo) * scale - kPixelEpsilon) / scale - origin,
            std::floor((origin + extent - trailing - gutter_on_grid) * scale +
                       kPixelEpsilon) / scale - origin};
      };
      auto range = limits(gap);
      if (range.first > range.second && gutter > 0) {
        const double fewer = std::floor(gutter * scale + kPixelEpsilon) / scale;
        if (fewer < gap) {
          const auto retry = limits(fewer);
          if (retry.first <= retry.second) {
            range = retry;
            gap = fewer;
          }
        }
      }
      if (range.first <= range.second)
        split = std::clamp(split, range.first, range.second);
      else {
        out.feasible = false;
        split = std::clamp(split, lo, hi);
      }
    }
    // A host smaller than the spacing leaves the gutter what remains.
    const double skip = std::min(gap, extent - split);
    auto first = r, second = r;
    Bounds band;
    if (across) {
      first.width = split;
      second.x += split + skip;
      second.width -= split + skip;
      band = {first.right(), r.y, skip, r.height};
    } else {
      first.height = split;
      second.y += split + skip;
      second.height -= split + skip;
      band = {r.x, first.bottom(), r.width, skip};
    }
    const Bounds line = across ? Bounds{band.x + skip / 2, r.y, 0, r.height}
                               : Bounds{r.x, band.y + skip / 2, r.width, 0};
    out.dividers.push_back(
        {t.id, t.axis, line,
         DividerHit(t.axis, band, gutter > 0 ? policy.divider_hit_outset : 5),
         band});
    place(t.children[0], first);
    place(t.children[1], second);
  };
  place(tree, InsetBounds(viewport, spacing));
  return out;
}
Tile* FindTile(Tile& t, Id id) {
  if (t.id == id) return &t;
  for (auto& child : t.children)
    if (auto* found = FindTile(child, id)) return found;
  return nullptr;
}
const Tile* FindTile(const Tile& t, Id id) {
  if (t.id == id) return &t;
  for (const auto& child : t.children)
    if (auto* found = FindTile(child, id)) return found;
  return nullptr;
}
Tile* FindLeaf(Tile& t, Id card) {
  if (t.leaf() && t.card == card) return &t;
  for (auto& c : t.children)
    if (auto* f = FindLeaf(c, card)) return f;
  return nullptr;
}
const Tile* FindLeaf(const Tile& t, Id card) {
  if (t.leaf() && t.card == card) return &t;
  for (const auto& child : t.children)
    if (const auto* found = FindLeaf(child, card)) return found;
  return nullptr;
}
std::optional<Tile> RemoveLeaf(Tile t, Id card) {
  if (t.leaf()) return t.card == card ? std::nullopt : std::optional<Tile>(t);
  std::vector<Tile> children;
  for (auto& c : t.children)
    if (auto keep = RemoveLeaf(c, card)) children.push_back(*keep);
  if (children.empty()) return std::nullopt;
  if (children.size() == 1) return children[0];
  t.children = std::move(children);
  return t;
}
std::optional<Bounds> SplitBounds(const Tile& root, Id node, Bounds viewport,
                                  const Policy& p, TileSpacing spacing) {
  std::optional<Bounds> parent;
  std::function<void(const Tile&, Bounds)> locate = [&](const Tile& t,
                                                        Bounds r) {
    if (t.id == node) {
      parent = r;
      return;
    }
    if (t.leaf() || t.children.size() != 2) return;
    // Place this split alone, without an inset, to find its children.
    auto geometry = PlaceTree(t, r, p, 1, {spacing.gutter, 0});
    auto divider =
        std::find_if(geometry.dividers.begin(), geometry.dividers.end(),
                     [&](auto& d) { return d.node == t.id; });
    if (divider == geometry.dividers.end()) return;
    auto a = r, b = r;
    if (t.axis == Axis::kAcross) {
      a.width = divider->gutter.x - r.x;
      b.x = divider->gutter.right();
      b.width = r.right() - b.x;
    } else {
      a.height = divider->gutter.y - r.y;
      b.y = divider->gutter.bottom();
      b.height = r.bottom() - b.y;
    }
    locate(t.children[0], a);
    locate(t.children[1], b);
  };
  locate(root, InsetBounds(viewport, spacing));
  return parent;
}
std::optional<SplitMeasure> MeasureSplit(const Tile& root, Id node,
                                         Bounds viewport, const Policy& p) {
  const auto spacing = MultitaskSpacing(p);
  const auto* t = FindTile(root, node);
  const auto parent = SplitBounds(root, node, viewport, p, spacing);
  if (!t || t->leaf() || t->children.size() != 2 || !parent) return {};
  const auto geometry = PlaceTree(*t, *parent, p, 1, {spacing.gutter, 0});
  const auto divider =
      std::find_if(geometry.dividers.begin(), geometry.dividers.end(),
                   [&](const auto& d) { return d.node == node; });
  if (divider == geometry.dividers.end()) return {};
  const auto a = TreeMinimum(t->children[0], p, spacing.gutter),
             b = TreeMinimum(t->children[1], p, spacing.gutter);
  SplitMeasure out;
  out.axis = t->axis;
  const bool across = t->axis == Axis::kAcross;
  out.origin = across ? parent->x : parent->y;
  out.gutter = spacing.gutter;
  out.length = (across ? parent->width : parent->height) - spacing.gutter;
  out.lo = across ? a.width : a.height;
  out.hi = out.length - (across ? b.width : b.height);
  out.leading = across ? divider->gutter.x - parent->x
                       : divider->gutter.y - parent->y;
  if (out.length <= 0 || out.lo > out.hi) return {};
  return out;
}
std::vector<DividerDetent> SplitDetents(const SplitMeasure& split,
                                        double held) {
  std::vector<DividerDetent> out;
  for (const double fraction : {1.0 / 3, 1.0 / 2, 2.0 / 3}) {
    const double extent = fraction * split.length;
    if (extent < split.lo - 1e-6 || extent > split.hi + 1e-6) continue;
    // Where PlaceTree puts the gutter for this extent: its edge on a whole
    // pixel, and its center half the placed gutter further.
    const double edge = std::clamp(std::round(split.origin + extent) - split.origin,
                                   split.lo, split.hi);
    out.push_back({fraction, split.origin + edge + std::round(split.gutter) / 2,
                   fraction == held});
  }
  return out;
}
double SnapDivider(const SplitMeasure& split, double extent, double& held,
                   const Policy& p) {
  const auto detents = SplitDetents(split);
  const auto distance = [&](const DividerDetent& d) {
    return std::abs(extent - d.fraction * split.length);
  };
  const auto kept =
      std::find_if(detents.begin(), detents.end(),
                   [&](const auto& d) { return d.fraction == held; });
  if (kept == detents.end() || distance(*kept) > p.divider_snap_distance) {
    held = 0;
    double best = p.divider_snap_distance;
    for (const auto& d : detents)
      if (distance(d) <= best) {
        best = distance(d);
        held = d.fraction;
      }
  }
  return held ? held * split.length : std::clamp(extent, split.lo, split.hi);
}
double SettleDivider(const SplitMeasure& split, double extent,
                     const Policy& p) {
  const double grid = std::max(1.0, p.divider_release_grid);
  return std::clamp(std::round(extent / grid) * grid, split.lo, split.hi);
}
}  // namespace holodesk::canvas
