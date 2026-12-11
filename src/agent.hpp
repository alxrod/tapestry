// SPDX-License-Identifier: MIT
// Coding agents acting on app windows (agent computer use): which windows an agent has claimed,
// where it last acted on each, and which processes it just started; which new windows
// are the agent's; and which layout targets arrive Map-only.
//
// `hyprctl tapestry-agent claim ADDR AGENT | claim-pid PID AGENT [WORKSPACE] [force] |
// user-pid PID | refocus ADDR | release ADDR | mark ADDR AGENT [x y]`, each claiming verb with an optional `from ADDR` (the
// window the agent works from: its terminal), drives it (agent_claims.cpp); `cards WORKSPACE`, `place ADDR X Y`,
// `present ADDR [beside ADDR] [focus]` and `stow ADDR` read and arrange the agent's windows in the
// Map and the working set, and `group-create`, `group-move`, `group-rename`, `group-close` and
// `place WORKSPACE gN X Y` organize them into window groups (agent_cards.cpp). Every claim carries the
// name of the agent that made it (validAgentName), which the ring's tab shows: a request without
// one is the usage, so no window is ever an unnamed agent's. A claim lasts until it is released or
// goes the idle limit (two minutes unless configured) without an action, a window the agent opened
// too: a claim and a mark are both actions, and a mark claims the window first when it isn't
// claimed, so an expired claim heals on the agent's next action. A claim keeps the window the agent
// works from when one was given, for the name tab's go-to button. Each claim
// keeps the time of its last action (the Map fades its cursor 8 s after the last mark). A pid mark
// says the next window that process opens is that agent's, and where it goes (the agent's home
// workspace, when given): the first such window takes it, and it lapses 30 s after it was set
// either way. A forced pid mark wins even while the user is in a window of that process: a browser
// runs every window from one process, so the agent opening a page there would otherwise lose to the
// user reading another page in it (`tapestry agent open`).
//
// Header-only and Hyprland-free so tests/plugin_core_tests.cc can drive it.
#pragma once

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace omarchy::canvas::agent {

// A window's address as hyprctl prints it (`0x55d0c3a1b2c0`): the CWindow's pointer.
using Address = uint64_t;

// How long a claim lasts without an action, unless `plugin:tapestry:agent_claim_idle_s` sets it
// (ClaimStore::setIdleMs). Two minutes: an agent working on a window acts on it every few seconds
// (each click and key, `tapestry agent open`, a claim), so a window untouched for two minutes is one
// it has finished with, and its ring and the Map's live drawing of it end.
inline constexpr double kClaimIdleMs = 2.0 * 60.0 * 1000.0;
inline constexpr double kMarkFadeMs = 8000.0;
inline constexpr double kPidMarkMs = 30000.0;
// A new window from a process whose window the agent acted on this recently is the agent's.
inline constexpr double kOpenFollowsActionMs = 8000.0;
// An unused arrive-Map-only mark lapses after this (ArriveHiddenMarks).
inline constexpr double kArriveHiddenMs = 1000.0;
// An agent's colours: its ring, bright, and the tab its name is on, a deep shade of it that white
// text reads on at 5:1 or better.
struct AgentColour {
  uint32_t ring = 0;
  uint32_t tab = 0;
};

// An agent's, one each while they work at once: bright and far apart, none near deskpilot's
// mint (#7CF0B0, its unnamed cursor's) (white on each tab: 6.4, 7.7, 6.5, 6.6, 6.5, 7.0, 6.3 to 1).
inline constexpr std::array<AgentColour, 7> kAgentPalette{{
    {0xFFD43BFFu, 0x7A5A00FFu},  // yellow
    {0xB794F6FFu, 0x6236B8FFu},  // purple
    {0xFF6B6BFFu, 0xB3261EFFu},  // red
    {0x5CB8FFFFu, 0x1C5DA6FFu},  // blue
    {0xFF9F43FFu, 0x9C4300FFu},  // orange
    {0xFF7AC6FFu, 0xA3236BFFu},  // pink
    {0x4DE1E8FFu, 0x0B6A70FFu},  // cyan
}};

// FNV-1a, so an agent alone on the desktop gets the same colour every time.
inline uint32_t nameHash(std::string_view name) {
  uint32_t h = 2166136261u;
  for (const unsigned char c : name) h = (h ^ c) * 16777619u;
  return h;
}
inline constexpr std::size_t kMaxAgentName = 64;

// An agent's name, as `tapestry agent attach --name` takes it: 1 to kMaxAgentName letters, digits,
// dots, dashes and underscores, starting with a letter or digit. One word, so it can't be mistaken
// for the arguments after it.
inline bool validAgentName(std::string_view name) {
  if (name.empty() || name.size() > kMaxAgentName) return false;
  const auto alnum = [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
  };
  if (!alnum(name.front())) return false;
  return std::ranges::all_of(name, [&](char c) { return alnum(c) || c == '.' || c == '-' || c == '_'; });
}

inline constexpr std::string_view kUsage =
    "usage: tapestry-agent claim ADDR AGENT | claim-pid PID AGENT [WORKSPACE] [force] | user-pid PID | "
    "refocus ADDR | release ADDR | "
    "mark ADDR AGENT [x y] | cards WORKSPACE | place ADDR X Y | place WORKSPACE gN X Y | "
    "present ADDR [beside ADDR] [focus] | stow ADDR | group-create WORKSPACE ITEM[,ITEM...] TITLE | "
    "group-move WORKSPACE gN|top ITEM[,ITEM...] | group-rename WORKSPACE gN TITLE | group-close WORKSPACE gN";

// The largest group number a command may name ("g<n>"): groups are numbered from 1 per workspace, so
// far fewer are ever made, and the bound keeps a group's card id (canvas_groups.hpp's groupCardId)
// in its reserved range.
inline constexpr std::uint64_t kMaxGroupNumber = 0xFFFF'FFFFULL;

struct Point {
  double x = 0;  // window-local logical px
  double y = 0;
  bool operator==(const Point&) const = default;
};

struct Mark {
  std::optional<Point> point;
  double at_ms = 0;
};

// A process the agent just started (claim-pid), and the workspace its next window goes to.
struct PidMark {
  std::string agent;  // the agent whose window it is
  std::optional<Address> origin;  // the window the agent works from, if it gave one
  double at_ms = 0;
  std::optional<int> workspace;  // a numbered workspace id; none: the window stays where it opens
  bool force = false;            // the window is the agent's even while the user is in that process
};

struct Claim {
  std::string agent;
  double claimed_ms = 0;
  double last_action_ms = 0;
  std::optional<Mark> mark;
  // When the window opened as the agent's, for a claim made as it opened.
  std::optional<double> opened_ms;
  // The agent's colour: an index into kAgentPalette.
  std::size_t colour = 0;
  // The window the agent works from (its terminal: `tapestry agent window`), when it gave one:
  // where the name tab's go-to button takes the user.
  std::optional<Address> origin;
};

inline const AgentColour& colourOf(const Claim& c) { return kAgentPalette[c.colour % kAgentPalette.size()]; }

class ClaimStore {
 public:
  // Claims `addr` for `agent` (or renames the agent holding it) and counts as an action: it
  // restarts the claim's idle time. True when the window wasn't claimed before. `acted_ms` dates
  // that action earlier (never after `now_ms`), and never moves an existing claim's last action
  // back: a window claimed because it opened carries the agent action it came from, not a new one
  // (OpenDecision). `agent` is a validAgentName (parseCommand checks it). `origin`, the window the
  // agent works from, replaces the claim's when given; a claim that changes agent takes it or none,
  // as the last agent's window isn't the new one's.
  bool claim(Address addr, std::string_view agent, double now_ms,
             std::optional<double> acted_ms = std::nullopt, std::optional<Address> origin = std::nullopt) {
    auto [it, added] = claims_.try_emplace(addr);
    if (added) it->second.claimed_ms = now_ms;
    formerly_claimed_.erase(addr);
    if (added || it->second.agent != agent) {
      it->second.agent = std::string(agent);
      it->second.colour = colourFor(it->second.agent, addr);
      it->second.origin = origin;
    } else if (origin) {
      it->second.origin = origin;
    }
    const double at = acted_ms ? std::min(*acted_ms, now_ms) : now_ms;
    it->second.last_action_ms = added ? at : std::max(it->second.last_action_ms, at);
    return added;
  }

  // True when `addr` was claimed. The window stays one the agent used (formerlyClaimed).
  bool release(Address addr) {
    if (claims_.erase(addr) == 0) return false;
    formerly_claimed_.insert(addr);
    return true;
  }

  // The window at `addr` closed: its claim ends, and Hyprland may give the address to a new window,
  // so nothing about it is kept. True when it was claimed.
  bool windowClosed(Address addr) {
    formerly_claimed_.erase(addr);
    return claims_.erase(addr) != 0;
  }

  // Whether `addr` is formerly claimed: its claim was released or ran out of idle time, and since
  // then it hasn't closed nor been focused by the user's own choice (userFocused). Mapped and
  // unclaimed, it would otherwise count as the user's window of its app, and the agent's next popup
  // there would open as theirs.
  bool formerlyClaimed(Address addr) const { return formerly_claimed_.contains(addr); }

  // The user focused `addr` by their own choice (a keybind, a focus dispatch, the pointer): it is
  // theirs now, if it was the agent's before.
  void userFocused(Address addr) { formerly_claimed_.erase(addr); }

  // The window `origin` closed: the claims of the agent that worked from it forget it (their tabs
  // lose the go-to button). Returns those claims' windows, to draw again.
  std::vector<Address> forgetOrigin(Address origin) {
    std::vector<Address> changed;
    for (auto& [addr, c] : claims_) {
      if (c.origin != origin) continue;
      c.origin.reset();
      changed.push_back(addr);
    }
    return changed;
  }

  // The claimed window `addr` just opened as the agent's (refuseAgentFocus).
  void markOpened(Address addr, double now_ms) {
    if (const auto it = claims_.find(addr); it != claims_.end()) it->second.opened_ms = now_ms;
  }

  // `agent`'s action at `point` (or with no point): claims the window for it first when it isn't
  // claimed (or renames the agent holding it, as claim does), and restarts the claim's idle time.
  // True when this mark claimed it.
  bool mark(Address addr, std::string_view agent, std::optional<Point> point, double now_ms,
            std::optional<Address> origin = std::nullopt) {
    const bool added = claim(addr, agent, now_ms, std::nullopt, origin);
    claims_[addr].mark = Mark{point, now_ms};
    return added;
  }

  // Marks `pid` for `agent` (again: from `now_ms`, with this workspace) until a window it opens
  // takes the mark or kPidMarkMs pass.
  void claimPid(int pid, std::string_view agent, double now_ms, std::optional<int> workspace = std::nullopt,
                bool force = false, std::optional<Address> origin = std::nullopt) {
    pid_marks_[pid] = PidMark{std::string(agent), origin, now_ms, workspace, force};
  }

  // Marks `pid`'s next window, within kPidMarkMs, as the user's (user-pid): a link handler asked
  // the user's browser for a window while every window of it is the agent's. Kept apart from the
  // agent's pid marks, so a link and the agent opening a page don't undo each other's mark; a window
  // that doesn't follow its parent takes a pending user mark before an agent's (decideOpen).
  void userPid(int pid, double now_ms) { user_marks_[pid] = now_ms; }

  // A window `pid` opened takes its user mark: once, and only within kPidMarkMs of it.
  bool takeUserMark(int pid, double now_ms) {
    const auto it = user_marks_.find(pid);
    if (it == user_marks_.end()) return false;
    const double at = it->second;
    user_marks_.erase(it);
    return now_ms - at < kPidMarkMs;
  }

  // A window `pid` opened takes its mark: the mark once, and only within kPidMarkMs of it.
  std::optional<PidMark> takePidMark(int pid, double now_ms) {
    const auto it = pid_marks_.find(pid);
    if (it == pid_marks_.end()) return std::nullopt;
    const PidMark mark = it->second;
    pid_marks_.erase(it);
    if (now_ms - mark.at_ms >= kPidMarkMs) return std::nullopt;
    return mark;
  }

  // When the agent last acted on `addr` (claim or mark), while it is claimed.
  std::optional<double> lastActionAt(Address addr) const {
    const auto it = claims_.find(addr);
    if (it == claims_.end()) return std::nullopt;
    return it->second.last_action_ms;
  }

  // Whether the agent acted on `addr` within `within_ms` before `now_ms`.
  bool actedWithin(Address addr, double within_ms, double now_ms) const {
    const auto at = lastActionAt(addr);
    return at && now_ms - *at < within_ms;
  }

  // How long a claim lasts without an action (kClaimIdleMs unless set); at least a second.
  void setIdleMs(double idle_ms) { idle_ms_ = std::max(1000.0, idle_ms); }
  double idleMs() const { return idle_ms_; }

  // Drops every claim idle for the idle limit or more, and every pid mark kPidMarkMs old. Returns
  // the addresses whose claims ended, so their windows lose the agent ring.
  std::vector<Address> expire(double now_ms) {
    std::vector<Address> ended;
    for (auto it = claims_.begin(); it != claims_.end();) {
      if (now_ms - it->second.last_action_ms >= idle_ms_) {
        ended.push_back(it->first);
        formerly_claimed_.insert(it->first);
        it = claims_.erase(it);
      } else {
        ++it;
      }
    }
    std::erase_if(pid_marks_, [&](const auto& p) { return now_ms - p.second.at_ms >= kPidMarkMs; });
    std::erase_if(user_marks_, [&](const auto& p) { return now_ms - p.second >= kPidMarkMs; });
    return ended;
  }

  // When the next claim runs out of idle time, if there is one.
  std::optional<double> nextExpiry() const {
    std::optional<double> next;
    for (const auto& [addr, c] : claims_) {
      const double at = c.last_action_ms + idle_ms_;
      if (!next || at < *next) next = at;
    }
    return next;
  }

  // Every claim, ending them all (plugin exit).
  std::vector<Address> releaseAll() {
    std::vector<Address> all;
    for (const auto& [addr, c] : claims_) all.push_back(addr);
    claims_.clear();
    pid_marks_.clear();
    user_marks_.clear();
    formerly_claimed_.clear();
    return all;
  }

  const Claim* find(Address addr) const {
    const auto it = claims_.find(addr);
    return it == claims_.end() ? nullptr : &it->second;
  }
  const std::map<Address, Claim>& claims() const { return claims_; }
  const std::map<int, PidMark>& pidMarks() const { return pid_marks_; }
  const std::map<int, double>& userMarks() const { return user_marks_; }

 private:
  // `agent`'s colour for its claim on `self`: the one its other windows have; else the first
  // palette colour no other agent holding a window has, from its name's hash on. Past
  // kAgentPalette.size() agents at once, colours repeat (their tabs still tell them apart).
  std::size_t colourFor(std::string_view agent, Address self) const {
    std::array<bool, kAgentPalette.size()> taken{};
    for (const auto& [addr, c] : claims_) {
      if (addr == self) continue;
      if (c.agent == agent) return c.colour;
      taken[c.colour % kAgentPalette.size()] = true;
    }
    const std::size_t start = nameHash(agent) % kAgentPalette.size();
    for (std::size_t i = 0; i < kAgentPalette.size(); ++i) {
      const std::size_t at = (start + i) % kAgentPalette.size();
      if (!taken[at]) return at;
    }
    return start;
  }

  std::map<Address, Claim> claims_;
  std::map<int, PidMark> pid_marks_;
  std::map<int, double> user_marks_;  // user-pid: when each was set
  std::set<Address> formerly_claimed_;
  double idle_ms_ = kClaimIdleMs;
};

// A mark's cursor is drawn until kMarkFadeMs after it.
inline bool markShowing(const Claim& c, double now_ms) {
  return c.mark && now_ms - c.mark->at_ms < kMarkFadeMs;
}

// The Map's cursor for a mark at a point: a ring this far from its centre to the middle
// of its stroke, in logical px on screen (deskpilot's agent cursor), whatever the Map's zoom.
inline constexpr double kCursorRadius = 5.5;
inline constexpr double kCursorStroke = 2.0;

// The cursor ring as Hyprland draws it at monitor `scale`, in logical px. Its renderBorder takes the
// stroke in logical px and draws round(stroke * scale) device px of it, outward from the box (the
// box's rounding is the inner edge), so the box is a circle of `inner` radius and the stroke's
// middle stays at kCursorRadius whatever the rounding does to the stroke.
struct CursorRing {
  double inner = 0;   // radius of the box Hyprland draws the border around
  double stroke = 0;  // the stroke Hyprland draws: whole device px, in logical px
};

inline CursorRing cursorRing(double scale) {
  if (!(scale > 0)) scale = 1;
  const double stroke = std::max(1.0, std::round(kCursorStroke * scale)) / scale;
  return {kCursorRadius - stroke / 2.0, stroke};
}

// How opaque the cursor for `c`'s mark is at `now_ms`: 1 at the mark, easing out to 0 at
// kMarkFadeMs (smoothstep, so it holds a moment and leaves without a hard edge); 0 with no mark,
// no point, or once it has faded.
inline double markCursorAlpha(const Claim& c, double now_ms) {
  if (!c.mark || !c.mark->point || !markShowing(c, now_ms)) return 0.0;
  const double t = std::clamp((now_ms - c.mark->at_ms) / kMarkFadeMs, 0.0, 1.0);
  return 1.0 - t * t * (3.0 - 2.0 * t);
}

// `0x55d0c3a1b2c0`, `55d0c3a1b2c0` or `address:0x55d0c3a1b2c0`; nullopt for anything else or 0.
inline std::optional<Address> parseAddress(std::string_view s) {
  if (s.starts_with("address:")) s.remove_prefix(8);
  if (s.starts_with("0x") || s.starts_with("0X")) s.remove_prefix(2);
  if (s.empty()) return std::nullopt;
  Address v = 0;
  const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v, 16);
  if (ec != std::errc{} || ptr != s.data() + s.size() || v == 0) return std::nullopt;
  return v;
}

