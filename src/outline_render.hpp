// SPDX-License-Identifier: MIT
// Drawing an outline (outline.hpp) where tapestry draws it itself: around a Map card and as the
// tour's highlight (render_chrome.cpp). In focus mode a window's outline is its own Hyprland border
// (window_outline.cpp).
#pragma once

#include "canvas_core/layout_types.h"
#include "outline.hpp"

#include "hypr_compat.hpp"
#include <hyprland/src/config/shared/complex/ComplexDataTypes.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/render/Context.hpp>

#include <optional>

namespace omarchy::canvas {

// The colours `o` paints with on `w` (null for no window): the theme's active or inactive border,
// the window's own border override (else o.fallback's), or o.rgba. None when the theme has none.
std::optional<Config::CGradientValueData> outlineColours(const outline::Outline& o, const PHLWINDOW& w);

// Draws `o` around `box_local` (monitor-local logical px, the window's or card's own box) in
// `colours` at `alpha`, clipped to `clip_px` (device px), with its label if it has one. The box's
// corners are a card's (canvasCornerRadius) times `corner_scale`: a nested group's thumbnails are
// scaled-down cards, their ring with them. Returns where a tab's go-to button went (monitor-local
// logical px), for a click to hit; none when the label has none or wasn't drawn.
std::optional<outline::Rect> drawOutline(Render::CRenderContext& ctx, const PHLMONITOR& mon,
                 const holodesk::canvas::Bounds& box_local, const outline::Outline& o,
                 const Config::CGradientValueData& colours, float alpha, const CBox& clip_px,
                 double corner_scale = 1.0);

// Draws a kTab label on a ring whose outer edge is `outer` (monitor-local logical px), rounded
// `radius` there, at `alpha`, clipped to `clip_px` (device px; empty: unclipped). Nothing when the
// ring is too narrow for a tab. drawOutline calls it for a Map card's; a window's label
// decoration for a window in focus mode (window_outline.cpp). Returns the go-to button's box
// (monitor-local logical px) when it drew one (label.go).
std::optional<outline::Rect> drawOutlineTab(Render::CRenderContext& ctx, const PHLMONITOR& mon, const CBox& outer,
                                            double radius, const outline::Label& label, float alpha,
                                            const CBox& clip_px = {});

}  // namespace omarchy::canvas
