// SPDX-License-Identifier: BSD-3-Clause
// Windows tagged `aspect:<width>x<height>` (aspect.hpp) keep that shape when tiled, on any
// workspace: each is pseudo-tiled, so Hyprland draws it as the largest box of its shape inside its
// tile, centered, and never stretches it. A resize that would change the shape is undone.
// `hyprctl canvas-aspect release` puts every window back to an ordinary tile before an unload.
#pragma once

#include <hyprland/src/plugins/PluginAPI.hpp>

#include <optional>

namespace omarchy::canvas {

// Width over height from the window's aspect tag, if it has one.
std::optional<double> windowAspect(const PHLWINDOW& w);

void installAspectLock(HANDLE handle);
void removeAspectLock(HANDLE handle);

}  // namespace omarchy::canvas
