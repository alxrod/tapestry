// SPDX-License-Identifier: BSD-3-Clause
// MapSession implementation: per-workspace CanvasEngines on `canvas` layout workspaces,
// working-set hide/show through CCanvasAlgorithm, the RENDER_PRE/RENDER_PRE_WINDOWS/RENDER_POST
// frame loop, and polite Wayland/X11 close (R8'').

#include "session.hpp"
#include "canvas_algorithm.hpp"
#include "dot_ground.hpp"
#include "render_chrome.hpp"
#include "render_native.hpp"

#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/desktop/state/GlobalWindowController.hpp>
#include <hyprland/src/desktop/state/WindowState.hpp>
#include <hyprland/src/desktop/view/window/WindowPresentation.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/managers/SessionLockManager.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/managers/fullscreen/FullscreenController.hpp>
#include <hyprland/src/managers/input/InputManager.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/state/MonitorState.hpp>
#include <hyprland/src/state/WorkspaceState.hpp>
#include <hyprland/src/layout/algorithm/Algorithm.hpp>
#include <hyprland/src/layout/space/Space.hpp>
#include <hyprland/src/workspace/HLWorkspace.hpp>
#ifndef NO_XWAYLAND
#include <hyprland/src/xwayland/XWayland.hpp>
#include <hyprland/src/xwayland/XSurface.hpp>
#include <hyprland/src/xwayland/XWM.hpp>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>

namespace omarchy::canvas {

MapSession g_session;

namespace {

WindowId stableWindowId(PHLWINDOW w) noexcept {
  if (!w) return 0;
  // Non-zero stable identifier across the window's lifetime.
  return static_cast<WindowId>(w->metadata().stableID()) + 1u;
}

PHLMONITOR focusedMonitor() noexcept {
  if (Desktop::focusState()) {
    if (auto mon = Desktop::focusState()->monitor()) return mon;
  }
  if (State::monitorState() && !State::monitorState()->monitors().empty()) {
    return State::monitorState()->monitors().front();
  }
  return nullptr;
}

std::optional<WorkspaceId> activeNumberedWorkspaceId(PHLMONITOR mon) noexcept {
  if (!mon || !mon->m_activeWorkspace) return std::nullopt;
  return mon->m_activeWorkspace->numberedID();
}

CCanvasAlgorithm* canvasAlgorithmFor(const PHLWORKSPACE& ws) noexcept {
  if (!ws || ws->type() == Workspace::eWorkspaceType::SPECIAL) return nullptr;
  const auto space = ws->space();
  if (!space || !space->algorithm()) return nullptr;
  return dynamic_cast<CCanvasAlgorithm*>(space->algorithm()->tiledAlgo().get());
}

CCanvasAlgorithm* canvasAlgorithmForWindow(const PHLWINDOW& w) noexcept {
  return w ? canvasAlgorithmFor(w->m_workspace) : nullptr;
}

bool monitorYieldsMap(PHLMONITOR mon) noexcept {
  if (!mon || !mon->m_enabled || mon->isMirror() || !mon->m_dpmsStatus) return true;
  if (g_pSessionLockManager && g_pSessionLockManager->isSessionLocked()) return true;
  if (Fullscreen::controller() && Fullscreen::controller()->getFullscreenWindow(mon)) return true;
  return false;
}

}  // namespace

double MapSession::nowMs() const noexcept {
  using Clock = std::chrono::steady_clock;
  const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                      Clock::now().time_since_epoch())
                      .count();
  return static_cast<double>(ns) * 1e-6;
}

holodesk::canvas::Bounds MapSession::workingAreaLocal(PHLMONITOR mon) noexcept {
  if (!mon) return {0, 0, 1920, 1080};
  const auto logical = mon->logicalBox();
  const auto& res = mon->m_reservedArea;
  const double x = res.left();
  const double y = res.top();
  const double w = std::max(1.0, logical.w - res.left() - res.right());
  const double h = std::max(1.0, logical.h - res.top() - res.bottom());
  return {x, y, w, h};
}

