// SPDX-License-Identifier: MIT
// Window and framebuffer sizes, and the side-by-side halves.
//
// SDL3 sizes windows in logical units (points); the framebuffer has `pixel_density` pixels per
// point. A display mode's w/h are logical too: Hyprland's 3840x1080 glasses output at scale 1.25
// is a 3072x864 mode with density 1.25. v1 asked for a 3840x1080 *logical* fullscreen window there,
// which matched SDL's emulated native mode and came out at 3840 * 1.25 = 4800x1350 pixels: the
// scale applied twice, and the halves no longer lined up with the eyes. The fix: ask for the
// display's logical size (so the framebuffer is its true pixel size), and size everything that
// draws (viewport, halves, screenshots) from the window's size in pixels.
//
// Pure, so tests/stereo_test.cpp drives it.
#pragma once

#include <cmath>

namespace layout {

struct Size {
  int w = 0, h = 0;
  bool operator==(const Size& o) const { return w == o.w && h == o.h; }
};

// The framebuffer a window of `logical` points gets at `density`.
inline Size framebuffer(Size logical, float density) {
  if (!(density > 0)) density = 1;
  return {static_cast<int>(std::lround(logical.w * density)), static_cast<int>(std::lround(logical.h * density))};
}

// The logical size to ask for so the framebuffer is `pixels` at `density`.
inline Size logicalFor(Size pixels, float density) {
  if (!(density > 0)) density = 1;
  return {static_cast<int>(std::lround(pixels.w / density)), static_cast<int>(std::lround(pixels.h / density))};
}

// The window to ask for. Fullscreen: the display mode's own logical size (never its pixel size).
// Windowed: `want_pixels` (--window, or the default) turned into points at `density`.
inline Size windowRequest(bool fullscreen, Size display_logical, float display_density, Size want_pixels) {
  if (fullscreen && display_logical.w > 0 && display_logical.h > 0) return display_logical;
  return logicalFor(want_pixels, display_density);
}

struct Viewport {
  int x = 0, w = 0;
};

// Side by side: the left eye gets the left half of the framebuffer, the right eye the rest.
inline void halves(int pixel_width, Viewport& left, Viewport& right) {
  left = {0, pixel_width / 2};
  right = {pixel_width / 2, pixel_width - pixel_width / 2};
}

}  // namespace layout
