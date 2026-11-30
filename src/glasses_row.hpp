// SPDX-License-Identifier: BSD-3-Clause
// When a canvas workspace's Working mode tiles as a row (working_row.hpp): while it is on XREAL
// glasses. Also the row's settings (plugin:omarchy_canvas:glasses_*, from canvas-glasses.lua) and
// the three-finger swipe that scrolls it.
#pragma once

#include "working_row.hpp"

#include <hyprland/src/plugins/PluginAPI.hpp>

#include <optional>

namespace omarchy::canvas {

row::Settings glassesRowSettings();

// The bar's side widgets beside the clock while glasses are plugged in (`omarchy-canvas bar
// glasses`); the notifications follow it.
bool glassesCenterBar();

// True on glasses, false elsewhere, nullopt to keep what the workspace does now: on Hyprland's
// FALLBACK output while the glasses blink out to change mode, or have just been unplugged.
std::optional<bool> glassesRowWanted(const PHLWORKSPACE& ws);

// Every canvas workspace into or out of row mode, as wanted now.
void syncGlassesRows();
// The same, once the event being handled has finished. Safe from inside Hyprland's layout
// passes; requests made before it runs are folded into one.
void syncGlassesRowsSoon();

void installGlassesRow(HANDLE handle);
void removeGlassesRow();

}  // namespace omarchy::canvas
