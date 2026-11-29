// Copyright 2026 HoloDesk. All rights reserved.
#ifndef HOLODESK_CORE_LAYOUT_MAP_POINTER_H_
#define HOLODESK_CORE_LAYOUT_MAP_POINTER_H_
#include "canvas_core/layout_types.h"

namespace holodesk::canvas {
struct MotionSample;
struct MapPointerHit {
  Id card = 0, window = 0;
  ResizeCorner corner = ResizeCorner::kNone;
  bool inside_pane = false;
};
// Fold samples in paint order. Input inside a pane belongs to that pane before
// a neighbour's outside resize reach; gutter ties retain the topmost sample.
std::optional<MapPointerHit> ChooseMapPointerHit(
    std::optional<MapPointerHit>, const MotionSample&, Point, const Policy&);
std::optional<MapPointerHit> ChooseMapPointerHit(
    std::optional<MapPointerHit>, const PresentedCard&, Point, const Policy&);
}  // namespace holodesk::canvas
#endif
