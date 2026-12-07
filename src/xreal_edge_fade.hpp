// SPDX-License-Identifier: MIT
// The glasses' screen fading to black at its left and right edges, over everything on it, so the
// picture dissolves into the dark instead of stopping at a hard line. Black is see-through on the
// glasses. The top and bottom stay sharp, except that the fade rounds the clear middle's corners.
// It is wide on an ultrawide screen and slight on a standard one. Also the safe area: where UI
// keeps clear of the fade, which the Map and the shell plugins use. Both come from edgeFadeShape,
// so what is drawn and what UI avoids can't disagree.
#pragma once

#include "json_escape.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <utility>
#include <vector>

namespace omarchy::canvas::xreal {

// How wide the fade is at each side on an ultrawide screen (32:9 or wider), as a share of the
// screen's height: wide enough that the picture darkens gently all the way to black at the edge.
// Narrower screens get less of it (edgeFadeAspectScale).
inline constexpr double kEdgeFade = 0.15;
// How round the clear middle's corners are on an ultrawide screen, as a share of the screen's
// height: as large as the fade's width, or the bend is lost in it; the fade follows them a way
// along the top and bottom. Scaled with the fade.
inline constexpr double kEdgeFadeCorner = 0.15;

// The fade scales with the screen's shape, not its size in pixels: an ultrawide picture spreads
// its sides out to where the glasses show them worst, so they fade the most; a standard one
// (16:9 or 16:10) sits in the middle of the view, so it keeps nearly all of its width, with just
// enough fade to soften its edge. At 16:9 and narrower, kEdgeFadeStandard of the ultrawide fade;
// from there it grows in step with the aspect ratio, to all of it at 32:9 and wider. The aspect
// ratio, not the logical width, so a scale change (125% or 100%) doesn't change the fade.
inline constexpr double kStandardAspect = 16.0 / 9.0;
inline constexpr double kUltrawideAspect = 32.0 / 9.0;
inline constexpr double kEdgeFadeStandard = 0.2;

// The share of the ultrawide fade a `w` x `h` screen gets: kEdgeFadeStandard to 1.
inline double edgeFadeAspectScale(double w, double h) noexcept {
  if (!(w > 0.0) || !(h > 0.0)) return 0.0;
  const double t = std::clamp((w / h - kStandardAspect) / (kUltrawideAspect - kStandardAspect), 0.0, 1.0);
  return kEdgeFadeStandard + (1.0 - kEdgeFadeStandard) * t;
}

// How much black covers a pixel `d` pixels in from an edge (its center), with the fade `band`
// pixels wide: none past the band, all of it at the edge, easing in at both ends so neither where
// the fade starts nor where it ends shows as a line.
inline double edgeFadeBlack(double d, double band) noexcept {
  if (!(band > 0.0)) return 0.0;
  const double t = std::clamp(1.0 - d / band, 0.0, 1.0);
  return t * t * (3.0 - 2.0 * t);
}

// How far in from the edge the fade's black has fallen to `black` (0 to 1), with the fade `band`
// pixels wide: edgeFadeBlack the other way round.
inline double edgeFadeDepth(double black, double band) noexcept {
  if (!(band > 0.0)) return 0.0;
  const double t = 0.5 - std::sin(std::asin(1.0 - 2.0 * std::clamp(black, 0.0, 1.0)) / 3.0);
  return band * (1.0 - t);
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
// the clear middle's corners are, both scaled for the screen's shape (edgeFadeAspectScale) from
// the ultrawide `share` and `corner_share`. Both 0 when there is none: off, or a screen too
// narrow for it. What renderEdgeFade draws and what safeInsets keeps clear of.
struct EdgeFadeShape {
  int band = 0;
  int corner = 0;
};

inline EdgeFadeShape edgeFadeShape(double share, double corner_share, double w, double h) noexcept {
  const double scale = edgeFadeAspectScale(w, h);
  const int band = edgeFadePixels(share * scale, h);
  if (band <= 0) return {};
  const int corner = std::min(edgeFadePixels(corner_share * scale, h), static_cast<int>(std::lround(h)) / 2);
  if (2.0 * (band + corner) > w) return {};
  return {band, corner};
}

// Where the safe area starts: where the fade's black has fallen to half. Past it the picture is
// at least half there, and the eased fade lightens quickly (a quarter of the band further in it
// is down to 16%); the band's inner half, nearly clear, stays usable instead of being given up.
inline constexpr double kSafeBlack = 0.5;
// How far past that UI keeps, in logical px, so nothing sits right on the fade.
inline constexpr double kSafeMargin = 16.0;

// The safe area: insets from each edge, in logical px, that leave a rectangle where the fade is
// never darker than `black`. `left` and `right` are how far in the fade falls to `black`, and the
// margin. The fade's rounded corners also reach in along the top and bottom, so a rectangle that
// wide must stop `top` short of the top and `bottom` short of the bottom; but only near the
// sides: `reach` in from either side (and the margin), the top and bottom are that clear all the
// way. So UI at a side, or in a corner, takes the insets; UI centered on the top or bottom edge,
// more than `reach` from both sides, needs none. All 0 where there is no fade (every screen but
// the glasses).
struct SafeInsets {
  double left = 0, top = 0, right = 0, bottom = 0, reach = 0;
  bool operator==(const SafeInsets&) const = default;
};

inline SafeInsets safeInsets(EdgeFadeShape fade, double scale, double margin = kSafeMargin,
                             double black = kSafeBlack) noexcept {
  if (fade.band <= 0 || !(scale > 0.0)) return {};
  const double m = std::max(0.0, margin) * scale;  // pixels
  const double r = fade.corner;
  // Where the fade is `black`: `out` outside the clear middle, which is the screen from `band` in
  // with corners rounded by `r`. So `band - out` in down the side, and around each corner a
  // circle `r + out` across, centred `band + r` in and `r` down.
  const double out = fade.band - edgeFadeDepth(black, fade.band);
  const double R = r + out;
  // At the side inset, that circle is still `R - m` from where it straightens out: the
  // rectangle's corner must sit below it.
  const double into_curve = R - m;
  const double top = into_curve > 0.0 ? std::max(0.0, r - std::sqrt(R * R - into_curve * into_curve)) : 0.0;
  // Along the top edge, the circle meets it this far in.
  const double along = fade.band + r - std::sqrt(std::max(0.0, R * R - r * r));
  const double side = std::ceil((fade.band - out + m) / scale);
  const double edge = std::ceil(top / scale);
  return {side, edge, side, edge, std::ceil((along + m) / scale)};
}

// The safe area of each screen, by connector name, as the shell plugins read it:
// {"DP-3":{"left":LEFT,"top":TOP,"right":LEFT,"bottom":TOP,"reach":REACH}}, logical px.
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
