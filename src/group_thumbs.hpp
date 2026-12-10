// SPDX-License-Identifier: MIT
// Window groups: where a group card's member thumbnails go inside the card's body.
//
// A group's own Map is a wide band (x unbounded, y within the band height), but its card's body is
// a far less wide rectangle. So the members, sorted left to right, are cut into k contiguous runs
// of similar total width and the runs are stacked top to bottom as strips: the group's own
// left-to-right order stays recognisable, and a wide band wraps into the body the way text wraps
// into a column. k is the strip count whose stack lets one uniform scale be largest, i.e. the
// arrangement that fills the body best. Every thumbnail keeps its card's aspect ratio and shares
// that one scale, so relative sizes in the group's Map survive; the whole block is centred.
#pragma once

#include "canvas_core/layout_types.h"

#include <algorithm>
#include <cstddef>
#include <numeric>
#include <vector>

namespace omarchy::canvas {

// One rect per input card, in input order, inside `rect`, `gap` apart, never overlapping.
inline std::vector<holodesk::canvas::Bounds> layoutGroupThumbnails(
    const std::vector<holodesk::canvas::Bounds>& inner, holodesk::canvas::Bounds rect, double gap) {
  using holodesk::canvas::Bounds;
  const std::size_t n = inner.size();
  std::vector<Bounds> out(n, Bounds{rect.x + rect.width / 2, rect.y + rect.height / 2, 0, 0});
  if (n == 0 || rect.width <= 0 || rect.height <= 0) return out;
  // Never let gaps eat the rectangle: (n - 1) gaps stay under half of either side.
  gap = std::max(0.0, std::min({gap, rect.width / (2.0 * n), rect.height / (2.0 * n)}));

  std::vector<std::size_t> order(n);
  std::iota(order.begin(), order.end(), std::size_t{0});
  std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
    return inner[a].x + inner[a].width / 2 < inner[b].x + inner[b].width / 2;
  });
  auto w = [&](std::size_t i) { return std::max(inner[i].width, 1.0); };
  auto h = [&](std::size_t i) { return std::max(inner[i].height, 1.0); };
  const double total = std::accumulate(order.begin(), order.end(), 0.0,
                                       [&](double s, std::size_t i) { return s + w(i); });

  struct Strip { std::vector<std::size_t> cards; double width = 0, height = 0; };
  struct Plan { std::vector<Strip> strips; double scale = 0; };
  auto plan = [&](std::size_t k) {
    Plan p;
    std::size_t next = 0;
    double done = 0;
    for (std::size_t j = 0; j < k; ++j) {
      Strip s;
      const double target = total * double(j + 1) / double(k);
      const std::size_t keep = k - 1 - j;  // cards the later strips still need
      while (next < n && n - next > keep &&
             (s.cards.empty() || j + 1 == k || done + w(order[next]) / 2 <= target)) {
        const std::size_t i = order[next++];
        s.cards.push_back(i);
        s.width += w(i);
        s.height = std::max(s.height, h(i));
        done += w(i);
      }
      p.strips.push_back(std::move(s));
    }
    double heights = 0;
    p.scale = 1e300;
    for (const Strip& s : p.strips) {
      heights += s.height;
      p.scale = std::min(p.scale, (rect.width - gap * double(s.cards.size() - 1)) / s.width);
    }
    p.scale = std::min(p.scale, (rect.height - gap * double(k - 1)) / heights);
    return p;
  };

  Plan best = plan(1);
  for (std::size_t k = 2; k <= n; ++k) {
    Plan p = plan(k);
    if (p.scale > best.scale * (1 + 1e-9)) best = std::move(p);  // a tie keeps fewer strips
  }

  double stack = gap * double(best.strips.size() - 1);
  for (const Strip& s : best.strips) stack += s.height * best.scale;
  double y = rect.y + (rect.height - stack) / 2;
  for (const Strip& s : best.strips) {
    const double sh = s.height * best.scale;
    double x = rect.x + (rect.width - (s.width * best.scale + gap * double(s.cards.size() - 1))) / 2;
    for (std::size_t i : s.cards) {
      out[i] = Bounds{x, y + (sh - h(i) * best.scale) / 2, w(i) * best.scale, h(i) * best.scale};
      x += out[i].width + gap;
    }
    y += sh + gap;
  }
  return out;
}

}  // namespace omarchy::canvas
