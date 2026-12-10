// SPDX-License-Identifier: MIT
// An agent's Map cards (`hyprctl tapestry-agent cards WORKSPACE | place ADDR X Y | present ADDR
// [beside ADDR] [focus] | stow ADDR`): what is on a tapestry's Map, where an agent puts the windows
// it opened for the user, so the options it gathers sit in clusters the user can take in at a
// glance, and the one it brings into the working set beside its terminal to show the user.
//
// Positions are canvas-core world units, the Map's own coordinates whether or not the Map is open:
// x runs along the band without limit, y from 0 to kBandHeight (2905) down it. A card's x, y is
// its window's top-left (the title bar the Map draws above it isn't counted), w, h its size there.
// They don't change with the screen the Map shows on, so they hold across glasses on and off.
//
// Window groups: every group is a Map of its own, its card one card in its parent's Map. A window's
// x, y are in the Map of the level its card is in, and "window_group" names that level's group
// ("g<n>", as tapestry-status lists them) or is null at the top: not "group", which the CLI's
// `--group G` already uses for an agent's unlabelled clusters of cards. Groups' own cards aren't
// listed: they are no windows, and the agent verbs that organize groups come later.

#include "agent_claims.hpp"
#include "group_report.hpp"
#include "json_escape.hpp"
#include "session.hpp"
#include "session_internal.hpp"

#include <hyprland/src/desktop/state/FocusState.hpp>

#include <format>

