// SPDX-License-Identifier: MIT
// A canvas workspace's Working mode as a row: the windows picked in the Map as a row of columns
// that scrolls sideways. On XREAL glasses, and on the laptop too unless `laptop` is off.
//
// - A column keeps how it is sized (ColumnSize), not a width: its width is worked out from that on
//   the screen the row is on (screenWidths), so it changes with the screen. Each screen has a
//   default width and a full width, shares of its own view: on the glasses `width` (40%) and
//   `full_width` (50%), on the laptop `laptop_width` (half) and `laptop_full_width` (all of it).
// - A column alone in the row is full width; from two on, the columns sized automatically are the
//   default width while that many fit in the view, and the minimum (`min_width`,
//   `laptop_min_width`) once they don't: on the glasses two windows are 40% each, and from three
//   on 30% each (the row scrolling from four); on the laptop two are a 50/50 split and more
//   scroll. SUPER+F makes a column full width whatever else is in the row, and a column resized by
//   hand keeps its width as a multiple of the default, so it scales with the screen too.
// - The row opens at the stop nearest where its windows sat across the Map, and scrolls with any
//   number of windows: a row narrower than the view from one edge of it to the other, a wider one
//   from its leftmost column centered to its rightmost one centered. A window alone stays centered.
// - A column holds up to `max_stack` windows on top of each other.
//
// Header-only and Hyprland-free so tests/plugin_core_tests.cc can drive it; canvas_algorithm.cpp
// applies it to Hyprland's layout targets.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace omarchy::canvas::row {

enum class NewWindow { kAspect, kColumn };

struct Settings {
  bool enabled = true;
  // Shares of the screen's view: the default width, and full width (a column alone, or SUPER+F).
  double width = 0.40;
  double full_width = 0.50;
  double laptop_width = 0.50;
  double laptop_full_width = 1.0;
  // What a column sized automatically drops to once the default width no longer fits them all;
  // never more than the default width.
  double min_width = 0.30;
  double laptop_min_width = 0.50;
  int max_stack = 2;
  NewWindow new_window = NewWindow::kAspect;
  int scroll_fingers = 3;
  double scroll_speed = 1.0;
  bool snap_to_center = true;
  bool follow_focus = true;
  // The row on other screens than the glasses (the laptop) too.
  bool laptop = true;
};

// A window's place in the row, no larger than its maximum size and centered in it: as Hyprland's
// pseudotiling does, so a window that says how large it can be (the welcome window keeps to half
// the screen) isn't stretched over its whole column. A maximum of 0 (or none, or not finite) on a
// side is no limit there.
struct Place {
  double x = 0, y = 0, w = 0, h = 0;
};
inline Place withinMaxSize(Place p, double max_w, double max_h) {
  const auto limit = [](double have, double most) {
    return std::isfinite(most) && most >= 1.0 && most < have ? most : have;
  };
  const double w = limit(p.w, max_w);
  const double h = limit(p.h, max_h);
  return {p.x + (p.w - w) / 2.0, p.y + (p.h - h) / 2.0, w, h};
}

// Each column at least as wide as the widest minimum width its windows ask for (0 or less: none),
// never wider than the view: a window that says it needs more room (the welcome window asks for
// about two thirds of the screen) gets a wider column, and the row scrolls if they no longer fit.
inline std::vector<double> atLeastMinWidths(std::vector<double> widths, std::span<const double> mins,
                                            double view_w) {
  for (std::size_t i = 0; i < widths.size() && i < mins.size(); ++i)
    if (std::isfinite(mins[i]) && mins[i] > widths[i]) widths[i] = std::min(mins[i], view_w);
  return widths;
}

// The maximum size each window in a row asked for last: a window that asks for a new one (the
// welcome window, once its checklist has loaded) is laid out again, as Hyprland doesn't relayout a
// tiled window for it. The first sighting is what the row already used.
template <class Id>
class MaxSizeWatch {
 public:
  // True when `id`'s maximum (0 or less: none) differs from the last one seen.
  bool changed(Id id, double w, double h) {
    const auto [it, first] = seen_.try_emplace(id, Size{w, h});
    if (first || (it->second.w == w && it->second.h == h)) return false;
    it->second = {w, h};
    return true;
  }
  void forget(Id id) { seen_.erase(id); }

