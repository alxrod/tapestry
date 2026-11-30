// SPDX-License-Identifier: BSD-3-Clause
// A record of every load and unload of the plugin, kept where a Hyprland crash can't erase it:
// ~/.local/state/omarchy-canvas/loads.log. Each line has Hyprland's process ID, the plugin's
// build ID and the address its code was loaded at, so a crash address from coredumpctl can be
// turned into a line of plugin code (README, "When Hyprland crashes").
#pragma once

namespace omarchy::canvas {

// `event` is one word: load, unload-start, unload-done.
void logPluginEvent(const char* event) noexcept;

}  // namespace omarchy::canvas
