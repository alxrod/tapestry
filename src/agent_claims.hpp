// SPDX-License-Identifier: MIT
// Windows a coding agent has claimed (agent.hpp), and the agent ring Hyprland draws around them.
// `hyprctl tapestry-agent ...` (dispatch.cpp) calls agentCommand.
#pragma once

#ifndef OMARCHY_CANVAS_HYPRLAND_MINOR
#error "CMake sets OMARCHY_CANVAS_HYPRLAND_MINOR"
#endif

#include "agent.hpp"

#include <hyprland/src/desktop/DesktopTypes.hpp>
#include <hyprland/src/plugins/PluginAPI.hpp>

#include <optional>
#include <string>
#include <string_view>

namespace omarchy::canvas {

// Agent computer use needs Hyprland 0.57 (Omarchy 4.6): deskpilot's Hyprland plugin, which carries
// an agent's clicks and keys, doesn't build against 0.56. Built for 0.56, the plugin takes no
// claims and places no agent's window: agentCommand answers kAgentUnsupported to every request,
// installAgentClaims installs nothing, and MapSession's open decisions never run. Everything else
// built on claims (the ring, the Map's cards and cursor, agent dialogs, keeping hidden windows
// awake) is inert, as no claim can exist. `tapestry agent` refuses the same way before it gets here.
inline constexpr bool kAgentSupported = OMARCHY_CANVAS_HYPRLAND_MINOR >= 57;
inline constexpr std::string_view kAgentUnsupported =
    "agent computer use needs Omarchy 4.6 or newer (Hyprland 0.57); run `omarchy update`";

// A window's address as hyprctl prints it, which claims are keyed by (0 for none).
agent::Address windowAddress(const PHLWINDOW& w);
// The window object at `addr`, mapped or not (none for 0).
PHLWINDOW windowAtAddress(agent::Address addr);

// The arguments after `tapestry-agent`; the one-line reply: `ok`, `no such window`, the usage, or
// kAgentUnsupported.
std::string agentCommand(std::string_view args);

// The claims, for `hyprctl tapestry-status`: a JSON array of {address, agent, colour (its ring,
// #RRGGBB), age_s, idle_s, expires_in_s (until the idle limit releases it), from (the window the
// agent works from, or null)}.
std::string agentClaimsJson();

// The claim store, for the Map's cursor and placement to query (read-only).
const agent::ClaimStore& agentClaims();

// A window opening now, from process `pid` with parent window `parent` (0: none), while the user's
// focused window is `focused` (0: none) of process `focused_pid`: whether it is the agent's and
// where it goes (agent::decideOpen, on the session clock). Takes that process's pid mark. `self`:
// the opening window, which doesn't count as the user's (a mapped window of `pid` nobody claimed
// means the user works in that app too, and the follow-by-process rule doesn't apply).
agent::OpenDecision agentOpenDecision(agent::Address self, int pid, agent::Address parent,
                                      agent::Address focused, std::optional<int> focused_pid);

// Claims a window an agent's app just opened (an agentOpenDecision match), as `claim` would, for
// `agent`, with its last action at `acted_ms` (the action it came from, so claiming it doesn't
// count as a new one), and marked as just opened (agent::refuseAgentFocus). Called on
// window.openEarly: the window is mapped and has its rule applicator, and nothing can activate it
// yet.
void claimOpeningWindow(const PHLWINDOW& w, std::string_view agent, double acted_ms,
                        std::optional<agent::Address> origin = std::nullopt);

// Claimed window `w` just came into the user's working set at the agent's asking (`present`): for a
// moment only the user's own choice may focus it, as for a window that just opened as the agent's
// (agent::refuseAgentFocus), so the pointer resting where it lands doesn't take the user's keyboard.
void guardAgentWindowFocus(const PHLWINDOW& w);

// The user focused `w` by their own choice (a keybind, a focus dispatch, the pointer), and it kept
// the focus: a formerly claimed window is the user's now (agent::ClaimStore::userFocused).
void agentWindowFocusedByUser(const PHLWINDOW& w);
// Where the go-to button on `w`'s name tab takes the user: the window the agent holding `w` works
// from (its claim's `from`), while it is open and isn't `w` itself; nullptr when there is none,
// and then the tab has no button.
PHLWINDOW agentGotoWindow(const PHLWINDOW& w);
// The button's click: to that window. In the open Map that has it the camera glides to its card
// and leaves the Map with it alone (MapSession::bringWindow); anywhere else Hyprland focuses it,
// on its workspace, after leaving a Map open on the screen it isn't on. False when there is none.
bool agentGoto(const PHLWINDOW& w);

// `w`'s claim, or nullptr when no agent holds it.
const agent::Claim* agentClaimOn(const PHLWINDOW& w);

// A claimed window hidden on a tapestry (Map-only, or an agent dialog hidden with its window) is
// kept awake, not suspended as Hyprland leaves a hidden window, so it goes on drawing for the agent
// (agent_claims.cpp). Call after hiding `w`; the second form checks every claimed window, once per
// frame, for the paths that hide windows on their own.
void keepClaimedAwake(const PHLWINDOW& w);
void keepClaimedWindowsAwake();

// Registers `plugin:tapestry:agent_claim_idle_s` (how long a claim lasts without an action); nothing
// else on a Hyprland without agent support (kAgentSupported).
void installAgentClaims(HANDLE handle);
// Ends every claim, so a plugin reload never leaves agent-coloured borders.
void removeAgentClaims();

}  // namespace omarchy::canvas
