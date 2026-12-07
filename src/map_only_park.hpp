// SPDX-License-Identifier: MIT
// Where a Map-only window waits while it is hidden, so a capture of that one window still works.
//
// The canvas hides a window that isn't in the working set (CWindow::setHidden): Hyprland doesn't
// draw it on any monitor, gives it no pointer or keyboard focus, and skips it when cycling. A
// capture of that one window (ext-image-copy-capture with a foreign-toplevel source, which
// `grim -T` and hypruse's `screenshot --window` use) is different: Hyprland renders the window on
// its own into the client's buffer, hidden or not. It sizes that buffer from the window's current
// size, and it copies a frame only when the window's current box overlaps the window's monitor
// (CScreenshareManager::onOutputCommit). So a hidden window is still capturable, but only when it
// has a real size and sits on its monitor.
//
// Two kinds of Map-only window failed that: one that arrives hidden (an agent's app opens it, or
// `claim --home` brings it), which no layout ever places, so it keeps a placeholder size such as
// -10x-10; and one hidden from a row scrolled sideways, which keeps its tile's position past the
// edge of the screen. The canvas layout parks each window it hides with parkedBox: a window
// already on its monitor at a real size stays as it is; any other moves to the work area's top
// left, keeping its size if it has one, else taking the size a new tile would get.
//
// Portable (no Hyprland): canvas_algorithm.hpp gathers the boxes, and the tests run this half.
#pragma once

#include <optional>

namespace omarchy::canvas::park {

// Logical pixels, global (all monitors in one space), as Hyprland's CBox.
struct Box {
  double x = 0, y = 0, w = 0, h = 0;
};

struct Size {
  double w = 0, h = 0;
};

// A size an app can draw at. A window no layout has placed has none (-10x-10, or 0x0).
constexpr bool realSize(double w, double h) noexcept { return w >= 1 && h >= 1; }

constexpr bool overlaps(const Box& a, const Box& b) noexcept {
  return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

// The box to give a hidden window, or none when it can be captured where it is.
// `window`: where it is now. `monitor`: its monitor's box. `work_area`: the tiled work area of its
// workspace on that monitor. `new_tile`: the size the layout would give a window opening now.
constexpr std::optional<Box> parkedBox(const Box& window, const Box& monitor, const Box& work_area,
                                       std::optional<Size> new_tile) noexcept {
  const bool sized = realSize(window.w, window.h);
  if (sized && overlaps(window, monitor)) return std::nullopt;
  // Nowhere to put it: no work area, or one on another monitor (the window's workspace moved and
  // Hyprland hasn't caught the window up), where a capture still wouldn't find it.
  if (!realSize(work_area.w, work_area.h) || !overlaps(work_area, monitor)) return std::nullopt;
  Size size{work_area.w, work_area.h};
  if (sized) {
    size = {window.w, window.h};
  } else if (new_tile && realSize(new_tile->w, new_tile->h)) {
    size = *new_tile;
  }
  return Box{work_area.x, work_area.y, size.w, size.h};
}

}  // namespace omarchy::canvas::park
