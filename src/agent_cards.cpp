// SPDX-License-Identifier: MIT
// An agent's Map cards (`hyprctl tapestry-agent cards WORKSPACE | place ADDR X Y`): what is on a
// tapestry's Map, and where an agent puts the windows it opened for the user, so the options it
// gathers sit in clusters the user can take in at a glance.
//
// Positions are canvas-core world units, the Map's own coordinates whether or not the Map is open:
// x runs along the band without limit, y from 0 to kBandHeight (2905) down it. A card's x, y is
// its window's top-left (the title bar the Map draws above it isn't counted), w, h its size there.
// They don't change with the screen the Map shows on, so they hold across glasses on and off.

#include "agent_claims.hpp"
#include "json_escape.hpp"
#include "session.hpp"
#include "session_internal.hpp"

#include <format>

namespace omarchy::canvas {

namespace {

// One card as `cards` and `place` print it.
std::string cardJson(const PHLWINDOW& w, WorkspaceId ws_id, const WorkspaceCanvasState& st, WindowId wid) {
  const auto* card = holodesk::canvas::WindowCard(st.engine().layout(), wid);
  const auto bounds = card ? card->bounds : holodesk::canvas::Bounds{};
  const auto* claim = agentClaimOn(w);
  const std::string agent =
      claim && !claim->agent.empty() ? std::format("\"{}\"", jsonEscape(claim->agent)) : "null";
  return std::format(
      "{{\"address\":\"0x{:x}\",\"class\":\"{}\",\"title\":\"{}\",\"pid\":{},\"workspace\":{},"
      "\"state\":\"{}\",\"claimed\":{},\"agent\":{},\"placed\":{},"
      "\"x\":{:.1f},\"y\":{:.1f},\"w\":{:.1f},\"h\":{:.1f}}}",
      windowAddress(w), jsonEscape(hc::appID(w)), jsonEscape(hc::title(w)), static_cast<int>(hc::pid(w)), ws_id,
      st.isHiddenWindow(wid) ? "map" : "working", claim ? "true" : "false", agent,
      st.isPlaced(wid) ? "true" : "false", bounds.x, bounds.y, bounds.width, bounds.height);
}

}  // namespace

std::string MapSession::agentCardsJson(WorkspaceId ws_id) const {
  const auto* st = manager_.findState(ws_id);
  if (!st) return "[]";
  std::string out = "[";
  // In the Map's order, left to right, so a reader sees the clusters as they lie.
  for (const auto& card : st->engine().layout().cards) {
    for (const auto wid : card.windows) {
      const auto w = findWindowById(wid);
      if (!w || !st->ownsWindow(wid)) continue;
      if (out.size() > 1) out += ',';
      out += cardJson(w, ws_id, *st, wid);
    }
  }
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

}  // namespace omarchy::canvas
