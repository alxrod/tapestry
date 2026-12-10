// SPDX-License-Identifier: MIT
// A window's outline in focus mode (window_outline.hpp).

#include "window_outline.hpp"

#include "agent_claims.hpp"
#include "outline.hpp"

#include "hypr_compat.hpp"
#include <hyprland/src/config/shared/complex/ComplexDataTypes.hpp>
#include <hyprland/src/desktop/rule/windowRule/WindowRuleApplicator.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>

namespace omarchy::canvas {

namespace {

using Desktop::Types::PRIORITY_LAYOUT;

Config::CGradientValueData gradientOf(uint32_t c) {
  return Config::CGradientValueData(CHyprColor(((c >> 24) & 0xFF) / 255.F, ((c >> 16) & 0xFF) / 255.F,
                                               ((c >> 8) & 0xFF) / 255.F, (c & 0xFF) / 255.F));
}

}  // namespace

void applyWindowOutline(const PHLWINDOW& w) {
  if (!w || !w->m_ruleApplicator) return;
  auto& rules = *w->m_ruleApplicator;
  const auto want = outline::forWindow(agentClaimOn(w) != nullptr);
  // Focus mode only colours what Hyprland draws: a fixed colour, whatever the window's focus.
  if (want && want->paint == outline::Paint::kFixed) {
    rules.activeBorderColor().set(gradientOf(want->rgba), PRIORITY_LAYOUT);
    rules.inactiveBorderColor().set(gradientOf(want->rgba), PRIORITY_LAYOUT);
  } else {
    rules.activeBorderColor().unset(PRIORITY_LAYOUT);
    rules.inactiveBorderColor().unset(PRIORITY_LAYOUT);
  }
}

}  // namespace omarchy::canvas
