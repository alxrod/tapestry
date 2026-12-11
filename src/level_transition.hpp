// SPDX-License-Identifier: MIT
// Moving between window-group levels in the Map, as pure geometry tests/plugin_core_tests.cc can
// drive. session.cpp draws it (MapSession::drawLevelSwitch).
//
// Going into a group, the level left fades where it is, and the group's members grow out of their
// thumbnails on its card into their cards in the group's Map. Climbing out is the same in reverse.
// Every item a Map frame draws (a window, or a group's card; as a card of the level's Map or as a
// thumbnail on a group's card, at any depth) has a Place in it. An item with a place in both
// levels moves from one to the other; one only in the level left fades out where it was; one only
// in the level shown fades in where it is. A switch made partway through another starts from the
// places as last drawn, so nothing jumps.
#pragma once

#include "canvas_core/layout_types.h"
#include "canvas_groups.hpp"
#include "group_chrome.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>
#include <vector>

namespace omarchy::canvas::level_transition {

// Where a frame draws one item.
struct Place {
  holodesk::canvas::Id item = 0;  // a window, or a group's card (groupCardId)
  // A window: its surface (a card's content, or its thumbnail). A group: its card or its thumbnail.
  holodesk::canvas::Bounds rect;
  // 1: a card of the level's Map, title bar and all. 0: a thumbnail on a group's card. Between the
  // two while it moves.
  double card = 1.0;
  double alpha = 1.0;
  // What of it may show: the Map's view for a card and for an item on its way; for a thumbnail,
  // its group's body inside its parents'.
  holodesk::canvas::Bounds clip;
  // 0: a card of the level's Map. n: a thumbnail n groups down.
  int depth = 0;
  // A thumbnail's corners are the card's radius times this (ThumbDraw::corner_scale).
  double corner_scale = 1.0;
};
using Places = std::vector<Place>;

inline holodesk::canvas::Bounds overlap(const holodesk::canvas::Bounds& a, const holodesk::canvas::Bounds& b) {
  const double x0 = std::max(a.x, b.x), y0 = std::max(a.y, b.y);
  return {x0, y0, std::max(0.0, std::min(a.right(), b.right()) - x0),
          std::max(0.0, std::min(a.bottom(), b.bottom()) - y0)};
}

// Every place a Map frame showing `cards` in `draw_box` draws, in drawing order: each card, and
// after a group's card its members' thumbnails as renderGroupCard lays them out (groupThumbRects,
// then planNestedGroupThumb for a group among them, at any depth). `members_of(group)` gives a
// group's own Map's cards: each card's top item and its bounds, in its cards' order.
template <class MembersOf>
Places placesOf(const std::vector<holodesk::canvas::PresentedCard>& cards, const holodesk::canvas::Bounds& draw_box,
                MembersOf&& members_of) {
  Places out;
  for (const auto& c : cards) {
    if (!isGroupCard(c.window)) {
      out.push_back({c.window, c.hits.content, 1.0, 1.0, draw_box, 0, 1.0});
      continue;
    }
    out.push_back({c.window, c.bounds, 1.0, 1.0, draw_box, 0, 1.0});
    const auto members = members_of(groupOfCard(c.window));
    std::vector<holodesk::canvas::Bounds> inner;
    for (const auto& m : members) inner.push_back(m.second);
    const auto body = groupBodyRect(c);
    const auto rects = groupThumbRects(inner, body);
    const auto clip = overlap(body, draw_box);
    for (std::size_t i = 0; i < members.size(); ++i) {
      if (!isGroupCard(members[i].first)) {
        out.push_back({members[i].first, rects[i], 0.0, 1.0, clip, 1, 1.0});
        continue;
      }
      for (const auto& d : planNestedGroupThumb(groupOfCard(members[i].first), rects[i], clip, members_of))
        out.push_back({d.item, d.rect, 0.0, 1.0, d.clip, d.depth, d.corner_scale});
    }
  }
  return out;
}

enum class Role { kLeaving, kArriving, kMoving };

struct Drawn {
  Place place;
  Role role = Role::kMoving;
};

inline holodesk::canvas::Bounds mix(const holodesk::canvas::Bounds& a, const holodesk::canvas::Bounds& b, double t) {
  const auto m = [t](double p, double q) { return p + (q - p) * t; };
  return {m(a.x, b.x), m(a.y, b.y), m(a.width, b.width), m(a.height, b.height)};
}

// The frame `move` of the way from the places `from` to `to` (on the move's curve; a curve that
// overshoots may take it past 1) and `fade` of the way (evenly, 0 to 1), in drawing order: what
// fades out first, under everything, then everything of the level shown in its own order, what
// fades in and what moves alike, so a group's card is drawn before the members inside it and the
// last frame is drawn as the Map draws that level. A moving item isn't held to a group's body on
// its way: only to `draw_box`. Whatever has faded wholly out is left out.
inline std::vector<Drawn> blend(const Places& from, const Places& to, double move, double fade,
                                const holodesk::canvas::Bounds& draw_box) {
  fade = std::clamp(fade, 0.0, 1.0);
  std::map<holodesk::canvas::Id, const Place*> was, will;
  for (const auto& p : from) was.emplace(p.item, &p);
  for (const auto& p : to) will.emplace(p.item, &p);
  std::vector<Drawn> out;
  const auto keep = [&](const Place& p, Role role) {
    if (p.alpha > 0.0) out.push_back({p, role});
  };
  for (const auto& p : from) {
    if (will.contains(p.item)) continue;
    Place q = p;
    q.alpha = p.alpha * (1.0 - fade);
    keep(q, Role::kLeaving);
  }
  for (const auto& p : to) {
    const auto it = was.find(p.item);
    if (it == was.end()) {
      Place q = p;
      q.alpha = p.alpha * fade;
      keep(q, Role::kArriving);
      continue;
    }
    const Place& a = *it->second;
    Place q = p;
    q.rect = mix(a.rect, p.rect, move);
    q.card = std::clamp(a.card + (p.card - a.card) * move, 0.0, 1.0);
    q.alpha = a.alpha + (p.alpha - a.alpha) * fade;
    q.corner_scale = a.corner_scale + (p.corner_scale - a.corner_scale) * move;
    q.clip = draw_box;
    keep(q, Role::kMoving);
  }
  return out;
}

// The places as `drawn`: where a switch made partway through another starts from.
inline Places placesDrawn(const std::vector<Drawn>& drawn) {
  Places out;
  out.reserve(drawn.size());
  for (const auto& d : drawn) out.push_back(d.place);
  return out;
}

// The ground's camera along one axis while the level changes, `move` of the way from `from` (the
// level left's) to `to` (the level shown's), the short way round the dot grid `pitch` world units
// apart. Two levels' cameras are unrelated, often thousands of units apart, so the dots move at
// most half a pitch instead of racing past, and land exactly where the new level's camera has
// them. With no grid, straight to `to`.
inline double glide(double from, double to, double pitch, double move) {
  if (!(pitch > 0.0)) return to;
  double d = std::fmod(to - from, pitch);
  if (d > pitch / 2) d -= pitch;
  if (d < -pitch / 2) d += pitch;
  return to - d * (1.0 - move);
}

// `card`, laid out around `was` (a window's content, or a group card's bounds), drawn around `now`
// instead: every part of it moved and scaled with it, so its title bar and frame shrink with a
// window on its way to a thumbnail (session.cpp's cardAround keeps them full size). With nothing
// to scale from, the card as it is.
inline holodesk::canvas::PresentedCard cardMapped(const holodesk::canvas::PresentedCard& card,
                                                  const holodesk::canvas::Bounds& was,
                                                  const holodesk::canvas::Bounds& now) {
  if (!(was.width > 0.0) || !(was.height > 0.0)) return card;
  const double sx = now.width / was.width, sy = now.height / was.height;
  const auto map = [&](const holodesk::canvas::Bounds& b) {
    return holodesk::canvas::Bounds{now.x + (b.x - was.x) * sx, now.y + (b.y - was.y) * sy, b.width * sx,
                                    b.height * sy};
  };
  auto out = card;
  out.bounds = map(card.bounds);
  out.hits.content = map(card.hits.content);
  out.hits.title = map(card.hits.title);
  out.stack_cue.footprint = map(card.stack_cue.footprint);
  for (auto& edge : out.stack_cue.edge_bounds) edge = map(edge);
  return out;
}

}  // namespace omarchy::canvas::level_transition
