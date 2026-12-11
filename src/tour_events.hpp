// SPDX-License-Identifier: MIT
#pragma once
// The Map's state as events for the onboarding tour (shell/welcome): Hyprland's event socket
// carries them as `tapestry>>KIND,WS[,FIELD...]`, and `hyprctl tapestry-cards` answers with the
// Map cards' positions. `hyprctl tapestry-tour-highlight` takes the windows the tour points at,
// which the plugin outlines in its own render pass. Pure, so tests/plugin_core_tests.cc pins the
// formats the tour uses (shell/welcome/tour.js, Welcome.qml).
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace omarchy::canvas::tour {

// How the Map was left: one card clicked, a SUPER pick (SUPER-clicks or SUPER+A), a marquee, a
// dismiss, an app launched from it, or a notification clicked while it was open (leaving with its
// sender's window alone). A dismiss is every way out that picks nothing: Esc, and a swipe straight
// down or SUPER+SHIFT+E at the level the Map opened on. The same two in a window group clicked into
// leave with that group's windows, still a dismiss: the user went down a level rather than pick them.
enum class Leave { kPick, kSuperPick, kMarquee, kDismiss, kLaunch, kNotification, kAgentGoto };

inline std::string_view leaveName(Leave how) {
  switch (how) {
    case Leave::kPick: return "pick";
    case Leave::kSuperPick: return "super-pick";
    case Leave::kMarquee: return "marquee";
    case Leave::kDismiss: return "dismiss";
    case Leave::kLaunch: return "launch";
    case Leave::kNotification: return "notification";
    case Leave::kAgentGoto: return "agent-goto";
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

// A window the tour points at, by address (hex, lower-case, no 0x), and the short label drawn
// on it (its number, say). The plugin draws it where the window is on each frame: its Map card
// while the Map is open, else the window itself.
struct Highlight {
  std::string address;
  std::string label;
  bool operator==(const Highlight&) const = default;
};

inline constexpr std::size_t kMaxHighlights = 8;
inline constexpr std::size_t kMaxHighlightLabel = 32;

// `hyprctl tapestry-tour-highlight ADDR=LABEL;ADDR=LABEL...`: the whole set, replacing the last
// one; nothing (or `clear`) clears it. An address may carry 0x and capitals; a label is up to 32
// bytes of printable text and may be empty. Anything else refuses the whole command (nullopt),
// leaving the set as it was.
inline std::optional<std::vector<Highlight>> parseHighlights(std::string_view arg) {
  const auto trim = [](std::string_view v) {
    while (!v.empty() && (v.front() == ' ' || v.front() == '\t')) v.remove_prefix(1);
    while (!v.empty() && (v.back() == ' ' || v.back() == '\t' || v.back() == '\n')) v.remove_suffix(1);
    return v;
  };
  arg = trim(arg);
  std::vector<Highlight> out;
  if (arg.empty() || arg == "clear") return out;
  while (!arg.empty()) {
    const auto end = arg.find(';');
    const auto entry = trim(arg.substr(0, end));
    arg = end == std::string_view::npos ? std::string_view{} : arg.substr(end + 1);
    if (entry.empty()) continue;
    const auto eq = entry.find('=');
    if (eq == std::string_view::npos) return std::nullopt;
    auto addr = trim(entry.substr(0, eq));
    const auto label = trim(entry.substr(eq + 1));
    if (addr.starts_with("0x") || addr.starts_with("0X")) addr.remove_prefix(2);
    if (addr.empty() || addr.size() > 16 || label.size() > kMaxHighlightLabel) return std::nullopt;
    Highlight h;
    for (const char c : addr) {
      if (c >= '0' && c <= '9') h.address += c;
      else if (c >= 'a' && c <= 'f') h.address += c;
      else if (c >= 'A' && c <= 'F') h.address += static_cast<char>(c - 'A' + 'a');
      else return std::nullopt;
    }
    for (const char c : label)
      if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f) return std::nullopt;
    h.label = std::string(label);
    out.push_back(std::move(h));
    if (out.size() > kMaxHighlights) return std::nullopt;
  }
  return out;
}

// A box in monitor-local logical px.
struct Rect {
  double x = 0, y = 0, w = 0, h = 0;
  bool operator==(const Rect&) const = default;
};

// Where a highlight's label pill goes: `inset` inside the box's top-left corner, but kept inside the
// part of the box that is in view (`visible`: the screen less the glasses' safe area), so a Map
// card partly off screen keeps its number where it can be seen. Nothing when no part of the box is
// in view.
inline std::optional<Rect> pillPlace(Rect box, double pill_w, double pill_h, double inset, Rect visible) {
  const double left = std::max(box.x, visible.x), top = std::max(box.y, visible.y);
  const double right = std::min(box.x + box.w, visible.x + visible.w);
  const double bottom = std::min(box.y + box.h, visible.y + visible.h);
  if (right <= left || bottom <= top) return std::nullopt;
  const double x = std::max(left + inset, std::min(box.x + inset, right - inset - pill_w));
  const double y = std::max(top + inset, std::min(box.y + inset, bottom - inset - pill_h));
  return Rect{x, y, pill_w, pill_h};
}

// Windows asked to open Map-only by their exact title (`hyprctl tapestry-map arrive TITLE`): the
// tour's practice windows appear as cards in the open Map, never tiled in focus mode first. Each
// request is for one window, and lapses after kArrivalTtlMs if none comes.
inline constexpr double kArrivalTtlMs = 10000.0;
inline constexpr std::size_t kMaxArrivals = 16;

class Arrivals {
 public:
  // False when refused: no title, or too many waiting.
  bool add(std::string title, double now_ms) {
    prune(now_ms);
    if (title.empty() || entries_.size() >= kMaxArrivals) return false;
    entries_.push_back({std::move(title), now_ms + kArrivalTtlMs});
    return true;
  }
  // Whether a window with this title was asked for (and uses the request up).
  bool take(std::string_view title, double now_ms) {
    prune(now_ms);
    const auto it = std::ranges::find_if(entries_, [&](const Entry& e) { return e.title == title; });
    if (it == entries_.end()) return false;
    entries_.erase(it);
    return true;
  }
  bool empty() const noexcept { return entries_.empty(); }

 private:
  struct Entry {
    std::string title;
    double until = 0;
  };
  void prune(double now_ms) {
    std::erase_if(entries_, [&](const Entry& e) { return e.until <= now_ms; });
  }
  std::vector<Entry> entries_;
};

}  // namespace omarchy::canvas::tour
