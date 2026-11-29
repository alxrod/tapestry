// Copyright 2026 HoloDesk. All rights reserved.
#ifndef HOLODESK_CORE_LAYOUT_MOTION_LAYER_H_
#define HOLODESK_CORE_LAYOUT_MOTION_LAYER_H_

#include "canvas_core/motion_plan.h"
#include <span>

namespace holodesk::canvas {
// Shared reference/native visibility. A binding may omit an offscreen pane.
bool MotionSampleVisible(const MotionSample&, Bounds viewport);
// A valid scene revealing another identity needs one actor-binding transaction,
// not a failed-generation fallback. Invalid geometry/identities stay failures.
// This performs no allocations and never changes a frame or a bound actor.
enum class MotionActorCoverage { kComplete, kNeedsBinding, kInvalid };
MotionActorCoverage ClassifyMotionActorCoverage(const MotionFrame&,
    std::span<const MotionSample> bound_actors, Bounds viewport);
bool CoversVisibleMotionSamples(const MotionFrame&,
    std::span<const MotionSample> bound_actors, Bounds viewport);
// Original native chrome can keep its own child layers. Each child consumes
// the same global core rectangles, then compensates for its animated parent;
// adapters do not approximate control positions by scaling a whole title bar.
enum class MotionRectangle { kPane, kContent, kTitle, kLights, kIdentity,
                             kBack, kForward, kStack, kMenu, kResizeBand };
// One transparent native handle View spans both corner targets. The interior
// remains pass-through; this allocation never replaces corner hit testing.
Bounds ResizeHandleBand(const HitRegions&);
struct MotionLayerParent {
  MotionRectangle rectangle = MotionRectangle::kPane;
  Bounds base_bounds;
};
struct MotionLayerSample {
  Bounds bounds;
  Point translation, scale{1, 1};
  double opacity = 1;
};
enum class MotionLayerSizing {
  kFollowRectangle,
  // A painted child of the selected rectangle keeps its original pixel size
  // and local DIP offset. Its ancestor supplies the animated clip. This keeps
  // original text, icons and badges sharp instead of stretching their paint.
  kPreservePixels,
};
struct MotionPaintOutsets { double left = 0, top = 0, right = 0, bottom = 0; };
// Fixed, outward-rounded DIP allocation for the visible pane trajectory plus
// native decoration outsets. Includes overshoot, clips to the viewport, and
// returns no surface for an invisible path or invalid inputs. Adapters supply
// original painter outsets; geometry and allocation policy stay in the core.
std::optional<Bounds> MotionPaintSurface(
    const IndependentMotionTrack&, Bounds viewport, MotionPaintOutsets = {});
struct MotionPaintBuffer {
  Point origin;
  Bounds bounds;
};
// A constrained scene can supply its proved maximum pane extent (for a tiled
// partition, the containing viewport). The same canonical allocation rule
// serves that whole-scene executor and independently exported tracks.
std::optional<MotionPaintBuffer> MotionPaintBufferForExtent(
    double maximum_width, double maximum_height, MotionPaintOutsets = {});
// Canonical local paint coordinates for the whole trajectory. Keeping the
// original painter at this fixed origin avoids translating its raster math
// inside a world-sized recording. The native layer supplies movement; the
// separate MotionPaintSurface clips it to the visible trajectory. These are
// logical layer bounds, not proof of GPU memory allocation or admission.
std::optional<MotionPaintBuffer> MotionPaintBufferFor(
    const IndependentMotionTrack&, MotionPaintOutsets = {});
// base_bounds is the real layer's untransformed rectangle in parent space.
// Without parent it is in canvas space. Parent base size is the real animated
// ancestor's size. Every value is copied safely to the native curve executor.
// Invalid geometry is rejected; collapsed ancestors produce hidden finite
// children, which can become visible again as the parent expands.
// PreservePixels requires the same rectangle as the immediate parent; base
// then describes a paint child inside that rectangle, not its outer geometry.
// Project an already constrained scene sample without sampling its track again.
// Coupled partitions and collision plans must be sampled once as a whole, then
// every native child consumes that same pose (and the same shared edges).
std::optional<MotionLayerSample> ProjectMotionLayer(
    const MotionSample&, MotionRectangle, Bounds base_bounds,
    Mode destination_mode, const Policy&,
    std::optional<MotionLayerParent> parent = {},
    MotionLayerSizing = MotionLayerSizing::kFollowRectangle);
std::optional<MotionLayerSample> SampleMotionLayer(
    const IndependentMotionTrack&, double elapsed_ms, MotionRectangle,
    Bounds base_bounds, Mode destination_mode, const Policy&,
    std::optional<MotionLayerParent> parent = {},
    MotionLayerSizing = MotionLayerSizing::kFollowRectangle);
}  // namespace holodesk::canvas
#endif
