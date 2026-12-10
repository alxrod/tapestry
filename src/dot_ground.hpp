// SPDX-License-Identifier: MIT
// Pure math for the scrolling dotted Map ground.
// Mirrors HoloDesk's canvas_ground.cc pitch/scale/phase/radii contract.
#pragma once

#include "canvas_core/layout_types.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace omarchy::canvas {

struct DotGroundTokens {
  static constexpr double kGridPitchDip = 24.0;
  static constexpr double kDotSolidRadiusDip = 0.75;
  static constexpr double kDotFadeRadiusDip = 1.25;
  static constexpr double kFirstStepBelowZoom = 0.5;
  static constexpr double kSecondStepBelowZoom = 0.25;
  static constexpr uint32_t kDefaultDeskRgba = 0x121110FFu;
  static constexpr uint32_t kDefaultDotRgba = 0x2F2B28FFu;
  // Off the glasses the ground is the theme's wallpaper, sharp at rest and blurred (Hyprland's
  // decoration:blur) while the camera moves. Its dots are a little bigger and further apart than on
  // a plain ground, so they still read moving over a picture, and white or black, whichever stands
  // out more against the wallpaper under them (wallpaper_contrast.hpp).
  static constexpr double kWallpaperGridPitchDip = 32.0;
  static constexpr double kWallpaperDotSolidRadiusDip = 1.25;
  static constexpr double kWallpaperDotFadeRadiusDip = 1.9;
  static constexpr uint32_t kWallpaperLightDotRgba = 0xFFFFFFFFu;
  static constexpr uint32_t kWallpaperDarkDotRgba = 0x000000FFu;
  // At rest the wallpaper is a little dimmed and softened, so going still and moving again is no
  // jump from sharp to blurred: the blurred copy shows at kWallpaperRestBlur over the sharp one, and
  // black at kWallpaperRestDim over both; moving, they ease to the full blur and kWallpaperMoveDim.
  static constexpr double kWallpaperRestBlur = 0.35;
  static constexpr double kWallpaperRestDim = 0.15;
  static constexpr double kWallpaperMoveDim = 0.19;
  // On XREAL glasses black is unlit, see-through: the ground there is pure black, so it reads as
  // nothing at all, and its dots are brighter, bigger and further apart than the laptop's, so the
  // few that show hold the space without cluttering it.
  static constexpr uint32_t kGlassesDeskRgba = 0x000000FFu;
  static constexpr uint32_t kGlassesDotRgba = 0x6E6964FFu;
  static constexpr double kGlassesGridPitchDip = 36.0;
  static constexpr double kGlassesDotSolidRadiusDip = 1.5;
  static constexpr double kGlassesDotFadeRadiusDip = 2.25;
  // The glasses' dots fade out toward the screen's sides and bottom over this share of its height,
  // and over a shorter one at the top, where the bar's island is: the dots are faint beside it and
  // full strength soon under it. The clear middle's corners are rounded by this share of the fade.
  static constexpr double kGlassesEdgeFade = 0.40;
  static constexpr double kGlassesEdgeFadeTop = 0.10;
  static constexpr double kEdgeFadeCornerShare = 0.25;
};

// The grid's spacing and dot size, in DIPs at zoom 1.
struct DotStyle {
  double pitch_dip = DotGroundTokens::kGridPitchDip;
  double solid_dip = DotGroundTokens::kDotSolidRadiusDip;
  double fade_dip = DotGroundTokens::kDotFadeRadiusDip;
  // Fade the dots out toward the screen's edges over this share of its height, and toward the top
  // over `edge_fade_top` (0: no fade). The ground's own color is laid over them in a gradient, so
  // it suits a plain ground.
  double edge_fade = 0.0;
  double edge_fade_top = 0.0;
};

// How much of the ground's color covers the dots at (x, y) on a w x h screen, the fade `f` wide at
// the sides and bottom and `top` wide at the top: none in the clear middle, all of it at the
// edges, easing in: the dots stay well visible most of the way out and go only near the edge. The
// clear middle is the screen inset by the fades, its corners rounded by a quarter of `f`, so the
// fade follows a rounded screen. The top edge is the screen's own, through
// the bar: the dots beside the bar's island fade on into the ones below it.
inline double edgeFadeCover(double x, double y, double w, double h, double f, double top) noexcept {
  if (!(f > 0.0) || !(w > 0.0) || !(h > 0.0)) return 0.0;
  // The top fade, stretched to `f` so one rounded rectangle with even insets serves for all four
  // edges; below it, the screen goes on as it is.
  top = std::clamp(top, 0.0, h);
  const double ys = y < top ? y * f / top : f + (y - top);
  const double hs = h - top + f;
  const double half_w = std::max(0.0, w / 2.0 - f);
  const double half_h = std::max(0.0, hs / 2.0 - f);
  const double r = std::min({f * DotGroundTokens::kEdgeFadeCornerShare, half_w, half_h});
  const double qx = std::abs(x - w / 2.0) - half_w + r;
  const double qy = std::abs(ys - hs / 2.0) - half_h + r;
  // How far outside the clear rounded rectangle (x, y) is.
  const double outside =
      std::hypot(std::max(qx, 0.0), std::max(qy, 0.0)) + std::min(std::max(qx, qy), 0.0) - r;
  const double u = std::clamp(outside / f, 0.0, 1.0);
  return u * u;
}

