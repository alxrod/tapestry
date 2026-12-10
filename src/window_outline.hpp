// SPDX-License-Identifier: MIT
// A window's outline in focus mode (outline::forWindow): Hyprland draws it as the window's own
// border, so its focus fades, window rules and fullscreen go on working. Tapestry only overrides
// its colours, and only here.
#pragma once

#include <hyprland/src/desktop/DesktopTypes.hpp>

namespace omarchy::canvas {

// Sets `w`'s border to the outline tapestry wants on it now (the agent ring while an agent holds
// it), or gives the border back to Hyprland. Call after anything that changes what forWindow
// sees; it touches only tapestry's override slot (PRIORITY_LAYOUT), so a window rule's or
// set_prop's colour still wins, and the user's own stays when tapestry's goes.
void applyWindowOutline(const PHLWINDOW& w);

}  // namespace omarchy::canvas
