// SPDX-License-Identifier: MIT
// Which window an app already has, for `hyprctl tapestry-map app` (the omnibar launching an app
// that is open in the Map). No Hyprland in it, so the tests run it.
#pragma once

#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace omarchy::canvas {

// The words of a command's arguments, split on spaces and tabs. App ids hold no spaces.
inline std::vector<std::string> appIdWords(std::string_view args) {
  std::vector<std::string> words;
  size_t i = 0;
  while (i < args.size()) {
    while (i < args.size() && (args[i] == ' ' || args[i] == '\t')) ++i;
    const size_t start = i;
    while (i < args.size() && args[i] != ' ' && args[i] != '\t') ++i;
    if (i > start) words.emplace_back(args.substr(start, i - start));
  }
  return words;
}

// A window's app id (its class) is one of `names`, ignoring ASCII case: a desktop entry named
// spotify launches the window Spotify.
inline bool appIdNamed(std::string_view app_id, std::span<const std::string> names) noexcept {
  if (app_id.empty()) return false;
  const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
  for (const auto& name : names) {
    if (name.size() != app_id.size()) continue;
    bool same = true;
    for (size_t i = 0; same && i < name.size(); ++i) same = lower(name[i]) == lower(app_id[i]);
    if (same) return true;
  }
  return false;
}

// Of `candidates`, the one focused last in `history` (oldest first, as Hyprland keeps it); when
// none of them was ever focused, the first candidate.
template <class Id>
std::optional<Id> mostRecentlyFocused(std::span<const Id> candidates, std::span<const Id> history) {
  if (candidates.empty()) return std::nullopt;
  for (const Id& id : history | std::views::reverse) {
    if (std::ranges::find(candidates, id) != candidates.end()) return id;
  }
  return candidates.front();
}

}  // namespace omarchy::canvas