enum class Verb {
  kClaim, kClaimPid, kRelease, kMark, kCards, kPlace, kPresent, kStow,
  kGroupCreate, kGroupMove, kGroupRename, kGroupClose, kPlaceGroup, kUserPid, kRefocus,
};

// An item a group verb names: a window's address, or a group ("g<n>": `group` is n).
struct Item {
  Address address = 0;
  std::uint64_t group = 0;
  bool operator==(const Item&) const = default;
};

struct Command {
  Verb verb = Verb::kClaim;
  Address address = 0;
  std::string agent;           // claim, claim-pid, mark: a validAgentName
  std::optional<Point> point;  // mark; place: the card's top-left, world units
  int pid = 0;                 // claim-pid, user-pid
  std::optional<int> workspace;  // claim-pid, cards
  std::optional<Address> beside;  // present: the window it goes right of
  std::optional<Address> origin;  // claim, claim-pid, mark: `from ADDR`, the window the agent works from
  bool focus = false;             // present: and focus it
  bool force = false;            // claim-pid
  // The group verbs, all on `workspace`: the group named (group-rename, group-close, place WS gN),
  // or where items go (group-move: 0 for the top level).
  std::uint64_t group = 0;
  std::vector<Item> items;  // group-create, group-move
  std::string title;        // group-create, group-rename: the rest of the line, as typed
};