holodesk::canvas::Bounds MapSession::workingAreaGlobal(PHLMONITOR mon) noexcept {
  if (!mon) return {0, 0, 1920, 1080};
  auto b = workingAreaLocal(mon);
  b.x += mon->m_position.x;
  b.y += mon->m_position.y;
  return b;
}

bool MapSession::isCanvasEligibleWindow(PHLWINDOW w) const noexcept {
  if (!w || !w->mapped()) return false;
  if (w->isHidden() && !isHiddenByCanvas(w)) return false;  // e.g. swallowed or inactive group member
  if (w->onSpecialWorkspace()) return false;
  if (w->isFloating()) return false;
  if (w->m_state & Desktop::View::WINDOW_STATE_PINNED) return false;
  const auto traits = w->backend().traits();
  if (traits.overrideRedirect || traits.modal || traits.transient) return false;
  return true;
}

bool MapSession::isHiddenByCanvas(PHLWINDOW w) const noexcept {
  const auto* algo = canvasAlgorithmForWindow(w);
  return algo && w->layoutTarget() && algo->isHiddenByCanvas(w->layoutTarget());
}

bool MapSession::isCanvasWorkspace(WorkspaceId ws_id) const noexcept {
  return canvasAlgorithmFor(findNumberedWorkspace(ws_id)) != nullptr;
}

void MapSession::resolveX11CloseHelpers() {
#ifndef NO_XWAYLAND
  auto findUnique = [&](const std::string& qualified) -> void* {
    auto matches =
        HyprlandAPI::findFunctionsByName(handle_, qualified.substr(qualified.rfind(':') + 1));
    std::erase_if(matches, [&](const auto& m) {
      return !m.demangled.starts_with(qualified + "(");
    });
    return matches.size() == 1 ? matches[0].address : nullptr;
  };
  xwm_window_for_xid_ = findUnique("CXWM::windowForXID");
  xwm_send_wm_message_ = findUnique("CXWM::sendWMMessage");
#endif
}

void MapSession::install(HANDLE handle) {
  handle_ = handle;
  resolveX11CloseHelpers();

  auto& ev = Event::bus()->m_events;
  listeners_.push_back(ev.window.open.listen([this](PHLWINDOW w) { onWindowOpen(w); }));
  listeners_.push_back(ev.window.close.listen([this](PHLWINDOW w) { onWindowClose(w); }));
  listeners_.push_back(ev.window.moveToWorkspace.listen(
      [this](PHLWINDOW w, PHLWORKSPACE ws) { onWindowMoveToWorkspace(w, ws); }));
  listeners_.push_back(ev.window.floating.listen([this](PHLWINDOW w) { onWindowFloating(w); }));
  listeners_.push_back(
      ev.window.fullscreen.listen([this](PHLWINDOW w) { onWindowFullscreen(w); }));
  listeners_.push_back(ev.window.active.listen(
      [this](PHLWINDOW w, Desktop::eFocusReason) { onWindowActive(w); }));
  listeners_.push_back(
      ev.workspace.active.listen([this](PHLWORKSPACE ws) { onWorkspaceActive(ws); }));
  listeners_.push_back(
      ev.monitor.removed.listen([this](PHLMONITOR mon) { onMonitorRemoved(mon); }));
  listeners_.push_back(
      ev.render.stage.listen([this](Event::SRenderStageEvent e) { onRenderStage(e); }));
}

void MapSession::uninstall() {
  if (pending_monitor_reconcile_seq_ != 0 && g_pEventLoopManager) {
    g_pEventLoopManager->removeDoLater(pending_monitor_reconcile_seq_);
    pending_monitor_reconcile_seq_ = 0;
  }

  // Hidden windows need nothing here: unregistering the canvas layout swaps each canvas
  // workspace back to dwindle, and CAlgorithm::updateTiledAlgo unhides every target.
  manager_.states().clear();

  listeners_.clear();
  ws_id_listeners_.clear();
  frames_.clear();
  windows_by_id_.clear();
}

PHLWORKSPACE MapSession::findNumberedWorkspace(WorkspaceId ws_id) const {
  if (!State::workspaceState()) return nullptr;
  for (const auto& ws : State::workspaceState()->workspacesCopy()) {
    if (ws && ws->numberedID() == ws_id) return ws;
  }
  return nullptr;
}

