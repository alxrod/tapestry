// SPDX-License-Identifier: MIT
// Windows a coding agent has claimed (agent.hpp), and the agent ring Hyprland draws around them
// (plan R25). `hyprctl tapestry-agent ...` (dispatch.cpp) calls agentCommand.
#pragma once

#include "agent.hpp"

#include <hyprland/src/plugins/PluginAPI.hpp>

#include <string>
#include <string_view>

namespace omarchy::canvas {

// The arguments after `tapestry-agent`; the one-line reply: `ok`, `no such window`, or the usage.
std::string agentCommand(std::string_view args);

// The claims, for `hyprctl tapestry-status`: a JSON array of {address, agent, age_s, idle_s}.
std::string agentClaimsJson();

// The claim store, for the Map's cursor and placement (read-only).
const agent::ClaimStore& agentClaims();

void installAgentClaims();
// Ends every claim, so a plugin reload never leaves agent-coloured borders.
void removeAgentClaims();

}  // namespace omarchy::canvas