namespace detail {

inline std::vector<std::string_view> words(std::string_view s) {
  std::vector<std::string_view> out;
  const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
  std::size_t i = 0;
  while (i < s.size()) {
    while (i < s.size() && space(s[i])) ++i;
    const std::size_t start = i;
    while (i < s.size() && !space(s[i])) ++i;
    if (i > start) out.push_back(s.substr(start, i - start));
  }
  return out;
}

inline std::optional<int> positiveInt(std::string_view s) {
  int v = 0;
  const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
  if (ec != std::errc{} || ptr != s.data() + s.size() || v <= 0) return std::nullopt;
  return v;
}

// "g<n>", n from 1 to kMaxGroupNumber, as tapestry-status names a group.
inline std::optional<std::uint64_t> groupNumber(std::string_view s) {
  if (!s.starts_with('g')) return std::nullopt;
  s.remove_prefix(1);
  std::uint64_t v = 0;
  const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
  if (s.empty() || ec != std::errc{} || ptr != s.data() + s.size() || v == 0 || v > kMaxGroupNumber)
    return std::nullopt;
  return v;
}

// One comma-joined token of items, each a window address or "g<n>": hyprctl drops every bare `--`
// from a command line, so a list can't be words after a separator. None for an empty one.
inline std::optional<std::vector<Item>> items(std::string_view s) {
  std::vector<Item> out;
  while (true) {
    const std::size_t comma = s.find(',');
    const std::string_view one = s.substr(0, comma);
    if (const auto g = groupNumber(one)) {
      out.push_back({0, *g});
    } else if (const auto a = parseAddress(one)) {
      out.push_back({*a, 0});
    } else {
      return std::nullopt;
    }
    if (comma == std::string_view::npos) return out;
    s.remove_prefix(comma + 1);
  }
}

// What follows the first `n` words of `s`, its inner spacing kept, with the whitespace at either
// end trimmed: a title typed as the rest of the line.
inline std::string_view restAfter(std::string_view s, std::size_t n) {
  const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
  std::size_t i = 0;
  for (std::size_t word = 0; word <= n; ++word) {
    while (i < s.size() && space(s[i])) ++i;
    if (word == n) break;
    while (i < s.size() && !space(s[i])) ++i;
  }
  s.remove_prefix(i);
  while (!s.empty() && space(s.back())) s.remove_suffix(1);
  return s;
}

inline std::optional<double> number(std::string_view s) {
  double v = 0;
  const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
  if (ec != std::errc{} || ptr != s.data() + s.size() || !std::isfinite(v)) return std::nullopt;
  return v;
}

}  // namespace detail

