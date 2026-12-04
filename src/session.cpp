// SPDX-License-Identifier: MIT
// MapSession implementation: per-workspace CanvasEngines on `canvas` layout workspaces,
// working-set hide/show through CCanvasAlgorithm, the RENDER_PRE/RENDER_PRE_WINDOWS/RENDER_POST
// frame loop, and polite Wayland/X11 close (R8'').

#include "session.hpp"
#include "agent_claims.hpp"
#include "json_escape.hpp"
#include "input.hpp"
#include "aspect_lock.hpp"
#include "canvas_algorithm.hpp"
#include "dot_ground.hpp"
#include "glasses_island.hpp"
#include "render_chrome.hpp"
#include "render_native.hpp"
#include "runtime.hpp"

#include <hyprland/src/animation/AnimationManager.hpp>
#include <hyprland/src/config/shared/animation/AnimationTree.hpp>
#include <hyprland/src/config/shared/workspace/WorkspaceRuleManager.hpp>
#include <hyprland/src/debug/log/Logger.hpp>
#include <hyprland/src/desktop/history/WindowHistoryTracker.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/desktop/state/GlobalWindowController.hpp>
#include <hyprland/src/desktop/state/WindowState.hpp>
#include <hyprland/src/desktop/view/window/WindowPresentation.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/ipc/s2/S2.hpp>
#include <hyprland/src/managers/SessionLockManager.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/managers/fullscreen/FullscreenController.hpp>
#include <hyprland/src/managers/input/InputManager.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/state/MonitorState.hpp>
#include <hyprland/src/state/WorkspaceState.hpp>
#include <hyprland/src/state/workspace/Resolver.hpp>
#include <hyprland/src/layout/LayoutManager.hpp>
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
#include <ranges>
#include <utility>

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

// A mapped window the canvas could tile: not special, floating, pinned or a dialog. Whether it is
// hidden is the caller's question (isCanvasEligibleWindow).
bool canvasTileable(const PHLWINDOW& w) noexcept {
  if (!w || !w->mapped()) return false;
  if (w->onSpecialWorkspace()) return false;
  if (w->isFloating()) return false;
  if (w->m_state & Desktop::View::WINDOW_STATE_PINNED) return false;
  const auto traits = w->backend().traits();
  if (traits.overrideRedirect || traits.modal || traits.transient) return false;
  return true;
}

// How much of `w`'s tile (where the layout is taking it, not mid-animation) is on its monitor, as a
// share of the smaller of the tile and the monitor, so a tile wider than the screen counts as in
// view when it covers it. None unless `w` is a shown tile on a tapestry.
std::optional<double> tileShareInView(const PHLWINDOW& w) noexcept {
  if (!w || w->isHidden() || w->isFloating() || !canvasAlgorithmForWindow(w)) return std::nullopt;
  const auto mon = w->m_monitor.lock();
  if (!mon) return std::nullopt;
  const CBox tile{w->position(Desktop::View::IGeometric::GEOMETRIC_GOAL),
                  w->size(Desktop::View::IGeometric::GEOMETRIC_GOAL)};
  const auto screen = mon->logicalBox();
  const double whole = std::min(tile.w * tile.h, screen.w * screen.h);
  if (!(whole >= 1.0)) return std::nullopt;
  const auto on = tile.intersection(screen);
  return std::max(0.0, on.w) * std::max(0.0, on.h) / whole;
}

// Some monitor shows `ws` (as its workspace, or its special workspace).
bool shownOnAnyMonitor(const PHLWORKSPACE& ws) noexcept {
  if (!ws || !State::monitorState()) return false;
  for (const auto& mon : State::monitorState()->monitors()) {
    if (mon && (mon->m_activeWorkspace == ws || mon->m_activeSpecialWorkspace == ws)) return true;
  }
  return false;
}

bool monitorYieldsMap(PHLMONITOR mon) noexcept {
  if (!mon || !mon->m_enabled || mon->isMirror() || !mon->m_dpmsStatus) return true;
  if (g_pSessionLockManager && g_pSessionLockManager->isSessionLocked()) return true;
  if (Fullscreen::controller() && Fullscreen::controller()->getFullscreenWindow(mon)) return true;
  return false;
}

}  // namespace

// The same clock the layout times arrive-Map-only marks on.
double MapSession::nowMs() const noexcept { return agent::steadyNowMs(); }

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
  if (!w) return false;
  if (w->isHidden() && !isHiddenByCanvas(w)) return false;  // e.g. swallowed or inactive group member
  return canvasTileable(w);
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
  listeners_.push_back(ev.window.openEarly.listen([this](PHLWINDOW w) { onWindowOpenEarly(w); }));
  listeners_.push_back(ev.window.open.listen([this](PHLWINDOW w) { onWindowOpen(w); }));
  listeners_.push_back(ev.window.close.listen([this](PHLWINDOW w) { onWindowClose(w); }));
  listeners_.push_back(ev.window.moveToWorkspace.listen(
      [this](PHLWINDOW w, PHLWORKSPACE ws) { onWindowMoveToWorkspace(w, ws); }));
  listeners_.push_back(ev.window.floating.listen([this](PHLWINDOW w) { onWindowFloating(w); }));
  listeners_.push_back(
      ev.window.fullscreen.listen([this](PHLWINDOW w) { onWindowFullscreen(w); }));
  listeners_.push_back(ev.window.active.listen(
      [this](PHLWINDOW w, Desktop::eFocusReason reason) { onWindowActive(w, reason); }));
  listeners_.push_back(
      ev.workspace.active.listen([this](PHLWORKSPACE ws) { onWorkspaceActive(ws); }));
  listeners_.push_back(
      ev.monitor.removed.listen([this](PHLMONITOR mon) { onMonitorRemoved(mon); }));
  listeners_.push_back(
      ev.render.stage.listen([this](Event::SRenderStageEvent e) { onRenderStage(e); }));

  // Every numbered workspace is followed through id changes, so a canvas keeps its layout
  // when Omarchy renumbers it into another monitor's block (see carryCanvasLayout).
  listeners_.push_back(ev.workspace.createdLate.listen(
      [this](PHLWORKSPACEREF ws) { attachWorkspaceIdListener(ws.lock()); }));
  listeners_.push_back(ev.workspace.removed.listen([this](PHLWORKSPACEREF ws) {
    if (!ws) return;
    ws_id_listeners_.erase(ws.get());
    dropCarriedLayout(ws.get());
  }));
  // A reload clears every workspace rule, and the layout refresh it schedules runs later.
  listeners_.push_back(ev.config.reloaded.listen([this]() { reapplyCarriedLayouts(); }));
  if (State::workspaceState()) {
    for (const auto& ws : State::workspaceState()->workspacesCopy()) attachWorkspaceIdListener(ws);
  }
}

void MapSession::uninstall() {
  if (pending_monitor_reconcile_seq_ != 0 && g_pEventLoopManager) {
    g_pEventLoopManager->removeDoLater(pending_monitor_reconcile_seq_);
    pending_monitor_reconcile_seq_ = 0;
  }
  fullscreen_restore_.clear();
  published_sizes_.clear();
  close_holds_.clear();
  descents_.clear();
  close_fades_.clear();
  if (pending_focus_fix_seq_ != 0 && g_pEventLoopManager) {
    g_pEventLoopManager->removeDoLater(pending_focus_fix_seq_);
    pending_focus_fix_seq_ = 0;
  }
  if (pending_agent_focus_seq_ != 0 && g_pEventLoopManager) {
    g_pEventLoopManager->removeDoLater(pending_agent_focus_seq_);
    pending_agent_focus_seq_ = 0;
  }
  if (pending_dialog_focus_seq_ != 0 && g_pEventLoopManager) {
    g_pEventLoopManager->removeDoLater(pending_dialog_focus_seq_);
    pending_dialog_focus_seq_ = 0;
  }
  // Windows keep no state of tapestry's after it unloads.
  for (const auto& ref : agent_no_initial_focus_) {
    if (const auto w = ref.lock()) w->m_state &= ~Desktop::View::WINDOW_STATE_NO_INITIAL_FOCUS;
  }
  agent_no_initial_focus_.clear();
  // Unlike the canvas's own, the dialogs tapestry hid with their windows aren't the layout's to
  // unhide: show every one now, so none is stranded hidden.
  forgetAgentDialogs([](const AgentDialog&) { return true; });
  map_dialog_focus_.clear();

  // Hidden windows need nothing here: unregistering the canvas layout swaps each canvas
  // workspace back to dwindle, and CAlgorithm::updateTiledAlgo unhides every target.
  manager_.states().clear();

  listeners_.clear();
  ws_id_listeners_.clear();
  for (auto& [ws, carried] : carried_layouts_) {
    if (carried.rule) carried.rule->setEnabled(false);
  }
  carried_layouts_.clear();
  frames_.clear();
  windows_by_id_.clear();
  agent_opens_.clear();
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
  LOG(Hyprutils::CLI::LOG_DEBUG, "tapestry: workspace {} changed id to {}", old_id,
      new_id_opt ? *new_id_opt : 0);
  if (!new_id_opt || *new_id_opt == old_id) return;
  const WorkspaceId new_id = *new_id_opt;

  if (auto it = ws_id_listeners_.find(ws.get()); it != ws_id_listeners_.end()) {
    it->second.first = new_id;
  }

  carryCanvasLayout(ws, new_id);
  manager_.renameWorkspace(old_id, new_id);
}

// Omarchy gives each monitor its own block of ten workspace numbers, and when a monitor goes
// (the laptop panel turned off for XREAL glasses, say) it renumbers that monitor's workspaces
// into the block of the one they landed on: 2 becomes 32. Saved layouts are kept by number, so
// 32 has none and Hyprland would swap the canvas for dwindle, dropping the Map. The swap is a
// layout refresh that the id change only schedules, so a rule added here, while the workspace
// still runs the canvas, keeps it. The rule lasts while the workspace holds that number.
void MapSession::carryCanvasLayout(PHLWORKSPACE ws, WorkspaceId new_id) {
  dropCarriedLayout(ws.get());
  const bool canvas = canvasAlgorithmFor(ws) != nullptr;
  LOG(Hyprutils::CLI::LOG_DEBUG, "tapestry: workspace now {}, canvas {}", new_id, canvas);
  if (!canvas) return;
  addCarriedLayoutRule(ws, new_id);
}

void MapSession::addCarriedLayoutRule(PHLWORKSPACE ws, WorkspaceId id) {
  if (!Config::workspaceRuleMgr()) return;
  // A number with a layout of its own, such as one saved with SUPER+L, keeps it.
  const auto rule = Config::workspaceRuleMgr()->getWorkspaceRuleFor(ws);
  if (rule && rule->m_layout.has_value()) return;
  Config::CWorkspaceRule carried;
  carried.m_workspaceString = std::to_string(id);
  carried.m_layout = std::string(kCanvasLayoutName);
  carried_layouts_[ws.get()] = CarriedLayout{ws, id, Config::workspaceRuleMgr()->add(std::move(carried))};
}

void MapSession::dropCarriedLayout(Workspace::CHLWorkspace* ws) {
  const auto it = carried_layouts_.find(ws);
  if (it == carried_layouts_.end()) return;
  if (it->second.rule) it->second.rule->setEnabled(false);
  carried_layouts_.erase(it);
}

