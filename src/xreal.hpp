// SPDX-License-Identifier: BSD-3-Clause
// XREAL glasses as the only display: panel off, ultrawide on, and the mode-change re-plug held.
// The decisions live in xreal_policy.hpp; this is the Hyprland, sysfs and process side.
#pragma once

#include <hyprland/src/plugins/PluginAPI.hpp>

#include <string>

namespace omarchy::canvas {

void installXreal(HANDLE handle);
void removeXreal(HANDLE handle);

// Glasses show on this connector now.
bool xrealGlassesOn(const std::string& connector);
// The glasses are blinking out to change mode, or have just been unplugged: what is on Hyprland's
// FALLBACK output now is on its way to or from them.
bool xrealInTransition();
// The glasses are plugged in and showing (or blinking out to change mode).
// Plugged in: showing, or switched off for the panel while not worn.
bool xrealGlassesConnected();
// Connected, the session unlocked, and worn by xreal-wear's last word; without a watcher, a
// glasses screen lit (not blanked by idle).
bool xrealGlassesInUse();
// One line, with a millisecond clock, in ~/.local/state/omarchy-canvas/xreal-plug.log: what the
// plugin saw from the plug until the glasses were shown. Started afresh at each plug.
void xrealTrace(const std::string& line, bool fresh = false, bool always = false);

}  // namespace omarchy::canvas