// The arguments after `tapestry-agent`. Every verb that claims names its agent, one word that is a
// validAgentName; without one, or with any other, the command is the usage. A group's
// title is the rest of the line after its fixed arguments as it came, inner spacing and all; the
// session checks it (validGroupTitle), so a bad one is "bad title", not the usage.
inline std::optional<Command> parseCommand(std::string_view args) {
  auto w = detail::words(args);
  if (w.size() < 2) return std::nullopt;
  Command c;
  // The claiming verbs end with an optional `from ADDR`: the window the agent works from.
  if ((w[0] == "claim" || w[0] == "mark" || w[0] == "claim-pid") && w.size() >= 4 && w[w.size() - 2] == "from") {
    c.origin = parseAddress(w.back());
    if (!c.origin) return std::nullopt;
    w.resize(w.size() - 2);
  }
  if (w[0] == "claim-pid") {
    auto rest = w.size();
    if (rest > 3 && w[rest - 1] == "force") {
      c.force = true;
      --rest;
    }
    if (rest < 3 || rest > 4) return std::nullopt;
    const auto pid = detail::positiveInt(w[1]);
    if (!pid || !validAgentName(w[2])) return std::nullopt;
    c.verb = Verb::kClaimPid;
    c.pid = *pid;
    c.agent = std::string(w[2]);
    if (rest == 4) {
      c.workspace = detail::positiveInt(w[3]);
      if (!c.workspace) return std::nullopt;
    }
    return c;
  }
  if (w[0] == "user-pid") {
    if (w.size() != 2) return std::nullopt;
    const auto pid = detail::positiveInt(w[1]);
    if (!pid) return std::nullopt;
    c.verb = Verb::kUserPid;
    c.pid = *pid;
    return c;
  }
  // The group verbs: the workspace first, as every group is named only within its workspace.
  if (w[0] == "group-create" || w[0] == "group-move" || w[0] == "group-rename" || w[0] == "group-close" ||
      (w[0] == "place" && w.size() == 5)) {
    if (w.size() < 3) return std::nullopt;
    c.workspace = detail::positiveInt(w[1]);
    if (!c.workspace) return std::nullopt;
    if (w[0] == "group-create") {
      if (w.size() < 4) return std::nullopt;
      auto items = detail::items(w[2]);
      if (!items) return std::nullopt;
      c.verb = Verb::kGroupCreate;
      c.items = std::move(*items);
      c.title = std::string(detail::restAfter(args, 3));
      return c;
    }
    if (w[0] == "group-move") {
      if (w.size() != 4) return std::nullopt;
      if (w[2] != "top") {
        const auto g = detail::groupNumber(w[2]);
        if (!g) return std::nullopt;
        c.group = *g;
      }
      auto items = detail::items(w[3]);
      if (!items) return std::nullopt;
      c.verb = Verb::kGroupMove;
      c.items = std::move(*items);
      return c;
    }
    const auto g = detail::groupNumber(w[2]);
    if (!g) return std::nullopt;
    c.group = *g;
    if (w[0] == "group-rename") {
      if (w.size() < 4) return std::nullopt;
      c.verb = Verb::kGroupRename;
      c.title = std::string(detail::restAfter(args, 3));
      return c;
    }
    if (w[0] == "group-close") {
      if (w.size() != 3) return std::nullopt;
      c.verb = Verb::kGroupClose;
      return c;
    }
    const auto x = detail::number(w[3]);
    const auto y = detail::number(w[4]);
    if (!x || !y) return std::nullopt;
    c.verb = Verb::kPlaceGroup;
    c.point = Point{*x, *y};
    return c;
  }
  if (w[0] == "cards") {
    if (w.size() != 2) return std::nullopt;
    c.verb = Verb::kCards;
    c.workspace = detail::positiveInt(w[1]);
    if (!c.workspace) return std::nullopt;
    return c;
  }
  const auto addr = parseAddress(w[1]);
  if (!addr) return std::nullopt;
  c.address = *addr;
  if (w[0] == "claim") {
    if (w.size() != 3 || !validAgentName(w[2])) return std::nullopt;
    c.verb = Verb::kClaim;
    c.agent = std::string(w[2]);
    return c;
  }
  if (w[0] == "release" || w[0] == "stow" || w[0] == "refocus") {
    if (w.size() != 2) return std::nullopt;
    c.verb = w[0] == "stow"      ? Verb::kStow
             : w[0] == "refocus" ? Verb::kRefocus
                                 : Verb::kRelease;
    return c;
  }
  if (w[0] == "present") {
    c.verb = Verb::kPresent;
    for (std::size_t i = 2; i < w.size(); ++i) {
      if (w[i] == "focus" && !c.focus) {
        c.focus = true;
      } else if (w[i] == "beside" && !c.beside && i + 1 < w.size()) {
        c.beside = parseAddress(w[++i]);
        if (!c.beside) return std::nullopt;
      } else {
        return std::nullopt;
      }
    }
    return c;
  }
  if (w[0] == "place") {
    if (w.size() != 4) return std::nullopt;
    const auto x = detail::number(w[2]);
    const auto y = detail::number(w[3]);
    if (!x || !y) return std::nullopt;
    c.verb = Verb::kPlace;
    c.point = Point{*x, *y};
    return c;
  }
  if (w[0] == "mark") {
    if (w.size() < 3 || !validAgentName(w[2])) return std::nullopt;
    c.verb = Verb::kMark;
    c.agent = std::string(w[2]);
    if (w.size() == 3) return c;
    if (w.size() != 5) return std::nullopt;
    const auto x = detail::number(w[3]);
    const auto y = detail::number(w[4]);
    if (!x || !y) return std::nullopt;
    c.point = Point{*x, *y};
    return c;
  }
  return std::nullopt;
}

