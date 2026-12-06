// SPDX-License-Identifier: MIT
// Map-only scrolling black dotted ground (9 KB 1-tile GL_REPEAT) + native Omarchy chrome.
#pragma once

#include "island.hpp"
#include "session.hpp"

#include "hypr_compat.hpp"
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/render/Context.hpp>

namespace omarchy::canvas {

void renderDotGroundPass(Render::CRenderContext& ctx, PHLMONITOR mon, const MonitorMapFrame& frame,
                         const CanvasTheme& theme);

void renderCardChromeUnder(Render::CRenderContext& ctx, PHLMONITOR mon,
                           const holodesk::canvas::PresentedCard& card, PHLWINDOW w,
                           bool active_in_dwindle, const holodesk::canvas::Bounds& draw_box_local,
                           const CanvasTheme& theme);

// The card's border; on a window an agent has claimed, the agent ring at full width and the
// agent's cursor where it last acted.
void renderCardChromeOver(Render::CRenderContext& ctx, PHLMONITOR mon,
                          const holodesk::canvas::PresentedCard& card, PHLWINDOW w, bool highlight,
                          const holodesk::canvas::Bounds& draw_box_local,
                          const CanvasTheme& theme);

void renderMapOverlays(Render::CRenderContext& ctx, PHLMONITOR mon, const MonitorMapFrame& frame,
                       const CanvasTheme& theme);

// The dotted ground over the bar either side of the island, its dots continuing `phase`'s, with
// round ends in the ground's color.
void renderIslandStrip(Render::CRenderContext& ctx, PHLMONITOR mon, const MonitorMapFrame& phase,
                       const island::Cut& cut, const CanvasTheme& theme, float alpha);

void resetChromeCaches() noexcept;

}  // namespace omarchy::canvas
