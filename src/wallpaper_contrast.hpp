// SPDX-License-Identifier: MIT
// Which dots go light and which go dark over the wallpaper, off the glasses (render_chrome.cpp).
// Pure math: the wallpaper's brightness as a coarse grid, mapped onto the screen the way Omarchy's
// background plugin shows it (Image.PreserveAspectCrop: scaled to cover, centered), and for each
// patch of the screen the ink with the most contrast against it (WCAG's contrast ratio).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace omarchy::canvas::wallpaper {

// The relative luminance of an 8-bit sRGB color (WCAG 2): 0 black, 1 white.
inline double luminance(uint8_t r, uint8_t g, uint8_t b) noexcept {
  const auto lin = [](uint8_t c) {
    const double v = c / 255.0;
    return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
  };
  return 0.2126 * lin(r) + 0.7152 * lin(g) + 0.0722 * lin(b);
}

// Black ink has more contrast than white on a surface this bright (above about 0.18).
inline bool darkInkOn(double l) noexcept { return (l + 0.05) / 0.05 > 1.05 / (l + 0.05); }

// The wallpaper's mean luminance in a w x h grid of cells over the whole image, row by row; the
// image's own size, for its aspect.
struct LumaGrid {
  int w = 0, h = 0;
  double image_w = 0, image_h = 0;
  std::vector<float> l;

  bool valid() const noexcept {
    return w > 0 && h > 0 && image_w > 0 && image_h > 0 && l.size() == static_cast<size_t>(w) * h;
  }
  float at(int x, int y) const noexcept {
    return l[static_cast<size_t>(std::clamp(y, 0, h - 1)) * w + std::clamp(x, 0, w - 1)];
  }
};

// Where a screen point (sx, sy on an sw x sh screen) falls on the image, as a share of its width
// and height, with the image scaled to cover the screen and centered.
struct Uv {
  double u = 0, v = 0;
};
inline Uv coverToImage(double sx, double sy, double sw, double sh, double iw, double ih) noexcept {
  if (!(sw > 0) || !(sh > 0) || !(iw > 0) || !(ih > 0)) return {0.5, 0.5};
  const double scale = std::max(sw / iw, sh / ih);
  const double ox = (sw - iw * scale) / 2.0, oy = (sh - ih * scale) / 2.0;
  return {std::clamp((sx - ox) / scale / iw, 0.0, 1.0), std::clamp((sy - oy) / scale / ih, 0.0, 1.0)};
}

// The screen as cols x rows patches, row by row: true where the dots there go dark. Each patch
// takes the mean of the grid cells under it, so a patch reads the wallpaper as a blur of its own
// size would.
inline std::vector<uint8_t> darkPatches(const LumaGrid& g, double sw, double sh, int cols, int rows) {
  std::vector<uint8_t> out(static_cast<size_t>(std::max(0, cols)) * std::max(0, rows), 0);
  if (!g.valid() || cols <= 0 || rows <= 0) return out;
  for (int r = 0; r < rows; ++r) {
    for (int c = 0; c < cols; ++c) {
      const auto a = coverToImage(sw * c / cols, sh * r / rows, sw, sh, g.image_w, g.image_h);
      const auto b = coverToImage(sw * (c + 1) / cols, sh * (r + 1) / rows, sw, sh, g.image_w, g.image_h);
      const int x0 = static_cast<int>(std::floor(a.u * g.w)), y0 = static_cast<int>(std::floor(a.v * g.h));
      const int x1 = std::max(x0 + 1, static_cast<int>(std::ceil(b.u * g.w)));
      const int y1 = std::max(y0 + 1, static_cast<int>(std::ceil(b.v * g.h)));
      double sum = 0;
      int n = 0;
      for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x, ++n) sum += g.at(x, y);
      out[static_cast<size_t>(r) * cols + c] = darkInkOn(n ? sum / n : 0.0) ? 1 : 0;
    }
  }
  return out;
}

// Pool an image's pixels (8-bit, 4 bytes each, red/green/blue at the given offsets) into a grid
// about `cells` cells wide, keeping the image's aspect.
inline LumaGrid poolLuma(const uint8_t* px, int iw, int ih, int stride, int r_off, int g_off, int b_off,
                         int cells = 96) {
  LumaGrid g;
  if (!px || iw <= 0 || ih <= 0 || cells <= 0) return g;
  g.image_w = iw;
  g.image_h = ih;
  g.w = std::min(cells, iw);
  g.h = std::clamp(static_cast<int>(std::lround(static_cast<double>(g.w) * ih / iw)), 1, ih);
  std::vector<double> sum(static_cast<size_t>(g.w) * g.h, 0.0);
  std::vector<int> n(sum.size(), 0);
  // Every other pixel each way is plenty for a mean over a cell.
  for (int y = 0; y < ih; y += 2) {
    const uint8_t* row = px + static_cast<size_t>(y) * stride;
    const int cy = std::min(g.h - 1, y * g.h / ih);
    for (int x = 0; x < iw; x += 2) {
      const uint8_t* p = row + static_cast<size_t>(x) * 4;
      const size_t i = static_cast<size_t>(cy) * g.w + std::min(g.w - 1, x * g.w / iw);
      sum[i] += luminance(p[r_off], p[g_off], p[b_off]);
      ++n[i];
    }
  }
  g.l.resize(sum.size());
  for (size_t i = 0; i < sum.size(); ++i) g.l[i] = static_cast<float>(n[i] ? sum[i] / n[i] : 0.0);
  return g;
}

// How blurred the ground is (0 sharp, 1 fully), easing toward blurred while the camera moves and
// back to sharp once it has held still for `hold_ms`: on in `in_ms`, off in `out_ms`.
struct BlurState {
  bool seen = false;
  double x = 0, y = 0, zoom = 0;
  double last_move_ms = -1e18;
  double last_ms = 0;
  double amount = 0;
};
struct BlurTiming {
  double hold_ms = 120, in_ms = 120, out_ms = 350;
};
inline double stepBlur(BlurState& s, double x, double y, double zoom, double now_ms, const BlurTiming& t = {}) {
  const bool moved = s.seen && (std::abs(x - s.x) > 0.01 || std::abs(y - s.y) > 0.01 ||
                                std::abs(zoom - s.zoom) > 1e-6);
  if (moved) s.last_move_ms = now_ms;
  const double dt = s.seen ? std::clamp(now_ms - s.last_ms, 0.0, 100.0) : 0.0;
  s.seen = true;
  s.x = x;
  s.y = y;
  s.zoom = zoom;
  s.last_ms = now_ms;
  const bool want = now_ms - s.last_move_ms < t.hold_ms;
  s.amount = want ? std::min(1.0, s.amount + dt / std::max(1.0, t.in_ms))
                  : std::max(0.0, s.amount - dt / std::max(1.0, t.out_ms));
  return s.amount;
}

}  // namespace omarchy::canvas::wallpaper
