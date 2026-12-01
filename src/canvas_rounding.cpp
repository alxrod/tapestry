// SPDX-License-Identifier: BSD-3-Clause
// Slightly rounded windows on canvas workspaces (see canvas_rounding.hpp).

#include "canvas_rounding.hpp"

#include "canvas_algorithm.hpp"

#include <hyprland/src/config/ConfigValue.hpp>
#include <hyprland/src/config/values/types/IntValue.hpp>
#include <hyprland/src/desktop/rule/windowRule/WindowRuleApplicator.hpp>
#include <hyprland/src/layout/algorithm/Algorithm.hpp>
#include <hyprland/src/layout/space/Space.hpp>
#include <hyprland/src/managers/fullscreen/FullscreenController.hpp>
#include <hyprland/src/workspace/HLWorkspace.hpp>

#include <algorithm>
#include <unordered_map>

namespace omarchy::canvas {

namespace {

constexpr Config::INTEGER kDefaultRounding = 12;

SP<Config::Values::CIntValue> g_rounding;
bool g_installed = false;
// The windows given the rounding, so only those are ever taken back: another layout's rounding
// at the same priority is left alone.
std::unordered_map<Desktop::View::CWindow*, PHLWINDOWREF> g_rounded;

Config::INTEGER configured() {
  return g_rounding ? std::clamp<Config::INTEGER>(g_rounding->value(), 0, 64) : kDefaultRounding;
}

bool onCanvas(const PHLWINDOW& w) {
  const auto ws = w->m_workspace;
  if (!ws || ws->type() == Workspace::eWorkspaceType::SPECIAL) return false;
  const auto space = ws->space();
  if (!space || !space->algorithm()) return false;
  return dynamic_cast<CCanvasAlgorithm*>(space->algorithm()->tiledAlgo().get()) != nullptr;
}

void takeBack(Desktop::View::CWindow* key, const PHLWINDOWREF& ref) {
  if (const auto w = ref.lock(); w && w.get() == key && w->m_ruleApplicator) {
    w->m_ruleApplicator->rounding().unset(Desktop::Types::PRIORITY_LAYOUT);
  }
}

}  // namespace

void applyCanvasRounding(const PHLWINDOW& w) {
  if (!w || !w->m_ruleApplicator) return;
  const auto radius = configured();
  const bool fullscreen = Fullscreen::controller() && Fullscreen::controller()->isFullscreen(w);
  const bool want = g_installed && radius > 0 && !fullscreen && onCanvas(w);
  const auto it = g_rounded.find(w.get());
  if (want) {
    w->m_ruleApplicator->rounding().set(radius, Desktop::Types::PRIORITY_LAYOUT);
    if (it == g_rounded.end()) g_rounded.emplace(w.get(), w);
  } else if (it != g_rounded.end()) {
    takeBack(it->first, it->second);
    g_rounded.erase(it);
  }
  // Entries whose window is gone, so a reused address is never mistaken for one.
  if (g_rounded.size() > 64) std::erase_if(g_rounded, [](const auto& e) { return !e.second.lock(); });
}

double canvasCornerRadius() {
  static auto PROUNDING = CConfigValue<Config::INTEGER>("decoration:rounding");
  return static_cast<double>(std::max<Config::INTEGER>(configured(), *PROUNDING));
}

void installCanvasRounding(HANDLE handle) {
  g_rounding = makeShared<Config::Values::CIntValue>(
      "plugin:omarchy_canvas:rounding", "Corner radius of windows on canvas workspaces, in Working mode and the Map (0: square)",
      kDefaultRounding, Config::Values::SIntValueOptions{.min = 0, .max = 64});
  HyprlandAPI::addConfigValueV2(handle, g_rounding);
  g_installed = true;
}

void removeCanvasRounding() {
  g_installed = false;
  for (const auto& [key, ref] : g_rounded) takeBack(key, ref);
  g_rounded.clear();
  g_rounding.reset();
}

}  // namespace omarchy::canvas