// --- New windows that are the agent's ---

// A claimed window and the process that owns it.
struct ClaimedWindow {
  Address address = 0;
  int pid = 0;
};

// What tapestry does with a window as it opens.
struct OpenDecision {
  bool belongs_to_agent = false;     // the agent's window: claimed, and it opens without focus
  std::optional<Address> follow;     // it opens where this claimed window is
  std::optional<int> workspace;      // or on this workspace (a pid mark's)
  std::string agent;                 // claimed for this agent: the followed window's, or the mark's
  std::optional<Address> origin;     // and the window that agent works from, the same way
  // The agent action it came from (the followed window's last, or the mark's): its claim's last
  // action, so claiming it doesn't restart the kOpenFollowsActionMs window for the next one.
  double acted_ms = 0;
};

// A window opening from process `pid` (0 or less: unknown), with parent window `parent` (0: none;
// across processes too, as xdg-foreign records a portal's file chooser), while the user's focused
// window is `focused` (0: none), of process `focused_pid` (none: nothing focused). It is the
// agent's when the agent acted within kOpenFollowsActionMs on its parent or on a claimed window of
// the same process (it then opens where that window is: the parent first, else the one acted on
// last), or when its process has a pid mark (taken here, whatever the outcome) - and the user isn't
// in that process's window, nor in the followed window or its process (a file chooser the user
// opens from a claimed window is theirs). It is then claimed like `claim`, for the agent holding
// the window it follows or the mark's agent, dated by the action it came from. A forced pid mark
// decides it alone: the agent's, on the mark's workspace, wherever the user is.
// In a process the user also works in (`process_has_user_window`: it owns a mapped window that is
// neither claimed nor formerly claimed (ClaimStore::formerlyClaimed), besides this one), only the parent or a pid mark makes a window
// the agent's: one process runs all of a browser's windows, so "the agent acted on a window of this
// process" says nothing about who asked for this one. A window that doesn't follow its parent takes
// a pending user mark (user-pid) first, and is then the user's; one that does follow its parent
// (an agent's dialog) leaves the user mark for the next window.
inline OpenDecision decideOpen(ClaimStore& store, int pid, Address parent,
                               std::span<const ClaimedWindow> claimed, Address focused,
                               std::optional<int> focused_pid, double now_ms,
                               bool process_has_user_window = false) {
  const bool follows_parent = parent && store.actedWithin(parent, kOpenFollowsActionMs, now_ms);
  if (!follows_parent && pid > 0 && store.takeUserMark(pid, now_ms)) return {};
  const auto mark = pid > 0 ? store.takePidMark(pid, now_ms) : std::nullopt;
  OpenDecision d;
  if (mark && mark->force) {
    d.belongs_to_agent = true;
    d.workspace = mark->workspace;
    d.agent = mark->agent;
    d.origin = mark->origin;
    d.acted_ms = mark->at_ms;
    return d;
  }
  if (pid > 0 && focused_pid == pid) return {};
  if (follows_parent) {
    d.follow = parent;
  } else if (pid > 0 && !process_has_user_window) {
    std::optional<double> latest;
    for (const auto& c : claimed) {
      if (c.pid != pid || !store.actedWithin(c.address, kOpenFollowsActionMs, now_ms)) continue;
      const double at = *store.lastActionAt(c.address);
      if (!latest || at > *latest) {
        latest = at;
        d.follow = c.address;
      }
    }
  }
  if (d.follow) {
    if (focused && focused == *d.follow) return {};
    for (const auto& c : claimed) {
      if (c.address == *d.follow && c.pid > 0 && focused_pid == c.pid) return {};
    }
    d.belongs_to_agent = true;
    d.acted_ms = *store.lastActionAt(*d.follow);
    if (const auto* c = store.find(*d.follow)) {
      d.agent = c->agent;
      d.origin = c->origin;
    }
    return d;
  }
  if (mark) {
    d.belongs_to_agent = true;
    d.workspace = mark->workspace;
    d.agent = mark->agent;
    d.origin = mark->origin;
    d.acted_ms = mark->at_ms;
  }
  return d;
}

