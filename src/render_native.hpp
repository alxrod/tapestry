// SPDX-License-Identifier: MIT
// Zero-draw-hook Map native card rendering via stock CSurfacePassElement.
#pragma once

#include "canvas_core/layout_types.h"
#include "chrome_layout.hpp"

#include "hypr_compat.hpp"
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/render/Context.hpp>

#include <optional>

namespace omarchy::canvas {

// `w`'s logical size as the Map measures it: its window geometry (without client-side shadow
// margins), else its surface; nullopt when it has no live surface.
std::optional<Vector2D> windowLogicalSize(PHLWINDOW w);

// How `w` is scaled into the card's `content` box (chrome_layout.hpp's fitWindowInCard, on the
// window's geometry size); nullopt when it has no live surface.
std::optional<CardFit> cardFitForWindow(PHLWINDOW w, const holodesk::canvas::Bounds& content);

// `corner_radius` (logical px): the window's corners; none, the card's (canvasCornerRadius). Either
// way no more than half the content's width or height. A nested group's thumbnails pass the card's
// radius scaled down with them.
void renderNativeCardSurface(Render::CRenderContext& ctx, PHLMONITOR mon, PHLWINDOW w,
                             const holodesk::canvas::PresentedCard& card,
                             const holodesk::canvas::Bounds& draw_box_local,
                             bool send_frame_callbacks, bool title_bar = true,
                             std::optional<double> corner_radius = std::nullopt);

}  // namespace omarchy::canvas
