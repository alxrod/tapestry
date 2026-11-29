// Copyright 2026 HoloDesk. All rights reserved.
#ifndef HOLODESK_CORE_LAYOUT_NATIVE_WINDOW_GEOMETRY_H_
#define HOLODESK_CORE_LAYOUT_NATIVE_WINDOW_GEOMETRY_H_

#include "canvas_core/layout_types.h"
#include <set>
#include <span>

namespace holodesk::canvas {
struct NativeExtent {
  double width = 0, height = 0;
  bool operator==(const NativeExtent&) const = default;
};

// One applied-state observation, in native logical units before canvas zoom.
// An observed extent may be outside newly changed limits; it is still a valid
// observation, but it cannot be presented until reconciled. Zero min is unset;
// zero max is unbounded. No saved layout, thumbnail or resize intent authors it.
struct NativeWindowGeometry {
  bool available = false;
  NativeExtent extent, minimum, maximum;
  bool operator==(const NativeWindowGeometry&) const = default;
};
struct NativeWindowConstraint {
  NativeWindowGeometry geometry;
  double logical_to_world = 1;
  bool operator==(const NativeWindowConstraint&) const = default;
};
struct NativeResizeAxes {
  bool width = false, height = false;
  bool operator==(const NativeResizeAxes&) const = default;
};
struct NativeResize {
  NativeExtent requested;
  Bounds body_world;
};
struct NativeGeometryEpoch {
  std::uint64_t session = 0;
  std::uint32_t configuration = 0;
  bool operator==(const NativeGeometryEpoch&) const = default;
};
struct NativeResizeIntent {
  Id window = 0;
  std::uint64_t sequence = 0;
  NativeGeometryEpoch epoch;
  NativeResize resize;
  bool dispatched = false;
  bool from_left = false;
};
struct NativeGeometrySnapshot {
  NativeGeometryEpoch epoch;
  std::set<Id> windows;
  std::map<Id, NativeWindowConstraint> observations;
  double dip_to_logical = 1;
};
struct NativeProjectionContext {
  Mode mode = Mode::kMap;
  Bounds viewport;
  double world_to_dip = 1;
  bool operator==(const NativeProjectionContext&) const = default;
};

// Runtime facts and unsent resize intentions, independent of the engine or
// toolkit. Membership comes from the live native-window binding; a missing
// observation never turns a native window into a web card. End drops every
// observation but keeps that membership until the actual window retires.
class NativeGeometryState {
 public:
  NativeGeometryState();
  ~NativeGeometryState();
  NativeGeometryState(const NativeGeometryState&);
  NativeGeometryState& operator=(const NativeGeometryState&);
  NativeGeometryState(NativeGeometryState&&) noexcept;
  NativeGeometryState& operator=(NativeGeometryState&&) noexcept;
  bool Track(Id window);
  void Retire(Id window);
  bool IsNative(Id window) const { return native_.contains(window); }
  bool Publish(NativeGeometryEpoch, std::map<Id, NativeWindowConstraint>);
  // Geometry can be published before foreign enumeration resolves its core
  // identity. Bind adds that mapping at the SAME epoch; it cannot revise a
  // previously resolved observation without a new publication barrier.
  bool Bind(NativeGeometryEpoch, Id window, NativeWindowConstraint);
  // Asynchronous card_geometry observation on the SAME epoch without
  // bumping configure.serial.
  bool UpdateObservation(NativeGeometryEpoch, Id window, NativeWindowConstraint);
  // Marks an intent request_extent consumed once sent in place_card so it is
  // not re-sent on subsequent frames while allowing future distinct requests.
  bool ConsumeIntent(Id window, std::uint64_t sequence);
  bool RestoreIntent(Id window, std::uint64_t sequence);
  void End();
  NativeGeometryEpoch epoch() const { return epoch_; }
  NativeGeometrySnapshot Snapshot(double dip_to_logical) const;
  std::optional<NativeWindowConstraint> Constraint(Id window) const;
  std::optional<NativeResize> Request(
      Id window, Bounds before_world, Bounds desired_world, bool from_left = false);
  std::vector<NativeResizeIntent> Pending() const;
  // Includes sent requests awaiting a later observation; Pending is unsent only.
  bool HasResizeIntent(Id window) const { return intents_.contains(window); }
  void DiscardPending(Id window);
  void DiscardIntent(Id window) { intents_.erase(window); }
  void ClearIntents() { intents_.clear(); }

 private:
  bool active_ = false;
  NativeGeometryEpoch epoch_;
  std::uint64_t sequence_ = 0;
  std::set<Id> native_;
  std::map<Id, NativeWindowConstraint> observations_;
  std::map<Id, NativeResizeIntent> intents_;
};

bool ValidNativeGeometry(const NativeWindowGeometry&);
bool NativeExtentWithinLimits(const NativeWindowGeometry&, NativeExtent);
NativeResizeAxes NativeResizableAxes(const NativeWindowGeometry&);

// Both user and automatic requests go through this clamp, in native logical
// units, before camera zoom. A nonpositive request with no positive app minimum
// refuses rather than inventing a minimum. The result is an intent, not an
// observation or permission to display it before the app applies a new size.
std::optional<NativeResize> ClampNativeResize(
    const NativeWindowConstraint&, Bounds before_world, Bounds desired_world,
    bool from_left = false);

// Resolve the current legal body without clamping/relabeling an observation.
std::optional<Bounds> ObservedNativeBody(const NativeWindowConstraint&, Point origin_world);

// Adopt the app body at its observed extent. The explicit unit conversion
// precedes zoom, and scale is quantized before either dimension. The header
// sits outside the body; opening the Multitask bar changes only foreground
// chrome, never the body origin, extent or clip.
std::optional<PresentedCard> ResolveNativeCard(
    PresentedCard, const NativeWindowConstraint&, Mode, const Policy&,
    double world_to_dip, double dip_to_logical);
// Input and paint share the same disjoint clipping rectangles. The result is
// atomic: exceeding the bounded fragment budget leaves the scene untouched.
bool ResolveNativeChromeOverlays(std::span<PresentedCard>, Bounds viewport,
                                 std::size_t max_fragments = 4096,
                                 const Policy& policy = {});
bool NativeChromeOverlayHit(const PresentedCard&, Point);
bool NativeChromeOverlayIntersects(const PresentedCard&, Bounds);
bool NativeChromeInputHit(const PresentedCard&, Point);
bool NativeChromeInputIntersects(const PresentedCard&, Bounds);
// Disjoint, visible, unoccluded Map corner resize input rectangles for an
// interactive native card, in screen DIPs. Empty outside resizable Map cards.
std::vector<Bounds> NativeResizeInputClips(const PresentedCard&);

// Exact round-to-nearest, ties-to-even of native binary64 * scale_raw. Unlike
// rounding an intermediate floating product, this preserves fractional app
// endpoints exactly. Rejects nonpositive/unrepresentable signed 24.8 extents.
std::optional<std::int32_t> ProjectNativeDimension(double native, std::int32_t scale_raw);
// Lossless binary64 JSON decimal syntax (<= 32 ASCII bytes, nonnegative, no
// negative zero or leading zeroes) shared by window_geometry / card_geometry /
// place_card preferred dimensions.
std::string FormatNativeDecimal(double value);
std::optional<double> ParseNativeDecimal(std::string_view text);
}  // namespace holodesk::canvas
#endif
