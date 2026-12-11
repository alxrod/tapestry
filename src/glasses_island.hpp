// SPDX-License-Identifier: MIT
// The bar as an island on XREAL glasses: the bar shows only around its widgets, which
// `tapestry bar glasses` gathers at the center, and the dotted ground carries on either side.
// Two tapestry.island bar widgets mark the island's ends and report them here
// (`hyprctl tapestry-island`); right after Hyprland draws the bar, the ground is drawn over the rest.
// The glasses also keep the dark ground whatever the theme: black is see-through on them. In the
// laptop's theme (glasses_laptop_theme) they look like the laptop instead: glasses_look.hpp.
#pragma once

#include "glasses_look.hpp"
#include "hypr_compat.hpp"
#include <hyprland/src/desktop/view/LayerSurface.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/plugins/PluginAPI.hpp>
#include <hyprland/src/render/Context.hpp>

namespace omarchy::canvas {

void installGlassesIsland(HANDLE handle);
void removeGlassesIsland(HANDLE handle);

// This monitor's ground and bar: the laptop's look, or the glasses' (glasses_look.hpp), from
// plugin:tapestry:glasses_laptop_theme, glasses_dark_ground and glasses_island.
glasses_look::Look glassesLook(const PHLMONITOR& mon) noexcept;

// The ground on this monitor is the dark default, not the theme's (plugin:tapestry:
// glasses_dark_ground, on XREAL glasses only, unless they are in the laptop's theme).
bool glassesDarkGround(const PHLMONITOR& mon) noexcept;

// Redraw the island's strip on this monitor (the Map moved the dots it carries on).
void damageIslandStrip(const PHLMONITOR& mon);

// The island is in place on this monitor, or not wanted there: drawn since the monitor came, and
// its ends unmoved for `quiet_ms`. A new bar first reports where its widgets sit before it has
// its full width, then where they end up.
bool glassesIslandSettled(const PHLMONITOR& mon, int64_t quiet_ms) noexcept;

// A monitor went: its bar's reported ends belong to a bar that is gone. Glasses that come back
// (from a mode change, at another size) report afresh.
void forgetGlassesIsland(const std::string& monitor);

// Called by the renderLayer hook (runtime.cpp) right after Hyprland drew a layer surface.
void drawGlassesIsland(Render::CRenderContext& ctx, const PHLLS& layer, const PHLMONITOR& mon,
                       bool popups, bool lockscreen);

}  // namespace omarchy::canvas