void MapSession::attachWorkspaceIdListener(PHLWORKSPACE ws) {
  if (!ws) return;
  const auto id = ws->numberedID();
  if (!id) return;
  if (ws_id_listeners_.contains(ws.get())) return;
  WP<Workspace::CHLWorkspace> weak_ws = ws;
  ws_id_listeners_.emplace(
      ws.get(),
      std::pair{
          *id,
          ws->m_events.idChanged.listen([this, weak_ws]() {
            if (auto locked = weak_ws.lock()) {
              const auto it = ws_id_listeners_.find(locked.get());
              if (it != ws_id_listeners_.end()) {
                const WorkspaceId old_id = it->second.first;
                handleWorkspaceIdChanged(locked, old_id);
              }
            }
          }),
      });
}

void MapSession::handleWorkspaceIdChanged(PHLWORKSPACE ws, WorkspaceId old_id) {
  if (!ws) return;
  const auto new_id_opt = ws->numberedID();
  if (!new_id_opt || *new_id_opt == old_id) return;
  const WorkspaceId new_id = *new_id_opt;

  if (auto it = ws_id_listeners_.find(ws.get()); it != ws_id_listeners_.end()) {
    it->second.first = new_id;
  }

  manager_.renameWorkspace(old_id, new_id);
}

void MapSession::adoptWorkspaceWindows(WorkspaceId ws_id, PHLMONITOR mon, double now) {
  auto& state = manager_.ensureState(ws_id, workingAreaLocal(mon));
  if (auto ws = findNumberedWorkspace(ws_id)) attachWorkspaceIdListener(ws);

  if (!Desktop::windowState()) return;
  for (const auto& w : Desktop::windowState()->windows()) {
    if (!w || !w->mapped() || !w->m_workspace) continue;
    if (w->m_workspace->numberedID() != ws_id || !isCanvasEligibleWindow(w)) continue;
    const WindowId wid = stableWindowId(w);
    windows_by_id_[wid] = w;
    state.admitWindow(wid, /*tiled=*/!isHiddenByCanvas(w), now);
  }
}

void MapSession::hideWindow(PHLWINDOW w) {
  if (auto* algo = canvasAlgorithmForWindow(w); algo && w->layoutTarget()) {
    algo->hide(w->layoutTarget());
  }
}

void MapSession::showWindow(PHLWINDOW w) {
  if (auto* algo = canvasAlgorithmForWindow(w); algo && w->layoutTarget()) {
    algo->show(w->layoutTarget());
  }
}

void MapSession::refreshMonitor(PHLMONITOR mon) {
  if (!mon) return;
  frames_.erase(mon.get());
  mon->recheckSolitary();
  if (g_pHyprRenderer) g_pHyprRenderer->damageBox(mon->logicalBox());
}

void MapSession::applyWorkingSetDiff(WorkspaceId /*ws_id*/, PHLMONITOR mon,
                                     const WorkingSetDiff& diff) {
  if (!diff.selection_committed) return;
  // Show before hiding so dwindle never passes through an empty workspace.
  for (WindowId wid : diff.to_show) {
    if (auto w = findWindowById(wid)) showWindow(w);
  }
  for (WindowId wid : diff.to_hide) {
    if (auto w = findWindowById(wid)) hideWindow(w);
  }
  // Focus the first selected window in stock dwindle.
  if (!diff.selected.empty() && Desktop::focusState()) {
    if (auto w = findWindowById(diff.selected.front())) {
      Desktop::focusState()->fullWindowFocus(w, Desktop::FOCUS_REASON_CLICK);
    }
  }
  refreshMonitor(mon);
  if (g_pInputManager) g_pInputManager->simulateMouseMovement();
}

