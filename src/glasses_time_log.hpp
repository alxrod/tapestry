// SPDX-License-Identifier: BSD-3-Clause
// How long the XREAL glasses were connected and in use, per day, as a small tab-separated file
// (glasses_time.cpp keeps it up to date):
//
//   # XREAL glasses time per day, in local time (hours:minutes:seconds).
//   # connected: plugged in and showing. in_use: connected, unlocked, with the glasses' display on.
//   date        connected  in_use
//   2026-11-30  3:12:05    2:40:11
//
// Pure parsing and formatting, so it is tested without Hyprland.
#pragma once

#include <cstdint>
#include <cstdio>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace omarchy::canvas::glasses_time {

struct DayTotals {
  int64_t connected_ms = 0;
  int64_t in_use_ms = 0;
  bool operator==(const DayTotals&) const = default;
};

// By local date, "YYYY-MM-DD", which sorts in date order.
using Days = std::map<std::string, DayTotals>;

inline constexpr std::string_view kHeader =
    "# XREAL glasses time per day, in local time (hours:minutes:seconds).\n"
    "# connected: plugged in and showing. in_use: connected, unlocked, with the glasses' display on.\n"
    "date\tconnected\tin_use\n";

inline std::string formatDuration(int64_t ms) {
  const int64_t s = ms < 0 ? 0 : ms / 1000;
  char buf[32];
  std::snprintf(buf, sizeof buf, "%lld:%02lld:%02lld", static_cast<long long>(s / 3600),
                static_cast<long long>(s / 60 % 60), static_cast<long long>(s % 60));
  return buf;
}

// "h:mm:ss" back to milliseconds.
inline std::optional<int64_t> parseDuration(std::string_view text) {
  int64_t parts[3] = {0, 0, 0};
  int part = 0;
  bool digit = false;
  for (const char c : text) {
    if (c >= '0' && c <= '9') {
      parts[part] = parts[part] * 10 + (c - '0');
      digit = true;
    } else if (c == ':' && digit && part < 2) {
      ++part;
      digit = false;
    } else {
      return std::nullopt;
    }
  }
  if (!digit || part != 2 || parts[1] > 59 || parts[2] > 59) return std::nullopt;
  return ((parts[0] * 60 + parts[1]) * 60 + parts[2]) * 1000;
}

inline bool plausibleDate(std::string_view d) {
  if (d.size() != 10 || d[4] != '-' || d[7] != '-') return false;
  for (size_t i = 0; i < d.size(); ++i)
    if (i != 4 && i != 7 && (d[i] < '0' || d[i] > '9')) return false;
  return true;
}

// Comments, the column names and lines that don't read as a day are skipped.
inline Days parse(std::string_view text) {
  Days days;
  while (!text.empty()) {
    const auto eol = text.find('\n');
    const auto line = text.substr(0, eol);
    text = eol == std::string_view::npos ? std::string_view{} : text.substr(eol + 1);
    const auto tab1 = line.find('\t');
    const auto tab2 = tab1 == std::string_view::npos ? tab1 : line.find('\t', tab1 + 1);
    if (tab2 == std::string_view::npos) continue;
    const auto date = line.substr(0, tab1);
    const auto connected = parseDuration(line.substr(tab1 + 1, tab2 - tab1 - 1));
    auto rest = line.substr(tab2 + 1);
    if (!rest.empty() && rest.back() == '\r') rest.remove_suffix(1);
    const auto in_use = parseDuration(rest);
    if (!plausibleDate(date) || !connected || !in_use) continue;
    auto& day = days[std::string(date)];
    day.connected_ms += *connected;
    day.in_use_ms += *in_use;
  }
  return days;
}

inline std::string format(const Days& days) {
  std::string out(kHeader);
  for (const auto& [date, t] : days) {
    out += date;
    out += '\t';
    out += formatDuration(t.connected_ms);
    out += '\t';
    out += formatDuration(t.in_use_ms);
    out += '\n';
  }
  return out;
}

// `elapsed_ms` passed on `date` with the glasses as they were then.
inline void add(Days& days, const std::string& date, int64_t elapsed_ms, bool connected, bool in_use) {
  if (elapsed_ms <= 0 || !connected) return;
  auto& day = days[date];
  day.connected_ms += elapsed_ms;
  if (in_use) day.in_use_ms += elapsed_ms;
}

}  // namespace omarchy::canvas::glasses_time
