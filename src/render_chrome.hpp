// SPDX-License-Identifier: BSD-3-Clause
// Map-only scrolling black dotted ground (9 KB 1-tile GL_REPEAT) + native Omarchy chrome (R12'', R14').
#pragma once

#include "session.hpp"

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

void renderCardChromeOver(Render::CRenderContext& ctx, PHLMONITOR mon,
                          const holodesk::canvas::PresentedCard& card, bool active_in_dwindle,
                          const holodesk::canvas::Bounds& draw_box_local,
                          const CanvasTheme& theme);

void renderMapOverlays(Render::CRenderContext& ctx, PHLMONITOR mon, const MonitorMapFrame& frame,
                       const CanvasTheme& theme);

void resetChromeCaches() noexcept;

}  // namespace omarchy::canvas
