// SPDX-License-Identifier: MIT
// The bar as an island on XREAL glasses (see glasses_island.hpp).

#include "glasses_island.hpp"

#include "island.hpp"
#include "render_chrome.hpp"
#include "runtime.hpp"
#include "session.hpp"
#include "xreal.hpp"

#include <hyprland/src/config/values/types/BoolValue.hpp>
#include <hyprland/src/ipc/s1/S1.hpp>
#include <hyprland/src/protocols/LayerShell.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/state/MonitorState.hpp>

#include <format>
#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace omarchy::canvas {

namespace {

using Config::Values::CBoolValue;

// The layer namespace Omarchy's bar maps its surfaces under.
constexpr std::string_view kBarNamespace = "omarchy-bar";

struct Edges {
  std::optional<double> start;
  std::optional<double> end;
};

struct {
  SP<CBoolValue> island;
  SP<CBoolValue> darkGround;
  SP<CBoolValue> laptopTheme;
} g_cfg;

bool g_installed = false;
hc::CommandHandle g_command;
// The island's ends per monitor, as the bar widgets last reported them.
std::map<std::string, Edges> g_edges;
// Where the island was last drawn per monitor, monitor-local physical pixels, for damage.
std::map<std::string, CBox> g_drawn;
// When each monitor's island last moved, steady-clock milliseconds.
std::map<std::string, int64_t> g_moved;

int64_t steadyMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

PHLMONITOR monitorNamed(const std::string& name) {
  if (!State::monitorState()) return nullptr;
  for (const auto& mon : State::monitorState()->monitors()) {
    if (mon && mon->m_name == name) return mon;
  }
  return nullptr;
}

// Drawn from the renderLayer hook: without it the bar stays whole, and nothing waits for an island
// (glassesIslandSettled) that will never be drawn.
bool islandWanted(const PHLMONITOR& mon) {
  return g_installed && g_runtime.featureAvailable(hooks::Feature::kGlassesIsland) && mon &&
         glassesLook(mon).island;
}

void damageMonitorStrip(const PHLMONITOR& mon) {
  if (!mon || !g_pHyprRenderer) return;
  if (const auto it = g_drawn.find(mon->m_name); it != g_drawn.end()) {
    mon->addDamage(it->second);
  } else {
    // Not drawn yet: the bar is at the top, inside the area it reserves.
    CBox top{0, 0, mon->logicalBox().w, std::max(1.0, mon->m_reservedArea.top())};
    mon->addDamage(top.scale(mon->m_scale).round());
  }
}

std::string onCommand(const IPC::Socket1::SRequest& req) {
  std::string_view args = req.command;
  if (args.starts_with("tapestry-island")) args.remove_prefix(15);
  const auto report = island::parseReport(args);
  if (!report) return "usage: tapestry-island <monitor> <start|end> <x|none>";
  auto& edges = g_edges[report->monitor];
  (report->edge == island::Edge::kStart ? edges.start : edges.end) = report->x;
  g_moved[report->monitor] = steadyMs();
  xrealTrace(std::format("island {} {} {}", report->monitor,
                         report->edge == island::Edge::kStart ? "start" : "end",
                         report->x ? std::to_string(static_cast<int>(*report->x)) : "none"));
  if (!edges.start && !edges.end) g_edges.erase(report->monitor);
  damageMonitorStrip(monitorNamed(report->monitor));
  return "ok";
}

// The edge a layer surface's exclusive zone reserves, chosen the way Hyprland's applyExclusive
// does: the first of top, bottom, left, right that the surface names as its exclusive edge or is
// anchored to alone or with both neighbours. Nothing when its zone reserves no edge.
// Only the Omarchy 4.5 (stable) bar-strip fix in drawGlassesIsland uses it.
constexpr uint32_t kTop = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP, kBottom = ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM,
                   kLeft = ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT, kRight = ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;

std::optional<uint32_t> reservedEdge(const CLayerShellResource::SState& st) {
  if (st.exclusive <= 0) return std::nullopt;
  const struct {
    uint32_t edge, triplet;
    double margin;
  } edges[] = {{kTop, kLeft | kRight | kTop, st.margin.top},
               {kBottom, kLeft | kRight | kBottom, st.margin.bottom},
               {kLeft, kLeft | kTop | kBottom, st.margin.left},
               {kRight, kRight | kTop | kBottom, st.margin.right}};
  for (const auto& e : edges) {
    if ((static_cast<uint32_t>(st.exclusiveEdge) == e.edge || st.anchor == e.edge || st.anchor == e.triplet) &&
        st.exclusive + e.margin > 0) {
      return e.edge;
    }
  }
  return std::nullopt;
}

}  // namespace

void damageIslandStrip(const PHLMONITOR& mon) {
  if (mon && g_drawn.contains(mon->m_name) && islandWanted(mon)) damageMonitorStrip(mon);
}

bool glassesIslandSettled(const PHLMONITOR& mon, int64_t quiet_ms) noexcept {
  if (!islandWanted(mon)) return true;
  if (!g_drawn.contains(mon->m_name)) return false;
  const auto moved = g_moved.find(mon->m_name);
  return moved == g_moved.end() || steadyMs() - moved->second >= quiet_ms;
}