 private:
  struct Size {
    double w = 0, h = 0;
  };
  std::map<Id, Size> seen_;
};

// A width set by hand can go narrower than the defaults, but not away.
inline constexpr double kMinWidth = 0.05;
inline constexpr double kMaxWidth = 1.0;
inline constexpr int kMaxStackLimit = 4;

inline NewWindow parseNewWindow(std::string_view s) {
  return s == "column" ? NewWindow::kColumn : NewWindow::kAspect;
}

// Values from the config file, kept to what the layout can do.
inline Settings sanitized(Settings s) {
  const auto width = [](double v, double fallback) {
    return std::isfinite(v) ? std::clamp(v, kMinWidth, kMaxWidth) : fallback;
  };
  s.width = width(s.width, 0.40);
  s.full_width = width(s.full_width, 0.50);
  s.laptop_width = width(s.laptop_width, 0.50);
  s.laptop_full_width = width(s.laptop_full_width, 1.0);
  s.min_width = width(s.min_width, 0.30);
  s.laptop_min_width = width(s.laptop_min_width, 0.50);
  s.max_stack = std::clamp(s.max_stack, 1, kMaxStackLimit);
  // Two fingers are app scrolling; Hyprland's swipes start at three.
  s.scroll_fingers = std::clamp(s.scroll_fingers, 3, 5);
  s.scroll_speed = std::isfinite(s.scroll_speed) ? std::clamp(s.scroll_speed, 0.1, 10.0) : 1.0;
  return s;
}

// Which way a three-finger swipe goes, from its motion so far: undecided until it has moved
// `decide_at`, then sideways only when clearly so (more than twice as far across as up or down),
// so a swipe down that starts a little askew is never taken for a scroll of the row.
enum class SwipeAxis { kUndecided, kSideways, kOther };
inline constexpr double kSidewaysDominance = 2.0;

inline SwipeAxis swipeAxis(double total_x, double total_y, double decide_at) {
  const double ax = std::abs(total_x), ay = std::abs(total_y);
  if (ax < decide_at && ay < decide_at) return SwipeAxis::kUndecided;
  return ax > kSidewaysDominance * ay ? SwipeAxis::kSideways : SwipeAxis::kOther;
}

// Whether a canvas workspace's Working mode is the row on this screen.
inline bool wantedOn(const Settings& s, bool glasses) {
  return s.enabled && (glasses || s.laptop);
}

// The widths a screen gives the row's columns, in pixels: its view (the usable width, inside
// Omarchy's outer gaps), its default width and its full width.
struct ScreenWidths {
  double view = 0;
  double normal = 0;
  double full = 0;
  double min = 0;  // the least a column sized automatically shrinks to, at most `normal`
};

inline ScreenWidths screenWidths(const Settings& s, bool glasses, double view_w) {
  if (!(view_w > 0.0)) return {};
  const double normal = (glasses ? s.width : s.laptop_width) * view_w;
  return {view_w, normal, (glasses ? s.full_width : s.laptop_full_width) * view_w,
          std::min(normal, (glasses ? s.min_width : s.laptop_min_width) * view_w)};
}

// How a column is sized. kAuto: full width while it is the only column, the default width from
// two on. kFull: SUPER+F, full width whatever else is in the row. kCustom: resized by hand, `scale`
// times the default width.
enum class ColumnSize { kAuto, kFull, kCustom };

struct ColumnSizing {
  ColumnSize size = ColumnSize::kAuto;
  double scale = 1.0;
  // An automatic column that keeps its window's fixed shape (an aspect tag) instead, in pixels.
  std::optional<double> shaped = std::nullopt;
};

