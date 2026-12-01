// SPDX-License-Identifier: BSD-3-Clause
// Shared Map chrome geometry & host-drawn badge hit tests (R4', R10'', R14').
// Single source of truth used by both input.cpp and render_chrome.cpp.
#pragma once

#include "canvas_core/layout_types.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace omarchy::canvas {

enum class CardControlHit : uint8_t {
  kNone = 0,
  kClose = 1,
  kNextStack = 2,
};

struct CardHeaderLayout {
  holodesk::canvas::Bounds bar;
  holodesk::canvas::Bounds title_text;
  holodesk::canvas::Bounds close_badge;
  holodesk::canvas::Bounds stack_badge;
};

inline constexpr double kOmarchyTitleHeightDip = 30.0;
inline constexpr double kBadgeSizeDip = 20.0;
inline constexpr double kStackBadgeWidthDip = 28.0;
inline constexpr double kBadgePadDip = 5.0;
inline constexpr double kTitlePadLeftDip = 10.0;
inline constexpr double kCornerCueSizeDip = 10.0;

inline CardHeaderLayout computeCardHeaderLayout(const holodesk::canvas::PresentedCard& card) noexcept {
  CardHeaderLayout out;
  const auto& bar = card.hits.title;
  out.bar = bar;
  if (bar.width <= 0.0 || bar.height <= 0.0) return out;

  const double badge_h = std::min(kBadgeSizeDip, std::max(0.0, bar.height - 4.0));
  const double badge_y = bar.y + (bar.height - badge_h) * 0.5;
  double right_edge = bar.right() - kBadgePadDip;

  if (bar.width >= badge_h + 2.0 * kBadgePadDip) {
    out.close_badge = {right_edge - badge_h, badge_y, badge_h, badge_h};
    right_edge = out.close_badge.x - kBadgePadDip;
  }

  if (card.stack_size > 1 && right_edge - bar.x >= kStackBadgeWidthDip + kBadgePadDip) {
    out.stack_badge = {right_edge - kStackBadgeWidthDip, badge_y, kStackBadgeWidthDip, badge_h};
    right_edge = out.stack_badge.x - kBadgePadDip;
  }

  const double text_x = bar.x + kTitlePadLeftDip;
  const double text_w = std::max(0.0, right_edge - text_x);
  out.title_text = {text_x, bar.y, text_w, bar.height};
  return out;
}

inline CardControlHit hitCardControl(const holodesk::canvas::PresentedCard& card,
                                     holodesk::canvas::Point p) noexcept {
  const auto layout = computeCardHeaderLayout(card);
  if (layout.close_badge.width > 0.0 && layout.close_badge.contains(p)) {
    return CardControlHit::kClose;
  }
  if (layout.stack_badge.width > 0.0 && layout.stack_badge.contains(p)) {
    return CardControlHit::kNextStack;
  }
  for (std::size_t i = 0; i < card.stack_cue.edges && i < card.stack_cue.edge_bounds.size(); ++i) {
    if (card.stack_cue.edge_bounds[i].contains(p)) {
      return CardControlHit::kNextStack;
    }
  }
  return CardControlHit::kNone;
}

// `radius` is the card's corner radius: the cues move in far enough to stay inside the round.
inline std::array<holodesk::canvas::Bounds, 2> computeCornerCues(
    const holodesk::canvas::PresentedCard& card, double radius = 0.0) noexcept {
  const auto& b = card.bounds;
  const double s = std::min({kCornerCueSizeDip, b.width * 0.25, b.height * 0.25});
  if (s <= 0.0) return {};
  // A square cue's outer corner touches the arc at radius * (1 - 1/sqrt 2) in from each side.
  const double in = 2.0 + std::max(0.0, radius) * (1.0 - 1.0 / std::sqrt(2.0));
  return {
      holodesk::canvas::Bounds{b.x + in, b.bottom() - s - in, s, s},
      holodesk::canvas::Bounds{b.right() - s - in, b.bottom() - s - in, s, s},
  };
}

// Quantize renderText maxWidth to 16 px physical buckets so resizing/zooming doesn't
// thrash Hyprland's synchronous Pango+Cairo+GL text upload every frame (R14').
inline int quantizeTextMaxWidthPx(double logical_width, double mon_scale) noexcept {
  if (!(logical_width > 0.0) || !(mon_scale > 0.0)) return 0;
  const int raw_px = static_cast<int>(std::floor(logical_width * mon_scale));
  if (raw_px < 16) return std::max(0, raw_px);
  return (raw_px / 16) * 16;
}

}  // namespace omarchy::canvas
