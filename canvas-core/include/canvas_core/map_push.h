#ifndef HOLODESK_CORE_LAYOUT_MAP_PUSH_H_
#define HOLODESK_CORE_LAYOUT_MAP_PUSH_H_

#include "canvas_core/layout_types.h"

namespace holodesk::canvas {
struct MapAxisRange {
  double minimum, maximum;
};
std::optional<std::vector<Card>> RepairMapGroupsOnAxis(
    const Layout&, Axis, double gap = 20);
// Reflow flush dock slots at fixed native extents before collision repair.
// No global translation or vertical-band assumption is applied here.
std::optional<std::vector<Card>> ReflowMapGroupsOnAxis(
    const Layout& reference, const std::vector<Card>& desired, Axis,
    const std::map<Id, MapAxisRange>&);
std::optional<std::vector<Card>> ResizeMapGroupsOnAxis(
    const Layout& reference, const std::vector<Card>& desired, Axis,
    const std::map<Id, MapAxisRange>&, double gap = 20);
std::optional<std::vector<Card>> RepairMapOnAxis(
    const Layout& reference, const std::vector<Card>& desired, Axis,
    double gap = 20);
// Keep the authored resize and gutter; translate passive neighbours through
// the same bounded directional cascades as dragging, without resizing peers.
std::vector<Card> ResizeMapPeers(const std::vector<Card>&, Id edited,
                                 Bounds desired, double gap = 20,
                                 const MapReserves& reserves = {});
// Move a card to `desired`, each neighbour it meets going out its nearest
// side (the least move from where it is) just far enough to keep the gutter,
// cascading in that direction: a drop's placement without the trims.
std::vector<Card> NudgeMap(const std::vector<Card>&, Id edited, Bounds desired,
                           double gap = 20, const MapReserves& reserves = {});
// Place a card that floated over its neighbours where it was released. An
// overlapped neighbour whose facing edge can be trimmed clear within the
// policy's shrink limit, and by no larger share than moving it would displace,
// shrinks. Every other one moves out its nearest side just far enough to keep
// the gutter, cascading in that direction. A stacked card's edges are part of
// its footprint. Linked docks are not consulted: the engine floats a drop only
// where linking is off.
std::vector<Card> DropMap(const std::vector<Card>&, Id dropped,
                          Bounds released, const Policy&);
}  // namespace holodesk::canvas

#endif