// --- A parent that comes just after the window opens ---

// Some apps name a window's parent only just after the window opens: folio's file chooser,
// Omarchy's default, imports the app window's xdg-foreign handle once its own window has mapped.
// At the open such a window has no parent, so decideOpen can't match it by one. A window that
// opened while an agent held a claim, and wasn't the agent's, is remembered for this long, with the
// user's focus as it opened, so a parent set on it in that time runs decideOpen again as if the
// parent had been there when it opened.
inline constexpr double kLateParentMs = 1000.0;

// Those windows, newest last. `Ref` is a weak reference (lock() gives the window or null). Kept to
// a few: entries go when they are taken, lapse, or their window does, and past kMax the oldest go.
template <class Ref>
class RecentOpens {
 public:
  struct Open {
    double opened_ms = 0;
    Address focused = 0;              // the user's focused window as it opened (0: none)
    std::optional<int> focused_pid;   // its process (none: nothing focused)
  };

  // `window` opened just now (open.opened_ms); an earlier entry of it (a window mapped again) goes.
  template <class Ptr>
  void remember(const Ptr& window, const Open& open) {
    prune(open.opened_ms, window);
    entries_.push_back({Ref(window), open});
    if (entries_.size() > kMax) entries_.erase(entries_.begin());
  }

  // How `window` opened, once, while within kLateParentMs of the open; its entry goes either way.
  template <class Ptr>
  std::optional<Open> take(const Ptr& window, double now_ms) {
    std::optional<Open> found;
    for (const auto& e : entries_) {
      if (e.ref.lock() == window && now_ms - e.open.opened_ms < kLateParentMs) found = e.open;
    }
    prune(now_ms, window);
    return found;
  }