// Each column's width in pixels on a screen, never narrower than kMinWidth of its view nor wider
// than the view.
inline std::vector<double> columnWidths(std::span<const ColumnSizing> columns, const ScreenWidths& sw) {
  const auto held = [&](double w) { return std::clamp(w, kMinWidth * sw.view, sw.view); };
  const auto sized = [&](const ColumnSizing& c) -> std::optional<double> {
    if (c.size == ColumnSize::kFull) return sw.full;
    if (c.size == ColumnSize::kCustom) return c.scale * sw.normal;
    if (c.shaped) return *c.shaped;
    return std::nullopt;
  };
  // The columns sized automatically are the default width while that many of them fit in what the
  // others leave of the view, and the minimum once they don't (then the row may scroll).
  double taken = 0;
  int automatic = 0;
  for (const auto& c : columns) {
    if (const auto w = sized(c)) taken += held(*w);
    else ++automatic;
  }
  const double share = automatic > 0 ? (sw.view - taken) / automatic : 0;
  const double fitted = share >= sw.normal - 0.5 ? sw.normal : sw.min;
  std::vector<double> out;
  out.reserve(columns.size());
  for (const auto& c : columns) {
    const auto w = sized(c);
    out.push_back(held(w ? *w : columns.size() == 1 ? sw.full : fitted));
  }
  return out;
}

// A width resized by hand to `px` pixels, as a multiple of the screen's default width, held to
// what columnWidths allows.
inline double customScale(double px, const ScreenWidths& sw) {
  if (!(sw.normal > 0.0)) return 1.0;
  return std::clamp(px, kMinWidth * sw.view, sw.view) / sw.normal;
}

inline double totalWidth(std::span<const double> widths) {
  double t = 0;
  for (double w : widths) t += w;
  return t;
}

struct Bounds {
  double min = 0;
  double max = 0;
};

// The offset moves the row left (positive) or right (negative) of centered. It goes as far as
// whichever is farther: the row against an edge of the view, or its leftmost or rightmost column
// at the center of the view.
inline Bounds scrollBounds(std::span<const double> widths, double view_w) {
  if (widths.empty()) return {};
  const double total = totalWidth(widths);
  const double slack = std::max(0.0, (view_w - total) / 2.0);
  return {std::min((widths.front() - total) / 2.0, -slack),
          std::max((total - widths.back()) / 2.0, slack)};
}

// Off the glasses a window alone stays centered: it is as wide as the laptop's view (full width),
// so it doesn't open where its card sat in the Map, scroll, or settle against an edge. On the
// glasses it scrolls with the fingers, but opens and settles centered unless `snap_to_center` is
// off.
inline bool centeredAlone(std::span<const double> widths, bool glasses) {
  return widths.size() == 1 && !glasses;
}

// Half a pixel of slack, so a window as wide as the view counts as not scrolling.
inline bool scrollable(std::span<const double> widths, double view_w) {
  const Bounds b = scrollBounds(widths, view_w);
  return b.max - b.min > 0.5;
}

inline double clampOffset(double offset, std::span<const double> widths, double view_w) {
  const Bounds b = scrollBounds(widths, view_w);
  return std::clamp(offset, b.min, b.max);
}

// Each column's left edge, in the same coordinates as `view_x`.
inline std::vector<double> columnLefts(std::span<const double> widths, double view_x,
                                       double view_w, double offset) {
  std::vector<double> out;
  out.reserve(widths.size());
  double x = view_x + (view_w - totalWidth(widths)) / 2.0 - offset;
  for (double w : widths) {
    out.push_back(x);
    x += w;
  }
  return out;
}

// The offset that centers column `i`.
inline double centeringOffset(std::span<const double> widths, size_t i) {
  double before = 0;
  for (size_t k = 0; k < i && k < widths.size(); ++k) before += widths[k];
  const double w = i < widths.size() ? widths[i] : 0;
  return before + w / 2.0 - totalWidth(widths) / 2.0;
}

// Leaving the Map: the offset that puts the windows' average center at `fraction` of the view's
// width, where the picked cards' average center was across the Map. `windows` counts the windows
// in each column, so a column of two weighs twice. Kept within the scroll limits, so a row
// narrower than the view opens wholly on it.
inline double anchoredOffset(std::span<const double> widths, std::span<const int> windows,
                             double fraction, double view_w) {
  if (widths.empty() || !std::isfinite(fraction)) return 0;
  const auto lefts = columnLefts(widths, 0, view_w, 0);
  double sum = 0;
  double count = 0;
  for (size_t i = 0; i < widths.size(); ++i) {
    const double n = i < windows.size() ? std::max(1, windows[i]) : 1;
    sum += n * (lefts[i] + widths[i] / 2.0);
    count += n;
  }
  return clampOffset(sum / count - std::clamp(fraction, 0.0, 1.0) * view_w, widths, view_w);
}