namespace omarchy::canvas {

namespace {

// One card as `cards` and `place` print it.
std::string cardJson(const PHLWINDOW& w, WorkspaceId ws_id, const WorkspaceCanvasState& st, WindowId wid) {
  const auto bounds = st.itemBounds(wid).value_or(holodesk::canvas::Bounds{});
  const auto* claim = agentClaimOn(w);
  const std::string agent =
      claim && !claim->agent.empty() ? std::format("\"{}\"", jsonEscape(claim->agent)) : "null";
  return std::format(
      "{{\"address\":\"0x{:x}\",\"class\":\"{}\",\"title\":\"{}\",\"pid\":{},\"workspace\":{},"
      "\"state\":\"{}\",\"claimed\":{},\"agent\":{},\"placed\":{},\"window_group\":{},"
      "\"x\":{:.1f},\"y\":{:.1f},\"w\":{:.1f},\"h\":{:.1f}}}",
      windowAddress(w), jsonEscape(hc::appID(w)), jsonEscape(hc::title(w)), static_cast<int>(hc::pid(w)), ws_id,
      st.isHiddenWindow(wid) ? "map" : "working", claim ? "true" : "false", agent,
      st.isPlaced(wid) ? "true" : "false", windowGroupJson(st, wid), bounds.x, bounds.y, bounds.width,
      bounds.height);
}

}  // namespace

std::string MapSession::agentCardsJson(WorkspaceId ws_id) const {
  const auto* st = manager_.findState(ws_id);
  if (!st) return "[]";
  std::string out = "[";
  // Every level's Map, the top's first, each in its own order, left to right, so a reader sees the
  // clusters as they lie.
  st->visitLevelCards([&](LevelId, const holodesk::canvas::Card& card) {
    for (const auto wid : card.windows) {
      if (isGroupCard(wid)) continue;  // a group's card: no window
      const auto w = findWindowById(wid);
      if (!w || !st->ownsWindow(wid)) continue;
      if (out.size() > 1) out += ',';
      out += cardJson(w, ws_id, *st, wid);
    }
  });
  return out + "]";
}

std::string MapSession::agentPlaceCard(const PHLWINDOW& w, double x, double y) {
  const auto ws_id = workspaceNumberOf(w);
  auto* st = ws_id ? manager_.findState(*ws_id) : nullptr;
  const WindowId wid = stableWindowId(w);
  if (!st || !st->isHiddenWindow(wid)) return "not a Map-only window on a tapestry";
  // At the size its window has now: a window that arrived Map-only got its card at the size it had
  // as it arrived, before it took the agent's size, and the Map's next size sync would grow it and
  // shift the cards around it.
  publishNativeSizes(*ws_id, *st, nowMs());
  if (!st->placeCard(wid, x, y, nowMs())) return "couldn't place it";
  if (st->mapOpen()) {
    if (const auto ws = findNumberedWorkspace(*ws_id); ws && ws->m_monitor.lock())
      damageMapViewport(ws->m_monitor.lock());
  }
  return cardJson(w, *ws_id, *st, wid);
}

// The window comes into the working set as the user would see a window picked back from the Map,
// except where it goes (CCanvasAlgorithm::showBeside: right of `beside`) and that nothing else
// changes: no other window is hidden, and focus stays unless asked for. With the Map open it stays
// open, the window's card now one of the working set's, drawn selected; its tile takes its place
// when the user leaves the Map. Its claim (the ring) is kept, and guards the user's focus for a
// moment, as when it opened.
std::string MapSession::agentPresent(const PHLWINDOW& w, const PHLWINDOW& beside, bool focus) {
  const auto ws_id = workspaceNumberOf(w);
  auto* st = ws_id ? manager_.findState(*ws_id) : nullptr;
  const WindowId wid = stableWindowId(w);
  if (!st || !st->ownsWindow(wid)) return "not a window on a tapestry";
  if (beside && (workspaceNumberOf(beside) != ws_id || !st->ownsWindow(stableWindowId(beside)) ||
                 st->isHiddenWindow(stableWindowId(beside))))
    return "the window to go beside isn't in that workspace's working set";
  const auto ws = findNumberedWorkspace(*ws_id);
  const auto mon = ws ? ws->m_monitor.lock() : nullptr;
  // Focus mode shows one level's windows: one in another level's Map (a window group) joins the
  // tiled level's first, its card beside the working set's there.
  const LevelId viewed = st->viewedLevel();
  if (!st->joinTiledLevel(wid, nowMs())) return "couldn't bring it out of its window group";
  if (mon && isMapOpenOn(mon) && activeNumberedWorkspaceId(mon) == ws_id) {
    // Its group emptied and went while the Map showed it: the Map shows the level above now.
    if (st->viewedLevel() != viewed) showViewedLevel(mon, *ws_id, *st);
    damageMapViewport(mon);
  }
  if (st->isHiddenWindow(wid)) {
    auto* algo = canvasAlgorithmFor(ws);
    if (!algo || !w->layoutTarget()) return "not a window on a tapestry";
    if (agentClaimOn(w)) guardAgentWindowFocus(w);
    st->markShown(wid);
    algo->showBeside(w->layoutTarget(), beside ? beside->layoutTarget() : nullptr);
    if (mon) {
      refreshMonitor(mon);
      if (st->mapOpen()) damageMapViewport(mon);
    }
    syncAgentDialogs();
    keepClaimedWindowsAwake();
  }
  if (focus && Desktop::focusState() && !st->mapOpen())
    Desktop::focusState()->fullWindowFocus(w, Desktop::FOCUS_REASON_CLICK);
  return cardJson(w, *ws_id, *st, wid);
}

// Back to Map-only: hidden, its card where an agent placed it or beside the working set
// (WorkspaceCanvasState::stowWindow). Focus moves only if it was on this window, to the working
// set's window most in view (moveFocusOffHidden). A Map open there stays open.
std::string MapSession::agentStow(const PHLWINDOW& w) {
  const auto ws_id = workspaceNumberOf(w);
  auto* st = ws_id ? manager_.findState(*ws_id) : nullptr;
  const WindowId wid = stableWindowId(w);
  if (!st || !st->ownsWindow(wid)) return "not a window on a tapestry";
  if (!st->isHiddenWindow(wid)) {
    st->stowWindow(wid, nowMs());
    hideWindow(w);
    if (const auto ws = findNumberedWorkspace(*ws_id); ws && ws->m_monitor.lock()) {
      const auto mon = ws->m_monitor.lock();
      refreshMonitor(mon);
      if (st->mapOpen()) damageMapViewport(mon);
    }
    syncAgentDialogs();
    if (Desktop::focusState() && Desktop::focusState()->window() == w) moveFocusOffHidden(*ws_id);
  }
  return cardJson(w, *ws_id, *st, wid);
}

}  // namespace omarchy::canvas