void MapSession::reapplyCarriedLayouts() {
  std::vector<std::pair<PHLWORKSPACE, WorkspaceId>> keep;
  for (const auto& [raw, carried] : carried_layouts_) {
    const auto ws = carried.workspace.lock();
    if (ws && ws->numberedID() == carried.id) keep.emplace_back(ws, carried.id);
  }
  carried_layouts_.clear();  // the reload already dropped their rules
  for (const auto& [ws, id] : keep) addCarriedLayoutRule(ws, id);
}

void MapSession::adoptWorkspaceWindows(WorkspaceId ws_id, PHLMONITOR mon, double now) {
  auto& state = manager_.ensureState(ws_id, workingAreaLocal(mon));
  if (auto ws = findNumberedWorkspace(ws_id)) attachWorkspaceIdListener(ws);
  pruneDeadWindows(ws_id, state, now);

  if (!Desktop::windowState()) return;
  for (const auto& w : Desktop::windowState()->windows()) {
    if (!w || !w->mapped() || !w->m_workspace) continue;
    if (w->m_workspace->numberedID() != ws_id || !isCanvasEligibleWindow(w)) continue;
    const WindowId wid = stableWindowId(w);
    windows_by_id_[wid] = w;
    state.admitWindow(wid, /*tiled=*/!isHiddenByCanvas(w), now);
  }
}

