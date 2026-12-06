// SPDX-License-Identifier: MIT
// When a canvas workspace's Working mode tiles as a row, its settings, and the three-finger
// swipe that scrolls it.
//
// The swipe: Hyprland's trackpad gestures do nothing on a swipe's begin and pick a gesture once
// it has moved 5 px (CTrackpadGestures::gestureUpdate). This adds up the same movement without
// cancelling anything. On the update that crosses 5 px, a mostly sideways swipe is the row's: that
// update, every later one and the end are cancelled, so Hyprland never starts a gesture (no
// workspace switch), and the row follows the fingers. A mostly vertical one is left alone, so
// three fingers up still open the Map and down still return. Two-finger scrolling is a different
// event and never touched: apps keep it.
#include "glasses_row.hpp"

#include "canvas_algorithm.hpp"
#include "session.hpp"
#include "xreal.hpp"

#include "hypr_compat.hpp"
#include <hyprland/src/config/values/types/BoolValue.hpp>
#include <hyprland/src/config/values/types/FloatValue.hpp>
#include <hyprland/src/config/values/types/IntValue.hpp>
#include <hyprland/src/config/values/types/StringValue.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/devices/IPointer.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/layout/algorithm/Algorithm.hpp>
#include <hyprland/src/layout/space/Space.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/state/WorkspaceState.hpp>
#include <hyprland/src/workspace/HLWorkspace.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace omarchy::canvas {
namespace {

using Config::Values::CBoolValue;
using Config::Values::CFloatValue;
using Config::Values::CIntValue;
using Config::Values::CStringValue;

// Layout pixels per unit of touchpad swipe, at scroll_speed 1: a comfortable swipe moves about
// one 30% column on the glasses.
constexpr double kSwipePixelsPerUnit = 3.0;
// Hyprland's own threshold before it picks a gesture.
constexpr double kSwipeDecideAt = 5.0;

struct RowConfig {
  SP<CBoolValue> enabled;
  SP<CFloatValue> width;
  SP<CFloatValue> fullWidth;
  SP<CFloatValue> laptopWidth;
  SP<CFloatValue> laptopFullWidth;
  SP<CFloatValue> minWidth;
  SP<CFloatValue> laptopMinWidth;
  SP<CIntValue> maxStack;
  SP<CStringValue> newWindow;
  SP<CIntValue> scrollFingers;
  SP<CFloatValue> scrollSpeed;
  SP<CBoolValue> snapToCenter;
  SP<CBoolValue> followFocus;
  SP<CBoolValue> laptop;
};

using row::SwipeAxis;

struct Swipe {
  bool tracking = false;
  SwipeAxis axis = SwipeAxis::kUndecided;
  Vector2D total;
  PHLWORKSPACEREF workspace;
};

RowConfig g_cfg;
Swipe g_swipe;
std::vector<CHyprSignalListener> g_listeners;
// The scheduled syncGlassesRows(), so requests fold into one and an unload can cancel it.
uint64_t g_syncSeq = 0;
// Between installGlassesRow and removeGlassesRow. After removal the plugin is unloading, but
// Hyprland still calls the canvas layout while it swaps each canvas workspace back to dwindle, and
// by then the glasses module has forgotten the glasses: a row on them looked out of date, and the
// sync scheduled for it ran after the plugin's code was gone (SIGSEGV in an idle callback,
// Nov 30, twice, both with a row on the glasses). Once removed, nothing is wanted or scheduled.
bool g_installed = false;

// The workspace's canvas layout, special workspaces included.
CCanvasAlgorithm* anyCanvasOf(const PHLWORKSPACE& ws) {
  if (!ws) return nullptr;
  const auto space = hc::space(ws);
  if (!space || !space->algorithm()) return nullptr;
  return dynamic_cast<CCanvasAlgorithm*>(space->algorithm()->tiledAlgo().get());
}

CCanvasAlgorithm* canvasOf(const PHLWORKSPACE& ws) {
  if (!ws || hc::isSpecial(ws)) return nullptr;
  return anyCanvasOf(ws);
}

CCanvasAlgorithm* swipeTarget() {
  return canvasOf(g_swipe.workspace.lock());
}

void onSwipeBegin(IPointer::SSwipeBeginEvent e, Event::SCallbackInfo& /*info*/) {
  g_swipe = {};
  const auto s = glassesRowSettings();
  if (static_cast<int>(e.fingers) != s.scroll_fingers || !Desktop::focusState()) return;
  const auto mon = Desktop::focusState()->monitor();
  if (!mon || mon->m_activeSpecialWorkspace || g_session.isMapOpenOn(mon)) return;
  auto* algo = canvasOf(mon->m_activeWorkspace);
  if (!algo || !algo->rowScrollable()) return;
  g_swipe.tracking = true;
  g_swipe.workspace = mon->m_activeWorkspace;
}

void scrollBy(double finger_dx) {
  auto* algo = swipeTarget();
  if (!algo) return;
  // The row follows the fingers: fingers to the left move it left.
  algo->scrollRowBy(-finger_dx * kSwipePixelsPerUnit * glassesRowSettings().scroll_speed);
}

void onSwipeUpdate(IPointer::SSwipeUpdateEvent e, Event::SCallbackInfo& info) {
  if (!g_swipe.tracking || g_swipe.axis == SwipeAxis::kOther) return;
  if (g_swipe.axis == SwipeAxis::kSideways) {
    info.cancelled = true;
    scrollBy(e.delta.x);
    return;
  }
  g_swipe.total += e.delta;
  g_swipe.axis = row::swipeAxis(g_swipe.total.x, g_swipe.total.y, kSwipeDecideAt);
  if (g_swipe.axis != SwipeAxis::kSideways) return;
  info.cancelled = true;
  if (auto* algo = swipeTarget()) algo->beginRowScroll();
  scrollBy(g_swipe.total.x);
}

// The end always goes on to Hyprland. It saw the swipe begin, and its gesture stays active until it
// sees the end: hiding the end left every later three-finger swipe undetected and the touchpad
// stuck until some other swipe happened to finish it. On a canvas workspace the sideways gesture
// it finishes does nothing (tapestry.lua).
void onSwipeEnd(IPointer::SSwipeEndEvent /*e*/, Event::SCallbackInfo& /*info*/) {
  if (g_swipe.tracking && g_swipe.axis == SwipeAxis::kSideways) {
    if (auto* algo = swipeTarget()) {
      algo->settleRow();
      // The onboarding tour's "scroll the row" step.
      if (const auto ws = algo->rowWorkspace()) {
        if (const auto id = hc::numberedID(ws)) g_session.postTourEvent("row-scroll", *id);
      }
    }
  }
  g_swipe = {};
}

// Focus moved within a row, from the keyboard, a click or a window opening: show the window. Not
// when the pointer only passed over it (focus follows the mouse): the row stays where it is.
void onWindowActive(PHLWINDOW w, Desktop::eFocusReason reason) {
  if (!w || !glassesRowSettings().follow_focus) return;
  auto* algo = canvasOf(w->m_workspace);
  if (!algo || !algo->rowMode()) return;
  if (reason == Desktop::FOCUS_REASON_FFM) {
    algo->keepPlaceForFocus();
    return;
  }
  const double before = algo->rowOffset();
  algo->recalculate();
  // The row scrolled to show the window (SUPER+arrows): the onboarding tour's "scroll the row"
  // step counts it, like a swipe.
  if (algo->rowOffset() != before) {
    if (const auto ws = algo->rowWorkspace()) {
      if (const auto id = hc::numberedID(ws)) g_session.postTourEvent("row-scroll", *id);
    }
  }
}

}  // namespace

