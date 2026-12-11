// SPDX-License-Identifier: MIT
// Optional rounded windows on canvas workspaces, in Working mode and in the Map
// (plugin:tapestry:rounding, logical pixels). Off by default: windows keep Hyprland's own
// decoration:rounding, like every other window on the system.
//
// Working mode: right before Hyprland draws a window, the window gets the rounding at the layout's
// priority, the lowest there is, so a window rule's own rounding still wins; off a canvas
// workspace or in fullscreen it is taken away again. The Map draws its cards itself and rounds
// them to the same radius (render_chrome.cpp, render_native.cpp).
#pragma once

#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/plugins/PluginAPI.hpp>

namespace omarchy::canvas {

void installCanvasRounding(HANDLE handle);
// Takes the rounding back from every window that has it.
void removeCanvasRounding();

void applyCanvasRounding(const PHLWINDOW& w);

// The corner radius of a Map card, logical pixels: the canvas rounding, or Hyprland's own
// decoration:rounding when that is larger.
double canvasCornerRadius();

}  // namespace omarchy::canvas