bool MapSession::openMap(PHLMONITOR mon) {
  if (!mon) mon = focusedMonitor();
  if (!mon || monitorYieldsMap(mon)) return false;
  const auto ws_id_opt = activeNumberedWorkspaceId(mon);
  if (!ws_id_opt) return false;
  if (!isCanvasWorkspace(*ws_id_opt)) {
    manager_.eraseWorkspace(*ws_id_opt);  // the workspace left the canvas layout
    return false;
  }

  const WorkspaceId ws_id = *ws_id_opt;
  const double now = nowMs();
  adoptWorkspaceWindows(ws_id, mon, now);
  auto* st = manager_.findState(ws_id);
  if (!st) return false;

  st->engine().SetViewport(workingAreaLocal(mon), now);
  st->setMapOpen(true);

  // Clear keyboard focus off dwindle windows while Map is open (never stealing qconsole/dialogs).
  if (Desktop::focusState()) {
    auto focused = Desktop::focusState()->window();
    if (!focused || isCanvasEligibleWindow(focused)) {
      Desktop::focusState()->fullWindowFocus(nullptr, Desktop::FOCUS_REASON_NEW_WINDOW);
    }
  }

  mon->recheckSolitary();
  damageMapViewport(mon);
  mon->scheduleFrame(Aquamarine::IOutput::AQ_SCHEDULE_ANIMATION);
  return true;
}

bool MapSession::closeMap(PHLMONITOR mon) {
  if (!mon) mon = focusedMonitor();
  if (!mon) return false;
  auto* st = activeMapStateForMonitor(mon);
  if (!st || !st->mapOpen()) return false;

  const double now = nowMs();
  st->engine().Cancel(now);
  st->engine().Deactivate(now);
  st->setMapOpen(false);
  frames_.erase(mon.get());

  // Restore focus to an active dwindle window on this workspace if nothing non-canvas holds focus.
  if (Desktop::focusState() && !Desktop::focusState()->window() && !st->activeWindows().empty()) {
    if (auto w = findWindowById(*st->activeWindows().begin())) {
      Desktop::focusState()->fullWindowFocus(w, Desktop::FOCUS_REASON_NEW_WINDOW);
    }
  }

  mon->recheckSolitary();
  if (g_pHyprRenderer) g_pHyprRenderer->damageBox(mon->logicalBox());
  if (g_pInputManager) g_pInputManager->simulateMouseMovement();
  return true;
}

bool MapSession::toggleMap(PHLMONITOR mon) {
  if (!mon) mon = focusedMonitor();
  if (!mon) return false;
  return isMapOpenOn(mon) ? closeMap(mon) : openMap(mon);
}

bool MapSession::performAction(const std::string& action, PHLMONITOR mon) {
  if (!mon) mon = focusedMonitor();
  if (!mon) return false;
  auto* st = activeMapStateForMonitor(mon);
  if (!st || !st->mapOpen()) return false;

  const double now = nowMs();
  if (action == "undo") {
    st->engine().Perform(holodesk::canvas::Action::kUndo, now);
  } else if (action == "redo") {
    st->engine().Perform(holodesk::canvas::Action::kRedo, now);
  } else if (action == "next-stack") {
    const WindowId old_top = st->engine().active_window();
    st->engine().Perform(holodesk::canvas::Action::kNextStack, now);
    const WindowId new_top = st->engine().active_window();
    const auto promo = st->promoteStackTop(old_top, new_top);
    if (promo.selection_committed) {
      for (WindowId wid : promo.to_show) {
        if (auto w = findWindowById(wid)) showWindow(w);
      }
      for (WindowId wid : promo.to_hide) {
        if (auto w = findWindowById(wid)) hideWindow(w);
      }
    }
  } else if (action == "close") {
    st->engine().Perform(holodesk::canvas::Action::kClose, now);
  } else {
    return false;
  }

  onMapInputMutated(mon, *st, now);
  return true;
}

void MapSession::onMapInputMutated(PHLMONITOR mon, WorkspaceCanvasState& state, double now) {
  if (!mon) return;
  for (WindowId wid : state.takeCloseEffects()) {
    if (auto w = findWindowById(wid)) politeCloseWindow(w);
  }
  const auto ws_id = activeNumberedWorkspaceId(mon);
  if (ws_id) {
    const auto diff = state.consumeMapSelectionIfReady(now);
    if (diff.selection_committed) {
      applyWorkingSetDiff(*ws_id, mon, diff);
      return;
    }
  }
  damageMapViewport(mon);
  mon->scheduleFrame(Aquamarine::IOutput::AQ_SCHEDULE_ANIMATION);
}

