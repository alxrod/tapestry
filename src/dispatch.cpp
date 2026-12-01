// SPDX-License-Identifier: BSD-3-Clause
// Hyprland v0.57.1/v0.57.2 Lua API, Socket1 hyprctl commands, and config values (R9'').

#include "dispatch.hpp"
#include "glasses_row.hpp"
#include "session.hpp"

#include <hyprland/src/config/ConfigManager.hpp>
#include <hyprland/src/config/lua/bindings/LuaBindingsInternal.hpp>
#include <hyprland/src/config/values/types/ColorValue.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/ipc/s1/S1.hpp>

extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

#include <string>
#include <vector>

namespace omarchy::canvas {

namespace {

struct ConfigHandles {
  SP<Config::Values::CColorValue> mapBg;
  SP<Config::Values::CColorValue> mapDot;
  SP<Config::Values::CColorValue> titlebarBg;
  SP<Config::Values::CColorValue> titlebarFg;
};

ConfigHandles g_cfg;
std::vector<SP<IPC::Socket1::SCommand>> g_s1_cmds;
CHyprSignalListener g_reload_listener;

// Convert Hyprland's 0xAARRGGBB color int to 0xRRGGBBAA for internal RGBA helpers.
uint32_t argbToRgba(uint64_t argb) noexcept {
  const uint32_t a = static_cast<uint32_t>((argb >> 24) & 0xFFu);
  const uint32_t r = static_cast<uint32_t>((argb >> 16) & 0xFFu);
  const uint32_t g = static_cast<uint32_t>((argb >> 8) & 0xFFu);
  const uint32_t b = static_cast<uint32_t>(argb & 0xFFu);
  return (r << 24) | (g << 16) | (b << 8) | a;
}

std::string trim(std::string_view sv) {
  while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) sv.remove_prefix(1);
  while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\n' || sv.back() == '\r'))
    sv.remove_suffix(1);
  return std::string(sv);
}

// hl.plugin.omarchy_canvas.map("toggle" | "open" | "close")
int luaMap(lua_State* L) {
  const std::string cmd = lua_isstring(L, 1) ? lua_tostring(L, 1) : "toggle";
  bool ok = false;
  if (cmd == "toggle")
    ok = g_session.toggleMap();
  else if (cmd == "open")
    ok = g_session.openMap();
  else if (cmd == "close")
    ok = g_session.closeMap();
  lua_pushboolean(L, ok ? 1 : 0);
  return 1;
}

// hl.plugin.omarchy_canvas.state() -> "map" | "working" | nil (focused workspace isn't a canvas)
int luaState(lua_State* L) {
  const std::string st = g_session.focusedWorkspaceMode();
  if (st.empty())
    lua_pushnil(L);
  else
    lua_pushstring(L, st.c_str());
  return 1;
}

// hl.plugin.omarchy_canvas.full_width() -> true when it toggled the focused window's full width
// in a canvas row; false leaves SUPER+F to Omarchy's full screen.
int luaFullWidth(lua_State* L) {
  lua_pushboolean(L, toggleFocusedFullWidth() ? 1 : 0);
  return 1;
}

// hl.plugin.omarchy_canvas.action("undo" | "redo" | "next-stack" | "close")
int luaAction(lua_State* L) {
  if (!lua_isstring(L, 1)) {
    return Config::Lua::Bindings::Internal::configError(
        L, "omarchy_canvas.action: expected action string");
  }
  const bool ok = g_session.performAction(lua_tostring(L, 1));
  lua_pushboolean(L, ok ? 1 : 0);
  return 1;
}

}  // namespace

void syncThemeFromConfig() noexcept {
  auto& t = g_session.theme();
  if (g_cfg.mapBg) t.map_bg = argbToRgba(static_cast<uint64_t>(g_cfg.mapBg->value()));
  if (g_cfg.mapDot) t.map_dot = argbToRgba(static_cast<uint64_t>(g_cfg.mapDot->value()));
  if (g_cfg.titlebarBg) t.titlebar_bg = argbToRgba(static_cast<uint64_t>(g_cfg.titlebarBg->value()));
  if (g_cfg.titlebarFg) t.titlebar_fg = argbToRgba(static_cast<uint64_t>(g_cfg.titlebarFg->value()));
}

