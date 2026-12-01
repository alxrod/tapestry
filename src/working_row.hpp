// SPDX-License-Identifier: BSD-3-Clause
// A canvas workspace's Working mode as a row: the windows picked in the Map as a row of columns
// that scrolls sideways. On XREAL glasses, and on the laptop too unless `laptop` is off. Widths are
// fractions of the glasses' view on either screen, so a window keeps its width when they come or go.
//
// - A window alone is `single_window_width` of the view. From two on, every column is
//   `window_width`, so each new window widens the row by that much, past the view's edges.
// - The row opens where its windows sat across the Map, and scrolls with any number of windows:
//   a row narrower than the view from one edge of it to the other, a wider one from its leftmost
//   column centered to its rightmost one centered. Off the glasses a window alone stays centered.
// - A column holds up to `max_stack` windows on top of each other.
//
// Header-only and Hyprland-free so tests/plugin_core_tests.cc can drive it; canvas_algorithm.cpp
// applies it to Hyprland's layout targets.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace omarchy::canvas::row {

enum class NewWindow { kAspect, kColumn };

struct Settings {
  bool enabled = true;
  double single_window_width = 0.40;
  double window_width = 0.30;
  int max_stack = 2;
  NewWindow new_window = NewWindow::kAspect;
  int scroll_fingers = 3;
  double scroll_speed = 1.0;
  bool snap_to_center = true;
  bool follow_focus = true;
  // The row on other screens than the glasses (the laptop) too.
  bool laptop = true;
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
  s.single_window_width = width(s.single_window_width, 0.40);
  s.window_width = width(s.window_width, 0.30);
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

// What the row's width fractions are of, in pixels. On the glasses, their own view. Elsewhere
// (the laptop), the glasses' view too, so a window keeps its width when the glasses come or go:
// as last seen, or else estimated from the glasses' screen width with this screen's margins.
// A column can still be no wider than the view it is in (see clampToView).
inline double widthBasis(bool glasses, double view_w, double screen_w,
                         std::optional<double> glasses_view_w, double glasses_screen_w) {
  if (glasses || !(view_w > 0.0)) return view_w;
  if (glasses_view_w && *glasses_view_w > 0.0) return *glasses_view_w;
  const double estimate = glasses_screen_w - std::max(0.0, screen_w - view_w);
  return estimate > 0.0 ? estimate : view_w;
}

inline std::vector<double> clampToView(std::vector<double> widths, double view_w) {
  for (auto& w : widths) w = std::min(w, view_w);
  return widths;
}

// Each column's width in pixels. `explicit_widths` holds a fraction of the view for a column
// sized by hand, nullopt for one that follows the defaults.
inline std::vector<double> columnWidths(std::span<const std::optional<double>> explicit_widths,
                                        const Settings& s, double view_w) {
  std::vector<double> out;
  out.reserve(explicit_widths.size());
  const double automatic = explicit_widths.size() == 1 ? s.single_window_width : s.window_width;
  for (const auto& w : explicit_widths) {
    out.push_back(std::clamp(w.value_or(automatic), kMinWidth, kMaxWidth) * view_w);
  }
  return out;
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

// Off the glasses a window alone stays centered: it is nearly as wide as the laptop's view (40% of
// the glasses'), so it doesn't open where its card sat in the Map, scroll, or settle against an
// edge. On the glasses it does all three.
inline bool centeredAlone(std::span<const double> widths, bool glasses) {
  return widths.size() == 1 && !glasses;
}

// A window opened off the glasses is half the view wide, so two fill it side by side. Stored as
// a share of `basis` (the glasses' view) like a width set by hand, so it keeps that width in
// pixels when the glasses come.
inline constexpr double kLaptopNewShare = 0.5;
inline double laptopNewWidth(double view_w, double basis) {
  if (!(view_w > 0.0) || !(basis > 0.0)) return kLaptopNewShare;
  return std::clamp(kLaptopNewShare * view_w / basis, kMinWidth, kMaxWidth);
}

// A window opened off the glasses beside a focused column wider than half the view (one sized for
// the glasses, say) takes that column down to half too, so the two fit side by side. Half a pixel
// of slack, so a column already at half stays as it is.
inline bool shrinksBesideNew(double focused_w, double view_w) {
  return focused_w > kLaptopNewShare * view_w + 0.5;
}

// SUPER+F's full width, as a share of `basis` like the other widths: the whole view on the laptop,
// half of it on the glasses. Worked out for the screen the row is on, so it follows the window
// when the glasses come or go.
inline constexpr double kGlassesFullShare = 0.5;
inline double fullWidth(bool glasses, double view_w, double basis) {
  if (!(view_w > 0.0) || !(basis > 0.0)) return kMaxWidth;
  return std::clamp((glasses ? kGlassesFullShare : 1.0) * view_w / basis, kMinWidth, kMaxWidth);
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

// On the laptop the view holds one glasses-sized window, or two half-width ones, so the row only
// settles on whole windows: two neighbors that fit side by side settle together, centered, and a
// window without such a neighbor settles centered on its own. It never settles between two wide
// windows with both cut off, as centering the row of two would. A row that fits settles centered.
inline std::vector<double> wholeWindowStops(std::span<const double> widths, double view_w) {
  const double total = totalWidth(widths);
  if (widths.empty() || total <= view_w + 0.5) return {0.0};
  const Bounds b = scrollBounds(widths, view_w);
  std::vector<double> stops;
  std::vector<bool> paired(widths.size(), false);
  double before = 0;
  for (size_t i = 0; i < widths.size(); ++i) {
    if (i + 1 < widths.size() && widths[i] + widths[i + 1] <= view_w + 0.5) {
      stops.push_back(before + (widths[i] + widths[i + 1]) / 2.0 - total / 2.0);
      paired[i] = paired[i + 1] = true;
    }
    before += widths[i];
  }
  for (size_t i = 0; i < widths.size(); ++i) {
    if (!paired[i]) stops.push_back(centeringOffset(widths, i));
  }
  for (double& s : stops) s = std::clamp(s, b.min, b.max);
  return stops;
}

// Where the row can settle when the fingers lift: centered, a column centered, or as far as it
// goes either way. `whole_windows` (the laptop): only on whole windows (wholeWindowStops).
inline std::vector<double> snapStops(std::span<const double> widths, double view_w,
                                     bool whole_windows = false) {
  if (!scrollable(widths, view_w)) return {0.0};
  if (whole_windows) return wholeWindowStops(widths, view_w);
  const Bounds b = scrollBounds(widths, view_w);
  std::vector<double> stops{0.0, b.min, b.max};
  for (size_t i = 0; i < widths.size(); ++i) stops.push_back(centeringOffset(widths, i));
  for (double& s : stops) s = std::clamp(s, b.min, b.max);
  return stops;
}

// The nearest stop to `offset`.
inline double snapOffset(std::span<const double> widths, double offset, double view_w,
                         bool whole_windows = false) {
  double best = clampOffset(offset, widths, view_w);
  double best_distance = -1;
  for (double stop : snapStops(widths, view_w, whole_windows)) {
    const double distance = std::abs(stop - offset);
    if (best_distance < 0 || distance < best_distance) {
      best = stop;
      best_distance = distance;
    }
  }
  return best;
}

// A swipe that moved the row this share of the view's width moves on to the next stop.
inline constexpr double kSnapCommitShare = 0.02;

// Lifting the fingers after a swipe that started at `from`. Once the row has moved
// kSnapCommitShare of the view, it settles on the nearest stop on the side it moved toward, so a
// short swipe is enough to move on. Short of that it goes back to the nearest stop.
inline double snapToward(std::span<const double> widths, double offset, double from,
                         double view_w, bool whole_windows = false) {
  const double moved = offset - from;
  if (std::abs(moved) < kSnapCommitShare * view_w) return snapOffset(widths, offset, view_w, whole_windows);
  const double direction = moved > 0 ? 1.0 : -1.0;
  std::optional<double> best;
  for (double stop : snapStops(widths, view_w, whole_windows)) {
    if ((stop - from) * direction <= 0.5) continue;
    if (!best || std::abs(stop - offset) < std::abs(*best - offset)) best = stop;
  }
  return best ? *best : snapOffset(widths, offset, view_w, whole_windows);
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
  std::optional<double> width;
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
    if (t.leaf >= 0) out.push_back({{t.leaf}, std::nullopt, 0.5});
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
      out.push_back({{b.id}, std::nullopt, 0.5});
      spans.emplace_back(b.x, b.x + b.w);
    }
  }
  return out;
}

}  // namespace omarchy::canvas::row
