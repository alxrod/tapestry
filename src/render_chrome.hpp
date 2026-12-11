// SPDX-License-Identifier: MIT
// The Map's scrolling dotted ground (9 KB 1-tile GL_REPEAT, over the wallpaper off the glasses) +
// native Omarchy chrome.
#pragma once

#include "breadcrumb.hpp"
#include "group_chrome.hpp"
#include "island.hpp"
#include "session.hpp"
#include "tour_events.hpp"

#include "hypr_compat.hpp"
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/render/Context.hpp>

#include <functional>
#include <optional>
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
                           const CanvasTheme& theme, bool inside_group = false);

// The card's border; on a window an agent has claimed, the agent ring at full width and the
// agent's cursor where it last acted.
void renderCardChromeOver(Render::CRenderContext& ctx, PHLMONITOR mon,
                          const holodesk::canvas::PresentedCard& card, PHLWINDOW w, bool highlight,
                          const holodesk::canvas::Bounds& draw_box_local,
                          const CanvasTheme& theme);

// How a window group's card is drawn this frame (renderGroupCard).
struct GroupCardLook {
  // The workspace whose Map it is on (group ids are per workspace).
  WorkspaceId workspace = 0;
  // At full width in the active border's colours, as a window's card is when picked, selected or
  // in the working set: the group is picked, selected, or holds focus mode's windows.
  bool highlight = false;
  // A card dragged over it would join it if let go (WorkspaceCanvasState::dropTarget).
  bool drop_target = false;
  // The pointer is over its title bar: its pencil shows.
  bool hovered = false;
  // Its title as it is being typed, when it is (MapSession::titleEdit).
  const TitleEdit* edit = nullptr;
  // Cards on their way into it (GroupBlend), and the time now.
  const GroupBlend* blend = nullptr;
  double now = 0;
  // Its members' thumbnails too. Off while the Map moves between levels: each member is drawn on
  // its own way then (MapSession::drawLevelSwitch).
  bool members = true;
};

// A window group's card: a see-through body (what is behind it blurred, under a tint), its title bar (title, or "Untitled group" dimmed; the pencil
// while hovered or typed; the X), its members' thumbnails laid out as its own Map has them
// (each window's current committed frame, an agent's ring on a claimed one, a nested group as a
// small group card with its own members inside, down to where they get too small), and its outline. `st` is the workspace's state, the group's level in it.
void renderGroupCard(Render::CRenderContext& ctx, PHLMONITOR mon, const holodesk::canvas::PresentedCard& card,
                     const WorkspaceCanvasState& st, const GroupCardLook& look,
                     const holodesk::canvas::Bounds& draw_box_local, const CanvasTheme& theme);

// One thumbnail on a group's card, without what is inside it: a window's (its surface on a
// backdrop, its agent's ring), or a group's frame (a small group card's tinted body, title strip
// and title; a closed one's outline and title) whose members are drawn on their own. `depth` is
// how many groups down it sits (1: a member of the card's own group), `clip` what of it may show.
void renderThumbnail(Render::CRenderContext& ctx, PHLMONITOR mon, const WorkspaceCanvasState& st,
                     holodesk::canvas::Id item, const holodesk::canvas::Bounds& rect,
                     const holodesk::canvas::Bounds& clip, int depth, double corner_scale, float alpha,
                     const CanvasTheme& theme);

// The go-to buttons on agents' name tabs (outline.hpp's Tab::go) the Map draws on `mon`: forgotten
// as each Map frame starts drawing, kept as each card's is drawn. drawnTabGoAt: the claimed window
// whose button is at monitor-local logical (x, y) in the latest frame, if any.
void beginDrawnTabGo(const PHLMONITOR& mon);
PHLWINDOW drawnTabGoAt(const PHLMONITOR& mon, double x, double y);

// How wide (logical px) a group card's title was drawn last on workspace `ws`'s Map, for the
// pencil after it to be hit where it is (hitCardControl); none before it is drawn.
std::optional<double> drawnGroupTitleWidth(WorkspaceId ws, holodesk::canvas::Id card_window);
// Forget the widths of the group cards `keep` says no to (a Map closed, a group gone).
void pruneGroupTitleWidths(const std::function<bool(WorkspaceId, holodesk::canvas::Id)>& keep);

void renderMapOverlays(Render::CRenderContext& ctx, PHLMONITOR mon, const MonitorMapFrame& frame,
                       const CanvasTheme& theme);

// Where the pointer is for the breadcrumb, and what keeps a link under it from lighting
// (breadcrumb::litLink): the Map yielding the pointer, an edge marker, a gesture under way.
struct BreadcrumbPointer {
  std::optional<holodesk::canvas::Point> at;  // monitor-local; none off the monitor
  bool map_has_pointer = false;
  bool on_marker = false;
  bool gesture_active = false;
};

// The breadcrumb at the top-left of `frame`'s Map (breadcrumb.hpp), from the path the frame took
// (frame.breadcrumb, on a workspace with at least one window group): a pill in the title bars'
// colours just under the bar (frame.breadcrumb_top) with the home icon, then the groups from the
// top down to the one viewed, the last in bold and the rest dimmed; the link under `pointer` lit up. At `alpha`. With a `pointer` (the Map
// open), keeps what it drew for drawnBreadcrumb, or forgets the workspace's when it draws none;
// without one (the Map fading out as it closes), only draws.
void renderBreadcrumb(Render::CRenderContext& ctx, PHLMONITOR mon, const MonitorMapFrame& frame,
                      const CanvasTheme& theme, float alpha, const BreadcrumbPointer* pointer);
// The breadcrumb drawn last on workspace `ws`'s Map, for a press to be hit where it is; none
// when none shows.
const breadcrumb::Layout* drawnBreadcrumb(WorkspaceId ws);
// Whether it was drawn with a link lit: the pointer leaving the Map for the bar redraws it unlit.
bool drawnBreadcrumbLit(WorkspaceId ws);
// Forget the breadcrumbs of the workspaces `keep` says no to (their Maps closed).
void pruneBreadcrumbs(const std::function<bool(WorkspaceId)>& keep);
// Workspace `old_id` is now `new_id` (renumberWorkspaceKeys): its group title widths and drawn
// breadcrumb move with it, and those of the workspace `new_id` was go.
void renumberDrawnGroupChrome(WorkspaceId old_id, WorkspaceId new_id);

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
