// Copyright 2026 HoloDesk. All rights reserved.
#ifndef HOLODESK_CORE_LAYOUT_NATIVE_PLACEMENT_H_
#define HOLODESK_CORE_LAYOUT_NATIVE_PLACEMENT_H_

#include <array>
#include <map>
#include <span>
#include <string_view>

#include "canvas_core/layout_types.h"
#include "canvas_core/native_window_geometry.h"

namespace holodesk::canvas {

// Signed 24.8 logical coordinates, independent of Wayland and any renderer.
// Keep the integer representation through transport; frame IDs never pass
// through a floating-point number either.
struct PlacementRect {
  std::int32_t x = 0, y = 0, width = 0, height = 0;
  bool operator==(const PlacementRect&) const = default;
};
// Point on a derived card pinned to the declared anchor (holo_canvas.anchor_mode).
enum class NativeAnchorMode : std::uint32_t {
  kTopLeft = 0,
  kTopRight = 1,
  kBottomLeft = 2,
  kBottomRight = 3,
  kCenter = 4,
};
// How the compositor handles native extent for a place_card intent.
enum class NativeSizePolicy : std::uint32_t {
  kFollowNative = 0,
  kRequestExtent = 1,
  kInteractiveDrag = 2,
};
// Dragged card edges bitfield (holo_canvas.resize_edge).
inline constexpr std::uint32_t kResizeEdgeTop = 1;
inline constexpr std::uint32_t kResizeEdgeBottom = 2;
inline constexpr std::uint32_t kResizeEdgeLeft = 4;
inline constexpr std::uint32_t kResizeEdgeRight = 8;
// Terminal outcome of a compositor-driven interactive resize grab.
enum class InteractiveResizeEndReason : std::uint32_t {
  kReleased = 0,
  kCancelled = 1,
  kRefused = 2,
  kSessionLocked = 3,
  kSeatGrab = 4,
  kNativeFullscreen = 5,
  kWindowClosed = 6,
  kUnavailable = 7,
  kLimitsFixed = 8,
  kSessionEnded = 9,
};
struct NativeCardIntent {
  std::string identifier;
  std::int32_t anchor_x = 0, anchor_y = 0;
  NativeAnchorMode anchor_mode = NativeAnchorMode::kTopLeft;
  std::int32_t scale = 256, radius = 0;
  PlacementRect clip;
  std::int32_t stack = 0, opacity = 256;
  NativeSizePolicy size_policy = NativeSizePolicy::kFollowNative;
  std::string preferred_width = "0", preferred_height = "0";
  bool operator==(const NativeCardIntent&) const = default;
};
struct InteractiveResizeStartParams {
  std::string identifier;
  std::uint32_t edges = 0;
  std::int32_t anchor_x = 0, anchor_y = 0;
  NativeAnchorMode anchor_mode = NativeAnchorMode::kTopLeft;
  std::int32_t scale = 256;
  PlacementRect clip;
  std::int32_t radius = 0;
  bool operator==(const InteractiveResizeStartParams&) const = default;
};
struct InteractiveResizeGeometry {
  std::uint32_t sequence = 0;
  NativeExtent applied, target;
  PlacementRect rect;
  std::int32_t pointer_x = 0, pointer_y = 0;
  bool operator==(const InteractiveResizeGeometry&) const = default;
};
struct InteractiveResizeEnd {
  InteractiveResizeEndReason reason = InteractiveResizeEndReason::kRefused;
  NativeExtent final_extent;
  PlacementRect final_rect;
  bool operator==(const InteractiveResizeEnd&) const = default;
};
struct CardGeometryUpdate {
  std::string identifier;
  NativeWindowGeometry geometry;
  PlacementRect rect;
  bool operator==(const CardGeometryUpdate&) const = default;
};
bool ValidNativeIdentifier(std::string_view);
bool ValidResizeEdges(std::uint32_t edges);
bool ValidNativeCardIntent(const NativeCardIntent&);
bool ValidNativeCardIntents(std::span<const NativeCardIntent>,
                            std::size_t max_placements);
std::optional<std::int32_t> PlacementFixed(double);
// Builds declarative placement intents (place_card) for every visible native
// card, selecting kInteractiveDrag for an active compositor grab, kRequestExtent
// for a pending resize intent, and kFollowNative otherwise.
std::optional<std::vector<NativeCardIntent>> ProjectNativeCardIntents(
    const Presentation&, const std::map<Id, std::string>& native_windows,
    std::span<const NativeResizeIntent> resizes,
    Id interactive_resize_window, bool interactive_from_left,
    std::optional<Point> interactive_anchor_dip, Mode mode,
    Bounds viewport_dip, double content_radius_dip, double dip_to_logical,
    std::size_t max_placements);

enum class CanvasLayer : unsigned { kBase = 0, kOverlay = 1 };
struct CanvasFrameTag {
  std::uint64_t session = 0, frame = 0;
  bool operator==(const CanvasFrameTag&) const = default;
};
struct CanvasLayerSource {
  std::uint64_t host = 0, commit = 0;
  bool operator==(const CanvasLayerSource&) const = default;
};
struct CanvasPlacementFrame {
  CanvasFrameTag tag;
  std::uint32_t configuration = 0;
  std::array<CanvasLayerSource, 2> sources;
  std::vector<NativeCardIntent> placements;
};
enum class LayerCommitResult { kCapture, kDiscard, kInvalid };

// Bounded transaction bookkeeping for an exact-commit transport adapter.
// CaptureLayer is called immediately beside the actual layer commit, with
// the source identity that travelled with those pixels. It never selects the
// newest UI pose, borrows a previous overlay or resamples motion on feedback.
// Configure/cancel/discard make late incomplete sources drainable (kDiscard).
// The adapter must drop such a commit rather than issue an untagged commit.
// After both captures, submission may already be irrevocable: cancellation is
// refused and configure retains that frame until its actual terminal result.
class CanvasPlacementLedger {
 public:
  CanvasPlacementLedger();
  ~CanvasPlacementLedger();
  static constexpr std::size_t kMaxPendingFrames = 1024;
  // Caller supplies a process-lifetime unique, increasing session identity,
  // including across replacement ledger objects and Wayland connections.
  bool StartSession(std::uint64_t session, std::uint32_t max_frames, std::uint32_t max_placements);
  void EndSession();
  bool Configure(std::uint32_t serial);
  std::optional<CanvasFrameTag> Begin(
      std::vector<NativeCardIntent>, std::array<CanvasLayerSource, 2>);
  const CanvasPlacementFrame* Pending(CanvasFrameTag) const;
  LayerCommitResult CaptureLayer(CanvasFrameTag, CanvasLayer, CanvasLayerSource);
  bool Presented(CanvasFrameTag);
  bool Discarded(CanvasFrameTag);
  bool Cancel(CanvasFrameTag); // Incomplete captures only; no submission ACK exists.
  const std::optional<CanvasPlacementFrame>& presented() const { return presented_; }
  std::size_t pending() const { return frames_.size(); }
  bool at_capacity() const { return active_ && frames_.size() == capacity_; }
  std::uint64_t session() const { return active_ ? session_ : 0; }
  std::uint32_t configuration() const { return configuration_; }

