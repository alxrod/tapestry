// SPDX-License-Identifier: BSD-3-Clause
// A window that must keep its shape, such as a remote screen: it carries a Hyprland window tag
// `aspect:<width>x<height>` (for example `aspect:1512x982`), set by the app itself or by a window
// rule. aspect_lock.cpp keeps such windows at that shape in every tiled layout, and fullscreen or
// maximized too. The Map draws each card at its window's size, so the card keeps the shape too.
//
// Header-only and Hyprland-free so tests/plugin_core_tests.cc can drive it.
#pragma once

#include <charconv>
#include <cmath>
#include <optional>
#include <string_view>

namespace omarchy::canvas::aspect {

inline constexpr std::string_view kTagPrefix = "aspect:";

// Width over height from one tag, or nullopt when it isn't an aspect tag. A tag added by a window
// rule ends in `*`. Both sides are positive numbers: `1512x982`, `16x9`, `2.39x1`.
inline std::optional<double> fromTag(std::string_view tag) {
  if (!tag.starts_with(kTagPrefix)) return std::nullopt;
  tag.remove_prefix(kTagPrefix.size());
  if (tag.ends_with('*')) tag.remove_suffix(1);
  const auto x = tag.find('x');
  if (x == std::string_view::npos) return std::nullopt;
  const auto number = [](std::string_view s) -> std::optional<double> {
    double v = 0;
    const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || ptr != s.data() + s.size() || !std::isfinite(v) || v <= 0) return std::nullopt;
    return v;
  };
  const auto w = number(tag.substr(0, x));
  const auto h = number(tag.substr(x + 1));
  if (!w || !h) return std::nullopt;
  const double ratio = *w / *h;
  // Narrower than 1:20 or wider than 20:1 isn't a screen.
  if (ratio < 0.05 || ratio > 20) return std::nullopt;
  return ratio;
}

// The first aspect tag among a window's tags.
template <typename Tags>
std::optional<double> fromTags(const Tags& tags) {
  for (const auto& t : tags) {
    if (auto r = fromTag(t)) return r;
  }
  return std::nullopt;
}

struct Size {
  double w = 0;
  double h = 0;
};

// The size Hyprland's pseudo-tiling gets for a window of this shape: far larger than any tile,
// so Hyprland always scales it down evenly to the largest box of that shape inside the tile,
// centered. The window fills its tile one way and is never stretched.
inline constexpr double kFillExtent = 100000;
inline Size fillSize(double ratio) {
  return ratio >= 1 ? Size{kFillExtent, kFillExtent / ratio} : Size{kFillExtent * ratio, kFillExtent};
}

struct Rect {
  double x = 0;
  double y = 0;
  double w = 0;
  double h = 0;
};

// The largest box of this shape inside `area`, centered, in whole pixels: where a fullscreen or
// maximized window of that shape goes instead of filling the whole area.
inline Rect fitInside(const Rect& area, double ratio) {
  if (area.w <= 0 || area.h <= 0 || ratio <= 0) return area;
  double w = area.w;
  double h = area.h;
  if (w / h > ratio) {
    w = std::round(h * ratio);
  } else {
    h = std::round(w / ratio);
  }
  return {area.x + std::round((area.w - w) / 2), area.y + std::round((area.h - h) / 2), w, h};
}

}  // namespace omarchy::canvas::aspect
