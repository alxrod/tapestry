// SPDX-License-Identifier: MIT
// Dialogs an agent's app opens follow the window they belong to: hidden with it while it
// is Map-only, drawn on its card in the Map, centred on its tile in the working set, hidden while
// that tile is out of view, and never taking a key while hidden.

#include "session.hpp"
#include "session_internal.hpp"
#include "agent_claims.hpp"
#include "hypr_compat.hpp"
#include "canvas_algorithm.hpp"
#include "render_chrome.hpp"
#include "render_native.hpp"

#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/layout/LayoutManager.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/managers/fullscreen/FullscreenController.hpp>
#include <hyprland/src/render/Renderer.hpp>

#include <algorithm>
#include <ranges>
#include <utility>

namespace omarchy::canvas {

// How much of `w`'s tile (where the layout is taking it, not mid-animation) is on its monitor, as a
// share of the smaller of the tile and the monitor, so a tile wider than the screen counts as in
// view when it covers it. None unless `w` is a shown tile on a tapestry.
std::optional<double> tileShareInView(const PHLWINDOW& w) noexcept {
  if (!w || w->isHidden() || hc::isFloating(w) || !canvasAlgorithmForWindow(w)) return std::nullopt;
  const auto mon = w->m_monitor.lock();
  if (!mon) return std::nullopt;
  const auto pos = w->position(Desktop::View::IGeometric::GEOMETRIC_GOAL);
  const auto size = w->size(Desktop::View::IGeometric::GEOMETRIC_GOAL);
  const auto screen = mon->logicalBox();
  return tileShare({pos.x, pos.y, size.x, size.y}, {screen.x, screen.y, screen.w, screen.h});
}

// The window a dialog belongs to: its nearest ancestor the canvas can tile (hc::parent
// includes an xdg-foreign parent, so a portal's file chooser names the app window it is for),
// past parents that are dialogs too (a chooser's own confirmation). A walk that ends on a tracked
// dialog takes that dialog's anchor; with no tileable ancestor, the window the open followed.
// None when there is none of these.
PHLWINDOW MapSession::agentDialogAnchor(PHLWINDOW w, const AgentOpen& open) const {
  auto anchor = hc::parent(w);
  if (!anchor) anchor = open.parent.lock();
  if (anchor) {
    for (int depth = 0; depth < 16 && !canvasTileable(anchor); ++depth) {  // depth: never a cycle
      const auto up = hc::parent(anchor);
      if (!up || up == w) break;
      anchor = up;
    }
  }
  if (!anchor || !canvasTileable(anchor)) {
    const auto* tracked = findAgentDialog(anchor);
    anchor = tracked ? tracked->anchor.lock() : open.followed.lock();
  }
  return anchor && anchor != w && hc::mapped(anchor) ? anchor : nullptr;
}

MapSession::AgentDialog* MapSession::findAgentDialog(const PHLWINDOW& dialog) {
  if (!dialog) return nullptr;
  const auto it = std::ranges::find_if(agent_dialogs_, [&](const AgentDialog& d) { return d.dialog.lock() == dialog; });
  return it == agent_dialogs_.end() ? nullptr : &*it;
}

const MapSession::AgentDialog* MapSession::findAgentDialog(const PHLWINDOW& dialog) const {
  return const_cast<MapSession*>(this)->findAgentDialog(dialog);
}

std::optional<WorkspaceId> MapSession::workspaceNumberOf(const PHLWINDOW& w) const {
  if (!w) return std::nullopt;
  if (const auto owning = manager_.workspaceOwningWindow(stableWindowId(w))) return owning;
  return w->m_workspace ? hc::numberedID(w->m_workspace) : std::nullopt;
}

void MapSession::showAgentDialog(AgentDialog& entry, bool closing) {
  const bool hidden_by_tapestry = std::exchange(entry.hidden_by_tapestry, false);
  const auto dialog = entry.dialog.lock();
  if (!dialog || !hidden_by_tapestry || !dialog->isHidden()) return;
  if (closing || !hc::mapped(dialog)) {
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
    return !dialog || !hc::mapped(dialog) || !anchor || !hc::mapped(anchor);
  });
  for (auto& entry : agent_dialogs_) {
    const auto dialog = entry.dialog.lock();
    const auto anchor = entry.anchor.lock();
    const bool on_card = agentDialogOnCard(dialog, anchor);
    // Its window's tile out of view: shown, it would stay pinned over the windows that are in view.
    const auto share =
        on_card || dialog->m_workspace != anchor->m_workspace ? std::nullopt : tileShareInView(anchor);
    entry.out_of_view = nextOutOfView(entry.out_of_view, share);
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
      keepClaimedAwake(dialog);  // a chooser hidden as it opens must still draw for the agent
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
  const auto id = workspaceNumberOf(anchor);
  const auto* st = id ? manager_.findState(*id) : nullptr;
  return st && st->mapOpen() && st->ownsWindow(stableWindowId(anchor));
}

void MapSession::placeAgentDialog(AgentDialog& entry, const PHLWINDOW& dialog,
                                  const PHLWINDOW& anchor) {
  // Only on a tile of the working set on a tapestry, beside the dialog.
  if (!g_layoutManager || dialog->isHidden() || anchor->isHidden() || hc::isFloating(anchor)) return;
  if (dialog->m_workspace != anchor->m_workspace || !canvasAlgorithmForWindow(anchor)) return;
  const auto target = dialog->layoutTarget();
  if (!target || !target->floating() || !target->space()) return;
  if (Fullscreen::controller() && Fullscreen::controller()->isFullscreen(dialog)) return;
  // Not under the user's drag; placed_for stays as it was, so a tile that moved meanwhile places it
  // when the drag ends.
  if (g_layoutManager->dragController() && g_layoutManager->dragController()->target() == target) return;
  // The goal, not the animated box: where the layout is taking the tile.
  const auto tile_pos = anchor->position(Desktop::View::IGeometric::GEOMETRIC_GOAL);
  const auto tile_size = anchor->size(Desktop::View::IGeometric::GEOMETRIC_GOAL);
  if (tile_size.x < 1 || tile_size.y < 1) return;
  if (entry.placed_for && entry.placed_for->first == tile_pos && entry.placed_for->second == tile_size)
    return;
  entry.placed_for = {tile_pos, tile_size};
  const auto box = target->position();
  const auto at = centredInArea({tile_pos.x, tile_pos.y, tile_size.x, tile_size.y}, box.w, box.h,
                                workingAreaGlobal(anchor->m_monitor.lock()));
  // The floating layout's own move (what `hl.dsp.window.move` does): the client and the floating
  // algorithm's remembered box follow. misc:float_force_onscreen (off by default) may nudge it
  // further in by its border; placed_for keys on the tile, so that never moves it again.
  g_layoutManager->moveTarget(Vector2D{at.x, at.y} - box.pos(), target);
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
    return hold != close_holds_.end() && hold->second.waits(dialog);
  };
  for (const auto& entry : agent_dialogs_) {
    if (entry.anchor.lock() != anchor) continue;
    const auto dialog = entry.dialog.lock();
    if (!dialog || !hc::mapped(dialog)) continue;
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
  if (const auto ws = workspaceNumberOf(anchor)) moveFocusOffHidden(*ws);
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
    const auto ws = workspaceNumberOf(anchor);
    if (!mon || !ws || !isMapOpenOn(mon) || activeNumberedWorkspaceId(mon) != ws || !closeMap(mon)) {
      dropAgentDialogFocus(dialog, anchor);  // a Map not on screen to close
      return;
    }
  }
  if (!dialog->isHidden()) return;  // back on screen
  // Its tile is out of view (perhaps only now, as the Map closed): the row scrolls it in at once,
  // before anything moves the focus off the dialog, and the dialog shows there with the focus. The
  // row scrolls directly, not by focusing the tile: with general:modal_parent_blocking Hyprland
  // refuses focus to a window with a modal dialog, which a portal's chooser usually is. The row
  // lays itself out from inside a focus change anyway (glasses_row.cpp).
  if (auto* algo = canvasAlgorithmForWindow(anchor); algo && anchor->layoutTarget())
    algo->revealInRow(anchor->layoutTarget());
  syncAgentDialogs();
  // Still hidden (not in a row, or no room to show it): the keys go elsewhere.
  if (dialog->isHidden()) dropAgentDialogFocus(dialog, anchor);
}

}  // namespace omarchy::canvas