// The offset that puts the line between columns `i` and `i + 1` at the center of the view, half of
// each showing.
inline double betweenOffset(std::span<const double> widths, size_t i) {
  double before = 0;
  for (size_t k = 0; k <= i && k < widths.size(); ++k) before += widths[k];
  return before - totalWidth(widths) / 2.0;
}

// Where the row can settle when the fingers lift.
// - On the glasses: each window centered, and halfway between each two neighbors (the line between
//   them centered), as far as the row scrolls.
// - On the laptop (`laptop`), like a filmstrip: each window against the view's left edge, never
//   leaving room past the row's right end. With half-width windows that is a pair side by side,
//   and one swipe moves on by one window; a row that fits the view stays put.
// A row that doesn't scroll (a lone window on the laptop) stays centered.
inline std::vector<double> snapStops(std::span<const double> widths, double view_w, bool laptop = false) {
  if (!scrollable(widths, view_w)) return {0.0};
  std::vector<double> stops;
  if (laptop) {
    const double total = totalWidth(widths);
    if (total <= view_w + 0.5) return {0.0};
    // The first window against the left edge, the last against the right.
    const double lo = (view_w - total) / 2.0, hi = -lo;
    double before = 0;
    for (double w : widths) {
      stops.push_back(std::clamp(before + lo, lo, hi));
      before += w;
    }
  } else {
    const Bounds b = scrollBounds(widths, view_w);
    for (size_t i = 0; i < widths.size(); ++i) {
      stops.push_back(centeringOffset(widths, i));
      if (i + 1 < widths.size()) stops.push_back(betweenOffset(widths, i));
    }
    for (double& s : stops) s = std::clamp(s, b.min, b.max);
  }
  std::ranges::sort(stops);
  const auto same = std::ranges::unique(stops, [](double a, double c) { return std::abs(a - c) < 0.5; });
  stops.erase(same.begin(), same.end());
  return stops;
}

// The nearest stop to `offset`.
inline double snapOffset(std::span<const double> widths, double offset, double view_w,
                         bool laptop = false) {
  double best = clampOffset(offset, widths, view_w);
  double best_distance = -1;
  for (double stop : snapStops(widths, view_w, laptop)) {
    const double distance = std::abs(stop - offset);
    if (best_distance < 0 || distance < best_distance) {
      best = stop;
      best_distance = distance;
    }
  }
  return best;
}

// Leaving the Map when the row settles on stops (`snap_to_center`): the stop nearest where the Map
// had the windows (anchoredOffset). The row opens only where a swipe could also leave it, never in
// between, so a window alone on the glasses opens centered.
inline double openingOffset(std::span<const double> widths, std::span<const int> windows,
                            double fraction, double view_w, bool laptop) {
  return snapOffset(widths, anchoredOffset(widths, windows, fraction, view_w), view_w, laptop);
}

// A swipe that moved the row this share of the view's width moves on to the next stop.
inline constexpr double kSnapCommitShare = 0.02;

// Lifting the fingers after a swipe that started at `from`. Once the row has moved
// kSnapCommitShare of the view, it settles on the nearest stop on the side it moved toward, so a
// short swipe is enough to move on. Short of that it goes back to the nearest stop.
inline double snapToward(std::span<const double> widths, double offset, double from,
                         double view_w, bool laptop = false) {
  const double moved = offset - from;
  if (std::abs(moved) < kSnapCommitShare * view_w) return snapOffset(widths, offset, view_w, laptop);
  const double direction = moved > 0 ? 1.0 : -1.0;
  std::optional<double> best;
  for (double stop : snapStops(widths, view_w, laptop)) {
    if ((stop - from) * direction <= 0.5) continue;
    if (!best || std::abs(stop - offset) < std::abs(*best - offset)) best = stop;
  }
  return best ? *best : snapOffset(widths, offset, view_w, laptop);
}

