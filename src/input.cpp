// SPDX-License-Identifier: MIT
// Zero-hook Event::bus() Map input router.
// 100% pass-through when Map is closed; zero function hooks; leaves stock dwindle binds untouched.

#include "input.hpp"
#include "chrome_layout.hpp"
#include "group_chrome.hpp"
#include "map_gestures.hpp"
#include "agent_claims.hpp"
#include "render_chrome.hpp"
#include "window_outline.hpp"
#include "session.hpp"

#include "hypr_compat.hpp"
#include <hyprland/src/config/ConfigValue.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/desktop/state/ViewState.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/devices/IKeyboard.hpp>
#include <hyprland/src/devices/IPointer.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/managers/SeatManager.hpp>
#include <hyprland/src/managers/SessionLockManager.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopTimer.hpp>
#include <hyprland/src/managers/input/InputManager.hpp>
#include <hyprland/src/pointer/PointerManager.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/protocols/core/DataDevice.hpp>
#include <hyprland/src/state/MonitorState.hpp>

#include <linux/input-event-codes.h>
#include <wayland-server-protocol.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace omarchy::canvas {

namespace {

std::vector<CHyprSignalListener> g_input_listeners;

struct DoubleClickTracker {
  double last_ms = -1e9;
  holodesk::canvas::Point last_pos{};
  int count = 0;

  int onPress(holodesk::canvas::Point p, double now_ms) noexcept {
    constexpr double kDoubleClickDist = 5.0;
    const double dx = p.x - last_pos.x;
    const double dy = p.y - last_pos.y;
    if (now_ms - last_ms <= kDoubleClickMs && (dx * dx + dy * dy) <= kDoubleClickDist * kDoubleClickDist) {
      ++count;
    } else {
      count = 1;
    }
    last_ms = now_ms;
    last_pos = p;
    return count;
  }

  void reset() noexcept {
    last_ms = -1e9;
    count = 0;
  }
};

DoubleClickTracker g_clicks;

// Buttons whose press the Map consumed. Hyprland records held buttons only after the
// mouse.button event survives (InputManager.cpp:722-746), so a cancelled press never shows up in
// CInputManager::hasHeldButtons(); the lost-release guard has to use this set instead.
uint32_t g_held_buttons = 0;  // bit (canvas button index) per held button

constexpr uint32_t heldBit(int btn) noexcept { return 1u << btn; }

// A left press the Map took for itself, not the engine (a card picked with SUPER or Shift, or a
// press ignored just after a click entered a window group): its release is taken too.
bool g_pick_press = false;
// A left press focus mode's go-to button took (focusTabGoAt): its release is nobody's either.
bool g_tab_go_press = false;

// A click on a window group's body enters it; a press until then (the second click of a
// double-click, say) is ignored, so it doesn't land on a card in the group's Map.
double g_ignore_presses_until_ms = -1e9;

// The device each press came from. Hyprland's mouse.button event doesn't name it, but each
// pointer device's own button signal does, and runs in the same call as that event: right after
// it, since the listener that emits mouse.button registered first; or right before it, once
// Hyprland re-attaches a device turned off and on again in its config. So whichever of the two
// runs second tells the engine whether the press's primary drag pans: a mouse's does, a
// trackpad's draws the marquee. A device not yet listened to (it clicked before it ever moved)
// leaves the press as it was, drawing the marquee.
struct DeviceListener {
  WP<IPointer> device;
  CHyprSignalListener button;
};
std::vector<DeviceListener> g_device_listeners;

// The Map monitor whose engine took the primary press the device listener is about to name;
// cleared by every button event, so it never outlives its own.
PHLMONITOR g_press_mon;

// A left press a device named before its mouse.button event ran; that event takes it, or drops
// it if it is about another press.
struct EarlyPress {
  uint32_t time_ms = 0;
  bool touchpad = false;
};
std::optional<EarlyPress> g_early_press;

void setPrimaryDragPans(PHLMONITOR mon, bool touchpad) {
  auto* st = g_session.activeMapStateForMonitor(mon);
  if (!st || !st->mapOpen()) return;
  st->engine().SetPrimaryDragPans(!touchpad);
}

void onDeviceButton(const IPointer::SButtonEvent& event, bool touchpad) {
  if (event.state != WL_POINTER_BUTTON_STATE_PRESSED || event.button != BTN_LEFT) return;
  if (const auto mon = std::exchange(g_press_mon, nullptr))
    setPrimaryDragPans(mon, touchpad);
  else
    g_early_press = EarlyPress{event.timeMs, touchpad};
}

// Listens to every pointer device Hyprland has, and to none it has dropped. Called on each
// pointer event while a Map is open, so a mouse plugged in is heard from its first motion.
void syncDeviceListeners() {
  if (!g_pInputManager) return;
  const auto& pointers = g_pInputManager->m_pointers;
  std::erase_if(g_device_listeners, [&](const DeviceListener& l) {
    const auto device = l.device.lock();
    return !device || std::ranges::find(pointers, device) == pointers.end();
  });
  for (const auto& pointer : pointers) {
    if (!pointer || std::ranges::any_of(g_device_listeners, [&](const DeviceListener& l) {
          return l.device.lock() == pointer;
        }))
      continue;
    g_device_listeners.push_back(
        {pointer, pointer->m_pointerEvents.button.listen(
                      [weak = WP<IPointer>(pointer)](const IPointer::SButtonEvent& event) {
                        if (const auto device = weak.lock())
                          onDeviceButton(event, device->m_isTouchpad);
                      })});
  }
}

// When the Map wheel last said the Map panned: a wheel has no end, so the tour hears of it at
// most twice a second.
double g_last_wheel_pan_ms = -1e9;

// SUPER, and no other modifier: SUPER-clicks (and SUPER+A, every window) pick windows to take to
// focus mode together, as Command-clicks pick on a Mac. The Map hears a press before Hyprland's
// mouse binds do, so SUPER+drag's move and resize binds never see a press the Map takes.
bool superOnly() noexcept {
  if (!g_pInputManager) return false;
  const Input::ModifierMask mods = g_pInputManager->getModsFromAllKBs();
  const auto others = Input::ModifierMask(Input::HL_MODIFIER_CTRL) | Input::HL_MODIFIER_SHIFT |
                      Input::HL_MODIFIER_ALT;
  return (mods & Input::HL_MODIFIER_META) && !(mods & others);
}

bool superHeld() noexcept {
  return g_pInputManager && (g_pInputManager->getModsFromAllKBs() & Input::HL_MODIFIER_META);
}

// Shift, and no other modifier: Shift-clicks pick cards to make a window group of.
bool shiftOnly() noexcept {
  if (!g_pInputManager) return false;
  const Input::ModifierMask mods = g_pInputManager->getModsFromAllKBs();
  const auto others = Input::ModifierMask(Input::HL_MODIFIER_META) | Input::HL_MODIFIER_CTRL |
                      Input::HL_MODIFIER_ALT;
  return (mods & Input::HL_MODIFIER_SHIFT) && !(mods & others);
}

bool shiftHeld() noexcept {
  return g_pInputManager && (g_pInputManager->getModsFromAllKBs() & Input::HL_MODIFIER_SHIFT);
}

bool shellAt(Vector2D pos, PHLMONITOR mon) noexcept {
  if (!mon || !Desktop::viewState()) return false;
  Vector2D local;
  PHLLS layer;
  if (Desktop::viewState()->hitTest().layerPopupSurfaceAt(pos, mon, &local, &layer)) return true;
  for (int i : {2, 3}) {
    if (Desktop::viewState()->hitTest().layerSurfaceAt(pos, &mon->m_layerSurfaceLayers[i], &local,
                                                       &layer))
      return true;
  }
  return false;
}

bool stockOverlayWindowAt(Vector2D pos, PHLMONITOR mon) noexcept {
  if (!mon || !Desktop::viewState()) return false;
  if (mon->m_activeSpecialWorkspace) return true;
  const auto w = Desktop::viewState()->hitTest().windowAt(
      pos, Desktop::View::ALLOW_FLOATING | Desktop::View::RESERVED_EXTENTS | Desktop::View::INPUT_EXTENTS);
  if (!w || !hc::mapped(w)) return false;
  return !g_session.isWindowManagedInMap(w, mon);
}

// Whether a press at `at` on `claimed`'s go-to button is the button's: nothing in the way (a layer
// surface such as the bar, another window over the tab) and no Map open on that screen, which
// draws its own tabs (drawnTabGoAt).
bool focusTabGoClear(Vector2D at, const PHLWINDOW& claimed) noexcept {
  if (!State::monitorState() || !Desktop::viewState()) return false;
  const auto mon = State::monitorState()->query().vec(at).run();
  if (!mon || g_session.isMapOpenOn(mon) || shellAt(at, mon)) return false;
  const auto over = Desktop::viewState()->hitTest().windowAt(at, Desktop::View::ALLOW_FLOATING);
  return !over || over == claimed;
}

int linuxButtonToCanvas(uint32_t btn) noexcept {
  if (btn == BTN_LEFT) return 1;
  if (btn == BTN_MIDDLE) return 2;
  if (btn == BTN_RIGHT) return 3;
  return 0;
}

holodesk::canvas::Point toMonitorLocal(Vector2D global_pos, PHLMONITOR mon) noexcept {
  return {global_pos.x - mon->m_position.x, global_pos.y - mon->m_position.y};
}

bool shouldYieldPointer(Vector2D pos, PHLMONITOR& out_mon) noexcept {
  if (!State::monitorState()) return true;
  out_mon = State::monitorState()->query().vec(pos).run();
  if (!out_mon || !g_session.isMapOpenOn(out_mon)) return true;  // yields on non-Map monitors too
  if (g_pSeatManager && g_pSeatManager->m_seatGrab) return true;
  if (PROTO::data && PROTO::data->dndActive()) return true;
  if (shellAt(pos, out_mon) || stockOverlayWindowAt(pos, out_mon)) return true;
  return false;
}

bool g_map_cursor = false;

}  // namespace