// The widths last worked out on a real screen, for Hyprland's stand-in output while the glasses
// change mode.
std::optional<row::ScreenWidths> g_lastScreenWidths;

row::Settings glassesRowSettings() {
  row::Settings s;
  if (g_cfg.enabled) s.enabled = g_cfg.enabled->value();
  if (g_cfg.width) s.width = g_cfg.width->value();
  if (g_cfg.fullWidth) s.full_width = g_cfg.fullWidth->value();
  if (g_cfg.laptopWidth) s.laptop_width = g_cfg.laptopWidth->value();
  if (g_cfg.laptopFullWidth) s.laptop_full_width = g_cfg.laptopFullWidth->value();
  if (g_cfg.minWidth) s.min_width = g_cfg.minWidth->value();
  if (g_cfg.laptopMinWidth) s.laptop_min_width = g_cfg.laptopMinWidth->value();
  if (g_cfg.maxStack) s.max_stack = static_cast<int>(g_cfg.maxStack->value());
  if (g_cfg.newWindow) s.new_window = row::parseNewWindow(g_cfg.newWindow->value());
  if (g_cfg.scrollFingers) s.scroll_fingers = static_cast<int>(g_cfg.scrollFingers->value());
  if (g_cfg.scrollSpeed) s.scroll_speed = g_cfg.scrollSpeed->value();
  if (g_cfg.snapToCenter) s.snap_to_center = g_cfg.snapToCenter->value();
  if (g_cfg.followFocus) s.follow_focus = g_cfg.followFocus->value();
  if (g_cfg.laptop) s.laptop = g_cfg.laptop->value();
  return row::sanitized(s);
}

