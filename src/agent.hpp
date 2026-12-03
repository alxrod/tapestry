// SPDX-License-Identifier: MIT
// Coding agents acting on app windows (agent computer use): which windows an agent has claimed,
// where it last acted on each, and which processes it just started (plan R25).
//
// `hyprctl tapestry-agent claim ADDR [agent] | claim-pid PID | release ADDR | mark ADDR [x y]`
// drives it (agent_claims.cpp). A claim lasts until it is released or goes two minutes without an
// action; a claim and a mark are both actions, and a mark claims the window first when it isn't
// claimed, so an expired claim heals on the agent's next action. Each claim keeps the time of its
// last action (the Map fades its cursor 8 s after the last mark). A pid mark says the next window
// that process opens is the agent's: the first such window takes it, and it lapses 30 s after it
// was set either way.
//
// Header-only and Hyprland-free so tests/plugin_core_tests.cc can drive it.
#pragma once

#include <charconv>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace omarchy::canvas::agent {

// A window's address as hyprctl prints it (`0x55d0c3a1b2c0`): the CWindow's pointer.
using Address = uint64_t;

inline constexpr double kClaimIdleMs = 2.0 * 60.0 * 1000.0;
inline constexpr double kMarkFadeMs = 8000.0;
inline constexpr double kPidMarkMs = 30000.0;
// The agent ring: deskpilot's colour for an unnamed agent, #7CF0B0, opaque.
inline constexpr uint32_t kRingRgba = 0x7CF0B0FFu;
inline constexpr std::size_t kMaxAgentName = 64;

inline constexpr std::string_view kUsage =
    "usage: tapestry-agent claim ADDR [agent] | claim-pid PID | release ADDR | mark ADDR [x y]";

struct Point {
  double x = 0;  // window-local logical px
  double y = 0;
  bool operator==(const Point&) const = default;
};

struct Mark {
  std::optional<Point> point;
  double at_ms = 0;
};

struct Claim {
  std::string agent;
  double claimed_ms = 0;
  double last_action_ms = 0;
  std::optional<Mark> mark;
};

class ClaimStore {
 public:
  // Claims `addr` for `agent` (or renames the agent holding it) and counts as an action: it
  // restarts the claim's idle time. True when the window wasn't claimed before.
  bool claim(Address addr, std::string_view agent, double now_ms) {
    auto [it, added] = claims_.try_emplace(addr);
    if (added) it->second.claimed_ms = now_ms;
    if (added || !agent.empty()) it->second.agent = std::string(agent);
    it->second.last_action_ms = now_ms;
    return added;
  }

  // True when `addr` was claimed.
  bool release(Address addr) { return claims_.erase(addr) != 0; }

  // An action at `point` (or with no point): claims the window first when it isn't claimed, and
  // restarts the claim's idle time. True when this mark claimed it.
  bool mark(Address addr, std::optional<Point> point, double now_ms) {
    const bool added = claim(addr, {}, now_ms);
    claims_[addr].mark = Mark{point, now_ms};
    return added;
  }

  // Marks `pid` (again: from `now_ms`) until a window it opens takes the mark or kPidMarkMs pass.
  void claimPid(int pid, double now_ms) { pid_marks_[pid] = now_ms; }

  // A window `pid` opened takes its mark: true once per mark, and only within kPidMarkMs of it.
  bool takePidMark(int pid, double now_ms) {
    const auto it = pid_marks_.find(pid);
    if (it == pid_marks_.end()) return false;
    const bool live = now_ms - it->second < kPidMarkMs;
    pid_marks_.erase(it);
    return live;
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

  // Drops every claim idle for kClaimIdleMs or more, and every pid mark kPidMarkMs old. Returns
  // the addresses whose claims ended, so their windows lose the agent ring.
  std::vector<Address> expire(double now_ms) {
    std::vector<Address> ended;
    for (auto it = claims_.begin(); it != claims_.end();) {
      if (now_ms - it->second.last_action_ms >= kClaimIdleMs) {
        ended.push_back(it->first);
        it = claims_.erase(it);
      } else {
        ++it;
      }
    }
    std::erase_if(pid_marks_, [&](const auto& p) { return now_ms - p.second >= kPidMarkMs; });
    return ended;
  }

  // When the next claim runs out of idle time, if any is held.
  std::optional<double> nextExpiry() const {
    std::optional<double> next;
    for (const auto& [addr, c] : claims_) {
      const double at = c.last_action_ms + kClaimIdleMs;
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
    return all;
  }

  const Claim* find(Address addr) const {
    const auto it = claims_.find(addr);
    return it == claims_.end() ? nullptr : &it->second;
  }
  const std::map<Address, Claim>& claims() const { return claims_; }
  const std::map<int, double>& pidMarks() const { return pid_marks_; }

 private:
  std::map<Address, Claim> claims_;
  std::map<int, double> pid_marks_;
};

// A mark's cursor is drawn until kMarkFadeMs after it.
inline bool markShowing(const Claim& c, double now_ms) {
  return c.mark && now_ms - c.mark->at_ms < kMarkFadeMs;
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

enum class Verb { kClaim, kClaimPid, kRelease, kMark };

struct Command {
  Verb verb = Verb::kClaim;
  Address address = 0;
  std::string agent;           // claim
  std::optional<Point> point;  // mark
  int pid = 0;                 // claim-pid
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

inline std::optional<double> number(std::string_view s) {
  double v = 0;
  const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
  if (ec != std::errc{} || ptr != s.data() + s.size() || !std::isfinite(v)) return std::nullopt;
  return v;
}

}  // namespace detail

// `s` cut to at most `max` bytes, never inside a UTF-8 sequence: a sequence the cut would split
// goes whole, lead byte and all.
inline void truncateUtf8(std::string& s, std::size_t max) {
  if (s.size() <= max) return;
  std::size_t cut = max;
  while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0u) == 0x80u) --cut;
  s.resize(cut);
}

// The arguments after `tapestry-agent`. An agent name is the rest of the line after the address
// (words joined by one space), at most kMaxAgentName bytes of whole UTF-8 characters.
inline std::optional<Command> parseCommand(std::string_view args) {
  const auto w = detail::words(args);
  if (w.size() < 2) return std::nullopt;
  Command c;
  if (w[0] == "claim-pid") {
    if (w.size() != 2) return std::nullopt;
    int pid = 0;
    const auto [ptr, ec] = std::from_chars(w[1].data(), w[1].data() + w[1].size(), pid);
    if (ec != std::errc{} || ptr != w[1].data() + w[1].size() || pid <= 0) return std::nullopt;
    c.verb = Verb::kClaimPid;
    c.pid = pid;
    return c;
  }
  const auto addr = parseAddress(w[1]);
  if (!addr) return std::nullopt;
  c.address = *addr;
  if (w[0] == "claim") {
    c.verb = Verb::kClaim;
    for (std::size_t i = 2; i < w.size(); ++i) {
      if (!c.agent.empty()) c.agent += ' ';
      c.agent += w[i];
    }
    truncateUtf8(c.agent, kMaxAgentName);
    return c;
  }
  if (w[0] == "release") {
    if (w.size() != 2) return std::nullopt;
    c.verb = Verb::kRelease;
    return c;
  }
  if (w[0] == "mark") {
    c.verb = Verb::kMark;
    if (w.size() == 2) return c;
    if (w.size() != 4) return std::nullopt;
    const auto x = detail::number(w[2]);
    const auto y = detail::number(w[3]);
    if (!x || !y) return std::nullopt;
    c.point = Point{*x, *y};
    return c;
  }
  return std::nullopt;
}

}  // namespace omarchy::canvas::agent
