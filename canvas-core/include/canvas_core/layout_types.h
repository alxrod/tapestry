// SPDX-License-Identifier: MIT
#ifndef HOLODESK_CORE_LAYOUT_LAYOUT_TYPES_H_
#define HOLODESK_CORE_LAYOUT_LAYOUT_TYPES_H_

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace holodesk::canvas {
using Id = std::uint64_t;
inline constexpr double kReferencePageHeight = 830;
inline constexpr double kBandHeight = kReferencePageHeight * 3.5;
inline constexpr double kMapVerticalMargin = kBandHeight * .05;
// Map keeps this fraction of the canvas's height clear above and below the
// band, so no window reaches the canvas edge. Windows can reach the margin.
inline constexpr double kMapCanvasMargin = .05;
// A new standalone window is a third of the band tall, in the proportions of
// the windows Alex sized as his default on November 2, 2026 (their widths
// over heights average 1.31).
inline constexpr double kNewWindowAspect = 1.31;
inline constexpr double kMapProjectedMinAspect = kNewWindowAspect;
inline constexpr double kMapProjectedMaxAspect = 1.75;
// Map resize edits use a tighter width ceiling than automatic tile projection.
inline constexpr double kMapResizeMaxAspect = 1.5;
inline constexpr double kNewWindowHeight = kBandHeight / 3;
inline constexpr double kNewWindowWidth = kNewWindowHeight * kNewWindowAspect;
// Map collision keeps a stacked card's layered edges clear of its neighbours
// (approved November 3, 2026): its footprint reaches this far below it, the
// 12 DIP far edge at the 624 DIP reference Map band (12 x 2905 / 624, about
// 55.9). World units keep saved layouts valid on every host; on a smaller
// band the presented edges shrink to fit the reserve. The reserve belongs to
// the stack, not to where it sits: at the band's bottom the edges hang into
// the canvas margin, so the band bounds the card and collision the footprint.
inline constexpr double kMapStackEdgeReserve = 56;
struct Point {
  double x = 0, y = 0;
};
struct Bounds {
  double x = 0, y = 0, width = 0, height = 0;
  double right() const { return x + width; }
  double bottom() const { return y + height; }
  bool contains(Point p) const {
    return p.x >= x && p.x < right() && p.y >= y && p.y < bottom();
  }
  bool operator==(const Bounds&) const = default;
};
inline bool Intersects(Bounds a, Bounds b, double gap = 0) {
  return a.x < b.right() + gap - 1e-7 && b.x < a.right() + gap - 1e-7 &&
         a.y < b.bottom() + gap - 1e-7 && b.y < a.bottom() + gap - 1e-7;
}
struct Card {
  Id id = 0;
  Bounds bounds;
  std::vector<Id> windows;
  bool operator==(const Card&) const = default;
};
// The depth below a Map card that collision keeps clear for its stack's
// layered edges.
// Room a host keeps clear below every Map card, in world units, for a title
// bar it draws above the window's own rectangle: the window fills the card's
// rectangle and its bar takes this much more. Collision counts it like a
// stack's edges, so the card below starts the Map gap after it. Zero (the
// default) when the bar is part of the card.
inline double& MapTitleReserve() {
  static double reserve = 0;
  return reserve;
}
// The depth a card's collision footprint reaches below its rectangle: its
// stack's layered edges, and the host's title reserve.
inline double MapStackReserve(const Card& card) {
  return (card.windows.size() > 1 ? kMapStackEdgeReserve : 0) + MapTitleReserve();
}
// Collision works on footprints (a card's bounds plus its reserve); this maps
// a footprint's id to the reserve inside it, which the band does not bound.
using MapReserves = std::map<Id, double>;
enum class Mode { kMap, kFocus, kMultitask };
struct ViewportAllocation {
  Bounds bounds;
  // False only for a host without a finite, positive size.
  bool feasible = true;
};
enum class Axis { kAcross, kDown };
struct Tile {
  Id id = 0, card = 0;
  Axis axis = Axis::kAcross;
  double ratio = .5;
  std::vector<Tile> children;
  bool leaf() const { return children.empty(); }
  bool operator==(const Tile&) const = default;
};
struct MapDock {
  Id id = 0, first = 0, second = 0;
  Axis axis = Axis::kAcross;
  Id attached = 0;  // Child attached by this join; zero in legacy pair saves.
  bool operator==(const MapDock&) const = default;
};
struct Layout {
  std::vector<Card> cards;
  std::vector<MapDock> map_docks;
  std::optional<Tile> tree;
  Mode mode = Mode::kMap, return_mode = Mode::kFocus;
  Id active = 0, next_id = 100;
  double camera_x = -80, camera_y = 0;
  bool operator==(const Layout&) const = default;
};
// Native design metrics enter as values. The core arranges existing window
// components without depending on a toolkit, fonts, page metadata or paint.
struct WindowChromeMetrics {
  double title_height = 0, padding_left = 0, padding_right = 0, gap = 0;
  double lights_margin_left = 0, light_size = 0;
  double action_size = 0, action_gap = 0, row_padding = 0;
  double identity_height = 0, identity_min_width = 0;
  // Optional native count metrics. The fixed part includes the icon and
  // padding. The number uses tabular digits.
  double stack_count_fixed_width = 0, stack_count_digit_width = 0;
  double stack_count_height = 0;
  // Keep the expanded badge clear of the identity's fixed favicon.
  double spread_favicon_width = 0;
};
struct WindowChromeGeometry {
  Bounds title, lights, identity;
  // Existing browser actions: Back, Forward, Stack, Menu. Empty rectangles
  // move navigation into the window menu in the narrowest compact layout.
  std::array<Bounds, 4> actions{};
};
struct Policy {
  // Existing design tokens: titlebar 40 DIP; large controls 36 DIP.
  double title_height = 40, control_size = 28, resize_target = 24;
  // Native adapters supply their existing corner target metrics. The core
  // owns the corresponding hit shape, including the band outside a pane.
  double resize_outset = 0, resize_inside = 24;
  std::optional<WindowChromeMetrics> window_chrome = std::nullopt;
  double min_width = 180, min_height = 120;
  // In a 624 DIP Map band (the band fills the canvas inside its 5% margins),
  // these world dimensions leave 77 x 129 DIP: enough for two control rows
  // and a separate resize handle.
  // Keep authored resize minimums stable when the host is subsequently shrunk.
  double map_min_width = 360, map_min_height = 600;
  // Time constant of a precise scroll's continuation after lift-off, in ms
  // (kMapScrollInertiaDecayMs in map_camera.h: Apple's normal rate). Hosts
  // whose scroll deltas pan faster than the fingers move shorten it so a
  // flick coasts about as far as it would on a Mac.
  double map_scroll_inertia_decay_ms = 499.5;
  // Map cards narrower than this many DIPs get the taller compact title bar
  // that leaves room for wrapped controls. Unset uses min_width; hosts whose
  // cards carry no controls in the bar can set 0 to keep it one line.
  std::optional<double> map_compact_title_width = std::nullopt;
  // PageWindow size limits and release pitch, in world units on the Map.
  double window_min_width = 320, window_min_height = 200, resize_grid = 24;
  double map_gap = 20, drag_threshold = 5, hotspot_fraction = .23;
  // The original screen-space inset is the baseline for Map card spacing.
  // Projected world gaps and card width determine any extra visual inset;
  // saved world positions and card sizes remain unchanged.
  double map_card_inset = 3;
  // Leave compact Map cards near their existing width so controls still fit.
  double map_compact_control_width = 72;
  // Map sizing reaches at most 35% of the full canvas height, including
  // cards projected from Multitask. The band occupies 90% of that canvas.
  double map_max_canvas_height_fraction = .35;
  // Multitask panes are separated by a gutter and clear the working area's
  // edges by an inset, both the design token space-sm. Focus and Map geometry
  // are gutterless, and MapFromTiles projects shares without gutters.
  double pane_gutter = 8, pane_inset = 8;
  // Extra bottom space when the native window reserves its edge for resizing.
  double pane_bottom_reserve = 0;
  // The adapter opts in once it can draw the strip, tab and clipped bar.
  bool hairline_title_bars = false;
  double hairline_strip = 8, hairline_tab_x = 72, hairline_tab_top = 1;
  double hairline_tab_width = 32, hairline_tab_height = 24;
  double hairline_intent_ms = 80, hairline_fold_ms = 300;
  // A Multitask divider's hit band is its whole gutter plus this much of each
  // adjacent pane (design token space-2xs), 16 DIP in all.
  double divider_hit_outset = 4;
  // A dragged split snaps to a third, half or two thirds of its pane extents
  // within design token space-md (12 DIP) of one, and stays until the pointer
  // is farther than that from it.
  double divider_snap_distance = 12;
  // Released off a detent, the leading side's extent rounds to design token
  // size-grid-pitch (24 DIP), then clamps to minimums.
  double divider_release_grid = 24;
  // A focused divider moves one size-grid-pitch per arrow key, and the design
  // token space-4xl (96 DIP, four pitches) with Shift.
  double divider_key_step = 24, divider_key_large_step = 96;
  // A stacked card shows min(members - 1, 2) layered edges below it. Map:
  // 6 and 12 DIP below (design tokens space-xs and space-md); Multitask: 3
  // and 6 DIP, inside the 8 DIP gutter; Focus: none. Each edge is inset 8 and
  // 16 DIP from both sides (space-sm and space-lg).
  double map_stack_edge_drop_near = 6, map_stack_edge_drop_far = 12;
  double multitask_stack_edge_drop_near = 3, multitask_stack_edge_drop_far = 6;
  double stack_edge_inset_near = 8, stack_edge_inset_far = 16;
  // Stack spread: each newer member is 72 DIP lower, a 40 DIP title bar
  // (size-titlebar) and a 32 DIP preview strip (size-row). A cascade taller
  // than the viewport less 24 DIP margins (space-xl) compresses its step
  // toward the title bar alone, then scrolls 64 DIP per wheel notch.
  double spread_step = 72, spread_min_step = 40, spread_margin = 24;
  double spread_wheel_step = 64;
  // The footer's control row ends space-lg above the spread view's bottom.
  double spread_footer_inset = 16;
  // Stack card: 5 DIP rail, 8 DIP outside on Map, with 6 DIP hit reach.
  // Multitask centres the rail in its pane gutter.
  double spread_track_width = 5, spread_track_gap = 8, spread_track_band = 6;
  // A Map drop trims a neighbour's facing edge instead of moving it when the
  // trim takes at most this share of the dimension.
  double map_drop_shrink_limit = .15;
  double hotspot_hysteresis = 6, edge_zone = 36, edge_speed = 1000;
  double motion_ms = 220;
  // The design system's fast motion (bundle.css --hd-fast: 120 ms on its ease
  // curve, which MotionCurve::kEase samples exactly): dimming, the stack-onto
  // preview edge and windows fading out of a working set.
  double motion_fast_ms = 120;
  // The DropTarget card's inset on the outside edges of the target.
  double drop_target_inset = 4;
  // A spread member under the pointer or the keyboard highlight lifts design
  // token size-stack-lift (8 DIP) on the spring curve.
  double stack_lift = 8;
  // Windows outside a spread stack or an open marquee pick fade to design
  // token opacity-dimmed.
  double dim_opacity = .55;
  // The drag ghost, as the DragGhost card draws every dragged window: 160 x 120
  // at 90% opacity, centred across the pointer with its top 12 DIP above it, so
  // that its title bar sits under the pointer.
  double ghost_width = 160, ghost_height = 120, ghost_pointer_offset = 12;
  double ghost_opacity = .9;
  // Asset-backed adapters enable the core's bounded capture/resume barrier.
  bool wait_for_surfaces = false;
  // The standalone lab uses retained samples. Native workspaces can display
  // the actual page hosts while Map owns their input.
  bool live_map = false;
  double handoff_wait_ms = 2000;
  // A Map sample render first lets its page finish loading, within this bound.
  double sample_render_wait_ms = 10000;
  // Initial lab policy: deliberate edge hold, with screen-space jitter room.
  double dock_hold_ms = 500;
  // Experimental interaction values, exercised by the lab's boundary fixtures.
  bool reduced_motion = false;
  // Lab admission bound. Browser scenes already have validated native-owner
  // and manifest byte bounds; zero adds no separate global card-count cap.
  std::size_t max_cards = 100;
  // Parked in interactive Canvas Lab and HoloDesk. Isolated linking fixtures
  // explicitly opt in so the implementation can be resumed independently.
  bool linking_enabled = false;
  // A dragged Map card floats over its neighbours, which it can be dropped on
  // to stack, and they are nudged clear on release. Off, it pushes them aside
  // as it moves, so cards never overlap, and a drag never stacks.
  bool map_drag_floats = true;
  // The least space between two Map cards on screen, in DIPs, whatever the
  // Map's zoom: each card's inset grows to make up what the world gap lacks.
  // Zero keeps the world gap and the insets alone.
  double map_min_screen_gap = 0;
};
inline double MapMaxCardHeight(const Policy& policy) {
  return kBandHeight * policy.map_max_canvas_height_fraction /
         (1 - 2 * kMapCanvasMargin);
}
struct Placement {
  Id card = 0;
  Bounds bounds;
};
struct Divider {
  Id node = 0;
  Axis axis;
  // line is the gutter's center line (the shared edge when gutterless);
  // gutter is the empty band between the two subtrees, zero-sized when the
  // geometry has no gutters; hit is the pointer band.
  Bounds line, hit, gutter;
};
// Spacing applied when placing a split tree. The default is the gutterless
// share partition that Map projection and linked groups use.
struct TileSpacing {
  double gutter = 0, inset = 0;
  double bottom_reserve = 0;
};
struct TileGeometry {
  std::vector<Placement> panes;
  std::vector<Divider> dividers;
  bool feasible = true;
};
struct Minimum {
  double width = 0, height = 0;
};
// kStack: drop onto the target's stack as its new top (approved November 3,
// 2026): a Map card's title bar, or a Multitask pane's title-bar band.
enum class DropZone { kNone, kCenter, kLeft, kRight, kTop, kBottom, kStack };
// The adapter's opaque ownership/privacy eligibility value per window.
// Windows whose values differ never share a stack, and a window missing from a
// non-empty map matches nothing. An empty map, as Canvas Lab supplies, lets
// every window stack.
using StackContexts = std::map<Id, std::string>;
struct Drop {
  Id card = 0;
  DropZone zone = DropZone::kNone;
  Bounds highlight;
  bool valid = false;
};
struct DockHold {
  Drop contact;
  Point pointer, camera;
  Bounds source, target;
  double since_ms = 0;
  bool armed = false;
};
enum class GestureKind {
  kIdle,
  kMapMove,
  kMapResize,
  kSelection,
  kDivider,
  kTileDrag,
  kMapPan,
  kDockDivider,
  kStackDrag,
  kMapOpen,
  kStackScroll,
};
struct Gesture {
  GestureKind kind = GestureKind::kIdle;
  Point start, current;
  Point world_start;
  Id card = 0, node = 0, window = 0;
  Layout before;
  Layout committed_before;
  bool moved = false;
  // The button that began the gesture: 1 primary, 2 middle, 3 secondary.
  int button = 0;
  // A primary drag over the bare ground or a Map window's body pans the Map
  // instead of drawing the selection rectangle: the press came from a mouse.
  bool primary_drag_pans = false;
  bool resize_from_left = false;
  // A Map resize that has changed its window's size. Only then does the page
  // render live; a press that never resizes keeps the retained sample.
  bool resized = false;
  std::vector<Id> selection;
  std::optional<Tile> selection_tree;
  Drop drop;
  DockHold dock_hold;
  // A Map move without linking floats over neighbours at these world bounds;
  // the committed layout keeps the card in place until release.
  std::optional<Bounds> floating;
  // A divider drag: the pointer's offset from the gutter's center line at
  // the press, and the detent fraction it holds (zero for none).
  double divider_grab = 0, divider_detent = 0;
};
enum class SurfaceMode {
  kLive,
  kHidden,
  kRetainPending,
  kFrozen,
  kResumePending,
  kUnavailable
};
struct Surface {
  SurfaceMode mode = SurfaceMode::kRetainPending;
  Id generation = 0, document = 1;
  bool has_preview = false;
  // Map card size the retained sample was captured at (empty if never known).
  // A capture of a page shown in Focus or Multitask keeps standing for the
  // same card. Whenever the card's Map size differs, whatever changed it, the
  // sample is stale until the page renders once more at the card's size.
  Bounds sampled;
  // This handoff renders a Map page only to capture its sample; it never
  // becomes live. A failed render or a budget eviction is final for the
  // document, and only then does Map explain the missing sample.
  bool sample_render = false, sample_failed = false;
  bool operator==(const Surface&) const = default;
};
struct HitRegions {
  Bounds close, focus, stack, child, resize, title, content, resize_left;
  Bounds lights, identity, back, forward, menu;
};
enum class ResizeCorner { kNone, kBottomLeft, kBottomRight };
// A stacked card's layered-edge cue in screen space. Each edge spans from the
// card's bottom edge down to its drop, nearest first; paint the far edge
// first, behind the near one, and the card above both.
struct StackCue {
  // min(members - 1, 2); zero in Focus and for a Map card with a linked
  // partner flush below it, which leaves no room.
  std::size_t edges = 0;
  std::array<Bounds, 2> edge_bounds{};
  Bounds footprint;  // the card and its edges, for chrome and collision
};
enum class TileBlock { kNone, kTooManyWindows };
struct StackTiling {
  std::size_t windows = 0;  // Zero where Tile N windows is not offered.
  bool tileable = false, blocked = false;
  TileBlock reason = TileBlock::kNone;
};
struct HairlineBar {
  bool shown = false, open = false;
  double drop = 0;
  Bounds strip, tab, bar;
};
// The one native body used by chrome, the browser hole, placement and input.
// `logical_extent` is the original app observation, before zoom. `bounds` is
// the exact fixed-point projection converted back to browser DIPs; it is never
// the independently fitted slot or a thumbnail's extent.
struct NativeBodyPresentation {
  Bounds bounds, logical_extent;
  std::int32_t scale_raw = 0;
  double dip_to_logical = 1;
  bool resize_width = false, resize_height = false;
  bool operator==(const NativeBodyPresentation&) const = default;
};
struct PresentedCard {
  Id card = 0, window = 0;
  Bounds bounds;
  HitRegions hits;
  bool selected = false, active = false;
  std::size_t stack_size = 0;
  bool linked = false;
  double opacity = 1;
  bool interactive = true, frozen = false;
  Bounds content_extent;
  bool retiring = false;
  StackCue stack_cue;
  // A window the canvas is dimming for another's sake, drawn opacity-dimmed
  // (design token opacity-dimmed): it keeps reporting the target of the fade,
  // while `dim` is the opacity multiplier now. The dim is an opacity channel of
  // its own on the ease curve over motion_fast_ms, independent of any geometry
  // motion; a renderer multiplies it into the card's opacity.
  bool dimmed = false;
  double dim = 1;
  StackTiling tiling{};
  HairlineBar hairline{};
  std::optional<NativeBodyPresentation> native_body = std::nullopt;
  // Disjoint visible foreground hairline rectangles in screen DIPs. Both
  // overlay paint and its Wayland/input region must use these same fragments.
  // Higher cards occlude them even if those cards are frozen or noninteractive.
  std::vector<Bounds> native_overlay_clips{};
  // Visible control input, including the ordinary base strip and Map corners.
  // Hairline overlay input is the intersection of this with native_overlay_clips;
  // Map corner resize overlay input is extracted via NativeResizeInputClips().
  std::vector<Bounds> native_chrome_input_clips{};
  // True while compositor-driven interactive resize governs this native card:
  // browser fades the tight border/corner arc and tracks the floating readout.
  bool interactive_native_resizing = false;
  std::optional<Point> interactive_resize_pointer = std::nullopt;
};
// One member of a spread stack (approved November 3, 2026).
struct SpreadMember {
  Id window = 0;
  // bounds: the strip that takes input, at the shown scroll (independent of
  // opening offsets) and clipped to the spread's `bounds`; frame: its whole
  // frame at the card's on-screen size where it is shown, painted oldest first; title: its title
  // bar; preview: its retained frame below the title.
  Bounds bounds, frame, title, preview;
  bool active = false;       // the stack's top: last, frontmost, full height
  bool highlighted = false;  // the keyboard highlight
  // How far the member is lifted now (DIP, already applied to frame, title
  // and preview), and whether it is the one lifting: the renderer gives it
  // shadow-window-active and the selection outline. The lift springs, so it
  // dips a little below zero as it settles back.
  double lift = 0;
  bool lifted = false;
  // How much of the member's face (its title bar and frame) shows. A member
  // behind the top is a plain sheet while the stack is tucked, hides its face
  // at once as it tucks, and fades it in over motion_fast_ms on the ease as the
  // spread opens; the top is always whole.
  double face = 1;
};
// A stack spread into a vertical cascade at its card's on-screen top-left,
// oldest member first, each newer member one step lower.
struct StackSpread {
  Id card = 0, generation = 0;
  // bounds: the cascade's extent at rest, the room its member strips take
  // input in and scroll within; clip: the extent the members are painted
  // within, which is bounds grown to hold them where they spring and lift (so
  // a lifted oldest member is not cut off), and which scrolled-out members
  // are still clipped to; track and thumb: the scroll indicator, empty while
  // the cascade fits; count: the card's stack control, which rides the top
  // member's title bar wherever it is shown. While the spread is open it is
  // drawn pressed (`count_pressed`); while the members gather it stays on the
  // top member, unpressed. It is empty while that bar is out of view.
  // count_hit: where a press on the count lands, the control at the cascade's
  // rest, so a press never depends on where the opening spring has the top
  // member; it gathers the stack with nothing reordered. Empty while the
  // members gather, when a press on a member's frame (the count rides the top
  // one's) reopens the spread.
  Bounds bounds, clip, track, thumb, count, count_hit;
  Bounds track_hit;
  bool count_pressed = false;
  double step = 0, scroll = 0, max_scroll = 0;
  // Wheel/key scroll commits at once; paint and hit strips follow this
  // springing value. Track scrubbing places it at the pointer immediately.
  double shown_scroll = 0;
  std::vector<SpreadMember> members;
  // The members are springing back behind the top window after the spread
  // closed; they have no strips (their `bounds` are empty), and a press on a
  // member's `frame`, where it is shown, reopens the spread instead of reaching
  // the card under it.
  bool gathering = false;
  // An open Multitask stack offers this row. The renderer handles input at
  // the control it places inside.
  Bounds footer{};
};
// The ⅓, ½ and ⅔ positions a Multitask divider snaps to.
struct DividerDetent {
  double fraction = 0;  // of the split's pane extents, gutter excluded
  // The gutter's center line there, on the same whole-pixel grid as the
  // placed gutter, so the held detent's mark sits on the dragged gutter.
  double position = 0;
  bool active = false;  // the drag holds this detent
};
// A divider being dragged or holding keyboard focus, for the native size
// readout and detent marks.
struct DividerReadout {
  Id node = 0;
  Axis axis = Axis::kAcross;
  // The gutter rectangle where it is drawn: mid-motion it is the presented
  // one, while the extents and detents below are committed values.
  Bounds divider;
  // DIP extents of the leading (left or upper) and trailing sides, gutter
  // excluded, as committed to the layout (so they already show where a
  // settling divider is going). For a split of two panes these are the pane
  // widths or heights.
  double leading = 0, trailing = 0;
  // Only those the minimums allow, at the gutter centers the committed split
  // would have on the whole-pixel grid.
  std::vector<DividerDetent> detents;
  bool dragging = false;               // false while only focused
};
struct UnlinkControl {
  Id dock = 0;
  Bounds bounds;
};
struct LinkControl {
  Id source = 0, target = 0;
  DropZone zone = DropZone::kNone;
  Bounds bounds;
};
enum class SelectionOutcome { kNone, kFocus, kTile, kTooMany };
struct SelectionProposal {
  SelectionOutcome outcome = SelectionOutcome::kNone;
  std::size_t count = 0;
  Id focus_window = 0;
  Bounds frame;
  double aspect = 0;
};
struct Presentation {
  std::vector<PresentedCard> cards;
  std::vector<Divider> dividers;
  std::optional<Bounds> selection_box, ghost;
  Drop drop;
  std::optional<StackSpread> stack_spread;
  // Older gathers paint below the open spread (or newest gather above).
  std::vector<StackSpread> gathering_spreads;
  Id ghost_window = 0;
  double ghost_opacity = 1;
  std::vector<UnlinkControl> unlink_controls;
  std::vector<LinkControl> link_controls;
  std::optional<SelectionProposal> selection_proposal;
  std::vector<Placement> selection_preview;
  std::optional<Bounds> dock_preview;
  double dock_progress = 0;
  std::optional<DividerReadout> divider_readout;
  // The drop target (`drop`) slides between targets over motion_fast_ms on the
  // ease curve and fades in where it first appears. `drop.highlight` is the
  // uninset rectangle. The painted box slides between the insets of the old
  // and new kind. Both follow the pointer at once for a moving target.
  Bounds drop_target_box;
  double drop_opacity = 0;
  // A stack-onto target (drop.zone == kStack) previews one more layered edge at
  // `drop_edge`, fading in over motion_fast_ms: `drop_reveal` is its opacity.
  Bounds drop_edge;
  double drop_reveal = 0;
  // The ghost gains the selection outline over a target that will take it, and
  // it fades in over motion_fast_ms: `ghost_outline` is its opacity.
  double ghost_outline = 0;
  bool feasible = true;
  bool native_placement_ready = true;
};
inline const Card* FindCard(const Layout& l, Id id) {
  for (const auto& c : l.cards)
    if (c.id == id) return &c;
  return nullptr;
}
inline Card* FindCard(Layout& l, Id id) {
  for (auto& c : l.cards)
    if (c.id == id) return &c;
  return nullptr;
}
inline const Card* WindowCard(const Layout& l, Id id) {
  for (const auto& c : l.cards)
    if (std::find(c.windows.begin(), c.windows.end(), id) != c.windows.end())
      return &c;
  return nullptr;
}
inline Id Top(const Card& c) {
  return c.windows.empty() ? 0 : c.windows.back();
}
const char* ModeName(Mode);
const char* SurfaceName(SurfaceMode);
double MapScale(Bounds viewport);
double MapCardInset(Bounds world, Bounds viewport, const Policy& policy,
                    std::size_t stack_count = 1);
// Map's band fills the host between kMapCanvasMargin strips at its top and
// bottom. The native Map HUD floats above windows and reserves no space;
// CanvasEngine ignores presses on it. Other modes use the full host.
ViewportAllocation AllocateCanvasViewport(Bounds host, Mode);
double ClampMapCameraY(double);
double ResistMapCameraY(double raw);
double UnresistedMapCameraY(double offset);
double SampleMapCameraReturn(double from, double elapsed_ms);
Point ToWorld(Point, Bounds viewport, double camera_x, double camera_y = 0);
Bounds ProjectMap(Bounds world, Bounds viewport, double camera_x,
                  double camera_y = 0);
// Apply the Map-only visual margin to a card, not to the canvas band, camera,
// selection rectangle or the card's authored world bounds.
Bounds ProjectMapCard(Bounds world, Bounds viewport, double camera_x,
                      double camera_y, double screen_inset);
Bounds UnprojectMapCard(Bounds shown, Bounds viewport, double camera_x,
                        double camera_y, double screen_inset);
Minimum MapSpacing(const std::vector<Card>&, double minimum_gap);
// Whether any two cards' collision footprints are closer than `gap`
// (overlapping included).
bool MapCardsCrowded(const std::vector<Card>&, double gap);
// Close every empty stretch of the Map wider than `max_gap` down to exactly
// `max_gap`. An empty stretch is an x-interval that no card's bounds reach in
// any row. The cards between two stretches move sideways together, so their
// order, rows, docks and spacing are kept and none can come to overlap. The
// run of cards nearest `anchor_x` stays put; stretches either side close
// toward it (with no anchor, -infinity, the leftmost run stays). Card bounds
// must be finite.
std::vector<Card> CompactMapGaps(const std::vector<Card>&, double max_gap,
                                 double anchor_x);
// The same, with the runs holding a `pinned` card kept where they are and the
// stretches either side of such a run left open: the runs between two pinned
// runs (or a pinned run and the end) close up among themselves, toward the
// anchor's run when it is between them, else toward the pinned run on the
// anchor's side. No run crosses a pinned one, so none can come to overlap.
std::vector<Card> CompactMapGaps(const std::vector<Card>&, double max_gap,
                                 double anchor_x,
                                 const std::vector<Id>& pinned);
const MapDock* FindMapDock(const Layout&, Id card);
const MapDock* FindMapDockNode(const Layout&, Id node);
std::vector<Id> MapDockMembers(const Layout&, const MapDock&);
Bounds MapDockBounds(const Layout&, const MapDock&);
Drop FindMapDockTarget(const Layout&, Id source, Bounds desired,
                       Drop previous = {});
TileGeometry PlaceMapDock(const Layout&, const MapDock&, Bounds viewport,
                          const Policy&);
bool JoinMapDock(Layout&, Id source, const Drop&, const Policy&);
bool ResizeMapDock(Layout&, Id dock, Bounds desired, const Policy&);
bool ResizeMapDockDivider(Layout&, Id dock, Point world, const Policy&);
void ReleaseMapDocksForTiles(Layout&);
void ReleaseMapDocksForCards(Layout&, const std::vector<Id>&);
void PruneMapDocks(Layout&);
bool UnlinkMapDock(Layout&, Id node, const Policy&, Id detach = 0);
std::vector<Id> ExpandMapSelection(const Layout&, const std::vector<Id>&);
std::optional<Tile> BuildWorkspaceTiles(const Layout&, const std::vector<Id>&,
                                        Bounds, const Policy&, Id* next);
std::optional<std::vector<Card>> MapGroupsFromTiles(const Layout&,
                                                    const std::vector<Card>&,
                                                    Bounds, const Policy&,
                                                    std::optional<Bounds> map_viewport = {});
std::vector<Card> RepairMapGroups(const Layout&, Id pinned, double gap);
// From the layout as it was, each card the moved one meets goes out its
// nearest side: the least move from where it was (NudgeMap).
std::vector<Card> NudgeMapGroups(const Layout&, Id pinned, Bounds desired,
                                 double gap);
std::vector<Card> PushMapGroups(const Layout&, Id pinned, Bounds desired,
                                double gap);
DockHold ObserveDockHold(const DockHold&, Drop contact, Point pointer,
                         Point camera, Bounds source, Bounds target,
                         double now_ms);
double DockHoldProgress(const DockHold&, double now_ms, double duration_ms);
Bounds SelectionBounds(Point first, Point last);
std::vector<Id> SelectRectangle(const std::vector<Card>&, Bounds selection);
Bounds ClampMap(Bounds);
// Clamp a footprint so its card, the footprint less `reserve`, stays in the
// band.
Bounds ClampMap(Bounds footprint, double reserve);
// World-space delta; keep the top and the opposite horizontal edge fixed.
Bounds ResizeMapBounds(Bounds initial, Point delta, bool from_left,
                       Minimum minimum);
std::optional<Layout> ResizeMapWindow(const Layout&, Id card, Point world_delta,
                                      bool from_left, Bounds viewport,
                                      const Policy&);
// Replay a changed, unlinked corner drag at its rounded world size. The
// existing resize path keeps the anchor and reapplies the band and collisions.
std::optional<Layout> SettleMapResize(const Layout& before,
                                     const Layout& dragged, Id card,
                                     bool from_left, Bounds viewport,
                                     const Policy&);
double MapTitleHeight(double screen_width, const Policy&);
// The stack cue for a card presented at `card` in `mode`; `viewport` is the
// mode's canvas viewport, whose Map scale bounds the Map edges' drop.
StackCue PlaceStackCue(Bounds card, std::size_t members, Mode,
                       Bounds viewport, const Policy&);
// A Map card's collision footprint in world units: its bounds plus the edge
// reserve below a stacked card.
Bounds MapCollisionFootprint(const Card&);
// Where a stack member sits gathered (`depth` 0 is the top window): behind
// the card, inset and dropped like its layered edge, the deeper ones with the
// far edge; in Focus, behind the card exactly.
Bounds TuckedPlace(Bounds card, std::size_t depth, Mode, Bounds viewport,
                   const Policy&);
// The footprint a card has in its layout: a card whose bottom edge is flush
// against a linked partner shows and keeps no edges, as the partner is there.
Bounds MapCardFootprint(const Layout&, const Card&);
bool MapDockCoversBelow(const Layout&, const Card&);
double StackCountWidth(std::size_t count, const WindowChromeMetrics& metrics);
WindowChromeGeometry LayoutWindowChrome(
    double width, const WindowChromeMetrics&,
    std::optional<std::size_t> stack_count = std::nullopt);
std::optional<std::vector<Card>> MapFromTiles(
    const Layout&, const std::vector<Card>& previous_cards, Bounds viewport,
    const Policy&, std::optional<Bounds> map_viewport = {},
    const Tile* previous_tree = nullptr);
std::optional<Axis> DividerResizeAxis(const Tile& reference, const Tile& edited);
std::optional<std::vector<Card>> MapFromDividerResize(
    const Layout&, const Layout& reference, Axis, Bounds viewport,
    const Policy&, std::optional<Bounds> map_viewport = {});
// A working edit commits even when its preferred Map pack cannot fit. Existing
// Map cards keep their geometry; new cards use the unbounded horizontal band.
std::vector<Card> MapAfterMultitaskEdit(
    const Layout&, const std::vector<Card>& previous_cards, Bounds viewport,
    const Policy&, std::optional<Bounds> map_viewport = {},
    const Tile* previous_tree = nullptr);
// The cards are footprints when `reserves` names the depth inside them that
// the band does not bound.
std::vector<Card> RepairMap(const std::vector<Card>&, Id edited, Bounds desired,
                            double gap = 20, double edited_gap = -1,
                            const MapReserves& reserves = {});
std::vector<Card> PushMap(const std::vector<Card>&, Id edited, Bounds desired,
                          double gap = 20, const MapReserves& reserves = {});
inline TileSpacing MultitaskSpacing(const Policy& p) {
  return {p.pane_gutter, p.pane_inset, p.pane_bottom_reserve};
}
// The rectangle left once the spacing's inset is taken from every side.
Bounds InsetBounds(Bounds, TileSpacing);
// A divider's pointer band: its gutter band widened by `outset` on both sides
// across the divider. A gutterless divider passes an empty band on its line.
Bounds DividerHit(Axis, Bounds band, double outset);
// Whether neighbouring panes sit where a split puts them: touching without
// gutters, otherwise one gutter apart, plus up to a DIP for the gutter's pixel
// rounding. The gap of a pane that is closing may be smaller.
inline bool GapMatchesGutter(double gap, double gutter, double tolerance) {
  return gutter > 0 ? gap >= -tolerance && gap <= gutter + 1 + tolerance
                    : std::abs(gap) <= tolerance;
}
// Subtree minimums add one gutter per split along its axis.
Minimum TreeMinimum(const Tile&, const Policy&, double gutter = 0);
// Ratios are shares of the pane extents, gutters excluded, so the same tree
// places with or without spacing and Map projection keeps its shares.
TileGeometry PlaceTree(const Tile&, Bounds, const Policy&,
                       double pixel_scale = 1, TileSpacing spacing = {});
std::optional<Tile> BuildTiles(const std::vector<Card>&, Bounds, const Policy&,
                               Id* next_id);
Tile* FindTile(Tile&, Id node);
const Tile* FindTile(const Tile&, Id node);
Tile* FindLeaf(Tile&, Id card);
const Tile* FindLeaf(const Tile&, Id card);
std::optional<Tile> RemoveLeaf(Tile, Id card);
// The rectangle a split node divides: its parent's pane area after the
// spacing's inset and the gutters of every ancestor split.
std::optional<Bounds> SplitBounds(const Tile&, Id node, Bounds viewport,
                                  const Policy&, TileSpacing = {});
// One Multitask split as its divider sees it, with Multitask spacing.
struct SplitMeasure {
  Axis axis = Axis::kAcross;
  double origin = 0;  // the split rectangle's leading edge on its axis
  double length = 0;  // both sides' pane extents, gutter excluded
  double gutter = 0;
  double lo = 0, hi = 0;  // the leading side's extent range under minimums
  double leading = 0;     // the leading side's placed extent
};
std::optional<SplitMeasure> MeasureSplit(const Tile&, Id node, Bounds viewport,
                                         const Policy&);
// The detents the split's minimums allow; `held` marks the active one.
std::vector<DividerDetent> SplitDetents(const SplitMeasure&, double held = 0);
// The leading extent a drag places for a pointer at `extent`: a held detent
// while within the snap distance, else the nearest detent within it, else
// the pointer's extent within minimums. Updates `held` (zero for none).
double SnapDivider(const SplitMeasure&, double extent, double& held,
                   const Policy&);
// A release off every detent rounds to the release grid, then clamps. A
// release near the maximum therefore lands on the grid short of it, where the
// keyboard can reach the exact limit.
double SettleDivider(const SplitMeasure&, double extent, const Policy&);
// Exchange both cards' complete ordered stacks while keeping their Map slots
// and tile leaves. Refused, unchanged, when either stack has mixed or unknown
// contexts (SwapKeepsContexts).
bool SwapStacks(Layout&, Id source, Id target, const StackContexts& = {});
// Both whole stacks must be individually coherent. They can have different
// contexts because their members never mix; a missing context is ineligible.
bool SwapKeepsContexts(const StackContexts&, const Card&, const Card&);
struct WindowTilingResult {
  std::optional<Layout> value;
  std::string error;
};
struct StackTilePlan {
  std::size_t columns = 0, rows = 0;
  bool grid = false;
  Minimum pane;
};
// Choose the nominal longer-side line or the roomiest grid of usable panes.
std::optional<StackTilePlan> PlanStackTiles(Bounds pane, std::size_t windows,
                                           const Policy&);
// Replace only the stack's Multitask leaf. Try the line then scored grids
// against rounded geometry. The top keeps its leading card, and the draft
// also validates the shared Map projection.
WindowTilingResult TileStackInPane(const Layout&, Id card, Bounds viewport,
                                   const Policy&, std::optional<Bounds> map_viewport = {});
// Exact window identities may name hidden members of the same stack. Allocate
// distinct visible cards on a draft, preserving every unselected member.
WindowTilingResult TileSelectedWindows(const Layout&, const std::vector<Id>&,
                                       Bounds host_viewport, const Policy&);
// Acceptance only: exactly these distinct top windows must occupy every leaf
// of the Multitask tree. Untiled cards and covered stack members do not count.
bool MatchesTiledWindows(const Layout&, const std::vector<Id>&);
// `anchor` is the card's on-screen bounds; `highlight` is a member window.
StackSpread ProjectStackSpread(const Card&, Bounds anchor, Bounds viewport,
                               double scroll, const Policy&, Id highlight = 0,
                               std::optional<double> shown_scroll = std::nullopt,
                               Mode mode = Mode::kMap);
// The scroll that brings `window`'s title and preview strip inside the spread.
double RevealSpreadMember(const Card&, const StackSpread&, Id window,
                          const Policy& = {});
bool ActivateStackWindow(Layout&, Id card, Id window);
// Every window of both cards shares one stack context.
bool SameStackContext(const StackContexts&, const Card&, const Card&);
// Map merge: the source card's members join the target's stack in order, so
// the dragged top becomes its new top, and the source card is removed. The
// target keeps its place and size; a neighbour moves only to clear the
// stack's new edges. One transaction; false, unchanged, for an ineligible or
// invalid merge, including a linked source or target.
bool MergeStacks(Layout&, Id source, Id target, const StackContexts&,
                 const Policy&);
// Move one member onto another stack without moving either card or pane.
bool StackWindowOnto(Layout&, Id source, Id window, Id target, const Policy&,
                     const StackContexts& = {});
Drop PreviewStackDrop(const Layout&, Id source, Id window, Point,
                      Bounds viewport, const Policy&,
                      std::optional<Bounds> map_viewport = {},
                      Drop previous = {}, const StackContexts& = {},
                      const std::map<Id, double>& bar_drops = {});
bool DetachStackWindow(Layout&, Id source, Id window, const Drop&,
                       Bounds viewport, const Policy&,
                       std::optional<Bounds> map_viewport = {},
                       const StackContexts& = {});
// Relocate an entire Multitask pane, preserving its card, ordered members and
// leaf identity while splitting the target. Used for pane-title edge drags;
// dragging an individual stack-picker member uses SplitTop below instead.
bool SplitStack(Layout&, Id source, Id target, DropZone, Bounds viewport,
                const Policy&);
// Split off one explicitly selected window already detached to its own card.
bool SplitTop(Layout&, Id source, Id target, DropZone, Bounds viewport,
              const Policy&);
// Move the source pane's top window onto the target's stack as its new top,
// releasing both cards' Map docks. A single-window source's leaf and card go,
// while a stacked source stays and reveals its next member.
// False, unchanged, for an ineligible or infeasible stack-onto.
bool StackTop(Layout&, Id source, Id target, Bounds viewport, const Policy&,
              const StackContexts& = {});
Bounds TileDropTitleBand(Bounds pane, const Policy&, double bar_drop);
Bounds SplitDropHighlight(Bounds pane, DropZone);
// Multitask title drag targets. A pane's title-bar band stacks onto it
// (kStack) when the contexts allow, carved out of its top edge zone and
// offered only to a pointer inside `viewport`; otherwise the band is part of
// the top edge zone. Below the band the zones are the centre, which swaps
// complete stacks when eligible, and the four edges, which move the complete
// source stack into a subdivision of the target.
Drop PreviewDrop(const Layout&, Id source, Point, Bounds, const Policy&,
                 Drop previous = {}, const StackContexts& = {},
                 const std::map<Id, double>& bar_drops = {});
// The Multitask pane under a pointer. A pointer in a gutter, in the outer
// inset or at their junctions belongs to the nearest pane, measured along the
// farther axis, within that spacing, so gutters are not dead zones for drops.
// Returns nullptr outside every pane's reach.
const Placement* PaneAt(const std::vector<Placement>&, Point, const Policy&);
std::vector<Placement> LayoutPlacements(const Layout&, Bounds, const Policy&);
std::string ValidateLayout(const Layout&, const Policy&,
                           bool require_nonoverlap = true,
                           const std::vector<Id>& native_windows = {});
}  // namespace holodesk::canvas
#endif
