// SPDX-License-Identifier: MIT
// The breadcrumb at the Map's top-left that says which window group the Map shows: a home icon for
// the top, then each group from the top down to the one viewed, " / " between them. Clicking a
// level above the one viewed goes straight there (WorkspaceCanvasState::jumpTo). Where each part
// sits and which a point is on, from the widths its text was drawn at: portable (no Hyprland), so
// tests/plugin_core_tests.cc drives it. render_chrome.cpp measures and draws it and keeps what it
// drew per workspace (drawnBreadcrumb); input.cpp hit-tests that.
#pragma once

#include "canvas_core/layout_types.h"
#include "canvas_groups.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace omarchy::canvas::breadcrumb {

// The pill: kInset in from the left of the part of the Map UI may use (the edge markers' inset),
// its top where anchorTop() puts it, kHeight tall (a touch under a card's title bar), kPillPad inside
// its ends.
inline constexpr double kInset = 8;
inline constexpr double kHeight = 28;
inline constexpr double kPillPad = 4;
// Each level's title has this much room either side of its text: its hover box and hit area.
inline constexpr double kLabelPad = 6;
// A title wider than this is cut short as it is drawn (logical px).
inline constexpr double kMaxTitleWidth = 180;
// Past this share of the view's width, a path of four or more groups keeps home, the first group
// and the last two, with a "…" for the ones between.
inline constexpr double kMaxViewShare = 0.45;

// U+F015, Font Awesome's house as Nerd Fonts carry it, written as an escape as the title bars'
// pencil is. Omarchy's monospace, the family the Map's chrome text is drawn in, is a Nerd Font (the
// shell's bar draws Nerd Font icons in it too), so no other glyph stands in for it.
inline constexpr std::string_view kHomeGlyph = "\uF015";
inline constexpr std::string_view kSeparator = "/";
inline constexpr std::string_view kEllipsis = "\u2026";

enum class Kind : std::uint8_t { kHome, kGroup, kSeparator, kEllipsis };

struct Segment {
  Kind kind = Kind::kHome;
  // Home and a group: the level a click on it goes to.
  LevelId level = kTopLevel;
  // A group: where it is in the path (layout's `path`, Widths::groups).
  std::size_t index = 0;
  // Its hover box and hit area: the pill's height, the text and its padding wide.
  holodesk::canvas::Bounds box;
  // Where its text is drawn, left-aligned and centred in the pill's height.
  holodesk::canvas::Bounds text;
  // The level the Map shows: emphasised, and not a link.
  bool current = false;

  bool clickable() const noexcept { return (kind == Kind::kHome || kind == Kind::kGroup) && !current; }
};

// The gap between the top of the usable view (the bar's bottom edge) and the pill's top: a sliver,
// so the pill reads as sitting just under the bar.
inline constexpr double kTopGap = 4;

// Where the pill's top edge is (monitor-local logical px). `reserved_top`: the area reserved at the
// monitor's top (Hyprland's reserved area, the bar's; the work area starts below it), not counting
// gaps_out or the Map's band margin. `safe_top`: the glasses' safe area's top inset (0 elsewhere).
// kTopGap below the lower of the two: just under the bar, or with none, just inside the top of the
// screen or the safe area.
inline double anchorTop(double reserved_top, double safe_top) {
  return std::max({0.0, reserved_top, safe_top}) + kTopGap;
}

struct Layout {
  holodesk::canvas::Bounds pill;
  std::vector<Segment> segments;
};

// How wide each part's text is drawn (logical px).
struct Widths {
  double home = 0;
  std::vector<double> groups;  // the path's, in its order
  double separator = 0;
  double ellipsis = 0;
};