bool mapHasPointerAt(Vector2D pos, PHLMONITOR mon) {
  PHLMONITOR at;
  return mon && !shouldYieldPointer(pos, at) && at == mon;
}

void takeMapCursor() {
  if (g_map_cursor) return;
  g_map_cursor = true;
  if (g_pSeatManager) g_pSeatManager->setPointerFocus(nullptr, {});
  if (g_pHyprRenderer) g_pHyprRenderer->setCursorFromName("left_ptr", true);
}

void releaseMapCursor() {
  g_map_cursor = false;
}

void resetMapPresses() {
  g_ignore_presses_until_ms = -1e9;
}

namespace {

void onMouseMove(Vector2D pos, Event::SCallbackInfo& info) {
  if (!g_session.anyMapOpen()) return;
  syncDeviceListeners();
  // SUPER was let go where the Map didn't see it (another surface had the keyboard): the pick
  // goes now.
  if (g_session.anyMapPick() && !superHeld()) {
    g_session.commitMapPicks();
    if (!g_session.anyMapOpen()) return;
  }
  // Likewise Shift, for a pick that makes a window group.
  if (g_session.anyMapPick(PickPurpose::kGroup) && !shiftHeld()) g_session.commitGroupPicks();
  PHLMONITOR mon;
  if (shouldYieldPointer(pos, mon)) {
    releaseMapCursor();  // Hyprland's handling sets the cursor for what is under it
    // Off the Map (onto the bar, a dialog): no title bar or breadcrumb link is under the pointer
    // any more.
    if (auto* st = mon ? g_session.activeMapStateForMonitor(mon) : nullptr; st) {
      const auto map_ws = mon->m_activeWorkspace ? hc::numberedID(mon->m_activeWorkspace) : std::nullopt;
      const bool crumb_lit = map_ws && drawnBreadcrumbLit(*map_ws);
      if (st->hoveredTitle() || crumb_lit) {
        st->clearTitleHover();
        g_session.damageMapViewport(mon);
      }
    }
    return;
  }
  takeMapCursor();

  auto* st = g_session.activeMapStateForMonitor(mon);
  if (!st || !st->mapOpen()) return;

  const double now = g_session.nowMs();
  // Unplug / lost-release safety guard: a gesture with no Map-consumed button still held is stale.
  if (st->engine().gesture().kind != holodesk::canvas::GestureKind::kIdle && g_held_buttons == 0) {
    st->engine().Cancel(now);
  }

  const auto local = toMonitorLocal(pos, mon);
  st->engine().PointerMove(local, now);
  // A card dragged by its title bar over a window group's card would join that group if let go.
  st->trackDropTarget(local, now);
  // Over a window group's title bar its pencil shows (the Map is redrawn on every move anyway).
  st->trackTitleHover(local, now);
  g_session.onMapInputMutated(mon, *st, now);
  info.cancelled = true;
}

// A group op from the pointer (drop-to-join, the minus) may have emptied the group viewed, which
// then went: the Map shows the level now viewed (WorkspaceCanvasState::removeEmptyGroups).
void followGroupOp(PHLMONITOR mon, WorkspaceCanvasState& st, LevelId viewed_before) {
  if (st.viewedLevel() == viewed_before) return;
  NavResult moved;
  moved.level_changed = true;
  moved.forced = true;
  g_session.applyNavigation(mon, st, moved);
}

void onMouseButton(IPointer::SButtonEvent event, Event::SCallbackInfo& info) {
  g_press_mon = nullptr;  // a press the Map doesn't hand to the engine names no device
  auto early = std::exchange(g_early_press, std::nullopt);
  if (early && (event.state != WL_POINTER_BUTTON_STATE_PRESSED || event.button != BTN_LEFT ||
                event.timeMs != early->time_ms))
    early.reset();
  // Clear on every release, even ones the Map yields, so a lost release can't wedge the set.
  const int btn = linuxButtonToCanvas(event.button);
  const bool pressed = event.state == WL_POINTER_BUTTON_STATE_PRESSED;
  if (!pressed && btn != 0) g_held_buttons &= ~heldBit(btn);
  const bool pick_release = btn == 1 && !pressed && std::exchange(g_pick_press, false);

  // Focus mode's go-to button on a claimed window's name tab (window_outline.cpp draws it in the
  // gap above the window): a plain left press on it goes to the window the agent works from
  // (agentGoto), after this event, as the focus it moves warps the cursor. The press and its
  // release are nobody else's.
  if (btn == 1 && !pressed && std::exchange(g_tab_go_press, false)) {
    info.cancelled = true;
    return;
  }
  if (btn == 1 && pressed && g_pInputManager && !superHeld() && !shiftHeld()) {
    const Vector2D at = g_pInputManager->getMouseCoordsInternal();
    if (const auto claimed = focusTabGoAt(at); claimed && focusTabGoClear(at, claimed)) {
      g_tab_go_press = true;
      if (g_pEventLoopManager) {
        const PHLWINDOWREF window = claimed;
        g_pEventLoopManager->doLater([window]() {
          if (const auto w = window.lock()) agentGoto(w);
        });
      }
      info.cancelled = true;
      return;
    }
  }

  if (!g_session.anyMapOpen() || !g_pInputManager) return;
  syncDeviceListeners();
  const Vector2D pos = g_pInputManager->getMouseCoordsInternal();
  PHLMONITOR mon;
  if (shouldYieldPointer(pos, mon)) {
    // A press the Map lets through (on the bar, a dialog above the Map, another monitor) is a
    // press outside the title being typed: it keeps what was typed.
    if (pressed && g_session.titleEdit()) g_session.endTitleEdit(/*keep=*/true);
    return;
  }

  auto* st = g_session.activeMapStateForMonitor(mon);
  if (!st || !st->mapOpen()) return;

  if (btn == 0) {
    info.cancelled = true;
    return;
  }

  const double now = g_session.nowMs();
  const auto local = toMonitorLocal(pos, mon);

  if (pick_release) {
    info.cancelled = true;
    return;
  }

  // Just after a click entered a window group, a press (and its release) is nobody's.
  if (btn == 1 && pressed && now < g_ignore_presses_until_ms) {
    g_pick_press = true;
    info.cancelled = true;
    return;
  }

  // The breadcrumb at the Map's top-left (breadcrumb.hpp) takes every press on it, so none starts a
  // pan or a marquee or reaches a card beneath; a primary click on a level above the one viewed goes
  // straight there, as climbing to it would (jumpTo). An edge marker drawn over it keeps its own
  // presses. With SUPER or Shift held the press goes nowhere: a jump would drop the pick unseen. A
  // title being typed keeps what was typed, as with a press anywhere else. After a jump, the second
  // click of a double-click is nobody's, as after entering a group: on a collapsed path it would
  // land on the link now under it and jump again.
  if (pressed && st->engine().gesture().kind == holodesk::canvas::GestureKind::kIdle) {
    const auto map_ws = mon->m_activeWorkspace ? hc::numberedID(mon->m_activeWorkspace) : std::nullopt;
    const auto* crumbs = map_ws ? drawnBreadcrumb(*map_ws) : nullptr;
    const auto* frame = g_session.cachedFrame(mon);
    const bool on_marker = frame && edge_markers::at(frame->markers, local);
    const auto crumb_press = crumbs ? breadcrumb::press(*crumbs, local, on_marker, btn == 1, superHeld() || shiftHeld())
                                    : breadcrumb::Press{};
    if (crumb_press.taken) {
      if (g_session.titleEdit()) g_session.endTitleEdit(/*keep=*/true);
      if (crumb_press.jump) {
        const auto moved = st->jumpTo(*crumb_press.jump, now);
        if (moved.action != NavAction::kNone) {
          g_ignore_presses_until_ms = now + kDoubleClickMs;
          g_pick_press = true;  // its release is nobody's either
        }
        g_session.applyNavigation(mon, *st, moved);
      }
      g_clicks.reset();
      g_session.onMapInputMutated(mon, *st, now);
      info.cancelled = true;
      return;
    }
  }

  // While a group's title is typed, a press on its title bar (but its X and minus) is taken, so it
  // neither drags the group nor ends the typing; a press anywhere else keeps what was typed, then
  // does what it always does (on the X: closes the group's windows; on the minus: unpacks it).
  if (pressed && g_session.titleEdit()) {
    const GroupId editing = g_session.titleEdit()->group;
    if (btn == 1 && g_session.titleEditOn(mon) && st->titleBarAt(local, now) == editing) {
      bool on_control = false;
      for (const auto& card : st->engine().Project(now).cards)
        if (card.window == groupCardId(editing)) {
          const auto hit = hitCardControl(card, local, /*inside_group=*/false,
                                          drawnGroupTitleWidth(g_session.titleEdit()->workspace, card.window));
          on_control = hit == CardControlHit::kClose || hit == CardControlHit::kMinus;
        }
      if (!on_control) {
        g_pick_press = true;
        info.cancelled = true;
        return;
      }
    }
    g_session.endTitleEdit(/*keep=*/true);
  }

  // Zero-hook cached-entry-pixel mitigation (InputManager.cpp:259): synthesize PointerMove at
  // the exact current pointer coordinate on every press and release before PointerDown/Up.
  st->engine().PointerMove(local, now);

  // A marker on the Map's edge for a window off screen takes every press, so none starts a pan or
  // a marquee; a primary click glides the Map to that window's card the way a notification frames
  // one (FrameWindow), picking and focusing nothing. It hit-tests the markers this monitor's frame
  // drew (session.hpp brings edge_markers in).
  if (pressed && st->engine().gesture().kind == holodesk::canvas::GestureKind::kIdle) {
    if (const auto* frame = g_session.cachedFrame(mon)) {
      if (const WindowId window = edge_markers::at(frame->markers, local)) {
        if (btn == 1) st->engine().FrameWindow(window, now);
        g_clicks.reset();
        g_session.onMapInputMutated(mon, *st, now);
        info.cancelled = true;
        return;
      }
    }
  }

  // The go-to button on an agent's name tab (drawnTabGoAt, as this monitor's Map frame drew it)
  // takes every press on it, so none starts a pan or reaches the card under the tab; a primary
  // click goes to the window the agent works from (agentGoto: in this Map, a glide to its card and
  // out with it). Its release is nobody's.
  if (pressed && st->engine().gesture().kind == holodesk::canvas::GestureKind::kIdle) {
    if (const auto claimed = drawnTabGoAt(mon, local.x, local.y)) {
      if (btn == 1) g_pick_press = true;
      g_clicks.reset();
      if (btn == 1 && !superHeld() && !shiftHeld()) agentGoto(claimed);
      info.cancelled = true;
      return;
    }
  }

  // SUPER-click on a card picks its window, or takes it back out of the pick; letting go of SUPER
  // leaves the Map with everything picked (onKeyboardKey). Shift-click picks the same way any card,
  // a window group's too, and letting go of Shift makes a group of two or more. Either modifier
  // held over a marquee (a right-drag, or a trackpad's left-drag) puts its cards in the pick on
  // release; a mouse's left-drag on the ground pans, modifier or not.
  const bool super_pick = superOnly();
  const bool shift_pick = !super_pick && shiftOnly();
  const PickPurpose purpose = shift_pick ? PickPurpose::kGroup : PickPurpose::kFocusMode;
  if (btn == 1 && pressed && (super_pick || shift_pick) &&
      st->engine().gesture().kind == holodesk::canvas::GestureKind::kIdle) {
    if (const WindowId win = st->windowAt(local, now)) {
      st->togglePick(win, purpose);
      g_pick_press = true;
      g_clicks.reset();
      g_session.onMapInputMutated(mon, *st, now);
      info.cancelled = true;
      return;
    }
  }
  // A SUPER or Shift marquee adds what it touches to that pick: whichever drag drew it, a right-drag
  // or a trackpad's left-drag (a mouse's left-drag pans, and pickMarquee leaves a pan alone).
  if ((btn == 1 || btn == 3) && !pressed && (super_pick || shift_pick) && st->engine().gesture().moved &&
      st->pickMarquee(now, purpose)) {
    g_session.onMapInputMutated(mon, *st, now);
    info.cancelled = true;
    return;
  }

  if (pressed) {
    // Intercept host-drawn Omarchy x close and [N] stack badges / layered edges (Policy::control_size=0)
    // before CanvasEngine::PointerDown so spread cascade never opens.
    if (btn == 1) {
      const auto view = st->engine().Project(now);
      for (auto it = view.cards.rbegin(); it != view.cards.rend(); ++it) {
        if (!it->bounds.contains(local) && !it->stack_cue.footprint.contains(local)) continue;
        const auto map_ws = mon->m_activeWorkspace ? hc::numberedID(mon->m_activeWorkspace) : std::nullopt;
        const auto hit = hitCardControl(*it, local, st->viewedLevel() != kTopLevel,
                                        map_ws ? drawnGroupTitleWidth(*map_ws, it->window) : std::nullopt);
        if (hit == CardControlHit::kPencil) {
          // Rename the group in its title bar; the Map's keys go to it until Enter, Esc or a click.
          if (map_ws) g_session.beginTitleEdit(*map_ws, groupOfCard(it->window));
          g_session.onMapInputMutated(mon, *st, now);
          info.cancelled = true;
          return;
        }
        if (hit == CardControlHit::kMinus) {
          // A window's card out of the group it is in, a level up; a group's card unpacks the group
          // a level up, its cards landing where its card was.
          const LevelId viewed = st->viewedLevel();
          if (st->minusItem(it->window, now) && isGroupCard(it->window)) {
            // The group's cards now sit where its card was: the second press of a fast double-press
            // (and its release) is nobody's, so it can't land on one of them, a nested group's minus
            // or a window's X included.
            g_ignore_presses_until_ms = now + kDoubleClickMs;
            g_pick_press = true;
            g_clicks.reset();
          }
          followGroupOp(mon, *st, viewed);
          g_session.onMapInputMutated(mon, *st, now);
          info.cancelled = true;
          return;
        }
        if (hit == CardControlHit::kClose) {
          // A window's card asks it to close; a group's asks every window inside it, at any depth.
          // onMapInputMutated hands the closes to the apps.
          st->closeItem(it->window, now);
          if (isGroupCard(it->window)) {
            // As the windows close, the emptied groups go and the view may move up a level: the
            // second press of a fast double-press (and its release) is nobody's, so it can't land
            // on whatever card is then under it, another group's X included.
            g_ignore_presses_until_ms = now + kDoubleClickMs;
            g_pick_press = true;
            g_clicks.reset();
          }
          g_session.onMapInputMutated(mon, *st, now);
          info.cancelled = true;
          return;
        }
        if (hit == CardControlHit::kNextStack) {
          const WindowId old_top = it->window;
          if (st->engine().PerformForWindow(old_top, holodesk::canvas::Action::kNextStack, now)) {
            if (const auto* card = holodesk::canvas::FindCard(st->engine().layout(), it->card)) {
              const WindowId new_top = holodesk::canvas::Top(*card);
              const auto promo = st->promoteStackTop(old_top, new_top);
              if (promo.selection_committed && mon->m_activeWorkspace) {
                if (const auto ws_id = hc::numberedID(mon->m_activeWorkspace)) {
                  g_session.applyWorkingSetDiff(*ws_id, mon, promo);
                }
              }
            }
          }
          g_session.onMapInputMutated(mon, *st, now);
          info.cancelled = true;
          return;
        }
        break;  // topmost card matched
      }
    }

    const int clicks = (btn == 1) ? g_clicks.onPress(local, now) : 1;
    g_held_buttons |= heldBit(btn);
    st->engine().PointerDown(local, btn, clicks, now);
    if (btn == 1) {
      if (early)
        setPrimaryDragPans(mon, early->touchpad);
      else
        g_press_mon = mon;
    }
  } else {
    // The gesture this release ends: a card the user drags is theirs to place from then on, not
    // where an agent put it; and the onboarding tour's events.
    const auto& g = st->engine().gesture();
    const auto ended_kind = g.kind;
    const bool ended_moved = g.moved;
    const WindowId ended_window = g.window;
    const auto ended_card = g.card;
    // A plain click on a window group's body enters it. The engine would take it for a click on a
    // window, so its gesture is dropped instead of ended. The next press, if it comes as the second
    // click of a double-click, lands on the group's Map: it is ignored.
    if (const GroupId group = groupBodyClick(g, btn)) {
      st->engine().Cancel(now);
      g_clicks.reset();
      g_ignore_presses_until_ms = now + kDoubleClickMs;
      g_session.applyNavigation(mon, *st, st->enter(group, now));
      g_session.onMapInputMutated(mon, *st, now);
      info.cancelled = true;
      return;
    }
    // A card dragged by its title bar and let go over a window group's card joins that group.
    if (btn == 1 && ended_kind == holodesk::canvas::GestureKind::kMapMove && ended_moved) {
      const LevelId viewed = st->viewedLevel();
      // If it joins, the card shrinks into its thumbnail on the group's card from where it was let go.
      if (const WindowId item = st->draggedItem(); item && st->dropTargetAt(local, now))
        g_session.noteGroupBlend(mon, std::span<const WindowId>(&item, 1));
      if (st->dropIntoGroup(local, now)) {
        followGroupOp(mon, *st, viewed);
        g_session.onMapInputMutated(mon, *st, now);
        info.cancelled = true;
        return;
      }
    }
    st->engine().PointerUp(local, btn, now);
    if (ended_kind == holodesk::canvas::GestureKind::kMapMove && ended_moved && ended_card)
      st->userMovedCard(ended_card);
    if (ended_kind == holodesk::canvas::GestureKind::kMapPan && ended_moved)
      g_session.postMapPan(mon);
    if (ended_kind == holodesk::canvas::GestureKind::kMapMove && ended_moved) {
      WindowId moved = ended_window;
      if (!moved) {
        if (const auto* card = holodesk::canvas::FindCard(st->engine().layout(), ended_card))
          moved = holodesk::canvas::Top(*card);
      }
      if (moved) g_session.postCardMoved(mon, moved);
    }
  }

  g_session.onMapInputMutated(mon, *st, now);
  info.cancelled = true;
}

void onMouseAxis(IPointer::SAxisEvent event, Event::SCallbackInfo& info) {
  if (!g_session.anyMapOpen() || !g_pInputManager) return;
  const Vector2D pos = g_pInputManager->getMouseCoordsInternal();
  PHLMONITOR mon;
  if (shouldYieldPointer(pos, mon)) return;

  auto* st = g_session.activeMapStateForMonitor(mon);
  if (!st || !st->mapOpen()) return;

  // The Map pans with three fingers (onSwipeUpdate); two-finger scrolling does nothing here, and
  // reaches no window either, since the Map covers them. Mouse wheels still pan.
  if (event.source == WL_POINTER_AXIS_SOURCE_FINGER) {
    info.cancelled = true;
    return;
  }
  const double now = g_session.nowMs();
  // Hyprland's InputManager applies natural_scroll directly inside libinput (InputManager.cpp:1448).
  // ~15.0 libinput pixels per notch for wheels that report no discrete steps.
  constexpr double kPixelsPerNotch = 15.0;
  const double notches = event.deltaDiscrete != 0 ? static_cast<double>(event.deltaDiscrete)
                                                  : (event.delta / kPixelsPerNotch);
  const double dx = (event.axis == WL_POINTER_AXIS_HORIZONTAL_SCROLL) ? -notches : 0.0;
  const double dy = (event.axis == WL_POINTER_AXIS_VERTICAL_SCROLL) ? -notches : 0.0;
  st->engine().Wheel(dx, dy, now, holodesk::canvas::WheelSource::kNotched);

  g_session.onMapInputMutated(mon, *st, now);
  // A wheel has no end: say the Map panned at most twice a second.
  if (now - g_last_wheel_pan_ms > 500.0) {
    g_last_wheel_pan_ms = now;
    g_session.postMapPan(mon);
  }
  info.cancelled = true;
}

// Three-finger swipes pan the Map, the way two-finger scrolling did, except one that starts out
// straight down, which goes a level down when the fingers lift (out of the Map at the level it
// opened on), and, in a window group's Map, one straight up, which climbs out of the group
// (map_gestures.hpp judges them). Taken from the swipe's begin, so none of Hyprland's three-finger
// gestures (workspace switch, the menu) starts while the Map is open.
constexpr uint32_t kMapPanFingers = 3;
// libinput pixels per notch of precise scrolling.
constexpr double kSwipePixelsPerNotch = 15.0;

// A sideways swipe drifts a little up or down, and an up-or-down one a little sideways; the
// drift is damped, not locked, so the other direction still moves a little. Which way the swipe
// is going is judged from its recent motion, so turning mid-swipe frees the other direction.
constexpr double kSwipeDominance = 2.0;    // one direction this many times the other
constexpr double kSwipeDriftShare = 0.2;   // what is left of the other direction then
constexpr double kSwipeRecentWeight = 0.3; // the newest update's share of the recent motion

PHLMONITOR g_swipe_mon;
swipe::Kind g_swipe_kind = swipe::Kind::kUndecided;
Vector2D g_swipe_total;
Vector2D g_swipe_recent;

// The update's motion with the drift across the swipe's direction damped.
Vector2D dampSwipeDrift(Vector2D delta) {
  g_swipe_recent = g_swipe_recent * (1.0 - kSwipeRecentWeight) + delta * kSwipeRecentWeight;
  const double ax = std::abs(g_swipe_recent.x), ay = std::abs(g_swipe_recent.y);
  if (ax > ay * kSwipeDominance) return {delta.x, delta.y * kSwipeDriftShare};
  if (ay > ax * kSwipeDominance) return {delta.x * kSwipeDriftShare, delta.y};
  return delta;
}

void panMap(WorkspaceCanvasState& st, Vector2D delta) {
  // Hyprland applies natural scrolling inside libinput for scrolls but not for swipes, so the
  // swipe follows the same setting here: the canvas moves the way two-finger scrolling moved it.
  static auto PNATURAL = CConfigValue<Config::BOOL>("input:touchpad:natural_scroll");
  const double sign = *PNATURAL ? 1.0 : -1.0;
  const double now = g_session.nowMs();
  const Vector2D d = dampSwipeDrift(delta);
  st.engine().Wheel(sign * d.x / kSwipePixelsPerNotch, sign * d.y / kSwipePixelsPerNotch, now,
                    holodesk::canvas::WheelSource::kPrecise);
  g_session.onMapInputMutated(g_swipe_mon, st, now);
}

void onSwipeBegin(IPointer::SSwipeBeginEvent event, Event::SCallbackInfo& info) {
  g_swipe_mon = nullptr;
  g_swipe_kind = swipe::Kind::kUndecided;
  g_swipe_total = {};
  g_swipe_recent = {};
  if (event.fingers != kMapPanFingers || !g_session.anyMapOpen() || !g_pInputManager) return;
  PHLMONITOR mon;
  if (shouldYieldPointer(g_pInputManager->getMouseCoordsInternal(), mon)) return;
  g_swipe_mon = mon;
  info.cancelled = true;
}

void onSwipeUpdate(IPointer::SSwipeUpdateEvent event, Event::SCallbackInfo& info) {
  if (!g_swipe_mon) return;
  info.cancelled = true;
  auto* st = g_session.activeMapStateForMonitor(g_swipe_mon);
  if (!st || !st->mapOpen()) return;
  g_swipe_total += event.delta;
  if (g_swipe_kind == swipe::Kind::kUndecided) {
    g_swipe_kind = swipe::classify(g_swipe_total.x, g_swipe_total.y, st->viewedLevel() != kTopLevel);
    // The pan catches up with the motion it waited on.
    if (g_swipe_kind == swipe::Kind::kPan) panMap(*st, g_swipe_total);
    return;
  }
  if (g_swipe_kind == swipe::Kind::kPan) panMap(*st, event.delta);
}

void onSwipeEnd(IPointer::SSwipeEndEvent event, Event::SCallbackInfo& info) {
  if (!g_swipe_mon) return;
  info.cancelled = true;
  const auto mon = g_swipe_mon;
  g_swipe_mon = nullptr;
  auto* st = g_session.activeMapStateForMonitor(mon);
  if (!st || !st->mapOpen()) return;
  if (g_swipe_kind == swipe::Kind::kDown || g_swipe_kind == swipe::Kind::kUp) {
    // Down retraces the levels climbed, then leaves the Map as Esc does at the level it opened
    // on; up climbs out of the group viewed.
    const double now = g_session.nowMs();
    switch (swipe::onLift(g_swipe_kind, g_swipe_total.y, event.cancelled)) {
      case swipe::Move::kDown: g_session.applyNavigation(mon, *st, st->down(now)); break;
      case swipe::Move::kUp: g_session.applyNavigation(mon, *st, st->up(now)); break;
      case swipe::Move::kNone: break;
    }
    return;
  }
  const double now = g_session.nowMs();
  st->engine().ScrollLifted(now);
  g_session.onMapInputMutated(mon, *st, now);
  if (g_swipe_kind == swipe::Kind::kPan) g_session.postMapPan(mon);
}

// ---- Typing a window group's title -----------------------------------------------------------

// A held key typing into the title repeats on a timer of tapestry's: Hyprland leaves repeat to
// clients, and the title is no client's. Only the latest key held repeats, as in a client.
struct TitleRepeat {
  uint32_t keycode = 0;  // 0: nothing repeating
  TitleKey key = TitleKey::kPass;
  std::string text;
  double interval_ms = 40;
  uint64_t edit_generation = 0;  // the title edit it types into (MapSession::titleEditGeneration)
  SP<CEventLoopTimer> timer;
};
TitleRepeat g_title_repeat;

void stopTitleRepeat() {
  g_title_repeat.keycode = 0;
  if (g_title_repeat.timer) g_title_repeat.timer->updateTimeout(std::nullopt);
}

// Whether some keyboard still has `keycode` down. Hyprland sends no release for a key on a
// keyboard that was disabled or unplugged, or across a VT switch or suspend.
bool keyStillDown(uint32_t keycode) {
  if (!g_pInputManager) return false;
  return std::ranges::any_of(g_pInputManager->m_keyboards,
                             [&](const SP<IKeyboard>& kb) { return kb && kb->m_enabled && kb->getPressed(keycode); });
}

void onTitleRepeat(SP<CEventLoopTimer> self) {
  if (!g_title_repeat.keycode) return;
  // The key went up unseen, the typing ended or moved to another title (a click, the Map closing,
  // another group's pencil) or the keyboard went to another monitor while the key was down.
  const auto focused = Desktop::focusState() ? Desktop::focusState()->monitor() : nullptr;
  if (!keyStillDown(g_title_repeat.keycode) || g_session.titleEditGeneration() != g_title_repeat.edit_generation ||
      !g_session.titleEditOn(focused) || !g_session.editTitle(g_title_repeat.key, g_title_repeat.text)) {
    stopTitleRepeat();
    return;
  }
  self->updateTimeout(std::chrono::milliseconds(std::max<long long>(1, std::llround(g_title_repeat.interval_ms))));
}

void startTitleRepeat(uint32_t keycode, TitleKey key, std::string text, KeyRepeatTiming timing) {
  if (!g_pEventLoopManager) return;
  g_title_repeat.keycode = keycode;
  g_title_repeat.key = key;
  g_title_repeat.text = std::move(text);
  g_title_repeat.interval_ms = timing.interval_ms;
  g_title_repeat.edit_generation = g_session.titleEditGeneration();
  const auto delay = std::chrono::milliseconds(std::max<long long>(1, std::llround(timing.delay_ms)));
  if (g_title_repeat.timer) {
    g_title_repeat.timer->updateTimeout(delay);
    return;
  }
  g_title_repeat.timer = makeShared<CEventLoopTimer>(
      delay, [](SP<CEventLoopTimer> self, void*) { onTitleRepeat(self); }, nullptr);
  g_pEventLoopManager->addTimer(g_title_repeat.timer);
}

// The keyboard a key event came from: the one that has the key down (each keyboard records its
// pressed keys before Hyprland hands the event on), else the seat's.
SP<IKeyboard> keyboardFor(uint32_t keycode) {
  if (g_pInputManager)
    for (const auto& kb : g_pInputManager->m_keyboards)
      if (kb && kb->m_xkbState && kb->getPressed(keycode)) return kb;
  if (g_pSeatManager)
    if (const auto kb = g_pSeatManager->m_keyboard.lock(); kb && kb->m_xkbState) return kb;
  return nullptr;
}

// What the key typed into the title does. The keysym and text come from the keyboard's own xkb
// state, which still holds the modifiers from before this key (Hyprland updates it after the
// event), so Shift, AltGr and Caps Lock type what they would in any window. No compose sequences
// or input method: plain typing only. With no keyboard state to read, only Esc, Enter and
// Backspace are known, so Esc still never closes the Map under the title.
TitleKey readTitleKey(uint32_t keycode, Input::ModifierMask mods, std::string& text, SP<IKeyboard>& kb) {
  kb = keyboardFor(keycode);
  uint32_t sym = 0;
  text.clear();
  if (kb) {
    const xkb_keycode_t code = keycode + 8;
    sym = xkb_state_key_get_one_sym(kb->m_xkbState, code);
    char buf[64];
    const int n = xkb_state_key_get_utf8(kb->m_xkbState, code, buf, sizeof(buf));
    if (n > 0 && static_cast<std::size_t>(n) < sizeof(buf)) text.assign(buf, static_cast<std::size_t>(n));
  } else {
    sym = keycode == KEY_ESC ? keysym::kEscape : keycode == KEY_ENTER ? keysym::kReturn
        : keycode == KEY_BACKSPACE ? keysym::kBackSpace : 0;
  }
  const TitleKeyMods held{.ctrl = static_cast<bool>(mods & Input::HL_MODIFIER_CTRL),
                          .alt = static_cast<bool>(mods & Input::HL_MODIFIER_ALT),
                          .super = static_cast<bool>(mods & Input::HL_MODIFIER_META)};
  return titleKeyFor(sym, held, !text.empty());
}

void onKeyboardKey(IKeyboard::SKeyEvent event, Event::SCallbackInfo& info) {
  // A key repeating into a group's title stops as it is let go, wherever the release goes.
  if (event.state == WL_KEYBOARD_KEY_STATE_RELEASED && event.keycode == g_title_repeat.keycode)
    stopTitleRepeat();
  if (!g_session.anyMapOpen() || !g_pInputManager || !Desktop::focusState()) return;
  // Letting go of SUPER sends the SUPER pick to focus mode. The release still reaches whatever has
  // the keyboard, so nothing is left thinking SUPER is down.
  if (event.state == WL_KEYBOARD_KEY_STATE_RELEASED &&
      (event.keycode == KEY_LEFTMETA || event.keycode == KEY_RIGHTMETA)) {
    if (g_session.anyMapPick()) g_session.commitMapPicks();
    return;
  }
  // Letting go of Shift makes the Shift-click pick a window group, the same way.
  if (event.state == WL_KEYBOARD_KEY_STATE_RELEASED &&
      (event.keycode == KEY_LEFTSHIFT || event.keycode == KEY_RIGHTSHIFT)) {
    if (g_session.anyMapPick(PickPurpose::kGroup)) g_session.commitGroupPicks();
    return;
  }
  if (event.state != WL_KEYBOARD_KEY_STATE_PRESSED) return;
  if (g_pSessionLockManager && g_pSessionLockManager->isSessionLocked()) return;
  if (hc::exclusiveKeyboardLayer()) return;

  const auto mon = Desktop::focusState()->monitor();
  if (!mon || mon->m_activeSpecialWorkspace || !g_session.isMapOpenOn(mon)) return;
  if (auto focused = Desktop::focusState()->window();
      focused && !g_session.isWindowManagedInMap(focused, mon)) {
    return;  // never intercept keys aimed at floating/modal dialogs above Map
  }

  auto* st = g_session.activeMapStateForMonitor(mon);
  if (!st || !st->mapOpen()) return;

  const Input::ModifierMask mods = g_pInputManager->getModsFromAllKBs();

  // A window group's title being typed on this Map takes the keys: typing, editing, Enter to keep
  // it, Esc to put it back (and not close the Map). A SUPER or Alt chord keeps it and then does
  // its usual job; modifiers, media and F keys pass.
  if (g_session.titleEditOn(mon)) {
    std::string text;
    SP<IKeyboard> kb;
    const TitleKey key = readTitleKey(event.keycode, mods, text, kb);
    if (key != TitleKey::kPass) {
      stopTitleRepeat();
      g_session.editTitle(key, text);
      if (key != TitleKey::kCommitThenPass) {
        const auto timing = keyRepeatTiming(kb ? std::optional<KeyboardRepeat>(KeyboardRepeat{kb->m_repeatRate, kb->m_repeatDelay})
                                               : std::nullopt);
        if (titleKeyRepeats(key) && timing) startTitleRepeat(event.keycode, key, std::move(text), *timing);
        info.cancelled = true;
        return;
      }
    }
  }

  const bool no_mods = !mods;
  const bool super_held = static_cast<bool>(mods & Input::HL_MODIFIER_META);
  const bool shift_held = static_cast<bool>(mods & Input::HL_MODIFIER_SHIFT);
  const bool other_mods =
      static_cast<bool>(mods & (Input::ModifierMask(Input::HL_MODIFIER_CTRL) | Input::HL_MODIFIER_ALT));

  if (event.keycode == KEY_ESC && (no_mods || superOnly() || shiftOnly())) {
    if (st->picking()) {
      // Esc with SUPER (or Shift) still down drops the pick and stays in the Map.
      st->clearPick();
      g_session.onMapInputMutated(mon, *st, g_session.nowMs());
    } else if (!no_mods) {
      return;
    } else if (st->engine().gesture().kind != holodesk::canvas::GestureKind::kIdle) {
      const double now = g_session.nowMs();
      st->engine().Cancel(now);
      g_session.onMapInputMutated(mon, *st, now);
    } else {
      g_session.closeMap(mon);
    }
    info.cancelled = true;
    return;
  }

  // SUPER+E climbs out of the window group viewed, one level; at the top it does nothing, and the
  // Map stays open (Esc and a swipe down still close it). SUPER+SHIFT+E goes back down: down the
  // levels climbed, then out of the Map at the level it opened on. Both are swallowed so the
  // config's SUPER+E bind, which opens the Map, and Omarchy's SUPER+SHIFT+E (Email) never see them
  // while the Map is open; outside it they are theirs.
  if (super_held && !other_mods && event.keycode == KEY_E) {
    const double now = g_session.nowMs();
    g_session.applyNavigation(mon, *st, shift_held ? st->down(now) : st->up(now));
    info.cancelled = true;
    return;
  }

  // SUPER+A picks every window in the level viewed, as SUPER-clicking each would; letting go of
  // SUPER takes them to focus mode, and SUPER-clicks before that take some back out. Swallowed
  // either way, so no SUPER+A bind runs under the Map.
  if (super_held && !other_mods && !shift_held && event.keycode == KEY_A) {
    if (st->pickAll()) g_session.onMapInputMutated(mon, *st, g_session.nowMs());
    info.cancelled = true;
    return;
  }

  if (super_held && !other_mods && event.keycode == KEY_Z) {
    g_session.performAction(shift_held ? "redo" : "undo", mon);
    info.cancelled = true;
    return;
  }

  if (super_held && !other_mods && !shift_held &&
      (event.keycode == KEY_W || event.keycode == KEY_Q)) {
    // Close the card under the pointer. Over the ground, the bar, a dialog above the Map or
    // another monitor, close nothing, and still swallow the key so Hyprland doesn't close the
    // focused window instead.
    const Vector2D pos = g_pInputManager->getMouseCoordsInternal();
    PHLMONITOR pointer_mon;
    if (!shouldYieldPointer(pos, pointer_mon) && pointer_mon == mon) {
      const double now = g_session.nowMs();
      if (st->closeWindowAt(toMonitorLocal(pos, mon), now))
        g_session.onMapInputMutated(mon, *st, now);
    }
    info.cancelled = true;
    return;
  }

  if (no_mods && event.keycode == KEY_TAB) {
    g_session.performAction("next-stack", mon);
    info.cancelled = true;
  }
}

}  // namespace