struct DotGroundParams {
  int tile_px = 24;
  double grid_scale = 1.0;
  double dot_solid_px = 0.75;
  double dot_fade_px = 1.25;
  double phase_px_x = 0.0;
  double phase_px_y = 0.0;
  // Where the world origin's dot cell starts, relative to draw_box, in px: cell j starts at
  // offset + j * tile_px (phase is this modulo tile_px).
  double offset_px_x = 0.0;
  double offset_px_y = 0.0;
  double uv_left = 0.0;
  double uv_top = 0.0;
  double uv_right = 1.0;
  double uv_bottom = 1.0;

  bool operator==(const DotGroundParams&) const = default;
};

inline int canvasGridPitchMultiplier(double zoom) noexcept {
  if (!(zoom > 0.0) || !std::isfinite(zoom)) return 1;
  int mult = 1;
  if (zoom < DotGroundTokens::kFirstStepBelowZoom) mult *= 2;
  if (zoom < DotGroundTokens::kSecondStepBelowZoom) mult *= 2;
  return mult;
}

inline double canvasGridScale(double zoom) noexcept {
  if (!(zoom > 0.0) || !std::isfinite(zoom)) return 1.0;
  return zoom * static_cast<double>(canvasGridPitchMultiplier(zoom));
}

inline double positiveMod(double value, double modulus) noexcept {
  if (!(modulus > 0.0) || !std::isfinite(value) || !std::isfinite(modulus)) return 0.0;
  double r = std::fmod(value, modulus);
  if (r < 0.0) r += modulus;
  return r >= modulus ? 0.0 : r;
}

// Compute the 1-tile GL_REPEAT parameters in monitor-local physical pixels.
// `map_viewport` is the Map working band allocated by AllocateCanvasViewport(working_area, Mode::kMap)
// in monitor-local logical coordinates; `draw_box` is the full monitor-local logical area covered by
// the dotted desk; `camera_x`/`camera_y` are CanvasEngine world coordinates.
inline DotGroundParams computeDotGround(const holodesk::canvas::Bounds& map_viewport,
                                        const holodesk::canvas::Bounds& draw_box,
                                        double camera_x,
                                        double camera_y,
                                        double mon_scale,
                                        const DotStyle& style = {}) noexcept {
  DotGroundParams out;
  const double scale = (std::isfinite(mon_scale) && mon_scale > 0.0) ? mon_scale : 1.0;
  const double zoom = holodesk::canvas::MapScale(map_viewport);
  const double gscale = canvasGridScale(zoom);
  const double pitch_dip = style.pitch_dip * gscale;

  // Snap tile size to an integer physical pixel count so repeating tiles stay crisp
  // on 1x, 1.25x, 1.5x, and 2x HiDPI displays without shimmer.
  const int tile_px = std::max(2, static_cast<int>(std::llround(pitch_dip * scale)));
  const double tile_d = static_cast<double>(tile_px);

  // World point (wx, wy) projects into monitor-local logical coordinates at:
  //   sx = map_viewport.x + (wx - camera_x) * zoom
  //   sy = map_viewport.y + (wy - camera_y) * zoom
  // Relative to draw_box's top-left corner, the world origin sits at:
  const double offset_x_px = ((map_viewport.x - draw_box.x) - camera_x * zoom) * scale;
  const double offset_y_px = ((map_viewport.y - draw_box.y) - camera_y * zoom) * scale;

  const double phase_x = positiveMod(offset_x_px, tile_d);
  const double phase_y = positiveMod(offset_y_px, tile_d);
  const double w_px = std::max(1.0, draw_box.width * scale);
  const double h_px = std::max(1.0, draw_box.height * scale);

  out.tile_px = tile_px;
  out.grid_scale = gscale;
  out.dot_solid_px = style.solid_dip * gscale * scale;
  out.dot_fade_px = style.fade_dip * gscale * scale;
  out.phase_px_x = phase_x;
  out.phase_px_y = phase_y;
  out.offset_px_x = offset_x_px;
  out.offset_px_y = offset_y_px;
  // Matches canvas_ground.cc:158-163: tile origin shifted by +phase -> UV starts at -phase / tile.
  // Because phase in [0, tile_px), uv_left and uv_top lie strictly in (-1, 0], never hitting
  // Hyprland's (-1, -1) sentinel in OpenGL.cpp:1672.
  out.uv_left = -phase_x / tile_d;
  out.uv_top = -phase_y / tile_d;
  out.uv_right = (w_px - phase_x) / tile_d;
  out.uv_bottom = (h_px - phase_y) / tile_d;
  return out;
}

}  // namespace omarchy::canvas
