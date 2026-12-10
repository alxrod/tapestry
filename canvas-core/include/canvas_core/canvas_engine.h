#ifndef HOLODESK_CORE_LAYOUT_CANVAS_ENGINE_H_
#define HOLODESK_CORE_LAYOUT_CANVAS_ENGINE_H_
#include "canvas_core/input_reducer.h"
#include "canvas_core/map_camera.h"
#include "canvas_core/native_placement.h"
#include "canvas_core/surface_policy.h"

#include <array>
#include <cmath>
#include <map>
#include <set>
#include <utility>
namespace holodesk::canvas {
enum class Action {
  kMap,
  kFocus,
  kReturn,
  kTileAll,
  kNew,
  kChild,
  kBackgroundChild,
  kClose,
  kNextStack,
  kUndo,
  kRedo,
  kSave,
  kLoad,
  kToggleMotion,
  kNavigate,
  kUnlink,
  // Spread the active card's stack, or gather an open spread.
  kStackSpread,
  // Divide the active Multitask stack's pane into one pane per window.
  kTileStack
};
// Keyboard input to an open (or, for kToggle, openable) stack spread.
enum class SpreadKey { kToggle, kPrevious, kNext, kPromote, kGather };
enum class EffectKind { kCreateWindow, kCloseWindow, kSave, kLoad, kNavigate, kUndo, kRedo };
enum class HistoryOwner { kEngine, kWorkspace };
// Where wheel deltas come from. A mouse wheel moves in notches; a trackpad's
// fingers move in precise fractions of one. Only precise scrolling continues
// after the fingers lift (ScrollLifted), and only where the platform sends no
// momentum of its own.
enum class WheelSource { kNotched, kPrecise };
struct Effect {
  EffectKind kind;
  Id window = 0;
  bool background = false;
};
struct NativeFramePreparation {
  NativeFramePreparation();
  ~NativeFramePreparation();
  NativeFramePreparation(const NativeFramePreparation&);
  NativeFramePreparation& operator=(const NativeFramePreparation&);
  NativeFramePreparation(NativeFramePreparation&&) noexcept;
  NativeFramePreparation& operator=(NativeFramePreparation&&) noexcept;
  // Observed pose (always at applied native extents, preserving interactive
  // chrome and edit readiness) alongside any live pending resize intents.
  MotionFrame frame;
  Presentation presentation;
  std::vector<NativeResizeIntent> resizes;
};
class CanvasEngine {
 public:
  explicit CanvasEngine(Layout layout, Policy policy = {},
                        HistoryOwner history = HistoryOwner::kEngine);
  ~CanvasEngine();
  CanvasEngine(const CanvasEngine&);
  CanvasEngine& operator=(const CanvasEngine&);
  CanvasEngine(CanvasEngine&&) noexcept;
  CanvasEngine& operator=(CanvasEngine&&) noexcept;
  const Layout& layout() const { return layout_; }
  const Gesture& gesture() const { return gesture_; }
  const Policy& policy() const { return policy_; }
  const SurfacePolicy& surface_policy() const { return surfaces_; }
  SurfacePolicy& surface_policy() { return surfaces_; }
  const std::string& notice() const { return notice_; }
  Bounds viewport() const { return viewport_; }
  bool viewport_feasible() const { return viewport_feasible_; }
  bool animating(double now) const {
    return motion_.waiting || now < motion_.start_ms + motion_.duration_ms ||
           vertical_returning_ || wheel_last_ms_ >= 0 ||
           (glide_ && now < glide_->start_ms + glide_->duration_ms) ||
           PresentationMoving(now);
  }
  const MotionPlan& motion_plan() const { return motion_; }
  // Only the native binding supplies these live runtime facts. They are never
  // restored from a workspace or inferred from a page title/app identifier.
  bool TrackNativeWindow(Id window);
  bool PublishNativeGeometry(NativeGeometryEpoch,
      std::map<Id, NativeWindowConstraint>, double dip_to_logical);
  // Every native card back to its window's observed size (extent times logical_to_world), its
  // neighbours repaired around it, as a publication of changed sizes does for the windows that
  // changed. A card something other than an observation resized, or whose earlier fit was
  // refused, gets its window's size again. False while a native card still doesn't match: the
  // fit was refused (notice() says why) or a gesture holds the layout.
  bool RefitNativeCards();
  bool BindNativeGeometry(NativeGeometryEpoch, Id window, NativeWindowConstraint);
  // Asynchronous card_geometry observation on the same configure epoch without
  // bumping configure.serial or blocking on a match frame.
  bool UpdateNativeWindowGeometry(NativeGeometryEpoch, Id window,
                                  NativeWindowConstraint);
  void EndNativeGeometry();
  // Compositor-driven interactive resize hand-over state.
  struct InteractiveNativeResize {
    Id window = 0;
    Id card = 0;
    bool from_left = false;
    bool started = false;
    Point anchor_dip;
    Layout before;
    Layout committed_before;
    NativeExtent applied_extent;
    std::optional<Bounds> live_body_dip;
    std::optional<Point> pointer_dip;
    std::uint32_t last_sequence = 0;
  };
  bool BeginInteractiveNativeResize(Id window, bool from_left, Point anchor_dip);
  bool OnInteractiveNativeResizeStarted(Id window, NativeExtent extent,
                                        Bounds body_dip);
  bool OnInteractiveNativeResizeGeometry(Id window,
                                         const InteractiveResizeGeometry&,
                                         Bounds body_dip, Point pointer_dip);
  bool OnInteractiveNativeResizeEnded(Id window, const InteractiveResizeEnd&,
                                      double now);
  // Native cards expose corner resize handles only when the compositor
  // supports intent placement and interactive resize (interface version 2).
  void SetNativeInteractiveResizeSupported(bool supported) {
    native_interactive_resize_supported_ = supported;
  }
  bool HasActiveInteractiveNativeResize() const {
    return interactive_native_resize_.has_value();
  }
  const std::optional<InteractiveNativeResize>& interactive_native_resize()
      const {
    return interactive_native_resize_;
  }
  bool ConsumeNativeResizeIntent(Id window, std::uint64_t sequence);
  bool RestoreNativeResizeIntent(Id window, std::uint64_t sequence);
  // Current runtime eligibility, including geometry loss and a failed re-fit.
  // A captured presentation never grants input after its native state ends.
  bool WindowInputReady(Id window) const;
  bool NativeWindowNeedsRefit(Id window) const { return native_refit_.contains(window); }
  const NativeGeometryState& native_geometry() const { return native_geometry_; }
  // Observed pose plus all live pending native resize intents for declarative
  // intent placement; the transport consumes emitted intents on submission.
  std::optional<NativeFramePreparation> PrepareNativeFrame(double now) const;
  MotionFrame Present(double now) const;
  // The settled scene, including the logical viewports of live pages just
  // returned from Multitask. Adapters use it for capture and native handoffs.
  MotionFrame DestinationFrame(double now) const;
  // Only a settled Map explains a missing sample, after its one render failed.
  // Focus, Multitask and frames of a transition between modes never do; they
  // show the page surface while a page loads or prepares.
  bool ExplainsMissingPreview(Id window, double now) const;
  // Update live Map visibility on each frame. In the retained lab path,
  // samples start after Map has settled (no gesture or
  // motion), queued sample captures start for windows on screen; repeated
  // resizes before then capture once, at the final size.
  void UpdateMapSurfaces(double now);
  // Observe logical core geometry rendered on the supplied grid. Zero keeps
  // continuous geometry. Validate logical constraints before quantizing the
  // stored physical pose used for interruption and endpoint acknowledgement.
  bool ObservePresentation(const MotionFrame&, double pixels_per_dip = 0);
  // The adapter has resolved an actual submitted pose and orders its receipts.
  // A newer reference submission may intentionally materialize an older curve
  // sample after native cancellation; receipt order decides which pose is seen.
  bool ObservePresentationReceipt(const MotionFrame&, Id receipt,
                                  double pixels_per_dip = 0);
  bool CompleteMotion(Id generation, double now);
  std::optional<CameraMotion> camera_motion() const;
  // Native scene clocks advance camera state without reconciling page hosts,
  // surface handoffs or gesture timers on every animation frame.
  void AdvanceCamera(double now);
  // The host and its native HUD are one metrics observation. Repeating it
  // across mode changes must not cancel the core's in-flight transition.
  // map_hud is the native Map HUD, drawn above windows. Map ignores presses
  // on it; it reserves no canvas space.
  void SetViewport(Bounds host, double now, Bounds map_hud = {});
  // Native hover, keyboard focus and a window menu can each hold the bar open.
  void PointerLeave(double now);
  void FocusPane(Id window, double now);
  void OpenWindowMenu(Id window, double now);
  // A compositor fade can hold an installed title-bar clip while this is
  // true. A new bar intent or a different applied phase needs a Views frame.
  bool CanHoldHairlinePose(const MotionFrame& applied, double now) const;
  void Perform(Action, double now);
  // Apply the system preference without routing it through a user gesture.
  void SetReducedMotion(bool reduced, double now);
  // Native controls target the presented top's stable identity. An obsolete
  // title cannot activate/close whichever other page has since replaced it.
  bool PerformForWindow(Id window, Action, double now);
  // Reveal an independently selected native owner. Promote its stack member,
  // preserve an existing Multitask pane, and focus a Map or unselected card.
  // This records no independent undo checkpoint or native lifecycle effect.
  bool RevealWindow(Id window, double now);
  // In Map, promote the exact window and center its card from the shown
  // camera pose without leaving Map or recording an undo checkpoint.
  // Outside Map, use the normal RevealWindow behavior.
  bool FrameWindow(Id window, double now);
  // Explicit native commands target windows, including covered stack members.
  // An invalid or infeasible selection leaves the interaction untouched.
  bool TileWindows(const std::vector<Id>& windows, double now);
  // Keyboard resize is a value intent, sharing the pointer resize algorithm.
  // Hidden stack members and non-Map layouts cannot resize a different owner.
  bool ResizeWindowByKeyboard(Id window, Point world_delta, double now);
  // Native keyboard focus on a Multitask divider; zero clears it. A focused
  // divider's readout is presented; focus never changes the layout.
  void FocusDivider(Id node) { focused_divider_ = node; }
  Id focused_divider() const { return focused_divider_; }
  // A focused divider's arrow key moves its leading side by `delta` DIP
  // (the adapter passes the policy's key steps) within minimums, as one
  // undoable edit that also authors Map.
  bool MoveDividerByKeyboard(Id node, double delta, double now);
  // An explicit native placement: the card holding `window` takes `desired`
  // Map bounds, raised to the Map minimum and kept in the band, and its
  // neighbours make room as for a drop. Every mode keeps Map geometry, so this
  // works from any of them. Linked cards and live gestures refuse.
  bool PlaceMapWindow(Id window, Bounds desired, double now);
  // Pointer buttons: 1 primary, 2 middle, 3 secondary. In Map a primary drag
  // on empty canvas draws the selection rectangle and a middle drag anywhere
  // pans; a secondary press is the platform's right click and claims nothing.
  // Returns whether the canvas claims the press: a presented window, even one
  // ignored while its motion is not editable, a canvas control or gesture.
  // Hosts must report a claimed press as handled even when it changed nothing:
  // toolkits keep a double-click only for the handler of its first press.
  // A host that draws stack overlays separately from pane motion can supply
  // the geometry installed in its overlay for this press.
  bool PointerDown(Point, int button, int clicks, double now,
                   const Presentation* installed_overlay = nullptr);
  void PointerMove(Point, double now);
  void PointerUp(Point, int button, double now);
  // Whether the press in progress came from a mouse, whose primary drag over
  // the bare ground or a Map window's body pans the Map; a trackpad's draws
  // the selection rectangle. Hosts learn the device just after the press, so
  // this changes only a press that has not moved yet.
  void SetPrimaryDragPans(bool pans);
  // Deltas are in wheel notches. Any wheel input stops a camera glide where
  // it is presented.
  void Wheel(double dx, double dy, double now,
             WheelSource source = WheelSource::kNotched);
  // The fingers left the trackpad after precise scrolling, on a platform that
  // sends no momentum of its own. Map continues the scroll's horizontal
  // velocity, measured from its recent precise deltas, with exponential decay
  // (map_camera.h). A slow scroll, or one that rested before the lift, stops
  // where it is; so does anything but a Map pan. Returns whether a
  // continuation started.
  bool ScrollLifted(double now);
  // The fingers touched the trackpad again: a continuation stops where it is
  // presented. Wheel input, a press and a key press stop it too. Returns
  // whether one stopped.
  bool ScrollHeld(double now);
  void Tick(double now);
  void Cancel(double now = -1);
  void Deactivate(double now = -1);
  // `map_key` is whether this is the configured Map key (right Command by
  // default on a Mac); `other_modifier` whether any other modifier is held.
  void Key(bool map_key, bool down, bool repeat, bool other_modifier,
           double now);
  void AdmitWindow(Id window, Id opener, bool background, double now);
  void ClosedWindow(Id window, bool approved, double now);
  bool Replace(Layout, double now);
  // Adopt an accepted workspace/history observation without invalidating the
  // retained pixels or document generations of surviving page owners.
  bool ObserveLayout(Layout, double now, MotionReason);
  // Reconcile a complete, verified native-owner set into a newer interaction
  // draft. Geometry/topology of surviving owners stay with the draft; this is
  // not an acknowledgement of a submitted layout or a history replacement.
  // The adapter must reject stale/incomplete observations before calling.
  bool ObserveMembership(const Layout&, double now);
  Presentation Project(double now) const;
  Presentation ProjectFrame(const MotionFrame&, bool include_native_offscreen = false) const;
  Id active_window() const;
  bool stack_spread_open() const { return spread_card_ != 0; }
  // Whether no spread motion is kept: a settled gather, or a stack that has
  // gone, leaves no offsets, lifts, faces or basis behind.
  bool spread_motion_idle_for_testing() const {
    return spreads_shown_.empty() && spread_offsets_.empty() && lifts_.empty() &&
           faces_.empty() && spread_scrolls_.empty() && !lifted_;
  }
  // Space toggles the active card's spread, Up and Down (kPrevious, kNext)
  // move its highlight, Return (kPromote) promotes the highlighted member and
  // Escape (kGather) gathers it. Returns whether the key was used.
  bool StackSpreadKey(SpreadKey, double now);
  // The adapter's eligibility value per window, replaced whenever native
  // membership changes. Map merges and Multitask stack-onto drops that
  // would mix values are refused; a centre swap moves complete stacks, each
  // of which must have one known context. In-flight drags recheck targets.
  void SetStackContexts(StackContexts contexts, double now);
  const StackContexts& stack_contexts() const { return stack_contexts_; }
  std::vector<Effect> TakeEffects();
  void SetNotice(std::string message) { notice_ = std::move(message); }

