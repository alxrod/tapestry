// SPDX-License-Identifier: MIT
// A window's outline: the ring tapestry puts around a window or its Map card to say something
// about it (the Map's selection, an agent working in it, the tour pointing at it), and the label
// it may carry. One description for every use, so each looks and behaves as the others do:
//
//   - a Map card (render_chrome.cpp, renderCardChromeOver): outline::forCard;
//   - a window in focus mode (window_outline.cpp): outline::forWindow, which Hyprland draws as the
//     window's own border, so its focus fades, rules and fullscreen keep working, its label a
//     window decoration of tapestry's;
//   - the onboarding tour's highlight (render_chrome.cpp, renderTourHighlight): outline::forTour.
//
// drawOutline (outline_render.hpp) draws one. Header-only and Hyprland-free, so
// tests/plugin_core_tests.cc can drive it.
#pragma once

#include "agent.hpp"
#include "tour_events.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>

namespace omarchy::canvas::outline {

// Where an outline's colours come from.
enum class Paint : uint8_t {
  kActive,    // general:col.active_border
  kInactive,  // general:col.inactive_border
  kWindow,    // the window's own border override (what its outline shows in focus mode), else `fallback`
  kFixed,     // `rgba`
};

enum class LabelStyle : uint8_t {
  // On a pill in the outline's first colour, black or white text, whichever reads better, in the
  // box's top-left corner and kept inside `visible` (tour::pillPlace). The tour's.
  kCornerPill,
  // On a tab standing on the outline's top edge at its left (labelTab), in `fill` with a 1 px
  // `edge` and `ink` text, a dot before it. An agent's name, and with `go` a go-to button after it.
  kTab,
};

struct Label {
  std::string text;
  LabelStyle style = LabelStyle::kCornerPill;
  tour::Rect visible;                 // kCornerPill
  uint32_t fill = 0, edge = 0, ink = 0;  // kTab
  bool go = false;  // kTab: a go-to button after the name (the window the agent works from)

  bool operator==(const Label&) const = default;
};

// The agent's name on a tab in its colours (agent::colourOf). Every claim names its agent. With
// `go`, a go-to button after the name: the caller has found the window the agent works from open,
// and not the claimed window itself (agentGotoWindow).
inline std::optional<Label> agentLabel(const agent::Claim& c, bool go = false) {
  const auto& colour = agent::colourOf(c);
  Label l;
  l.text = c.agent;
  l.style = LabelStyle::kTab;
  l.fill = colour.tab;
  l.edge = colour.ring;
  l.ink = 0xFFFFFFFFu;
  l.go = go;
  return l;
}

struct Outline {
  Paint paint = Paint::kInactive;
  Paint fallback = Paint::kInactive;  // for kWindow on a window with no override
  uint32_t rgba = 0;                  // for kFixed
  bool full = false;                  // general:border_size wide; otherwise a hairline, half of it
  double width = 0;                   // logical px instead of general:border_size, when > 0
  int min_px = 1;                     // never thinner than this many device px
  double gap = 0;                     // logical px from the box to the outline
  std::optional<Label> label;

