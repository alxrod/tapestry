// SPDX-License-Identifier: BSD-3-Clause
// Lua plugin functions (addLuaFunction), Socket1 hyprctl commands, and addConfigValueV2 options (R9'').
#pragma once

#include <hyprland/src/plugins/PluginAPI.hpp>

namespace omarchy::canvas {

void installDispatch(HANDLE handle);
void removeDispatch(HANDLE handle);
void syncThemeFromConfig() noexcept;

}  // namespace omarchy::canvas
