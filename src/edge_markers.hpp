// SPDX-License-Identifier: MIT
// The markers along the Map's left and right edges for windows whose cards are wholly off screen:
// where each sits, and which window a press on one frames. Portable (no Hyprland); session.cpp
// keeps the frame's, render_chrome draws them, input takes their presses.
#pragma once

#include "canvas_core/layout_types.h"
#include "canvas_core/motion_plan.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

namespace omarchy::canvas::edge_markers {

// A pill on the edge: an outward chevron and the app's icon. Logical px.
inline constexpr double kWidth = 48, kHeight = 32;
inline constexpr double kInset = 8;    // from the Map's edge
inline constexpr double kSpacing = 6;  // between two pills on one edge
// Past this many on one edge, the farthest windows share one "+N" pill at its bottom.
inline constexpr std::size_t kMaxPerSide = 5;

struct Marker {
  bool left = false;
  holodesk::canvas::Bounds box;     // monitor-local logical px
  holodesk::canvas::Id window = 0;  // the card's top window; on "+N", the nearest it stands for
  std::size_t more = 0;             // "+N": how many windows; 0 on an app's own marker
  // A window group's card has no app: the plugin sets its title's first letter here
  // (groupMarkerLetter), which the marker shows instead of an icon.
  std::string label;
};

// `samples` are a Map frame's (CanvasEngine::Present: one per card, its top window, in screen
// DIPs with the camera applied, off-screen cards included); `view` is the Map's viewport. Each
// wholly off-screen card's marker sits at the card's vertical centre on its side; markers on one
// edge spread apart and stay inside the view. A card wholly off to a side gets its marker at its
// height clamped into the view. Callers use this only for Map frames.
// `clear` is the part of the view that UI may use: on the glasses, the view inside the safe area
// (clear of the edge fade), so the markers sit along its sides instead of the screen's. What
// counts as off screen is still the view. Empty (the default), the whole view.
inline std::vector<Marker> place(const std::vector<holodesk::canvas::MotionSample>& samples,
                                 holodesk::canvas::Bounds view, holodesk::canvas::Bounds clear = {}) {
  const auto area = clear.width >= kWidth && clear.height >= kHeight ? clear : view;
  struct Off {
    double distance, y;
    holodesk::canvas::Id window;
  };
  std::vector<Off> off[2];  // left, right
  for (const auto& s : samples) {
    if (s.role != holodesk::canvas::MotionRole::kPane || !s.window) continue;
    const double y = s.bounds.y + s.bounds.height / 2;
    if (s.bounds.right() <= view.x) off[0].push_back({view.x - s.bounds.right(), y, s.window});
    else if (s.bounds.x >= view.right()) off[1].push_back({s.bounds.x - view.right(), y, s.window});
  }
  std::vector<Marker> out;
  for (int side_index = 0; side_index < 2; ++side_index) {
    auto& side_off = off[side_index];
    if (side_off.empty()) continue;
    std::sort(side_off.begin(), side_off.end(),
              [](const Off& a, const Off& b) { return a.distance < b.distance; });
    const bool left = side_index == 0;
    const double x = left ? area.x + kInset : area.right() - kInset - kWidth;
    std::vector<Marker> side;
    const std::size_t shown = std::min(side_off.size(), kMaxPerSide);
    for (std::size_t i = 0; i < shown; ++i)
      side.push_back({left, {x, side_off[i].y - kHeight / 2, kWidth, kHeight}, side_off[i].window, 0, {}});
    std::stable_sort(side.begin(), side.end(),
                     [](const Marker& a, const Marker& b) { return a.box.y < b.box.y; });
    if (side_off.size() > shown)
      side.push_back({left, {x, area.bottom() - kHeight, kWidth, kHeight},
                      side_off[shown].window, side_off.size() - shown, {}});
    // Spread: top down, each at least kSpacing below the last and inside the view; then bottom
    // up, so the last fits too.
    for (std::size_t i = 0; i < side.size(); ++i)
      side[i].box.y = std::max(side[i].box.y, i ? side[i - 1].box.bottom() + kSpacing : area.y);
    for (std::size_t i = side.size(); i-- > 0;)
      side[i].box.y = std::min(side[i].box.y, i + 1 < side.size()
                                                  ? side[i + 1].box.y - kSpacing - kHeight
                                                  : area.bottom() - kHeight);
    out.insert(out.end(), side.begin(), side.end());
  }
  return out;
}

// The part of `view` (screen-local) left on a `w` x `h` screen inset by `left`, `top`, `right`
// and `bottom`: where place() puts the markers when the screen has a safe area. Empty when the
// insets leave nothing of the view.
inline holodesk::canvas::Bounds insideInsets(holodesk::canvas::Bounds view, double w, double h, double left,
                                             double top, double right, double bottom) {
  const double x0 = std::max(view.x, left), y0 = std::max(view.y, top);
  const double x1 = std::min(view.right(), w - right), y1 = std::min(view.bottom(), h - bottom);
  if (x1 <= x0 || y1 <= y0) return {};
  return {x0, y0, x1 - x0, y1 - y0};
}

// The window a press at `p` frames; 0 off every marker.
inline holodesk::canvas::Id at(const std::vector<Marker>& markers, holodesk::canvas::Point p) {
  for (const auto& m : markers)
    if (m.box.contains(p)) return m.window;
  return 0;
}

}  // namespace omarchy::canvas::edge_markers