row::ScreenWidths rowScreenWidths(const PHLWORKSPACE& ws, double view_w) {
  const auto mon = ws ? ws->m_monitor.lock() : nullptr;
  // Hyprland's stand-in output while the glasses change mode, or just after they went: the widths
  // stay those of the screen before it, for the moment it is up.
  if (mon && mon->m_name == "FALLBACK" && xrealInTransition() && g_lastScreenWidths) return *g_lastScreenWidths;
  const auto widths = row::screenWidths(glassesRowSettings(), mon && xrealGlassesOn(mon->m_name), view_w);
  if (widths.view > 0.0) g_lastScreenWidths = widths;
  return widths;
}

bool rowOnGlasses(const PHLWORKSPACE& ws) {
  const auto mon = ws ? ws->m_monitor.lock() : nullptr;
  return mon && xrealGlassesOn(mon->m_name);
}

bool toggleFocusedFullWidth() {
  if (!g_installed || !Desktop::focusState()) return false;
  const auto mon = Desktop::focusState()->monitor();
  if (!mon || mon->m_activeSpecialWorkspace || g_session.isMapOpenOn(mon)) return false;
  auto* algo = canvasOf(mon->m_activeWorkspace);
  return algo && algo->rowMode() && algo->toggleFullWidth();
}


std::optional<bool> glassesRowWanted(const PHLWORKSPACE& ws) {
  if (!g_installed || !ws) return std::nullopt;
  const auto s = glassesRowSettings();
  if (!s.enabled) return false;
  const auto mon = ws->m_monitor.lock();
  if (!mon) return std::nullopt;
  if (xrealGlassesOn(mon->m_name)) return true;
  // Hyprland's stand-in output while the glasses change mode, or just after they went.
  if (mon->m_name == "FALLBACK" && xrealInTransition()) return std::nullopt;
  return row::wantedOn(s, false);
}

void syncGlassesRows() {
  if (!State::workspaceState()) return;
  for (const auto& ws : State::workspaceState()->workspacesCopy()) {
    auto* algo = anyCanvasOf(ws);
    if (!algo) continue;
    algo->syncRowMode();
    // New settings apply at once.
    if (algo->rowMode()) algo->recalculate();
  }
}

void syncGlassesRowsSoon() {
  // After the event that prompted it has finished: the glasses module has seen the monitor
  // change, Hyprland has put the workspaces where they go, and no Hyprland loop is mid-walk.
  if (!g_installed || g_syncSeq != 0 || !g_pEventLoopManager) return;
  g_syncSeq = g_pEventLoopManager->doLater([] {
    g_syncSeq = 0;
    syncGlassesRows();
  });
}

