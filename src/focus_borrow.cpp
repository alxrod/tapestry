// SPDX-License-Identifier: MIT
#include "focus_borrow.hpp"

#include "agent.hpp"
#include "agent_claims.hpp"
#include "hypr_compat.hpp"
#include "json_escape.hpp"

#include "canvas_core/focus_borrow.h"

#include <hyprland/src/ipc/s1/S1.hpp>

#if OMARCHY_CANVAS_HYPRLAND_MINOR >= 57
#include <hyprland/src/config/values/types/IntValue.hpp>
#include <hyprland/src/config/values/types/StringValue.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/desktop/state/WindowState.hpp>
#include <hyprland/src/desktop/view/Popup.hpp>
#include <hyprland/src/desktop/view/WLSurface.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/helpers/time/Time.hpp>
#include <hyprland/src/managers/SeatManager.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopTimer.hpp>
#include <hyprland/src/devices/IKeyboard.hpp>
#include <hyprland/src/managers/input/InputManager.hpp>
#include <hyprland/src/managers/input/TextInput.hpp>
#include <hyprland/src/protocols/InputMethodV2.hpp>
#include <hyprland/src/protocols/core/Compositor.hpp>
#include <hyprland/src/render/Framebuffer.hpp>
#include <hyprland/src/render/pass/TexPassElement.hpp>
#endif

#include <algorithm>
#include <chrono>
#include <deque>
#include <format>
#include <string>
#include <vector>

