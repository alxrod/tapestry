// SPDX-License-Identifier: BSD-3-Clause
// Zero-hook Map-only EventBus router for pointer, axis/finger-lift, and Map keys (R10'', R11).
#pragma once

#include <hyprland/src/plugins/PluginAPI.hpp>

namespace omarchy::canvas {

void installMapInput(HANDLE handle);
void removeMapInput();

// The Map's own cursor: the plain arrow, whatever the window under the pointer last set. Taken
// when the Map takes the pointer (the window loses pointer focus, so it can't set another), and
// handed back when the pointer yields (bar, popups) or the Map closes, where Hyprland's own
// pointer handling gives the window under it its cursor again.
void takeMapCursor();
void releaseMapCursor();

}  // namespace omarchy::canvas
