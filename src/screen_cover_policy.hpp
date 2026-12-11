// SPDX-License-Identifier: MIT
// When the screen cover (screen_cover.hpp) shows the held frame, and how much of it: the timing
// alone, for the tests.
#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>

namespace omarchy::canvas::cover {

struct Timing {
  // The longest a switch waits for every screen's last frame before it goes ahead regardless.
  int64_t capture_ms = 150;
  // After the switch says it's done: apps and the shell restyle on their own clock (a theme set
  // returns before every app has redrawn; measured up to 1.4 s), so the held frame stays this
  // long more.
  int64_t settle_ms = 1600;
  // From the switch's start: a switch that never says it's done still lets the screen go.
  int64_t max_ms = 8000;
  int64_t fade_ms = 350;
};

struct Hold {
  int64_t started_ms = 0;
  std::optional<int64_t> done_ms;  // the switch said it's done
};

// When the held frame starts to fade.
inline int64_t fadeFrom(const Hold& h, const Timing& t = {}) {
  const int64_t cap = h.started_ms + t.max_ms;
  return h.done_ms ? std::min(*h.done_ms + t.settle_ms, cap) : cap;
}

// The held frame's opacity over the live screen: whole until it fades, then eased out.
inline double heldAlpha(const Hold& h, int64_t now_ms, const Timing& t = {}) {
  const int64_t from = fadeFrom(h, t);
  if (now_ms <= from) return 1.0;
  if (t.fade_ms <= 0 || now_ms >= from + t.fade_ms) return 0.0;
  const double x = static_cast<double>(now_ms - from) / static_cast<double>(t.fade_ms);
  return 1.0 - x * x * (3.0 - 2.0 * x);
}

inline bool over(const Hold& h, int64_t now_ms, const Timing& t = {}) {
  return now_ms >= fadeFrom(h, t) + std::max<int64_t>(t.fade_ms, 0);
}

struct Rect {
  double x = 0, y = 0, w = 0, h = 0;
};

// Where a frame held at `held_w` x `held_h` shows on a screen that changed shape under it (the
// glasses going 32:9 and back): whole, at most at its own size, centered; black around it.
inline Rect heldBox(double held_w, double held_h, double screen_w, double screen_h) {
  if (held_w <= 0 || held_h <= 0 || screen_w <= 0 || screen_h <= 0) return {};
  const double s = std::min({1.0, screen_w / held_w, screen_h / held_h});
  const double w = held_w * s, h = held_h * s;
  return {(screen_w - w) / 2.0, (screen_h - h) / 2.0, w, h};
}

}  // namespace omarchy::canvas::cover
