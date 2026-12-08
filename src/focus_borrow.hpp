// SPDX-License-Identifier: MIT
// Focus borrowing for an agent's hidden keys (canvas-core focus_borrow.h has the rules).
//
// deskpilot's Hyprland plugin carries the keys. When the agent's window belongs to the app the
// user is typing in, it asks this plugin, in-process through `hyprctl tapestry-focus-borrow`:
//
//   check <agent-window> <waited-ms>   whether to send now, borrow now, wait or refuse (JSON)
//   begin <agent-window>                freeze the user's window of that app on a snapshot
//   method <agent-window>               how to send it text: keys, paste (and its chord) or ime
//   refocused                           the user's surface is entered again: thaw once it redrew
//   end                                 thaw now (an aborted borrow)
//   stats                               the borrows and freezes so far (JSON), for measurement
//
// While frozen, renderWindow draws the snapshot in place of the user's window and sends its
// surfaces frame callbacks itself, so the app keeps drawing (and its focus repaint arrives) while
// nothing it draws shows. Hyprland's focus, the active window and its border never change.
#pragma once

#ifndef OMARCHY_CANVAS_HYPRLAND_MINOR
#error "CMake sets OMARCHY_CANVAS_HYPRLAND_MINOR"
#endif

#include <hyprland/src/plugins/PluginAPI.hpp>

#if OMARCHY_CANVAS_HYPRLAND_MINOR >= 57
#include <hyprland/src/render/Renderer.hpp>
#endif

namespace omarchy::canvas {

void installFocusBorrow(HANDLE handle);
void removeFocusBorrow(HANDLE handle);

#if OMARCHY_CANVAS_HYPRLAND_MINOR >= 57
// From the renderWindow hook: true when it drew the frozen snapshot for `w` instead.
bool focusBorrowRenderWindow(Render::CRenderContext& ctx, const PHLWINDOW& w, const PHLMONITOR& mon,
                             Render::eRenderPassMode mode, const Time::steady_tp& now);
#endif

}  // namespace omarchy::canvas
