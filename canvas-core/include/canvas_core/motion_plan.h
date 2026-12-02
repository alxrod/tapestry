#ifndef HOLODESK_CORE_LAYOUT_MOTION_PLAN_H_
#define HOLODESK_CORE_LAYOUT_MOTION_PLAN_H_
#include "canvas_core/layout_types.h"
#include "canvas_core/native_window_geometry.h"

#include <memory>

namespace holodesk::canvas {
enum class MotionReason { kMode, kSnap, kUnlink, kSplit, kSwap, kStack,
                          kOpen, kClose, kUndo, kCancel, kSettle, kPullOut, kTile,
                          kSelection };
enum class MotionConstraint { kIndependent, kMap, kPartition, kCrossfade };
enum class MotionRole { kPane, kOutgoing, kDrag };
// kSpring is the critically damped physical spring the Map camera returns on
// (fixed stiffness, for its 700 ms return). kSettlingSpring and kEase are the
// design system's two motion curves, cubic-bezier(0.34, 1.4, 0.64, 1) over
// --hd-base and cubic-bezier(0.2, 0, 0, 1) over --hd-fast, sampled exactly as
// CSS defines them. The spring overshoots its target by about 5.3% and then
// settles on it at the end of its duration; stack and pull-out plans use it
// over Policy::motion_ms, and fades use the ease over Policy::motion_fast_ms.
// A bezier cannot carry velocity by itself, so a move that starts while its
// value is moving (an interrupted one) adds a term that makes its first frames
// continue at that velocity. The term is at 30% of its peak a third of the way
// in and 5% by mid-move, like a critically damped spring of omega 9.23 /
// duration, so the velocity's excursion beyond the curve is small and bounded;
// a move from rest is the bezier unchanged, including its own initial speed.
enum class MotionCurve { kHermite, kSpring, kSettlingSpring, kEase };
enum class ContentExtentPolicy { kRetain, kDestination, kFollow };
struct ScalarMotion {
  // `velocity` is what the value was doing as the motion starts, in units per
  // second. The design system's curves continue at it when the value was
  // moving and start from rest otherwise: any nonzero velocity counts as
  // moving, and `moving` adds a standstill reached mid-move (a velocity of
  // zero that is not rest). Whoever starts the motion sets `moving` once for
  // everything that moves together, so a rectangle's coordinates and edges
  // share one shape (TrackMoving). The Hermite and physical spring curves just
  // use `velocity`.
  double from = 0, to = 0, velocity = 0;
  bool moving = false;
};
struct ScalarSample { double value = 0, velocity = 0; };
ScalarSample SampleScalar(ScalarMotion, double elapsed_ms, double duration_ms,
                          MotionCurve = MotionCurve::kHermite);
struct ScalarRange { double minimum = 0, maximum = 0; };
// Conservative over the entire curve, including velocity-driven overshoot and
// the final endpoint. No frame stepping or caller-selected sampling interval.
std::optional<ScalarRange> ScalarMotionRange(
    ScalarMotion, double duration_ms, MotionCurve = MotionCurve::kHermite);
struct CameraMotion {
  Id generation = 0;
  double start_ms = 0, duration_ms = 700, settling_epsilon = .01;
  ScalarMotion y;
  MotionCurve curve = MotionCurve::kSpring;
};
ScalarSample SampleCameraMotion(const CameraMotion&, double now_ms);
// A presentation-only value (a spread member's offset, a lift, a dim, a
// preview's reveal) that moves on a curve and retargets from the value and
// velocity it shows. The engine owns channels; renderers read their samples.
// Samples overshoot their range: the design system's spring passes its target
// by about 5.3% of the move (a lift returning to 0 dips to -0.42), and an
// interrupted move goes a little further on the velocity it carries
// (ScalarMotionRange bounds it). Callers clamp values that have a range of
// their own, such as a dim's opacity or a reveal's progress.
struct MotionChannel {
  ScalarMotion track;
  double start_ms = 0, duration_ms = 0;
  MotionCurve curve = MotionCurve::kSettlingSpring;
};
ScalarSample SampleChannel(const MotionChannel&, double now_ms);
bool ChannelMoving(const MotionChannel&, double now_ms);
// A channel's value as an opacity: held to 0 to 1, which a fade carrying a
// velocity could pass.
double SampleOpacity(const MotionChannel&, double now_ms);
// Move toward `to` from what the channel shows at `now_ms`, keeping its
// velocity; a channel already heading to `to` is left alone. A zero duration
// (reduced motion) jumps, and stops a channel that was still moving there.
// `shift` moves the shown value first, for a channel whose frame of reference
// moved under it (a rest position that changed): the value jumps, its velocity
// does not, so the move continues from the place it was drawn.
void RetargetChannel(MotionChannel&, double to, double now_ms,
                     double duration_ms, MotionCurve, double shift = 0);
// Camera coordinates and velocity belong to the exact sampled frame, not the
// later input clock. A native receipt carries this pose back unchanged.
struct MapCameraPose {
  Point position, velocity;
  bool active = false;
  double deadline_ms = 0;
};
// Title-bar motion has its own intent and clock. Keep the exact painted
// phase with the pane so an input receipt can reproduce its clip and hits.
struct HairlinePhase {
  bool open = false;
  double drop = 0;
  bool operator==(const HairlinePhase&) const = default;
};
struct MotionSample {
  Id card = 0, window = 0;
  MotionRole role = MotionRole::kPane;
  Bounds bounds, velocity, content_extent;
  double opacity = 1, opacity_velocity = 0;
  bool interactive = true, frozen = false;
  ContentExtentPolicy content_policy = ContentExtentPolicy::kDestination;
  std::optional<HairlinePhase> hairline = std::nullopt;
  // Preserve the logical viewport and uniformly fit its surface to the slot.
  bool fit_content = false;
};
struct MotionFrame {
  Id generation = 0;
  double time_ms = 0, progress = 1;
  bool animating = false, edit_ready = true, waiting = false;
  std::vector<MotionSample> samples;
  std::vector<Divider> dividers;
  std::optional<MapCameraPose> camera;
  // Shared immutable runtime facts captured with this pose, not whichever
  // configuration happens to be current when it is projected or presented.
  std::shared_ptr<const NativeGeometrySnapshot> native_geometry{};
  std::optional<NativeProjectionContext> native_projection = std::nullopt;
};
struct MotionTrack {
  MotionSample from, to;
  // The opacity's own duration on the ease curve; zero fades over the plan's
  // duration on the Hermite curve. Windows entering or leaving a working set,
  // and a ghost, fade over Policy::motion_fast_ms while their geometry moves
  // over motion_ms.
  double opacity_ms = 0;
};
// Whether a track's rectangle was moving as the track starts. A rectangle moves
// or rests as a whole: the sampler and the paint ranges share this one decision.
bool TrackMoving(const MotionTrack&);
struct SplitMotion {
  Id node = 0;
  ScalarMotion ratio;
  // A side shown under its minimum when the plan starts, as a pane is while a
  // collapse that is carried on or turned back goes on from where it was shown,
  // is not held at its minimum, and neither is a side of a split that leaves.
  bool leading_below_minimum = false, trailing_below_minimum = false;
};
// Ordinary C++ values, executable by either the reference sampler or a native
// animation adapter. Layout snapshots are transient constraint inputs only.
struct MotionPlan {
  Id generation = 0;
  MotionReason reason = MotionReason::kMode;
  MotionConstraint constraint = MotionConstraint::kIndependent;
  MotionCurve curve = MotionCurve::kHermite;
  double start_ms = 0, duration_ms = 0, pixel_scale = 1;
  double map_card_inset = 0;
  double map_gap = 0, map_compact_control_width = 0, map_min_screen_gap = 0;
  std::optional<WindowChromeMetrics> map_window_chrome;
  Bounds viewport;
  Minimum minimum;
  Layout source, target;
  std::vector<MotionTrack> tracks;
  std::optional<Tile> partition;
  // Multitask partitions keep their gutters and inset while they move.
  TileSpacing spacing;
  double divider_hit_outset = 0;
  std::vector<SplitMotion> splits;
  std::vector<Divider> destination_dividers;
  std::vector<Id> affected_cards, required_surfaces;
  bool native_independent = true, waiting = false;
  bool live_map_surfaces = false;
  // The presented start already overlaps, as when a floating Map card drops or
  // returns. Map sampling keeps such tracks on their paths instead of repairing
  // each frame, and frames stay non-editable until they are legal again.
  bool overlapping_start = false;
  // Cards whose window comes from another place and crosses others on purpose,
  // as a pulled-out ghost springs into its card. A crossfade does not pin them
  // to their destination, and Map sampling keeps them on their paths and out of
  // the per-frame neighbour repair, so a window passing or overshooting its
  // neighbours does not push them about.
  std::vector<Id> crossing_cards;
};
// Immutable, self-contained curves for a native compositor. Export excludes
// waiting, collision and moving-partition plans: those need one constrained
// sampler. A stationary partition may export independent opacity tracks.
// No scene, page owner or callback can cross to the compositor thread.
struct IndependentMotionTrack {
  Id generation = 0;
  double start_ms = 0, duration_ms = 0;
  MotionCurve curve = MotionCurve::kHermite;
  MotionTrack track;
  bool fixed_bounds = false, affected = false;
};
std::optional<std::vector<IndependentMotionTrack>> ExportIndependentMotion(
    const MotionPlan&);
MotionSample SampleIndependentMotion(const IndependentMotionTrack&,
                                     double elapsed_ms);
// Renderer-grid pane edges. Keep logical extents, velocities and other
// presentation metadata intact; reject invalid or overflowing geometry.
std::optional<MotionFrame> QuantizeMotionBounds(const MotionFrame&,
                                               double pixels_per_dip);
// The same content geometry serves native retained layers and hit projection.
double MotionTitleHeight(Bounds pane, Mode destination_mode, const Policy&);
Bounds MotionContentBounds(Bounds pane, Mode destination_mode, const Policy&);
Bounds MotionSampleContentBounds(const MotionSample&, Mode destination_mode,
                                 const Policy&);
// The viewport (DIP) every fresh live Map page, or one returning
// from Focus or Multitask, lays out at so that uniform scaling fills its
// card's content `slot` with no
// transparent margin. The page keeps the width it was laid out at (`width` x
// `height`), so its text does not re-wrap, and takes the slot's shape by
// changing only its height. A slot much taller than the page is wide would
// need a page taller than its own longer side; the page then stops at that
// side and narrows instead. An empty slot keeps the page as it is.
// Agent cards are shaped at admission so this gives exactly 1280 x 800.
Bounds MapPageExtent(double width, double height, Bounds slot);
// One value-only geometry path for projection, native chrome curves and input.
// Width-dependent Map control rows are part of the shared presentation policy.
HairlineBar MotionHairlineBar(Bounds pane, const Policy&, bool open, double drop);
HitRegions MotionHitRegions(Bounds pane, Mode destination_mode, const Policy&,
                            const HairlineBar& hairline = {},
                            std::optional<std::size_t> stack_count = std::nullopt);
ResizeCorner MapResizeCornerAt(const HitRegions&, Point, const Policy&);
// Exact axis-aligned rectangles whose union matches MapResizeCornerAt != kNone.
std::vector<Bounds> MapResizeHitRegions(const HitRegions&, const Policy&);
enum MotionProperty : unsigned {
  kMotionBounds = 1, kMotionOpacity = 2, kMotionContentExtent = 4,
  kMotionInteraction = 8, kMotionAdded = 16, kMotionRemoved = 32,
  kMotionHairline = 64
};
struct MotionChange { MotionSample sample; unsigned properties = 0; };
MotionFrame StaticMotionFrame(const Layout&, Bounds, const Policy&,
                               double now_ms);
// `presented_tiles` is the tiles `presented` stands on when it is a frame of a
// partition plan still in flight, so that the plan can go on from the panes that
// plan is collapsing instead of from the room they have left.
MotionPlan BuildMotionPlan(const Layout& source, const MotionFrame& presented,
                            const Layout& target, Bounds viewport,
                            const Policy&, MotionReason, Id generation,
                            double now_ms, const Tile* presented_tiles = nullptr,
                            const MotionFrame* destination_frame = nullptr);
MotionFrame SampleMotionPlan(const MotionPlan&, double now_ms);
// The ratio of every split of the plan's partition `elapsed_ms` into the plan,
// as the sampler places it: on the plan's curve, and held where both sides keep
// their minimums however far the spring would carry it. The ratio of a side
// that appears or vanishes may reach its two ends.
std::map<Id, double> SamplePartitionRatios(const MotionPlan&, double elapsed_ms);
std::vector<MotionChange> DiffMotionFrames(const MotionFrame&,
                                          const MotionFrame&);
// A positive renderer grid admits only exact snapped pane edges, checking
// cover/band bounds on that same grid. Zero keeps continuous geometry strict.
bool ValidatePresentedFrame(const MotionPlan&, const MotionFrame&,
                             double pixels_per_dip = 0);
const char* MotionConstraintName(MotionConstraint);
const char* MotionReasonName(MotionReason);
}  // namespace holodesk::canvas
#endif
