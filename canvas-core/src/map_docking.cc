#include "canvas_core/layout_types.h"

namespace holodesk::canvas {
DockHold ObserveDockHold(const DockHold& previous, Drop contact, Point pointer,
                         Point camera, Bounds source, Bounds target,
                         double now) {
  if (!contact.valid) return {};
  auto near_point = [](Point a, Point b) {
    return std::hypot(a.x - b.x, a.y - b.y) < 1e-7;
  };
  auto near_bounds = [&](Bounds a, Bounds b) {
    return near_point({a.x, a.y}, {b.x, b.y}) &&
           near_point({a.width, a.height}, {b.width, b.height});
  };
  if (!previous.contact.valid || previous.contact.card != contact.card ||
      previous.contact.zone != contact.zone ||
      !near_point(previous.pointer, pointer) ||
      !near_point(previous.camera, camera) ||
      !near_bounds(previous.source, source) ||
      !near_bounds(previous.target, target))
    return {contact, pointer, camera, source, target, now, false};
  auto out = previous;
  out.contact = contact;
  if (!out.armed) {
    out.armed = true;
    out.since_ms = now;
  }
  return out;
}
double DockHoldProgress(const DockHold& hold, double now, double duration) {
  return hold.armed
             ? std::clamp((now - hold.since_ms) / std::max(1.0, duration), 0.0,
                          1.0)
             : 0;
}
Drop FindMapDockTarget(const Layout& l, Id source, Bounds r, Drop previous) {
  if (!FindCard(l, source)) return {};
  const auto* source_group = FindMapDock(l, source);
  const auto origin = source_group ? MapDockBounds(l, *source_group)
                                   : FindCard(l, source)->bounds;
  std::vector<Id> visited;
  Drop best;
  double best_distance = INFINITY;
  for (const auto& target : l.cards) {
    const auto* group = FindMapDock(l, target.id);
    const Id root = group ? group->id : target.id;
    if (target.id == source || (source_group && root == source_group->id) ||
        std::find(visited.begin(), visited.end(), root) != visited.end())
      continue;
    visited.push_back(root);
    const auto b = group ? MapDockBounds(l, *group) : target.bounds;
    const double overlap_x =
        std::min(r.right(), b.right()) - std::max(r.x, b.x);
    const double overlap_y =
        std::min(r.bottom(), b.bottom()) - std::max(r.y, b.y);
    for (auto zone : {DropZone::kLeft, DropZone::kRight, DropZone::kTop,
                      DropZone::kBottom}) {
      const bool held =
          previous.valid && previous.card == target.id && previous.zone == zone;
      const bool approached =
          zone == DropZone::kLeft    ? origin.right() <= b.x + 1e-7
          : zone == DropZone::kRight ? origin.x >= b.right() - 1e-7
          : zone == DropZone::kTop   ? origin.bottom() <= b.y + 1e-7
                                     : origin.y >= b.bottom() - 1e-7;
      if (!held && !approached) continue;
      if ((zone == DropZone::kLeft && r.x >= b.right() - 1e-7) ||
          (zone == DropZone::kRight && r.right() <= b.x + 1e-7) ||
          (zone == DropZone::kTop && r.y >= b.bottom() - 1e-7) ||
          (zone == DropZone::kBottom && r.bottom() <= b.y + 1e-7))
        continue;
      const bool across = zone == DropZone::kLeft || zone == DropZone::kRight;
      // Any positive side contact counts. Corner-only contact has no side span.
      if (across ? overlap_y <= 1e-7 : overlap_x <= 1e-7) continue;
      const bool contact = across ? overlap_x >= -1e-7 : overlap_y >= -1e-7;
      if (!contact || (!across && r.height + b.height > kBandHeight + 1e-7))
        continue;
      auto flush = r;
      if (zone == DropZone::kLeft) flush.x = b.x - r.width;
      if (zone == DropZone::kRight) flush.x = b.right();
      if (zone == DropZone::kTop) flush.y = b.y - r.height;
      if (zone == DropZone::kBottom) flush.y = b.bottom();
      const double distance =
          across ? std::abs(flush.x - r.x) : std::abs(flush.y - r.y);
      // Stay on the contacted side while the pointer presses into it. The raw
      // pointer can penetrate deeply without flipping edges or restarting
      // dwell.
      const bool best_held = best.valid && previous.valid &&
                             previous.card == best.card &&
                             previous.zone == best.zone;
      if (best_held && !held) continue;
      if (!held || best_held) {
        if (distance > best_distance + 1e-7) continue;
        if (best.valid && std::abs(distance - best_distance) < 1e-7 &&
            target.id >= best.card)
          continue;
      }
      best_distance = distance;
      best = {target.id, zone, flush, true};
    }
  }
  return best;
}
}  // namespace holodesk::canvas