void MapSession::politeCloseWindow(PHLWINDOW w) {
  if (!w || !w->mapped()) return;
  if (!w->backend().isX11()) {
    w->backend().close();
    return;
  }
#ifndef NO_XWAYLAND
  // Never fall through to CX11Backend::close()'s xcb_kill_client fallback.
  if (!g_pXWayland || !g_pXWayland->m_wm || !xwm_window_for_xid_ || !xwm_send_wm_message_) return;
  using FindFn = SP<CXWaylandSurface> (*)(CXWM*, xcb_window_t);
  using SendFn = void (*)(CXWM*, SP<CXWaylandSurface>, xcb_client_message_data_t*, uint32_t);
  auto surf = reinterpret_cast<FindFn>(xwm_window_for_xid_)(
      g_pXWayland->m_wm.get(), static_cast<xcb_window_t>(w->backend().clientID().id));
  if (!surf) return;
  const auto wm_delete = HYPRATOMS.at("WM_DELETE_WINDOW");
  if (std::ranges::find(surf->m_protocols, wm_delete) == surf->m_protocols.end()) return;
  xcb_client_message_data_t msg{};
  msg.data32[0] = wm_delete;
  msg.data32[1] = XCB_CURRENT_TIME;
  reinterpret_cast<SendFn>(xwm_send_wm_message_)(g_pXWayland->m_wm.get(), surf, &msg,
                                                 XCB_EVENT_MASK_NO_EVENT);
#endif
}

bool MapSession::anyMapOpen() const noexcept {
  for (const auto& [_, st] : manager_.states()) {
    if (st.mapOpen()) return true;
  }
  return false;
}

bool MapSession::isMapOpenOn(PHLMONITOR mon) const noexcept {
  if (!mon || monitorYieldsMap(mon)) return false;
  const auto ws_id = activeNumberedWorkspaceId(mon);
  if (!ws_id) return false;
  const auto* st = manager_.findState(*ws_id);
  return st && st->mapOpen();
}

WorkspaceCanvasState* MapSession::activeMapStateForMonitor(PHLMONITOR mon) noexcept {
  if (!mon) return nullptr;
  const auto ws_id = activeNumberedWorkspaceId(mon);
  if (!ws_id) return nullptr;
  return manager_.findState(*ws_id);
}

const MonitorMapFrame* MapSession::cachedFrame(PHLMONITOR mon) const noexcept {
  if (!mon) return nullptr;
  const auto it = frames_.find(mon.get());
  return (it != frames_.end() && it->second.valid) ? &it->second : nullptr;
}

PHLWINDOW MapSession::findWindowById(WindowId id) const noexcept {
  const auto it = windows_by_id_.find(id);
  return it == windows_by_id_.end() ? nullptr : it->second.lock();
}

bool MapSession::isWindowManagedInMap(PHLWINDOW w, PHLMONITOR mon) const noexcept {
  if (!w || !mon) return false;
  const auto ws_id = activeNumberedWorkspaceId(mon);
  if (!ws_id) return false;
  const auto* st = manager_.findState(*ws_id);
  return st && st->mapOpen() && st->ownsWindow(stableWindowId(w));
}

PHLMONITOR MapSession::mapMonitorForWindow(PHLWINDOW w) const noexcept {
  if (!w || !State::monitorState()) return nullptr;
  const WindowId wid = stableWindowId(w);
  for (const auto& mon : State::monitorState()->monitors()) {
    if (!isMapOpenOn(mon)) continue;
    const auto ws_id = activeNumberedWorkspaceId(mon);
    if (!ws_id) continue;
    if (const auto* st = manager_.findState(*ws_id); st && st->ownsWindow(wid)) return mon;
  }
  return nullptr;
}