  bool empty() const { return entries_.empty(); }

  static constexpr std::size_t kMax = 8;

 private:
  struct Entry {
    Ref ref;
    Open open;
  };
  // Drops dead and lapsed entries, and `window`'s.
  template <class Ptr>
  void prune(double now_ms, const Ptr& window) {
    std::erase_if(entries_, [&](const Entry& e) {
      const auto w = e.ref.lock();
      return !w || w == window || now_ms - e.open.opened_ms >= kLateParentMs;
    });
  }
  std::vector<Entry> entries_;
};

// --- Keeping the user's focus ---

// Why a window took keyboard focus, as far as an agent's window cares (the plugin sorts
// Hyprland's focus reasons into these).
enum class FocusCause {
  kUserChoice,   // a keybind, a focus dispatch, cycling, a workspace switch: the user asked
  kPointer,      // the pointer: hover, a click, or Hyprland re-picking the window under it
  kStateChange,  // an app's activation request, a layout or desktop change, or no reason given
  kFallback,     // Hyprland choosing for the user: a new window's focus, the next window after one
                 // closed
};

// For this long after a window opens as the agent's, only the user's own choice may focus it.
inline constexpr double kOpenFocusGraceMs = 1500.0;

// A window the agent holds (`claim`) just took focus for `cause`: whether to give focus back to
// the user's window. Never on the user's own choice. Always when Hyprland chose it for the user,
// so a claimed window stays out of the focus fallback when a window closes. Anything else only
// while the window has just opened as the agent's: the pointer happening to rest where it maps,
// or a state change right after the map.
inline bool refuseAgentFocus(FocusCause cause, const Claim& claim, double now_ms) {
  if (cause == FocusCause::kUserChoice) return false;
  if (cause == FocusCause::kFallback) return true;
  return claim.opened_ms && now_ms - *claim.opened_ms < kOpenFocusGraceMs;
}

