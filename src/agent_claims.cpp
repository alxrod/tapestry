// SPDX-License-Identifier: MIT
// Claimed windows and the agent ring (agent_claims.hpp).
//
// The ring is the window's own border: a claim gives the window its agent's ring and name as its
// outline (window_outline.cpp sets the ring as its active and inactive border colour, and puts the
// name on a tab above it; agent::ClaimStore gives each agent its colour), so Hyprland draws and
// damages it like any border, in working mode and on every monitor. The claim also keeps the
// window from taking focus when the agent's app activates it, and keeps it drawing frames while
// it is hidden (an agent works in windows the user isn't looking at). All four go in tapestry's own override slot, PRIORITY_LAYOUT, which Hyprland
// 0.56 and 0.57 don't use: window rule rechecks reset only PRIORITY_WINDOW_RULE, and `set_prop` users
// (hypruse, the user) own PRIORITY_SET_PROP, so neither clears it and releasing a claim leaves
// theirs alone. No window tag is involved.
//
// PRIORITY_LAYOUT is the lowest slot, so a window rule or a set_prop value on the same property
// wins over a claim: on such a window the ring may not show, and focus on activate may not be
// held off.
//
// Hyprland's render-unfocused list is protected: a released window stays in it (drawing at its
// unfocused frame rate) until some window in the list closes and the timer prunes it. Harmless.
//
// claim-pid only records the mark here; the placement code (MapSession::onWindowOpenEarly) takes it
// through agentOpenDecision when the process opens its next window.

#include "agent_claims.hpp"

#include "hypr_compat.hpp"
#include "json_escape.hpp"
#include "session.hpp"
#include "tour_events.hpp"
#include "window_outline.hpp"

#include <hyprland/src/config/ConfigValue.hpp>
#include <hyprland/src/config/shared/actions/ConfigActions.hpp>
#include <hyprland/src/config/values/types/IntValue.hpp>
#include <hyprland/src/config/shared/complex/ComplexDataTypes.hpp>
#include <hyprland/src/desktop/rule/windowRule/WindowRuleApplicator.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/desktop/state/WindowState.hpp>
#include <hyprland/src/desktop/view/Popup.hpp>
#include <hyprland/src/desktop/view/WLSurface.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/desktop/view/window/WindowPresentation.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/protocols/core/Compositor.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopTimer.hpp>
#include <hyprland/src/render/Renderer.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <format>
#include <vector>