void MapSession::damageMapViewport(PHLMONITOR mon) {
  if (!mon || !g_pHyprRenderer) return;
  const auto b = workingAreaLocal(mon);
  CBox px{b.x, b.y, b.width, b.height};
  px.scale(mon->m_scale).round();
  mon->addDamage(px);
}

void MapSession::damageNativeSurfaceInMap(PHLMONITOR mon, PHLWINDOW w,
                                          SP<Desktop::View::CWLSurface> hl,
                                          SP<CWLSurfaceResource> surface) {
  if (!mon || !w || !hl || !surface) return;
  const auto* frame = cachedFrame(mon);
  if (!frame) {
    damageMapViewport(mon);
    return;
  }
  const WindowId wid = stableWindowId(w);
  for (const auto& card : frame->presentation.cards) {
    if (card.window != wid) continue;
    CBox box{card.hits.content.x, card.hits.content.y, card.hits.content.width,
             card.hits.content.height};
    box.scale(mon->m_scale).round();
    mon->addDamage(box);
    return;
  }
}

void MapSession::onWindowOpen(PHLWINDOW w) {
  if (!w || !w->m_workspace || !isCanvasEligibleWindow(w)) return;
  const auto ws_id = w->m_workspace->numberedID();
  if (!ws_id || !isCanvasWorkspace(*ws_id)) return;
  const double now = nowMs();
  const WindowId wid = stableWindowId(w);
  windows_by_id_[wid] = w;
  auto& st = manager_.ensureState(*ws_id, workingAreaLocal(w->m_monitor.lock()));
  attachWorkspaceIdListener(w->m_workspace);
  st.admitWindow(wid, /*tiled=*/true, now);
  if (st.mapOpen()) {
    if (auto mon = w->m_monitor.lock()) damageMapViewport(mon);
  }
}

void MapSession::onWindowClose(PHLWINDOW w) {
  if (!w) return;
  const WindowId wid = stableWindowId(w);
  windows_by_id_.erase(wid);
  const auto owning = manager_.workspaceOwningWindow(wid);
  if (!owning) return;
  auto* st = manager_.findState(*owning);
  if (!st) return;

  const auto outcome = st->removeWindow(wid, nowMs());
  if (outcome.should_auto_open_map) {
    PHLMONITOR mon = w->m_monitor.lock();
    if (!mon) mon = focusedMonitor();
    if (mon && activeNumberedWorkspaceId(mon) == *owning) {
      openMap(mon);
    }
  } else if (st->mapOpen()) {
    if (auto mon = w->m_monitor.lock()) damageMapViewport(mon);
  }
}

void MapSession::onWindowMoveToWorkspace(PHLWINDOW w, PHLWORKSPACE dst_ws) {
  if (!w) return;
  const WindowId wid = stableWindowId(w);
  const double now = nowMs();

  if (const auto prev_ws = manager_.workspaceOwningWindow(wid)) {
    const auto dst_nid = dst_ws ? dst_ws->numberedID() : std::nullopt;
    if (dst_nid != prev_ws) {
      if (auto* prev = manager_.findState(*prev_ws)) {
        const auto rem = prev->removeWindow(wid, now);
        if (rem.should_auto_open_map) {
          if (auto mon = focusedMonitor(); mon && activeNumberedWorkspaceId(mon) == *prev_ws) {
            openMap(mon);
          }
        }
      }
    }
  }

  if (dst_ws && isCanvasEligibleWindow(w)) {
    if (const auto dst_nid = dst_ws->numberedID(); dst_nid && isCanvasWorkspace(*dst_nid)) {
      windows_by_id_[wid] = w;
      auto& st = manager_.ensureState(*dst_nid, workingAreaLocal(w->m_monitor.lock()));
      attachWorkspaceIdListener(dst_ws);
      st.admitWindow(wid, /*tiled=*/true, now);
    }
  }
}

