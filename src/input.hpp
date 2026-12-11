// SPDX-License-Identifier: MIT
// Zero-hook Map-only EventBus router for pointer, axis/finger-lift, and Map keys.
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

// A Map closed: presses held back after a click entered a window group count again.
void resetMapPresses();

// Whether `mon`'s open Map has the pointer at `pos` (global): false wherever a press there would
// not be the Map's (the bar, a dialog or popup above the Map, a pointer grab, a drag-and-drop,
// another monitor). The breadcrumb lights a link only where it does.
bool mapHasPointerAt(Vector2D pos, PHLMONITOR mon);

}  // namespace omarchy::canvas
