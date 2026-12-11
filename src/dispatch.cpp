// SPDX-License-Identifier: MIT
// Hyprland 0.56 and 0.57 Lua API, Socket1 hyprctl commands, and config values.

#include "dispatch.hpp"
#include "agent_claims.hpp"
#include "app_windows.hpp"
#include "glasses_row.hpp"
#include "session.hpp"

#include "hypr_compat.hpp"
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
std::vector<hc::CommandHandle> g_s1_cmds;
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

// hl.plugin.tapestry.map("toggle" | "open" | "close")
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

// hl.plugin.tapestry.state() -> "map" | "working" | nil (focused workspace isn't a canvas)
int luaState(lua_State* L) {
  const std::string st = g_session.focusedWorkspaceMode();
  if (st.empty())
    lua_pushnil(L);
  else
    lua_pushstring(L, st.c_str());
  return 1;
}

// hl.plugin.tapestry.full_width() -> true when it toggled the focused window's full width
// in a canvas row; false leaves SUPER+F to Omarchy's full screen.
int luaFullWidth(lua_State* L) {
  lua_pushboolean(L, toggleFocusedFullWidth() ? 1 : 0);
  return 1;
}

// hl.plugin.tapestry.action("undo" | "redo" | "next-stack" | "close")
int luaAction(lua_State* L) {
  if (!lua_isstring(L, 1)) {
    return Config::Lua::Bindings::Internal::configError(
        L, "tapestry.action: expected action string");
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
  // Underscore namespace matches CConfigManager::luaConfigValueName() -> hl.config({ plugin = { tapestry = ... } }).
  g_cfg.mapBg = makeShared<Config::Values::CColorValue>(
      "plugin:tapestry:map_bg", "Map desk background color", 0xFF121110u);
  g_cfg.mapDot = makeShared<Config::Values::CColorValue>(
      "plugin:tapestry:map_dot", "Map dot-grid color", 0xFF2F2B28u);
  g_cfg.titlebarBg = makeShared<Config::Values::CColorValue>(
      "plugin:tapestry:titlebar_bg", "Map card titlebar background color", 0xFF24283Bu);
  g_cfg.titlebarFg = makeShared<Config::Values::CColorValue>(
      "plugin:tapestry:titlebar_fg", "Map card titlebar foreground color", 0xFFC0CAF5u);

  HyprlandAPI::addConfigValueV2(handle, g_cfg.mapBg);
  HyprlandAPI::addConfigValueV2(handle, g_cfg.mapDot);
  HyprlandAPI::addConfigValueV2(handle, g_cfg.titlebarBg);
  HyprlandAPI::addConfigValueV2(handle, g_cfg.titlebarFg);
  syncThemeFromConfig();

  g_reload_listener =
      Event::bus()->m_events.config.reloaded.listen([]() { syncThemeFromConfig(); });

  HyprlandAPI::addLuaFunction(handle, "tapestry", "map", luaMap);
  HyprlandAPI::addLuaFunction(handle, "tapestry", "action", luaAction);
  HyprlandAPI::addLuaFunction(handle, "tapestry", "state", luaState);
  HyprlandAPI::addLuaFunction(handle, "tapestry", "full_width", luaFullWidth);

  g_s1_cmds.push_back(HyprlandAPI::registerHyprCtlCommand(
      handle, IPC::Socket1::SCommand{
                  "tapestry-status",
                  IPC::Socket1::COMMAND_MATCH_EXACT,
                  [](const IPC::Socket1::SRequest&) -> IPC::Socket1::SResponse {
                    return g_session.statusJson();
                  },
              }));

  g_s1_cmds.push_back(HyprlandAPI::registerHyprCtlCommand(
      handle, IPC::Socket1::SCommand{
                  "tapestry-cards",
                  IPC::Socket1::COMMAND_MATCH_EXACT,
                  [](const IPC::Socket1::SRequest&) -> IPC::Socket1::SResponse {
                    return g_session.cardsJson();
                  },
              }));

  // tapestry-tour-highlight ADDR=LABEL;... | clear: the windows the onboarding tour points at.
  g_s1_cmds.push_back(HyprlandAPI::registerHyprCtlCommand(
      handle, IPC::Socket1::SCommand{
                  "tapestry-tour-highlight",
                  IPC::Socket1::COMMAND_MATCH_PREFIX,
                  [](const IPC::Socket1::SRequest& req) -> IPC::Socket1::SResponse {
                    std::string_view arg = req.command;
                    if (arg.starts_with("tapestry-tour-highlight")) arg.remove_prefix(23);
                    return g_session.setTourHighlights(arg) ? "ok" : "refused";
                  },
              }));

  g_s1_cmds.push_back(HyprlandAPI::registerHyprCtlCommand(
      handle, IPC::Socket1::SCommand{
                  "tapestry-debug",
                  IPC::Socket1::COMMAND_MATCH_EXACT,
                  [](const IPC::Socket1::SRequest&) -> IPC::Socket1::SResponse {
                    return g_session.debugJson();
                  },
              }));

  g_s1_cmds.push_back(HyprlandAPI::registerHyprCtlCommand(
      handle, IPC::Socket1::SCommand{
                  "tapestry-map",
                  IPC::Socket1::COMMAND_MATCH_PREFIX,
                  [](const IPC::Socket1::SRequest& req) -> IPC::Socket1::SResponse {
                    std::string_view arg = req.command;
                    if (arg.starts_with("tapestry-map")) arg.remove_prefix(12);
                    const std::string cmd = trim(arg);
                    bool ok = false;
                    if (cmd.empty() || cmd == "toggle")
                      ok = g_session.toggleMap();
                    else if (cmd == "open")
                      ok = g_session.openMap();
                    else if (cmd == "close")
                      ok = g_session.closeMap();
                    else if (cmd.starts_with("app "))  // app ID... (the omnibar; bringAppWindow)
                      ok = g_session.bringAppWindow(appIdWords(std::string_view(cmd).substr(4)));
                    else if (cmd.starts_with("window ")) {  // ADDR (the notifications plugin; bringWindow)
                      if (const auto addr = agent::parseAddress(trim(std::string_view(cmd).substr(7))))
                        ok = g_session.bringWindow(windowAtAddress(*addr));
                    }
                    else if (cmd.starts_with("arrive "))  // TITLE: opens Map-only (the tour)
                      ok = g_session.expectMapOnly(trim(std::string_view(cmd).substr(7)));
                    return ok ? "ok" : "ignored";
                  },
              }));

  g_s1_cmds.push_back(HyprlandAPI::registerHyprCtlCommand(
      handle, IPC::Socket1::SCommand{
                  "tapestry-action",
                  IPC::Socket1::COMMAND_MATCH_PREFIX,
                  [](const IPC::Socket1::SRequest& req) -> IPC::Socket1::SResponse {
                    std::string_view arg = req.command;
                    if (arg.starts_with("tapestry-action")) arg.remove_prefix(15);
                    const std::string cmd = trim(arg);
                    return g_session.performAction(cmd) ? "ok" : "ignored";
                  },
              }));

  // tapestry-agent claim ADDR [agent] | hold ADDR | claim-pid PID [WORKSPACE] [force] | user-pid PID |
  // refocus ADDR | release ADDR | mark ADDR [x y] | cards WORKSPACE | place ADDR X Y | present | stow |
  // group-create | group-move | group-rename | group-close | place WORKSPACE gN X Y (agent.hpp's
  // kUsage; agent_claims.hpp)
  g_s1_cmds.push_back(HyprlandAPI::registerHyprCtlCommand(
      handle, IPC::Socket1::SCommand{
                  "tapestry-agent",
                  IPC::Socket1::COMMAND_MATCH_PREFIX,
                  [](const IPC::Socket1::SRequest& req) -> IPC::Socket1::SResponse {
                    std::string_view arg = req.command;
                    if (arg.starts_with("tapestry-agent")) arg.remove_prefix(14);
                    return agentCommand(arg);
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