void MapSession::onWindowFloating(PHLWINDOW w) {
  if (!w || !w->m_workspace) return;
  const WindowId wid = stableWindowId(w);
  const double now = nowMs();
  if (w->isFloating()) {
    if (const auto owning = manager_.workspaceOwningWindow(wid)) {
      if (auto* st = manager_.findState(*owning)) st->removeWindow(wid, now);
    }
  } else if (isCanvasEligibleWindow(w)) {
    if (const auto nid = w->m_workspace->numberedID(); nid && isCanvasWorkspace(*nid)) {
      windows_by_id_[wid] = w;
      auto& st = manager_.ensureState(*nid, workingAreaLocal(w->m_monitor.lock()));
      st.admitWindow(wid, /*tiled=*/true, now);
    }
  }
}

// Focus can land on a hidden window (an app activating itself, a notification click, or
// keyboard cycling across workspaces). Bring it into the tiled working set instead of
// leaving an invisible window focused.
void MapSession::onWindowActive(PHLWINDOW w) {
  if (!w || !isHiddenByCanvas(w)) return;
  const auto owning = manager_.workspaceOwningWindow(stableWindowId(w));
  if (auto* st = owning ? manager_.findState(*owning) : nullptr) st->markShown(stableWindowId(w));
  showWindow(w);
  if (auto mon = w->m_monitor.lock()) {
    if (isMapOpenOn(mon)) closeMap(mon);
    refreshMonitor(mon);
  }
}

void MapSession::onWorkspaceActive(PHLWORKSPACE /*ws*/) {
  if (!State::monitorState()) return;
  for (const auto& mon : State::monitorState()->monitors()) {
    if (mon && g_pHyprRenderer && isMapOpenOn(mon)) {
      damageMapViewport(mon);
      mon->scheduleFrame(Aquamarine::IOutput::AQ_SCHEDULE_ANIMATION);
    }
  }
}

void MapSession::onWindowFullscreen(PHLWINDOW w) {
  if (!w) return;
  if (auto mon = w->m_monitor.lock()) {
    mon->recheckSolitary();
    if (g_pHyprRenderer) g_pHyprRenderer->damageBox(mon->logicalBox());
  }
}

void MapSession::onMonitorRemoved(PHLMONITOR mon) {
  if (mon) frames_.erase(mon.get());
  if (!g_pEventLoopManager) return;
  if (pending_monitor_reconcile_seq_ != 0) {
    g_pEventLoopManager->removeDoLater(pending_monitor_reconcile_seq_);
  }
  pending_monitor_reconcile_seq_ = g_pEventLoopManager->doLater([this]() {
    pending_monitor_reconcile_seq_ = 0;
    if (!State::monitorState()) return;
    for (const auto& m : State::monitorState()->monitors()) {
      if (m && isMapOpenOn(m)) {
        if (auto* st = activeMapStateForMonitor(m)) {
          st->engine().SetViewport(workingAreaLocal(m), nowMs());
          damageMapViewport(m);
        }
      }
    }
  });
}