 private:
  struct PendingFrame {
    CanvasPlacementFrame frame;
    std::array<bool, 2> captured{};
  };
  bool Issued(CanvasFrameTag) const;
  bool Remove(CanvasFrameTag);
  std::uint64_t session_ = 0, last_frame_ = 0;
  std::uint32_t configuration_ = 0, max_placements_ = 0;
  std::size_t capacity_ = 0;
  bool active_ = false, configured_ = false;
  std::map<std::uint64_t, PendingFrame> frames_;
  std::optional<CanvasPlacementFrame> presented_;
};

// Last compositor-confirmed keyboard focus from holo_canvas.focus_changed.
enum class CompositorFocusKind {
  // No focus_changed received yet for this accepted session, or a prior shell
  // confirmation was invalidated by an outbound native focus request.
  kUnknown,
  // Confirmed browser shell focus: focus_changed(seat, "", unavailable=0).
  kShell,
  // Confirmed native card focus: focus_changed(seat, id, unavailable=0).
  kNative,
  // Compositor stock policy owns focus: focus_changed(seat, *, unavailable=1)
  // (lock screen, seat grab, or native fullscreen).
  kUnavailable,
};

struct CompositorFocusState {
  CompositorFocusKind kind = CompositorFocusKind::kUnknown;
  std::string native_id;

  bool operator==(const CompositorFocusState&) const = default;
};

// Classification of the target hit by a Browser user action.
enum class ShellFocusTarget {
  kNone,
  kShell,
  kNativeCardChrome,
};

enum class ShellFocusAction {
  kDoNotSend,
  kSendShellFocus,
};

// Pure decision helper for requesting holo_canvas.focus(seat, "") back to the
// Browser shell.
//
// Rules:
// - Only a Browser user-initiated action (pointer/touch press on Browser shell
//   chrome/empty canvas/web card, or a user-initiated mode exit such as
//   clicking "Map view") may produce kSendShellFocus. Compositor-originated
//   events (focus_changed, native card add/remove, configure, presentation,
//   timers) never initiate a request.
// - Native-card-owned targets (Map/Focus title bar, controls, resize handles,
//   live native view) always produce kDoNotSend.
// - Suppressed ONLY when the last confirmed focus_changed is shell ("",
//   unavailable=0). There is NO sticky "pending" flag across presses: if the
//   compositor ignores a request or answers unavailable=1, the next user press
//   asks again.
// - At most ONE kSendShellFocus per distinct positive user_action_id.
class CanvasShellFocusPolicy {
 public:
  CanvasShellFocusPolicy();
  ~CanvasShellFocusPolicy();

  const CompositorFocusState& compositor_focus() const { return focus_; }
  bool shell_focus_confirmed() const {
    return focus_.kind == CompositorFocusKind::kShell;
  }

  void Reset();
  void ObserveFocusChanged(std::string_view identifier, bool unavailable);
  void NoteNativeFocusRequested();
  void NoteNativeWindowClosed(std::string_view identifier);
  ShellFocusAction Evaluate(ShellFocusTarget target,
                            bool user_initiated,
                            std::uint64_t user_action_id) const;
  void RecordSent(std::uint64_t user_action_id);
  ShellFocusAction Decide(ShellFocusTarget target,
                          bool user_initiated,
                          std::uint64_t user_action_id);

 private:
  CompositorFocusState focus_;
  std::uint64_t last_sent_action_id_ = 0;
};
}  // namespace holodesk::canvas
#endif
