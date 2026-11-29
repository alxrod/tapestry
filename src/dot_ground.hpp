// SPDX-License-Identifier: BSD-3-Clause
// Pure math for the scrolling black dotted Map ground (R3, R12'').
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
};

struct DotGroundParams {
  int tile_px = 24;
  double grid_scale = 1.0;
  double dot_solid_px = 0.75;
  double dot_fade_px = 1.25;
  double phase_px_x = 0.0;
  double phase_px_y = 0.0;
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
                                        double mon_scale) noexcept {
  DotGroundParams out;
  const double scale = (std::isfinite(mon_scale) && mon_scale > 0.0) ? mon_scale : 1.0;
  const double zoom = holodesk::canvas::MapScale(map_viewport);
  const double gscale = canvasGridScale(zoom);
  const double pitch_dip = DotGroundTokens::kGridPitchDip * gscale;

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
  out.dot_solid_px = DotGroundTokens::kDotSolidRadiusDip * gscale * scale;
  out.dot_fade_px = DotGroundTokens::kDotFadeRadiusDip * gscale * scale;
  out.phase_px_x = phase_x;
  out.phase_px_y = phase_y;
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