void MapSession::onRenderStage(Event::SRenderStageEvent event) {
  auto mon = event.monitor;
  if (!mon) return;

  if (event.stage == RENDER_PRE) {
    auto& frame = frames_[mon.get()];
    frame.drawn_this_frame = false;
    frame.needs_next_frame = false;
    if (!isMapOpenOn(mon)) {
      frame.valid = false;
      return;
    }
    const auto ws_id = activeNumberedWorkspaceId(mon);
    auto* st = ws_id ? manager_.findState(*ws_id) : nullptr;
    if (st && !isCanvasWorkspace(*ws_id)) {
      // SUPER+L moved this workspace to another layout; Hyprland already unhid its windows.
      manager_.eraseWorkspace(*ws_id);
      st = nullptr;
      refreshMonitor(mon);
    }
    if (!st || !st->mapOpen()) {
      frame.valid = false;
      return;
    }

    const double now = nowMs();
    const auto draw_box = workingAreaLocal(mon);
    st->engine().SetViewport(draw_box, now);
    st->engine().Tick(now);

    const auto next_pres = st->engine().Project(now);
    const auto map_vp =
        holodesk::canvas::AllocateCanvasViewport(draw_box, holodesk::canvas::Mode::kMap).bounds;
    const auto motion_frame = st->engine().Present(now);
    const double cam_x = motion_frame.camera ? motion_frame.camera->position.x
                                             : st->engine().layout().camera_x;
    const double cam_y = motion_frame.camera ? motion_frame.camera->position.y
                                             : st->engine().layout().camera_y;

    const bool camera_moved =
        !frame.valid || frame.workspace_id != *ws_id ||
        std::abs(frame.camera_x - cam_x) > 1e-4 || std::abs(frame.camera_y - cam_y) > 1e-4;
    const bool cards_changed =
        !frame.valid || frame.presentation.cards.size() != next_pres.cards.size() ||
        frame.presentation.selection_box != next_pres.selection_box ||
        frame.presentation.drop.zone != next_pres.drop.zone;

    frame.workspace_id = *ws_id;
    frame.draw_box = draw_box;
    frame.map_viewport = map_vp;
    frame.presentation = next_pres;
    frame.camera_x = cam_x;
    frame.camera_y = cam_y;
    frame.needs_next_frame = st->engine().animating(now);
    frame.valid = true;

    // Add damage BEFORE beginRender() snapshots m_damage so animating frames never stall!
    if (camera_moved || cards_changed || frame.needs_next_frame) {
      damageMapViewport(mon);
    }
    return;
  }

  if (event.stage == RENDER_PRE_WINDOWS) {
    if (!event.context) return;
    auto& ctx = event.context->get();
    if (ctx.m_mode != Render::RENDER_MODE_NORMAL) return;
    auto it = frames_.find(mon.get());
    if (it == frames_.end() || !it->second.valid || it->second.drawn_this_frame) return;
    if (!isMapOpenOn(mon)) return;

    it->second.drawn_this_frame = true;
    auto* st = manager_.findState(it->second.workspace_id);
    if (!st) return;

    // 4-phase single-pass Map draw:
    // 1) Scrolling black dotted ground (opaqueRegion culls wallpaper underneath)
    renderDotGroundPass(ctx, mon, it->second, theme_);
    // 2) Per-card interleaved back-to-front: stack edges -> Omarchy header -> native surface -> border
    for (const auto& card : it->second.presentation.cards) {
      auto w = findWindowById(card.window);
      const bool is_active_in_dwindle = st->activeWindows().contains(card.window);
      const bool is_hidden = st->isHiddenWindow(card.window);
      renderCardChromeUnder(ctx, mon, card, w, is_active_in_dwindle, it->second.draw_box, theme_);
      if (w && w->mapped()) {
        renderNativeCardSurface(ctx, mon, w, card, it->second.draw_box, !is_hidden);
      }
      renderCardChromeOver(ctx, mon, card, is_active_in_dwindle, it->second.draw_box, theme_);
    }
    // 3) Front overlays: selection marquee & drop highlight
    renderMapOverlays(ctx, mon, it->second, theme_);
    return;
  }

  if (event.stage == RENDER_POST) {
    const auto it = frames_.find(mon.get());
    if (it != frames_.end() && it->second.valid && it->second.needs_next_frame) {
      // Called unconditionally while m_renderingActive == true -> sets m_pendingFrame = true ->
      // Renderer.cpp:2506 schedules next VSync even on empty-damage ease-out tails!
      mon->scheduleFrame(Aquamarine::IOutput::AQ_SCHEDULE_ANIMATION);
    }
  }
}

std::string MapSession::statusJson() const {
  std::string ws_arr = "[";
  bool first = true;
  for (const auto& [id, st] : manager_.states()) {
    if (!first) ws_arr += ',';
    first = false;
    ws_arr += std::format(
        "{{\"id\":{},\"map_open\":{},\"active\":{},\"hidden\":{},\"cards\":{},\"camera_x\":{:.2f},\"camera_y\":{:.2f}}}",
        id, st.mapOpen() ? "true" : "false", st.activeWindows().size(), st.hiddenWindows().size(),
        st.engine().layout().cards.size(), st.engine().layout().camera_x,
        st.engine().layout().camera_y);
  }
  ws_arr += ']';
  return std::format("{{\"any_map_open\":{},\"workspaces\":{}}}",
                     anyMapOpen() ? "true" : "false", ws_arr);
}

}  // namespace omarchy::canvas
