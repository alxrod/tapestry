// SPDX-License-Identifier: MIT
// MapSession helpers shared by session.cpp and agent_dialogs.cpp; not for other files.
#pragma once

#include "canvas_algorithm.hpp"
#include "hypr_compat.hpp"
#include "session.hpp"

#include <hyprland/src/layout/algorithm/Algorithm.hpp>
#include <hyprland/src/layout/space/Space.hpp>
#include <hyprland/src/workspace/HLWorkspace.hpp>

#include <optional>

namespace omarchy::canvas {

inline WindowId stableWindowId(PHLWINDOW w) noexcept {
  if (!w) return 0;
  // Non-zero stable identifier across the window's lifetime.
  return static_cast<WindowId>(hc::stableID(w)) + 1u;
}

inline std::optional<WorkspaceId> activeNumberedWorkspaceId(PHLMONITOR mon) noexcept {
  if (!mon || !mon->m_activeWorkspace) return std::nullopt;
  return hc::numberedID(mon->m_activeWorkspace);
}

inline CCanvasAlgorithm* canvasAlgorithmFor(const PHLWORKSPACE& ws) noexcept {
  if (!ws || hc::isSpecial(ws)) return nullptr;
  const auto space = hc::space(ws);
  if (!space || !space->algorithm()) return nullptr;
  return dynamic_cast<CCanvasAlgorithm*>(space->algorithm()->tiledAlgo().get());
}

inline CCanvasAlgorithm* canvasAlgorithmForWindow(const PHLWINDOW& w) noexcept {
  return w ? canvasAlgorithmFor(w->m_workspace) : nullptr;
}

// A mapped window the canvas could tile: not special, floating, pinned or a dialog. Whether it is
// hidden is the caller's question (isCanvasEligibleWindow).
inline bool canvasTileable(const PHLWINDOW& w) noexcept {
  if (!w || !hc::mapped(w)) return false;
  if (w->onSpecialWorkspace()) return false;
  if (hc::isFloating(w)) return false;
  if (hc::pinned(w)) return false;
  if (hc::unmanagedLike(w)) return false;
  return true;
}

// Hyprland refocusing on its own, which must not bring a hidden window into view (onWindowActive).
inline bool automaticFocus(Desktop::eFocusReason reason) noexcept {
  using namespace Desktop;
  return hc::focusReasonIn(reason, {FOCUS_REASON_UNMAP_WINDOW_TILING, FOCUS_REASON_UNMAP_WINDOW_FLOATING,
                                    FOCUS_REASON_UNMAP_GROUPED_WINDOW, FOCUS_REASON_DESKTOP_STATE_CHANGE,
                                    FOCUS_REASON_WORKSPACE_CHANGE, FOCUS_REASON_GHOSTS, FOCUS_REASON_FFM,
                                    FOCUS_REASON_TOGGLE_SPECIAL_WORKSPACE});
}

// How much of `w`'s tile is in view (agent_dialogs.cpp).
std::optional<double> tileShareInView(const PHLWINDOW& w) noexcept;

}  // namespace omarchy::canvas
