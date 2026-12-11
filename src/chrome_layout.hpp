// SPDX-License-Identifier: MIT
// Shared Map chrome geometry & host-drawn badge hit tests.
// Single source of truth used by both input.cpp and render_chrome.cpp.
#pragma once

#include "canvas_core/layout_types.h"
#include "canvas_groups.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>

namespace omarchy::canvas {

enum class CardControlHit : uint8_t {
  kNone = 0,
  // A window's card: ask it to close. A group's card: ask every window inside it to close
  // (WorkspaceCanvasState::closeItem).
  kClose = 1,
  kNextStack = 2,
  // A window's card inside a group: take it out of the group, a level up. A group's card: unpack the
  // group a level up (WorkspaceCanvasState::minusItem).
  kMinus = 3,
  // Rename a window group: the pencil right of its title (MapSession::beginTitleEdit).
  kPencil = 4,
};

struct CardHeaderLayout {
  holodesk::canvas::Bounds bar;
  holodesk::canvas::Bounds title_text;
  holodesk::canvas::Bounds close_badge;
  holodesk::canvas::Bounds minus_badge;
  holodesk::canvas::Bounds stack_badge;
  // A group's card only: the pencil that renames it, just right of the title as drawn.
  holodesk::canvas::Bounds pencil_badge;
};

inline constexpr double kOmarchyTitleHeightDip = 30.0;
inline constexpr double kBadgeSizeDip = 20.0;
inline constexpr double kStackBadgeWidthDip = 28.0;
inline constexpr double kBadgePadDip = 5.0;
inline constexpr double kTitlePadLeftDip = 10.0;
// From the end of a group's title to its pencil.
inline constexpr double kPencilGapDip = 4.0;

// The badges on a card's title bar, right to left: the close X, on every card (a group's closes
// every window inside it); a minus, on a window's card inside a window group (`inside_group`: the
// Map views a group's level) and on every group's card (it unpacks the group a level up); the stack
// badge. A badge that doesn't fit is left out.
//
// A group's card also has a pencil, which follows its title: `title_w` is how wide the title was
// drawn (logical px; render_chrome.cpp measures its text texture, drawnGroupTitleWidth), and the
// pencil sits kPencilGapDip past it. The title's room keeps a pencil's width free at its right, so
// a long title is cut short before the pencil rather than running under it. Without a width (not
// drawn yet), the pencil sits at the right end of that room.
inline CardHeaderLayout computeCardHeaderLayout(const holodesk::canvas::PresentedCard& card,
                                                bool inside_group = false,
                                                std::optional<double> title_w = std::nullopt) noexcept {
  CardHeaderLayout out;
  const auto& bar = card.hits.title;
  out.bar = bar;
  if (bar.width <= 0.0 || bar.height <= 0.0) return out;

  const double badge_h = std::min(kBadgeSizeDip, std::max(0.0, bar.height - 4.0));
  const double badge_y = bar.y + (bar.height - badge_h) * 0.5;
  double right_edge = bar.right() - kBadgePadDip;
  const bool group = isGroupCard(card.window);

  if (bar.width >= badge_h + 2.0 * kBadgePadDip) {
    out.close_badge = {right_edge - badge_h, badge_y, badge_h, badge_h};
    right_edge = out.close_badge.x - kBadgePadDip;
  }

  if ((group || inside_group) && right_edge - bar.x >= badge_h + kBadgePadDip) {
    out.minus_badge = {right_edge - badge_h, badge_y, badge_h, badge_h};
    right_edge = out.minus_badge.x - kBadgePadDip;
  }

  if (card.stack_size > 1 && right_edge - bar.x >= kStackBadgeWidthDip + kBadgePadDip) {
    out.stack_badge = {right_edge - kStackBadgeWidthDip, badge_y, kStackBadgeWidthDip, badge_h};
    right_edge = out.stack_badge.x - kBadgePadDip;
  }

  const double text_x = bar.x + kTitlePadLeftDip;
  double text_w = std::max(0.0, right_edge - text_x);
  if (group && text_w >= badge_h + kPencilGapDip) {
    text_w -= badge_h + kPencilGapDip;
    const double drawn = std::clamp(title_w.value_or(text_w), 0.0, text_w);
    out.pencil_badge = {text_x + drawn + kPencilGapDip, badge_y, badge_h, badge_h};
  }
  out.title_text = {text_x, bar.y, text_w, bar.height};
  return out;
}

// `title_w` as computeCardHeaderLayout's: the pencil is hit where it was drawn.
inline CardControlHit hitCardControl(const holodesk::canvas::PresentedCard& card,
                                     holodesk::canvas::Point p, bool inside_group = false,
                                     std::optional<double> title_w = std::nullopt) noexcept {
  const auto layout = computeCardHeaderLayout(card, inside_group, title_w);
  if (layout.close_badge.width > 0.0 && layout.close_badge.contains(p)) {
    return CardControlHit::kClose;
  }
  if (layout.minus_badge.width > 0.0 && layout.minus_badge.contains(p)) {
    return CardControlHit::kMinus;
  }
  if (layout.pencil_badge.width > 0.0 && layout.pencil_badge.contains(p)) {
    return CardControlHit::kPencil;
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

// How a window is drawn into its card's content box (render_native.cpp): the window's geometry
// (`window_w` x `window_h` logical px) with its top-left on the content's, scaled per axis. It
// fills the content (cover, the overflow cropped right and below); within 15% of the content's
// shape it is stretched to fit exactly instead, so its rounded corners are the card's.
struct CardFit {
  double scale_x = 1.0;
  double scale_y = 1.0;
};

inline CardFit fitWindowInCard(const holodesk::canvas::Bounds& content, double window_w,
                               double window_h) noexcept {
  const double sx = content.width / std::max(1.0, window_w);
  const double sy = content.height / std::max(1.0, window_h);
  // Map asks each window for its card's shape, so once the app commits that size this is an exact
  // fit; until then, or for an app that refuses the size, the edge is cropped instead of leaving
  // bare card behind it. The card is the window's shape less the same inset on every side, so a
  // short or narrow window is up to about 10% off it. Within 15%, the window is stretched to fit
  // exactly (hard to see at Map size), so its rounded corners are the card's: Hyprland rounds a
  // window's own outline, which a crop would cut square. Further off (mid-resize, or an app
  // refusing its size), it is cropped.
  if (std::abs(sx / sy - 1.0) < 0.15) return {sx, sy};
  const double cover = std::max(sx, sy);
  return {cover, cover};
}

// A window-local logical point (an agent's mark) where it is drawn on the card.
inline holodesk::canvas::Point windowPointOnCard(const holodesk::canvas::Bounds& content,
                                                 const CardFit& fit,
                                                 holodesk::canvas::Point window_local) noexcept {
  return {content.x + window_local.x * fit.scale_x, content.y + window_local.y * fit.scale_y};
}

// The margin a dialog keeps inside its window's card (dialogBoxOnCard), so the card around it reads
// as the window it belongs to.
inline constexpr double kDialogInsetDip = 12.0;

// Where a dialog of a Map-only window is drawn on that window's card: its logical size
// (`dialog_w` x `dialog_h`) at the window's own scale on the card (`anchor_fit`), so the two keep
// their real proportions; shrunk uniformly when that doesn't fit inside the content less
// kDialogInsetDip a side (less on a tiny card); centred on the content. Always inside `content`.
inline holodesk::canvas::Bounds dialogBoxOnCard(const holodesk::canvas::Bounds& content,
                                                const CardFit& anchor_fit, double dialog_w,
                                                double dialog_h) noexcept {
  const double cw = std::max(0.0, content.width), ch = std::max(0.0, content.height);
  const double inset = std::clamp(std::min(cw, ch) / 8.0, 0.0, kDialogInsetDip);
  const double room_w = cw - 2.0 * inset, room_h = ch - 2.0 * inset;
  // std::max(0.0, x) also turns a NaN into 0.
  double w = std::max(0.0, dialog_w) * std::max(0.0, anchor_fit.scale_x);
  double h = std::max(0.0, dialog_h) * std::max(0.0, anchor_fit.scale_y);
  double shrink = 1.0;
  if (w > room_w) shrink = std::min(shrink, room_w / w);
  if (h > room_h) shrink = std::min(shrink, room_h / h);
  w *= shrink;
  h *= shrink;
  return {content.x + (cw - w) / 2.0, content.y + (ch - h) / 2.0, w, h};
}

// How much of a tile lies on `screen`, as a share of the smaller of the tile and the screen, so a
// tile wider than the screen counts as all in view when it covers it. None for an empty tile.
inline std::optional<double> tileShare(const holodesk::canvas::Bounds& tile,
                                       const holodesk::canvas::Bounds& screen) noexcept {
  const double whole = std::min(tile.width * tile.height, screen.width * screen.height);
  if (!(whole >= 1.0)) return std::nullopt;
  const double w = std::min(tile.right(), screen.right()) - std::max(tile.x, screen.x);
  const double h = std::min(tile.bottom(), screen.bottom()) - std::max(tile.y, screen.y);
  return std::max(0.0, w) * std::max(0.0, h) / whole;
}

// An agent dialog hides while its window's tile is scrolled out of view: once less than
// this share of the tile is on screen...
inline constexpr double kDialogHideBelowShare = 0.4;
// ...and shows again once this much is. Between the two it stays as it was, so a swipe resting
// near half doesn't hide and show it every frame.
inline constexpr double kDialogShowFromShare = 0.6;

// Whether the dialog is out of view now, from whether it was and the tile's share on screen (none:
// not a tile in view or out of it, so never out of view).
inline bool nextOutOfView(bool was_out, std::optional<double> share) noexcept {
  if (!share) return false;
  if (*share < kDialogHideBelowShare) return true;
  if (*share >= kDialogShowFromShare) return false;
  return was_out;
}

// The top left that centres a `w` x `h` window on `tile`, kept inside `area`; one larger than the
// area keeps its top left there.
inline holodesk::canvas::Point centredInArea(const holodesk::canvas::Bounds& tile, double w,
                                             double h, const holodesk::canvas::Bounds& area) noexcept {
  const auto keep = [](double at, double lo, double hi) { return std::max(lo, std::min(at, hi)); };
  return {keep(tile.x + (tile.width - w) / 2.0, area.x, area.right() - w),
          keep(tile.y + (tile.height - h) / 2.0, area.y, area.bottom() - h)};
}

// Quantize renderText maxWidth to 16 px physical buckets so resizing/zooming doesn't
// thrash Hyprland's synchronous Pango+Cairo+GL text upload every frame.
inline int quantizeTextMaxWidthPx(double logical_width, double mon_scale) noexcept {
  if (!(logical_width > 0.0) || !(mon_scale > 0.0)) return 0;
  const int raw_px = static_cast<int>(std::floor(logical_width * mon_scale));
  if (raw_px < 16) return std::max(0, raw_px);
  return (raw_px / 16) * 16;
}

}  // namespace omarchy::canvas
