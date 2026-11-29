// Copyright 2026 HoloDesk. All rights reserved.
#include "canvas_core/map_pointer.h"
#include "canvas_core/motion_plan.h"

namespace holodesk::canvas {
std::optional<MapPointerHit> ChooseMapPointerHit(
    std::optional<MapPointerHit> previous, const PresentedCard& card,
    Point point, const Policy& policy) {
  if (card.opacity <= 0 || !card.card || !card.window ||
      !std::isfinite(point.x) || !std::isfinite(point.y)) return previous;
  const bool inside = card.bounds.contains(point);
  // An inert foreground body still occludes controls behind it. Its identity
  // blocks the fold without allowing a lower card's resize reach to win.
  if (!card.interactive || card.retiring)
    return inside ? std::optional(MapPointerHit{card.card, card.window, ResizeCorner::kNone, true}) : previous;
  const auto corner = MapResizeCornerAt(card.hits, point, policy);
  if ((!inside && corner == ResizeCorner::kNone) ||
      (previous && previous->inside_pane && !inside)) return previous;
  return MapPointerHit{card.card, card.window, corner, inside};
}
std::optional<MapPointerHit> ChooseMapPointerHit(
    std::optional<MapPointerHit> previous, const MotionSample& sample,
    Point point, const Policy& policy) {
  if (sample.role!=MotionRole::kPane || !sample.interactive ||
      !sample.card || !sample.window || !std::isfinite(point.x) ||
      !std::isfinite(point.y)) return previous;
  const bool inside=sample.bounds.contains(point);
  const auto corner=MapResizeCornerAt(
      MotionHitRegions(sample.bounds,Mode::kMap,policy),point,policy);
  if ((!inside && corner==ResizeCorner::kNone) ||
      (previous && previous->inside_pane && !inside)) return previous;
  return MapPointerHit{sample.card,sample.window,corner,inside};
}
}  // namespace holodesk::canvas
