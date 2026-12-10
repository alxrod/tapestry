// SPDX-License-Identifier: MIT
// The canvas layout's row mode: Working mode on XREAL glasses as a scrolling row of columns (working_row.hpp has the geometry, glasses_row.cpp decides when).
#include "canvas_algorithm.hpp"
#include "aspect_lock.hpp"
#include "glasses_row.hpp"
#include "hypr_compat.hpp"
#include "session.hpp"

#include <hyprland/src/layout/algorithm/Algorithm.hpp>
#include <hyprland/src/layout/space/Space.hpp>
#include <hyprland/src/managers/fullscreen/FullscreenController.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/workspace/HLWorkspace.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <string>
#include <utility>

namespace omarchy::canvas {
namespace {

struct Location {
  size_t column = 0;
  size_t index = 0;
};

SP<Layout::ITarget> focusedTarget() {
  if (!Desktop::focusState()) return nullptr;
  const auto w = Desktop::focusState()->window();
  return w ? w->layoutTarget() : nullptr;
}

std::optional<Location> locate(const auto& columns, const SP<Layout::ITarget>& target) {
  if (!target) return std::nullopt;
  for (size_t c = 0; c < columns.size(); ++c) {
    for (size_t i = 0; i < columns[c].windows.size(); ++i) {
      if (columns[c].windows[i].lock() == target) return Location{c, i};
    }
  }
  return std::nullopt;
}

// The Map's arrangement as a row::Tree over `order`, keeping only windows this layout owns.
row::Tree treeOf(const TargetArrangement& node, std::vector<SP<Layout::ITarget>>& order,
                 const auto& owns) {
  if (node.leaf()) {
    if (!node.target || !owns(node.target)) return row::Tree{};
    order.push_back(node.target);
    return row::Tree::window(static_cast<int>(order.size() - 1));
  }
  if (node.children.size() != 2) return row::Tree{};
  return row::Tree::split(node.across, node.ratio, treeOf(node.children[0], order, owns),
                          treeOf(node.children[1], order, owns));
}

TargetArrangement arrangementOf(const row::Tree& node, const std::vector<SP<Layout::ITarget>>& order) {
  TargetArrangement out;
  if (node.isLeaf()) {
    if (node.leaf >= 0 && static_cast<size_t>(node.leaf) < order.size()) out.target = order[node.leaf];
    return out;
  }
  out.across = node.across;
  out.ratio = node.ratio;
  for (const auto& c : node.children) out.children.push_back(arrangementOf(c, order));
  return out;
}

}  // namespace

void CCanvasAlgorithm::park(const SP<Layout::ITarget>& target, bool agent_arrival) {
  if (!target || !isHiddenByCanvas(target)) return;
  const auto w = target->window();
  const auto space = target->space();
  if (!w || !hc::mapped(w) || !space) return;
  // The monitor a capture of the window renders on (CScreenshareSession::monitor).
  const auto mon = w->m_monitor.lock();
  if (!mon) return;
  const auto pos = w->position(Desktop::View::IGeometric::GEOMETRIC_GOAL);
  const auto size = w->size(Desktop::View::IGeometric::GEOMETRIC_GOAL);
  const park::Box now{pos.x, pos.y, size.x, size.y};
  const park::Box screen{mon->m_position.x, mon->m_position.y, mon->m_size.x, mon->m_size.y};
  const CBox area = space->workArea();
  const park::Box work{area.x, area.y, area.w, area.h};
  std::optional<park::Box> box;
  if (agent_arrival) {
    // An agent's window takes the agent's size for the screen it arrives on, once
    // (park::agentWindowSize); every later park keeps it.
    box = park::agentArrivalBox(screen, work, park::agentWindowSize(work, rowOnGlasses(space->workspace())));
  } else {
    const auto kept = keptParkSize(target);
    // Most calls (every recalculate) end here, before asking the layout for a new tile's size.
    if (park::settled(now, screen, kept)) {
      // Hidden where it was: that is the size it keeps from now on.
      if (!kept) m_parkSizes.push_back({target, {now.w, now.h}});
      return;
    }
    std::optional<park::Size> new_tile;
    // Dwindle's prediction reads the focused monitor when the workspace has no window to split.
    if (!park::realSize(now.w, now.h) && Desktop::focusState() && Desktop::focusState()->monitor()) {
      if (const auto predicted = predictSizeForNewTarget()) new_tile = park::Size{predicted->x, predicted->y};
    }
    box = park::parkedBox(now, screen, work, new_tile, kept);
  }
  if (!box) return;
  std::erase_if(m_parkSizes, [&](const ParkSize& k) { return k.target.lock() == target; });
  m_parkSizes.push_back({target, {box->w, box->h}});
  // Hyprland lays a tile out inside the box it is given (CWindowTarget::updatePos): it takes the
  // gaps off every side away from the work area's edge, and the border off every side. A window
  // that only moves would shrink by those. So the box is tried without telling the app, grown by
  // what was lost, and tried again until the window has the size wanted; the app then gets one
  // configure. The box stays at the work area's corner, so its top and left keep no gap (moving
  // it off the corner would add theirs).
  CBox placed{box->x, box->y, box->w, box->h};
  const Vector2D wanted{box->w, box->h};
  for (int attempt = 0; attempt < 3; ++attempt) {
    target->setPositionGlobal(placed, Layout::TARGET_UPDATE_NO_CLIENT_CONFIGURE);
    const auto lost = wanted - w->size(Desktop::View::IGeometric::GEOMETRIC_GOAL);
    if (std::abs(lost.x) < 0.5 && std::abs(lost.y) < 0.5) break;
    placed.w += lost.x;
    placed.h += lost.y;
  }
  target->setPositionGlobal(placed);
  target->warpPositionSize();  // no animation to watch: it is hidden
}

std::optional<CBox> CCanvasAlgorithm::rowArea() const {
  if (!m_parent || !m_parent->space()) return std::nullopt;
  const auto ws = m_parent->space()->workspace();
  if (!ws || !ws->m_monitor) return std::nullopt;
  const CBox area = m_parent->space()->workArea();
  if (area.w <= 0 || area.h <= 0) return std::nullopt;
  return area;
}

PHLWORKSPACE CCanvasAlgorithm::rowWorkspace() const {
  return m_parent && m_parent->space() ? m_parent->space()->workspace() : nullptr;
}

std::vector<double> CCanvasAlgorithm::rowWidths(double view_w) const {
  // A column is never narrower than its windows' minimum width (row::atLeastMinWidths).
  std::vector<double> mins;
  mins.reserve(m_columns.size());
  for (const auto& col : m_columns) {
    double most = 0;
    for (const auto& ref : col.windows)
      if (const auto t = ref.lock())
        if (const auto min = t->minSize()) most = std::max(most, min->x);
    mins.push_back(most);
  }
  return row::atLeastMinWidths(row::columnWidths(rowSizing(), rowScreenWidths(rowWorkspace(), view_w)), mins,
                               view_w);
}

std::vector<row::ColumnSizing> CCanvasAlgorithm::rowSizing() const {
  const auto area = rowArea();
  std::vector<row::ColumnSizing> sizing;
  sizing.reserve(m_columns.size());
  for (const auto& c : m_columns) {
    row::ColumnSizing col{.size = c.size, .scale = c.scale};
    // A window alone in its column that keeps a fixed shape (an aspect tag) gets a column of that
    // shape, as tall as the row, unless it was sized by hand or made full width.
    if (c.size == row::ColumnSize::kAuto && c.windows.size() == 1 && area) {
      const auto t = c.windows.front().lock();
      if (const auto ratio = t ? windowAspect(t->window()) : std::nullopt) col.shaped = area->h * *ratio;
    }
    sizing.push_back(col);
  }
  return sizing;
}

void CCanvasAlgorithm::rowPrune() {
  for (auto& c : m_columns) std::erase_if(c.windows, [](const auto& ref) { return !ref.lock(); });
  std::erase_if(m_columns, [](const RowColumn& c) { return c.windows.empty(); });
  std::erase_if(m_keptSizes, [](const KeptSize& k) { return !k.target.lock(); });
}

void CCanvasAlgorithm::keepSize(const RowColumn& col) {
  for (const auto& ref : col.windows) {
    const auto t = ref.lock();
    if (!t) continue;
    std::erase_if(m_keptSizes, [&](const KeptSize& k) { return k.target.lock() == t; });
    if (col.size != row::ColumnSize::kAuto) m_keptSizes.push_back({ref, col.size, col.scale});
  }
}

void CCanvasAlgorithm::restoreSize(RowColumn& col) const {
  for (const auto& ref : col.windows) {
    const auto t = ref.lock();
    for (const auto& k : m_keptSizes) {
      if (!t || k.target.lock() != t) continue;
      col.size = k.size;
      col.scale = k.scale;
      return;
    }
  }
}

bool CCanvasAlgorithm::rowContains(const SP<Layout::ITarget>& target) const {
  return m_row && locate(m_columns, target).has_value();
}

bool CCanvasAlgorithm::rowModeStale() const {
  if (m_syncing || m_frozen || !m_parent || !m_parent->space()) return false;
  const auto wanted = glassesRowWanted(m_parent->space()->workspace());
  return wanted && *wanted != m_row;
}

void CCanvasAlgorithm::syncRowMode() {
  // Not while the Map is open: it shows the windows where they are. Leaving it recalculates.
  if (m_syncing || m_frozen || !m_parent || !m_parent->space()) return;
  const auto wanted = glassesRowWanted(m_parent->space()->workspace());
  if (!wanted || *wanted == m_row) return;
  m_syncing = true;
  if (*wanted) {
    enterRow();
  } else {
    leaveRow();
  }
  m_syncing = false;
}

// From dwindle: the working set's windows as they sit on screen, as columns.
void CCanvasAlgorithm::enterRow() {
  std::vector<SP<Layout::ITarget>> live;
  std::vector<row::Box> boxes;
  for (const auto& t : targets()) {
    if (isHiddenByCanvas(t)) continue;
    const CBox box = t->position();
    boxes.push_back({static_cast<int>(live.size()), box.x, box.y, box.w, box.h});
    live.push_back(t);
  }
  for (const auto& t : live) CDwindleAlgorithm::removeTarget(t);

  m_columns.clear();
  m_offset = 0;
  m_lastFocused.reset();
  for (const auto& c : row::columnsFromBoxes(std::move(boxes), glassesRowSettings().max_stack)) {
    RowColumn col;
    for (int id : c.windows) col.windows.emplace_back(live[static_cast<size_t>(id)]);
    restoreSize(col);
    m_columns.push_back(std::move(col));
  }
  m_row = true;
  rowRecalculate();
}

// Back to dwindle, in the row's order: columns side by side, a shared column stacked.
void CCanvasAlgorithm::leaveRow() {
  rowPrune();
  std::vector<SP<Layout::ITarget>> order;
  std::vector<row::Column> columns;
  for (const auto& c : m_columns) {
    row::Column col;
    col.split = c.split;
    for (const auto& ref : c.windows) {
      col.windows.push_back(static_cast<int>(order.size()));
      order.push_back(ref.lock());
    }
    columns.push_back(std::move(col));
  }
  const auto area = rowArea();
  const auto widths = area ? rowWidths(area->w) : std::vector<double>(columns.size(), 1.0);

  m_row = false;
  m_columns.clear();
  m_offset = 0;
  m_lastFocused.reset();
  if (order.empty()) return;

  for (const auto& t : order) {
    m_hidden.emplace_back(t);
    if (auto w = t->window()) w->setHidden(true);
  }
  arrangeDwindle(arrangementOf(row::treeFromColumns(columns, widths), order));
}

// The Map's picks as columns, where they sat across the Map; everything else here stays hidden.
void CCanvasAlgorithm::rowArrange(const TargetArrangement& tree, std::optional<double> center_at) {
  for (const auto& c : m_columns) {
    for (const auto& ref : c.windows) {
      if (auto t = ref.lock()) {
        m_hidden.emplace_back(t);
        if (auto w = t->window()) w->setHidden(true);
      }
    }
  }
  m_columns.clear();
  m_offset = 0;
  m_lastFocused.reset();

  std::vector<SP<Layout::ITarget>> order;
  const auto owned = [this](const SP<Layout::ITarget>& t) { return owns(t); };
  const row::Tree picked = treeOf(tree, order, owned);
  for (const auto& c : row::columnsFromTree(picked, glassesRowSettings().max_stack)) {
    RowColumn col;
    col.split = c.split;
    for (int id : c.windows) {
      const auto& t = order[static_cast<size_t>(id)];
      unhide(t);
      col.windows.emplace_back(t);
    }
    // SUPER+F or a width set by hand stays with the window (keepSize).
    restoreSize(col);
    m_columns.push_back(std::move(col));
  }
  m_keepPlacement = false;
  if (const auto area = rowArea(); center_at && area) {
    std::vector<int> windows;
    for (const auto& c : m_columns) windows.push_back(static_cast<int>(c.windows.size()));
    // At the stop nearest where the Map had them, as a swipe would settle (settleRow).
    const auto widths = rowWidths(area->w);
    m_offset = glassesRowSettings().snap_to_center
                   ? row::openingOffset(widths, windows, *center_at, area->w,
                                        !rowOnGlasses(rowWorkspace()))
                   : row::anchoredOffset(widths, windows, *center_at, area->w);
    // Focusing one of the picked windows next shouldn't scroll them away from there.
    m_keepPlacement = true;
  }
  rowRecalculate();
}

// Next to the focused window, or the one at `focal`: under it, or in a new column to its right.
// A window opened on the laptop gets a column of its own, so two windows there are a 50/50 split.
// One moved here or picked back from the Map gets back the size it had (keepSize).
void CCanvasAlgorithm::rowAdd(const SP<Layout::ITarget>& target, std::optional<Vector2D> focal,
                              bool opened) {
  rowPrune();
  if (!target) return;
  m_keepPlacement = false;
  if (locate(m_columns, target)) {
    rowRecalculate();
    return;
  }
  const auto s = glassesRowSettings();

  // Not a window that keeps a fixed shape (an aspect tag): that one goes where its shape fits.
  const auto w = target->window();
  const bool own_column = opened && !rowOnGlasses(rowWorkspace()) && !(w && windowAspect(w));
  RowColumn fresh{.windows = {WP<Layout::ITarget>(target)}};
  if (!opened) restoreSize(fresh);

  std::optional<Location> anchor;
  if (focal) {
    if (const auto area = rowArea()) {
      const auto widths = rowWidths(area->w);
      const auto lefts = row::columnLefts(widths, area->x, area->w, m_offset);
      for (size_t c = 0; c < m_columns.size() && !anchor; ++c) {
        if (focal->x < lefts[c] || focal->x >= lefts[c] + widths[c]) continue;
        size_t index = m_columns[c].windows.size() - 1;
        for (size_t i = 0; i < m_columns[c].windows.size(); ++i) {
          const auto t = m_columns[c].windows[i].lock();
          if (t && focal->y < t->position().y + t->position().h) {
            index = i;
            break;
          }
        }
        anchor = Location{c, index};
      }
    }
  }
  if (!anchor) {
    const auto focused = focusedTarget();
    if (focused != target) anchor = locate(m_columns, focused);
  }

  if (!anchor) {
    m_columns.push_back(std::move(fresh));
  } else {
    auto& col = m_columns[anchor->column];
    const auto at = col.windows[anchor->index].lock();
    const CBox box = at ? at->position() : CBox{};
    const auto placement = own_column ? row::Placement::kNewColumnRight
                                      : row::placeNew(s, box.w, box.h, static_cast<int>(col.windows.size()));
    if (placement == row::Placement::kBelow) {
      col.windows.insert(col.windows.begin() + static_cast<long>(anchor->index) + 1, target);
    } else {
      m_columns.insert(m_columns.begin() + static_cast<long>(anchor->column) + 1, std::move(fresh));
    }
  }
  rowRecalculate();
}

void CCanvasAlgorithm::rowInsertRight(const SP<Layout::ITarget>& target, const SP<Layout::ITarget>& anchor) {
  rowPrune();
  if (!target) return;
  m_keepPlacement = false;
  if (locate(m_columns, target)) {
    rowRecalculate();
    return;
  }
  RowColumn fresh{.windows = {WP<Layout::ITarget>(target)}};
  restoreSize(fresh);
  if (const auto at = locate(m_columns, anchor))
    m_columns.insert(m_columns.begin() + static_cast<long>(at->column) + 1, std::move(fresh));
  else
    m_columns.push_back(std::move(fresh));
  rowRecalculate();
}

void CCanvasAlgorithm::rowRemove(const SP<Layout::ITarget>& target) {
  const auto at = locate(m_columns, target);
  if (!at) return;
  m_keepPlacement = false;
  auto& col = m_columns[at->column];
  col.windows.erase(col.windows.begin() + static_cast<long>(at->index));
  if (col.windows.empty()) m_columns.erase(m_columns.begin() + static_cast<long>(at->column));
}

CBox CCanvasAlgorithm::withinMaxSize(CBox box, const std::optional<Vector2D>& max) {
  if (!max) return box;
  const auto p = row::withinMaxSize({box.x, box.y, box.w, box.h}, max->x, max->y);
  return CBox{p.x, p.y, p.w, p.h};
}

void CCanvasAlgorithm::rowRecalculate() {
  rowPrune();
  const auto area = rowArea();
  if (!area) return;
  const auto ws = m_parent->space()->workspace();
  if (Fullscreen::controller() && Fullscreen::controller()->hasFullscreen(ws, true)) return;

  const auto s = glassesRowSettings();
  const auto widths = rowWidths(area->w);

  if (s.follow_focus) {
    const auto focused = focusedTarget();
    if (const auto at = locate(m_columns, focused); at && focused != m_lastFocused.lock()) {
      if (!m_keepPlacement) m_offset = row::revealOffset(widths, at->column, m_offset, area->w);
      m_keepPlacement = false;
      m_lastFocused = focused;
    }
  }
  m_offset = row::clampOffset(m_offset, widths, area->w);
  // A window alone on the laptop is laid out centered. m_offset is kept, so the glasses get back
  // the place it had there.
  const double offset = row::centeredAlone(widths, rowOnGlasses(ws)) ? 0.0 : m_offset;

  const auto lefts = row::columnLefts(widths, area->x, area->w, offset);
  for (size_t c = 0; c < m_columns.size(); ++c) {
    const auto& col = m_columns[c];
    const auto heights = row::stackHeights(static_cast<int>(col.windows.size()), col.split, area->h);
    double y = area->y;
    for (size_t i = 0; i < col.windows.size(); ++i) {
      const auto t = col.windows[i].lock();
      if (!t) continue;
      t->setPositionGlobal(withinMaxSize(CBox{lefts[c], y, widths[c], heights[i]}, t->maxSize()));
      if (m_warp) t->warpPositionSize();
      y += heights[i];
    }
  }
}

// Sideways sets the column's width by hand; up or down moves the split of a shared column.
void CCanvasAlgorithm::rowResize(const Vector2D& delta, const SP<Layout::ITarget>& target,
                                 Layout::eRectCorner corner) {
  const auto at = locate(m_columns, target);
  const auto area = rowArea();
  if (!at || !area) return;
  auto& col = m_columns[at->column];
  const bool left = (corner & Layout::CORNER_LEFT) != 0;
  const bool top = (corner & Layout::CORNER_TOP) != 0;
  if (delta.x != 0) {
    const auto widths = rowWidths(area->w);
    const double width = widths[at->column] + (left ? -delta.x : delta.x);
    // A multiple of the default width, so it scales with the screen.
    col.scale = row::customScale(width, rowScreenWidths(rowWorkspace(), area->w));
    col.size = row::ColumnSize::kCustom;
    keepSize(col);
  }
  if (delta.y != 0 && col.windows.size() == 2) {
    const double dy = delta.y / area->h;
    const double grow_top = at->index == 0 ? (top ? -dy : dy) : (top ? dy : -dy);
    col.split = std::clamp(col.split + grow_top, 0.1, 0.9);
  }
  rowRecalculate();
}

// Who gets focus when `old` goes: its neighbor in the column, else the column to the left,
// else the one to the right.
SP<Layout::ITarget> CCanvasAlgorithm::rowNextCandidate(const SP<Layout::ITarget>& old) {
  rowPrune();
  if (const auto at = locate(m_columns, old)) {
    const auto& col = m_columns[at->column];
    if (col.windows.size() > 1) return col.windows[at->index > 0 ? at->index - 1 : 1].lock();
    if (at->column > 0) return m_columns[at->column - 1].windows.front().lock();
    if (at->column + 1 < m_columns.size()) return m_columns[at->column + 1].windows.front().lock();
    return nullptr;
  }
  // Already gone from the row: the window nearest to where it was.
  SP<Layout::ITarget> best;
  double best_distance = -1;
  const Vector2D from = old ? old->position().middle() : Vector2D{};
  for (const auto& c : m_columns) {
    for (const auto& ref : c.windows) {
      const auto t = ref.lock();
      if (!t || t == old) continue;
      const double d = t->position().middle().distance(from);
      if (best_distance < 0 || d < best_distance) {
        best = t;
        best_distance = d;
      }
    }
  }
  return best;
}

// `scroll <px>`, `center` (the focused column), `reset-width` (the focused column back to
// the default width), `full-width` (SUPER+F's toggle) and `togglesplit` (SUPER+J: stack the focused
// window with its neighbor, or put stacked ones side by side). Dwindle's other messages have nothing
// to act on in the row.
// SUPER+F and SUPER+J in the row, for the onboarding tour's steps (tour_events.hpp).
static void postRowTourEvent(const PHLWORKSPACE& ws, std::string_view kind) {
  if (!ws) return;
  if (const auto id = hc::numberedID(ws)) g_session.postTourEvent(kind, *id);
}

Config::ErrorResult CCanvasAlgorithm::rowLayoutMsg(std::string_view sv) {
  const auto area = rowArea();
  if (!area) return {};
  const auto at = locate(m_columns, focusedTarget());
  m_keepPlacement = false;
  if (sv.starts_with("scroll ")) {
    const auto arg = sv.substr(7);
    double px = 0;
    const auto [ptr, ec] = std::from_chars(arg.data(), arg.data() + arg.size(), px);
    if (ec != std::errc{}) return std::unexpected(Config::SConfigError("scroll needs a number of pixels"));
    m_offset += px;
  } else if (sv == "center" && at) {
    m_offset = row::centeringOffset(rowWidths(area->w), at->column);
  } else if (sv == "reset-width" && at) {
    m_columns[at->column].size = row::ColumnSize::kAuto;
    m_columns[at->column].scale = 1.0;
    keepSize(m_columns[at->column]);
  } else if (sv == "full-width") {
    toggleFullWidth();
    return {};
  } else if (sv == "togglesplit" && at) {
    rowToggleSplit(at->column, at->index);
    postRowTourEvent(rowWorkspace(), "row-stack");
    return {};
  } else {
    return {};
  }
  m_offset = row::clampOffset(m_offset, rowWidths(area->w), area->w);
  rowRecalculate();
  return {};
}

void CCanvasAlgorithm::keepPlaceForFocus() {
  if (m_row) m_lastFocused = focusedTarget();
}

bool CCanvasAlgorithm::toggleFullWidth() {
  const auto area = rowArea();
  const auto at = locate(m_columns, focusedTarget());
  if (!m_row || !area || !at) return false;
  auto& col = m_columns[at->column];
  // Back from full width, the row is laid out as it was before, scrolled where it was.
  if (col.size == row::ColumnSize::kFull) {
    col.size = col.size_before_full;
    col.scale = col.scale_before_full;
    m_offset = col.offset_before_full;
  } else {
    col.size_before_full = col.size;
    col.scale_before_full = col.scale;
    col.offset_before_full = m_offset;
    col.size = row::ColumnSize::kFull;
  }
  keepSize(col);
  m_keepPlacement = false;
  m_offset = row::revealOffset(rowWidths(area->w), at->column, m_offset, area->w);
  m_lastFocused = focusedTarget();
  rowRecalculate();
  // Here, not in rowLayoutMsg: SUPER+F reaches this through hl.plugin.tapestry.full_width().
  postRowTourEvent(rowWorkspace(), "row-full-width");
  return true;
}

// The Map shows each window as Working mode leaves it, so a full-width one goes back first, for
// the Map only: to the width it had before SUPER+F, the row scrolled where it was. Its card is then
// that size. The window keeps full width (keepSize's kFull stays), so it comes back full width:
// closing the Map (resumeFullWidth) or picking it again (restoreSize in rowArrange).
void CCanvasAlgorithm::setFullWidthAside() {
  if (!m_row) return;
  const double offset = m_offset;
  for (auto& col : m_columns) {
    if (col.size != row::ColumnSize::kFull) continue;
    col.size = col.size_before_full;
    col.scale = col.scale_before_full;
    m_offset = col.offset_before_full;
    m_asideFullWidth.insert(m_asideFullWidth.end(), col.windows.begin(), col.windows.end());
  }
  if (m_asideFullWidth.empty()) return;
  m_offsetAsideFullWidth = offset;
  m_keepPlacement = false;
  rowRecalculate();
}

// Back from the Map: each column setFullWidthAside narrowed is full width again, if it is still
// there (a pick rebuilt the row instead: rowArrange's restoreSize gave it full width). Its
// width before is the default, not the width set aside for the Map: SUPER+F then gives the window
// the default width of the screen the row is on now.
bool CCanvasAlgorithm::resumeFullWidth() {
  const auto offset = std::exchange(m_offsetAsideFullWidth, std::nullopt);
  const auto aside = std::exchange(m_asideFullWidth, {});
  if (!m_row || aside.empty()) return false;
  const auto wasAside = [&](const WP<Layout::ITarget>& ref) {
    const auto t = ref.lock();
    return t && std::ranges::any_of(aside, [&](const auto& a) { return a.lock() == t; });
  };
  bool changed = false;
  for (auto& col : m_columns) {
    if (col.size == row::ColumnSize::kFull || !std::ranges::any_of(col.windows, wasAside)) continue;
    // Still full width to keepSize: not made narrower by hand while the Map was open.
    RowColumn kept{.windows = col.windows};
    restoreSize(kept);
    if (kept.size != row::ColumnSize::kFull) continue;
    col.size = row::ColumnSize::kFull;
    col.size_before_full = row::ColumnSize::kAuto;
    col.scale_before_full = 1.0;
    col.offset_before_full = 0;
    changed = true;
  }
  if (!changed) return false;
  if (offset) m_offset = *offset;
  m_keepPlacement = false;
  return true;
}

PHLWINDOW CCanvasAlgorithm::fullWidthWindow() const {
  if (!m_row) return nullptr;
  for (const auto& col : m_columns) {
    if (col.size != row::ColumnSize::kFull) continue;
    for (const auto& ref : col.windows)
      if (const auto t = ref.lock(); t && t->window()) return t->window();
  }
  return nullptr;
}

std::optional<Vector2D> CCanvasAlgorithm::rowPredictSize() {
  const auto area = rowArea();
  if (!area) return std::nullopt;
  // A column of its own, as the row would size it: full width alone, sharing the view beside
  // others.
  auto sizing = rowSizing();
  sizing.push_back({});
  return Vector2D{row::columnWidths(sizing, rowScreenWidths(rowWorkspace(), area->w)).back(), area->h};
}

void CCanvasAlgorithm::rowSwap(const SP<Layout::ITarget>& a, const SP<Layout::ITarget>& b) {
  const auto at_a = locate(m_columns, a);
  const auto at_b = locate(m_columns, b);
  if (!at_a || !at_b) return;
  std::swap(m_columns[at_a->column].windows[at_a->index], m_columns[at_b->column].windows[at_b->index]);
  rowRecalculate();
}

// Left or right: out of a shared column into a column of its own, or a window alone into the
// neighbor's column when it has room, or past a full neighbor. Up or down: within its column.
void CCanvasAlgorithm::rowMoveInDirection(const SP<Layout::ITarget>& t, Math::eDirection dir) {
  const auto at = locate(m_columns, t);
  if (!at) return;
  const auto s = glassesRowSettings();
  const size_t c = at->column;
  auto& col = m_columns[c];

  if (dir == Math::DIRECTION_UP || dir == Math::DIRECTION_DOWN) {
    const bool up = dir == Math::DIRECTION_UP;
    if (up && at->index > 0) std::swap(col.windows[at->index], col.windows[at->index - 1]);
    if (!up && at->index + 1 < col.windows.size()) std::swap(col.windows[at->index], col.windows[at->index + 1]);
    rowRecalculate();
    return;
  }
  if (dir != Math::DIRECTION_LEFT && dir != Math::DIRECTION_RIGHT) return;
  const bool right = dir == Math::DIRECTION_RIGHT;

  if (col.windows.size() > 1) {
    col.windows.erase(col.windows.begin() + static_cast<long>(at->index));
    RowColumn own{.windows = {WP<Layout::ITarget>(t)}};
    restoreSize(own);
    m_columns.insert(m_columns.begin() + static_cast<long>(right ? c + 1 : c), std::move(own));
  } else {
    const bool has_neighbor = right ? c + 1 < m_columns.size() : c > 0;
    if (!has_neighbor) return;
    const size_t n = right ? c + 1 : c - 1;
    if (static_cast<int>(m_columns[n].windows.size()) < s.max_stack) {
      m_columns[n].windows.emplace_back(t);
      m_columns.erase(m_columns.begin() + static_cast<long>(c));
    } else {
      std::swap(m_columns[c], m_columns[n]);
    }
  }
  m_lastFocused.reset();  // follow the window to where it went
  rowRecalculate();
}

// SUPER+J in the row (row::toggleSplit): a window alone stacks with a neighbor, a stacked one goes
// into a column of its own.
void CCanvasAlgorithm::rowToggleSplit(size_t column, size_t index) {
  std::vector<int> counts;
  for (const auto& c : m_columns) counts.push_back(static_cast<int>(c.windows.size()));
  const auto t = row::toggleSplit(counts, column, index, glassesRowSettings().max_stack);
  using Kind = row::SplitToggle::Kind;
  if (t.kind == Kind::kNone) return;
  if (t.kind == Kind::kUnstack) {
    auto& col = m_columns[column];
    const WP<Layout::ITarget> w = col.windows[index];
    col.windows.erase(col.windows.begin() + static_cast<long>(index));
    RowColumn own{.windows = {w}};
    restoreSize(own);
    m_columns.insert(m_columns.begin() + static_cast<long>(t.at), std::move(own));
  } else {
    // The left column stays, with its width; the right one's windows go under its own.
    const size_t left = std::min(column, t.at), right = std::max(column, t.at);
    auto& into = m_columns[left];
    for (auto& w : m_columns[right].windows) into.windows.push_back(std::move(w));
    into.split = 0.5;
    m_columns.erase(m_columns.begin() + static_cast<long>(right));
  }
  m_lastFocused.reset();  // follow the window to where it went
  if (const auto area = rowArea())
    m_offset = row::clampOffset(m_offset, rowWidths(area->w), area->w);
  rowRecalculate();
}

bool CCanvasAlgorithm::rowScrollable() const {
  if (!m_row) return false;
  const auto area = rowArea();
  if (!area) return false;
  const auto widths = rowWidths(area->w);
  return !row::centeredAlone(widths, rowOnGlasses(rowWorkspace())) && row::scrollable(widths, area->w);
}

bool CCanvasAlgorithm::revealInRow(const SP<Layout::ITarget>& target) {
  const auto area = rowArea();
  const auto at = locate(m_columns, target);
  if (!m_row || !area || !at) return false;
  m_keepPlacement = false;
  m_offset = row::revealOffset(rowWidths(area->w), at->column, m_offset, area->w);
  rowRecalculate();
  return true;
}

void CCanvasAlgorithm::focusInPlace(const PHLWINDOW& w, Desktop::eFocusReason reason) {
  if (!Desktop::focusState()) return;
  // rowRecalculate, which the focus runs (glasses_row.cpp), skips the reveal and clears this. Not
  // run (the row doesn't follow focus): what was there before comes back.
  const bool kept = m_keepPlacement;
  m_keepPlacement = true;
  Desktop::focusState()->fullWindowFocus(w, reason);
  if (m_keepPlacement) m_keepPlacement = kept;
}

void CCanvasAlgorithm::scrollRowBy(double px) {
  const auto area = rowArea();
  if (!m_row || !area) return;
  m_keepPlacement = false;
  m_offset = row::clampOffset(m_offset + px, rowWidths(area->w), area->w);
  m_warp = true;
  rowRecalculate();
  m_warp = false;
}

std::string CCanvasAlgorithm::rowStatusJson() const {
  std::string columns = "[";
  for (const auto& c : m_columns) {
    if (columns.size() > 1) columns += ',';
    columns += std::to_string(c.windows.size());
  }
  columns += ']';
  return std::format("{{\"columns\":{},\"offset\":{:.1f},\"scrollable\":{}}}", columns, m_offset,
                     rowScrollable() ? "true" : "false");
}

void CCanvasAlgorithm::settleRow() {
  const auto area = rowArea();
  if (!m_row || !area) return;
  const auto s = glassesRowSettings();
  if (s.snap_to_center) {
    // On the glasses a window centered, or halfway between two; on the laptop the windows against
    // its edges, one window on per swipe (row::snapStops).
    const auto widths = rowWidths(area->w);
    const bool laptop = !rowOnGlasses(rowWorkspace());
    m_offset = m_scrollFrom ? row::snapToward(widths, m_offset, *m_scrollFrom, area->w, laptop)
                            : row::snapOffset(widths, m_offset, area->w, laptop);
  }
  m_scrollFrom.reset();
  rowRecalculate();
}

}  // namespace omarchy::canvas