// The smallest change of offset that shows all of column `i`, or centers it when it is wider
// than the view.
inline double revealOffset(std::span<const double> widths, size_t i, double offset, double view_w) {
  if (i >= widths.size()) return clampOffset(offset, widths, view_w);
  if (widths[i] >= view_w) return clampOffset(centeringOffset(widths, i), widths, view_w);
  const auto lefts = columnLefts(widths, 0, view_w, offset);
  const double left = lefts[i];
  const double right = left + widths[i];
  if (left < 0) offset += left;
  else if (right > view_w) offset += right - view_w;
  return clampOffset(offset, widths, view_w);
}

// Where a new window goes, next to the focused one: under it in the same column, or in a new
// column to its right.
enum class Placement { kBelow, kNewColumnRight };

inline Placement placeNew(const Settings& s, double focused_w, double focused_h, int column_count) {
  if (column_count >= s.max_stack) return Placement::kNewColumnRight;
  if (s.new_window == NewWindow::kColumn) return Placement::kNewColumnRight;
  // Dwindle splits along the longer side.
  return focused_h > focused_w ? Placement::kBelow : Placement::kNewColumnRight;
}

// SUPER+J (dwindle's `togglesplit`) on the window at `index` of `column`, whose column holds
// `counts[column]` windows: as in dwindle, two side by side stack and two stacked go side by side.
// - In a shared column it goes into a column of its own: left of the rest from the top, right of
//   them otherwise.
// - Alone, it stacks with the column to its right, the left column's windows on top. With no room
//   there (no column, or that one already `max_stack` high), with the column to its left instead.
//   With room on neither side nothing changes.
struct SplitToggle {
  enum class Kind { kNone, kStack, kUnstack } kind = Kind::kNone;
  // kStack: the column it stacks with. kUnstack: where its own column goes (`column` puts it left
  // of the rest, `column + 1` right of them).
  size_t at = 0;
};

inline SplitToggle toggleSplit(std::span<const int> counts, size_t column, size_t index,
                               int max_stack) {
  using Kind = SplitToggle::Kind;
  if (column >= counts.size()) return {};
  if (counts[column] > 1) return {Kind::kUnstack, index == 0 ? column : column + 1};
  const auto room = [&](size_t n) { return n < counts.size() && counts[n] < max_stack; };
  if (room(column + 1)) return {Kind::kStack, column + 1};
  if (column > 0 && room(column - 1)) return {Kind::kStack, column - 1};
  return {};
}

// The heights in a column of `count` windows, top to bottom. `split` is the top window's share
// when there are two.
inline std::vector<double> stackHeights(int count, double split, double view_h) {
  std::vector<double> out;
  if (count <= 0) return out;
  if (count == 2) {
    const double top = std::clamp(split, 0.1, 0.9) * view_h;
    return {top, view_h - top};
  }
  out.assign(static_cast<size_t>(count), view_h / count);
  return out;
}

// --- Converting from and to the Map's arrangement --------------------------------------------

// A binary split tree over window indices, the shape of the plugin's TargetArrangement.
struct Tree {
  int leaf = -1;       // a window index, for a leaf
  bool across = true;  // children side by side (true) or stacked (false)
  double ratio = 0.5;  // the first child's share
  std::vector<Tree> children;

  bool isLeaf() const { return children.empty(); }
  static Tree window(int index) { return Tree{index, true, 0.5, {}}; }
  static Tree split(bool across, double ratio, Tree first, Tree second) {
    Tree t{-1, across, ratio, {}};
    t.children.push_back(std::move(first));
    t.children.push_back(std::move(second));
    return t;
  }
};

struct Column {
  std::vector<int> windows;  // top to bottom
  double split = 0.5;
};