// --- Arriving Map-only ---

// The clock marks are timed on: steady, in ms (MapSession::nowMs reads the same one).
inline double steadyNowMs() {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

// Layout targets marked to arrive Map-only: the canvas layout takes a target's mark when that
// target next reaches it (newTarget or movedTarget) and hides it instead of tiling it. Marks are set
// just before Hyprland hands the window to the layout, in the same call; one the layout never sees
// (the window floated, or joined a group) lapses after kArriveHiddenMs, so it can't hide that
// window later. A window that swallows another still reaches the layout (Hyprland's standalone
// swallow hands the new window to it in place of the one it swallows) and uses its mark. `Ref` is a weak reference (lock() gives the target or null).
template <class Ref>
class ArriveHiddenMarks {
 public:
  template <class Ptr>
  void mark(const Ptr& target, double now_ms) {
    (void)take(target, now_ms);
    marks_.push_back({Ref(target), now_ms});
  }

  // True once per mark on `target`, within kArriveHiddenMs of it. Drops dead and lapsed marks.
  template <class Ptr>
  bool take(const Ptr& target, double now_ms) {
    bool found = false;
    std::erase_if(marks_, [&](const Entry& e) {
      const auto t = e.ref.lock();
      if (!t || now_ms - e.at_ms >= kArriveHiddenMs) return true;
      if (t != target) return false;
      found = true;
      return true;
    });
    return found;
  }

  bool empty() const { return marks_.empty(); }

 private:
  struct Entry {
    Ref ref;
    double at_ms = 0;
  };
  std::vector<Entry> marks_;
};

}  // namespace omarchy::canvas::agent
