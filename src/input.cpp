// SPDX-License-Identifier: MIT
// Zero-hook Event::bus() Map input router.
// 100% pass-through when Map is closed; zero function hooks; leaves stock dwindle binds untouched.

#include "input.hpp"
#include "chrome_layout.hpp"
#include "session.hpp"

#include "hypr_compat.hpp"
#include <hyprland/src/config/ConfigValue.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/desktop/state/ViewState.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/devices/IPointer.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/managers/SeatManager.hpp>
#include <hyprland/src/managers/SessionLockManager.hpp>
#include <hyprland/src/managers/input/InputManager.hpp>
#include <hyprland/src/pointer/PointerManager.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/protocols/core/DataDevice.hpp>
#include <hyprland/src/state/MonitorState.hpp>

#include <linux/input-event-codes.h>
#include <wayland-server-protocol.h>

#include <algorithm>
#include <cmath>
#include <optional>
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
    constexpr double kDoubleClickMs = 400.0;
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

// A left press that picked a card with Shift: its release is the pick's too, not the engine's.
bool g_pick_press = false;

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

// Shift, and no other modifier: Shift-clicks pick windows to take to Working mode together.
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

void takeMapCursor() {
  if (g_map_cursor) return;
  g_map_cursor = true;
  if (g_pSeatManager) g_pSeatManager->setPointerFocus(nullptr, {});
  if (g_pHyprRenderer) g_pHyprRenderer->setCursorFromName("left_ptr", true);
}

void releaseMapCursor() {
  g_map_cursor = false;
}