// A card must always have a live window behind it. Drop any window that is gone, unmapped,
// on another workspace, or no longer tiled-eligible, even if its close event was missed.
void MapSession::pruneDeadWindows(WorkspaceId ws_id, WorkspaceCanvasState& state, double now) {
  std::vector<WindowId> owned(state.activeWindows().begin(), state.activeWindows().end());
  owned.insert(owned.end(), state.hiddenWindows().begin(), state.hiddenWindows().end());
  for (WindowId wid : owned) {
    auto w = findWindowById(wid);
    const bool live = w && w->mapped() && w->m_workspace && w->m_workspace->numberedID() == ws_id &&
                      isCanvasEligibleWindow(w);
    if (live) continue;
    state.removeWindow(wid, now);
    if (!w) windows_by_id_.erase(wid);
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

// The window a dialog belongs to: its nearest ancestor the canvas can tile (backend().parent()
// includes an xdg-foreign parent, so a portal's file chooser names the app window it is for),
// past parents that are dialogs too (a chooser's own confirmation). A walk that ends on a tracked
// dialog takes that dialog's anchor; with no tileable ancestor, the window the open followed.
// None when there is none of these.
PHLWINDOW MapSession::agentDialogAnchor(PHLWINDOW w, const AgentOpen& open) const {
  auto anchor = w->backend().parent();
  if (!anchor) anchor = open.parent.lock();
  if (anchor) {
    for (int depth = 0; depth < 16 && !canvasTileable(anchor); ++depth) {  // depth: never a cycle
      const auto up = anchor->backend().parent();
      if (!up || up == w) break;
      anchor = up;
    }
  }
  if (!anchor || !canvasTileable(anchor)) {
    const auto tracked = std::ranges::find_if(agent_dialogs_, [&](const AgentDialog& d) {
      return anchor && d.dialog.lock() == anchor;
    });
    anchor = tracked != agent_dialogs_.end() ? tracked->anchor.lock() : open.followed.lock();
  }
  return anchor && anchor != w && anchor->mapped() ? anchor : nullptr;
}

void MapSession::showAgentDialog(AgentDialog& entry, bool closing) {
  const bool hidden_by_tapestry = std::exchange(entry.hidden_by_tapestry, false);
  const auto dialog = entry.dialog.lock();
  if (!dialog || !hidden_by_tapestry || !dialog->isHidden()) return;
  if (closing || !dialog->mapped()) {
    // On its way out: only the flag, so it maps again shown.
    dialog->setHidden(false);
    return;
  }
  unhideWindow(dialog);
  if (g_pHyprRenderer) g_pHyprRenderer->damageWindow(dialog, /*forceFull=*/true);
}

void MapSession::forgetAgentDialogs(const std::function<bool(const AgentDialog&)>& forget,
                                    const PHLWINDOW& closing) {
  for (auto it = agent_dialogs_.begin(); it != agent_dialogs_.end();) {
    if (!forget(*it)) {
      ++it;
      continue;
    }
    showAgentDialog(*it, closing && it->dialog.lock() == closing);
    it = agent_dialogs_.erase(it);
  }
}

void MapSession::syncAgentDialogs() {
  if (agent_dialogs_.empty()) return;
  forgetAgentDialogs([](const AgentDialog& entry) {
    const auto dialog = entry.dialog.lock();
    const auto anchor = entry.anchor.lock();
    return !dialog || !dialog->mapped() || !anchor || !anchor->mapped();
  });
  for (auto& entry : agent_dialogs_) {
    const auto dialog = entry.dialog.lock();
    const auto anchor = entry.anchor.lock();
    const bool on_card = agentDialogOnCard(dialog, anchor);
    // Its window's tile out of view: shown, it would stay pinned over the windows that are in view.
    // Out below 40% on screen, back from 60%, and as it was in between, so a swipe resting near half
    // doesn't hide and show it every frame.
    const auto share =
        on_card || dialog->m_workspace != anchor->m_workspace ? std::nullopt : tileShareInView(anchor);
    if (!share)
      entry.out_of_view = false;
    else if (*share < 0.4)
      entry.out_of_view = true;
    else if (*share >= 0.6)
      entry.out_of_view = false;
    const bool hide = on_card || entry.out_of_view;
    // Map-only or out of view, the anchor's tile is gone: it is placed afresh when it comes back.
    if (isHiddenByCanvas(anchor) || entry.out_of_view) entry.placed_for.reset();
    if (hide && !dialog->isHidden()) {
      // Hyprland doesn't damage a window it stops drawing; where it was must be redrawn without it.
      // Also catches it being shown again behind tapestry's back (an X11 configure request).
      if (g_pHyprRenderer) g_pHyprRenderer->damageWindow(dialog, /*forceFull=*/true);
      // CWindow::setHidden means to drop the keyboard focus of a window it hides, but resets a copy
      // of the focus, so a focused dialog would keep taking keys while hidden.
      const bool focused = Desktop::focusState() && Desktop::focusState()->window() == dialog;
      dialog->setHidden(true);
      entry.hidden_by_tapestry = true;
      if (focused) dropAgentDialogFocus(dialog, anchor);
    } else if (!hide && entry.hidden_by_tapestry) {
      showAgentDialog(entry, /*closing=*/false);
      placeAgentDialog(entry, dialog, anchor);
    } else {
      if (!hide) placeAgentDialog(entry, dialog, anchor);
      continue;
    }
    if (const auto mon = mapMonitorForWindow(anchor)) damageMapViewport(mon);
  }
}

// Only beside its window: a dialog elsewhere (sent to a pid mark's workspace, moved away) shows as
// usual. Off a tapestry nothing is hidden by the canvas and there is no Map, so nothing here is
// hidden either.
bool MapSession::agentDialogOnCard(const PHLWINDOW& dialog, const PHLWINDOW& anchor) const {
  if (!dialog || !anchor || dialog->m_workspace != anchor->m_workspace) return false;
  if (isHiddenByCanvas(anchor)) return true;
  // A Map open there draws every window as a card, the anchor too: the dialog goes onto it rather
  // than floating over the Map where Hyprland would draw it.
  const auto id = anchor->m_workspace ? anchor->m_workspace->numberedID() : std::nullopt;
  const auto* st = id ? manager_.findState(*id) : nullptr;
  return st && st->mapOpen() && st->ownsWindow(stableWindowId(anchor));
}


void MapSession::placeAgentDialog(AgentDialog& entry, const PHLWINDOW& dialog,
                                  const PHLWINDOW& anchor) {
  // Only on a tile of the working set on a tapestry, beside the dialog.
  if (!g_layoutManager || dialog->isHidden() || anchor->isHidden() || anchor->isFloating()) return;
  if (dialog->m_workspace != anchor->m_workspace || !canvasAlgorithmForWindow(anchor)) return;
  const auto target = dialog->layoutTarget();
  if (!target || !target->floating() || !target->space()) return;
  if (Fullscreen::controller() && Fullscreen::controller()->isFullscreen(dialog)) return;
  // The goal, not the animated box: where the layout is taking the tile.
  const auto tile_pos = anchor->position(Desktop::View::IGeometric::GEOMETRIC_GOAL);
  const auto tile_size = anchor->size(Desktop::View::IGeometric::GEOMETRIC_GOAL);
  if (tile_size.x < 1 || tile_size.y < 1) return;
  if (entry.placed_for && entry.placed_for->first == tile_pos && entry.placed_for->second == tile_size)
    return;
  entry.placed_for = {tile_pos, tile_size};
  const auto box = target->position();
  const auto area = workingAreaGlobal(anchor->m_monitor.lock());
  // Kept inside the working area; one larger than it keeps its top left there.
  const double x = std::max(area.x, std::min(tile_pos.x + (tile_size.x - box.w) / 2.0, area.right() - box.w));
  const double y = std::max(area.y, std::min(tile_pos.y + (tile_size.y - box.h) / 2.0, area.bottom() - box.h));
  // The floating layout's own move (what `hl.dsp.window.move` does): the client and the floating
  // algorithm's remembered box follow. misc:float_force_onscreen (off by default) may nudge it
  // further in by its border; placed_for keys on the tile, so that never moves it again.
  g_layoutManager->moveTarget(Vector2D{x, y} - box.pos(), target);
}

// Drawn over the anchor's card like a window on its own card: at the anchor's scale, centred
// (dialogBoxOnCard), with the card's border, so the agent ring and cursor show on it, but no bar.
void MapSession::drawAgentDialogs(Render::CRenderContext& ctx, PHLMONITOR mon,
                                  const holodesk::canvas::PresentedCard& card, PHLWINDOW anchor,
                                  const holodesk::canvas::Bounds& draw_box, const CanvasTheme& theme) {
  if (agent_dialogs_.empty() || !anchor) return;
  const auto fit = cardFitForWindow(anchor, card.hits.content);
  if (!fit) return;
  // The close hold's frozen Map keeps a dialog it holds back on its card until Hyprland draws it.
  const auto hold = close_holds_.find(mon.get());
  const auto waiting = [&](const PHLWINDOW& dialog) {
    return hold != close_holds_.end() &&
           std::ranges::any_of(hold->second.waiting_dialogs,
                               [&](const PHLWINDOWREF& d) { return d.lock() == dialog; });
  };
  for (const auto& entry : agent_dialogs_) {
    if (entry.anchor.lock() != anchor) continue;
    const auto dialog = entry.dialog.lock();
    if (!dialog || !dialog->mapped()) continue;
    if (!(entry.hidden_by_tapestry && dialog->isHidden()) && !waiting(dialog)) continue;
    const auto size = windowLogicalSize(dialog);
    if (!size) continue;
    auto over = card;
    over.window = stableWindowId(dialog);
    over.bounds = dialogBoxOnCard(card.hits.content, *fit, size->x, size->y);
    over.hits.content = over.bounds;
    renderNativeCardSurface(ctx, mon, dialog, over, draw_box, /*send_frame_callbacks=*/false,
                            /*title_bar=*/false);
    renderCardChromeOver(ctx, mon, over, dialog, /*highlight=*/false, draw_box, theme);
  }
}


namespace {

// `card` with its window drawn in `content` instead: the frame goes with it at its own size, the
// title bar keeping its height on top and the stack edges theirs underneath.
holodesk::canvas::PresentedCard cardAround(const holodesk::canvas::PresentedCard& card,
                                           const holodesk::canvas::Bounds& content) {
  auto out = card;
  const auto& was = card.hits.content;
  const double dx = content.x - was.x, dy = content.y - was.y;
  const double dw = content.width - was.width, dh = content.height - was.height;
  const auto around = [&](const holodesk::canvas::Bounds& b) {  // encloses the window
    return holodesk::canvas::Bounds{b.x + dx, b.y + dy, b.width + dw, b.height + dh};
  };
  const auto above = [&](const holodesk::canvas::Bounds& b) {
    return holodesk::canvas::Bounds{b.x + dx, b.y + dy, b.width + dw, b.height};
  };
  const auto below = [&](const holodesk::canvas::Bounds& b) {
    return holodesk::canvas::Bounds{b.x + dx, b.y + dy + dh, b.width + dw, b.height};
  };
  out.bounds = around(card.bounds);
  out.hits.content = content;
  out.hits.title = above(card.hits.title);
  out.stack_cue.footprint = around(card.stack_cue.footprint);
  for (auto& edge : out.stack_cue.edge_bounds) edge = below(edge);
  return out;
}

// World units per logical pixel for a window's card. 1.3 makes a half-screen tile's card 30%
// larger than 1:1 while keeping laptop-height tiles under canvas-core's Map card height limit.
constexpr double kNativeLogicalToWorld = 1.3;

// One scale for every card on a workspace, so cards keep the proportions of their windows: 1.3,
// or less when the tallest window would otherwise pass canvas-core's Map card height limit (a
// full-height tile on the glasses, say), which then shrinks every card alike.
double mapCardScale(const std::map<WindowId, std::pair<double, double>>& sizes, const holodesk::canvas::Policy& policy) {
  double tallest = 0;
  for (const auto& [wid, wh] : sizes) tallest = std::max(tallest, wh.second);
  const double limit = holodesk::canvas::MapMaxCardHeight(policy) * 0.98;
  return tallest > 0 ? std::min(kNativeLogicalToWorld, limit / tallest) : kNativeLogicalToWorld;
}

// The size the app has actually drawn at, in logical pixels.
Vector2D appliedLogicalSize(const PHLWINDOW& w) noexcept {
  if (!w) return {};
  if (!w->backend().isX11()) {
    const auto geo = w->backend().geometry().box.size();
    if (geo.x >= 1 && geo.y >= 1) return geo;
  }
  return w->size(Desktop::View::IGeometric::GEOMETRIC_CURRENT);
}

}  // namespace

// The card `w` gets on `ws_id`'s Map, in world units: its window's size at the scale that Map's
// cards have now (publishNativeSizes), so a Map-only card is placed at the size it will have.
std::optional<std::pair<double, double>> MapSession::mapCardSizeFor(WorkspaceId ws_id, PHLWINDOW w) const {
  const auto size = appliedLogicalSize(w);
  if (size.x < 1 || size.y < 1) return std::nullopt;
  const auto it = published_sizes_.find(ws_id);
  const double scale = it != published_sizes_.end() ? it->second.scale : kNativeLogicalToWorld;
  return std::pair{std::round(size.x) * scale, std::round(size.y) * scale};
}

void MapSession::arrangeWorkingSet(WorkspaceId ws_id, WorkspaceCanvasState& state, double now, bool force) {
  std::vector<std::pair<WindowId, holodesk::canvas::Bounds>> tiles;
  for (WindowId wid : state.activeWindows()) {
    auto w = findWindowById(wid);
    if (!w || !w->mapped() || isHiddenByCanvas(w)) continue;
    const auto pos = w->position(Desktop::View::IGeometric::GEOMETRIC_GOAL);
    const auto size = w->size(Desktop::View::IGeometric::GEOMETRIC_GOAL);
    tiles.emplace_back(wid, holodesk::canvas::Bounds{pos.x, pos.y, size.x, size.y});
  }
  const auto published = published_sizes_.find(ws_id);
  const double scale = published != published_sizes_.end() ? published->second.scale : kNativeLogicalToWorld;
  state.arrangeMapLikeTiles(tiles, scale, now, force);
}

void MapSession::publishNativeSizes(WorkspaceId ws_id, WorkspaceCanvasState& state, double now) {
  std::map<WindowId, std::pair<double, double>> sizes;
  std::vector<WindowId> owned(state.activeWindows().begin(), state.activeWindows().end());
  owned.insert(owned.end(), state.hiddenWindows().begin(), state.hiddenWindows().end());
  for (WindowId wid : owned) {
    auto w = findWindowById(wid);
    if (!w || !w->mapped()) continue;
    const auto size = appliedLogicalSize(w);
    if (size.x < 1 || size.y < 1) continue;
    sizes[wid] = {std::round(size.x), std::round(size.y)};
  }
  auto& published = published_sizes_[ws_id];
  if (published.configuration != 0 && published.sizes == sizes) return;

  auto& engine = state.engine();
  const double scale = mapCardScale(sizes, engine.policy());
  std::map<holodesk::canvas::Id, holodesk::canvas::NativeWindowConstraint> observations;
  for (const auto& [wid, wh] : sizes) {
    if (!engine.TrackNativeWindow(wid)) continue;
    holodesk::canvas::NativeWindowConstraint c;
    c.geometry.available = true;
    c.geometry.extent = {wh.first, wh.second};
    // The window's size is the card's, and the Map never asks the app for another: a minimum and
    // maximum of the size itself leave canvas-core no resize to request (one the plugin never
    // sends would hold the card at the size it asked for), and no corners to resize the card by.
    c.geometry.minimum = c.geometry.maximum = c.geometry.extent;
    c.logical_to_world = scale;
    observations.emplace(wid, c);
  }
  // Each publication is a new configuration of the same session.
  if (engine.PublishNativeGeometry({1, published.configuration + 1}, std::move(observations), 1.0)) {
    ++published.configuration;
    published.sizes = std::move(sizes);
    published.scale = scale;
    // canvas-core re-fits cards to new sizes with its own collision repair, which can nudge the
    // working set out of its tiled arrangement: lay it out again while the Map shows it.
    if (state.mapOpen()) arrangeWorkingSet(ws_id, state, now, /*force=*/true);
  }
}

std::optional<TargetArrangement> MapSession::resolveArrangement(const WorkingArrangement& a) {
  if (a.leaf()) {
    auto w = findWindowById(a.window);
    if (!w || !w->mapped() || !w->layoutTarget()) return std::nullopt;
    TargetArrangement leaf;
    leaf.target = w->layoutTarget();
    return leaf;
  }
  std::vector<TargetArrangement> kids;
  for (const auto& c : a.children) {
    if (auto k = resolveArrangement(c)) kids.push_back(std::move(*k));
  }
  if (kids.empty()) return std::nullopt;
  if (kids.size() == 1) return std::move(kids.front());
  TargetArrangement split;
  split.across = a.across;
  split.ratio = a.ratio;
  split.children = std::move(kids);
  return split;
}

// SUPER+L moved a workspace to another layout: Hyprland already unhid its windows.
void MapSession::pruneNonCanvasWorkspaces() {
  std::vector<WorkspaceId> gone;
  for (const auto& [id, st] : manager_.states()) {
    if (!isCanvasWorkspace(id)) gone.push_back(id);
  }
  for (WorkspaceId id : gone) {
    fullscreen_restore_.erase(id);
    published_sizes_.erase(id);
    manager_.eraseWorkspace(id);
  }
}

// `picked`: nullopt when Map closed without a pick; otherwise the windows picked.
void MapSession::restoreFullscreen(WorkspaceId ws_id, const std::optional<std::vector<WindowId>>& picked) {
  const auto it = fullscreen_restore_.find(ws_id);
  if (it == fullscreen_restore_.end()) return;
  const auto [wid, modes] = it->second;
  fullscreen_restore_.erase(it);
  if (picked && *picked != std::vector<WindowId>{wid}) return;
  auto w = findWindowById(wid);
  if (!w || !w->mapped() || !Fullscreen::controller() || isHiddenByCanvas(w)) return;
  if (!w->m_workspace || w->m_workspace->numberedID() != ws_id) return;
  Fullscreen::controller()->setFullscreenMode(w, modes.internal, modes.client);
  if (Desktop::focusState()) Desktop::focusState()->fullWindowFocus(w, Desktop::FOCUS_REASON_NEW_WINDOW);
}

void MapSession::beginCloseHold(PHLMONITOR mon, WorkspaceId ws_id) {
  if (!mon) return;
  const auto it = frames_.find(mon.get());
  if (it == frames_.end() || !it->second.valid) return;
  CloseHold hold;
  hold.workspace = ws_id;
  hold.deadline_ms = nowMs() + 200.0;
  hold.frame = it->second;
  // Before the pick shows any (applyWorkingSetDiff); a dialog shown all along keeps showing.
  for (const auto& entry : agent_dialogs_) {
    if (entry.hidden_by_tapestry) hold.waiting_dialogs.push_back(entry.dialog);
  }
  close_holds_[mon.get()] = std::move(hold);
  beginCloseFade(mon, ws_id, it->second);
}

// True while the hold should keep drawing; ends it (and lets Hyprland draw) otherwise.
bool MapSession::closeHoldActive(PHLMONITOR mon) {
  if (!mon) return false;
  const auto it = close_holds_.find(mon.get());
  if (it == close_holds_.end()) return false;
  const auto& hold = it->second;
  bool waiting = false;
  if (nowMs() < hold.deadline_ms && activeNumberedWorkspaceId(mon) == hold.workspace) {
    if (const auto* st = manager_.findState(hold.workspace); st && !st->mapOpen()) {
      for (WindowId wid : st->activeWindows()) {
        auto w = findWindowById(wid);
        if (!w || !w->mapped() || w->backend().isX11()) continue;
        const auto want = w->size(Desktop::View::IGeometric::GEOMETRIC_GOAL);
        const auto have = w->backend().geometry().box.size();
        if (std::abs(want.x - have.x) > 2 || std::abs(want.y - have.y) > 2) {
          waiting = true;
          break;
        }
      }
    }
  }
  if (waiting) return true;
  if (activeNumberedWorkspaceId(mon) == hold.workspace) riseFromCards(mon, hold);
  close_holds_.erase(it);
  frames_.erase(mon.get());
  mon->recheckSolitary();
  if (g_pHyprRenderer) g_pHyprRenderer->damageBox(mon->logicalBox());
  return false;
}

// Hyprland takes over from the Map's last frame. Each window of the working set starts its move
// (windowsMove) from where that frame drew it, its card, and grows up into its tile. Hyprland would
// otherwise start it from the tile it had before the Map opened, often well to one side.
void MapSession::riseFromCards(PHLMONITOR mon, const CloseHold& hold) {
  const auto* st = manager_.findState(hold.workspace);
  if (!st || st->mapOpen()) return;
  for (const auto& card : hold.frame.presentation.cards) {
    if (!st->activeWindows().contains(card.window)) continue;
    const auto& from = card.hits.content;
    if (from.width < 1 || from.height < 1) continue;
    auto w = findWindowById(card.window);
    if (!w || !w->mapped()) continue;
    // setValue keeps the goal (the tile) and restarts the move toward it from here.
    w->positionAnimation()->setValue(Vector2D{mon->m_position.x + from.x, mon->m_position.y + from.y});
    w->sizeAnimation()->setValue(Vector2D{from.width, from.height});
    // setValue skips the update callbacks that re-fit the decorations to the window, so this
    // frame would draw the border at the card's corner but still at the tile's size: a ghost
    // outline that later frames never damage, so it lingers beside the growing window.
    w->presentation().updateDecorations();
  }
}

void MapSession::beginDescent(PHLMONITOR mon, WorkspaceId ws_id,
                              std::map<WindowId, holodesk::canvas::Bounds> tiles) {
  descents_.erase(mon.get());
  close_fades_.erase(mon.get());  // opened again before the last close finished fading
  const auto* st = manager_.findState(ws_id);
  if (!st || !Animation::mgr() || !Config::animationTree()) return;
  std::erase_if(tiles, [&](const auto& t) { return !st->activeWindows().contains(t.first); });
  if (tiles.empty()) return;
  auto& descent = descents_[mon.get()];
  descent.workspace = ws_id;
  descent.tiles = std::move(tiles);
  Animation::mgr()->createAnimation(0.F, descent.progress,
                                    Config::animationTree()->getAnimationPropertyConfig("windowsMove"),
                                    AVARDAMAGE_NONE);
  *descent.progress = 1.F;
}

std::optional<double> MapSession::descentProgress(PHLMONITOR mon, WorkspaceId ws_id) {
  const auto it = descents_.find(mon.get());
  if (it == descents_.end()) return std::nullopt;
  const auto& descent = it->second;
  if (descent.workspace != ws_id || !descent.progress || !descent.progress->isBeingAnimated()) {
    descents_.erase(it);
    return std::nullopt;
  }
  return descent.progress->value();
}

namespace {

// How far a fade riding `progress` has got (0 to 1), evenly in time. The move's own curve
// (easeOutQuint in Omarchy) is nearly done in a few frames, which made a fade on it a snap.
double evenFade(const PHLANIMVAR<float>& progress) {
  const double t = std::clamp(static_cast<double>(progress->getPercent()), 0.0, 1.0);
  return t * t * (3.0 - 2.0 * t);  // smoothstep: no hard edge at either end
}

}  // namespace

void MapSession::beginCloseFade(PHLMONITOR mon, WorkspaceId ws_id, const MonitorMapFrame& frame) {
  close_fades_.erase(mon.get());
  if (!Animation::mgr() || !Config::animationTree()) return;
  auto& fade = close_fades_[mon.get()];
  fade.workspace = ws_id;
  fade.frame = frame;
  Animation::mgr()->createAnimation(0.F, fade.progress,
                                    Config::animationTree()->getAnimationPropertyConfig("windowsMove"),
                                    AVARDAMAGE_NONE);
  *fade.progress = 1.F;
}

std::optional<double> MapSession::closeFadeOpacity(PHLMONITOR mon, WorkspaceId ws_id) {
  if (!mon) return std::nullopt;
  const auto it = close_fades_.find(mon.get());
  if (it == close_fades_.end()) return std::nullopt;
  const auto& fade = it->second;
  if (fade.workspace != ws_id || !fade.progress || !fade.progress->isBeingAnimated()) {
    close_fades_.erase(it);
    damageMapViewport(mon);  // the frame after clears whatever faint trace of them is left
    return std::nullopt;
  }
  return 1.0 - evenFade(fade.progress);
}

// After the hold, under Hyprland's windows: the cards that stayed in the Map, fading out where
// it left them.
void MapSession::drawCloseFade(Render::CRenderContext& ctx, PHLMONITOR mon) {
  if (!close_fades_.contains(mon.get())) return;
  const auto ws_id = activeNumberedWorkspaceId(mon);
  if (!ws_id) {
    close_fades_.erase(mon.get());
    return;
  }
  const auto opacity = closeFadeOpacity(mon, *ws_id);
  const auto* st = manager_.findState(*ws_id);
  if (!opacity || !st) return;
  const auto& frame = close_fades_.at(mon.get()).frame;
  const auto theme = themeFor(mon);
  for (auto card : frame.presentation.cards) {
    if (st->activeWindows().contains(card.window)) continue;  // Hyprland draws these
    auto w = findWindowById(card.window);
    if (!w || !w->mapped() || !w->m_workspace || w->m_workspace->numberedID() != *ws_id) continue;
    if (!isHiddenByCanvas(w)) continue;
    card.opacity *= *opacity;
    renderCardChromeUnder(ctx, mon, card, w, /*active_in_dwindle=*/false, frame.draw_box, theme);
    renderNativeCardSurface(ctx, mon, w, card, frame.draw_box, /*send_frame_callbacks=*/false);
    renderCardChromeOver(ctx, mon, card, w, card.selected, frame.draw_box, theme);
    drawAgentDialogs(ctx, mon, card, w, frame.draw_box, theme);
  }
}

bool MapSession::mapDrawsWindow(PHLWINDOW w, PHLMONITOR mon) const noexcept {
  if (!w || !mon) return false;
  if (isMapOpenOn(mon)) return isWindowManagedInMap(w, mon);
  const auto it = close_holds_.find(mon.get());
  if (it == close_holds_.end()) return false;
  const auto* st = manager_.findState(it->second.workspace);
  if (st && st->ownsWindow(stableWindowId(w))) return true;
  return std::ranges::any_of(it->second.waiting_dialogs,
                             [&](const PHLWINDOWREF& d) { return d.lock() == w; });
}

// A canvas workspace in working mode keeps the Map's dotted ground behind its tiles instead of
// the wallpaper, at the Map's camera so the dots don't jump when the Map opens or closes. So does
// the area a fullscreen or maximized window leaves uncovered because it keeps its shape (an aspect
// tag, aspect_lock.cpp), on any workspace: all of the monitor when fullscreen.
void MapSession::drawWorkingGround(Render::CRenderContext& ctx, PHLMONITOR mon) {
  if (!mon || monitorYieldsMap(mon)) return;
  const auto ws_id = activeNumberedWorkspaceId(mon);
  const bool canvas = ws_id && isCanvasWorkspace(*ws_id);
  const auto kept = keptFullscreenGround(mon);
  if (!canvas && !kept) return;
  auto& frame = frames_[mon.get()];
  if (frame.drawn_this_frame) return;
  frame.drawn_this_frame = true;
  MonitorMapFrame ground;
  ground.draw_box = workingAreaLocal(mon);
  // The dots stay where working mode has them; only the area they cover grows.
  ground.map_viewport =
      holodesk::canvas::AllocateCanvasViewport(ground.draw_box, holodesk::canvas::Mode::kMap).bounds;
  if (kept) ground.draw_box = {kept->x, kept->y, kept->w, kept->h};
  if (const auto* st = ws_id ? manager_.findState(*ws_id) : nullptr) {
    ground.camera_x = st->engine().layout().camera_x;
    ground.camera_y = st->engine().layout().camera_y;
  } else {
    ground.camera_x = holodesk::canvas::Layout{}.camera_x;
    ground.camera_y = holodesk::canvas::Layout{}.camera_y;
  }
  renderDotGroundPass(ctx, mon, ground, themeFor(mon));
  if (canvas) drawCloseFade(ctx, mon);
}

MonitorMapFrame MapSession::groundPhase(PHLMONITOR mon) {
  MonitorMapFrame ground;
  ground.draw_box = workingAreaLocal(mon);
  if (mon && (isMapOpenOn(mon) || close_holds_.contains(mon.get()))) {
    if (const auto it = frames_.find(mon.get()); it != frames_.end() && it->second.valid) {
      ground.map_viewport = it->second.map_viewport;
      ground.camera_x = it->second.camera_x;
      ground.camera_y = it->second.camera_y;
      return ground;
    }
  }
  // As drawWorkingGround places them.
  ground.map_viewport =
      holodesk::canvas::AllocateCanvasViewport(ground.draw_box, holodesk::canvas::Mode::kMap).bounds;
  const auto ws_id = mon ? activeNumberedWorkspaceId(mon) : std::nullopt;
  if (const auto* st = ws_id ? manager_.findState(*ws_id) : nullptr) {
    ground.camera_x = st->engine().layout().camera_x;
    ground.camera_y = st->engine().layout().camera_y;
  } else {
    ground.camera_x = holodesk::canvas::Layout{}.camera_x;
    ground.camera_y = holodesk::canvas::Layout{}.camera_y;
  }
  return ground;
}

CanvasTheme MapSession::themeFor(PHLMONITOR mon) const noexcept {
  auto theme = theme_;
  if (glassesDarkGround(mon)) {
    theme.map_bg = DotGroundTokens::kGlassesDeskRgba;
    theme.map_dot = DotGroundTokens::kGlassesDotRgba;
    theme.dots = {DotGroundTokens::kGlassesGridPitchDip, DotGroundTokens::kGlassesDotSolidRadiusDip,
                  DotGroundTokens::kGlassesDotFadeRadiusDip, DotGroundTokens::kGlassesEdgeFade,
                  DotGroundTokens::kGlassesEdgeFadeTop};
  }
  return theme;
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
  CCanvasAlgorithm* algo = nullptr;
  if (diff.arrangement && !diff.selected.empty()) {
    if (auto w = findWindowById(diff.selected.front())) algo = canvasAlgorithmForWindow(w);
  }
  std::optional<TargetArrangement> tree;
  if (algo) tree = resolveArrangement(*diff.arrangement);
  if (tree) {
    // Map picked the working set: tile it the way the cards sit in Map (and, on the glasses,
    // where they sat across it).
    algo->arrange(*tree, diff.map_center_x);
  } else {
    // Show before hiding so dwindle never passes through an empty workspace.
    for (WindowId wid : diff.to_show) {
      if (auto w = findWindowById(wid)) showWindow(w);
    }
    for (WindowId wid : diff.to_hide) {
      if (auto w = findWindowById(wid)) hideWindow(w);
    }
  }
  // Focus the first selected window in stock dwindle.
  if (!diff.selected.empty() && Desktop::focusState()) {
    if (auto w = findWindowById(diff.selected.front())) {
      Desktop::focusState()->fullWindowFocus(w, Desktop::FOCUS_REASON_CLICK);
    }
  }
  refreshMonitor(mon);
  // An agent's dialogs come and go with the windows they belong to.
  syncAgentDialogs();
  if (g_pInputManager) g_pInputManager->simulateMouseMovement();
}

bool MapSession::openMap(PHLMONITOR mon) {
  // The Map draws windows in place of Hyprland, which takes the renderWindow, damageSurface,
  // damageWindow and recheckSolitary hooks; without all four it would open half drawn, so it
  // doesn't open at all. Nothing gets hidden without the Map, so nothing is stranded either.
  if (!g_runtime.featureAvailable(hooks::Feature::kMap)) {
    HyprlandAPI::addNotification(
        handle_,
        "tapestry: the Map is off: " +
            std::string(hooks::reasonLong(g_runtime.hookStatus.reason())),
        CHyprColor{1.0, 0.6, 0.2, 1.0}, 5000);
    return false;
  }
  if (!mon) mon = focusedMonitor();
  if (!mon) return false;
  const auto ws_id_opt = activeNumberedWorkspaceId(mon);
  if (!ws_id_opt) return false;
  if (!isCanvasWorkspace(*ws_id_opt)) {
    manager_.eraseWorkspace(*ws_id_opt);  // the workspace left the canvas layout
    return false;
  }
  // Where the working set is on screen now (a fullscreen one at full screen), for the descent.
  std::map<WindowId, holodesk::canvas::Bounds> tiles;
  if (Desktop::windowState()) {
    for (const auto& w : Desktop::windowState()->windows()) {
      if (!w || !w->mapped() || !w->m_workspace || w->m_workspace->numberedID() != *ws_id_opt) continue;
      if (!isCanvasEligibleWindow(w) || isHiddenByCanvas(w)) continue;
      const auto pos = w->position(Desktop::View::IGeometric::GEOMETRIC_CURRENT) - mon->m_position;
      const auto size = w->size(Desktop::View::IGeometric::GEOMETRIC_CURRENT);
      if (size.x >= 1 && size.y >= 1) tiles[stableWindowId(w)] = {pos.x, pos.y, size.x, size.y};
    }
  }
  // A fullscreen window on this canvas steps out of fullscreen for the Map, like Mission
  // Control. closeMap() (or picking just that window) puts it back.
  if (Fullscreen::controller() && mon->m_activeWorkspace) {
    if (auto fs = Fullscreen::controller()->getFullscreenWindow(mon->m_activeWorkspace)) {
      fullscreen_restore_[*ws_id_opt] = {stableWindowId(fs), Fullscreen::controller()->getFullscreenModes(fs)};
      Fullscreen::controller()->setFullscreenMode(fs, Fullscreen::FSMODE_NONE, Fullscreen::FSMODE_NONE);
    }
  }
  if (monitorYieldsMap(mon)) {
    restoreFullscreen(*ws_id_opt, std::nullopt);
    return false;
  }

  const WorkspaceId ws_id = *ws_id_opt;
  const double now = nowMs();
  adoptWorkspaceWindows(ws_id, mon, now);
  auto* st = manager_.findState(ws_id);
  if (!st) return false;

  setMapTitleReserve(workingAreaLocal(mon), st->engine().policy());
  st->engine().SetViewport(workingAreaLocal(mon), now);
  // SUPER+F ends with the Map: a full-width window goes back to its width before, before the Map
  // reads the windows' sizes (and is frozen), so its card is that size.
  if (auto* algo = canvasAlgorithmFor(mon->m_activeWorkspace)) algo->endFullWidth();
  publishNativeSizes(ws_id, *st, now);
  // Every card at its window's size, whatever resized it since (a repair, an earlier fit
  // canvas-core refused): the Map shows each window as Working mode left it.
  if (!st->engine().RefitNativeCards())
    Log::logger->log(Log::WARN, "tapestry: a Map card doesn't match its window's size: {}",
                     st->engine().notice().empty() ? "a gesture holds the layout" : st->engine().notice());
  // The working set's cards sit together the way dwindle tiles them, others pushed aside, and the
  // Map opens scrolled to them: centered on the average of their cards, wherever it was before.
  arrangeWorkingSet(ws_id, *st, now, /*force=*/false);
  st->centerOnWorkingSet(now);
  if (auto* algo = canvasAlgorithmFor(mon->m_activeWorkspace)) algo->setFrozen(true);
  st->setMapOpen(true);
  beginDescent(mon, ws_id, std::move(tiles));

  // Clear keyboard focus off dwindle windows while Map is open (never stealing qconsole/dialogs).
  // An agent's dialog goes onto its window's card (agentDialogOnCard), where no key can reach it, so
  // it gives up focus too: the Map takes the keys, and closeMap gives the focus back.
  map_dialog_focus_.erase(ws_id);
  if (Desktop::focusState()) {
    auto focused = Desktop::focusState()->window();
    const auto tracked = std::ranges::find_if(agent_dialogs_, [&](const AgentDialog& d) {
      return focused && d.dialog.lock() == focused;
    });
    const bool dialog_on_card =
        tracked != agent_dialogs_.end() && agentDialogOnCard(focused, tracked->anchor.lock());
    if (dialog_on_card) map_dialog_focus_[ws_id] = focused;
    if (!focused || isCanvasEligibleWindow(focused) || dialog_on_card) {
      Desktop::focusState()->fullWindowFocus(nullptr, Desktop::FOCUS_REASON_NEW_WINDOW);
    }
  }
  syncAgentDialogs();

  mon->recheckSolitary();
  damageMapViewport(mon);
  mon->scheduleFrame(Aquamarine::IOutput::AQ_SCHEDULE_ANIMATION);
  // The arrow at once, not only at the next move, where the pointer is on this Map.
  if (g_pInputManager && State::monitorState() &&
      State::monitorState()->query().vec(g_pInputManager->getMouseCoordsInternal()).run() == mon)
    takeMapCursor();
  return true;
}

bool MapSession::closeMap(PHLMONITOR mon) {
  if (!mon) mon = focusedMonitor();
  if (!mon) return false;
  auto* st = activeMapStateForMonitor(mon);
  if (!st || !st->mapOpen()) return false;

  if (auto* algo = canvasAlgorithmFor(mon->m_activeWorkspace)) algo->setFrozen(false);

  // Nothing tiled: leaving would show an empty desktop. Pick the card nearest the window that
  // was closed last; with no windows at all, stay in the Map.
  if (st->activeWindows().empty()) {
    const auto ws_id = activeNumberedWorkspaceId(mon);
    const auto pick = ws_id ? st->nearestHiddenWindow(st->last_closed_centre) : std::nullopt;
    if (!pick) return false;
    leaveMapWithOnly(mon, *ws_id, *st, *pick);
    return true;
  }

  const double now = nowMs();
  if (const auto ws_id = activeNumberedWorkspaceId(mon)) beginCloseHold(mon, *ws_id);
  st->engine().Cancel(now);
  st->engine().Deactivate(now);
  st->setMapOpen(false);
  frames_.erase(mon.get());
  descents_.erase(mon.get());
  if (const auto ws_id = activeNumberedWorkspaceId(mon)) restoreFullscreen(*ws_id, std::nullopt);
  // The agent's dialogs of working-set windows come off their cards (the hold keeps them back).
  syncAgentDialogs();

  // Restore focus to an active dwindle window on this workspace if nothing non-canvas holds focus;
  // to the agent's dialog that had it as the Map opened, if it is back on screen.
  PHLWINDOW dialog_focus;
  if (const auto ws_id = activeNumberedWorkspaceId(mon)) {
    if (const auto it = map_dialog_focus_.find(*ws_id); it != map_dialog_focus_.end()) {
      dialog_focus = it->second.lock();
      map_dialog_focus_.erase(it);
    }
  }
  if (Desktop::focusState() && !Desktop::focusState()->window()) {
    if (dialog_focus && dialog_focus->mapped() && !dialog_focus->isHidden()) {
      // Not a fallback, which an agent's window refuses (agent::refuseAgentFocus): the user had it.
      Desktop::focusState()->fullWindowFocus(dialog_focus, Desktop::FOCUS_REASON_DESKTOP_STATE_CHANGE);
    } else if (!st->activeWindows().empty()) {
      if (auto w = findWindowById(*st->activeWindows().begin())) {
        Desktop::focusState()->fullWindowFocus(w, Desktop::FOCUS_REASON_NEW_WINDOW);
      }
    }
  }

  mon->recheckSolitary();
  if (g_pHyprRenderer) g_pHyprRenderer->damageBox(mon->logicalBox());
  // The window under the pointer gets pointer focus again, and with it its own cursor.
  if (!anyMapOpen()) releaseMapCursor();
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
    const bool was_open = state.mapOpen();
    const auto diff = state.consumeMapSelectionIfReady(now);
    if (was_open && !state.mapOpen()) {
      beginCloseHold(mon, *ws_id);
      if (auto* algo = canvasAlgorithmFor(mon->m_activeWorkspace)) algo->setFrozen(false);
    }
    // Picked in the Map: the Map already shows this arrangement.
    if (diff.selection_committed && diff.arrangement) state.markArranged(*diff.arrangement);
    if (diff.selection_committed) {
      applyWorkingSetDiff(*ws_id, mon, diff);
      // Picking only the window that was fullscreen returns to it fullscreen; any other
      // pick is a new arrangement.
      restoreFullscreen(*ws_id, diff.selected);
      return;
    }
  }
  damageMapViewport(mon);
  mon->scheduleFrame(Aquamarine::IOutput::AQ_SCHEDULE_ANIMATION);
}

bool MapSession::anyMapPick() const noexcept {
  for (const auto& [_, st] : manager_.states()) {
    if (st.mapOpen() && st.picking()) return true;
  }
  return false;
}

void MapSession::commitMapPicks() {
  if (!State::monitorState()) return;
  for (const auto& mon : State::monitorState()->monitors()) {
    if (!isMapOpenOn(mon)) continue;
    auto* st = activeMapStateForMonitor(mon);
    if (!st || !st->picking()) continue;
    const double now = nowMs();
    // A pick that can't share the screen leaves the Map open with nothing picked.
    st->commitPick(now);
    onMapInputMutated(mon, *st, now);
  }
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
  // A dialog hidden onto its window's card is that card's: the Map takes the keys aimed at it.
  return st && st->mapOpen() && st->ownsWindow(stableWindowId(mapCardWindowFor(w)));
}

PHLWINDOW MapSession::mapCardWindowFor(PHLWINDOW w) const noexcept {
  if (!w) return w;
  for (const auto& entry : agent_dialogs_) {
    if (!entry.hidden_by_tapestry || entry.dialog.lock() != w) continue;
    if (auto anchor = entry.anchor.lock()) return anchor;
  }
  return w;
}

PHLMONITOR MapSession::mapMonitorForWindow(PHLWINDOW w) const noexcept {
  if (!w || !State::monitorState()) return nullptr;
  const WindowId wid = stableWindowId(mapCardWindowFor(w));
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
  // The island's strip carries the same dots.
  damageIslandStrip(mon);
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
  // A dialog drawn on its window's card (plan R48) damages that card.
  const WindowId wid = stableWindowId(mapCardWindowFor(w));
  for (const auto& card : frame->presentation.cards) {
    if (card.window != wid) continue;
    CBox box{card.hits.content.x, card.hits.content.y, card.hits.content.width,
             card.hits.content.height};
    box.scale(mon->m_scale).round();
    mon->addDamage(box);
    return;
  }
}

// A window an agent's app opens (plan R44) is the agent's when agent::decideOpen says so: it opens
// where the agent is working, the window it came from or the workspace of the agent's pid mark
// (else where it was opening), and on a tapestry it goes straight to the Map
// (CCanvasAlgorithm::markArriveHidden). This runs before Hyprland hands the window to the layout
// (CLayoutManager::newTarget reads m_workspace after this event), and moves it the way a workspace
// window rule does, workspace and monitor together. onWindowOpen then keeps it from taking focus.
// X11 override-redirect windows (menus, tooltips) are never the agent's, so they can't take a mark.
void MapSession::onWindowOpenEarly(PHLWINDOW w) {
  if (!w || w->backend().traits().overrideRedirect) return;
  PHLWINDOW focused;
  std::optional<int> focused_pid;
  if (Desktop::focusState()) {
    focused = Desktop::focusState()->window();
    if (focused) focused_pid = static_cast<int>(focused->backend().pid());
  }
  const auto decision =
      agentOpenDecision(static_cast<int>(w->backend().pid()), windowAddress(w->backend().parent()),
                        windowAddress(focused), focused_pid);
  if (!decision.belongs_to_agent) return;
  std::erase_if(agent_opens_, [](const AgentOpen& o) { return !o.window.lock(); });
  agent_opens_.push_back({.window = w,
                          .created = nullptr,
                          .parent = w->backend().parent(),
                          .followed = decision.follow ? windowAtAddress(*decision.follow) : PHLWINDOW{}});
  auto& pending = agent_opens_.back();
  // Claimed now, before anything can focus or activate it: its app can't take focus by activating
  // it, and for a moment only the user's own choice may focus it (onWindowActive). No initial
  // focus either; onWindowOpen sets that again, as Hyprland may clear it in between.
  claimOpeningWindow(w, decision.agent, decision.acted_ms);
  w->m_state |= Desktop::View::WINDOW_STATE_NO_INITIAL_FOCUS;
  std::erase_if(agent_no_initial_focus_, [&](const PHLWINDOWREF& ref) { return !ref.lock() || ref.lock() == w; });
  agent_no_initial_focus_.emplace_back(w);

  PHLWORKSPACE ws;
  if (decision.follow) {
    if (const auto followed = windowAtAddress(*decision.follow)) ws = followed->m_workspace;
  } else if (decision.workspace) {
    const auto id = static_cast<WorkspaceId>(*decision.workspace);
    ws = findNumberedWorkspace(id);
    // Hyprland deletes an empty workspace, as the agent's home is before its first app opens.
    // Made the way a window rule's workspace is (CWindow::mapWindow), on its bound monitor if a
    // workspace rule gives one, else where the window was opening; ready() once the window is on it.
    if (!ws && State::workspaceState() && State::Workspace::resolver()) {
      const auto target = State::Workspace::resolver()->getWorkspaceTargetFromString(std::to_string(id));
      auto on = w->m_monitor.lock();
      if (!on) on = focusedMonitor();
      if (target.valid() && on) {
        ws = State::workspaceState()->create(target, on, false);
        pending.created = ws;
      }
    }
  }
  // Nowhere to send it (a mark without a workspace, the followed window gone): where it opens.
  if (!ws || !ws->m_monitor.lock()) ws = w->m_workspace;
  const auto mon = ws ? ws->m_monitor.lock() : nullptr;
  if (!mon) return;
  if (ws != w->m_workspace) {
    LOG(Hyprutils::CLI::LOG_DEBUG, "tapestry: an agent's window opens on workspace {}", ws->addressableName());
    w->m_workspace = ws;
    w->m_monitor = mon;
    // Hyprland already announced it on the workspace it was opening on (`openwindow`); tell
    // event-driven clients where it is now, as CWindow::moveToWorkspace does.
    if (IPC::Socket2::sock()) {
      const auto addr = std::format("{:x}", windowAddress(w));
      IPC::Socket2::sock()->postEvent({.event = "movewindow", .data = std::format("{},{}", addr, ws->addressableName())});
      IPC::Socket2::sock()->postEvent(
          {.event = "movewindowv2", .data = std::format("{},{},{}", addr, ws->addressableName(), ws->displayName())});
    }
  }
  const auto target = w->layoutTarget();
  if (auto* algo = canvasAlgorithmFor(ws); algo && target && !target->floating())
    algo->markArriveHidden(target);
}

void MapSession::onWindowOpen(PHLWINDOW w) {
  if (!w) return;
  // An agent's window (onWindowOpenEarly, which claimed it) doesn't take focus: Hyprland reads
  // this right after the event, before deciding to focus a new window, and clears it in between
  // for an `allows_input` window rule. Dialogs included, so before the canvas checks.
  std::optional<AgentOpen> agent;
  std::erase_if(agent_opens_, [&](const AgentOpen& o) {
    const auto opened = o.window.lock();
    if (opened == w) agent = o;
    return !opened || opened == w;
  });
  if (agent) {
    w->m_state |= Desktop::View::WINDOW_STATE_NO_INITIAL_FOCUS;
    if (agent->created) agent->created->ready();
    // A dialog can't be Map-only itself, so it follows the window it belongs to (plan R48): hidden
    // now if that window is Map-only. Floating is only final here, after the window rules. Only a
    // floating one: hiding a window that holds a tile would leave a gap in the working set.
    if (w->isFloating()) {
      if (const auto anchor = agentDialogAnchor(w, *agent)) {
        forgetAgentDialogs([&](const AgentDialog& d) { return d.dialog.lock() == w; });
        agent_dialogs_.push_back(
            {.dialog = w, .anchor = anchor, .hidden_by_tapestry = false, .placed_for = std::nullopt,
         .out_of_view = false});
        syncAgentDialogs();
      }
    }
  }
  if (!w->m_workspace || !isCanvasEligibleWindow(w)) return;
  const auto ws_id = w->m_workspace->numberedID();
  if (!ws_id || !isCanvasWorkspace(*ws_id)) return;
  const double now = nowMs();
  const WindowId wid = stableWindowId(w);
  windows_by_id_[wid] = w;
  auto& st = manager_.ensureState(*ws_id, workingAreaLocal(w->m_monitor.lock()));
  attachWorkspaceIdListener(w->m_workspace);
  // Already hidden by the layout: it arrived Map-only (an agent's window, plan R44).
  const bool map_only = isHiddenByCanvas(w);
  // A static `size` window rule shows the window again after the layout hid it (CWindow::mapWindow
  // calls setHidden(false) for it); hide it the way the layout does.
  if (map_only && !w->isHidden()) w->setHidden(true);
  st.admitWindow(wid, /*tiled=*/!map_only, now,
                 map_only ? mapCardSizeFor(*ws_id, w) : std::nullopt);
  if (st.mapOpen()) {
    // An app launched from the Map is where the user is going: show it, on its own, not
    // joined to the windows that were picked before the Map opened. An agent's window, hidden or
    // not, only adds its card; the Map stays open.
    if (auto mon = w->m_monitor.lock(); !agent && mon && activeNumberedWorkspaceId(mon) == ws_id) {
      if (auto* algo = canvasAlgorithmFor(mon->m_activeWorkspace)) algo->setFrozen(false);
      leaveMapWithOnly(mon, *ws_id, st, wid);
      refreshMonitor(mon);
    } else if (mon) {
      damageMapViewport(mon);
    }
  }
}

// Leave the Map with `wid` as the whole working set, like double-clicking its card.
void MapSession::leaveMapWithOnly(PHLMONITOR mon, WorkspaceId ws_id, WorkspaceCanvasState& st,
                                  WindowId wid) {
  map_dialog_focus_.erase(ws_id);  // focus goes to `wid`
  beginCloseHold(mon, ws_id);
  frames_.erase(mon.get());
  const auto diff = st.selectOnly(wid, nowMs());
  if (diff.arrangement) st.markArranged(*diff.arrangement);
  applyWorkingSetDiff(ws_id, mon, diff);
  restoreFullscreen(ws_id, diff.selected);
}

void MapSession::onWindowClose(PHLWINDOW w) {
  if (!w) return;
  // Hyprland keeps a window object across an unmap and maps it again (a long-lived portal that
  // shows one chooser window each time), and never clears WINDOW_STATE_NO_INITIAL_FOCUS: take
  // back the one tapestry set, so the next map decides afresh.
  if (std::erase_if(agent_no_initial_focus_,
                    [&](const PHLWINDOWREF& ref) { return !ref.lock() || ref.lock() == w; }) != 0)
    w->m_state &= ~Desktop::View::WINDOW_STATE_NO_INITIAL_FOCUS;
  // A dialog closing stops following its window, and so do the dialogs of a window closing: each
  // shows again if tapestry hid it. Hyprland keeps a window's hidden flag across an unmap, so a
  // portal's chooser mapped again later would otherwise come back hidden.
  forgetAgentDialogs(
      [&](const AgentDialog& d) { return d.dialog.lock() == w || d.anchor.lock() == w; }, w);
  syncAgentDialogs();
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
  // A dialog moved away from its window, or back to it (Hyprland sets m_workspace before this).
  syncAgentDialogs();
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

  if (!dst_ws) return;
  const auto dst_nid = dst_ws->numberedID();
  auto* dst_algo = canvasAlgorithmFor(dst_ws);
  if (!dst_nid || !dst_algo) return;

  // A window the agent claimed, brought here from a workspace no monitor shows (where the agent's
  // tools open apps), arrives Map-only: the agent works in it without it joining the user's working
  // set (plan R15). One the user moves from a workspace on screen tiles as usual, claimed or not.
  // Hyprland emits this event from CWindow::moveToWorkspace before it hands the window's layout
  // target to this workspace's layout, so the target still names the workspace it came from, and
  // the window isn't on this layout yet: that is why the hidden check of isCanvasEligibleWindow,
  // which asks this layout, is left out here.
  const auto target = w->layoutTarget();
  const auto src_ws = target ? target->workspace() : nullptr;
  const bool map_only = target && src_ws && src_ws != dst_ws && agentClaims().find(windowAddress(w)) &&
                        !shownOnAnyMonitor(src_ws) && canvasTileable(w);
  if (!map_only && !isCanvasEligibleWindow(w)) return;
  if (map_only) dst_algo->markArriveHidden(target);
  windows_by_id_[wid] = w;
  auto& st = manager_.ensureState(*dst_nid, workingAreaLocal(w->m_monitor.lock()));
  attachWorkspaceIdListener(dst_ws);
  st.admitWindow(wid, /*tiled=*/!map_only, now,
                 map_only ? mapCardSizeFor(*dst_nid, w) : std::nullopt);
  // Its card shows in a Map open there, and the Map stays open.
  if (map_only && st.mapOpen()) {
    if (const auto mon = dst_ws->m_monitor.lock()) damageMapViewport(mon);
  }
}

void MapSession::onWindowFloating(PHLWINDOW w) {
  if (!w || !w->m_workspace) return;
  // A dialog the user tiles is an ordinary window from now on, shown with the rest.
  if (!w->isFloating()) {
    forgetAgentDialogs([&](const AgentDialog& d) { return d.dialog.lock() == w; });
  }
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

// Focus can land on a hidden window. A deliberate request (a keybind, a focus dispatch, an app
// asking for attention) brings it into the tiled working set. Hyprland's own refocusing (after
// a window closes, on a workspace switch, mouse-follows-focus) must not: it would pull in a
// window the user put away. Then focus goes back to a tiled window, or to the Map when none
// is left.
// Hyprland's focus reasons, sorted the way agent::refuseAgentFocus weighs them.
static agent::FocusCause focusCause(Desktop::eFocusReason reason) noexcept {
  constexpr auto kFallback = Desktop::FOCUS_REASON_NEW_WINDOW | Desktop::FOCUS_REASON_UNMAP_WINDOW_TILING |
                             Desktop::FOCUS_REASON_UNMAP_WINDOW_FLOATING |
                             Desktop::FOCUS_REASON_UNMAP_GROUPED_WINDOW | Desktop::FOCUS_REASON_GHOSTS;
  constexpr auto kPointer = Desktop::FOCUS_REASON_FFM | Desktop::FOCUS_REASON_CLICK;
  constexpr auto kUser =
      Desktop::FOCUS_REASON_KEYBIND | Desktop::FOCUS_REASON_DISPATCH_FOCUSWINDOW |
      Desktop::FOCUS_REASON_DISPATCH_MOVEWINDOWINTOGROUP | Desktop::FOCUS_REASON_SWITCH_TO_WINDOW_SOFT |
      Desktop::FOCUS_REASON_SWITCH_TO_WINDOW_HARD | Desktop::FOCUS_REASON_GROUP_CURRENT_WINDOW_CHANGE |
      Desktop::FOCUS_REASON_WORKSPACE_CHANGE | Desktop::FOCUS_REASON_TOGGLE_SPECIAL_WORKSPACE;
  if ((reason & kFallback) != 0) return agent::FocusCause::kFallback;
  if ((reason & kUser) != 0) return agent::FocusCause::kUserChoice;
  if ((reason & kPointer) != 0) return agent::FocusCause::kPointer;
  return agent::FocusCause::kStateChange;
}

// A window the agent holds took focus that the user didn't give it (agent::refuseAgentFocus):
// focus goes back to the window the user had last, outside Hyprland's focus change.
bool MapSession::keepFocusFromAgent(PHLWINDOW w, Desktop::eFocusReason reason) {
  const auto* claim = agentClaims().find(windowAddress(w));
  if (!claim || !agent::refuseAgentFocus(focusCause(reason), *claim, nowMs())) return false;
  LOG(Hyprutils::CLI::LOG_DEBUG, "tapestry: giving focus back from an agent's window (focus reason {:#x})",
      static_cast<uint32_t>(reason));
  if (!g_pEventLoopManager || pending_agent_focus_seq_ != 0) return true;
  const PHLWINDOWREF agent_window = w;
  pending_agent_focus_seq_ = g_pEventLoopManager->doLater([this, agent_window]() {
    pending_agent_focus_seq_ = 0;
    if (!Desktop::focusState() || Desktop::focusState()->window() != agent_window.lock()) return;
    // The user's last window: the most recently focused one that is mapped, shown, on screen and
    // not the agent's.
    PHLWINDOW back;
    for (const auto& ref : Desktop::History::windowTracker()->fullHistory() | std::views::reverse) {
      const auto c = ref.lock();
      if (!c || c == agent_window.lock() || !c->mapped() || c->isHidden() || !c->m_workspace ||
          !c->m_workspace->isVisibleNotCovered() || agentClaims().find(windowAddress(c)))
        continue;
      back = c;
      break;
    }
    Desktop::focusState()->fullWindowFocus(back, Desktop::FOCUS_REASON_DESKTOP_STATE_CHANGE);
  });
  return true;
}

// Hyprland refocusing on its own, which must not bring a hidden window into view (onWindowActive).
static constexpr auto kAutomaticFocus =
    Desktop::FOCUS_REASON_UNMAP_WINDOW_TILING | Desktop::FOCUS_REASON_UNMAP_WINDOW_FLOATING |
    Desktop::FOCUS_REASON_UNMAP_GROUPED_WINDOW | Desktop::FOCUS_REASON_DESKTOP_STATE_CHANGE |
    Desktop::FOCUS_REASON_WORKSPACE_CHANGE | Desktop::FOCUS_REASON_GHOSTS |
    Desktop::FOCUS_REASON_FFM | Desktop::FOCUS_REASON_TOGGLE_SPECIAL_WORKSPACE;

void MapSession::onWindowActive(PHLWINDOW w, Desktop::eFocusReason reason) {
  if (w && keepFocusFromAgent(w, reason)) return;
  // Focus on a dialog hidden with its Map-only window (plan R48) is focus on that window: it comes
  // into the working set the same way, and the dialog shows with it.
  if (w) {
    const auto card_window = mapCardWindowFor(w);
    if (card_window != w && !isHiddenByCanvas(card_window)) {
      // Hidden with its window in the working set: on its card in an open Map, or its tile out of
      // view.
      focusHiddenDialog(w, card_window, reason);
      return;
    }
    w = card_window;
  }
  if (!w || !isHiddenByCanvas(w)) return;
  const auto owning = manager_.workspaceOwningWindow(stableWindowId(w));
  auto* st = owning ? manager_.findState(*owning) : nullptr;

  if (st && (reason & kAutomaticFocus) != 0) {
    moveFocusOffHidden(*owning);
    return;
  }

  if (st) st->markShown(stableWindowId(w));
  showWindow(w);
  syncAgentDialogs();
  if (auto mon = w->m_monitor.lock()) {
    if (isMapOpenOn(mon)) closeMap(mon);
    refreshMonitor(mon);
  }
}

void MapSession::dropAgentDialogFocus(const PHLWINDOW& dialog, const PHLWINDOW& anchor) {
  if (!isHiddenByCanvas(anchor) && agentDialogOnCard(dialog, anchor)) {
    // Not moveFocusOffHidden: a working-set tile is a card in the open Map, and the keys the Map
    // doesn't take would reach it unseen.
    if (!g_pEventLoopManager || pending_dialog_focus_seq_ != 0) return;
    const PHLWINDOWREF dialog_ref = dialog;
    pending_dialog_focus_seq_ = g_pEventLoopManager->doLater([this, dialog_ref]() {
      pending_dialog_focus_seq_ = 0;
      if (Desktop::focusState() && Desktop::focusState()->window() == dialog_ref.lock())
        Desktop::focusState()->fullWindowFocus(nullptr, Desktop::FOCUS_REASON_NEW_WINDOW);
    });
    return;
  }
  auto ws = manager_.workspaceOwningWindow(stableWindowId(anchor));
  if (!ws && anchor->m_workspace) ws = anchor->m_workspace->numberedID();
  if (ws) moveFocusOffHidden(*ws);
}

void MapSession::focusHiddenDialog(const PHLWINDOW& dialog, const PHLWINDOW& anchor,
                                   Desktop::eFocusReason reason) {
  if ((reason & kAutomaticFocus) != 0) {
    dropAgentDialogFocus(dialog, anchor);
    return;
  }
  if (agentDialogOnCard(dialog, anchor)) {
    // On its card in an open Map: the user wants the dialog, so the Map closes and it shows again
    // with its window, keeping the focus (closeMap only refocuses when nothing has it).
    const auto mon = anchor->m_monitor.lock();
    const auto ws = anchor->m_workspace ? anchor->m_workspace->numberedID() : std::nullopt;
    if (!mon || !ws || !isMapOpenOn(mon) || activeNumberedWorkspaceId(mon) != ws || !closeMap(mon)) {
      dropAgentDialogFocus(dialog, anchor);  // a Map not on screen to close
      return;
    }
  }
  if (!dialog->isHidden()) return;  // back on screen
  // Its tile is out of view: the row scrolls it in, and the dialog shows there with the focus.
  // Scrolled directly, not by focusing the tile: with general:modal_parent_blocking Hyprland
  // refuses focus to a window with a modal dialog, which a portal's chooser usually is.
  if (!g_pEventLoopManager || pending_dialog_focus_seq_ != 0) {
    dropAgentDialogFocus(dialog, anchor);
    return;
  }
  const PHLWINDOWREF dialog_ref = dialog, anchor_ref = anchor;
  // Not from inside Hyprland's focus change.
  pending_dialog_focus_seq_ = g_pEventLoopManager->doLater([this, dialog_ref, anchor_ref]() {
    pending_dialog_focus_seq_ = 0;
    const auto dialog = dialog_ref.lock(), anchor = anchor_ref.lock();
    if (!dialog || !anchor || !Desktop::focusState() || Desktop::focusState()->window() != dialog) return;
    if (auto* algo = canvasAlgorithmForWindow(anchor); algo && anchor->layoutTarget())
      algo->revealInRow(anchor->layoutTarget());
    syncAgentDialogs();
    // Still hidden (not in a row, or no room to show it): the keys go elsewhere.
    if (dialog->isHidden()) dropAgentDialogFocus(dialog, anchor);
  });
}

void MapSession::moveFocusOffHidden(WorkspaceId ws_id) {
  if (!g_pEventLoopManager || pending_focus_fix_seq_ != 0) return;
  // Not from inside Hyprland's focus change.
  pending_focus_fix_seq_ = g_pEventLoopManager->doLater([this, ws_id]() {
    pending_focus_fix_seq_ = 0;
    auto* state = manager_.findState(ws_id);
    if (!state || !Desktop::focusState()) return;
    auto focused = Desktop::focusState()->window();
    // Map-only, or a dialog tapestry hid (on its window's card).
    if (!focused || !(isHiddenByCanvas(focused) || mapCardWindowFor(focused) != focused)) return;
    // Not a hidden dialog's own window, and one in view before any other: focusing a tile scrolled
    // out of view scrolls the row to it.
    const auto card_window = mapCardWindowFor(focused);
    for (const bool in_view_only : {true, false}) {
      for (WindowId wid : state->activeWindows()) {
        auto tiled = findWindowById(wid);
        if (!tiled || tiled == card_window || !tiled->mapped() || isHiddenByCanvas(tiled)) continue;
        if (in_view_only && tileShareInView(tiled).value_or(1.0) < 0.5) continue;
        Desktop::focusState()->fullWindowFocus(tiled, Desktop::FOCUS_REASON_DESKTOP_STATE_CHANGE);
        return;
      }
    }
    // Nothing tiled is left: the Map is where the rest of the windows are.
    auto mon = focused->m_monitor.lock();
    if (mon && activeNumberedWorkspaceId(mon) == ws_id && !isMapOpenOn(mon)) {
      openMap(mon);
    } else {
      Desktop::focusState()->fullWindowFocus(nullptr, Desktop::FOCUS_REASON_DESKTOP_STATE_CHANGE);
    }
  });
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
  if (mon) descents_.erase(mon.get());
  if (mon) close_fades_.erase(mon.get());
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
          setMapTitleReserve(workingAreaLocal(m), st->engine().policy());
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
    pruneNonCanvasWorkspaces();
    // Whatever path showed or hid a dialog's window (a focus, the stack's next card, a layout
    // change), the dialog follows it by this frame.
    syncAgentDialogs();
    // Before taking a reference into frames_: ending a hold erases this monitor's frame.
    const bool holding = !isMapOpenOn(mon) && closeHoldActive(mon);
    auto& frame = frames_[mon.get()];
    frame.drawn_this_frame = false;
    frame.needs_next_frame = false;
    if (!isMapOpenOn(mon)) {
      if (holding) {
        frame = close_holds_[mon.get()].frame;  // the Map as it was when it closed
        frame.drawn_this_frame = false;
        frame.needs_next_frame = true;           // keep checking every frame until it ends
        damageMapViewport(mon);
        return;
      }
      frame.valid = false;
      if (const auto ws_id = activeNumberedWorkspaceId(mon); ws_id && closeFadeOpacity(mon, *ws_id))
        damageMapViewport(mon);
      return;
    }
    close_holds_.erase(mon.get());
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
    setMapTitleReserve(draw_box, st->engine().policy());
    st->engine().SetViewport(draw_box, now);
    publishNativeSizes(*ws_id, *st, now);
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
    // An agent's cursor on a card fades out over the frames after its mark (plan R26).
    // So does one on a dialog drawn on a card (plan R48).
    const auto cursor_on = [&](const PHLWINDOW& w) {
      const auto* claim = agentClaimOn(w);
      return claim && agent::markCursorAlpha(*claim, now) > 0.0;
    };
    const bool agent_cursor =
        !agentClaims().claims().empty() &&
        std::ranges::any_of(next_pres.cards, [&](const auto& card) {
          const auto w = findWindowById(card.window);
          if (!w) return false;
          if (cursor_on(w)) return true;
          return std::ranges::any_of(agent_dialogs_, [&](const AgentDialog& d) {
            return d.hidden_by_tapestry && d.anchor.lock() == w && cursor_on(d.dialog.lock());
          });
        });
    frame.needs_next_frame =
        st->engine().animating(now) || descentProgress(mon, *ws_id).has_value() || agent_cursor;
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
    if (!isMapOpenOn(mon) && !close_holds_.contains(mon.get())) {
      drawWorkingGround(ctx, mon);
      return;
    }
    auto it = frames_.find(mon.get());
    if (it == frames_.end() || !it->second.valid || it->second.drawn_this_frame) return;

    it->second.drawn_this_frame = true;
    auto* st = manager_.findState(it->second.workspace_id);
    if (!st) return;

    // 4-phase single-pass Map draw:
    // 1) Scrolling black dotted ground (opaqueRegion culls wallpaper underneath)
    const auto theme = themeFor(mon);
    renderDotGroundPass(ctx, mon, it->second, theme);
    // 2) Per-card interleaved back-to-front: stack edges -> Omarchy header -> native surface -> border
    // While the Map opens (descentProgress), the other cards fade in, and each working-set card is
    // drawn last, on top, its window on the way from its tile into the card with the card's frame
    // around it all the way (cardAround).
    const auto descent = descentProgress(mon, it->second.workspace_id);
    // While Shift-clicks gather a pick, it is the highlighted set and every other card dims, the
    // way a marquee spotlights what it touches.
    const bool picking = st->picking();
    const double pick_dim = st->engine().policy().dim_opacity;
    const auto draw = [&](holodesk::canvas::PresentedCard card, PHLWINDOW w) {
      const bool is_active_in_dwindle = st->activeWindows().contains(card.window);
      const bool is_hidden = st->isHiddenWindow(card.window);
      const bool picked = picking && st->isPicked(card.window);
      if (picking && !picked) card.opacity *= pick_dim;
      renderCardChromeUnder(ctx, mon, card, w, is_active_in_dwindle, it->second.draw_box, theme);
      // Hidden windows stay idle in Map unless they still owe a card-shaped buffer.
      renderNativeCardSurface(ctx, mon, w, card, it->second.draw_box, !is_hidden);
      // The windows of the latest working set (what leaving the Map returns to), plus whatever
      // the Map has selected; while picking, the pick alone.
      const bool highlight = picking ? picked : (card.selected || is_active_in_dwindle);
      renderCardChromeOver(ctx, mon, card, w, highlight, it->second.draw_box, theme);
      drawAgentDialogs(ctx, mon, card, w, it->second.draw_box, theme);
    };
    // While the hold shows the Map as it closed, the cards staying behind are already fading.
    const auto fade_out =
        st->mapOpen() ? std::nullopt : closeFadeOpacity(mon, it->second.workspace_id);
    // The other cards fade in evenly over the descent, not on its fast-settling move curve.
    const double fade_in = descent ? evenFade(descents_.at(mon.get()).progress) : 1.0;
    std::vector<std::pair<holodesk::canvas::PresentedCard, PHLWINDOW>> landing;
    for (const auto& card : it->second.presentation.cards) {
      auto w = findWindowById(card.window);
      // A closed window's card can linger while it animates out: never draw an empty card.
      if (!w || !w->mapped()) continue;
      if (!descent) {
        if (fade_out && !st->activeWindows().contains(card.window)) {
          auto fading = card;
          fading.opacity *= *fade_out;
          draw(fading, w);
          continue;
        }
        draw(card, w);
        continue;
      }
      const auto& tiles = descents_[mon.get()].tiles;
      if (const auto tile = tiles.find(card.window); tile != tiles.end()) {
        const auto& from = tile->second;
        const auto& to = card.hits.content;
        const double p = *descent;
        landing.emplace_back(cardAround(card, {from.x + (to.x - from.x) * p,
                                               from.y + (to.y - from.y) * p,
                                               from.width + (to.width - from.width) * p,
                                               from.height + (to.height - from.height) * p}),
                             w);
        continue;
      }
      auto faded = card;
      faded.opacity *= fade_in;
      draw(faded, w);
    }
    for (const auto& [card, w] : landing) draw(card, w);
    // 3) Front overlays: selection marquee & drop highlight
    renderMapOverlays(ctx, mon, it->second, theme);
    return;
  }

  if (event.stage == RENDER_POST) {
    const auto it = frames_.find(mon.get());
    if ((it != frames_.end() && it->second.valid && it->second.needs_next_frame) ||
        close_fades_.contains(mon.get())) {
      // Called unconditionally while m_renderingActive == true -> sets m_pendingFrame = true ->
      // Renderer.cpp:2506 schedules next VSync even on empty-damage ease-out tails!
      mon->scheduleFrame(Aquamarine::IOutput::AQ_SCHEDULE_ANIMATION);
    }
  }
}

std::string MapSession::focusedWorkspaceMode() const {
  const auto mon = focusedMonitor();
  const auto ws_id = activeNumberedWorkspaceId(mon);
  if (!ws_id || !isCanvasWorkspace(*ws_id)) return "";
  return isMapOpenOn(mon) ? "map" : "working";
}

std::string MapSession::debugJson() const {
  std::string out = "{\"workspaces\":[";
  bool first_ws = true;
  for (const auto& [id, st] : manager_.states()) {
    if (!first_ws) out += ',';
    first_ws = false;
    out += std::format("{{\"id\":{},\"map_open\":{},\"windows\":[", id, st.mapOpen() ? "true" : "false");
    std::vector<std::pair<WindowId, bool>> owned;
    for (WindowId w : st.activeWindows()) owned.emplace_back(w, false);
    for (WindowId w : st.hiddenWindows()) owned.emplace_back(w, true);
    bool first = true;
    for (const auto& [wid, hidden] : owned) {
      if (!first) out += ',';
      first = false;
      const auto it = windows_by_id_.find(wid);
      const auto w = it == windows_by_id_.end() ? nullptr : it->second.lock();
      out += std::format("{{\"id\":{},\"hidden\":{},\"live\":{}", wid, hidden ? "true" : "false",
                         w && w->mapped() ? "true" : "false");
      if (w) {
        const auto box = w->size(Desktop::View::IGeometric::GEOMETRIC_GOAL);
        const auto geo = w->backend().isX11() ? Vector2D{} : w->backend().geometry().box.size();
        out += std::format(",\"class\":\"{}\",\"title\":\"{}\",\"hyprland\":[{:.0f},{:.0f}],\"committed\":[{:.0f},{:.0f}]",
                           jsonEscape(w->metadata().appID()), jsonEscape(w->metadata().title()), box.x, box.y,
                           geo.x, geo.y);
        if (auto surf = w->wlSurface() ? w->wlSurface()->resource() : nullptr) {
          out += std::format(",\"surface\":[{:.0f},{:.0f}],\"buffer\":[{:.0f},{:.0f}],\"subsurfaces\":{}",
                             surf->m_current.size.x, surf->m_current.size.y, surf->m_current.bufferSize.x,
                             surf->m_current.bufferSize.y, surf->m_subsurfaces.size());
        }
      }
      // The window's Map card: its world rectangle, and where the Map last drew it on screen.
      if (const auto* card = holodesk::canvas::WindowCard(st.engine().layout(), wid)) {
        const auto& b = card->bounds;
        out += std::format(",\"card_world\":[{:.1f},{:.1f},{:.1f},{:.1f}]", b.x, b.y, b.width, b.height);
        // The card's size as the window's last published size gives it, and whether it has it.
        if (const auto pub = published_sizes_.find(id); pub != published_sizes_.end()) {
          if (const auto size = pub->second.sizes.find(wid); size != pub->second.sizes.end()) {
            const double ew = size->second.first * pub->second.scale, eh = size->second.second * pub->second.scale;
            out += std::format(",\"card_expected\":[{:.1f},{:.1f}],\"card_matches\":{}", ew, eh,
                               std::abs(b.width - ew) < 0.5 && std::abs(b.height - eh) < 0.5 ? "true" : "false");
          }
        }
        for (const auto& [mon, frame] : frames_) {
          if (!frame.valid || frame.workspace_id != id) continue;
          for (const auto& pc : frame.presentation.cards) {
            if (pc.window != wid) continue;
            out += std::format(",\"card_shown\":[{:.1f},{:.1f},{:.1f},{:.1f}]", pc.bounds.x, pc.bounds.y,
                               pc.bounds.width, pc.bounds.height);
          }
        }
      }
      out += '}';
    }
    out += "]}";
  }
  return out + "]}";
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
  // Workspaces renumbered onto a number without a layout, which keep the canvas (carryCanvasLayout).
  std::string carried = "[";
  for (const auto& [raw, c] : carried_layouts_) {
    if (carried.size() > 1) carried += ',';
    carried += std::to_string(c.id);
  }
  carried += ']';
  // Canvas workspaces laid out as a row on XREAL glasses (glasses_row.hpp).
  std::string rows = "[";
  if (State::workspaceState()) {
    for (const auto& ws : State::workspaceState()->workspacesCopy()) {
      const auto* algo = canvasAlgorithmFor(ws);
      const auto id = ws ? ws->numberedID() : std::nullopt;
      if (!algo || !algo->rowMode() || !id) continue;
      if (rows.size() > 1) rows += ',';
      rows += std::format("{{\"workspace\":{},\"row\":{}}}", *id, algo->rowStatusJson());
    }
  }
  rows += ']';
  // Windows a coding agent has claimed (agent_claims.hpp).
  return std::format(
      "{{\"any_map_open\":{},\"workspaces\":{},\"carried_layouts\":{},\"rows\":{},\"agent_claims\":{}}}",
      anyMapOpen() ? "true" : "false", ws_arr, carried, rows, agentClaimsJson());
}

}  // namespace omarchy::canvas
