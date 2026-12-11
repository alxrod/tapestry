// SPDX-License-Identifier: MIT
// Window groups as the hyprctl replies print them: tapestry-status's levels and groups per
// workspace, and the window group an agent's `cards` names for each window (`window_group`).
// Hyprland-free.
//
// A group is "g<n>" (groupName), a level "top" or its group's name (levelName): the ids the agent
// verbs for groups (`tapestry-agent group-create` and the rest) address them by.
#pragma once

#include "json_escape.hpp"
#include "working_set.hpp"

#include <format>
#include <optional>
#include <string>

namespace omarchy::canvas {

// The group whose Map holds window `window`'s card, quoted, or null for the top level's Map (or a
// window this workspace doesn't have).
inline std::string windowGroupJson(const WorkspaceCanvasState& st, WindowId window) {
  const auto level = st.levelOf(window);
  return level && *level != kTopLevel ? "\"" + groupName(*level) + "\"" : "null";
}

// One group's fields, without the braces: its id, title (empty when it has none), parent level, and
// its card's x, y, w, h in its parent level's Map, in world units (as `cards` gives a window's).
inline std::string groupFieldsJson(const WorkspaceCanvasState& st, GroupId g) {
  const auto quoted = [](const std::string& s) { return "\"" + jsonEscape(s) + "\""; };
  const auto parent = st.groupParent(g);
  const auto b = st.itemBounds(groupCardId(g)).value_or(holodesk::canvas::Bounds{});
  return "\"id\":" + quoted(groupName(g)) + ",\"title\":" + quoted(st.groupTitle(g)) +
         ",\"parent\":" + (parent ? quoted(levelName(*parent)) : std::string("null")) +
         std::format(R"(,"x":{:.1f},"y":{:.1f},"w":{:.1f},"h":{:.1f})", b.x, b.y, b.width, b.height);
}

// A group as the agent verbs for groups reply it (`group-create`, `place WS gN X Y`).
inline std::string agentGroupJson(const WorkspaceCanvasState& st, GroupId g) {
  return "{" + groupFieldsJson(st, g) + "}";
}

// tapestry-status's fields for one workspace's levels, without the braces around them:
// "tiled_level" (whose windows focus mode shows), "viewed_level" (whose Map the Map shows),
// "trail" (the levels climbed out of, the latest last) and "groups", each with its fields
// (groupFieldsJson) and members: the addresses of the windows directly in it, as
// `address(window)` prints them (std::optional<std::string>; nothing for a window Hyprland no
// longer has). A group inside it is listed on its own, with this one as its parent.
template <class Address>
std::string levelsStatusJson(const WorkspaceCanvasState& st, Address&& address) {
  const auto quoted = [](const std::string& s) { return "\"" + jsonEscape(s) + "\""; };
  std::string out = "\"tiled_level\":" + quoted(levelName(st.tiledLevel())) +
                    ",\"viewed_level\":" + quoted(levelName(st.viewedLevel())) + ",\"trail\":[";
  bool first = true;
  for (const LevelId level : st.trail()) {
    if (!first) out += ',';
    first = false;
    out += quoted(levelName(level));
  }
  out += "],\"groups\":[";
  first = true;
  for (const GroupId g : st.groups()) {
    if (!first) out += ',';
    first = false;
    out += "{" + groupFieldsJson(st, g) + ",\"members\":[";
    bool first_member = true;
    for (const WindowId w : st.groupMembers(g)) {
      if (isGroupCard(w)) continue;
      const std::optional<std::string> addr = address(w);
      if (!addr) continue;
      if (!first_member) out += ',';
      first_member = false;
      out += quoted(*addr);
    }
    out += "]}";
  }
  return out + "]";
}

}  // namespace omarchy::canvas