void installGlassesRow(HANDLE handle) {
  // Set from ~/.config/hypr/tapestry-glasses.lua by tapestry.lua.
  const auto width = [](const char* name, const char* description, double def) {
    return makeShared<CFloatValue>(name, description, def,
                                   Config::Values::SFloatValueOptions{.min = row::kMinWidth, .max = row::kMaxWidth});
  };
  g_cfg.enabled = makeShared<CBoolValue>("plugin:tapestry:glasses_enabled",
                                         "Lay Working mode out as a scrolling row on XREAL glasses", true);
  g_cfg.width = width("plugin:tapestry:glasses_width",
                      "Default width of a window on the glasses, as a fraction of their view", 0.40);
  g_cfg.fullWidth = width("plugin:tapestry:glasses_full_width",
                          "Full width on the glasses (a window alone, or SUPER+F), as a fraction of their view", 0.50);
  g_cfg.laptopWidth = width("plugin:tapestry:glasses_laptop_width",
                            "Default width of a window on the laptop, as a fraction of its view", 0.50);
  g_cfg.laptopFullWidth = width("plugin:tapestry:glasses_laptop_full_width",
                                "Full width on the laptop (a window alone, or SUPER+F), as a fraction of its view", 1.0);
  g_cfg.minWidth = width("plugin:tapestry:glasses_min_width",
                         "Width of each window on the glasses once the default no longer fits them all, as a fraction of their view", 0.30);
  g_cfg.laptopMinWidth = width("plugin:tapestry:glasses_laptop_min_width",
                               "Width of each window on the laptop once the default no longer fits them all, as a fraction of its view", 0.50);
  g_cfg.maxStack = makeShared<CIntValue>("plugin:tapestry:glasses_max_stack",
                                         "At most this many windows on top of each other in a column", 2,
                                         Config::Values::SIntValueOptions{.min = 1, .max = row::kMaxStackLimit});
  g_cfg.newWindow = makeShared<CStringValue>(
      "plugin:tapestry:glasses_new_window",
      "Where a new window goes: aspect (like dwindle) or column (always a new column)", "aspect",
      Config::Values::SStringValueOptions{.validator = [](const Config::STRING& v) -> std::expected<void, std::string> {
        if (v == "aspect" || v == "column") return {};
        return std::unexpected("glasses_new_window must be \"aspect\" or \"column\"");
      }});
  g_cfg.scrollFingers = makeShared<CIntValue>("plugin:tapestry:glasses_scroll_fingers",
                                              "Fingers for the swipe that scrolls the row (3 to 5)", 3,
                                              Config::Values::SIntValueOptions{.min = 3, .max = 5});
  g_cfg.scrollSpeed = makeShared<CFloatValue>("plugin:tapestry:glasses_scroll_speed",
                                              "How far the row moves per finger movement", 1.0,
                                              Config::Values::SFloatValueOptions{.min = 0.1, .max = 10.0});
  g_cfg.snapToCenter = makeShared<CBoolValue>("plugin:tapestry:glasses_snap_to_center",
                                              "On lifting the fingers, settle with the nearest window centered", true);
  g_cfg.followFocus = makeShared<CBoolValue>("plugin:tapestry:glasses_follow_focus",
                                             "Scroll the row to show a window focused off screen", true);
  g_cfg.laptop = makeShared<CBoolValue>("plugin:tapestry:glasses_laptop",
                                        "Lay Working mode out as the row on the laptop too, not just on XREAL glasses", true);
  for (const auto& value : std::initializer_list<SP<Config::Values::IValue>>{
           g_cfg.enabled, g_cfg.width, g_cfg.fullWidth, g_cfg.laptopWidth, g_cfg.laptopFullWidth, g_cfg.minWidth,
           g_cfg.laptopMinWidth, g_cfg.maxStack,
           g_cfg.newWindow, g_cfg.scrollFingers, g_cfg.scrollSpeed, g_cfg.snapToCenter, g_cfg.followFocus,
           g_cfg.laptop}) {
    HyprlandAPI::addConfigValueV2(handle, value);
  }

  auto& ev = Event::bus()->m_events;
  g_listeners.push_back(ev.monitor.added.listen([](PHLMONITOR) { syncGlassesRowsSoon(); }));
  g_listeners.push_back(ev.monitor.removed.listen([](PHLMONITOR) { syncGlassesRowsSoon(); }));
  g_listeners.push_back(ev.workspace.moveToMonitor.listen([](PHLWORKSPACE, PHLMONITOR) { syncGlassesRowsSoon(); }));
  g_listeners.push_back(ev.config.reloaded.listen([]() { syncGlassesRowsSoon(); }));
  g_listeners.push_back(ev.window.active.listen([](PHLWINDOW w, Desktop::eFocusReason reason) { onWindowActive(w, reason); }));
  g_listeners.push_back(ev.gesture.swipe.begin.listen(onSwipeBegin));
  g_listeners.push_back(ev.gesture.swipe.update.listen(onSwipeUpdate));
  g_listeners.push_back(ev.gesture.swipe.end.listen(onSwipeEnd));
  g_installed = true;
  syncGlassesRowsSoon();
}

void removeGlassesRow() {
  g_installed = false;
  if (g_syncSeq != 0 && g_pEventLoopManager) g_pEventLoopManager->removeDoLater(g_syncSeq);
  g_syncSeq = 0;
  g_listeners.clear();
  g_swipe = {};
  g_cfg = {};
}

}  // namespace omarchy::canvas
