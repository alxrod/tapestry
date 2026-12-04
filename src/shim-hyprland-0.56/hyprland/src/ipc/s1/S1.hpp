// SPDX-License-Identifier: MIT
#pragma once
// Hyprland 0.56: hyprctl commands are SHyprCtlCommand{name, exact, fn(format, request)}.
#include <hyprland/src/SharedDefs.hpp>
#include <functional>
#include <string>
namespace IPC::Socket1 {
  enum eCommandMatch : uint8_t { COMMAND_MATCH_EXACT = 0, COMMAND_MATCH_PREFIX };
  struct SRequest { std::string command; };
  using SResponse = std::string;
  struct SCommand {
    std::string                               name;
    eCommandMatch                             match = COMMAND_MATCH_EXACT;
    std::function<SResponse(const SRequest&)> handler;
    operator SHyprCtlCommand() const {
      return SHyprCtlCommand{name, match == COMMAND_MATCH_EXACT,
                             [h = handler](eHyprCtlOutputFormat, std::string req) { return h(SRequest{std::move(req)}); }};
    }
  };
}
