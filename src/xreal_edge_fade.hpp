// SPDX-License-Identifier: MIT
// The glasses' screen fading to black at its left and right edges, over everything on it, so the
// picture dissolves into the dark instead of stopping at a hard line. Black is see-through on the
// glasses. The top and bottom stay sharp, except that the fade rounds the clear middle's corners.
// Also the safe area: where UI keeps clear of the fade, which the Map and the shell plugins use.
#pragma once

#include "json_escape.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <utility>
#include <vector>

namespace omarchy::canvas::xreal {

// How wide the fade is at each side, as a share of the screen's height: wide enough that the
// picture darkens gently all the way to black at the edge.
inline constexpr double kEdgeFade = 0.15;
// How round the clear middle's corners are, as a share of the screen's height: as large as the
// fade's width, or the bend is lost in it; the fade follows them a way along the top and bottom.
inline constexpr double kEdgeFadeCorner = 0.15;

// How much black covers a pixel `d` pixels in from an edge (its center), with the fade `band`
// pixels wide: none past the band, all of it at the edge, easing in at both ends so neither where
// the fade starts nor where it ends shows as a line.
inline double edgeFadeBlack(double d, double band) noexcept {
  if (!(band > 0.0)) return 0.0;
  const double t = std::clamp(1.0 - d / band, 0.0, 1.0);
  return t * t * (3.0 - 2.0 * t);
}

// The same at a pixel `x` in from a side edge and `y` down a screen `h` tall (its center), with the
// clear middle's corners rounded by `r`: down the middle of the side, as edgeFadeBlack; near the
// top and bottom, the fade curves in around the corner and reaches `r` along the top and bottom.
inline double edgeFadeBlackAt(double x, double y, double h, double band, double r) noexcept {
  if (!(band > 0.0)) return 0.0;
  r = std::clamp(r, 0.0, h / 2.0);
  // How far (x, y) is outside the clear middle: the screen from `band` in, its corners round.
  const double dx = band + r - x;
  const double dy = std::max(r - y, y - (h - r));
  const double outside = std::hypot(std::max(dx, 0.0), std::max(dy, 0.0)) + std::min(std::max(dx, dy), 0.0) - r;
  return edgeFadeBlack(band - outside, band);
}

// The fade's width in whole pixels for a screen `height` pixels tall: 0 when off.
inline int edgeFadePixels(double share, double height) noexcept {
  if (!(share > 0.0) || !(height > 0.0)) return 0;
  return static_cast<int>(std::lround(std::clamp(share, 0.0, 0.5) * height));
}

// The fade on a screen `w` x `h` pixels, in pixels: how wide it is at each side, and how round
// the clear middle's corners are. Both 0 when there is none: off, or a screen too narrow for it.
struct EdgeFadeShape {
  int band = 0;
  int corner = 0;
};

inline EdgeFadeShape edgeFadeShape(double share, double corner_share, double w, double h) noexcept {
  const int band = edgeFadePixels(share, h);
  if (band <= 0) return {};
  const int corner = std::min(edgeFadePixels(corner_share, h), static_cast<int>(std::lround(h)) / 2);
  if (2.0 * (band + corner) > w) return {};
  return {band, corner};
}

// How far past the fade's end UI keeps, in logical px, so nothing sits right on its soft edge.
inline constexpr double kSafeMargin = 16.0;

// The safe area: insets from each edge, in logical px, that leave a rectangle the fade doesn't
// touch at all. `left` and `right` are the fade's width and the margin. The fade's rounded
// corners also reach in along the top and bottom, so a rectangle that wide must stop `top` short
// of the top and `bottom` short of the bottom; but only near the sides: `reach` in from either
// side, the top and bottom are clear all the way. So UI at a side, or in a corner, takes the
// insets; UI centered on the top or bottom edge, more than `reach` from both sides, needs none.
// All 0 where there is no fade (every screen but the glasses).
struct SafeInsets {
  double left = 0, top = 0, right = 0, bottom = 0, reach = 0;
  bool operator==(const SafeInsets&) const = default;
};

inline SafeInsets safeInsets(EdgeFadeShape fade, double scale, double margin = kSafeMargin) noexcept {
  if (fade.band <= 0 || !(scale > 0.0)) return {};
  const double m = std::max(0.0, margin) * scale;  // pixels
  const double r = fade.corner;
  // At the side inset, the corner's curve is still `r - m` from where it straightens out: the
  // rectangle's corner must sit below it.
  const double into_curve = r - m;
  const double top = into_curve > 0.0 ? r - std::sqrt(r * r - into_curve * into_curve) : 0.0;
  const double side = std::ceil((fade.band + m) / scale);
  const double edge = std::ceil(top / scale);
  return {side, edge, side, edge, std::ceil((fade.band + r) / scale)};
}

// The safe area of each screen, by connector name, as the shell plugins read it:
// {"DP-3":{"left":146,"top":68,"right":146,"bottom":68,"reach":260}}, logical px.
inline std::string safeAreasJson(const std::vector<std::pair<std::string, SafeInsets>>& screens) {
  std::string out = "{";
  for (const auto& [name, in] : screens) {
    if (out.size() > 1) out += ',';
    out += std::format(R"("{}":{{"left":{},"top":{},"right":{},"bottom":{},"reach":{}}})", jsonEscape(name), in.left,
                       in.top, in.right, in.bottom, in.reach);
  }
  return out + "}";
}

}  // namespace omarchy::canvas::xreal
