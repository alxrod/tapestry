// SPDX-License-Identifier: MIT
// The glasses' screen fading to black at its left and right edges, over everything on it, so the
// picture dissolves into the dark instead of stopping at a hard line. Black is see-through on the
// glasses. The top and bottom stay sharp, except that the fade rounds the clear middle's corners.
#pragma once

#include <algorithm>
#include <cmath>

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

}  // namespace omarchy::canvas::xreal
