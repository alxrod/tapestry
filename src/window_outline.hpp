// SPDX-License-Identifier: MIT
// A window's outline in focus mode (outline::forWindow): Hyprland draws it as the window's own
// border, so its focus fades, window rules and fullscreen go on working. Tapestry only overrides
// its colours, and only here, and adds its label (an agent's name) above it.
#pragma once

#include <hyprland/src/desktop/DesktopTypes.hpp>
#include <hyprland/src/plugins/PluginAPI.hpp>

namespace omarchy::canvas {

// Sets `w`'s border to the outline tapestry wants on it now (the agent ring while an agent holds
// it), or gives the border back to Hyprland. Call after anything that changes what forWindow
// sees; it touches only tapestry's override slot (PRIORITY_LAYOUT), so a window rule's or
// set_prop's colour still wins, and the user's own stays when tapestry's goes.
void applyWindowOutline(const PHLWINDOW& w);

// `handle` is the plugin's: an outline's label is a window decoration it adds. Remove after every
// window's outline has been given back (removeAgentClaims), while the handle is still good.
void installWindowOutline(HANDLE handle);
void removeWindowOutline();

}  // namespace omarchy::canvas
