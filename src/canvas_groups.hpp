// SPDX-License-Identifier: MIT
// Window groups: the ids that name a group, its level and its card in its parent's Map.
//
// Every group is a level with its own Map (WorkspaceCanvasState keeps one CanvasEngine per level).
// Level 0 is the top: the workspace's own Map. A group's level has the group's id, so a level and
// the group it is are named alike. In its parent's Map a group shows as one plain canvas-core card
// whose "window" is a synthetic id from a reserved range, so canvas-core moves, collides and
// marquees it like any card and needs no change. That id is never a Hyprland window: nothing may
// tile, hide, close, prune or claim it (isGroupCard).
#pragma once

#include "canvas_core/layout_types.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace omarchy::canvas {

// A group, numbered from 1 per workspace and never reused while the workspace's state lives.
using GroupId = std::uint64_t;
// A Map level: kTopLevel, or the group whose Map it is.
using LevelId = GroupId;
inline constexpr LevelId kTopLevel = 0;

// Group cards' window ids. Plugin window ids are Hyprland's stable window ids plus one
// (stableWindowId), counted up from 1, so they never reach this range.
inline constexpr holodesk::canvas::Id kGroupCardBase = 0xF000'0000'0000'0000ULL;

constexpr bool isGroupCard(holodesk::canvas::Id id) noexcept { return id >= kGroupCardBase; }
constexpr holodesk::canvas::Id groupCardId(GroupId group) noexcept { return kGroupCardBase + group; }
// The group a group card shows, or 0 for a window's id.
constexpr GroupId groupOfCard(holodesk::canvas::Id id) noexcept {
  return isGroupCard(id) ? id - kGroupCardBase : 0;
}

// A group card's size in world units, fixed whatever its group holds: the size canvas-core gives
// every new window before its own size is known (a third of the Map band tall, in the 1.31
// proportions of the owner's usual windows), so a group reads as one window's card among the
// others. The plugin holds it there with a native minimum and maximum, as it does windows' cards.
inline constexpr double kGroupCardWidth = holodesk::canvas::kNewWindowWidth;
inline constexpr double kGroupCardHeight = holodesk::canvas::kNewWindowHeight;

// How hyprctl replies name a group: "g<n>", stable while the workspace's state lives, so an agent
// can address it. A level is "top" or its group's name.
inline std::string groupName(GroupId group) { return "g" + std::to_string(group); }
inline std::string levelName(LevelId level) { return level == kTopLevel ? "top" : groupName(level); }

// What a group's title bar shows when it has no title of its own.
inline constexpr std::string_view kUntitledGroupTitle = "Untitled group";
inline std::string groupDisplayTitle(std::string_view title) {
  return std::string(title.empty() ? kUntitledGroupTitle : title);
}

}  // namespace omarchy::canvas
