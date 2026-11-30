// SPDX-License-Identifier: BSD-3-Clause
// Windows tagged `aspect:<width>x<height>` (aspect.hpp) keep that shape when tiled, on any
// workspace: each is pseudo-tiled, so Hyprland draws it as the largest box of its shape inside its
// tile, centered, and never stretches it. A resize that would change the shape is undone.
// Fullscreen or maximized, such a window gets the largest box of its shape inside the monitor or
// work area, centered, instead of all of it (keptFullscreenBox, from a hook in runtime.cpp).
// `hyprctl canvas-aspect release` puts every window back to an ordinary tile before an unload.
#pragma once

#include <hyprland/src/plugins/PluginAPI.hpp>

#include <optional>

namespace omarchy::canvas {

// Width over height from the window's aspect tag, if it has one.
std::optional<double> windowAspect(const PHLWINDOW& w);

// Where Hyprland should put `w` when it places it fullscreen or maximized in `area` (the monitor,
// or the work area): the largest box of its shape inside it, centered. nullopt when `w` has no
// shape to keep, isn't fullscreen or maximized, or shapes were released.
std::optional<CBox> keptFullscreenBox(const PHLWINDOW& w, const CBox& area);

// When the window fullscreen or maximized on `mon`'s workspace keeps its shape and so leaves part
// of its area uncovered: that area, monitor-local (all of the monitor when fullscreen, the work
// area when maximized). The Map's dotted ground is drawn there instead of the wallpaper.
std::optional<CBox> keptFullscreenGround(const PHLMONITOR& mon);

void installAspectLock(HANDLE handle);
void removeAspectLock(HANDLE handle);

}  // namespace omarchy::canvas
