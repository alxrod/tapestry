// SPDX-License-Identifier: MIT
// What the Map's pointer and touchpad gestures mean, as pure decisions input.cpp acts on: a click
// that enters a window group, and how a three-finger swipe is judged. Host-tested.
#pragma once

#include "canvas_core/layout_types.h"
#include "canvas_groups.hpp"

#include <cmath>

namespace omarchy::canvas {

// Two presses this close in time (and place) are a double-click.
inline constexpr double kDoubleClickMs = 400.0;

// A press ends (`button` let go) with the engine's gesture `g`: the group a plain click on a
// group's card body enters, or 0. canvas-core makes a press on a card's body a kMapOpen gesture
// and turns it into a pan (a mouse's primary drag) or a marquee once it moves, so one still
// kMapOpen when the primary button lifts never moved. A secondary press there is kMapOpen too
// until it moves, and enters nothing. (A press on the title bar is kMapMove: it drags the group's
// card like any other.)
inline GroupId groupBodyClick(const holodesk::canvas::Gesture& g, int button) noexcept {
  if (button != 1 || g.kind != holodesk::canvas::GestureKind::kMapOpen || g.moved) return 0;
  return groupOfCard(g.window);
}

// Three-finger swipes in the Map. Like Hyprland's own gestures, a swipe is judged on its first few
// pixels, and from then on is what it was judged to be.
namespace swipe {

enum class Kind { kUndecided, kPan, kDown, kUp };

// How far the fingers go before the swipe is judged.
inline constexpr double kDecideDistance = 10.0;
// Straight down or up: within about 25 degrees of vertical (tan 25 = 0.47).
inline constexpr double kStraightSlope = 0.47;
// A straight swipe shorter than this, when the fingers lift, moves nothing.
inline constexpr double kMoveDistance = 50.0;

// The swipe so far (`dx`, `dy`: libinput's motion, y down). Straight down goes a level down (out of
// the Map at the level it opened on). Straight up climbs out of the window group viewed, only
// when the Map views one (`in_group`): at the top a swipe up pans, as every other swipe does.
inline Kind classify(double dx, double dy, bool in_group) noexcept {
  if (std::hypot(dx, dy) < kDecideDistance) return Kind::kUndecided;
  const auto straight = [&](double along) { return along > 0 && std::abs(dx) <= along * kStraightSlope; };
  if (straight(dy)) return Kind::kDown;
  if (in_group && straight(-dy)) return Kind::kUp;
  return Kind::kPan;
}

// What a swipe does as the fingers lift, after `dy` of vertical motion in all: a straight one that
// went kMoveDistance its way moves a level, once; a shorter or cancelled one, or a pan, nothing.
enum class Move { kNone, kDown, kUp };
inline Move onLift(Kind kind, double dy, bool cancelled) noexcept {
  if (cancelled) return Move::kNone;
  if (kind == Kind::kDown && dy >= kMoveDistance) return Move::kDown;
  if (kind == Kind::kUp && -dy >= kMoveDistance) return Move::kUp;
  return Move::kNone;
}

}  // namespace swipe

}  // namespace omarchy::canvas