namespace detail {
inline void leavesOf(const Tree& t, std::vector<int>& out) {
  if (t.isLeaf()) {
    if (t.leaf >= 0) out.push_back(t.leaf);
    return;
  }
  for (const auto& c : t.children) leavesOf(c, out);
}

inline void columnsOf(const Tree& t, int max_stack, std::vector<Column>& out) {
  if (t.isLeaf()) {
    if (t.leaf >= 0) out.push_back({{t.leaf}, 0.5});
    return;
  }
  if (t.across) {
    for (const auto& c : t.children) columnsOf(c, max_stack, out);
    return;
  }
  // Stacked: the windows top to bottom, up to `max_stack` a column.
  std::vector<int> leaves;
  leavesOf(t, leaves);
  const double split = leaves.size() == 2 ? std::clamp(t.ratio, 0.1, 0.9) : 0.5;
  for (size_t i = 0; i < leaves.size(); i += static_cast<size_t>(max_stack)) {
    Column col;
    col.split = split;
    for (size_t k = i; k < leaves.size() && k < i + static_cast<size_t>(max_stack); ++k) {
      col.windows.push_back(leaves[k]);
    }
    out.push_back(std::move(col));
  }
}
}  // namespace detail

// The Map's arrangement as columns, left to right: a side-by-side split makes separate columns
// and a stacked one shares a column, `max_stack` windows at most.
inline std::vector<Column> columnsFromTree(const Tree& t, int max_stack) {
  std::vector<Column> out;
  detail::columnsOf(t, std::max(1, max_stack), out);
  return out;
}

// The row as a split tree for dwindle, so leaving the glasses keeps the order: columns side by
// side, sharing in proportion to their widths, and a shared column stacked.
inline Tree treeFromColumns(std::span<const Column> columns, std::span<const double> widths) {
  // A column of k windows: the top one, then the rest, each split taking 1/k off the top.
  const auto column_tree = [](const Column& c) {
    const auto chain = [&c](auto& self, size_t from) -> Tree {
      const size_t left = c.windows.size() - from;
      if (left == 1) return Tree{c.windows[from], true, 0.5, {}};
      const double ratio = c.windows.size() == 2 ? c.split : 1.0 / static_cast<double>(left);
      Tree node{-1, false, ratio, {}};
      node.children.push_back(Tree{c.windows[from], true, 0.5, {}});
      node.children.push_back(self(self, from + 1));
      return node;
    };
    return chain(chain, 0);
  };
  std::vector<Column> kept;
  std::vector<double> kept_widths;
  for (size_t i = 0; i < columns.size(); ++i) {
    if (columns[i].windows.empty()) continue;
    kept.push_back(columns[i]);
    kept_widths.push_back(i < widths.size() && widths[i] > 0 ? widths[i] : 1.0);
  }
  if (kept.empty()) return {};
  // Right-leaning: column 0 | (column 1 | (...)).
  Tree root = column_tree(kept.back());
  double rest = kept_widths.back();
  for (size_t i = kept.size() - 1; i-- > 0;) {
    const double share = kept_widths[i] / (kept_widths[i] + rest);
    Tree node{-1, true, share, {}};
    node.children.push_back(column_tree(kept[i]));
    node.children.push_back(std::move(root));
    root = std::move(node);
    rest += kept_widths[i];
  }
  return root;
}

// Windows already tiled on screen (dwindle's boxes) as columns: left to right by their left
// edge, and a window that starts within an earlier window's span sits under it, while there is
// room in that column.
struct Box {
  int id = -1;
  double x = 0, y = 0, w = 0, h = 0;
};

inline std::vector<Column> columnsFromBoxes(std::vector<Box> boxes, int max_stack) {
  std::ranges::sort(boxes, [](const Box& a, const Box& b) {
    if (std::abs(a.x - b.x) > 1.0) return a.x < b.x;
    return a.y < b.y;
  });
  std::vector<Column> out;
  std::vector<std::pair<double, double>> spans;  // each column's x span
  for (const auto& b : boxes) {
    const double center = b.x + b.w / 2.0;
    bool placed = false;
    for (size_t i = 0; i < out.size(); ++i) {
      if (static_cast<int>(out[i].windows.size()) >= std::max(1, max_stack)) continue;
      if (center > spans[i].first && center < spans[i].second) {
        out[i].windows.push_back(b.id);
        placed = true;
        break;
      }
    }
    if (!placed) {
      out.push_back({{b.id}, 0.5});
      spans.emplace_back(b.x, b.x + b.w);
    }
  }
  return out;
}

}  // namespace omarchy::canvas::row
