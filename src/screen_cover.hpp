// SPDX-License-Identifier: MIT
// The screen cover: a switch between glasses and laptop (theme, bar, ground and rows all change,
// each on its own clock) happens under a still picture of every screen as it was, which then
// fades into the finished result. No in-between state shows.
// Hyprland 0.57 and later; on 0.56 a switch runs uncovered.
#pragma once

#include <hyprland/src/plugins/PluginAPI.hpp>

#include <functional>
#include <string>
#include <vector>

namespace omarchy::canvas {

void installScreenCover(HANDLE handle);
void removeScreenCover(HANDLE handle);

// Captures every showing screen, then runs `change` under the captured frames. The cover lifts
// once whatever `change` started with releasingCover has finished, or at once if it started
// nothing. Runs `change` straight away when nothing can be captured.
void coverThen(std::function<void()> change);

// `argv` as a command that lifts the cover being held when it exits; unchanged without a cover.
std::vector<std::string> releasingCover(std::vector<std::string> argv);

}  // namespace omarchy::canvas
