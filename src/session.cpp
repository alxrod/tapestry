// SPDX-License-Identifier: MIT
// MapSession implementation: per-workspace CanvasEngines on `canvas` layout workspaces,
// working-set hide/show through CCanvasAlgorithm, the RENDER_PRE/RENDER_PRE_WINDOWS/RENDER_POST
// frame loop, and polite Wayland/X11 close.

#include "session.hpp"
#include "session_internal.hpp"
#include "agent_claims.hpp"
#include "app_windows.hpp"
#include "floating_policy.hpp"
#include "group_report.hpp"
#include "json_escape.hpp"
#include "input.hpp"
#include "aspect_lock.hpp"
#include "canvas_algorithm.hpp"
#include "dot_ground.hpp"
#include "glasses_island.hpp"
#include "render_chrome.hpp"
#include "render_native.hpp"
#include "runtime.hpp"
#include "xreal.hpp"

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
#include <hyprland/src/managers/SessionLockManager.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/managers/fullscreen/FullscreenController.hpp>
#include <hyprland/src/managers/input/InputManager.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/state/MonitorState.hpp>
#include <hyprland/src/state/WorkspaceState.hpp>
#include <hyprland/src/desktop/rule/windowRule/WindowRuleApplicator.hpp>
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

PHLMONITOR focusedMonitor() noexcept {
  if (Desktop::focusState()) {
    if (auto mon = Desktop::focusState()->monitor()) return mon;
  }
  if (State::monitorState() && !State::monitorState()->monitors().empty()) {
    return State::monitorState()->monitors().front();
  }
  return nullptr;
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

bool MapSession::onTapestry(const PHLWINDOW& w) const noexcept {
  return canvasAlgorithmForWindow(w) != nullptr;
}

bool MapSession::keepsTiled(const PHLWINDOW& w) const noexcept {
  if (!w) return false;
  const auto* drag = g_layoutManager ? g_layoutManager->dragController().get() : nullptr;
  return omarchy::canvas::keepsTiled({
      .on_tapestry = onTapestry(w),
      .dialog = hc::floatsByNature(w) || hc::parent(w) != nullptr,
      .pinned = hc::pinned(w),
      .dragged = drag && drag->target() && drag->target() == w->layoutTarget(),
  });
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
      hc::listenRenderStage([this](const hc::RenderStageEvent& e) { onRenderStage(e); }));

  // Every numbered workspace is followed through id changes, so a canvas keeps its layout
  // when Omarchy renumbers it into another monitor's block (see carryCanvasLayout).
  listeners_.push_back(hc::workspaceCreated().listen(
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
  close_holds_.clear();
  descents_.clear();
  level_switches_.clear();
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
  if (bring_timer_ && g_pEventLoopManager) g_pEventLoopManager->removeTimer(bring_timer_);
  bring_timer_.reset();
  pending_bring_.reset();
  // Windows keep no state of tapestry's after it unloads.
  for (const auto& ref : agent_no_initial_focus_) {
    if (const auto w = ref.lock()) hc::setNoInitialFocus(w, false);
  }
  agent_no_initial_focus_.clear();
  // Unlike the canvas's own, the dialogs tapestry hid with their windows aren't the layout's to
  // unhide: show every one now, so none is stranded hidden.
  forgetAgentDialogs([](const AgentDialog&) { return true; });
  map_dialog_focus_.clear();
  // Window groups' chrome: a title being typed is dropped untyped (its group goes with the states
  // below), and nothing drawn for a group outlives the session.
  if (title_edit_) ++title_edit_generation_;
  title_edit_.reset();
  group_blends_.clear();
  pruneGroupTitleWidths([](WorkspaceId, holodesk::canvas::Id) { return false; });
  pruneBreadcrumbs([](WorkspaceId) { return false; });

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
  recent_opens_ = {};
}

PHLWORKSPACE MapSession::findNumberedWorkspace(WorkspaceId ws_id) const {
  if (!State::workspaceState()) return nullptr;
  for (const auto& ws : State::workspaceState()->workspacesCopy()) {
    if (ws && hc::numberedID(ws) == ws_id) return ws;
  }
  return nullptr;
}

void MapSession::attachWorkspaceIdListener(PHLWORKSPACE ws) {
  if (!ws) return;
  const auto id = hc::numberedID(ws);
  if (!id) return;
  if (ws_id_listeners_.contains(ws.get())) return;
  WP<hc::Workspace> weak_ws = ws;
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
  const auto new_id_opt = hc::numberedID(ws);
  LOG(Hyprutils::CLI::LOG_DEBUG, "tapestry: workspace {} changed id to {}", old_id,
      new_id_opt ? *new_id_opt : 0);
  if (!new_id_opt || *new_id_opt == old_id) return;
  const WorkspaceId new_id = *new_id_opt;

  if (auto it = ws_id_listeners_.find(ws.get()); it != ws_id_listeners_.end()) {
    it->second.first = new_id;
  }

  carryCanvasLayout(ws, new_id);
  if (manager_.renameWorkspace(old_id, new_id)) renumberGroupChrome(old_id, new_id);
}

// The workspace's state moved to its new number, its level table and the count of the sizes
// published to its engines with it (renameWorkspace): what the group chrome keeps for it by number
// goes along, and whatever was kept for the state the new number replaced goes.
void MapSession::renumberGroupChrome(WorkspaceId old_id, WorkspaceId new_id) {
  renumberWorkspaceKeys(group_blends_, old_id, new_id);
  renumberDrawnGroupChrome(old_id, new_id);
  if (!title_edit_) return;
  if (title_edit_->workspace == old_id) {
    title_edit_->workspace = new_id;
  } else if (title_edit_->workspace == new_id) {
    // Its group's workspace is gone, and the number is now another's, whose groups are numbered
    // apart: nothing to name.
    title_edit_.reset();
    ++title_edit_generation_;
  }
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

void MapSession::dropCarriedLayout(hc::Workspace* ws) {
  const auto it = carried_layouts_.find(ws);
  if (it == carried_layouts_.end()) return;
  if (it->second.rule) it->second.rule->setEnabled(false);
  carried_layouts_.erase(it);
}

void MapSession::reapplyCarriedLayouts() {
  std::vector<std::pair<PHLWORKSPACE, WorkspaceId>> keep;
  for (const auto& [raw, carried] : carried_layouts_) {
    const auto ws = carried.workspace.lock();
    if (ws && hc::numberedID(ws) == carried.id) keep.emplace_back(ws, carried.id);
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
    if (!w || !hc::mapped(w) || !w->m_workspace) continue;
    if (hc::numberedID(w->m_workspace) != ws_id || !isCanvasEligibleWindow(w)) continue;
    const WindowId wid = stableWindowId(w);
    windows_by_id_[wid] = w;
    state.admitWindow(wid, /*tiled=*/!isHiddenByCanvas(w), now);
  }
}

// A card must always have a live window behind it. Drop any window that is gone, unmapped,
// on another workspace, or no longer tiled-eligible, even if its close event was missed.
// Only windows: a window group's card is never tiled or hidden, so it is never pruned here; it goes
// when its group is left empty (WorkspaceCanvasState::removeWindow).
void MapSession::pruneDeadWindows(WorkspaceId ws_id, WorkspaceCanvasState& state, double now) {
  std::vector<WindowId> owned(state.activeWindows().begin(), state.activeWindows().end());
  owned.insert(owned.end(), state.hiddenWindows().begin(), state.hiddenWindows().end());
  for (WindowId wid : owned) {
    auto w = findWindowById(wid);
    const bool live = w && hc::mapped(w) && w->m_workspace && hc::numberedID(w->m_workspace) == ws_id &&
                      isCanvasEligibleWindow(w);
    if (live) continue;
    followViewChange(ws_id, state, state.removeWindow(wid, now));
    if (!w) windows_by_id_.erase(wid);
  }
}

void MapSession::hideWindow(PHLWINDOW w) {
  if (auto* algo = canvasAlgorithmForWindow(w); algo && w->layoutTarget()) {
    algo->hide(w->layoutTarget());
    keepClaimedAwake(w);
  }
}

void MapSession::showWindow(PHLWINDOW w) {
  if (auto* algo = canvasAlgorithmForWindow(w); algo && w->layoutTarget()) {
    algo->show(w->layoutTarget());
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
  if (!hc::isX11(w)) {
    const auto geo = hc::geometrySize(w);
    if (geo.x >= 1 && geo.y >= 1) return geo;
  }
  return w->size(Desktop::View::IGeometric::GEOMETRIC_CURRENT);
}

// The scale `state`'s cards are at now (publishNativeSizes); 1.3 before its first publication.
double cardScale(const WorkspaceCanvasState* state) noexcept {
  const double scale = state ? state->publishedSizes().scale : 0;
  return scale > 0 ? scale : kNativeLogicalToWorld;
}

}  // namespace

// The card `w` gets on `ws_id`'s Map, in world units: its window's size at the scale that Map's
// cards have now (publishNativeSizes), so a Map-only card is placed at the size it will have.
std::optional<std::pair<double, double>> MapSession::mapCardSizeFor(WorkspaceId ws_id, PHLWINDOW w) const {
  const auto size = appliedLogicalSize(w);
  if (size.x < 1 || size.y < 1) return std::nullopt;
  const double scale = cardScale(manager_.findState(ws_id));
  return std::pair{std::round(size.x) * scale, std::round(size.y) * scale};
}

void MapSession::arrangeWorkingSet(WorkspaceId /*ws_id*/, WorkspaceCanvasState& state, double now, bool force) {
  std::vector<std::pair<WindowId, holodesk::canvas::Bounds>> tiles;
  for (WindowId wid : state.activeWindows()) {
    auto w = findWindowById(wid);
    if (!w || !hc::mapped(w) || isHiddenByCanvas(w)) continue;
    const auto pos = w->position(Desktop::View::IGeometric::GEOMETRIC_GOAL);
    const auto size = w->size(Desktop::View::IGeometric::GEOMETRIC_GOAL);
    tiles.emplace_back(wid, holodesk::canvas::Bounds{pos.x, pos.y, size.x, size.y});
  }
  state.arrangeMapLikeTiles(tiles, cardScale(&state), now, force);
}

void MapSession::publishNativeSizes(WorkspaceId ws_id, WorkspaceCanvasState& state, double now) {
  std::map<WindowId, std::pair<double, double>> sizes;
  // The windows whose cards are in the Map viewed. A window whose card waits in another level's
  // Map gets its size there when that level is viewed again (levelsGeneration moves).
  for (WindowId wid : state.levelWindows(state.viewedLevel())) {
    auto w = findWindowById(wid);
    if (!w || !hc::mapped(w)) continue;
    const auto size = appliedLogicalSize(w);
    if (size.x < 1 || size.y < 1) continue;
    sizes[wid] = {std::round(size.x), std::round(size.y)};
  }
  const double scale = mapCardScale(sizes, state.engine().policy());
  const auto outcome = state.publishNativeSizes(std::move(sizes), scale);
  if (outcome == WorkspaceCanvasState::Publication::kRefused) {
    // Its windows' cards stay blank until one is taken. Logged once, not each frame it's retried.
    if (state.publishedSizes().refusals == 1)
      Log::logger->log(Log::WARN, std::format("tapestry: workspace {}'s Map refused its windows' sizes "
                                              "(configuration {})",
                                              ws_id, state.publishedSizes().configuration + 1));
    return;
  }
  if (outcome != WorkspaceCanvasState::Publication::kPublished &&
      outcome != WorkspaceCanvasState::Publication::kRepublished)
    return;
  // Cards an agent placed go back where it put them (WorkspaceCanvasState::reapplyPlacements).
  state.reapplyPlacements(now);
  // canvas-core re-fits cards to new sizes with its own collision repair, which can nudge the
  // working set out of its tiled arrangement: lay it out again while the Map shows it (the tiled
  // level's Map; another level's holds none of its cards). Only for a size that is new: the same
  // sizes again after a level switch or a group op move no card, and must not snap hand-dragged
  // working-set cards back.
  if (outcome == WorkspaceCanvasState::Publication::kPublished && state.mapOpen() &&
      state.viewedLevel() == state.tiledLevel())
    arrangeWorkingSet(ws_id, state, now, /*force=*/true);
}

std::optional<TargetArrangement> MapSession::resolveArrangement(const WorkingArrangement& a) {
  if (a.leaf()) {
    auto w = findWindowById(a.window);
    if (!w || !hc::mapped(w) || !w->layoutTarget()) return std::nullopt;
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
  if (!w || !hc::mapped(w) || !Fullscreen::controller() || isHiddenByCanvas(w)) return;
  if (!w->m_workspace || hc::numberedID(w->m_workspace) != ws_id) return;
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
        if (!w || !hc::mapped(w) || hc::isX11(w)) continue;
        const auto want = w->size(Desktop::View::IGeometric::GEOMETRIC_GOAL);
        const auto have = hc::geometrySize(w);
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
    if (!w || !hc::mapped(w)) continue;
    // setValue keeps the goal (the tile) and restarts the move toward it from here.
    w->positionAnimation()->setValue(Vector2D{mon->m_position.x + from.x, mon->m_position.y + from.y});
    w->sizeAnimation()->setValue(Vector2D{from.width, from.height});
    // setValue skips the update callbacks that re-fit the decorations to the window, so this
    // frame would draw the border at the card's corner but still at the tile's size: a ghost
    // outline that later frames never damage, so it lingers beside the growing window.
    hc::updateDecorations(w);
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

// A group's own Map's cards, each card's top item and its bounds, in its cards' order: what
// renderGroupCard lays its thumbnails out from.
std::vector<std::pair<holodesk::canvas::Id, holodesk::canvas::Bounds>> levelMembers(
    const WorkspaceCanvasState& st, GroupId group) {
  std::vector<std::pair<holodesk::canvas::Id, holodesk::canvas::Bounds>> out;
  if (const auto* eng = st.engineFor(group))
    for (const auto& c : eng->layout().cards)
      if (const auto top = holodesk::canvas::Top(c)) out.emplace_back(top, c.bounds);
  return out;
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

namespace {
// The edge markers a closing Map still fades: all but those for windows back in the working set,
// which Hyprland draws in their tiles. renderEdgeMarkers reads only the draw box and the markers,
// so they are all the copy carries.
MonitorMapFrame closingMarkers(const MonitorMapFrame& frame, const WorkspaceCanvasState& st) {
  MonitorMapFrame fading;
  fading.draw_box = frame.draw_box;
  for (const auto& m : frame.markers)
    if (m.more || !st.activeWindows().contains(m.window)) fading.markers.push_back(m);
  return fading;
}
}  // namespace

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
    if (isGroupCard(card.window)) {  // a window group's card fades out with the cards around it
      card.opacity *= *opacity;
      GroupCardLook look;
      look.workspace = *ws_id;
      renderGroupCard(ctx, mon, card, *st, look, frame.draw_box, theme);
      continue;
    }
    auto w = findWindowById(card.window);
    if (!w || !hc::mapped(w) || !w->m_workspace || hc::numberedID(w->m_workspace) != *ws_id) continue;
    if (!isHiddenByCanvas(w)) continue;
    card.opacity *= *opacity;
    renderCardChromeUnder(ctx, mon, card, w, /*active_in_dwindle=*/false, frame.draw_box, theme,
                          st->viewedLevel() != kTopLevel);
    renderNativeCardSurface(ctx, mon, w, card, frame.draw_box, /*send_frame_callbacks=*/false);
    renderCardChromeOver(ctx, mon, card, w, card.selected, frame.draw_box, theme);
    drawAgentDialogs(ctx, mon, card, w, frame.draw_box, theme);
  }
  // The markers fade with these cards.
  renderEdgeMarkers(ctx, mon, closingMarkers(frame, *st), theme, static_cast<float>(*opacity));
}

void MapSession::beginLevelSwitch(PHLMONITOR mon, WorkspaceId ws_id, const WorkspaceCanvasState& st) {
  if (!mon) return;
  const auto fit = frames_.find(mon.get());
  if (fit == frames_.end() || !fit->second.valid || fit->second.workspace_id != ws_id ||
      !Animation::mgr() || !Config::animationTree()) {
    level_switches_.erase(mon.get());  // nothing drawn to move from: the level cuts, as before
    return;
  }
  const auto& frame = fit->second;
  LevelSwitch next;
  next.workspace = ws_id;
  next.from_frame = frame;
  next.from_camera_x = frame.camera_x;
  next.from_camera_y = frame.camera_y;
  const auto running = level_switches_.find(mon.get());
  const bool continues = running != level_switches_.end() && running->second.workspace == ws_id;
  if (continues && !running->second.drawn.empty()) {
    // Partway through another: from where it drew everything last, its ground included.
    next.from = level_transition::placesDrawn(running->second.drawn);
    next.cards = std::move(running->second.cards);
    next.from_camera_x = running->second.camera_x;
    next.from_camera_y = running->second.camera_y;
  } else if (continues) {
    // Another began since the last frame and has drawn nothing yet: from where that one started.
    next.from = std::move(running->second.from);
    next.cards = std::move(running->second.cards);
    next.from_frame = std::move(running->second.from_frame);
    next.from_camera_x = running->second.from_camera_x;
    next.from_camera_y = running->second.from_camera_y;
  } else {
    next.from = level_transition::placesOf(frame.presentation.cards, frame.draw_box,
                                           [&](GroupId g) { return levelMembers(st, g); });
  }
  for (const auto& card : frame.presentation.cards) next.cards[card.window] = card;
  Animation::mgr()->createAnimation(0.F, next.progress,
                                    Config::animationTree()->getAnimationPropertyConfig("windowsMove"),
                                    AVARDAMAGE_NONE);
  *next.progress = 1.F;
  level_switches_[mon.get()] = std::move(next);
}

std::optional<std::pair<double, double>> MapSession::levelSwitchProgress(PHLMONITOR mon, WorkspaceId ws_id) {
  if (!mon) return std::nullopt;
  const auto it = level_switches_.find(mon.get());
  if (it == level_switches_.end()) return std::nullopt;
  const auto& sw = it->second;
  if (sw.workspace != ws_id || !sw.progress || !sw.progress->isBeingAnimated()) {
    level_switches_.erase(it);
    damageMapViewport(mon);  // the frame after draws the level as the Map always does
    return std::nullopt;
  }
  return std::pair{static_cast<double>(sw.progress->value()), evenFade(sw.progress)};
}

BreadcrumbPointer MapSession::breadcrumbPointerOn(PHLMONITOR mon, const MonitorMapFrame& frame,
                                                  const WorkspaceCanvasState& st) {
  BreadcrumbPointer pointer;
  if (g_pInputManager) {
    const auto at = g_pInputManager->getMouseCoordsInternal();
    if (mon->logicalBox().containsPoint(at)) {
      pointer.at = holodesk::canvas::Point{at.x - mon->m_position.x, at.y - mon->m_position.y};
      pointer.map_has_pointer = mapHasPointerAt(at, mon);
      pointer.on_marker = edge_markers::at(frame.markers, *pointer.at) != 0;
    }
  }
  pointer.gesture_active = st.engine().gesture().kind != holodesk::canvas::GestureKind::kIdle;
  return pointer;
}

// The Map between two levels (level_transition.hpp). The ground glides from the level left's
// camera to this one's, the short way round the dot grid. The level left fades where it was, the
// level shown fades in, and every item in both moves between its places on top, a window between
// thumbnail and card with its card's title bar and frame scaled with it and faded in or out as
// far as it is a card. The breadcrumb and edge markers cross-fade, and only the level shown's
// take a press.
void MapSession::drawLevelSwitch(Render::CRenderContext& ctx, PHLMONITOR mon, MonitorMapFrame& frame,
                                 const WorkspaceCanvasState& st, const CanvasTheme& theme, double move,
                                 double fade) {
  auto& sw = level_switches_.at(mon.get());

  // 1) The ground. Its pitch in world units as the ground draws it, each tile rounded to whole
  // pixels: unrounded, the difference over two cameras thousands of units apart would move the dots
  // off where the level left drew them on the first frame.
  const double zoom = holodesk::canvas::MapScale(frame.map_viewport);
  const auto dots =
      computeDotGround(frame.map_viewport, frame.draw_box, frame.camera_x, frame.camera_y, mon->m_scale, theme.dots);
  const double pitch = zoom > 0.0 && mon->m_scale > 0.0 ? dots.tile_px / (mon->m_scale * zoom) : 0.0;
  sw.camera_x = level_transition::glide(sw.from_camera_x, frame.camera_x, pitch, move);
  sw.camera_y = level_transition::glide(sw.from_camera_y, frame.camera_y, pitch, move);
  const double cam_x = frame.camera_x, cam_y = frame.camera_y;
  frame.camera_x = sw.camera_x;
  frame.camera_y = sw.camera_y;
  renderDotGroundPass(ctx, mon, frame, theme);
  frame.camera_x = cam_x;
  frame.camera_y = cam_y;

  // 2) Every item where the switch has it.
  const auto to = level_transition::placesOf(frame.presentation.cards, frame.draw_box,
                                             [&](GroupId g) { return levelMembers(st, g); });
  sw.drawn = level_transition::blend(sw.from, to, move, fade, frame.draw_box);
  std::map<holodesk::canvas::Id, const holodesk::canvas::PresentedCard*> live;
  for (const auto& card : frame.presentation.cards) live[card.window] = &card;
  // Its card in the level shown, else as the level left had it (`old`: that level's header, the
  // minus inside a group): a member only ever a thumbnail has none, and needs none.
  struct Template {
    const holodesk::canvas::PresentedCard* card = nullptr;
    bool old = false;
  };
  const auto card_of = [&](holodesk::canvas::Id item) -> Template {
    if (const auto l = live.find(item); l != live.end()) return {l->second, false};
    if (const auto c = sw.cards.find(item); c != sw.cards.end()) return {&c->second, true};
    return {};
  };
  const bool inside_group = st.viewedLevel() != kTopLevel;
  const bool left_inside_group = !sw.from_frame.breadcrumb_path.empty();  // levelPath(top) is empty
  const double now = nowMs();
  for (const auto& d : sw.drawn) {
    const auto& p = d.place;
    const float alpha = static_cast<float>(std::clamp(p.alpha, 0.0, 1.0));
    if (!(alpha > 0.0f)) continue;
    if (isGroupCard(p.item)) {
      const GroupId group = groupOfCard(p.item);
      if (!st.hasLevel(group)) continue;
      // Its card's chrome as far as it is a card, its thumbnail's frame for the rest; never its
      // members, each a place of its own.
      if (p.card > 0.0)
        if (const auto* tpl = card_of(p.item).card) {
          auto card = level_transition::cardMapped(*tpl, tpl->bounds, p.rect);
          card.opacity = tpl->opacity * alpha * p.card;
          GroupCardLook look;
          look.workspace = frame.workspace_id;
          look.highlight =
              tpl->selected || (!st.activeWindows().empty() && st.isAncestorOrSelf(group, st.tiledLevel()));
          look.members = false;
          look.now = now;
          renderGroupCard(ctx, mon, card, st, look, frame.draw_box, theme);
        }
      if (p.card < 1.0)
        renderThumbnail(ctx, mon, st, p.item, p.rect, p.clip, p.depth, p.corner_scale,
                        alpha * static_cast<float>(1.0 - p.card), theme);
      continue;
    }
    auto w = findWindowById(p.item);
    if (!w || !hc::mapped(w)) continue;
    // A window: its card's chrome scaled with it, under and over it, as far as it is a card. Its
    // surface is drawn as a card draws it (square under the title bar, the app's frame callbacks
    // sent while it is in view) once it is more card than thumbnail, else as a thumbnail draws it,
    // so each end matches the Map's own frame.
    const auto tpl = card_of(p.item);
    std::optional<holodesk::canvas::PresentedCard> chrome;
    if (p.card > 0.0 && tpl.card) {
      chrome = level_transition::cardMapped(*tpl.card, tpl.card->hits.content, p.rect);
      chrome->opacity = tpl.card->opacity * alpha * p.card;
    }
    const bool active = st.activeWindows().contains(p.item);
    if (chrome)
      renderCardChromeUnder(ctx, mon, *chrome, w, active, p.clip, theme, tpl.old ? left_inside_group : inside_group);
    if (chrome && p.card >= 0.5) {
      auto body = *chrome;
      body.opacity = tpl.card->opacity * alpha;
      renderNativeCardSurface(ctx, mon, w, body, p.clip, !st.isHiddenWindow(p.item));
    } else {
      renderThumbnail(ctx, mon, st, p.item, p.rect, p.clip, p.depth, p.corner_scale, alpha, theme);
    }
    if (chrome) {
      renderCardChromeOver(ctx, mon, *chrome, w, active || chrome->selected, p.clip, theme);
      if (p.card >= 0.5) drawAgentDialogs(ctx, mon, *chrome, w, p.clip, theme);
    }
  }

  // 3) The marquee and drop highlight; the breadcrumbs and edge markers cross-fading.
  renderMapOverlays(ctx, mon, frame, theme);
  const auto out = static_cast<float>(1.0 - fade), in = static_cast<float>(fade);
  renderBreadcrumb(ctx, mon, sw.from_frame, theme, out, nullptr);
  renderEdgeMarkers(ctx, mon, sw.from_frame, theme, out);
  const auto pointer = breadcrumbPointerOn(mon, frame, st);
  renderBreadcrumb(ctx, mon, frame, theme, in, &pointer);
  renderEdgeMarkers(ctx, mon, frame, theme, in);
}

bool MapSession::mapDrawsWindow(PHLWINDOW w, PHLMONITOR mon) const noexcept {
  if (!w || !mon) return false;
  if (isMapOpenOn(mon)) return isWindowManagedInMap(w, mon);
  const auto it = close_holds_.find(mon.get());
  if (it == close_holds_.end()) return false;
  const auto* st = manager_.findState(it->second.workspace);
  if (st && st->ownsWindow(stableWindowId(w))) return true;
  return it->second.waits(w);
}

// A canvas workspace in working mode keeps the Map's dotted ground behind its tiles (over the
// wallpaper, off the glasses), at the Map's camera so the dots don't jump when the Map
// opens or closes. So does the area a fullscreen or maximized window leaves uncovered because it
// keeps its shape (an aspect tag, aspect_lock.cpp), on any workspace: all of the monitor when
// fullscreen.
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
      // While the Map moves between levels, where the switch's gliding ground has its dots.
      if (const auto sw = level_switches_.find(mon.get()); sw != level_switches_.end() && !sw->second.drawn.empty()) {
        ground.camera_x = sw->second.camera_x;
        ground.camera_y = sw->second.camera_y;
      }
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
  // On the glasses black is see-through, so a wallpaper there would hang in the room: they keep
  // the plain ground, unless they are in the laptop's theme (glasses_look.hpp).
  theme.wallpaper = mon && glassesLook(mon).wallpaper;
  if (theme.wallpaper)
    theme.dots = {DotGroundTokens::kWallpaperGridPitchDip, DotGroundTokens::kWallpaperDotSolidRadiusDip,
                  DotGroundTokens::kWallpaperDotFadeRadiusDip};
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
                                     const WorkingSetDiff& diff, bool focus) {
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
  if (focus && !diff.selected.empty() && Desktop::focusState()) {
    if (auto w = findWindowById(diff.selected.front())) {
      Desktop::focusState()->fullWindowFocus(w, Desktop::FOCUS_REASON_CLICK);
    }
  }
  refreshMonitor(mon);
  // An agent's dialogs come and go with the windows they belong to.
  syncAgentDialogs();
  keepClaimedWindowsAwake();  // the arrangement hid the rest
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
  // Already open: nothing to do. `tapestry-map open` (the config's SUPER+E) can reach here while a
  // dialog or the omnibar above the Map has the keys; opening again would reset the trail of
  // levels, replay the descent and tell the tour the Map opened.
  if (isMapOpenOn(mon)) return true;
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
      if (!w || !hc::mapped(w) || !w->m_workspace || hc::numberedID(w->m_workspace) != *ws_id_opt) continue;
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

  // The Map opens on the tiled level, whose windows focus mode shows, with no trail of levels
  // climbed out of. Every close leaves that level viewed already; this only guards against a
  // close that didn't. Its engine is sized and its cards published next, whichever it is.
  st->openOnTiledLevel(now);
  setMapTitleReserve(workingAreaLocal(mon), st->engine().policy());
  st->engine().SetViewport(workingAreaLocal(mon), now);
  // SUPER+F is set aside for the Map: a full-width window goes back to its width before, before
  // the Map reads the windows' sizes (and is frozen), so its card is that size. It is full width
  // again when the Map closes or picks it (setFrozen(false)).
  if (auto* algo = canvasAlgorithmFor(mon->m_activeWorkspace)) algo->setFullWidthAside();
  publishNativeSizes(ws_id, *st, now);
  // Every card at its window's size, whatever resized it since (a repair, an earlier fit
  // canvas-core refused): the Map shows each window as Working mode left it.
  if (!st->engine().RefitNativeCards())
    Log::logger->log(Log::WARN, "tapestry: a Map card doesn't match its window's size: {}",
                     st->engine().notice().empty() ? "a gesture holds the layout" : st->engine().notice());
  // The working set's cards sit together the way dwindle tiles them, others pushed aside; bare
  // ground wider than a window between cards closes up; and the Map opens scrolled to the working
  // set: centered on the average of its cards, wherever it was before.
  arrangeWorkingSet(ws_id, *st, now, /*force=*/false);
  st->openOnWorkingSet(now);
  if (auto* algo = canvasAlgorithmFor(mon->m_activeWorkspace)) algo->setFrozen(true);
  st->setMapOpen(true);
  // The edge markers' icons, looked up now so a Map frame only decodes a known file, and before
  // the descent so the scan's time doesn't come out of its first frames.
  {
    std::vector<std::string> classes;
    for (const auto& card : st->engine().layout().cards)
      for (const WindowId id : card.windows)
        if (const auto w = findWindowById(id)) classes.push_back(hc::appID(w));
    warmAppIcons(classes);
  }
  level_switches_.erase(mon.get());
  beginDescent(mon, ws_id, std::move(tiles));

  // Clear keyboard focus off dwindle windows while Map is open (never stealing qconsole/dialogs).
  // An agent's dialog goes onto its window's card (agentDialogOnCard), where no key can reach it, so
  // it gives up focus too: the Map takes the keys, and closeMap gives the focus back.
  map_dialog_focus_.erase(ws_id);
  if (Desktop::focusState()) {
    auto focused = Desktop::focusState()->window();
    const auto* tracked = findAgentDialog(focused);
    const bool dialog_on_card = tracked && agentDialogOnCard(focused, tracked->anchor.lock());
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
  postTourEvent("map-open", ws_id);
  return true;
}

// Esc and every plain close: the model's escape goes back to the tiled level's Map and closes it.
// With nothing tiled, leaving would show an empty desktop: it leaves with the window nearest the
// one closed last instead (kCommitted); with no windows at all, the Map stays open (kNone).
bool MapSession::closeMap(PHLMONITOR mon) {
  if (!mon) mon = focusedMonitor();
  if (!mon) return false;
  auto* st = activeMapStateForMonitor(mon);
  if (!st || !st->mapOpen()) return false;
  applyNavigation(mon, *st, st->escape(nowMs()), tour::Leave::kDismiss);
  return !st->mapOpen();
}

void MapSession::finishMapClose(PHLMONITOR mon, WorkspaceId ws_id, WorkspaceCanvasState& st,
                                const WorkingSetDiff& diff) {
  if (auto* algo = canvasAlgorithmFor(mon->m_activeWorkspace)) algo->setFrozen(false);
  beginCloseHold(mon, ws_id);
  // Windows a group op took out of the tiled level while the Map was open: focus mode shows one
  // level's windows, so they go back to the Map as it closes. Before the fullscreen window comes
  // back and focus returns, so neither lands on one of them.
  for (WindowId wid : diff.to_hide)
    if (auto w = findWindowById(wid)) hideWindow(w);
  frames_.erase(mon.get());
  descents_.erase(mon.get());
  restoreFullscreen(ws_id, std::nullopt);
  // The agent's dialogs of working-set windows come off their cards (the hold keeps them back).
  syncAgentDialogs();

  // Restore focus to an active dwindle window on this workspace if nothing non-canvas holds focus;
  // to the agent's dialog that had it as the Map opened, if it is back on screen.
  PHLWINDOW dialog_focus;
  if (const auto it = map_dialog_focus_.find(ws_id); it != map_dialog_focus_.end()) {
    dialog_focus = it->second.lock();
    map_dialog_focus_.erase(it);
  }
  if (Desktop::focusState() && !Desktop::focusState()->window()) {
    if (dialog_focus && hc::mapped(dialog_focus) && !dialog_focus->isHidden()) {
      // Not a fallback, which an agent's window refuses (agent::refuseAgentFocus): the user had it.
      Desktop::focusState()->fullWindowFocus(dialog_focus, Desktop::FOCUS_REASON_DESKTOP_STATE_CHANGE);
    } else if (auto* algo = canvasAlgorithmFor(mon->m_activeWorkspace);
               algo && algo->fullWidthWindow() && hc::mapped(algo->fullWidthWindow())) {
      // The window SUPER+F made full width, full width again (setFrozen(false) above), as
      // restoreFullscreen focuses a window it puts back in fullscreen. One a group op took out of
      // the tiled level was hidden above, which took it out of the row.
      Desktop::focusState()->fullWindowFocus(algo->fullWidthWindow(), Desktop::FOCUS_REASON_NEW_WINDOW);
    } else if (!st.activeWindows().empty()) {
      if (auto w = findWindowById(*st.activeWindows().begin())) {
        Desktop::focusState()->fullWindowFocus(w, Desktop::FOCUS_REASON_NEW_WINDOW);
      }
    }
  }

  mon->recheckSolitary();
  if (g_pHyprRenderer) g_pHyprRenderer->damageBox(mon->logicalBox());
  // The window under the pointer gets pointer focus again, and with it its own cursor.
  if (!anyMapOpen()) releaseMapCursor();
  if (g_pInputManager) g_pInputManager->simulateMouseMovement();
  mapClosed();
  postMapLeft(ws_id, st, tour::Leave::kDismiss);
}

void MapSession::showViewedLevel(PHLMONITOR mon, WorkspaceId ws_id, WorkspaceCanvasState& st, bool cut) {
  if (cut && mon) level_switches_.erase(mon.get());
  const double now = nowMs();
  // The descent lands the tiled level's windows in their cards, which this Map doesn't show.
  descents_.erase(mon.get());
  setMapTitleReserve(workingAreaLocal(mon), st.engine().policy());
  st.engine().SetViewport(workingAreaLocal(mon), now);
  publishNativeSizes(ws_id, st, now);
  // The edge markers' icons for the windows of this level, as openMap looks them up.
  std::vector<std::string> classes;
  for (const WindowId id : st.levelWindows(st.viewedLevel()))
    if (const auto w = findWindowById(id)) classes.push_back(hc::appID(w));
  warmAppIcons(classes);
  damageMapViewport(mon);
  mon->scheduleFrame(Aquamarine::IOutput::AQ_SCHEDULE_ANIMATION);
}

void MapSession::followViewChange(WorkspaceId ws_id, WorkspaceCanvasState& st, const WindowRemoveOutcome& outcome) {
  dropStaleTitleEdit();  // the window that left may have been its group's last
  if (!outcome.view_changed || !st.mapOpen()) return;
  const auto ws = findNumberedWorkspace(ws_id);
  const auto mon = ws ? ws->m_monitor.lock() : nullptr;
  if (mon && activeNumberedWorkspaceId(mon) == ws_id) showViewedLevel(mon, ws_id, st);
}

bool MapSession::applyNavigation(PHLMONITOR mon, WorkspaceCanvasState& st, const NavResult& result,
                                 tour::Leave how) {
  const auto ws_id = activeNumberedWorkspaceId(mon);
  if (!ws_id || manager_.findState(*ws_id) != &st) {
    // Not the Map shown on `mon` (callers pass activeMapStateForMonitor(mon), so this is a
    // caller's mistake). A close or commit has already closed the model's Map all the same: its
    // workspace's layout must not stay frozen with no Map to unfreeze it.
    if (result.action == NavAction::kCloseMap || result.action == NavAction::kCommitted) {
      for (const auto& [id, state] : manager_.states())
        if (&state == &st)
          if (auto* algo = canvasAlgorithmFor(findNumberedWorkspace(id))) algo->setFrozen(false);
    }
    return false;
  }
  switch (result.action) {
    case NavAction::kNone:
      // Refused, or the Map stays: still open on another level if the move left one viewed (Esc
      // with no window anywhere goes back to the tiled level's Map and stays there).
      if (!result.level_changed || !st.mapOpen()) return false;
      // A level a group op changed shows at once; any other change of level moves.
      if (!result.forced) beginLevelSwitch(mon, *ws_id, st);
      showViewedLevel(mon, *ws_id, st, /*cut=*/result.forced);
      return true;
    case NavAction::kSwitchedLevel:
      beginLevelSwitch(mon, *ws_id, st);
      showViewedLevel(mon, *ws_id, st, /*cut=*/false);
      return true;
    case NavAction::kCloseMap:
      finishMapClose(mon, *ws_id, st, result.diff);
      return true;
    case NavAction::kCommitted:
      // Every navigator move but focusFromOutside acts only on an open Map.
      leaveMapWith(mon, *ws_id, st, result.diff, /*was_open=*/true, how);
      return true;
  }
  return false;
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
  dropStaleTitleEdit();  // a group op (the last window lifted out) may have taken its group away
  pruneGroupChrome();
  for (WindowId wid : state.takeCloseEffects()) {
    if (auto w = findWindowById(wid)) politeCloseWindow(w);
  }
  const auto ws_id = activeNumberedWorkspaceId(mon);
  if (ws_id) {
    const bool was_open = state.mapOpen();
    const auto diff = state.consumeMapSelectionIfReady(now);
    leaveMapWith(mon, *ws_id, state, diff, was_open,
                 committing_picks_           ? tour::Leave::kSuperPick
                 : diff.selected.size() == 1 ? tour::Leave::kPick
                                             : tour::Leave::kMarquee);
    if (diff.selection_committed) return;  // applyWorkingSetDiff redrew the monitor
  }
  damageMapViewport(mon);
  mon->scheduleFrame(Aquamarine::IOutput::AQ_SCHEDULE_ANIMATION);
}

void MapSession::leaveMapWith(PHLMONITOR mon, WorkspaceId ws_id, WorkspaceCanvasState& st,
                              const WorkingSetDiff& diff, bool was_open, tour::Leave how, bool focus) {
  const bool closed = was_open && !st.mapOpen();
  if (closed) {
    beginCloseHold(mon, ws_id);
    if (auto* algo = canvasAlgorithmFor(findNumberedWorkspace(ws_id))) algo->setFrozen(false);
  }
  if (diff.selection_committed) {
    // Picked in the Map: the Map already shows this arrangement.
    if (diff.arrangement) st.markArranged(*diff.arrangement);
    map_dialog_focus_.erase(ws_id);  // focus goes to the pick
    applyWorkingSetDiff(ws_id, mon, diff, focus);
    // Picking only the window that was fullscreen returns to it fullscreen; any other
    // pick is a new arrangement.
    restoreFullscreen(ws_id, diff.selected);
  }
  // A Map closed with nothing committed is a dismiss, for the tour.
  if (closed) {
    mapClosed();
    postMapLeft(ws_id, st, diff.selection_committed ? how : tour::Leave::kDismiss);
  }
}

void MapSession::mapClosed() {
  resetMapPresses();
  dropStaleTitleEdit();
  pruneGroupChrome();
}

void MapSession::pruneGroupChrome() {
  const auto open = [&](WorkspaceId ws) {
    const auto* st = manager_.findState(ws);
    return st && st->mapOpen() ? st : nullptr;
  };
  std::erase_if(group_blends_, [&](const auto& e) { return !open(e.first); });
  pruneGroupTitleWidths([&](WorkspaceId ws, holodesk::canvas::Id card) {
    const auto* st = open(ws);
    return st && st->hasLevel(groupOfCard(card));
  });
  pruneBreadcrumbs([&](WorkspaceId ws) { return open(ws) != nullptr; });
}

void MapSession::dropStaleTitleEdit() {
  if (!title_edit_) return;
  const auto* st = manager_.findState(title_edit_->workspace);
  const GroupId group = title_edit_->group;
  if (st && st->mapOpen() && st->hasLevel(group) && st->levelOf(groupCardId(group)) == st->viewedLevel()) return;
  endTitleEdit(/*keep=*/true);
}

bool MapSession::titleEditOn(PHLMONITOR mon) const noexcept {
  if (!title_edit_ || !mon || activeNumberedWorkspaceId(mon) != title_edit_->workspace) return false;
  const auto* st = manager_.findState(title_edit_->workspace);
  return st && st->mapOpen() && st->hasLevel(title_edit_->group) &&
         st->levelOf(groupCardId(title_edit_->group)) == st->viewedLevel();
}

bool MapSession::editTitle(TitleKey key, std::string_view text) {
  if (!title_edit_) return false;
  auto& edit = title_edit_->text;
  switch (key) {
    case TitleKey::kPass:
    case TitleKey::kSwallow: return true;
    case TitleKey::kInsert: edit.insert(text); break;
    case TitleKey::kBackspace: edit.backspace(); break;
    case TitleKey::kDelete: edit.del(); break;
    case TitleKey::kLeft: edit.left(); break;
    case TitleKey::kRight: edit.right(); break;
    case TitleKey::kHome: edit.home(); break;
    case TitleKey::kEnd: edit.end(); break;
    case TitleKey::kSelectAll: edit.selectAll(); break;
    case TitleKey::kCommit:
    case TitleKey::kCommitThenPass: endTitleEdit(/*keep=*/true); return true;
    case TitleKey::kRevert: endTitleEdit(/*keep=*/false); return true;
  }
  damageTitleEdit();
  return true;
}

void MapSession::endTitleEdit(bool keep) {
  if (!title_edit_) return;
  if (keep)
    if (auto* st = manager_.findState(title_edit_->workspace))
      st->renameGroup(title_edit_->group, title_edit_->text.commit());
  damageTitleEdit();
  title_edit_.reset();
  ++title_edit_generation_;
}

void MapSession::damageTitleEdit() {
  if (!title_edit_) return;
  if (const auto ws = findNumberedWorkspace(title_edit_->workspace))
    if (const auto mon = ws->m_monitor.lock()) {
      damageMapViewport(mon);
      mon->scheduleFrame(Aquamarine::IOutput::AQ_SCHEDULE_ANIMATION);
    }
}

void MapSession::noteGroupBlend(PHLMONITOR mon, std::span<const WindowId> items) {
  const auto* frame = cachedFrame(mon);
  if (!frame || items.empty()) return;
  auto& blend = group_blends_[frame->workspace_id];
  const double now = nowMs();
  for (const auto& card : frame->presentation.cards)
    if (std::ranges::find(items, card.window) != items.end()) blend.record(card.window, card.hits.content, now);
}

bool MapSession::anyMapPick(PickPurpose purpose) const noexcept {
  for (const auto& [_, st] : manager_.states()) {
    if (st.mapOpen() && st.picking(purpose)) return true;
  }
  return false;
}

void MapSession::commitMapPicks() {
  if (!State::monitorState()) return;
  for (const auto& mon : State::monitorState()->monitors()) {
    if (!isMapOpenOn(mon)) continue;
    auto* st = activeMapStateForMonitor(mon);
    if (!st || !st->picking(PickPurpose::kFocusMode)) continue;
    const double now = nowMs();
    // A pick that can't share the screen leaves the Map open with nothing picked.
    committing_picks_ = true;
    st->commitPick(now);
    onMapInputMutated(mon, *st, now);
    committing_picks_ = false;
  }
}

void MapSession::commitGroupPicks() {
  if (!State::monitorState()) return;
  for (const auto& mon : State::monitorState()->monitors()) {
    if (!isMapOpenOn(mon)) continue;
    auto* st = activeMapStateForMonitor(mon);
    if (!st || !st->picking(PickPurpose::kGroup)) continue;
    const double now = nowMs();
    // Fewer than two cards picked make no group; the pick goes all the same. The group's card
    // has its fixed size from the next frame on (publishNativeSizes follows levelsGeneration).
    // The cards shrink into it from where they are drawn now.
    if (st->pickedWindows().size() >= kMinGroupPick) noteGroupBlend(mon, st->pickedWindows());
    if (const GroupId group = st->groupPick(now))
      if (const auto ws_id = activeNumberedWorkspaceId(mon)) beginTitleEdit(*ws_id, group);
    onMapInputMutated(mon, *st, now);
  }
}

// The title is typed right on the group's card, in the Map's own drawing, with the keys the Map
// already listens to (input.cpp), rather than in a shell overlay: an overlay would have to track the
// card through pans, level changes and the Map's fades, and take keyboard focus away from the Map
// that is still open under it, for the sake of one short line of text.
void MapSession::beginTitleEdit(WorkspaceId ws_id, GroupId group) {
  const auto* st = manager_.findState(ws_id);
  if (!st || !st->hasLevel(group) || group == kTopLevel) return;
  if (title_edit_ && title_edit_->workspace == ws_id && title_edit_->group == group) return;
  endTitleEdit(/*keep=*/true);
  title_edit_ = GroupTitleEdit{ws_id, group, TitleEdit(st->groupTitle(group))};
  ++title_edit_generation_;
  damageTitleEdit();
}

void MapSession::postTourEvent(std::string_view kind, WorkspaceId ws, std::vector<std::string> extra) {
  hc::postEvent("tapestry", tour::eventData(kind, static_cast<std::int64_t>(ws), extra));
}

void MapSession::onWindowCommit(PHLWINDOW w) {
  if (!w || windows_by_id_.empty()) return;
  const WindowId wid = stableWindowId(w);
  if (!windows_by_id_.contains(wid) || !hc::mapped(w)) return;
  auto* algo = canvasAlgorithmForWindow(w);
  const auto target = w->layoutTarget();
  if (!algo || !algo->rowMode() || !target || target->floating() || isHiddenByCanvas(w)) return;
  const Vector2D max = target->maxSize().value_or(Vector2D{});
  if (!max_sizes_.changed(wid, max.x, max.y)) return;
  LOG(Hyprutils::CLI::LOG_DEBUG, "tapestry: {} asks for a new maximum size; laying out its row again",
      hc::title(w));
  algo->recalculate();
}

bool MapSession::expectMapOnly(std::string title) {
  return arrivals_.add(std::move(title), nowMs());
}

bool MapSession::setTourHighlights(std::string_view arg) {
  auto parsed = tour::parseHighlights(arg);
  if (!parsed) return false;
  tour_highlights_ = std::move(*parsed);
  // Draw (or clear) them now, not at the next frame something else asks for.
  if (State::monitorState())
    for (const auto& mon : State::monitorState()->monitors())
      if (mon) {
        damageTourHighlights(mon);
        mon->scheduleFrame(Aquamarine::IOutput::AQ_SCHEDULE_ANIMATION);
      }
  return true;
}

std::optional<holodesk::canvas::Bounds> MapSession::tourHighlightBox(PHLMONITOR mon, WindowId id,
                                                                     const PHLWINDOW& w) {
  if (!mon || !w || !hc::mapped(w)) return std::nullopt;
  const auto frame = frames_.find(mon.get());
  if (isMapOpenOn(mon) || close_holds_.contains(mon.get())) {
    // The card as this frame presents it (RENDER_PRE projected it).
    if (frame == frames_.end() || !frame->second.valid) return std::nullopt;
    for (const auto& card : frame->second.presentation.cards)
      if (card.window == id && !card.retiring) return card.bounds;
    return std::nullopt;
  }
  if (w->m_workspace != mon->m_activeWorkspace || isHiddenByCanvas(w) || w->isHidden()) return std::nullopt;
  // The window where it is drawn this frame: mid-animation, mid-swipe, wherever.
  const auto pos = w->position(Desktop::View::IGeometric::GEOMETRIC_CURRENT) - mon->m_position;
  const auto size = w->size(Desktop::View::IGeometric::GEOMETRIC_CURRENT);
  if (size.x <= 0 || size.y <= 0) return std::nullopt;
  return holodesk::canvas::Bounds{pos.x, pos.y, size.x, size.y};
}

std::vector<std::pair<holodesk::canvas::Bounds, std::string>> MapSession::tourHighlightsOn(PHLMONITOR mon) {
  std::vector<std::pair<holodesk::canvas::Bounds, std::string>> out;
  if (tour_highlights_.empty() || !mon) return out;
  for (const auto& [id, ref] : windows_by_id_) {
    const auto w = ref.lock();
    if (!w) continue;
    const auto addr = tour::address(reinterpret_cast<std::uintptr_t>(w.get()));
    for (const auto& h : tour_highlights_) {
      if (h.address != addr) continue;
      if (const auto box = tourHighlightBox(mon, id, w)) out.emplace_back(*box, h.label);
    }
  }
  return out;
}

// Damage, before the frame renders, each highlight where it was drawn last and where it is now,
// with room for the outline and its label: a moved highlight leaves nothing behind.
void MapSession::damageTourHighlights(PHLMONITOR mon) {
  if (!mon || !g_pHyprRenderer) return;
  auto& drawn = tour_drawn_[mon.get()];
  std::vector<holodesk::canvas::Bounds> now;
  for (const auto& [box, label] : tourHighlightsOn(mon)) now.push_back(box);
  if (now.empty() && drawn.empty()) return;
  if (now == drawn) return;
  constexpr double kMargin = 12.0;
  for (const auto* list : {&drawn, &now})
    for (const auto& b : *list)
      g_pHyprRenderer->damageBox(CBox{mon->m_position.x + b.x - kMargin, mon->m_position.y + b.y - kMargin,
                                      b.width + 2 * kMargin, b.height + 2 * kMargin});
  drawn = std::move(now);
}

void MapSession::postMapLeft(WorkspaceId ws, const WorkspaceCanvasState& st, tour::Leave how) {
  std::vector<std::string> extra{std::string(tour::leaveName(how))};
  for (WindowId wid : st.activeWindows()) {
    if (auto w = findWindowById(wid)) extra.push_back(tour::address(reinterpret_cast<std::uintptr_t>(w.get())));
  }
  postTourEvent("map-close", ws, std::move(extra));
}

void MapSession::postMapPan(PHLMONITOR mon) {
  if (const auto ws = activeNumberedWorkspaceId(mon)) postTourEvent("map-pan", *ws);
}

void MapSession::postCardMoved(PHLMONITOR mon, WindowId window) {
  const auto ws = activeNumberedWorkspaceId(mon);
  const auto w = findWindowById(window);
  if (!ws || !w) return;
  postTourEvent("card-moved", *ws, {tour::address(reinterpret_cast<std::uintptr_t>(w.get()))});
}

std::string MapSession::cardsJson() {
  const auto mon = focusedMonitor();
  if (!mon) return tour::cardsJson("", false, {});
  auto* st = activeMapStateForMonitor(mon);
  if (!st || !st->mapOpen()) return tour::cardsJson(mon->m_name, false, {});
  const auto view = st->engine().Project(nowMs());
  std::vector<tour::CardRect> cards;
  for (const auto& card : view.cards) {
    if (card.retiring || !card.window) continue;
    const auto w = findWindowById(card.window);
    if (!w) continue;
    cards.push_back({tour::address(reinterpret_cast<std::uintptr_t>(w.get())), card.bounds.x,
                     card.bounds.y, card.bounds.width, card.bounds.height, card.selected});
  }
  return tour::cardsJson(mon->m_name, true, cards);
}

bool MapSession::politeCloseWindow(PHLWINDOW w) {
  if (!w || !hc::mapped(w)) return false;
  if (!hc::isX11(w)) {
    hc::close(w);
    return true;
  }
#ifndef NO_XWAYLAND
  // Never fall through to CX11Backend::close()'s xcb_kill_client fallback.
  if (!g_pXWayland || !g_pXWayland->m_wm || !xwm_window_for_xid_ || !xwm_send_wm_message_) return false;
  using FindFn = SP<CXWaylandSurface> (*)(CXWM*, xcb_window_t);
  using SendFn = void (*)(CXWM*, SP<CXWaylandSurface>, xcb_client_message_data_t*, uint32_t);
  auto surf = reinterpret_cast<FindFn>(xwm_window_for_xid_)(
      g_pXWayland->m_wm.get(), static_cast<xcb_window_t>(hc::x11ID(w)));
  if (!surf) return false;
  const auto wm_delete = HYPRATOMS.at("WM_DELETE_WINDOW");
  if (std::ranges::find(surf->m_protocols, wm_delete) == surf->m_protocols.end()) return false;
  xcb_client_message_data_t msg{};
  msg.data32[0] = wm_delete;
  msg.data32[1] = XCB_CURRENT_TIME;
  reinterpret_cast<SendFn>(xwm_send_wm_message_)(g_pXWayland->m_wm.get(), surf, &msg,
                                                 XCB_EVENT_MASK_NO_EVENT);
  return true;
#else
  return false;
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
  // A window group's card has a synthetic id from a range no window's reaches (canvas_groups.hpp),
  // so windows_by_id_ never holds one; this says so where every lookup of a card's window passes.
  if (isGroupCard(id)) return nullptr;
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
  // A dialog drawn on its window's card damages that card.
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

// A window an agent's app opens is the agent's when agent::decideOpen says so: it opens
// where the agent is working, the window it came from or the workspace of the agent's pid mark
// (else where it was opening), and on a tapestry it goes straight to the Map
// (CCanvasAlgorithm::markArriveHidden). This runs before Hyprland hands the window to the layout
// (CLayoutManager::newTarget reads m_workspace after this event), and moves it the way a workspace
// window rule does, workspace and monitor together. onWindowOpen then keeps it from taking focus.
// X11 override-redirect windows (menus, tooltips) are never the agent's, so they can't take a mark.
// One that isn't the agent's while an agent holds a claim is remembered for a moment, with the
// user's focus now, in case its parent comes just after it opens (onToplevelParentSet). Nothing is
// the agent's on a Hyprland without agent support (kAgentSupported); there a window only tiles.
void MapSession::onWindowOpenEarly(PHLWINDOW w) {
  if (!w || hc::overrideRedirect(w)) return;
  // A window closed from the Map and mapped again before the next frame animates in as usual.
  if (!quiet_closes_.empty()) endQuietCloses();
  // A window asked for by title (the onboarding tour's practice windows) goes straight to the Map
  // on its tapestry, as an agent's does, so it never shows tiled first. Elsewhere it opens as usual.
  if (!arrivals_.empty() && arrivals_.take(hc::title(w), nowMs())) {
    // Nor does it take focus as it maps, as an agent's window doesn't: Hyprland focuses a new
    // window, and a Map-only window focused that way would come into the working set and close
    // the Map (onWindowActive), the very move the tour avoids. onWindowOpen sets this again, and
    // onWindowClose takes it back.
    hc::setNoInitialFocus(w, true);
    std::erase_if(agent_no_initial_focus_, [&](const PHLWINDOWREF& ref) { return !ref.lock() || ref.lock() == w; });
    agent_no_initial_focus_.emplace_back(w);
    arrived_.emplace_back(w);
    tileAtOpen(w);
    const auto target = w->layoutTarget();
    if (auto* algo = canvasAlgorithmFor(w->m_workspace); algo && target && !target->floating()) {
      LOG(Hyprutils::CLI::LOG_DEBUG, "tapestry: {} arrives Map-only, as asked", hc::title(w));
      algo->markArriveHidden(target);
    }
    return;
  }
  if constexpr (!kAgentSupported) {
    tileAtOpen(w);
    return;
  }
  PHLWINDOW focused;
  std::optional<int> focused_pid;
  if (Desktop::focusState()) {
    focused = Desktop::focusState()->window();
    if (focused) focused_pid = static_cast<int>(hc::pid(focused));
  }
  const auto decision =
      agentOpenDecision(windowAddress(w), static_cast<int>(hc::pid(w)), windowAddress(hc::parent(w)),
                        windowAddress(focused), focused_pid);
  if (!decision.belongs_to_agent) {
    if (!agentClaims().claims().empty())
      recent_opens_.remember(w, {.opened_ms = nowMs(), .focused = windowAddress(focused), .focused_pid = focused_pid});
    tileAtOpen(w);
    return;
  }
  std::erase_if(agent_opens_, [](const AgentOpen& o) { return !o.window.lock(); });
  agent_opens_.push_back({.window = w,
                          .created = nullptr,
                          .parent = hc::parent(w),
                          .followed = decision.follow ? windowAtAddress(*decision.follow) : PHLWINDOW{}});
  auto& pending = agent_opens_.back();
  // Claimed now, before anything can focus or activate it: its app can't take focus by activating
  // it, and for a moment only the user's own choice may focus it (onWindowActive). No initial
  // focus either; onWindowOpen sets that again, as Hyprland may clear it in between.
  claimOpeningWindow(w, decision.agent, decision.acted_ms, decision.origin);
  hc::setNoInitialFocus(w, true);
  std::erase_if(agent_no_initial_focus_, [&](const PHLWINDOWREF& ref) { return !ref.lock() || ref.lock() == w; });
  agent_no_initial_focus_.emplace_back(w);

  PHLWORKSPACE ws;
  if (decision.follow) {
    if (const auto followed = windowAtAddress(*decision.follow)) ws = followed->m_workspace;
  } else if (decision.workspace) {
    const auto id = static_cast<WorkspaceId>(*decision.workspace);
    ws = findNumberedWorkspace(id);
    // Hyprland deletes an empty workspace, as the agent's home is before its first app opens:
    // made again where the window was opening (hc::createNumberedWorkspace).
    if (!ws) {
      auto on = w->m_monitor.lock();
      if (!on) on = focusedMonitor();
      ws = hc::createNumberedWorkspace(static_cast<uint32_t>(id), on);
      pending.created = ws;
    }
  }
  // Nowhere to send it (a mark without a workspace, the followed window gone): where it opens.
  if (!ws || !ws->m_monitor.lock()) ws = w->m_workspace;
  const auto mon = ws ? ws->m_monitor.lock() : nullptr;
  if (!mon) {
    tileAtOpen(w);
    return;
  }
  if (ws != w->m_workspace) {
    LOG(Hyprutils::CLI::LOG_DEBUG, "tapestry: an agent's window opens on workspace {}", hc::workspaceName(ws));
    w->m_workspace = ws;
    w->m_monitor = mon;
    // Hyprland already announced it on the workspace it was opening on (`openwindow`); tell
    // event-driven clients where it is now, as CWindow::moveToWorkspace does.
    hc::postWindowMoved(w, ws);
  }
  // Where it opens is settled: on a tapestry it tiles (and so can arrive Map-only).
  tileAtOpen(w);
  const auto target = w->layoutTarget();
  if (auto* algo = canvasAlgorithmFor(ws); algo && target && !target->floating())
    algo->markArriveHidden(target);
}

// A window rule floated an app window opening on a tapestry (Omarchy floats its own TUIs by
// class): it tiles there instead, as a card like any other. The rules have run by now, and
// Hyprland hands the window to the layout right after this, so it never floats at all.
// Only with both hooks (hooks::Feature::kTiledOnly): a window tiled here may turn out to be a
// dialog once its parent comes (floatLateDialog), and only the setNewParent hook says when.
void MapSession::tileAtOpen(PHLWINDOW w) {
  if (!g_runtime.featureAvailable(hooks::Feature::kTiledOnly)) return;
  if (!hc::isFloating(w) || !keepsTiled(w)) return;
  LOG(Hyprutils::CLI::LOG_DEBUG, "tapestry: {} opens tiled, not floating, on a tapestry",
      hc::appID(w));
  hc::tileAtOpen(w);
  std::erase_if(tiled_at_open_, [&](const PHLWINDOWREF& ref) { return !ref.lock() || ref.lock() == w; });
  tiled_at_open_.emplace_back(w);
}

// A window a rule floats, which tileAtOpen will tile as it maps. At its first commit Hyprland asks
// the client to pick its own size, as for any floating window, and the client then draws its first
// frames at that size inside a full tile, jumping to fill it a moment later. Ask for the tile's
// size instead, as Hyprland does for a window it tiles. The window opens where new windows go: on
// the focused monitor's workspace, unless a rule sends it elsewhere (those are left alone).
void MapSession::onInitialCommit(PHLWINDOW w) {
  if (!w || !g_runtime.featureAvailable(hooks::Feature::kTiledOnly) || !g_layoutManager) return;
  const auto& rules = w->m_ruleApplicator->static_;
  if (!rules.floating.value_or(false) || !rules.workspace.empty()) return;
  const auto mon = focusedMonitor();
  if (!mon || mon->m_activeSpecialWorkspace) return;
  if (!omarchy::canvas::keepsTiled({
          .on_tapestry = canvasAlgorithmFor(mon->m_activeWorkspace) != nullptr,
          .dialog = hc::parent(w) != nullptr || hc::floatsByNatureAtCommit(w),
          .pinned = rules.pin.value_or(false),
      }))
    return;
  const auto size = g_layoutManager->predictSizeForNewTiledTarget();
  if (!size || size->x <= 0 || size->y <= 0) return;
  hc::configureInitialSize(w, *size);
}

// A window tiled as it opened names its parent now: it is a dialog after all, one whose app sets
// the parent only once the window has mapped (folio's file chooser, Omarchy's default, imports the
// app window's xdg-foreign handle then). It floats again as its window rule asked: at the rule's
// size (Omarchy's 875x600), centred. Hyprland applies those only as a window first maps, which has
// passed, so they are applied here the way its floating layout does then.
void MapSession::floatLateDialog(PHLWINDOW w) {
  if (std::erase_if(tiled_at_open_, [&](const PHLWINDOWREF& ref) { return ref.lock() == w; }) == 0)
    return;
  if (!hc::mapped(w) || hc::isFloating(w) || !hc::parent(w) || !g_layoutManager) return;
  const auto target = w->layoutTarget();
  if (!target) return;
  LOG(Hyprutils::CLI::LOG_DEBUG, "tapestry: {} names its parent after it opened; it floats",
      hc::appID(w));
  std::optional<Vector2D> size;
  if (const auto& rule = w->m_ruleApplicator->static_.size) size = w->calculateExpression(*rule);
  if (size) target->rememberFloatingSize(*size);
  g_layoutManager->changeFloatingMode(target);  // a dialog now, so the hook lets it float
  const auto space = target->space();
  if (!target->floating() || !space) return;
  const auto box = size.value_or(target->position().size());
  target->setPositionGlobal(CBox{space->workArea(/*floating=*/true).middle() - box / 2.0, box});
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
  // A window that arrived Map-only on request (onWindowOpenEarly) takes no focus either.
  const bool arrived = std::ranges::any_of(arrived_, [&](const PHLWINDOWREF& ref) { return ref.lock() == w; });
  std::erase_if(arrived_, [&](const PHLWINDOWREF& ref) { return !ref.lock() || ref.lock() == w; });
  if (arrived) hc::setNoInitialFocus(w, true);
  if (agent) {
    hc::setNoInitialFocus(w, true);
    if (agent->created) hc::workspaceReady(agent->created);
    // A dialog can't be Map-only itself, so it follows the window it belongs to: hidden
    // now if it belongs on that window's card or the window's tile is out of view, else centred on
    // the tile (syncAgentDialogs). Floating is only final here, after the window rules. Only a
    // floating one: hiding a window that holds a tile would leave a gap in the working set.
    if (hc::isFloating(w)) {
      if (const auto anchor = agentDialogAnchor(w, *agent)) {
        forgetAgentDialogs([&](const AgentDialog& d) { return d.dialog.lock() == w; });
        auto& entry = agent_dialogs_.emplace_back();
        entry.dialog = w;
        entry.anchor = anchor;
        syncAgentDialogs();
      }
    }
  }
  if (!w->m_workspace || !isCanvasEligibleWindow(w)) return;
  const auto ws_id = hc::numberedID(w->m_workspace);
  if (!ws_id || !isCanvasWorkspace(*ws_id)) return;
  const double now = nowMs();
  const WindowId wid = stableWindowId(w);
  windows_by_id_[wid] = w;
  auto& st = manager_.ensureState(*ws_id, workingAreaLocal(w->m_monitor.lock()));
  attachWorkspaceIdListener(w->m_workspace);
  // Already hidden by the layout: it arrived Map-only (an agent's window).
  const bool map_only = isHiddenByCanvas(w);
  // A static `size` window rule shows the window again after the layout hid it (CWindow::mapWindow
  // calls setHidden(false) for it); hide it the way the layout does.
  if (map_only && !w->isHidden()) w->setHidden(true);
  // An agent's window hidden as it arrived draws all the same (keepClaimedAwake).
  if (map_only) keepClaimedAwake(w);
  // An app launched from the Map is where the user is going: show it, on its own, not joined to
  // the windows that were picked before the Map opened. An agent's window, hidden or not, and any
  // window that arrived Map-only (the tour's practice windows), only adds its card; the Map stays
  // open.
  const auto mon = w->m_monitor.lock();
  const bool launched_from_map =
      st.mapOpen() && !agent && !map_only && mon && activeNumberedWorkspaceId(mon) == ws_id;
  if (launched_from_map) {
    // Its card goes in the level the Map shows, a window group the user is in included, which
    // becomes the tiled level as focus mode shows the window (leaveMapWithOnly). Every other
    // arrival goes where admitWindow sends it.
    st.admitWindowToLevel(st.viewedLevel(), wid, /*tiled=*/true, now);
  } else {
    st.admitWindow(wid, /*tiled=*/!map_only, now, map_only ? mapCardSizeFor(*ws_id, w) : std::nullopt);
  }
  if (st.mapOpen()) {
    if (launched_from_map) {
      if (auto* algo = canvasAlgorithmFor(mon->m_activeWorkspace)) algo->setFrozen(false);
      leaveMapWithOnly(mon, *ws_id, st, wid, tour::Leave::kLaunch);
      refreshMonitor(mon);
    } else if (mon) {
      damageMapViewport(mon);
    }
  }
}

// Some apps name a window's parent only just after it opens: folio's file chooser (Omarchy's
// default) imports the app window's xdg-foreign handle once its own window has mapped, so at
// onWindowOpenEarly it had no parent, wasn't the agent's, and took the user's focus. A parent set
// within agent::kLateParentMs of an open onWindowOpenEarly remembered runs the same decision again,
// with the user's focus as the window opened. A floating window it now gives the agent is handled
// as onWindowOpenEarly and onWindowOpen would have: claimed (which starts the focus grace), moved
// where the agent is working, and made a dialog of the window it belongs to; then the user gets
// their focus back. A tiled one is left as it opened: taking it out of the working set the user
// is looking at now would leave a gap. A parent set before the open (gtk's chooser) never gets
// here: that window was decided with it.
void MapSession::onToplevelParentSet(PHLWINDOW w) {
  if (!w) return;
  // First, so the agent's check below sees the dialog floating. Not an agent feature: it runs on
  // every Hyprland.
  floatLateDialog(w);
  if constexpr (!kAgentSupported) return;
  if (recent_opens_.empty()) return;
  const auto opened = recent_opens_.take(w, nowMs());
  if (!opened || !hc::mapped(w) || hc::overrideRedirect(w) || agentClaims().find(windowAddress(w)))
    return;
  // Floating first: the decision takes a pid mark, which a window left alone shouldn't use up.
  const auto parent = hc::parent(w);
  if (!parent || !hc::isFloating(w)) return;
  const auto decision = agentOpenDecision(windowAddress(w), static_cast<int>(hc::pid(w)),
                                          windowAddress(parent), opened->focused, opened->focused_pid);
  if (!decision.belongs_to_agent) return;
  LOG(Hyprutils::CLI::LOG_DEBUG, "tapestry: a window's parent came after it opened; it is an agent's");
  const AgentOpen open{.window = w,
                       .created = nullptr,
                       .parent = parent,
                       .followed = decision.follow ? windowAtAddress(*decision.follow) : PHLWINDOW{}};
  claimOpeningWindow(w, decision.agent, decision.acted_ms, decision.origin);

  // Where the agent is working: its window's workspace, or a pid mark's that exists (none is made
  // for a window already open). Mapped, it moves as `movetoworkspacesilent` moves it, without the
  // focus that dispatcher picks: CWindow::moveToWorkspace tells event-driven clients (movewindow)
  // and the layouts. Where it was is redrawn without it.
  PHLWORKSPACE ws;
  if (const auto followed = open.followed.lock())
    ws = followed->m_workspace;
  else if (decision.workspace)
    ws = findNumberedWorkspace(static_cast<WorkspaceId>(*decision.workspace));
  if (ws && ws != w->m_workspace && ws->m_monitor.lock()) {
    LOG(Hyprutils::CLI::LOG_DEBUG, "tapestry: moving it to workspace {}", hc::workspaceName(ws));
    if (g_pHyprRenderer) g_pHyprRenderer->damageWindow(w);
    Desktop::globalWindowController()->moveWindowToWorkspace(w, ws);
  }

  if (const auto anchor = agentDialogAnchor(w, open)) {
    forgetAgentDialogs([&](const AgentDialog& d) { return d.dialog.lock() == w; });
    auto& entry = agent_dialogs_.emplace_back();
    entry.dialog = w;
    entry.anchor = anchor;
  }
  // It took the keyboard as a new window. Given back first, so a dialog hidden next
  // (syncAgentDialogs) finds the focus already on its way to the user's window.
  if (Desktop::focusState() && Desktop::focusState()->window() == w)
    keepFocusFromAgent(w, Desktop::FOCUS_REASON_DESKTOP_STATE_CHANGE);
  syncAgentDialogs();
}

// Leave the Map with `wid` as the whole working set, like double-clicking its card.
// `wid`'s level becomes the tiled one (selectOnly), wherever its card is.
void MapSession::leaveMapWithOnly(PHLMONITOR mon, WorkspaceId ws_id, WorkspaceCanvasState& st,
                                  WindowId wid, tour::Leave how) {
  const bool was_open = st.mapOpen();
  const auto diff = st.selectOnly(wid, nowMs());
  leaveMapWith(mon, ws_id, st, diff, was_open, how);
}

bool MapSession::bringAppWindow(std::span<const std::string> app_ids, PHLMONITOR mon) {
  if (!mon) mon = focusedMonitor();
  if (!mon || app_ids.empty()) return false;
  const auto ws_id = activeNumberedWorkspaceId(mon);
  auto* st = activeMapStateForMonitor(mon);
  if (!ws_id || !st || !st->mapOpen()) return false;
  // That app's windows with a card in this Map, in any level of its window groups: an app open in
  // a group is open, and launching it again would make a second window. An agent's are the agent's:
  // with only those, the app opens as usual.
  std::vector<WindowId> candidates;
  for (const auto& [wid, ref] : windows_by_id_) {
    const auto w = ref.lock();
    if (!w || !hc::mapped(w) || !st->ownsWindow(wid) || !st->levelOf(wid) ||
        agentClaims().find(windowAddress(w)) || !appIdNamed(hc::appID(w), app_ids))
      continue;
    candidates.push_back(wid);
  }
  std::vector<WindowId> history;
  if (Desktop::History::windowTracker()) {
    for (const auto& ref : Desktop::History::windowTracker()->fullHistory()) {
      if (const auto w = ref.lock()) history.push_back(stableWindowId(w));
    }
  }
  const auto wid = mostRecentlyFocused<WindowId>(candidates, history);
  if (!wid) return false;

  LOG(Hyprutils::CLI::LOG_DEBUG, "tapestry: an app launched from the Map is open there; bringing its window");
  bringToCard(mon, *ws_id, *st, *wid, tour::Leave::kLaunch);
  return true;
}

bool MapSession::bringWindow(PHLWINDOW w, tour::Leave how) {
  if (!w || !hc::mapped(w)) return false;
  w = mapCardWindowFor(w);  // a dialog's card is its window's
  if (!w || !hc::mapped(w) || agentClaims().find(windowAddress(w))) return false;
  const auto mon = mapMonitorForWindow(w);  // a Map open on the tapestry that owns it
  if (!mon) return false;
  const auto ws_id = activeNumberedWorkspaceId(mon);
  auto* st = activeMapStateForMonitor(mon);
  const auto wid = stableWindowId(w);
  if (!ws_id || !st || !st->mapOpen() || !st->ownsWindow(wid) || !st->levelOf(wid)) return false;
  LOG(Hyprutils::CLI::LOG_DEBUG, "tapestry: a window to bring is in the open Map; bringing it");
  bringToCard(mon, *ws_id, *st, wid, how);
  return true;
}

void MapSession::bringToCard(PHLMONITOR mon, WorkspaceId ws_id, WorkspaceCanvasState& st, WindowId wid,
                             tour::Leave how) {
  // A window in another level: the Map shows that level first (the navigator's enter, a new path
  // down), so the camera glides to its card there.
  if (const auto level = st.levelOf(wid); level && *level != st.viewedLevel())
    applyNavigation(mon, st, st.enter(*level, nowMs()));
  const double now = nowMs();
  st.engine().FrameWindow(wid, now);
  damageMapViewport(mon);
  mon->scheduleFrame(Aquamarine::IOutput::AQ_SCHEDULE_ANIMATION);
  pending_bring_ = PendingBring{.monitor = mon, .workspace = ws_id, .window = wid, .how = how};
  // Already in the middle (or reduced motion): straight to Working mode. Else once the camera
  // has glided there.
  if (!st.engine().animating(now) || !g_pEventLoopManager) {
    finishBring();
    return;
  }
  const auto glide = std::chrono::milliseconds(static_cast<int>(holodesk::canvas::kMapFrameWindowMs));
  if (bring_timer_) {
    bring_timer_->updateTimeout(glide);
  } else {
    bring_timer_ = makeShared<CEventLoopTimer>(
        glide, [this](SP<CEventLoopTimer>, void*) { finishBring(); }, nullptr);
    g_pEventLoopManager->addTimer(bring_timer_);
  }
}

// The camera is at the window bringAppWindow (an app the omnibar launched) or bringWindow (a
// notification's sender) centred: Working mode with only it, unless the Map closed, the screen
// moved to another workspace, or the window went in the meantime.
void MapSession::finishBring() {
  if (bring_timer_) bring_timer_->updateTimeout(std::nullopt);
  const auto bring = std::exchange(pending_bring_, std::nullopt);
  if (!bring) return;
  const auto mon = bring->monitor.lock();
  if (!mon || activeNumberedWorkspaceId(mon) != bring->workspace) return;
  auto* st = activeMapStateForMonitor(mon);
  const auto w = findWindowById(bring->window);
  if (!st || !st->mapOpen() || !st->ownsWindow(bring->window) || !w || !hc::mapped(w)) return;
  if (auto* algo = canvasAlgorithmFor(mon->m_activeWorkspace)) algo->setFrozen(false);
  leaveMapWithOnly(mon, bring->workspace, *st, bring->window, bring->how);
  refreshMonitor(mon);
}

void MapSession::onWindowClose(PHLWINDOW w) {
  if (!w) return;
  // A window the Map draws as a card goes with its card, and nothing else shows: Hyprland's close
  // animation would fade a snapshot of the window out where it tiles and at its tiled size, a
  // rectangle over the Map larger than the card (and for a Map-only window, one the layout
  // unhides as it leaves). Hyprland sends this event before it takes that snapshot
  // (CWindow::unmapWindow), and takes none of a window with no animations.
  if (const auto mon = w->m_monitor.lock(); mon && w->m_ruleApplicator && mapDrawsWindow(w, mon)) {
    w->m_ruleApplicator->noAnim().set(true, Desktop::Types::PRIORITY_LAYOUT);
    quiet_closes_.emplace_back(w);
  }
  max_sizes_.forget(stableWindowId(w));
  // Hyprland keeps a window object across an unmap and maps it again (a long-lived portal that
  // shows one chooser window each time), and never clears its no-initial-focus flag: take
  // back the one tapestry set, so the next map decides afresh.
  if (std::erase_if(agent_no_initial_focus_,
                    [&](const PHLWINDOWREF& ref) { return !ref.lock() || ref.lock() == w; }) != 0)
    hc::setNoInitialFocus(w, false);
  std::erase_if(tiled_at_open_, [&](const PHLWINDOWREF& ref) { return !ref.lock() || ref.lock() == w; });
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
    followViewChange(*owning, *st, outcome);
    if (auto mon = w->m_monitor.lock()) damageMapViewport(mon);
  }
}

// Only tapestry's slot, so a window rule's or set_prop's no-anim stays. Hyprland keeps a window
// object across an unmap and can map it again (a portal's chooser), which then animates as usual.
void MapSession::endQuietCloses() {
  for (const auto& ref : quiet_closes_) {
    if (const auto w = ref.lock(); w && w->m_ruleApplicator)
      w->m_ruleApplicator->noAnim().unset(Desktop::Types::PRIORITY_LAYOUT);
  }
  quiet_closes_.clear();
}

void MapSession::onWindowMoveToWorkspace(PHLWINDOW w, PHLWORKSPACE dst_ws) {
  if (!w) return;
  // A dialog moved away from its window, or back to it (Hyprland sets m_workspace before this).
  syncAgentDialogs();
  const WindowId wid = stableWindowId(w);
  const double now = nowMs();

  if (const auto prev_ws = manager_.workspaceOwningWindow(wid)) {
    const auto dst_nid = dst_ws ? hc::numberedID(dst_ws) : std::nullopt;
    if (dst_nid != prev_ws) {
      if (auto* prev = manager_.findState(*prev_ws)) {
        const auto rem = prev->removeWindow(wid, now);
        followViewChange(*prev_ws, *prev, rem);
        if (rem.should_auto_open_map) {
          if (auto mon = focusedMonitor(); mon && activeNumberedWorkspaceId(mon) == *prev_ws) {
            openMap(mon);
          }
        }
      }
    }
  }

  if (!dst_ws) return;
  const auto dst_nid = hc::numberedID(dst_ws);
  auto* dst_algo = canvasAlgorithmFor(dst_ws);
  if (!dst_nid || !dst_algo) return;

  // A window the agent claimed, brought here from a workspace no monitor shows (where the agent's
  // tools open apps), arrives Map-only: the agent works in it without it joining the user's working
  // set. One the user moves from a workspace on screen tiles as usual, claimed or not.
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
  if (!hc::isFloating(w)) {
    forgetAgentDialogs([&](const AgentDialog& d) { return d.dialog.lock() == w; });
  }
  const WindowId wid = stableWindowId(w);
  const double now = nowMs();
  if (hc::isFloating(w)) {
    if (const auto owning = manager_.workspaceOwningWindow(wid)) {
      if (auto* st = manager_.findState(*owning)) followViewChange(*owning, *st, st->removeWindow(wid, now));
    }
  } else if (isCanvasEligibleWindow(w)) {
    if (const auto nid = hc::numberedID(w->m_workspace); nid && isCanvasWorkspace(*nid)) {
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
  using namespace Desktop;
  if (hc::focusReasonIn(reason, {FOCUS_REASON_NEW_WINDOW, FOCUS_REASON_UNMAP_WINDOW_TILING,
                                 FOCUS_REASON_UNMAP_WINDOW_FLOATING, FOCUS_REASON_UNMAP_GROUPED_WINDOW,
                                 FOCUS_REASON_GHOSTS}))
    return agent::FocusCause::kFallback;
  if (hc::focusReasonIn(reason, {FOCUS_REASON_KEYBIND, FOCUS_REASON_DISPATCH_FOCUSWINDOW,
                                 FOCUS_REASON_DISPATCH_MOVEWINDOWINTOGROUP, FOCUS_REASON_SWITCH_TO_WINDOW_SOFT,
                                 FOCUS_REASON_SWITCH_TO_WINDOW_HARD, FOCUS_REASON_GROUP_CURRENT_WINDOW_CHANGE,
                                 FOCUS_REASON_WORKSPACE_CHANGE, FOCUS_REASON_TOGGLE_SPECIAL_WORKSPACE}))
    return agent::FocusCause::kUserChoice;
  // CLICK takes 0.57's CLICK_DOWN and CLICK_UP too (hc::focusReasonIn).
  if (hc::focusReasonIn(reason, {FOCUS_REASON_FFM, FOCUS_REASON_CLICK})) return agent::FocusCause::kPointer;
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
      if (!c || c == agent_window.lock() || !hc::mapped(c) || c->isHidden() || !c->m_workspace ||
          !c->m_workspace->isVisibleNotCovered() || agentClaims().find(windowAddress(c)))
        continue;
      back = c;
      break;
    }
    Desktop::focusState()->fullWindowFocus(back, Desktop::FOCUS_REASON_DESKTOP_STATE_CHANGE);
  });
  return true;
}

void MapSession::onWindowActive(PHLWINDOW w, Desktop::eFocusReason reason) {
  if (w && keepFocusFromAgent(w, reason)) return;
  if (const auto cause = focusCause(reason);
      w && (cause == agent::FocusCause::kUserChoice || cause == agent::FocusCause::kPointer))
    agentWindowFocusedByUser(w);
  // Focus on a dialog hidden with its Map-only window is focus on that window: it comes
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

  if (st && automaticFocus(reason)) {
    moveFocusOffHidden(*owning);
    return;
  }

  // A window in another level than the tiled one (in a window group focus mode isn't showing):
  // focus mode shows one level's windows, so it is shown alone and its level becomes the tiled one
  // (the model's focusFromOutside, as selectOnly), the Map closing if it was open. One in the tiled
  // level joins the working set as below.
  if (st) {
    const bool was_open = st->mapOpen();
    const auto mon = w->m_monitor.lock();
    if (const auto r = st->focusFromOutside(stableWindowId(w), nowMs()); r.action == NavAction::kCommitted) {
      // Focus is on it already: focusing it again from inside this focus change would announce it
      // a second time, as a click, which an agent's claim may refuse.
      leaveMapWith(mon, *owning, *st, r.diff, was_open, tour::Leave::kDismiss, /*focus=*/false);
      return;
    }
  }

  if (st) st->markShown(stableWindowId(w));
  showWindow(w);
  syncAgentDialogs();
  if (auto mon = w->m_monitor.lock()) {
    if (isMapOpenOn(mon)) closeMap(mon);
    refreshMonitor(mon);
  }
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
    // Never a hidden dialog's own window: the dialog went out of view or onto a card with it.
    const auto card_window = mapCardWindowFor(focused);
    // First a tile in view as a dialog's tile counts (kDialogShowFromShare), so focus never lands
    // on a tile whose own dialog would stay hidden, focused in place: a swipe that hid the dialog
    // goes on undisturbed. Else the tile most in view, focused as usual, so the row reveals it.
    PHLWINDOW most_in_view;
    double most_share = -1.0;
    for (WindowId wid : state->activeWindows()) {
      auto tiled = findWindowById(wid);
      if (!tiled || tiled == card_window || !hc::mapped(tiled) || isHiddenByCanvas(tiled)) continue;
      const double share = tileShareInView(tiled).value_or(1.0);
      if (share >= kDialogShowFromShare) {
        if (auto* algo = canvasAlgorithmForWindow(tiled))
          algo->focusInPlace(tiled, Desktop::FOCUS_REASON_DESKTOP_STATE_CHANGE);
        else
          Desktop::focusState()->fullWindowFocus(tiled, Desktop::FOCUS_REASON_DESKTOP_STATE_CHANGE);
        return;
      }
      if (share > most_share) {
        most_share = share;
        most_in_view = tiled;
      }
    }
    if (most_in_view) {
      Desktop::focusState()->fullWindowFocus(most_in_view, Desktop::FOCUS_REASON_DESKTOP_STATE_CHANGE);
      return;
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
  if (mon) level_switches_.erase(mon.get());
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

void MapSession::onRenderStage(hc::RenderStageEvent event) {
  auto mon = event.monitor;
  if (!mon) return;

  if (event.stage == RENDER_POST_WINDOWS) {
    // The tour's highlights, over the windows (or the Map's cards) and under the shell's layers,
    // where they are this frame.
    if (tour_highlights_.empty() || !event.context) return;
    auto& ctx = event.context->get();
    if (ctx.m_mode != Render::RENDER_MODE_NORMAL) return;
    // The labels keep to what is in view: the screen, less the glasses' safe area there.
    const auto screen = mon->logicalBox();
    const auto safe = xrealSafeArea(mon);
    const tour::Rect visible{safe.left, safe.top, screen.w - safe.left - safe.right,
                             screen.h - safe.top - safe.bottom};
    for (const auto& [box, label] : tourHighlightsOn(mon)) renderTourHighlight(ctx, mon, box, label, visible);
    return;
  }

  if (event.stage == RENDER_PRE) {
    // The windows closed since the last frame have unmapped, past the snapshot they had no
    // animation for.
    if (!quiet_closes_.empty()) endQuietCloses();
    pruneNonCanvasWorkspaces();
    // The ground's blur eases in and out over a few frames after the camera stops.
    if (groundBlurSettling(mon)) damageMapViewport(mon);
    // Before beginRender() takes this frame's damage: the tour's highlights where they moved.
    if (!tour_highlights_.empty() || tour_drawn_.contains(mon.get())) damageTourHighlights(mon);
    // Whatever path showed or hid a dialog's window (a focus, the stack's next card, a layout
    // change), the dialog follows it by this frame; and whatever hid a claimed window, it stays
    // awake.
    syncAgentDialogs();
    keepClaimedWindowsAwake();
    // Before taking a reference into frames_: ending a hold erases this monitor's frame.
    const bool holding = !isMapOpenOn(mon) && closeHoldActive(mon);
    auto& frame = frames_[mon.get()];
    frame.drawn_this_frame = false;
    frame.needs_next_frame = false;
    if (!isMapOpenOn(mon)) {
      level_switches_.erase(mon.get());  // a level switch lives only while its Map is open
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
    // On the glasses the markers keep inside the safe area, clear of the edge fade; elsewhere
    // the insets are 0 and they sit along the view's own sides.
    const auto safe = xrealSafeArea(mon);
    const auto screen = mon->logicalBox();
    const auto clear =
        edge_markers::insideInsets(map_vp, screen.w, screen.h, safe.left, safe.top, safe.right, safe.bottom);
    frame.ui_area = clear.width > 0.0 && clear.height > 0.0 ? clear : map_vp;
    frame.markers = edge_markers::place(motion_frame.samples, map_vp, clear);
    frame.breadcrumb = !st->groups().empty();
    // Just under the bar: the area reserved at the monitor's top, as the work area starts below
    // it, without the Map's band margin (map_vp, so ui_area, starts 5% of the work area lower).
    frame.breadcrumb_top = breadcrumb::anchorTop(mon->m_reservedArea.top(), safe.top);
    frame.breadcrumb_path.clear();
    if (frame.breadcrumb)
      for (const GroupId g : st->levelPath(st->viewedLevel()))
        frame.breadcrumb_path.emplace_back(g, groupDisplayTitle(st->groupTitle(g)));
    // A window group's marker shows its title's first letter where an app's shows its icon.
    for (auto& m : frame.markers)
      if (!m.more && isGroupCard(m.window)) m.label = groupMarkerLetter(st->groupTitle(groupOfCard(m.window)));
    // The title being typed ends, keeping what was typed, once its card is panned wholly out of
    // view: nobody types blind into a card they can't see.
    if (title_edit_ && title_edit_->workspace == *ws_id)
      for (const auto& card : next_pres.cards)
        if (card.window == groupCardId(title_edit_->group) && cardOutOfView(card.bounds, draw_box)) {
          endTitleEdit(/*keep=*/true);
          break;
        }
    // Cards shrinking into a group's card (noteGroupBlend) need a frame each until they are in.
    bool blending = false;
    if (const auto blend = group_blends_.find(*ws_id); blend != group_blends_.end()) {
      blending = blend->second.running(now);
      if (!blending) group_blends_.erase(blend);
    }
    frame.camera_x = cam_x;
    frame.camera_y = cam_y;
    // An agent's cursor on a card fades out over the frames after its mark.
    // So does one on a dialog drawn on a card.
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
    frame.needs_next_frame = st->engine().animating(now) || descentProgress(mon, *ws_id).has_value() ||
                             agent_cursor || blending || levelSwitchProgress(mon, *ws_id).has_value();
    frame.valid = true;

    // Add damage BEFORE beginRender() snapshots m_damage so animating frames never stall!
    if (camera_moved || cards_changed || frame.needs_next_frame) {
      damageMapViewport(mon);
    }
    return;
  }

  if (event.stage == RENDER_PRE_WINDOWS) {
    // Every other way a Map goes (its workspace erased, its monitor gone) ends the title edit too.
    dropStaleTitleEdit();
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
    beginDrawnTabGo(mon);

    // 4-phase single-pass Map draw:
    // 1) The scrolling dotted ground: over the dimmed wallpaper off the glasses (blurred while the
    //    camera moves, a level switch's glide included), opaque and culling the wallpaper on them.
    //    Every card, window group cards and their thumbnails among them, and the breadcrumb go on
    //    top of it, sharp.
    const auto theme = themeFor(mon);
    // Moving between window-group levels: the switch draws the ground and every card itself.
    if (st->mapOpen())
      if (const auto sw = levelSwitchProgress(mon, it->second.workspace_id)) {
        drawLevelSwitch(ctx, mon, it->second, *st, theme, sw->first, sw->second);
        return;
      }
    renderDotGroundPass(ctx, mon, it->second, theme);
    // 2) Per-card interleaved back-to-front: stack edges -> Omarchy header -> native surface -> border
    // While the Map opens (descentProgress), the other cards fade in, and each working-set card is
    // drawn last, on top, its window on the way from its tile into the card with the card's frame
    // around it all the way (cardAround).
    const auto descent = descentProgress(mon, it->second.workspace_id);
    // While SUPER- or Shift-clicks gather a pick, it is the highlighted set and every other card
    // dims, the way a marquee spotlights what it touches.
    const bool picking = st->picking();
    const double pick_dim = st->engine().policy().dim_opacity;
    const auto draw = [&](holodesk::canvas::PresentedCard card, PHLWINDOW w) {
      const bool is_active_in_dwindle = st->activeWindows().contains(card.window);
      const bool is_hidden = st->isHiddenWindow(card.window);
      const bool picked = picking && st->isPicked(card.window);
      if (picking && !picked) card.opacity *= pick_dim;
      renderCardChromeUnder(ctx, mon, card, w, is_active_in_dwindle, it->second.draw_box, theme,
                            st->viewedLevel() != kTopLevel);
      // Hidden windows stay idle in Map unless they still owe a card-shaped buffer.
      renderNativeCardSurface(ctx, mon, w, card, it->second.draw_box, !is_hidden);
      // The windows of the latest working set (what leaving the Map returns to), plus whatever
      // the Map has selected; while picking, the pick alone.
      const bool highlight = picking ? picked : (card.selected || is_active_in_dwindle);
      renderCardChromeOver(ctx, mon, card, w, highlight, it->second.draw_box, theme);
      drawAgentDialogs(ctx, mon, card, w, it->second.draw_box, theme);
    };
    // A window group's card: its chrome and its members' thumbnails (renderGroupCard). It wears the
    // highlight a window's card does when picked or selected, or when it holds the windows focus
    // mode shows (the tiled level is it or inside it) as the working set's cards do.
    const double frame_now = nowMs();
    const auto blend_it = group_blends_.find(it->second.workspace_id);
    const GroupBlend* blend = blend_it == group_blends_.end() ? nullptr : &blend_it->second;
    const bool editing_here = title_edit_ && title_edit_->workspace == it->second.workspace_id;
    const auto draw_group = [&](holodesk::canvas::PresentedCard card) {
      const GroupId group = groupOfCard(card.window);
      const bool picked = picking && st->isPicked(card.window);
      if (picking && !picked) card.opacity *= pick_dim;
      GroupCardLook look;
      look.workspace = it->second.workspace_id;
      const bool holds_focus_mode =
          !st->activeWindows().empty() && st->isAncestorOrSelf(group, st->tiledLevel());
      look.highlight = picking ? picked : (card.selected || holds_focus_mode);
      look.drop_target = st->dropTarget() == group;
      look.hovered = st->hoveredTitle() == group;
      look.edit = editing_here && title_edit_->group == group && st->mapOpen() ? &title_edit_->text : nullptr;
      look.blend = blend;
      look.now = frame_now;
      renderGroupCard(ctx, mon, card, *st, look, it->second.draw_box, theme);
    };
    // While the hold shows the Map as it closed, the cards staying behind are already fading.
    const auto fade_out =
        st->mapOpen() ? std::nullopt : closeFadeOpacity(mon, it->second.workspace_id);
    // The other cards fade in evenly over the descent, not on its fast-settling move curve.
    const double fade_in = descent ? evenFade(descents_.at(mon.get()).progress) : 1.0;
    std::vector<std::pair<holodesk::canvas::PresentedCard, PHLWINDOW>> landing;
    for (const auto& card : it->second.presentation.cards) {
      if (isGroupCard(card.window)) {
        // No window of its own: it fades in over the descent and out with the Map like the cards
        // that stay in the Map.
        auto shown = card;
        if (descent) shown.opacity *= fade_in;
        else if (fade_out) shown.opacity *= *fade_out;
        draw_group(shown);
        continue;
      }
      auto w = findWindowById(card.window);
      // A closed window's card can linger while it animates out: never draw an empty card.
      if (!w || !hc::mapped(w)) continue;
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
    // 3) Front overlays: selection marquee & drop highlight, then the edge markers for windows
    // off screen, fading in with the cards over the descent and out with them as the Map closes
    // (fade_out is empty while the Map is open).
    renderMapOverlays(ctx, mon, it->second, theme);
    if (st->mapOpen()) {
      // Where in the groups the Map is: the breadcrumb, under the markers (input takes a marker's
      // press first). The link under the pointer lights up where a press there would be the
      // breadcrumb's (input's rules); every move redraws the Map.
      const auto pointer = breadcrumbPointerOn(mon, it->second, *st);
      renderBreadcrumb(ctx, mon, it->second, theme, static_cast<float>(fade_in), &pointer);
      renderEdgeMarkers(ctx, mon, it->second, theme, static_cast<float>(fade_in));
    } else {
      // The breadcrumb fades out with the cards, showing where the Map was as it closed.
      renderBreadcrumb(ctx, mon, it->second, theme, static_cast<float>(fade_out.value_or(1.0)), nullptr);
      renderEdgeMarkers(ctx, mon, closingMarkers(it->second, *st), theme,
                        static_cast<float>(fade_out.value_or(1.0)));
    }
    return;
  }

  if (event.stage == RENDER_POST) {
    const auto it = frames_.find(mon.get());
    if ((it != frames_.end() && it->second.valid && it->second.needs_next_frame) ||
        close_fades_.contains(mon.get()) || groundBlurSettling(mon)) {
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
    // The engine's native-size configuration, and how many publications it has refused since the
    // last it took: refused ones leave the cards of windows new since then blank.
    out += std::format("{{\"id\":{},\"map_open\":{},\"sizes_configuration\":{},\"sizes_refused\":{},\"windows\":[",
                       id, st.mapOpen() ? "true" : "false", st.publishedSizes().configuration,
                       st.publishedSizes().refusals);
    std::vector<std::pair<WindowId, bool>> owned;
    for (WindowId w : st.activeWindows()) owned.emplace_back(w, false);
    for (WindowId w : st.hiddenWindows()) owned.emplace_back(w, true);
    bool first = true;
    for (const auto& [wid, hidden] : owned) {
      if (!first) out += ',';
      first = false;
      const auto it = windows_by_id_.find(wid);
      const auto w = it == windows_by_id_.end() ? nullptr : it->second.lock();
      out += std::format("{{\"id\":{},\"hidden\":{},\"live\":{},\"level\":\"{}\"", wid,
                         hidden ? "true" : "false", w && hc::mapped(w) ? "true" : "false",
                         levelName(st.levelOf(wid).value_or(kTopLevel)));
      if (w) {
        const auto box = w->size(Desktop::View::IGeometric::GEOMETRIC_GOAL);
        const auto geo = hc::isX11(w) ? Vector2D{} : hc::geometrySize(w);
        out += std::format(",\"class\":\"{}\",\"title\":\"{}\",\"hyprland\":[{:.0f},{:.0f}],\"committed\":[{:.0f},{:.0f}]",
                           jsonEscape(hc::appID(w)), jsonEscape(hc::title(w)), box.x, box.y,
                           geo.x, geo.y);
        if (auto surf = w->wlSurface() ? w->wlSurface()->resource() : nullptr) {
          out += std::format(",\"surface\":[{:.0f},{:.0f}],\"buffer\":[{:.0f},{:.0f}],\"subsurfaces\":{}",
                             surf->m_current.size.x, surf->m_current.size.y, surf->m_current.bufferSize.x,
                             surf->m_current.bufferSize.y, surf->m_subsurfaces.size());
        }
      }
      // The window's Map card: its world rectangle (in its level's Map), and where the Map last
      // drew it on screen.
      if (const auto card = st.itemBounds(wid)) {
        const auto& b = *card;
        out += std::format(",\"card_world\":[{:.1f},{:.1f},{:.1f},{:.1f}]", b.x, b.y, b.width, b.height);
        // The card's size as the window's last published size gives it, and whether it has it.
        if (const auto& pub = st.publishedSizes(); pub.configuration != 0) {
          if (const auto size = pub.sizes.find(wid); size != pub.sizes.end()) {
            const double ew = size->second.first * pub.scale, eh = size->second.second * pub.scale;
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
    // `cards` and the camera are the viewed level's Map's; the window groups' levels follow
    // (group_report.hpp).
    const auto address = [this](WindowId wid) -> std::optional<std::string> {
      const auto w = findWindowById(wid);
      if (!w) return std::nullopt;
      return std::format("0x{:x}", windowAddress(w));
    };
    ws_arr += std::format(
        "{{\"id\":{},\"map_open\":{},\"active\":{},\"hidden\":{},\"cards\":{},\"camera_x\":{:.2f},\"camera_y\":{:.2f},{}}}",
        id, st.mapOpen() ? "true" : "false", st.activeWindows().size(), st.hiddenWindows().size(),
        st.engine().layout().cards.size(), st.engine().layout().camera_x,
        st.engine().layout().camera_y, levelsStatusJson(st, address));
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
      const auto id = ws ? hc::numberedID(ws) : std::nullopt;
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