  bool operator==(const Outline&) const = default;
};

// A Map card's: the selected cards (and the working set's, and a pick) at full width in the
// active border's colours, the others a hairline in the inactive's. A window an agent has
// claimed (`claim`) shows on its card as in focus mode: full width, its name on a tab.
inline Outline forCard(bool highlighted, const agent::Claim* claim, bool go = false) {
  Outline o;
  o.full = highlighted || claim;
  o.fallback = highlighted ? Paint::kActive : Paint::kInactive;
  o.paint = claim ? Paint::kWindow : o.fallback;
  if (claim) o.label = agentLabel(*claim, go);
  return o;
}

// A window group's card: a solid frame in its title bar's colour (`titlebar_rgba`, made opaque),
// general:border_size wide, so the title bar runs on down its sides and along its bottom around
// its see-through body. A picked or selected group, or one a dragged card would join, wears a
// window card's highlight (forCard) instead.
inline Outline forGroupCard(bool highlighted, uint32_t titlebar_rgba) {
  if (highlighted) return forCard(true, nullptr);
  Outline o;
  o.paint = Paint::kFixed;
  o.rgba = titlebar_rgba | 0xFFu;
  o.full = true;
  return o;
}

// A member's thumbnail on a window group's card: a window an agent has claimed (`claim`) wears
// its agent's ring there too, as on its own card, but thin enough for a thumbnail's size and with
// no name tab, which would cover the thumbnail. Others have none: the group's card has the outline.
inline constexpr double kThumbnailRingWidth = 1.5;
inline std::optional<Outline> forThumbnail(const agent::Claim* claim) {
  if (!claim) return std::nullopt;
  Outline o;
  o.paint = Paint::kWindow;
  o.fallback = Paint::kInactive;
  o.full = true;
  o.width = kThumbnailRingWidth;
  return o;
}

// A window's in focus mode, as tapestry overrides Hyprland's: an agent's window (`claim`) wears
// its agent's ring and name; nullopt leaves the window's border to Hyprland (the active border
// when focused).
inline std::optional<Outline> forWindow(const agent::Claim* claim, bool go = false) {
  if (!claim) return std::nullopt;
  Outline o;
  o.paint = Paint::kFixed;
  o.rgba = agent::colourOf(*claim).ring;
  o.full = true;
  o.label = agentLabel(*claim, go);
  return o;
}

// The tour's highlight around a window or its card: a little outside it, wider than a border,
// in the active border's colours, with `label` (if any) on a pill in its corner.
inline constexpr double kTourGap = 4.0;
inline constexpr double kTourWidth = 3.0;
inline Outline forTour(const std::string& label, tour::Rect visible) {
  Outline o;
  o.paint = Paint::kActive;
  o.full = true;
  o.width = kTourWidth;
  o.min_px = 2;
  o.gap = kTourGap;
  if (!label.empty()) {
    o.label = Label{};
    o.label->text = label;
    o.label->visible = visible;
  }
  return o;
}

// The outline's stroke in device px at monitor `scale`, for a configured border of `border_size`.
inline int strokePx(const Outline& o, double border_size, double scale) {
  const double logical = o.width > 0 ? o.width : border_size;
  const int px = o.full ? static_cast<int>(std::llround(logical * scale))
                        : static_cast<int>(std::floor(logical * scale / 2.0));
  return std::max(o.min_px, px);
}

// The ring around a box (logical px): the box grown by the gap.
struct Ring {
  double x = 0, y = 0, w = 0, h = 0;
  double radius = 0;  // its corners, logical px (the box's own corner radius, plus the gap)
};

// A square box (the system's corners are square) gets a square ring: the gap rounds only corners
// that are already round.
inline Ring ringAround(const Outline& o, double x, double y, double w, double h, double corner_radius) {
  Ring r{x - o.gap, y - o.gap, w + 2.0 * o.gap, h + 2.0 * o.gap, 0};
  if (!(corner_radius > 0.0)) return r;
  r.radius = std::max(0.0, std::min({corner_radius + o.gap, r.w / 2.0, r.h / 2.0}));
  return r;
}

// A kTab label: on the ring's top edge, at its left, carrying a name. Logical px, the same on a
// window and on a Map card (the Map's chrome doesn't scale with its zoom either).
inline constexpr double kTabHeight = 18.0;
inline constexpr double kTabPadX = 8.0;
inline constexpr double kTabPip = 6.0;     // the dot before the name, in the ink
inline constexpr double kTabPipGap = 5.0;  // from the dot to the name
inline constexpr double kTabCorner = 4.0;  // its top corners; the bottom ones meet the ring square
inline constexpr double kTabEdge = 1.0;
inline constexpr int kTabTextPt = 11;
// Less room than this for the name, and the box is too small to carry a tab.
inline constexpr double kTabMinText = 12.0;
// The go-to button after the name: a square as tall as the tab, a hairline in the ink before it.
inline constexpr double kTabGoWidth = kTabHeight;
inline constexpr double kTabGoRule = 1.0;
inline constexpr const char* kTabGoGlyph = "\u2197";  // NORTH EAST ARROW

struct Rect {
  double x = 0, y = 0, w = 0, h = 0;
};

struct Tab {
  Rect box;               // the whole tab, edge included
  Rect pip;               // the dot
  double text_x = 0;      // where the name starts
  double text_max_w = 0;  // the most it may take (the rest is cut off with an ellipsis)
  std::optional<Rect> go;  // the go-to button, at the tab's right end (what a click hits)
};

inline bool contains(const Rect& r, double x, double y) {
  return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

// The longest a name can be on a ring whose outer edge is `outer`, rounded `radius` at its
// outer corners; none when the ring is too narrow for a tab. Render the name at this width and
// place the tab with labelTab from what it took. A go-to button takes its width from the name's.
inline std::optional<double> tabTextRoom(Rect outer, double radius, bool go = false) {
  const double straight = outer.w - 2.0 * std::max(0.0, radius);
  const double room = straight - 2.0 * kTabPadX - kTabPip - kTabPipGap - (go ? kTabGoWidth : 0.0);
  if (!(room >= kTabMinText)) return std::nullopt;
  return room;
}

// The tab for a name `text_w` wide on that ring: on top of it, its bottom on the ring's outer
// edge, starting where the top edge turns straight past the rounded corner, so it stands on the
// line rather than beside the curve.
// With `go`, the go-to button closes the tab on the right, after the name's padding.
inline std::optional<Tab> labelTab(Rect outer, double radius, double text_w, bool go = false) {
  const auto room = tabTextRoom(outer, radius, go);
  if (!room) return std::nullopt;
  const double text = std::clamp(text_w, 0.0, *room);
  Tab t;
  t.box = {outer.x + std::max(0.0, radius), outer.y - kTabHeight,
           2.0 * kTabPadX + kTabPip + kTabPipGap + text + (go ? kTabGoWidth : 0.0), kTabHeight};
  t.pip = {t.box.x + kTabPadX, t.box.y + (kTabHeight - kTabPip) / 2.0, kTabPip, kTabPip};
  t.text_x = t.pip.x + kTabPip + kTabPipGap;
  t.text_max_w = *room;
  if (go) t.go = Rect{t.box.x + t.box.w - kTabGoWidth, t.box.y, kTabGoWidth, kTabHeight};
  return t;
}

}  // namespace omarchy::canvas::outline