 private:
  // Presentation-only motion (spread offsets and lifts) is retargeted whenever
  // an input method returns, however it returns. Input methods call one
  // another, so only the outermost guard retargets, at its own time and on
  // the state the whole input left.
  // The guard keeps no pointer or reference field (Chromium's raw_ptr plugin
  // rejects those); its action captures the engine.
  template <typename Action>
  class ScopeExit {
   public:
    explicit ScopeExit(Action action) : action_(std::move(action)) {}
    ~ScopeExit() { action_(); }
    ScopeExit(const ScopeExit&) = delete;
    ScopeExit& operator=(const ScopeExit&) = delete;
   private:
    Action action_;
  };
  [[nodiscard]] auto SyncOnReturn(double now) {
    ++sync_depth_;
    return ScopeExit([this, now] {
      if (--sync_depth_ == 0 && std::isfinite(now)) SyncPresentationMotion(now);
    });
  }
  // What decides where a stack's members rest: the card, whether its spread is
  // open, its order, its scroll, the mode and viewport it is laid out in, and
  // whether a linked partner sits flush below it (no room for edges).
  struct SpreadBasis {
    Id card = 0;
    bool open = false;
    std::vector<Id> order;
    double scroll = 0;
    Mode mode = Mode::kMap;
    Bounds viewport;
    bool flush = false;
    Id generation = 0;
    struct PromotionWait {
      Id generation;
      double time_ms;
    };
    std::optional<PromotionWait> promotion_wait = std::nullopt;

