// SPDX-License-Identifier: BSD-3-Clause
// Zero-hook Map-only EventBus router for pointer, axis/finger-lift, and Map keys (R10'', R11).
#pragma once

#include <hyprland/src/plugins/PluginAPI.hpp>

namespace omarchy::canvas {

void installMapInput(HANDLE handle);
void removeMapInput();

}  // namespace omarchy::canvas
