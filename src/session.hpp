// SPDX-License-Identifier: BSD-3-Clause
// Per-workspace MapSession on `canvas` layout workspaces, working-set hide/show,
// RENDER_PRE/POST loop, and polite close (R8'').
#pragma once

#include "working_set.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/desktop/view/WLSurface.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/plugins/PluginAPI.hpp>
#include <hyprland/src/render/Context.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace omarchy::canvas {

struct CanvasTheme {
  uint32_t map_bg = 0x121110FFu;
  uint32_t map_dot = 0x2F2B28FFu;
  uint32_t titlebar_bg = 0x24283BFFu;
  uint32_t titlebar_fg = 0xC0CAF5FFu;
};

struct MonitorMapFrame {
  WorkspaceId workspace_id = 0;
  holodesk::canvas::Bounds draw_box;
  holodesk::canvas::Bounds map_viewport;
  holodesk::canvas::Presentation presentation;
  double camera_x = 0.0;
  double camera_y = 0.0;
  bool drawn_this_frame = false;
  bool needs_next_frame = false;
  bool valid = false;
};

class MapSession {
 public:
  void install(HANDLE handle);
  void uninstall();

  // A workspace is a canvas workspace exactly when its tiled layout is `canvas`.
  bool isCanvasWorkspace(WorkspaceId ws_id) const noexcept;
  bool isHiddenByCanvas(PHLWINDOW w) const noexcept;

  // Map controls (called by dispatch.cpp / input.cpp).
  bool toggleMap(PHLMONITOR mon = nullptr);
  bool openMap(PHLMONITOR mon = nullptr);
  bool closeMap(PHLMONITOR mon = nullptr);
  bool performAction(const std::string& action, PHLMONITOR mon = nullptr);
  std::string statusJson() const;

  // Queries for hooks, input router, and renderers.
  bool anyMapOpen() const noexcept;
  bool isMapOpenOn(PHLMONITOR mon) const noexcept;
  bool isWindowManagedInMap(PHLWINDOW w, PHLMONITOR mon) const noexcept;
  bool isCanvasEligibleWindow(PHLWINDOW w) const noexcept;
  PHLMONITOR mapMonitorForWindow(PHLWINDOW w) const noexcept;
  PHLWINDOW findWindowById(WindowId id) const noexcept;
  WorkspaceCanvasState* activeMapStateForMonitor(PHLMONITOR mon) noexcept;
  const MonitorMapFrame* cachedFrame(PHLMONITOR mon) const noexcept;

  // Map-mode interaction helpers called by input.cpp.
  double nowMs() const noexcept;
  void onMapInputMutated(PHLMONITOR mon, WorkspaceCanvasState& state, double now);
  void applyWorkingSetDiff(WorkspaceId ws_id, PHLMONITOR mon, const WorkingSetDiff& diff);
  void damageMapViewport(PHLMONITOR mon);
  void damageNativeSurfaceInMap(PHLMONITOR mon, PHLWINDOW w, SP<Desktop::View::CWLSurface> hl,
                                SP<CWLSurfaceResource> surface);

  // Theme config owned by dispatch.cpp via addConfigValueV2.
  CanvasTheme& theme() noexcept { return theme_; }
  const CanvasTheme& theme() const noexcept { return theme_; }

  // Helper to compute monitor working area excluding reserved bar insets (global & local).
  static holodesk::canvas::Bounds workingAreaLocal(PHLMONITOR mon) noexcept;
  static holodesk::canvas::Bounds workingAreaGlobal(PHLMONITOR mon) noexcept;

 private:
  void onWindowOpen(PHLWINDOW w);
  void onWindowClose(PHLWINDOW w);
  void onWindowMoveToWorkspace(PHLWINDOW w, PHLWORKSPACE ws);
  void onWindowFloating(PHLWINDOW w);
  void onWindowActive(PHLWINDOW w);
  void onWorkspaceActive(PHLWORKSPACE ws);
  void onWindowFullscreen(PHLWINDOW w);
  void onMonitorRemoved(PHLMONITOR mon);
  void onRenderStage(Event::SRenderStageEvent event);

  void adoptWorkspaceWindows(WorkspaceId ws_id, PHLMONITOR mon, double now);
  void attachWorkspaceIdListener(PHLWORKSPACE ws);
  void handleWorkspaceIdChanged(PHLWORKSPACE ws, WorkspaceId old_id);
  PHLWORKSPACE findNumberedWorkspace(WorkspaceId ws_id) const;
  void hideWindow(PHLWINDOW w);
  void showWindow(PHLWINDOW w);
  void refreshMonitor(PHLMONITOR mon);
  void politeCloseWindow(PHLWINDOW w);
  void resolveX11CloseHelpers();

  HANDLE handle_ = nullptr;
  WorkspaceCanvasManager manager_;
  CanvasTheme theme_;
  std::map<WindowId, PHLWINDOWREF> windows_by_id_;
  std::map<Monitor::CMonitor*, MonitorMapFrame> frames_;
  std::map<Workspace::CHLWorkspace*, std::pair<WorkspaceId, CHyprSignalListener>> ws_id_listeners_;
  std::vector<CHyprSignalListener> listeners_;
  uint64_t pending_monitor_reconcile_seq_ = 0;

  // Resolved via HyprlandAPI::findFunctionsByName (0 hooks) for polite X11 WM_DELETE_WINDOW close.
  void* xwm_window_for_xid_ = nullptr;
  void* xwm_send_wm_message_ = nullptr;
};

extern MapSession g_session;

}  // namespace omarchy::canvas
