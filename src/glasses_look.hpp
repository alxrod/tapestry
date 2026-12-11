// SPDX-License-Identifier: MIT
// What a screen's ground and bar look like (session.cpp's themeFor, glasses_island.cpp).
//
// The laptop: the theme's wallpaper under the dots, and the bar as Omarchy draws it.
//
// XREAL glasses in their own theme (Lupine or Vantablack, `tapestry glasses-theme light|dark`):
// black is unlit and see-through on them, so the ground is black with dots (glasses_dark_ground;
// off, the theme's plain ground) and never the wallpaper, which would hang in the room behind every
// window; and the bar is gathered into an island at the clock (glasses_island).
//
// XREAL glasses in the laptop's theme (`tapestry glasses-theme laptop`, glasses_laptop_theme): the
// owner asked for the glasses to look like the laptop, so they get the laptop's wallpaper ground and
// a whole bar, whatever glasses_dark_ground and glasses_island say. The bar's widgets still gather
// by the clock (`tapestry bar glasses`). The island isn't kept over the wallpaper: the plugin fills
// the bar beyond the widgets with the ground, and the wallpaper under the bar can only be had fully
// blurred there, which would meet the barely softened wallpaper below it at a visible seam.
#pragma once

namespace omarchy::canvas::glasses_look {

struct Screen {
  bool on_glasses = false;
  bool laptop_theme = false;  // glasses_laptop_theme
  bool dark_ground = true;    // glasses_dark_ground
  bool island = true;         // glasses_island
};

struct Look {
  bool wallpaper = false;    // the wallpaper under the dots
  bool dark_ground = false;  // the glasses' black ground and their dots
  bool island = false;       // the bar gathered into an island
};

constexpr Look lookFor(const Screen& s) noexcept {
  if (!s.on_glasses || s.laptop_theme) return {.wallpaper = true};
  return {.dark_ground = s.dark_ground, .island = s.island};
}

}  // namespace omarchy::canvas::glasses_look