void forgetGlassesIsland(const std::string& monitor) {
  g_edges.erase(monitor);
  g_drawn.erase(monitor);
  g_moved.erase(monitor);
}

glasses_look::Look glassesLook(const PHLMONITOR& mon) noexcept {
  const auto on = [](const SP<CBoolValue>& v, bool fallback) { return v ? v->value() : fallback; };
  return glasses_look::lookFor({.on_glasses = mon && xrealGlassesOn(mon->m_name),
                                .laptop_theme = on(g_cfg.laptopTheme, false),
                                .dark_ground = on(g_cfg.darkGround, true),
                                .island = on(g_cfg.island, true)});
}

bool glassesDarkGround(const PHLMONITOR& mon) noexcept {
  return g_installed && mon && glassesLook(mon).dark_ground;
}

void drawGlassesIsland(Render::CRenderContext& ctx, const PHLLS& layer, const PHLMONITOR& mon,
                       bool popups, bool lockscreen) {
  if (popups || lockscreen || !layer || layer->m_namespace != kBarNamespace || !islandWanted(mon)) return;
  const auto it = g_edges.find(mon->m_name);
  if (it == g_edges.end() || !it->second.start || !it->second.end) return;

  // A bar along the top or bottom; on a side the widgets aren't in a row to wrap.
  const auto logical = mon->logicalBox();
  auto geo = layer->m_geometry;
  // Omarchy 4.5 (stable): its bar surface covers the whole screen and shows the bar in the strip
  // its exclusive zone reserves, so take the strip from the zone. This switches itself off on
  // 4.6, whose surface is that strip: a surface no taller than its zone, or one not covering the
  // screen, is left as it is. Remove it, with reservedEdge() above, when stable leaves 4.5.
  if (const auto ls = layer->m_layerSurface.lock(); ls && ls->m_current.exclusive > 0) {
    const auto& st = ls->m_current;
    const bool full_screen = st.anchor == (kTop | kBottom | kLeft | kRight) || geo.h >= logical.h * 0.5;
    if (full_screen && geo.h > st.exclusive) {
      const auto edge = reservedEdge(st);
      if (edge != kTop && edge != kBottom) return;  // a side bar, or no edge reserved: no island
      const double zone = st.exclusive;
      geo = CBox{geo.x, edge == kBottom ? geo.y + geo.h - zone : geo.y, geo.w, zone};
    }
  }
  if (geo.w < logical.w * 0.5 || geo.h <= 0 || geo.h >= geo.w) return;
  const holodesk::canvas::Bounds strip{geo.x - logical.x, geo.y - logical.y, geo.w, geo.h};
  const auto cut = island::cutStrip(strip, *it->second.start, *it->second.end);
  if (!cut) return;

  const float alpha = std::clamp(layer->alpha().getTotal(), 0.0f, 1.0f);
  renderIslandStrip(ctx, mon, g_session.groundPhase(mon), *cut, g_session.themeFor(mon), alpha);
  if (!g_drawn.contains(mon->m_name)) xrealTrace(std::format("island drawn on {}", mon->m_name));
  g_drawn[mon->m_name] = CBox{strip.x, strip.y, strip.width, strip.height}.scale(mon->m_scale).round();
}

void installGlassesIsland(HANDLE handle) {
  // Set from ~/.config/hypr/tapestry-glasses.lua by tapestry.lua.
  g_cfg.island = makeShared<CBoolValue>(
      "plugin:tapestry:glasses_island",
      "On XREAL glasses, show the bar only around its widgets, with the dotted ground either side", true);
  g_cfg.darkGround = makeShared<CBoolValue>(
      "plugin:tapestry:glasses_dark_ground",
      "On XREAL glasses, keep the dark dotted ground whatever the theme (black is see-through on them)", true);
  // Set from `tapestry glasses-theme laptop`'s flag by tapestry.lua, not by hand.
  g_cfg.laptopTheme = makeShared<CBoolValue>(
      "plugin:tapestry:glasses_laptop_theme",
      "On XREAL glasses, the laptop's look: the wallpaper ground and the whole bar (tapestry glasses-theme laptop)",
      false);
  HyprlandAPI::addConfigValueV2(handle, g_cfg.island);
  HyprlandAPI::addConfigValueV2(handle, g_cfg.darkGround);
  HyprlandAPI::addConfigValueV2(handle, g_cfg.laptopTheme);

  g_command = HyprlandAPI::registerHyprCtlCommand(
      handle, IPC::Socket1::SCommand{
                  "tapestry-island",
                  IPC::Socket1::COMMAND_MATCH_PREFIX,
                  [](const IPC::Socket1::SRequest& req) -> IPC::Socket1::SResponse { return onCommand(req); },
              });
  g_installed = true;
}

void removeGlassesIsland(HANDLE handle) {
  g_installed = false;
  if (g_command) HyprlandAPI::unregisterHyprCtlCommand(handle, g_command);
  g_command.reset();
  g_edges.clear();
  g_drawn.clear();
  g_moved.clear();
  g_cfg = {};
}

}  // namespace omarchy::canvas
