// Copyright 2026 HoloDesk. All rights reserved.
#include "canvas_core/motion_layer.h"
#include <algorithm>

namespace holodesk::canvas {
namespace {
bool Finite(Bounds bounds) {
  return std::isfinite(bounds.x) && std::isfinite(bounds.y) &&
         std::isfinite(bounds.width) && std::isfinite(bounds.height);
}
}  // namespace
bool MotionSampleVisible(const MotionSample& sample, Bounds viewport) {
  return Finite(viewport) && viewport.width > 0 && viewport.height > 0 &&
         Finite(sample.bounds) && sample.bounds.width >= .01 && sample.bounds.height >= .01 &&
         std::isfinite(sample.opacity) && sample.opacity >= .001 && sample.opacity <= 1 &&
         Intersects(sample.bounds, viewport);
}
MotionActorCoverage ClassifyMotionActorCoverage(const MotionFrame& frame,
    std::span<const MotionSample> bound, Bounds viewport) {
  if (!Finite(viewport) || viewport.width <= 0 || viewport.height <= 0)
    return MotionActorCoverage::kInvalid;
  const auto same = [](const MotionSample& a, const MotionSample& b) {
    return a.card == b.card && a.window == b.window && a.role == b.role;
  };
  const auto valid_identity = [](const MotionSample& sample) {
    return sample.card && sample.window &&
        (sample.role == MotionRole::kPane || sample.role == MotionRole::kOutgoing ||
         sample.role == MotionRole::kDrag);
  };
  for (std::size_t index = 0; index < bound.size(); ++index) {
    if (!valid_identity(bound[index]))
      return MotionActorCoverage::kInvalid;
    for (std::size_t previous = 0; previous < index; ++previous)
      if (same(bound[index], bound[previous])) return MotionActorCoverage::kInvalid;
  }
  bool missing = false;
  for (std::size_t index = 0; index < frame.samples.size(); ++index) {
    const auto& sample = frame.samples[index];
    if (!valid_identity(sample) || !Finite(sample.bounds) ||
        sample.bounds.width < 0 || sample.bounds.height < 0 ||
        !std::isfinite(sample.opacity) || sample.opacity < 0 || sample.opacity > 1)
      return MotionActorCoverage::kInvalid;
    for (std::size_t previous = 0; previous < index; ++previous)
      if (same(sample, frame.samples[previous])) return MotionActorCoverage::kInvalid;
    if (MotionSampleVisible(sample, viewport) &&
        std::none_of(bound.begin(), bound.end(), [&](const auto& actor) {
          return same(actor, sample);
        })) missing = true;
  }
  return missing ? MotionActorCoverage::kNeedsBinding : MotionActorCoverage::kComplete;
}
bool CoversVisibleMotionSamples(const MotionFrame& frame,
    std::span<const MotionSample> bound, Bounds viewport) {
  return ClassifyMotionActorCoverage(frame, bound, viewport) == MotionActorCoverage::kComplete;
}
Bounds ResizeHandleBand(const HitRegions& hits) {
  const auto& left = hits.resize_left;
  const auto& right = hits.resize;
  if (left.width <= 0 || left.height <= 0) return right;
  if (right.width <= 0 || right.height <= 0) return left;
  const double x = std::min(left.x, right.x), y = std::min(left.y, right.y);
  return {x, y, std::max(left.right(), right.right()) - x,
                std::max(left.bottom(), right.bottom()) - y};
}
std::optional<MotionPaintBuffer> MotionPaintBufferForExtent(
    double width,double height,MotionPaintOutsets outsets) {
  if (!std::isfinite(width) || !std::isfinite(height) || width<=0 || height<=0) return {};
  for (double value:{outsets.left,outsets.top,outsets.right,outsets.bottom})
    if (!std::isfinite(value) || value<0) return {};
  const Point origin{std::ceil(outsets.left),std::ceil(outsets.top)};
  const Bounds bounds{0,0,origin.x+std::ceil(width)+std::ceil(outsets.right),
      origin.y+std::ceil(height)+std::ceil(outsets.bottom)};
  if (!Finite(bounds) || bounds.width<=0 || bounds.height<=0) return {};
  return MotionPaintBuffer{origin,bounds};
}
std::optional<MotionPaintBuffer> MotionPaintBufferFor(
    const IndependentMotionTrack& track, MotionPaintOutsets outsets) {
  if (!track.generation || !std::isfinite(track.start_ms) ||
      !Finite(track.track.from.bounds) || !Finite(track.track.to.bounds) ||
      !Finite(track.track.from.velocity) || track.track.from.bounds.width<0 ||
      track.track.from.bounds.height<0 || track.track.to.bounds.width<0 ||
      track.track.to.bounds.height<0) return {};
  for (double value:{outsets.left,outsets.top,outsets.right,outsets.bottom})
    if (!std::isfinite(value) || value<0) return {};
  const auto& a=track.track.from;const auto& b=track.track.to;
  const bool moving=!track.fixed_bounds && TrackMoving(track.track);
  const auto range=[&](double from,double to,double velocity) {
    return ScalarMotionRange({track.fixed_bounds ? to:from,to,
                              track.fixed_bounds ? 0:velocity,moving},
                             track.duration_ms,track.curve);
  };
  const auto w=range(a.bounds.width,b.bounds.width,a.velocity.width),
      h=range(a.bounds.height,b.bounds.height,a.velocity.height);
  if (!w || !h) return {};
  return MotionPaintBufferForExtent(w->maximum,h->maximum,outsets);
}
std::optional<Bounds> MotionPaintSurface(const IndependentMotionTrack& track,
                                       Bounds viewport, MotionPaintOutsets outsets) {
  if (!track.generation || !std::isfinite(track.start_ms) || !Finite(viewport) ||
      viewport.width<=0 || viewport.height<=0 || !Finite(track.track.from.bounds) ||
      !Finite(track.track.to.bounds) || !Finite(track.track.from.velocity) ||
      track.track.from.bounds.width<0 || track.track.from.bounds.height<0 ||
      track.track.to.bounds.width<0 || track.track.to.bounds.height<0) return {};
  for (double value:{outsets.left,outsets.top,outsets.right,outsets.bottom})
    if (!std::isfinite(value) || value<0) return {};
  const auto a=track.track.from.bounds,b=track.track.to.bounds,v=track.track.from.velocity;
  const bool moving=!track.fixed_bounds && TrackMoving(track.track);
  const auto range=[&](double from,double to,double velocity) {
    return ScalarMotionRange({track.fixed_bounds ? to:from,to,
                              track.fixed_bounds ? 0:velocity,moving},
                             track.duration_ms,track.curve);
  };
  const auto x=range(a.x,b.x,v.x),y=range(a.y,b.y,v.y),
      right=range(a.x+a.width,b.x+b.width,v.x+v.width),
      bottom=range(a.y+a.height,b.y+b.height,v.y+v.height);
  if (!x || !y || !right || !bottom) return {};
  // Width/height are clamped to zero by the motion sampler. For an overshoot
  // through zero, the far edge is max(origin, origin+unclamped_extent).
  const double left=x->minimum-outsets.left,top=y->minimum-outsets.top,
      far_right=std::max(x->maximum,right->maximum)+outsets.right,
      far_bottom=std::max(y->maximum,bottom->maximum)+outsets.bottom,
      viewport_right=viewport.x+viewport.width,viewport_bottom=viewport.y+viewport.height;
  for (double value:{left,top,far_right,far_bottom,viewport_right,viewport_bottom})
    if (!std::isfinite(value)) return {};
  const double l=std::max(left,viewport.x),t=std::max(top,viewport.y),
      r=std::min(far_right,viewport_right),d=std::min(far_bottom,viewport_bottom);
  if (r<=l || d<=t) return {};
  return Bounds{std::floor(l),std::floor(t),std::ceil(r)-std::floor(l),
                 std::ceil(d)-std::floor(t)};
}
std::optional<MotionLayerSample> SampleMotionLayer(
    const IndependentMotionTrack& track, double elapsed, MotionRectangle rectangle,
    Bounds base, Mode mode, const Policy& policy,
    std::optional<MotionLayerParent> parent, MotionLayerSizing sizing) {
  if (!std::isfinite(elapsed)) return {};
  return ProjectMotionLayer(SampleIndependentMotion(track,elapsed),rectangle,
                             base,mode,policy,parent,sizing);
}
std::optional<MotionLayerSample> ProjectMotionLayer(
    const MotionSample& pose, MotionRectangle rectangle, Bounds base,
    Mode mode, const Policy& policy, std::optional<MotionLayerParent> parent,
    MotionLayerSizing sizing) {
  if (!Finite(base) ||
      base.width <= 0 || base.height <= 0 ||
      (parent && (!Finite(parent->base_bounds) ||
                  parent->base_bounds.width <= 0 ||
                  parent->base_bounds.height <= 0))) return {};
  if ((sizing != MotionLayerSizing::kFollowRectangle &&
       sizing != MotionLayerSizing::kPreservePixels) ||
      (sizing == MotionLayerSizing::kPreservePixels &&
       (!parent || parent->rectangle != rectangle))) return {};
  if (!Finite(pose.bounds) || pose.bounds.width < 0 || pose.bounds.height < 0 ||
      !std::isfinite(pose.opacity) || pose.opacity<0 || pose.opacity>1) return {};
  std::optional<HitRegions> hits;
  const auto part = [&](MotionRectangle item) -> std::optional<Bounds> {
    if (item == MotionRectangle::kPane) return pose.bounds;
    if (item == MotionRectangle::kContent)
      return MotionSampleContentBounds(pose, mode, policy);
    if (!hits) hits = MotionHitRegions(pose.bounds, mode, policy);
    switch (item) {
      case MotionRectangle::kPane:
      case MotionRectangle::kContent: break;
      case MotionRectangle::kTitle: return hits->title;
      case MotionRectangle::kLights: return hits->lights;
      case MotionRectangle::kIdentity: return hits->identity;
      case MotionRectangle::kBack: return hits->back;
      case MotionRectangle::kForward: return hits->forward;
      case MotionRectangle::kStack: return hits->stack;
      case MotionRectangle::kMenu: return hits->menu;
      case MotionRectangle::kResizeBand: return ResizeHandleBand(*hits);
    }
    return {};
  };
  auto bounds = part(rectangle);
  // A plain value, read only under `parent`: GCC's -Wmaybe-uninitialized
  // can't follow an optional that is checked and read under that condition.
  Bounds ancestor;
  if (parent) {
    const auto found = part(parent->rectangle);
    if (!found) return {};
    ancestor = *found;
  }
  if (!bounds || !Finite(*bounds) || bounds->width < 0 || bounds->height < 0 ||
      (parent && (!Finite(ancestor) ||
                  ancestor.width < 0 || ancestor.height < 0))) return {};
  if (sizing == MotionLayerSizing::kPreservePixels)
    bounds = Bounds{bounds->x + base.x, bounds->y + base.y,
                    base.width, base.height};
  if (!Finite(*bounds)) return {};
  MotionLayerSample result;
  result.bounds = *bounds;
  result.opacity = parent ? 1 : pose.opacity;
  auto local = *bounds;
  if (parent) {
    if (ancestor.width == 0 || ancestor.height == 0) {
      result.scale = {};
      result.opacity = 0;
      return result;
    }
    const double sx = ancestor.width / parent->base_bounds.width;
    const double sy = ancestor.height / parent->base_bounds.height;
    if (!std::isfinite(sx) || !std::isfinite(sy) || sx <= 0 || sy <= 0) return {};
    local = {(bounds->x - ancestor.x) / sx,
             (bounds->y - ancestor.y) / sy,
             bounds->width / sx, bounds->height / sy};
  }
  result.translation = {local.x - base.x, local.y - base.y};
  result.scale = {local.width / base.width, local.height / base.height};
  if (!std::isfinite(result.translation.x) || !std::isfinite(result.translation.y) ||
      !std::isfinite(result.scale.x) || !std::isfinite(result.scale.y)) return {};
  return result;
}
}  // namespace holodesk::canvas
