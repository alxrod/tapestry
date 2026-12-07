// SPDX-License-Identifier: MIT
// XREAL glasses as the only display: panel off, ultrawide on, and the mode-change re-plug held.
// The decisions live in xreal_policy.hpp; this is the Hyprland, sysfs and process side.
#pragma once

#include "xreal_edge_fade.hpp"

#include <hyprland/src/desktop/DesktopTypes.hpp>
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
// Where UI keeps clear of the glasses' edge fade on this monitor (xreal_edge_fade.hpp's safe
// area), in logical px: all 0 on any monitor that isn't showing glasses, or with the fade off.
// Also published for the shell: `hyprctl tapestry-safe-area` and $XDG_RUNTIME_DIR/tapestry/safe-area.json.
xreal::SafeInsets xrealSafeArea(const PHLMONITOR& mon);
// One line, with a millisecond clock, in ~/.local/state/tapestry/xreal-plug.log: what the
// plugin saw from the plug until the glasses were shown. Started afresh at each plug.
void xrealTrace(const std::string& line, bool fresh = false, bool always = false);

}  // namespace omarchy::canvas
