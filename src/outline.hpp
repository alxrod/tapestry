// SPDX-License-Identifier: MIT
// A window's outline: the ring tapestry puts around a window or its Map card to say something
// about it (the Map's selection, an agent working in it, the tour pointing at it), and the label
// it may carry. One description for every use, so each looks and behaves as the others do:
//
//   - a Map card (render_chrome.cpp, renderCardChromeOver): outline::forCard;
//   - a window in focus mode (window_outline.cpp): outline::forWindow, which Hyprland draws as the
//     window's own border, so its focus fades, rules and fullscreen keep working;
//   - the onboarding tour's highlight (render_chrome.cpp, renderTourHighlight): outline::forTour.
//
// drawOutline (outline_render.hpp) draws one. Header-only and Hyprland-free, so
// tests/plugin_core_tests.cc can drive it.
#pragma once

#include "agent.hpp"
#include "tour_events.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>

namespace omarchy::canvas::outline {

// Where an outline's colours come from.
enum class Paint : uint8_t {
  kActive,    // general:col.active_border
  kInactive,  // general:col.inactive_border
  kWindow,    // the window's own border override (what its outline shows in focus mode), else `fallback`
  kFixed,     // `rgba`
};

// A label on the outline: on a pill in the outline's first colour, black or white text, whichever
// reads better, in the box's top-left corner and kept inside `visible` (tour::pillPlace).
struct Label {
  std::string text;
  tour::Rect visible;

  bool operator==(const Label&) const = default;
};

struct Outline {
  Paint paint = Paint::kInactive;
  Paint fallback = Paint::kInactive;  // for kWindow on a window with no override
  uint32_t rgba = 0;                  // for kFixed
  bool full = false;                  // general:border_size wide; otherwise a hairline, half of it
  double width = 0;                   // logical px instead of general:border_size, when > 0
  int min_px = 1;                     // never thinner than this many device px
  double gap = 0;                     // logical px from the box to the outline
  std::optional<Label> label;

  bool operator==(const Outline&) const = default;
};

// A Map card's: the selected cards (and the working set's, and a pick) at full width in the
// active border's colours, the others a hairline in the inactive's. A window an agent has
// claimed shows on its card as in focus mode, at full width.
inline Outline forCard(bool highlighted, bool claimed) {
  Outline o;
  o.full = highlighted || claimed;
  o.fallback = highlighted ? Paint::kActive : Paint::kInactive;
  o.paint = claimed ? Paint::kWindow : o.fallback;
  return o;
}

// A window's in focus mode, as tapestry overrides Hyprland's: an agent's window wears the agent
// ring; nullopt leaves the window's border to Hyprland (the active border when focused).
inline std::optional<Outline> forWindow(bool claimed) {
  if (!claimed) return std::nullopt;
  Outline o;
  o.paint = Paint::kFixed;
  o.rgba = agent::kRingRgba;
  o.full = true;
  return o;
}

// The tour's highlight around a window or its card: a little outside it, wider than a border,
// in the active border's colours, with `label` (if any) on a pill in its corner.
inline constexpr double kTourGap = 4.0;
inline constexpr double kTourWidth = 3.0;
inline Outline forTour(const std::string& label, tour::Rect visible) {
  Outline o;
  o.paint = Paint::kActive;
  o.full = true;
  o.width = kTourWidth;
  o.min_px = 2;
  o.gap = kTourGap;
  if (!label.empty()) o.label = Label{label, visible};
  return o;
}

// The outline's stroke in device px at monitor `scale`, for a configured border of `border_size`.
inline int strokePx(const Outline& o, double border_size, double scale) {
  const double logical = o.width > 0 ? o.width : border_size;
  const int px = o.full ? static_cast<int>(std::llround(logical * scale))
                        : static_cast<int>(std::floor(logical * scale / 2.0));
  return std::max(o.min_px, px);
}

// The ring around a box (logical px): the box grown by the gap.
struct Ring {
  double x = 0, y = 0, w = 0, h = 0;
  double radius = 0;  // its corners, logical px (the box's own corner radius, plus the gap)
};

inline Ring ringAround(const Outline& o, double x, double y, double w, double h, double corner_radius) {
  Ring r{x - o.gap, y - o.gap, w + 2.0 * o.gap, h + 2.0 * o.gap, 0};
  r.radius = std::max(0.0, std::min({corner_radius + o.gap, r.w / 2.0, r.h / 2.0}));
  return r;
}

}  // namespace omarchy::canvas::outline
