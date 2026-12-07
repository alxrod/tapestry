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
// left, keeping its size if it has one, else taking the size a new tile would get. Either way the
// size it was parked at (or had when hidden) is kept with it, and a park puts it back when Hyprland
// has changed it since (a config reload does).
//
// An agent's window arriving Map-only gets a size of its own instead (agentWindowSize), chosen
// for the agent rather than for the working set: the whole work area when it arrives on the
// laptop, 40% of the work area at 16:10 on the glasses. After that it is an ordinary parked window,
// so parkedBox keeps that size when the glasses come or go (its workspace changes screen, the config
// reloads): the agent never has to resize it or work out its coordinates again.
//
// Portable (no Hyprland): canvas_algorithm.hpp gathers the boxes, and the tests run this half.
#pragma once

#include <algorithm>
#include <cmath>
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

// Within half a logical px: the same size as Hyprland rounds it.
constexpr bool sameSize(const Box& window, Size size) noexcept {
  return window.w - size.w < 0.5 && size.w - window.w < 0.5 && window.h - size.h < 0.5 &&
         size.h - window.h < 0.5;
}

// A hidden window that needs nothing: on its monitor at a real size, and at `kept` (the size it was
// parked at, if any). Most parks end here.
constexpr bool settled(const Box& window, const Box& monitor, std::optional<Size> kept) noexcept {
  return realSize(window.w, window.h) && overlaps(window, monitor) && (!kept || sameSize(window, *kept));
}

// The box to give a hidden window, or none when it can be captured where it is.
// `window`: where it is now. `monitor`: its monitor's box. `work_area`: the tiled work area of its
// workspace on that monitor. `new_tile`: the size the layout would give a window opening now.
// `kept`: the size it was parked at before. Hyprland lays a hidden window out again from its tile's
// box when the config reloads, as the glasses coming or going reload it (the theme, the bar), and
// that loses the border and a gap; a window that was parked goes back to the size it had.
constexpr std::optional<Box> parkedBox(const Box& window, const Box& monitor, const Box& work_area,
                                       std::optional<Size> new_tile,
                                       std::optional<Size> kept = std::nullopt) noexcept {
  if (kept && !realSize(kept->w, kept->h)) kept.reset();
  if (settled(window, monitor, kept)) return std::nullopt;
  // Nowhere to put it: no work area, or one on another monitor (the window's workspace moved and
  // Hyprland hasn't caught the window up), where a capture still wouldn't find it.
  if (!realSize(work_area.w, work_area.h) || !overlaps(work_area, monitor)) return std::nullopt;
  Size size{work_area.w, work_area.h};
  if (kept) {
    size = *kept;
  } else if (realSize(window.w, window.h)) {
    size = {window.w, window.h};
  } else if (new_tile && realSize(new_tile->w, new_tile->h)) {
    size = *new_tile;
  }
  return Box{work_area.x, work_area.y, size.w, size.h};
}

// An agent's window on the glasses takes this share of the work area's area, at this shape
// (width over height): about the default width of a glasses row column (40% of the view), but
// sized by area so 1920x1080 glasses that haven't switched to ultrawide still give it a usable
// size. Landscape, so the agent has wide targets and a site lays out as on a laptop.
inline constexpr double kAgentGlassesShare = 0.40;
inline constexpr double kAgentAspect = 16.0 / 10.0;

// The size an agent's window gets as it arrives Map-only on a work area `work_area`, on the
// glasses or not: on the laptop the whole work area, as a window alone there tiles; on the glasses
// kAgentGlassesShare of it at kAgentAspect, shrunk to fit inside it, in whole logical px.
inline Size agentWindowSize(const Box& work_area, bool glasses) noexcept {
  if (!glasses) return {work_area.w, work_area.h};
  const double w = std::sqrt(kAgentGlassesShare * work_area.w * work_area.h * kAgentAspect);
  const double h = w / kAgentAspect;
  if (!realSize(w, h)) return {work_area.w, work_area.h};
  const double fit = std::min({1.0, work_area.w / w, work_area.h / h});
  return {std::floor(w * fit), std::floor(h * fit)};
}

// The box for an agent's window arriving Map-only: `size` (agentWindowSize) at the work area's top
// left, whatever size or place it had before (a window brought from a workspace no monitor shows
// was tiled there). None when parkedBox would have nowhere to put it either.
constexpr std::optional<Box> agentArrivalBox(const Box& monitor, const Box& work_area, Size size) noexcept {
  if (!realSize(work_area.w, work_area.h) || !overlaps(work_area, monitor)) return std::nullopt;
  if (!realSize(size.w, size.h)) size = {work_area.w, work_area.h};
  return Box{work_area.x, work_area.y, size.w, size.h};
}

}  // namespace omarchy::canvas::park