namespace {

void onMouseMove(Vector2D pos, Event::SCallbackInfo& info) {
  if (!g_session.anyMapOpen()) return;
  syncDeviceListeners();
  // Shift was let go where the Map didn't see it (another surface had the keyboard): the pick
  // goes now.
  if (g_session.anyMapPick() && !shiftHeld()) {
    g_session.commitMapPicks();
    if (!g_session.anyMapOpen()) return;
  }
  PHLMONITOR mon;
  if (shouldYieldPointer(pos, mon)) {
    releaseMapCursor();  // Hyprland's handling sets the cursor for what is under it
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

  st->engine().PointerMove(toMonitorLocal(pos, mon), now);
  g_session.onMapInputMutated(mon, *st, now);
  info.cancelled = true;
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

  if (!g_session.anyMapOpen() || !g_pInputManager) return;
  syncDeviceListeners();
  const Vector2D pos = g_pInputManager->getMouseCoordsInternal();
  PHLMONITOR mon;
  if (shouldYieldPointer(pos, mon)) return;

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

  // Shift-click on a card picks its window, or takes it back out of the pick; letting go of Shift
  // leaves the Map with everything picked (onKeyboardKey). Shift on empty canvas still draws a
  // marquee, whose windows join the pick on release.
  if (btn == 1 && pressed && shiftOnly() &&
      st->engine().gesture().kind == holodesk::canvas::GestureKind::kIdle) {
    if (const WindowId win = st->windowAt(local, now)) {
      st->togglePick(win);
      g_pick_press = true;
      g_clicks.reset();
      g_session.onMapInputMutated(mon, *st, now);
      info.cancelled = true;
      return;
    }
  }
  // A Shift marquee (a right-drag; a trackpad's left-drag too) adds what it touches to the pick.
  if ((btn == 1 || btn == 3) && !pressed && shiftOnly() && st->engine().gesture().moved &&
      st->pickMarquee(now)) {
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
        const auto hit = hitCardControl(*it, local);
        if (hit == CardControlHit::kClose) {
          st->engine().PerformForWindow(it->window, holodesk::canvas::Action::kClose, now);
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
// straight down: that one leaves the Map when the fingers lift. Taken from the swipe's begin, so
// none of Hyprland's three-finger gestures (workspace switch, the menu) starts while the Map is
// open. Like Hyprland's gestures, a swipe is judged on its first few pixels.
constexpr uint32_t kMapPanFingers = 3;
// libinput pixels per notch of precise scrolling.
constexpr double kSwipePixelsPerNotch = 15.0;
// How far the fingers go before the swipe is judged as a pan or a swipe down.
constexpr double kSwipeDecideDistance = 10.0;
// Straight down: within about 25 degrees of vertical (tan 25 = 0.47).
constexpr double kSwipeDownSlope = 0.47;
// A swipe down shorter than this, when the fingers lift, leaves the Map open.
constexpr double kSwipeDownCloseDistance = 50.0;

// A sideways swipe drifts a little up or down, and an up-or-down one a little sideways; the
// drift is damped, not locked, so the other direction still moves a little. Which way the swipe
// is going is judged from its recent motion, so turning mid-swipe frees the other direction.
constexpr double kSwipeDominance = 2.0;    // one direction this many times the other
constexpr double kSwipeDriftShare = 0.2;   // what is left of the other direction then
constexpr double kSwipeRecentWeight = 0.3; // the newest update's share of the recent motion

enum class MapSwipe { kUndecided, kPan, kDown };

PHLMONITOR g_swipe_mon;
MapSwipe g_swipe_kind = MapSwipe::kUndecided;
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
  g_swipe_kind = MapSwipe::kUndecided;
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
  if (g_swipe_kind == MapSwipe::kUndecided) {
    if (g_swipe_total.size() < kSwipeDecideDistance) return;
    const bool down = g_swipe_total.y > 0 && std::abs(g_swipe_total.x) <= g_swipe_total.y * kSwipeDownSlope;
    g_swipe_kind = down ? MapSwipe::kDown : MapSwipe::kPan;
    // The pan catches up with the motion it waited on.
    if (g_swipe_kind == MapSwipe::kPan) panMap(*st, g_swipe_total);
    return;
  }
  if (g_swipe_kind == MapSwipe::kPan) panMap(*st, event.delta);
}

void onSwipeEnd(IPointer::SSwipeEndEvent event, Event::SCallbackInfo& info) {
  if (!g_swipe_mon) return;
  info.cancelled = true;
  const auto mon = g_swipe_mon;
  g_swipe_mon = nullptr;
  auto* st = g_session.activeMapStateForMonitor(mon);
  if (!st || !st->mapOpen()) return;
  if (g_swipe_kind == MapSwipe::kDown) {
    if (!event.cancelled && g_swipe_total.y >= kSwipeDownCloseDistance) g_session.closeMap(mon);
    return;
  }
  const double now = g_session.nowMs();
  st->engine().ScrollLifted(now);
  g_session.onMapInputMutated(mon, *st, now);
  if (g_swipe_kind == MapSwipe::kPan) g_session.postMapPan(mon);
}

void onKeyboardKey(IKeyboard::SKeyEvent event, Event::SCallbackInfo& info) {
  if (!g_session.anyMapOpen() || !g_pInputManager || !Desktop::focusState()) return;
  // Letting go of Shift sends the Shift-click pick to Working mode. The release still reaches
  // whatever has the keyboard, so nothing is left thinking Shift is down.
  if (event.state == WL_KEYBOARD_KEY_STATE_RELEASED &&
      (event.keycode == KEY_LEFTSHIFT || event.keycode == KEY_RIGHTSHIFT)) {
    if (g_session.anyMapPick()) g_session.commitMapPicks();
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
  const bool no_mods = !mods;
  const bool super_held = static_cast<bool>(mods & Input::HL_MODIFIER_META);
  const bool shift_held = static_cast<bool>(mods & Input::HL_MODIFIER_SHIFT);
  const bool other_mods =
      static_cast<bool>(mods & (Input::ModifierMask(Input::HL_MODIFIER_CTRL) | Input::HL_MODIFIER_ALT));

  if (event.keycode == KEY_ESC && (no_mods || (shift_held && !super_held && !other_mods))) {
    if (st->picking()) {
      // Esc with Shift still down drops the pick and stays in the Map.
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
  g_clicks.reset();
  g_held_buttons = 0;
  g_pick_press = false;
  g_device_listeners.clear();
  g_press_mon = nullptr;
  g_early_press.reset();
  g_swipe_mon = nullptr;
}

}  // namespace omarchy::canvas