namespace omarchy::canvas {

#if OMARCHY_CANVAS_HYPRLAND_MINOR >= 57
namespace {

namespace hc_ = holodesk::canvas;
using Config::Values::CIntValue;
using Config::Values::CStringValue;
using Clock = std::chrono::steady_clock;

struct BorrowConfig {
  SP<CStringValue> rules, defer;
  SP<CIntValue> freeze, thawCommits, thawSettleMs, thawMaxMs, holdMs, gapMs, ackEvery;
} g_cfg;

struct Frozen {
  PHLWINDOWREF window;
  PHLMONITORREF monitor;
  SP<Render::IFramebuffer> fb;
  Clock::time_point since;
  double snapshotMs = 0;
  bool refocused = false;
  Clock::time_point refocusAt;
  uint32_t commits = 0;          // commits of the window's surface since `refocusAt`
  uint32_t commitsFrozen = 0;    // all commits while frozen
  CHyprSignalListener commit;
};
std::optional<Frozen> g_frozen;
SP<CEventLoopTimer> g_thawTimer;

struct Stats {
  uint64_t checks = 0, begins = 0, snapshotsFailed = 0, thawsByCommit = 0, thawsByCap = 0, aborted = 0;
  std::deque<double> snapshotMs, frozenMs, thawAfterRefocusMs;
  std::deque<uint32_t> commitsWhileFrozen;
} g_stats;

Clock::time_point g_lastUserInput = Clock::now();
int g_buttonsHeld = 0;
std::vector<CHyprSignalListener> g_listeners;
SP<IPC::Socket1::SCommand> g_command;

void push(std::deque<double>& d, double v) {
  d.push_back(v);
  if (d.size() > 500) d.pop_front();
}

double msSince(Clock::time_point t) {
  return std::chrono::duration<double, std::milli>(Clock::now() - t).count();
}

hc_::ThawPolicy thawPolicy() {
  hc_::ThawPolicy p;
  if (g_cfg.thawCommits) p.min_commits = static_cast<uint32_t>(std::max<int64_t>(0, g_cfg.thawCommits->value()));
  if (g_cfg.thawSettleMs) p.settle_ms = static_cast<uint32_t>(std::max<int64_t>(0, g_cfg.thawSettleMs->value()));
  if (g_cfg.thawMaxMs) p.max_ms = static_cast<uint32_t>(std::max<int64_t>(1, g_cfg.thawMaxMs->value()));
  return p;
}

void damage(const PHLWINDOW& w) {
  if (w && g_pHyprRenderer) g_pHyprRenderer->damageWindow(w);
}

void thaw(bool byCommit) {
  if (!g_frozen) return;
  if (g_frozen->refocused) {
    push(g_stats.thawAfterRefocusMs, msSince(g_frozen->refocusAt));
    (byCommit ? g_stats.thawsByCommit : g_stats.thawsByCap)++;
  } else {
    g_stats.aborted++;
  }
  push(g_stats.frozenMs, msSince(g_frozen->since));
  g_stats.commitsWhileFrozen.push_back(g_frozen->commitsFrozen);
  if (g_stats.commitsWhileFrozen.size() > 500) g_stats.commitsWhileFrozen.pop_front();
  const auto w = g_frozen->window.lock();
  g_frozen.reset();
  if (g_thawTimer) g_thawTimer->updateTimeout(std::nullopt);
  damage(w);
}

// Polls the thaw rule every few ms once refocused; also the overall cap on a freeze nobody ended.
void armThawTimer(std::chrono::milliseconds in) {
  if (!g_pEventLoopManager) return;
  if (!g_thawTimer) {
    g_thawTimer = makeShared<CEventLoopTimer>(
        in,
        [](SP<CEventLoopTimer>, void*) {
          if (!g_frozen) return;
          if (!g_frozen->refocused) {
            // A borrow that never said refocused (deskpilot unloaded mid-burst): never keep a stale frame.
            if (msSince(g_frozen->since) > 5000) thaw(false);
            else armThawTimer(std::chrono::milliseconds(100));
            return;
          }
          const auto policy = thawPolicy();
          const auto since = static_cast<uint64_t>(msSince(g_frozen->refocusAt));
          if (hc_::ThawReady(policy, g_frozen->commits, since)) {
            thaw(since < policy.max_ms);
            return;
          }
          armThawTimer(std::chrono::milliseconds(4));
        },
        nullptr);
    g_pEventLoopManager->addTimer(g_thawTimer);
  }
  g_thawTimer->updateTimeout(in);
}

wl_client* clientOf(const PHLWINDOW& w) {
  if (!w || !w->wlSurface() || !w->wlSurface()->resource()) return nullptr;
  return w->wlSurface()->resource()->client();
}

// Whether `client` has a mapped popup (menu, <select> list, tooltip) that defers a borrow for `target`:
// one the user can see and use (hc_::PopupDefers), not one in the agent's own window or in a window
// the user can't see: hidden (Map-only, an inactive group tab) or on a workspace not on screen.
bool popupOpen(wl_client* client, const PHLWINDOW& target) {
  if (!client || !Desktop::windowState()) return false;
  for (const auto& w : Desktop::windowState()->windows()) {
    if (!w || clientOf(w) != client || w->backend().isX11()) continue;
    const bool unseen = w->isHidden() || !w->m_workspace || !w->m_workspace->isVisibleNotCovered();
    if (!hc_::PopupDefers(w == target, unseen)) continue;
    const auto head = hc::popupHead(w);
    if (!head) continue;
    bool open = false;
    head->breadthfirst(
        [&](SP<Desktop::View::CPopup> popup, void*) {
          if (popup && popup != head && popup->mapped() && popup->wlSurface() && popup->wlSurface()->resource())
            open = true;
        },
        nullptr);
    if (open) return true;
  }
  return false;
}

// An input method with a preedit (uncommitted composition) in a text input of `client`.
bool imeComposing(wl_client* client) {
  if (!g_pInputManager) return false;
  auto* ti = g_pInputManager->m_relay.getFocusedTextInput();
  if (!ti || !ti->isEnabled() || ti->client() != client) return false;
  const auto ime = g_pInputManager->m_relay.m_inputMethod.lock();
  return ime && !ime->m_current.preeditString.string.empty();
}

// Keys down on the physical keyboards. Not Hyprland's seat-wide getKeysFromAllKBs: that list is only
// updated for keys that don't go through an input method's keyboard grab, so a key pressed before
// fcitx5 grabs the keyboard and released after stays in it for good.
std::vector<uint32_t> physicallyPressed() {
  std::vector<uint32_t> out;
  if (!g_pInputManager) return out;
  for (const auto& kb : g_pInputManager->m_keyboards) {
    if (!kb || kb->isVirtual() || !kb->m_enabled) continue;
    for (uint32_t key = 1; key < 256; ++key)
      if (kb->getPressed(key) && !std::ranges::contains(out, key)) out.push_back(key);
  }
  return out;
}

std::string checkJson(std::string_view args) {
  g_stats.checks++;
  // <address> <waited-ms>
  const auto sp = args.find(' ');
  const auto addr = agent::parseAddress(args.substr(0, sp));
  uint64_t waited = 0;
  if (sp != std::string_view::npos) waited = std::strtoull(std::string(args.substr(sp + 1)).c_str(), nullptr, 10);
  const auto w = addr ? windowAtAddress(*addr) : nullptr;
  if (!w || !hc::mapped(w)) return R"({"verdict":"refuse","reason":"gone: no such window"})";
  const auto client = clientOf(w);
  const auto rules = hc_::ParseBorrowRules(g_cfg.rules ? g_cfg.rules->value() : std::string{});
  const auto appID = w->metadata().appID();
  const auto policy = hc_::PolicyFor(rules, appID);
  hc_::BorrowObservation seen;
  const auto kb = g_pSeatManager->m_state.keyboardFocus.lock();
  const auto ptr = g_pSeatManager->m_state.pointerFocus.lock();
  seen.user_keyboard_in_app = kb && kb->client() == client;
  seen.user_pointer_in_app = ptr && ptr->client() == client;
  if (const auto hl = kb ? Desktop::View::CWLSurface::fromResource(kb) : nullptr)
    seen.user_in_window = Desktop::View::CWindow::fromView(hl->view()) == w;
  seen.user_idle_ms = static_cast<uint64_t>(msSince(g_lastUserInput));
  seen.popup_open = popupOpen(client, w);
  seen.ime_composing = imeComposing(client);
  seen.button_held = g_buttonsHeld > 0;
  const auto held = physicallyPressed();
  seen.key_held = !held.empty();
  seen.waited_ms = waited;
  // Which deferrals are in force (all by default); switching one off is for measuring what it prevents.
  const std::string defer = g_cfg.defer ? g_cfg.defer->value() : std::string{"button,key,popup,ime"};
  const auto on = [&](std::string_view name) { return defer.find(name) != std::string::npos; };
  const bool popupSeen = seen.popup_open, keySeen = seen.key_held;
  seen.button_held = seen.button_held && on("button");
  seen.key_held = seen.key_held && on("key");
  seen.popup_open = seen.popup_open && on("popup");
  seen.ime_composing = seen.ime_composing && on("ime");
  const auto d = hc_::DecideBorrow(policy, seen);
  const char* verdict = d.verdict == hc_::BorrowVerdict::kGoNow    ? "go"
                        : d.verdict == hc_::BorrowVerdict::kBorrow ? "borrow"
                        : d.verdict == hc_::BorrowVerdict::kWait   ? "wait"
                                                                   : "refuse";
  std::string heldList, staleList;
  for (const auto k : held) heldList += std::format("{}{}", heldList.empty() ? "" : ",", k);
  if (g_pInputManager) {
    for (const auto k : g_pInputManager->getKeysFromAllKBs())
      if (!std::ranges::contains(held, k)) staleList += std::format("{}{}", staleList.empty() ? "" : ",", k);
  }
  return std::format(
      R"({{"verdict":"{}","reason":"{}","app":"{}","mode":"{}","idle_ms":{},"user_idle_ms":{},"popup_open":{},"key_held":{},"keys_held":[{}],"seat_keys_stale":[{}]}})",
      verdict, jsonEscape(d.reason), jsonEscape(appID), hc_::BorrowModeName(policy.mode), policy.idle_ms, seen.user_idle_ms,
      popupSeen ? "true" : "false", keySeen ? "true" : "false", heldList, staleList);
}

// How deskpilot paces the keys of a borrow: as fast as the app acknowledges them by default.
std::string timing() {
  return std::format(R"("hold_ms":{},"gap_ms":{},"ack_every":{})", g_cfg.holdMs ? std::max<int64_t>(0, g_cfg.holdMs->value()) : 0,
                     g_cfg.gapMs ? std::max<int64_t>(0, g_cfg.gapMs->value()) : 0,
                     g_cfg.ackEvery ? std::max<int64_t>(1, g_cfg.ackEvery->value()) : 1);
}

// How a caller should send text to the window: keys, paste (with its chord) or ime.
std::string methodJson(std::string_view args) {
  const auto addr = agent::parseAddress(args);
  const auto w = addr ? windowAtAddress(*addr) : nullptr;
  if (!w) return R"({"method":"keys","chord":"ctrl+v","reason":"no such window"})";
  const auto policy = hc_::PolicyFor(hc_::ParseBorrowRules(g_cfg.rules ? g_cfg.rules->value() : std::string{}), w->metadata().appID());
  return std::format(R"({{"method":"{}","chord":"{}"}})", hc_::TextMethodName(policy.method), jsonEscape(policy.paste_chord));
}

// Freezes the user's focused window if it is another window of the agent window's app.
std::string begin(std::string_view args) {
  g_stats.begins++;
  if (g_frozen) thaw(false);
  const auto addr = agent::parseAddress(args);
  const auto agentWindow = addr ? windowAtAddress(*addr) : nullptr;
  const auto user = Desktop::focusState()->window();
  if (!agentWindow || !user || user == agentWindow || clientOf(user) != clientOf(agentWindow))
    return std::format(R"({{"frozen":false,"reason":"the user's focused window is not in the agent window's app",{}}})", timing());
  if (g_cfg.freeze && !g_cfg.freeze->value())
    return std::format(R"({{"frozen":false,"reason":"focus_borrow_freeze is off",{}}})", timing());
  const auto t0 = Clock::now();
  auto fb = g_pHyprRenderer ? g_pHyprRenderer->makeSnapshotFB(user) : nullptr;
  const auto took = msSince(t0);
  if (!fb || !fb->getTexture()) {
    g_stats.snapshotsFailed++;
    return std::format(R"({{"frozen":false,"reason":"no snapshot",{}}})", timing());
  }
  push(g_stats.snapshotMs, took);
  g_frozen.emplace();
  g_frozen->window = user;
  g_frozen->monitor = user->m_monitor;
  g_frozen->fb = fb;
  g_frozen->since = Clock::now();
  g_frozen->snapshotMs = took;
  if (const auto surface = user->wlSurface() ? user->wlSurface()->resource() : nullptr) {
    g_frozen->commit = surface->m_events.commit.listen([] {
      if (!g_frozen) return;
      g_frozen->commitsFrozen++;
      if (g_frozen->refocused) g_frozen->commits++;
    });
  }
  armThawTimer(std::chrono::milliseconds(100));
  return std::format(R"({{"frozen":true,"window":"0x{:x}","snapshot_ms":{:.2f},{}}})", windowAddress(user), took, timing());
}

std::string refocused() {
  if (!g_frozen) return R"({"frozen":false})";
  g_frozen->refocused = true;
  g_frozen->refocusAt = Clock::now();
  g_frozen->commits = 0;
  armThawTimer(std::chrono::milliseconds(1));
  return R"({"frozen":true})";
}

std::string list(const std::deque<double>& d) {
  std::string out = "[";
  for (std::size_t i = 0; i < d.size(); ++i) out += std::format("{}{:.2f}", i ? "," : "", d[i]);
  return out + "]";
}

std::string statsJson() {
  std::string commits = "[";
  for (std::size_t i = 0; i < g_stats.commitsWhileFrozen.size(); ++i)
    commits += std::format("{}{}", i ? "," : "", g_stats.commitsWhileFrozen[i]);
  commits += "]";
  return std::format(
      R"({{"checks":{},"begins":{},"snapshots_failed":{},"thaws_by_commit":{},"thaws_by_cap":{},"aborted":{},"frozen_now":{},)"
      R"("snapshot_ms":{},"frozen_ms":{},"thaw_after_refocus_ms":{},"commits_while_frozen":{}}})",
      g_stats.checks, g_stats.begins, g_stats.snapshotsFailed, g_stats.thawsByCommit, g_stats.thawsByCap, g_stats.aborted,
      g_frozen ? "true" : "false", list(g_stats.snapshotMs), list(g_stats.frozenMs), list(g_stats.thawAfterRefocusMs),
      commits);
}

std::string onCommand(std::string_view arg) {
  while (!arg.empty() && arg.front() == ' ') arg.remove_prefix(1);
  const auto sp = arg.find(' ');
  const auto verb = arg.substr(0, sp);
  const auto rest = sp == std::string_view::npos ? std::string_view{} : arg.substr(sp + 1);
  if (verb == "check") return checkJson(rest);
  if (verb == "begin") return begin(rest);
  if (verb == "method") return methodJson(rest);
  if (verb == "refocused") return refocused();
  if (verb == "end") {
    thaw(false);
    return R"({"ok":true})";
  }
  if (verb == "stats") return statsJson();
  if (verb == "reset-stats") {
    g_stats = {};
    return R"({"ok":true})";
  }
  return "usage: tapestry-focus-borrow check ADDR WAITED_MS | begin ADDR | method ADDR | refocused | end | stats | reset-stats";
}

void userInput() { g_lastUserInput = Clock::now(); }

}  // namespace

bool focusBorrowRenderWindow(Render::CRenderContext& ctx, const PHLWINDOW& w, const PHLMONITOR& mon,
                             Render::eRenderPassMode mode, const Time::steady_tp& now) {
  if (!g_frozen || !w || g_frozen->window.lock() != w) return false;
  if (ctx.m_renderingSnapshot) return false;
  if (mon != g_frozen->monitor.lock()) return false;
  // The app keeps drawing; it just isn't shown. Its frame callbacks come from here, as renderWindow
  // would send them, so its focus repaint isn't held back.
  if (const auto surface = w->wlSurface() ? w->wlSurface()->resource() : nullptr) {
    surface->breadthfirst(
        [&](SP<CWLSurfaceResource> s, const Vector2D&, void*) {
          if (s && s->good()) s->frame(now);
        },
        nullptr);
  }
  if (mode == Render::RENDER_PASS_POPUP) return true;  // the snapshot has the popups (none: a popup defers)
  CTexPassElement::SRenderData td;
  td.tex = g_frozen->fb->getTexture();
  td.box = {0, 0, mon->m_transformedSize.x, mon->m_transformedSize.y};
  td.damage = CRegion{0, 0, mon->m_transformedSize.x, mon->m_transformedSize.y};
  td.a = 1.0f;
  hc::addPass(ctx, makeUnique<CTexPassElement>(std::move(td)));
  return true;
}

void installFocusBorrow(HANDLE handle) {
  // hl.config({ plugin = { tapestry = { focus_borrow = "...", ... } } })
  g_cfg.rules = makeShared<CStringValue>(
      "plugin:tapestry:focus_borrow",
      "Agent keys into the app the user is in: app=borrow|wait-until-user-leaves-app|refuse [idle:MS] [wait:MS]; ...",
      "");
  g_cfg.freeze = makeShared<CIntValue>("plugin:tapestry:focus_borrow_freeze",
                                       "Draw the user's window from a snapshot while focus is borrowed", 1);
  g_cfg.thawCommits = makeShared<CIntValue>("plugin:tapestry:focus_borrow_thaw_commits",
                                            "Commits the user's window makes after a borrow before its snapshot goes", 2);
  g_cfg.thawSettleMs = makeShared<CIntValue>("plugin:tapestry:focus_borrow_thaw_settle_ms",
                                             "Least time the snapshot stays after a borrow", 32);
  g_cfg.thawMaxMs = makeShared<CIntValue>("plugin:tapestry:focus_borrow_thaw_max_ms",
                                          "Most time the snapshot stays after a borrow", 400);
  g_cfg.holdMs = makeShared<CIntValue>("plugin:tapestry:focus_borrow_hold_ms",
                                       "How long each key of a borrowed burst is held", 0);
  g_cfg.gapMs = makeShared<CIntValue>("plugin:tapestry:focus_borrow_gap_ms",
                                      "The gap between keystrokes of a borrowed burst", 0);
  g_cfg.ackEvery = makeShared<CIntValue>("plugin:tapestry:focus_borrow_ack_every",
                                         "A borrowed burst waits for the app's ack every this many key events", 32);
  HyprlandAPI::addConfigValueV2(handle, g_cfg.ackEvery);
  HyprlandAPI::addConfigValueV2(handle, g_cfg.holdMs);
  HyprlandAPI::addConfigValueV2(handle, g_cfg.gapMs);
  g_cfg.defer = makeShared<CStringValue>(
      "plugin:tapestry:focus_borrow_defer",
      "Which states defer a borrow: any of button,key,popup,ime", "button,key,popup,ime");
  HyprlandAPI::addConfigValueV2(handle, g_cfg.defer);
  HyprlandAPI::addConfigValueV2(handle, g_cfg.rules);
  HyprlandAPI::addConfigValueV2(handle, g_cfg.freeze);
  HyprlandAPI::addConfigValueV2(handle, g_cfg.thawCommits);
  HyprlandAPI::addConfigValueV2(handle, g_cfg.thawSettleMs);
  HyprlandAPI::addConfigValueV2(handle, g_cfg.thawMaxMs);

  auto& input = Event::bus()->m_events.input;
  g_listeners.push_back(input.mouse.move.listen([](Vector2D, Event::SCallbackInfo&) { userInput(); }));
  g_listeners.push_back(input.mouse.axis.listen([](IPointer::SAxisEvent, Event::SCallbackInfo&) { userInput(); }));
  g_listeners.push_back(input.mouse.button.listen([](IPointer::SButtonEvent e, Event::SCallbackInfo&) {
    userInput();
    g_buttonsHeld = std::max(0, g_buttonsHeld + (e.state == WL_POINTER_BUTTON_STATE_PRESSED ? 1 : -1));
  }));
  g_listeners.push_back(input.keyboard.key.listen([](IKeyboard::SKeyEvent, Event::SCallbackInfo&) { userInput(); }));

  g_command = HyprlandAPI::registerHyprCtlCommand(
      handle, IPC::Socket1::SCommand{
                  "tapestry-focus-borrow",
                  IPC::Socket1::COMMAND_MATCH_PREFIX,
                  [](const IPC::Socket1::SRequest& req) -> IPC::Socket1::SResponse {
                    std::string_view arg = req.command;
                    if (arg.starts_with("tapestry-focus-borrow")) arg.remove_prefix(21);
                    return onCommand(arg);
                  },
              });
}

void removeFocusBorrow(HANDLE handle) {
  if (g_command) HyprlandAPI::unregisterHyprCtlCommand(handle, g_command);
  g_command.reset();
  g_listeners.clear();
  if (g_frozen) thaw(false);
  if (g_thawTimer && g_pEventLoopManager) {
    g_thawTimer->cancel();
    g_pEventLoopManager->removeTimer(g_thawTimer);
  }
  g_thawTimer.reset();
}

#else

void installFocusBorrow(HANDLE) {}
void removeFocusBorrow(HANDLE) {}

#endif

}  // namespace omarchy::canvas