    double SampleTime(double now) const {
      return promotion_wait ? promotion_wait->time_ms : now;
    }
  };
  // The presented copy of `card` a spread anchors on: the live one, or while
  // only the copy fading out is visible (the first frame of a crossfade) that.
  static const PresentedCard* SpreadAnchor(const std::vector<PresentedCard>&, Id card);
  // The basis the engine is in now, for `card` with `open` as its spread.
  SpreadBasis CurrentBasis(const Card&, bool open) const;
  // Rest frames of a stack's members: the cascade while spread, tucked behind
  // the top window otherwise, for the card presented at `pane`.
  std::map<Id, Bounds> SpreadRest(const SpreadBasis&, Bounds pane) const;
  double ShownScroll(Id card, double now) const;
  StackSpread PresentSpread(const Card&, const PresentedCard&, bool open,
                            double now) const;
  void ScrubSpread(const StackSpread&, Point, double now);
  // Retarget spread offsets and lifts, and the fades (dims, the drop target,
  // the stack-onto edge, the ghost's outline) after input changed the state
  // they follow. Idempotent.
  void SyncPresentationMotion(double now);
  struct PaneBar {
    bool wanted = false;
    std::optional<double> deadline;
    MotionChannel drop;
  };
  MotionChannel PaneBarDropAt(const PaneBar&, double now) const;
  HairlinePhase PaneBarPhase(Id card, double now) const;
  bool PaneBarsMoving(double now) const;
  void SyncPaneBars(double now);
  Drop PreviewDragDrop(double now) const;
  void SyncSpreadMotion(double now);
  void SyncFadeMotion(double now);
  // Whether a spread's offsets, lifts or faces are moving, or any presentation
  // value at all is.
  bool SpreadMoving(double now) const;
  bool StackMoving(const SpreadBasis&, double now) const;
  bool PresentationMoving(double now) const;
  // A card's dim target: opacity-dimmed while a spread, a pick, a divider drag
  // or a title drag leaves it alone, else full strength; and its dim's opacity
  // now, clamped to a valid one.
  double DimTarget(Id card) const;
  double Dim(Id card, double now) const;
  static SelectionOutcome OutcomeForSelection(const Gesture&);
  void RetargetSelectionPreview(double now);
  // The drop a gesture shows: a feasible one, named by a title drag, a
  // pulled-out member or a Map move.
  Drop ShownDrop() const;
  Bounds DropTargetBox(const Drop&) const;
  // The drag ghost with the pointer at `p`: the DragGhost card's miniature.
  Bounds GhostAt(Point p) const;
  // Whether a title drag or a pulled-out member shows its ghost.
  bool Ghosting() const;
  // `partition` is the tiles that `frame` stands on while a partition plan is in
  // flight, so the next plan can go on from the panes it is still collapsing.
  struct MotionStart { Layout layout; MotionFrame frame; bool presented = false;
                       std::optional<Tile> partition; };
  struct PendingMotionOrigin { Id generation; MotionStart start; };
  MotionStart CaptureMotion(double now) const;
  void StartMotion(const MotionStart&, MotionReason, double now);
  void AdvanceMotion(double now);
  void EndMotionEarly();
  bool ObservePresentedFrame(const MotionFrame&, double pixels_per_dip, Id receipt);
  bool MaterializeMotion(double now);
  void ChangeMode(Mode, double now, const MotionStart* before = nullptr,
                  MotionReason reason = MotionReason::kMode);
  void Remember(const Layout&);
  void Reconcile(bool cancelled_native_gesture = false);
  void RefreshStackTilingOffers();
  // Surfaces follow the layout and the Map window under a resize gesture.
  void ReconcileSurfaces(bool retry_unavailable = true);
  void UpdateDockHold(double now);
  // The current layout with a floating Map move placed where it is held.
  Layout FloatingMap(const Gesture&) const;
  void EnsureMapCameraPlan(double now);
  void BeginVerticalReturn(double now);
  void BeginHorizontalGlide(double now);
  // End the vertical return, its wheel hold and the horizontal glide where
  // the camera now is. Callers place the camera first when it was presented.
  void StopCameraPan();
  // End a trackpad scroll's continuation where it is presented. Other glides
  // keep their own interruption rules.
  bool StopScrollInertia(double now);
  void ToggleStackSpread(Id card, double now);
  WindowTilingResult TileStackLayout(const Layout&, Id card) const;
  bool PerformTileStack(Id window, double now);
  // The eligible Map card whose screen-space title bar holds the pointer.
  Drop PreviewMapMerge(Id source, Point) const;
  // Commit a Multitask split's leading extent, clamped to minimums, with its
  // Map projection: one history transaction that undoes to `committed`, the
  // layout as it stood before any in-flight motion was frozen at its drawn
  // pose.
  bool CommitDividerExtent(Id node, double extent, const Layout& committed,
                           double now);
  void ProjectDividerResize(Layout& draft, const Layout& before, Axis);
  void PruneWindow(Layout&, Id);
  void RestoreHistory(std::vector<Layout>&, std::vector<Layout>&, double now);
  struct MapPageShape {
    Id card;
    double slot_width, slot_height;
    Bounds extent;
  };
  MotionFrame FrameForLayout(const Layout&, double now) const;
  void CaptureNativeGeometry(MotionFrame&, Mode) const;
  void RefreshNativeGeometry();
  Presentation ProjectInputFrame(const MotionFrame&) const;
  Presentation ProjectFrameImpl(const MotionFrame&, bool include_native_offscreen,
                                bool include_native_input_barriers) const;
  bool StaleNativeInputHit(const Presentation&, Point) const;
  bool NativeGestureActive() const;
  bool FinishNativeGesture(bool cancelled);
  void AdoptSingleNativeObservation(Id window,
                                    const NativeGeometrySnapshot& before);
  void AdoptNativeExtents(const std::set<Id>* targets = nullptr);
  void ReconcileNativeResizeIntents(const std::set<Id>& baseline = {},
                                   const std::set<Id>& refresh = {});
  std::optional<Layout> ResizeNativeMapWindow(const Layout&, Id card,
      Point delta, bool from_left);
  std::optional<Layout> PlaceNativeMapWindow(const Layout&, Id card, Bounds,
      bool from_left = false);
  std::vector<Id> NativeWindows() const;
  std::string ValidateRuntimeLayout(const Layout&) const;
  Layout layout_;
  NativeGeometryState native_geometry_;
  // Only failed idle/live-resize fits withhold input and new placement.
  std::set<Id> native_refit_;
  // Observation baseline by window, not card, from the first publish during a
  // non-resize gesture. Rendering stays on the draft; no hide queue is built.
  std::shared_ptr<const NativeGeometrySnapshot> native_gesture_observations_;
  // PointerUp may reconcile after clearing gesture_ but before its transaction
  // is complete. Keep idle adoption suppressed until the outer commit returns.
  unsigned native_refit_hold_depth_ = 0;
  // Exact bodies from the last accepted complete presentation. An omitted
  // placement expires on the next accepted presentation, never on a timer.
  std::map<Id, PresentedCard> native_input_barriers_;
  double native_dip_to_logical_ = 1;
  std::shared_ptr<const NativeGeometrySnapshot> native_snapshot_;
  // Authored preferences are not app observations. Remember which automatic
  // size was considered so an alternate/ignored app response cannot trigger
  // another configure just because Reconcile runs again.
  std::map<Id, NativeExtent> native_size_preferences_;
  bool native_interactive_resize_supported_ = false;
  std::optional<InteractiveNativeResize> interactive_native_resize_;
  struct DividerResizeReference {
    Layout layout, accepted;
    Axis axis;
    Bounds host;
  };
  std::optional<DividerResizeReference> divider_resize_reference_;
  // Presentation state only. Restoring a Map workspace starts at its authored
  // size; a move can carry the old viewport, while a resize supersedes it.
  std::map<Id, MapPageShape> map_page_shapes_;
  Policy policy_;
  HistoryOwner history_owner_;
  Bounds host_viewport_{0, 0, 1000, 720};
  Bounds map_hud_;
  Bounds viewport_{0, 0, 1000, 720};
  bool viewport_feasible_ = true;
  Gesture gesture_;
  MotionPlan motion_;
  Id motion_generation_ = 0;
  bool motion_surfaces_reconciled_ = false;
  std::optional<MotionFrame> observed_frame_;
  // A queued replacement has no observed frame of its own yet. Preserve its
  // physical source across further replacements, without acknowledging it as
  // a frame from the new generation or advancing it with a wall clock.
  std::optional<PendingMotionOrigin> pending_motion_origin_;
  double observed_pixel_scale_ = 0;
  Id observed_receipt_ = 0;
  double last_input_ms_ = 0;
  SurfacePolicy surfaces_;
  CommandTap tap_;
  std::vector<Layout> undo_, redo_;
  std::vector<Effect> effects_;
  std::string notice_;
  double previous_tick_ = 0;
  double vertical_return_from_ = 0, vertical_return_start_ = 0,
         wheel_last_ms_ = -1;
  bool vertical_returning_ = false;
  Id vertical_generation_ = 0;
  MapPanVelocity pan_velocity_;
  // Precise scrolling's pointer-equivalent travel in screen DIPs, sampled for
  // the velocity a lift-off continues. Any other input clears it.
  MapPanVelocity scroll_velocity_;
  double scroll_travel_ = 0;
  std::optional<CameraGlide> glide_;
  Id spread_card_ = 0, spread_highlight_ = 0;
  // Spread motion (approved November 3, 2026): a member's frame is its rest
  // frame plus an offset (x, y, width, height) springing to zero, so opening,
  // gathering and promoting retarget from what is shown. The hovered or
  // keyboard-highlighted member lifts on its own channel.
  std::map<Id, SpreadBasis> spreads_shown_;
  std::map<Id, std::array<MotionChannel, 4>> spread_offsets_;
  std::map<Id, MotionChannel> lifts_;
  std::map<Id, MotionChannel> spread_scrolls_;
  Id lifted_ = 0;
  // A face fades in as the spread opens and is hidden at once as it tucks.
  std::map<Id, MotionChannel> faces_;
  // Fades, on the ease curve over motion_fast_ms (approved November 3, 2026):
  // each card's dim; the drop target's rectangle, which slides between targets
  // and fades in where it first appears; the stack-onto target's preview edge;
  // and the ghost's outline over a target that takes it.
  std::map<Id, MotionChannel> dims_;
  std::map<Id, std::array<MotionChannel, 4>> selection_preview_channels_;
  std::array<MotionChannel, 4> drop_slide_;
  std::array<MotionChannel, 4> drop_target_slide_;
  MotionChannel drop_appear_, drop_reveal_, ghost_outline_;
  bool drop_shown_ = false, ghosting_ = false;
  Id drop_card_ = 0, drop_reveal_card_ = 0;
  DropZone drop_zone_ = DropZone::kNone;
  int sync_depth_ = 0;
  StackContexts stack_contexts_;
  Id focused_divider_ = 0;
  // The divider whose last press released without moving. A host-counted
  // double-click pairs only with it; any other press clears it.
  Id divider_click_ = 0;
  double spread_scroll_ = 0;
  Id spread_generation_ = 0;
  // Feasibility for each offered Multitask stack, refreshed by Reconcile.
  std::map<Id, bool> stack_tilings_;
  std::map<Id, PaneBar> pane_bars_;
  std::optional<Point> pane_pointer_;
  Id focused_pane_window_ = 0, menu_pane_window_ = 0;
};
}  // namespace holodesk::canvas
#endif