void installDispatch(HANDLE handle) {
  // Underscore namespace matches CConfigManager::luaConfigValueName() -> hl.config({ plugin = { omarchy_canvas = ... } }).
  g_cfg.mapBg = makeShared<Config::Values::CColorValue>(
      "plugin:omarchy_canvas:map_bg", "Canvas Map desk background color", 0xFF121110u);
  g_cfg.mapDot = makeShared<Config::Values::CColorValue>(
      "plugin:omarchy_canvas:map_dot", "Canvas Map dot-grid color", 0xFF2F2B28u);
  g_cfg.titlebarBg = makeShared<Config::Values::CColorValue>(
      "plugin:omarchy_canvas:titlebar_bg", "Canvas Map card titlebar background color", 0xFF24283Bu);
  g_cfg.titlebarFg = makeShared<Config::Values::CColorValue>(
      "plugin:omarchy_canvas:titlebar_fg", "Canvas Map card titlebar foreground color", 0xFFC0CAF5u);

  HyprlandAPI::addConfigValueV2(handle, g_cfg.mapBg);
  HyprlandAPI::addConfigValueV2(handle, g_cfg.mapDot);
  HyprlandAPI::addConfigValueV2(handle, g_cfg.titlebarBg);
  HyprlandAPI::addConfigValueV2(handle, g_cfg.titlebarFg);
  syncThemeFromConfig();

  g_reload_listener =
      Event::bus()->m_events.config.reloaded.listen([]() { syncThemeFromConfig(); });

  HyprlandAPI::addLuaFunction(handle, "omarchy_canvas", "map", luaMap);
  HyprlandAPI::addLuaFunction(handle, "omarchy_canvas", "action", luaAction);
  HyprlandAPI::addLuaFunction(handle, "omarchy_canvas", "state", luaState);
  HyprlandAPI::addLuaFunction(handle, "omarchy_canvas", "full_width", luaFullWidth);

  g_s1_cmds.push_back(HyprlandAPI::registerHyprCtlCommand(
      handle, IPC::Socket1::SCommand{
                  "canvas-status",
                  IPC::Socket1::COMMAND_MATCH_EXACT,
                  [](const IPC::Socket1::SRequest&) -> IPC::Socket1::SResponse {
                    return g_session.statusJson();
                  },
              }));

  g_s1_cmds.push_back(HyprlandAPI::registerHyprCtlCommand(
      handle, IPC::Socket1::SCommand{
                  "canvas-debug",
                  IPC::Socket1::COMMAND_MATCH_EXACT,
                  [](const IPC::Socket1::SRequest&) -> IPC::Socket1::SResponse {
                    return g_session.debugJson();
                  },
              }));

  g_s1_cmds.push_back(HyprlandAPI::registerHyprCtlCommand(
      handle, IPC::Socket1::SCommand{
                  "canvas-map",
                  IPC::Socket1::COMMAND_MATCH_PREFIX,
                  [](const IPC::Socket1::SRequest& req) -> IPC::Socket1::SResponse {
                    std::string_view arg = req.command;
                    if (arg.starts_with("canvas-map")) arg.remove_prefix(10);
                    const std::string cmd = trim(arg);
                    bool ok = false;
                    if (cmd.empty() || cmd == "toggle")
                      ok = g_session.toggleMap();
                    else if (cmd == "open")
                      ok = g_session.openMap();
                    else if (cmd == "close")
                      ok = g_session.closeMap();
                    return ok ? "ok" : "ignored";
                  },
              }));

  g_s1_cmds.push_back(HyprlandAPI::registerHyprCtlCommand(
      handle, IPC::Socket1::SCommand{
                  "canvas-action",
                  IPC::Socket1::COMMAND_MATCH_PREFIX,
                  [](const IPC::Socket1::SRequest& req) -> IPC::Socket1::SResponse {
                    std::string_view arg = req.command;
                    if (arg.starts_with("canvas-action")) arg.remove_prefix(13);
                    const std::string cmd = trim(arg);
                    return g_session.performAction(cmd) ? "ok" : "ignored";
                  },
              }));
}

void removeDispatch(HANDLE handle) {
  g_reload_listener.reset();
  for (const auto& cmd : g_s1_cmds) {
    if (cmd) HyprlandAPI::unregisterHyprCtlCommand(handle, cmd);
  }
  g_s1_cmds.clear();
  g_cfg = {};
}

}  // namespace omarchy::canvas
