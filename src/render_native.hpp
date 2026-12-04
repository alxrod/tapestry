// SPDX-License-Identifier: MIT
// Zero-draw-hook Map native card rendering via stock CSurfacePassElement (R13').
#pragma once

#include "canvas_core/layout_types.h"

#include "hypr_compat.hpp"
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/render/Context.hpp>

namespace omarchy::canvas {

void renderNativeCardSurface(Render::CRenderContext& ctx, PHLMONITOR mon, PHLWINDOW w,
                             const holodesk::canvas::PresentedCard& card,
                             const holodesk::canvas::Bounds& draw_box_local,
                             bool send_frame_callbacks);

}  // namespace omarchy::canvas
