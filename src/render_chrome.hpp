// SPDX-License-Identifier: MIT
// The Map's scrolling dotted ground (9 KB 1-tile GL_REPEAT, over the wallpaper off the glasses) +
// native Omarchy chrome.
#pragma once

#include "island.hpp"
#include "session.hpp"
#include "tour_events.hpp"

#include "hypr_compat.hpp"
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/render/Context.hpp>

#include <string>
#include <vector>

namespace omarchy::canvas {

void renderDotGroundPass(Render::CRenderContext& ctx, PHLMONITOR mon, const MonitorMapFrame& frame,
                         const CanvasTheme& theme);

// The wallpaper ground on this monitor is still blurred, or easing back to sharp: it needs frames
// until it is sharp, though nothing else moves.
bool groundBlurSettling(const PHLMONITOR& mon) noexcept;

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

// Look up the icon files of these window classes for the Map's edge markers, replacing what an
// earlier lookup found for them, so a frame only decodes a known file. Called as the Map opens.
void warmAppIcons(const std::vector<std::string>& classes);

// The frame's edge markers: a pill, an outward chevron, and the app's icon (or its initial, or
// "+N"), at `alpha`.
void renderEdgeMarkers(Render::CRenderContext& ctx, PHLMONITOR mon, const MonitorMapFrame& frame,
                       const CanvasTheme& theme, float alpha);

// The dotted ground over the bar either side of the island, its dots continuing `phase`'s, with
// round ends in the ground's color.
void renderIslandStrip(Render::CRenderContext& ctx, PHLMONITOR mon, const MonitorMapFrame& phase,
                       const island::Cut& cut, const CanvasTheme& theme, float alpha);

// One of the onboarding tour's highlights: an outline around `box_local` (a window or its Map
// card, monitor-local logical px) in the active border's colours, and `label` on a pill in its
// top-left corner, kept inside `visible` (tour::pillPlace). Drawn on every frame from where the
// window is then, so it never lags.
void renderTourHighlight(Render::CRenderContext& ctx, PHLMONITOR mon,
                         const holodesk::canvas::Bounds& box_local, const std::string& label,
                         const tour::Rect& visible);

void resetChromeCaches() noexcept;

}  // namespace omarchy::canvas
