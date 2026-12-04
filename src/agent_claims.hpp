// SPDX-License-Identifier: MIT
// Windows a coding agent has claimed (agent.hpp), and the agent ring Hyprland draws around them
// (plan R25). `hyprctl tapestry-agent ...` (dispatch.cpp) calls agentCommand.
#pragma once

#include "agent.hpp"

#include <hyprland/src/desktop/DesktopTypes.hpp>

#include <optional>
#include <string>
#include <string_view>

namespace omarchy::canvas {

// A window's address as hyprctl prints it, which claims are keyed by (0 for none).
agent::Address windowAddress(const PHLWINDOW& w);
// The window object at `addr`, mapped or not (none for 0).
PHLWINDOW windowAtAddress(agent::Address addr);

// The arguments after `tapestry-agent`; the one-line reply: `ok`, `no such window`, or the usage.
std::string agentCommand(std::string_view args);

// The claims, for `hyprctl tapestry-status`: a JSON array of {address, agent, age_s, idle_s}.
std::string agentClaimsJson();

// The claim store, for the Map's cursor and placement to query (read-only).
const agent::ClaimStore& agentClaims();

// A window opening now, from process `pid` with parent window `parent` (0: none), while the user's
// focused window is `focused` (0: none) of process `focused_pid`: whether it is the agent's and
// where it goes (agent::decideOpen, on the session clock). Takes that process's pid mark.
agent::OpenDecision agentOpenDecision(int pid, agent::Address parent, agent::Address focused,
                                      std::optional<int> focused_pid);

// Claims a window an agent's app just opened (an agentOpenDecision match), as `claim` would, for
// `agent`, with its last action at `acted_ms` (the action it came from, so claiming it doesn't
// count as a new one), and marked as just opened (agent::refuseAgentFocus). Called on
// window.openEarly: the window is mapped and has its rule applicator, and nothing can activate it
// yet.
void claimOpeningWindow(const PHLWINDOW& w, std::string_view agent, double acted_ms);

// `w`'s claim, or nullptr when no agent holds it.
const agent::Claim* agentClaimOn(const PHLWINDOW& w);

// A claimed window hidden on a tapestry (Map-only, or an agent dialog hidden with its window) is
// kept awake, not suspended as Hyprland leaves a hidden window, so it goes on drawing for the agent
// (agent_claims.cpp). Call after hiding `w`; the second form checks every claimed window, once per
// frame, for the paths that hide windows on their own.
void keepClaimedAwake(const PHLWINDOW& w);
void keepClaimedWindowsAwake();

void installAgentClaims();
// Ends every claim, so a plugin reload never leaves agent-coloured borders.
void removeAgentClaims();

}  // namespace omarchy::canvas