// `path` is the groups from the one at the top down to the one viewed (empty at the top level),
// `widths` their texts', `area` the part of the Map's view UI may use (the work area; on the
// glasses, inside their safe area), which sets its left edge and how wide it may grow before a
// long path is cut, and `top` where its top is (anchorTop()). Home first, then each group, a
// separator before each.
inline Layout layout(const std::vector<LevelId>& path, const Widths& widths, const holodesk::canvas::Bounds& area,
                     double top) {
  Layout out;
  const std::size_t n = path.size();
  const auto title_w = [&](std::size_t i) {
    return std::clamp(i < widths.groups.size() ? widths.groups[i] : 0.0, 0.0, kMaxTitleWidth);
  };
  const auto label_w = [](double text) { return text + 2 * kLabelPad; };
  double full = 2 * kPillPad + label_w(std::max(0.0, widths.home));
  for (std::size_t i = 0; i < n; ++i) full += widths.separator + label_w(title_w(i));
  const bool collapse = n > 3 && full > kMaxViewShare * area.width;

  const double y = top;
  double x = area.x + kInset + kPillPad;
  const auto label = [&](Kind kind, LevelId level, std::size_t index, double text_w, bool current) {
    const double w = label_w(text_w);
    out.segments.push_back({kind, level, index, {x, y, w, kHeight}, {x + kLabelPad, y, text_w, kHeight}, current});
    x += w;
  };
  const auto mark = [&](Kind kind, double w) {
    out.segments.push_back({kind, kTopLevel, 0, {x, y, w, kHeight}, {x, y, w, kHeight}, false});
    x += w;
  };
  label(Kind::kHome, kTopLevel, 0, std::max(0.0, widths.home), n == 0);
  for (std::size_t i = 0; i < n; ++i) {
    if (collapse && i > 0 && i < n - 2) {
      if (i == 1) {
        mark(Kind::kSeparator, widths.separator);
        mark(Kind::kEllipsis, widths.ellipsis);
      }
      continue;
    }
    mark(Kind::kSeparator, widths.separator);
    label(Kind::kGroup, path[i], i, title_w(i), i + 1 == n);
  }
  const double left = area.x + kInset;
  out.pill = {left, y, x + kPillPad - left, kHeight};
  return out;
}

// Whether `p` is on the pill: a press there is the breadcrumb's, link or not.
inline bool contains(const Layout& l, holodesk::canvas::Point p) {
  return !l.segments.empty() && l.pill.contains(p);
}

// The link `p` is on (an index into l.segments), if any.
inline std::optional<std::size_t> linkAt(const Layout& l, holodesk::canvas::Point p) {
  if (!contains(l, p)) return std::nullopt;
  for (std::size_t i = 0; i < l.segments.size(); ++i)
    if (l.segments[i].clickable() && l.segments[i].box.contains(p)) return i;
  return std::nullopt;
}

// The level a click at `p` goes to, if it is on a link.
inline std::optional<LevelId> levelAt(const Layout& l, holodesk::canvas::Point p) {
  const auto i = linkAt(l, p);
  if (!i) return std::nullopt;
  return l.segments[*i].level;
}

// What a press at `p` does to the breadcrumb. `on_marker`: an edge marker drawn over it is there,
// and keeps its own presses. `primary`: the left button. `pick_held`: SUPER or Shift, whose clicks
// gather a pick; jumping would drop it unseen, so the press is taken and goes nowhere.
struct Press {
  bool taken = false;              // the breadcrumb's: nothing beneath sees it
  std::optional<LevelId> jump;     // the level to go straight to
};
inline Press press(const Layout& l, holodesk::canvas::Point p, bool on_marker, bool primary, bool pick_held) {
  Press out;
  if (on_marker || !contains(l, p)) return out;
  out.taken = true;
  if (primary && !pick_held) out.jump = levelAt(l, p);
  return out;
}

// The link to light under the pointer (monitor-local; none off the monitor): only where a press
// would be the breadcrumb's. Not while the Map yields the pointer (`map_has_pointer` false: the
// bar, a dialog or popup above the Map), over an edge marker, or while a gesture is under way (a
// pan, a marquee or a drag passing over it).
inline std::optional<std::size_t> litLink(const Layout& l, std::optional<holodesk::canvas::Point> pointer,
                                          bool map_has_pointer, bool on_marker, bool gesture_active) {
  if (!pointer || !map_has_pointer || on_marker || gesture_active) return std::nullopt;
  return linkAt(l, *pointer);
}

}  // namespace omarchy::canvas::breadcrumb