void installMapInput(HANDLE /*handle*/) {
  auto& input = Event::bus()->m_events.input;
  g_input_listeners.push_back(input.mouse.move.listen(onMouseMove));
  g_input_listeners.push_back(input.mouse.button.listen(onMouseButton));
  g_input_listeners.push_back(input.mouse.axis.listen(onMouseAxis));
  auto& gesture = Event::bus()->m_events.gesture;
  g_input_listeners.push_back(gesture.swipe.begin.listen(onSwipeBegin));
  g_input_listeners.push_back(gesture.swipe.update.listen(onSwipeUpdate));
  g_input_listeners.push_back(gesture.swipe.end.listen(onSwipeEnd));
  g_input_listeners.push_back(input.keyboard.key.listen(onKeyboardKey));
}

void removeMapInput() {
  g_input_listeners.clear();
  if (g_title_repeat.timer && g_pEventLoopManager) g_pEventLoopManager->removeTimer(g_title_repeat.timer);
  g_title_repeat = {};
  g_clicks.reset();
  g_held_buttons = 0;
  g_pick_press = false;
  g_ignore_presses_until_ms = -1e9;
  g_device_listeners.clear();
  g_press_mon = nullptr;
  g_early_press.reset();
  g_swipe_mon = nullptr;
}

}  // namespace omarchy::canvas
