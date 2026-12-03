// SPDX-License-Identifier: MIT
#pragma once
// The Map's state as events for the onboarding tour (shell/welcome): Hyprland's event socket
// carries them as `tapestry>>KIND,WS[,FIELD...]`, and `hyprctl tapestry-cards` answers with the
// Map cards' positions. Pure, so tests/plugin_core_tests.cc pins the format the tour parses
// (shell/welcome/tour.js).
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <vector>

namespace omarchy::canvas::tour {

// How the Map was left: one card clicked, a Shift pick, a marquee, a dismiss (swipe down, Esc,
// SUPER+E), or an app launched from it.
enum class Leave { kPick, kShiftPick, kMarquee, kDismiss, kLaunch };

inline std::string_view leaveName(Leave how) {
  switch (how) {
    case Leave::kPick: return "pick";
    case Leave::kShiftPick: return "shift-pick";
    case Leave::kMarquee: return "marquee";
    case Leave::kDismiss: return "dismiss";
    case Leave::kLaunch: return "launch";
  }
  return "dismiss";
}

// A window's address as Hyprland's own events write it: hex, without 0x.
inline std::string address(std::uintptr_t window) { return std::format("{:x}", window); }

// An event's data: KIND,WS, then the extra fields, comma-separated.
inline std::string eventData(std::string_view kind, std::int64_t ws,
                             const std::vector<std::string>& extra = {}) {
  std::string out = std::format("{},{}", kind, ws);
  for (const auto& field : extra) {
    out += ',';
    out += field;
  }
  return out;
}

// A Map card in its monitor's logical coordinates.
struct CardRect {
  std::string address;
  double x = 0, y = 0, w = 0, h = 0;
  bool selected = false;
};

// `hyprctl tapestry-cards`: the focused monitor, whether its Map is open, and its cards.
inline std::string cardsJson(std::string_view monitor, bool map_open, const std::vector<CardRect>& cards) {
  std::string out = std::format(R"({{"monitor":"{}","map_open":{},"cards":[)", monitor,
                                map_open ? "true" : "false");
  for (std::size_t i = 0; i < cards.size(); ++i) {
    const auto& c = cards[i];
    if (i) out += ',';
    out += std::format(R"({{"address":"{}","x":{:.0f},"y":{:.0f},"w":{:.0f},"h":{:.0f},"selected":{}}})",
                       c.address, c.x, c.y, c.w, c.h, c.selected ? "true" : "false");
  }
  out += "]}";
  return out;
}

}  // namespace omarchy::canvas::tour