namespace omarchy::canvas {

agent::Address windowAddress(const PHLWINDOW& w) {
  return static_cast<agent::Address>(reinterpret_cast<uintptr_t>(w.get()));
}

PHLWINDOW windowAtAddress(agent::Address addr) {
  if (!addr || !Desktop::windowState()) return nullptr;
  for (const auto& w : Desktop::windowState()->windows()) {
    if (w && windowAddress(w) == addr) return w;
  }
  return nullptr;
}

namespace {

using Desktop::Types::PRIORITY_LAYOUT;

struct AgentClaims {
  agent::ClaimStore store;
  SP<Config::Values::CIntValue> idleSeconds;  // plugin:tapestry:agent_claim_idle_s
  SP<CEventLoopTimer> expiryTimer;
  SP<CEventLoopTimer> frameTimer;  // frame callbacks for hidden claimed windows (sendHiddenFrames)
  SP<CEventLoopTimer> refocusTimer;  // `refocus`: gives the focus back after kRefocusGap
  PHLWINDOWREF refocusWindow;
  uint64_t focusChanges = 0;   // window.active events so far
  uint64_t refocusFrom = 0;    // focusChanges just after `refocus` took the focus away
  std::vector<CHyprSignalListener> listeners;
};

AgentClaims g_agent;

// A window an agent can claim: one that is mapped.
PHLWINDOW findWindow(agent::Address addr) {
  const auto w = windowAtAddress(addr);
  return w && hc::mapped(w) ? w : nullptr;
}

// The Map draws claimed windows' cards and the agent's cursor itself (render_chrome.cpp).
void damageMap(const PHLWINDOW& w) {
  if (!g_session.anyMapOpen()) return;
  if (const auto mon = g_session.mapMonitorForWindow(w)) g_session.damageMapViewport(mon);
}

void wake(const PHLWINDOW& w);

void ring(const PHLWINDOW& w) {
  if (!w || !w->m_ruleApplicator) return;
  auto& rules = *w->m_ruleApplicator;
  rules.focusOnActivate().set(false, PRIORITY_LAYOUT);
  rules.renderUnfocused().set(true, PRIORITY_LAYOUT);
  applyWindowOutline(w);  // the agent ring
  // A rule or set_prop can't enroll a hidden window in the unfocused-render timer; this does.
  if (g_pHyprRenderer) g_pHyprRenderer->addWindowToRenderUnfocused(w);
  // Awake from the claim on, not from the next frame: a claim that lapsed put it back to sleep,
  // and on a still screen the next frame may be a while.
  wake(w);
  hc::refreshDecorationValues(w);
  damageMap(w);
}

// Only tapestry's slot: hypruse's and the user's set_prop values stay.
void unsetOverrides(const PHLWINDOW& w) {
  if (!w || !w->m_ruleApplicator) return;
  auto& rules = *w->m_ruleApplicator;
  rules.focusOnActivate().unset(PRIORITY_LAYOUT);
  rules.renderUnfocused().unset(PRIORITY_LAYOUT);
  applyWindowOutline(w);  // the claim is gone: no ring
}

// Hyprland suspends a window it hides (CWindow::setHidden calls CWindow::setSuspended), and
// GTK4 stops a suspended toplevel's frame clock: a portal's chooser hidden as it opens (an agent
// dialog of a Map-only window) never draws at all. Its screenshot is blank, its Map card empty, and
// deskpilot's hit test refuses points past its first buffer. A claimed window is the agent's to
// see and drive, so while it is hidden on a tapestry, whatever hid it, it stays awake (and gets
// frame callbacks, sendHiddenFrames). CWindow::setSuspended does nothing when the state is already
// right, so this is cheap to repeat.
bool hiddenOnTapestry(const PHLWINDOW& w) {
  return w && hc::mapped(w) && w->isHidden() && g_session.onTapestry(w);
}

void wake(const PHLWINDOW& w) {
  if (hiddenOnTapestry(w)) w->setSuspended(false);
}

// Awake isn't enough: a hidden window gets no frame callbacks. Hyprland's unfocused-render timer
// (set up in IHyprRenderer's constructor; ring() enrolls a claimed window in it) only releases its queued state
// and sends presentation feedback, never frame(), and the Map draws a hidden card without them.
// GTK waits for one before it commits its configured size or redraws, so the chooser stays at its
// first buffer (deskpilot refuses clicks past it) and a hidden window's screenshot stays stale. So
// each claimed window hidden on a tapestry gets frame callbacks, its subsurfaces and popups too, at
// misc:render_unfocused_fps.
void sendFrames(const SP<CWLSurfaceResource>& root, const Time::steady_tp& now) {
  if (!root) return;
  root->breadthfirst(
      [&](SP<CWLSurfaceResource> surf, const Vector2D&, void*) {
        if (surf && surf->good()) surf->frame(now);
      },
      nullptr);
}

void sendHiddenFrames() {
  if (g_agent.store.claims().empty() || !Desktop::windowState()) return;
  const auto now = Time::steadyNow();
  for (const auto& w : Desktop::windowState()->windows()) {
    if (!hiddenOnTapestry(w) || !agentClaimOn(w) || !w->wlSurface()) continue;
    sendFrames(w->wlSurface()->resource(), now);
    if (const auto popups = hc::popupHead(w)) {
      popups->breadthfirst(
          [&](SP<Desktop::View::CPopup> popup, void*) {
            if (popup && hc::mapped(popup) && popup->wlSurface()) sendFrames(popup->wlSurface()->resource(), now);
          },
          nullptr);
    }
  }
}

// Ticking only while there are claims.
void scheduleFrames() {
  if (!g_pEventLoopManager) return;
  if (g_agent.store.claims().empty()) {
    if (g_agent.frameTimer) g_agent.frameTimer->updateTimeout(std::nullopt);
    return;
  }
  static auto PFPS = CConfigValue<Config::INTEGER>("misc:render_unfocused_fps");
  const auto every = std::chrono::milliseconds(1000 / std::max<int64_t>(1, *PFPS));
  if (!g_agent.frameTimer) {
    g_agent.frameTimer = makeShared<CEventLoopTimer>(
        every,
        [](SP<CEventLoopTimer>, void*) {
          sendHiddenFrames();
          scheduleFrames();
        },
        nullptr);
    g_pEventLoopManager->addTimer(g_agent.frameTimer);
  } else if (!g_agent.frameTimer->armed()) {
    g_agent.frameTimer->updateTimeout(every);
  }
}

// The claim ended: a window still hidden goes idle again, as Hyprland left it.
void sleepIfHidden(const PHLWINDOW& w) {
  if (w && hc::mapped(w) && w->isHidden()) w->setSuspended(true);
}

// A claim on `w` was dropped: tapestry's slot always goes, and a mapped window draws without it.
void unring(const PHLWINDOW& w) {
  if (!w || !w->m_ruleApplicator) return;
  unsetOverrides(w);
  sleepIfHidden(w);
  if (!hc::mapped(w)) return;
  hc::refreshDecorationValues(w);
  damageMap(w);
}

// `claim`: the claim, and the ring (again on a repeat claim too: puts back anything that cleared it).
// `acted`: when the action behind it was, when that wasn't now (agent::ClaimStore::claim).
void claimWindow(const PHLWINDOW& w, std::string_view agent, double now,
                 std::optional<double> acted = std::nullopt, std::optional<agent::Address> origin = std::nullopt) {
  g_agent.store.claim(windowAddress(w), agent, now, acted, origin);
  ring(w);
}

// `refocus`: how long the window goes without focus before it gets it back. Hyprland only edits an
// xdg toplevel's pending state when focus moves and sends one configure later in the same loop
// turn, so taking focus away and giving it back at once reaches the app as one configure that
// still says activated, and nothing changes for it. On an Omarchy VM, focus moved to another window
// and back by separate hyprctl calls fixed Chrome's active window in 40 of 40 trials, and an
// unfocus with the refocus 50 ms later in 20 of 20.
constexpr auto kRefocusGap = std::chrono::milliseconds(50);

// Whether Hyprland would refuse `w` focus: a no-focus rule, or a modal dialog open on it under
// general:modal_parent_blocking (CFocusState::fullWindowFocus's own tests).
bool refusesFocus(const PHLWINDOW& w) {
  static auto PMODALPARENTBLOCKING = CConfigValue<Config::INTEGER>("general:modal_parent_blocking");
  if (*PMODALPARENTBLOCKING && hc::waylandModalParent(w)) return true;
  return w->m_ruleApplicator && w->m_ruleApplicator->noFocus().valueOrDefault();
}

// `refocus`, once kRefocusGap has passed: the window gets the focus back, unless it closed, the
// focus moved meanwhile (anything focused, or focus cleared again), or the user left it on purpose
// with nothing focused: a Map opened on its monitor (opening one clears the focus) or a switch to
// another workspace (an empty one leaves nothing focused, with no focus event to see). A focus
// dispatch's reason, as the user asked for it.
void finishRefocus() {
  const auto w = g_agent.refocusWindow.lock();
  g_agent.refocusWindow.reset();
  if (!w || !hc::mapped(w) || !Desktop::focusState() || Desktop::focusState()->window()) return;
  if (g_agent.focusChanges != g_agent.refocusFrom) return;
  if (!w->m_workspace || !w->m_workspace->isVisibleNotCovered()) return;
  if (g_session.isMapOpenOn(w->m_monitor.lock())) return;
  Desktop::focusState()->fullWindowFocus(w, Desktop::FOCUS_REASON_DISPATCH_FOCUSWINDOW);
}

// `refocus ADDR`: only the focused window, so it never moves the user's focus anywhere new. Its
// reply comes at once; the focus comes back kRefocusGap later (Hyprland's activewindow event says
// when).
std::string refocus(agent::Address addr) {
  const auto w = findWindow(addr);
  if (!w) return "no such window";
  if (!Desktop::focusState() || Desktop::focusState()->window() != w) return "not focused";
  if (refusesFocus(w) || !g_pEventLoopManager) return "can't refocus";
  Desktop::focusState()->fullWindowFocus(nullptr, Desktop::FOCUS_REASON_DESKTOP_STATE_CHANGE);
  // Hyprland keeps the focus where it is under a lock screen or an exclusive layer surface.
  if (Desktop::focusState()->window() == w) return "can't refocus";
  g_agent.refocusWindow = w;
  g_agent.refocusFrom = g_agent.focusChanges;
  if (!g_agent.refocusTimer) {
    g_agent.refocusTimer = makeShared<CEventLoopTimer>(
        kRefocusGap, [](SP<CEventLoopTimer>, void*) { finishRefocus(); }, nullptr);
    g_pEventLoopManager->addTimer(g_agent.refocusTimer);
  } else {
    g_agent.refocusTimer->updateTimeout(kRefocusGap);
  }
  return "ok";
}

// The idle limit as configured now (a config reload may have changed it).
void syncIdleLimit() {
  if (g_agent.idleSeconds) g_agent.store.setIdleMs(static_cast<double>(g_agent.idleSeconds->value()) * 1000.0);
}

void expireClaims(double now) {
  syncIdleLimit();
  for (const auto addr : g_agent.store.expire(now)) unring(windowAtAddress(addr));
}

void scheduleExpiry();

void expireNow() {
  expireClaims(g_session.nowMs());
  scheduleExpiry();
}

// One timer, set for the next claim to run out of idle time. Every change to the claims comes
// through here, so it also starts or stops the frame timer.
void scheduleExpiry() {
  scheduleFrames();
  if (!g_pEventLoopManager) return;
  syncIdleLimit();
  const auto next = g_agent.store.nextExpiry();
  if (!next) {
    if (g_agent.expiryTimer) g_agent.expiryTimer->updateTimeout(std::nullopt);
    return;
  }
  // A few ms late, so the claim has certainly run out when the timer fires.
  const auto wait = std::chrono::milliseconds(
      static_cast<int64_t>(std::max(0.0, *next - g_session.nowMs())) + 5);
  if (!g_agent.expiryTimer) {
    g_agent.expiryTimer =
        makeShared<CEventLoopTimer>(wait, [](SP<CEventLoopTimer>, void*) { expireNow(); }, nullptr);
    g_pEventLoopManager->addTimer(g_agent.expiryTimer);
  } else {
    g_agent.expiryTimer->updateTimeout(wait);
  }
}

}  // namespace

std::string agentCommand(std::string_view args) {
  if constexpr (!kAgentSupported) return std::string(kAgentUnsupported);
  const auto cmd = agent::parseCommand(args);
  if (!cmd) return std::string(agent::kUsage);
  const double now = g_session.nowMs();
  // Claims that ran out while the timer waited end before this command counts.
  expireClaims(now);

  std::string reply = "ok";
  switch (cmd->verb) {
    case agent::Verb::kClaimPid:
      g_agent.store.claimPid(cmd->pid, cmd->agent, now, cmd->workspace, cmd->force, cmd->origin);
      break;
    case agent::Verb::kUserPid:
      g_agent.store.userPid(cmd->pid, now);
      break;
    case agent::Verb::kRefocus:
      // A link handler's: the user's window loses Hyprland focus and gets it back, so its app takes
      // it as its active window again (an agent's borrowed keys left another window of the app
      // active in the app's own eyes, while Hyprland's focus never moved).
      reply = refocus(cmd->address);
      break;
    case agent::Verb::kClaim:
      if (const auto w = findWindow(cmd->address)) {
        claimWindow(w, cmd->agent, now, std::nullopt, cmd->origin);
      } else {
        reply = "no such window";
      }
      break;
    case agent::Verb::kMark:
      if (const auto w = findWindow(cmd->address)) {
        std::optional<agent::Address> had_origin;
        if (const auto* before = g_agent.store.find(cmd->address)) had_origin = before->origin;
        if (g_agent.store.mark(cmd->address, cmd->agent, cmd->point, now, cmd->origin) ||
            g_agent.store.find(cmd->address)->origin != had_origin) {
          ring(w);  // claimed now, or its tab's go-to button came or went
        } else {
          damageMap(w);  // the Map's cursor moved
        }
      } else {
        reply = "no such window";
      }
      break;
    case agent::Verb::kCards:
      reply = g_session.agentCardsJson(static_cast<WorkspaceId>(*cmd->workspace));
      break;
    case agent::Verb::kPlace:
      if (const auto w = findWindow(cmd->address)) {
        reply = g_session.agentPlaceCard(w, cmd->point->x, cmd->point->y);
      } else {
        reply = "no such window";
      }
      break;
    case agent::Verb::kPresent:
      if (const auto w = findWindow(cmd->address)) {
        PHLWINDOW beside;
        if (cmd->beside && !(beside = findWindow(*cmd->beside))) {
          reply = "no such window to go beside";
          break;
        }
        reply = g_session.agentPresent(w, beside, cmd->focus);
      } else {
        reply = "no such window";
      }
      break;
    case agent::Verb::kStow:
      if (const auto w = findWindow(cmd->address)) {
        reply = g_session.agentStow(w);
      } else {
        reply = "no such window";
      }
      break;
    // The group verbs name their workspace and items themselves (agent_cards.cpp).
    case agent::Verb::kGroupCreate:
      reply = g_session.agentGroupCreate(static_cast<WorkspaceId>(*cmd->workspace), cmd->items, cmd->title);
      break;
    case agent::Verb::kGroupMove:
      reply = g_session.agentGroupMove(static_cast<WorkspaceId>(*cmd->workspace), cmd->group, cmd->items);
      break;
    case agent::Verb::kGroupRename:
      reply = g_session.agentGroupRename(static_cast<WorkspaceId>(*cmd->workspace), cmd->group, cmd->title);
      break;
    case agent::Verb::kGroupClose:
      reply = g_session.agentGroupClose(static_cast<WorkspaceId>(*cmd->workspace), cmd->group);
      break;
    case agent::Verb::kPlaceGroup:
      reply = g_session.agentPlaceGroup(static_cast<WorkspaceId>(*cmd->workspace), cmd->group, cmd->point->x,
                                        cmd->point->y);
      break;
    case agent::Verb::kRelease: {
      const auto w = windowAtAddress(cmd->address);
      if (g_agent.store.release(cmd->address)) unring(w);
      if (!w) reply = "no such window";
      break;
    }
  }
  scheduleExpiry();
  return reply;
}

std::string agentClaimsJson() {
  const double now = g_session.nowMs();
  std::string out = "[";
  for (const auto& [addr, c] : g_agent.store.claims()) {
    if (out.size() > 1) out += ',';
    out += std::format("{{\"address\":\"0x{:x}\",\"agent\":\"{}\",\"colour\":\"#{:06X}\",\"age_s\":{:.1f},"
                       "\"idle_s\":{:.1f},\"expires_in_s\":{:.1f},\"from\":{}}}",
                       addr, jsonEscape(c.agent), agent::colourOf(c).ring >> 8, (now - c.claimed_ms) / 1000.0,
                       (now - c.last_action_ms) / 1000.0,
                       std::max(0.0, c.last_action_ms + g_agent.store.idleMs() - now) / 1000.0,
                       c.origin ? std::format("\"0x{:x}\"", *c.origin) : std::string("null"));
  }
  return out + "]";
}

const agent::ClaimStore& agentClaims() { return g_agent.store; }

void claimOpeningWindow(const PHLWINDOW& w, std::string_view agent, double acted_ms,
                        std::optional<agent::Address> origin) {
  if (!w || !hc::mapped(w)) return;
  const double now = g_session.nowMs();
  expireClaims(now);
  claimWindow(w, agent, now, acted_ms, origin);
  g_agent.store.markOpened(windowAddress(w), now);
  scheduleExpiry();
}

void guardAgentWindowFocus(const PHLWINDOW& w) {
  if (w) g_agent.store.markOpened(windowAddress(w), g_session.nowMs());
}

agent::OpenDecision agentOpenDecision(agent::Address self, int pid, agent::Address parent,
                                      agent::Address focused, std::optional<int> focused_pid) {
  if (g_agent.store.claims().empty() && g_agent.store.pidMarks().empty() && g_agent.store.userMarks().empty())
    return {};
  std::vector<agent::ClaimedWindow> claimed;
  for (const auto& [addr, c] : g_agent.store.claims()) {
    if (const auto w = windowAtAddress(addr)) claimed.push_back({addr, static_cast<int>(hc::pid(w))});
  }
  // A window of this process no agent has claimed, now or before: the user works in this app
  // too. A Map-only window is still mapped, so the user's own hidden ones count.
  bool user_window = false;
  if (pid > 0 && Desktop::windowState()) {
    for (const auto& w : Desktop::windowState()->windows()) {
      if (!w || !hc::mapped(w) || hc::overrideRedirect(w) || static_cast<int>(hc::pid(w)) != pid) continue;
      const auto addr = windowAddress(w);
      if (addr == self || g_agent.store.find(addr) || g_agent.store.formerlyClaimed(addr)) continue;
      user_window = true;
      break;
    }
  }
  return agent::decideOpen(g_agent.store, pid, parent, claimed, focused, focused_pid, g_session.nowMs(),
                           user_window);
}

void agentWindowFocusedByUser(const PHLWINDOW& w) {
  if (w) g_agent.store.userFocused(windowAddress(w));
}

const agent::Claim* agentClaimOn(const PHLWINDOW& w) {
  return w ? g_agent.store.find(windowAddress(w)) : nullptr;
}

PHLWINDOW agentGotoWindow(const PHLWINDOW& w) {
  const auto* claim = agentClaimOn(w);
  if (!claim || !claim->origin) return nullptr;
  const auto origin = windowAtAddress(*claim->origin);
  if (!origin || origin == w || !hc::mapped(origin) || !origin->m_workspace) return nullptr;
  return origin;
}

bool agentGoto(const PHLWINDOW& w) {
  const auto origin = agentGotoWindow(w);
  if (!origin) return false;
  LOG(Hyprutils::CLI::LOG_DEBUG, "tapestry: going from an agent's window to the window it works from");
  // In the open Map that has it: the camera glides to its card and leaves the Map with it alone.
  if (g_session.bringWindow(origin, tour::Leave::kAgentGoto)) return true;
  // Anywhere else: Hyprland's own focus (hl.dsp.focus), which goes to its workspace first. A Map
  // open where the click was is left first, so the screen it comes back to isn't the Map.
  if (const auto mon = Desktop::focusState() ? Desktop::focusState()->monitor() : nullptr;
      mon && g_session.isMapOpenOn(mon))
    g_session.closeMap(mon);
  (void)::Config::Actions::focus(origin);
  return true;
}

void keepClaimedAwake(const PHLWINDOW& w) {
  if (agentClaimOn(w)) wake(w);
}

void keepClaimedWindowsAwake() {
  if (g_agent.store.claims().empty() || !Desktop::windowState()) return;
  for (const auto& w : Desktop::windowState()->windows()) {
    if (w && w->isHidden() && agentClaimOn(w)) wake(w);
  }
}

void installAgentClaims(HANDLE handle) {
  g_agent.store = {};
  // Registered on every Hyprland, so a config that sets it loads without an error where agents
  // aren't supported.
  g_agent.idleSeconds = makeShared<Config::Values::CIntValue>(
      "plugin:tapestry:agent_claim_idle_s",
      "Seconds an agent's claim on a window lasts without an action before it is released",
      static_cast<Config::INTEGER>(agent::kClaimIdleMs / 1000.0), Config::Values::SIntValueOptions{.min = 1});
  HyprlandAPI::addConfigValueV2(handle, g_agent.idleSeconds);
  if constexpr (!kAgentSupported) return;
  // A closed window's claim ends with it, so a new window at the same address starts unclaimed (and
  // not a formerly claimed one), and an X11 window mapped again later comes back without the ring.
  g_agent.listeners.push_back(Event::bus()->m_events.window.close.listen([](PHLWINDOW w) {
    if (!w) return;
    // An agent's own window closing: its claims' tabs lose the go-to button.
    for (const auto addr : g_agent.store.forgetOrigin(windowAddress(w))) ring(windowAtAddress(addr));
    if (!g_agent.store.windowClosed(windowAddress(w))) return;
    unsetOverrides(w);  // it is going away: nothing to draw again
    sleepIfHidden(w);
    scheduleExpiry();
  }));
  // Every focus change, so a pending `refocus` knows the focus moved after it (finishRefocus).
  g_agent.listeners.push_back(Event::bus()->m_events.window.active.listen(
      [](PHLWINDOW, Desktop::eFocusReason) { ++g_agent.focusChanges; }));
}

void removeAgentClaims() {
  g_agent.listeners.clear();
  if (g_agent.expiryTimer && g_pEventLoopManager) g_pEventLoopManager->removeTimer(g_agent.expiryTimer);
  g_agent.expiryTimer.reset();
  if (g_agent.frameTimer && g_pEventLoopManager) g_pEventLoopManager->removeTimer(g_agent.frameTimer);
  g_agent.frameTimer.reset();
  if (g_agent.refocusTimer && g_pEventLoopManager) g_pEventLoopManager->removeTimer(g_agent.refocusTimer);
  g_agent.refocusTimer.reset();
  g_agent.refocusWindow.reset();
  for (const auto addr : g_agent.store.releaseAll()) unring(windowAtAddress(addr));
  g_agent.idleSeconds.reset();
}

}  // namespace omarchy::canvas
