// SPDX-License-Identifier: MIT
// The `canvas` tiled layout. Registered with HyprlandAPI::addTiledAlgo, so stock Omarchy's
// o.workspace_mode({ mode = "tapestry" }) selects it through an ordinary workspace rule.
//
// Working mode is Hyprland's own dwindle, restricted to the windows selected in Map. Every
// other window on the workspace stays on the workspace but is hidden (CWindow::setHidden),
// which Hyprland already skips for rendering, pointer focus, and keyboard cycling, and
// suspends. Map draws all of them from their last buffers. A hidden window is parked on its
// monitor at a real size (map_only_park.hpp), so a capture of that one window still works.
//
// Hyprland unhides every target when a workspace switches to another layout or this
// plugin unloads (CAlgorithm::updateTiledAlgo), so no window can be stranded hidden.
//
// On XREAL glasses, Working mode tiles as a row instead of dwindle (row mode, working_row.hpp):
// a row of columns that opens where the Map had its windows and scrolls sideways. The glasses
// module decides when (glasses_row.hpp); the row's methods are in canvas_algorithm.cpp.
#pragma once

#include "agent.hpp"
#include "glasses_row.hpp"
#include "map_only_park.hpp"
#include "working_row.hpp"

#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/layout/algorithm/tiled/dwindle/DwindleAlgorithm.hpp>
#include <hyprland/src/layout/target/Target.hpp>

#include <algorithm>
#include <format>
#include <optional>
#include <string>
#include <vector>

namespace omarchy::canvas {

inline constexpr const char* kCanvasLayoutName = "tapestry";

// Shows a window the canvas hid. Hyprland doesn't tell a hidden window when its workspace changes
// screen (CWindow::updateSurfaceScaleTransformDetails returns early for one), and showing it again
// doesn't catch up, so a window hidden while the glasses came or went would keep drawing at the old
// screen's scale: fuzzy on the laptop. Forcing the update sends it the screen and scale it is on.
inline void unhideWindow(const PHLWINDOW& w) {
  if (!w) return;
  w->setHidden(false);
  w->updateSurfaceScaleTransformDetails(true);
}

// A Map arrangement resolved to layout targets (see WorkingArrangement in working_set.hpp).
struct TargetArrangement {
  SP<Layout::ITarget> target;  // leaves only
  bool across = true;          // children side by side (true) or stacked (false)
  double ratio = 0.5;          // first child's share of the split
  std::vector<TargetArrangement> children;  // empty (leaf) or exactly two

  bool leaf() const noexcept { return children.empty(); }
  SP<Layout::ITarget> first() const { return leaf() ? target : children.front().first(); }
  void collect(std::vector<SP<Layout::ITarget>>& out) const {
    if (leaf()) {
      out.push_back(target);
      return;
    }
    for (const auto& c : children) c.collect(out);
  }
};

class CCanvasAlgorithm final : public Layout::Tiled::CDwindleAlgorithm {
 public:
  CCanvasAlgorithm() = default;
  ~CCanvasAlgorithm() override = default;

  std::optional<std::string> layoutName() const override { return std::string(kCanvasLayoutName); }

  // New windows join the working set, so opening an app shows it tiled like dwindle does. One marked
  // to arrive Map-only (markArriveHidden) is hidden instead.
  void newTarget(SP<Layout::ITarget> target) override {
    if (!target) return;
    remember(target);
    if (arriveHidden(target)) return;
    syncRowMode();
    if (m_row) {
      rowAdd(target, std::nullopt, true);
      return;
    }
    CDwindleAlgorithm::newTarget(target);
  }

  void movedTarget(SP<Layout::ITarget> target, std::optional<Vector2D> focal = std::nullopt) override {
    if (!target) return;
    remember(target);
    if (arriveHidden(target)) return;
    syncRowMode();
    if (m_row) {
      rowAdd(target, focal);
      return;
    }
    CDwindleAlgorithm::movedTarget(target, focal);
  }

  // Called when a window closes, moves to another workspace, or starts floating. A hidden
  // window carried elsewhere must not stay hidden there.
  void removeTarget(SP<Layout::ITarget> target) override {
    if (!target) return;
    const bool hidden = isHiddenByCanvas(target);
    const bool in_row = rowContains(target);
    forget(target);
    if (hidden) {
      unhideWindow(target->window());
    } else if (in_row) {
      rowRemove(target);
      recalculate();
    } else {
      CDwindleAlgorithm::removeTarget(target);
    }
  }

  void resizeTarget(const Vector2D& delta, SP<Layout::ITarget> target,
                    Layout::eRectCorner corner = Layout::CORNER_NONE) override {
    if (m_row) {
      rowResize(delta, target, corner);
      return;
    }
    CDwindleAlgorithm::resizeTarget(delta, target, corner);
  }

  SP<Layout::ITarget> getNextCandidate(SP<Layout::ITarget> old) override {
    return m_row ? rowNextCandidate(old) : CDwindleAlgorithm::getNextCandidate(old);
  }

  Config::ErrorResult layoutMsg(const std::string_view& sv) override {
    return m_row ? rowLayoutMsg(sv) : CDwindleAlgorithm::layoutMsg(sv);
  }

  std::optional<Vector2D> predictSizeForNewTarget() override {
    return m_row ? rowPredictSize() : CDwindleAlgorithm::predictSizeForNewTarget();
  }

  void swapTargets(SP<Layout::ITarget> a, SP<Layout::ITarget> b) override {
    if (m_row) {
      rowSwap(a, b);
      return;
    }
    CDwindleAlgorithm::swapTargets(a, b);
  }

  void moveTargetInDirection(SP<Layout::ITarget> t, Math::eDirection dir, bool silent) override {
    if (m_row) {
      rowMoveInDirection(t, dir);
      return;
    }
    CDwindleAlgorithm::moveTargetInDirection(t, dir, silent);
  }

  // --- Row mode, on XREAL glasses and the laptop (canvas_algorithm.cpp) ---

  bool rowMode() const noexcept { return m_row; }
  // SUPER+F in the row: the focused window's column to full width, or back to its width before.
  // False when there is nothing here for it to do (not a row, no focused window in it).
  bool toggleFullWidth();
  // Opening the Map sets SUPER+F aside: every full-width column shows at the width it had before,
  // and comes back full width when the Map closes (resumeFullWidth) or picks it again.
  void setFullWidthAside();
  // The window in the row's full-width column (the top one, in a stack), if there is one.
  PHLWINDOW fullWidthWindow() const;
  // The focused window is taken as shown where it is: the row doesn't scroll to it, now or at the
  // next layout (focus that only followed the pointer).
  void keepPlaceForFocus();
  // This layout's workspace, for the row's settings on its screen.
  PHLWORKSPACE rowWorkspace() const;
  // Into or out of row mode, as the glasses module wants for this workspace now.
  void syncRowMode();
  // syncRowMode() would change the mode now.
  bool rowModeStale() const;
  // Has room to scroll: any row except a window as wide as the view.
  bool rowScrollable() const;
  // A swipe starts scrolling the row: settleRow() moves on from where it is now.
  void beginRowScroll() { m_scrollFrom = m_offset; }
  // Scroll by `px` (positive moves the row left), following the fingers without animation.
  void scrollRowBy(double px);
  // Scroll the row so `target`'s column is in view (as focusing it would), without focusing it.
  // False when it isn't in the row (dwindle keeps every tile on screen).
  bool revealInRow(const SP<Layout::ITarget>& target);
  // Focus `w` without the row scrolling to it: a fallback focus the user didn't ask for (moving
  // focus off a hidden window), which mustn't scroll the row under a swipe.
  void focusInPlace(const PHLWINDOW& w, Desktop::eFocusReason reason);
  // On lifting the fingers: settle on the next stop (row::snapStops: on the glasses a window
  // centered or halfway between two, on the laptop windows against its edges), if the settings say so.
  void settleRow();
  // The row's scroll offset: where the layout places it, not how far an animation has got.
  double rowOffset() const noexcept { return m_offset; }
  // For `hyprctl tapestry-status`: windows per column and the scroll offset.
  std::string rowStatusJson() const;

  // Every target this layout owns, tiled or hidden, in arrival order.
  std::vector<SP<Layout::ITarget>> targets() const {
    std::vector<SP<Layout::ITarget>> out;
    for (const auto& ref : m_all)
      if (auto t = ref.lock()) out.push_back(t);
    return out;
  }

  bool isHiddenByCanvas(const SP<Layout::ITarget>& target) const {
    return std::ranges::any_of(m_hidden, [&](const auto& ref) { return ref.lock() == target; });
  }

  // Take a window out of the working set: dwindle stops tiling it and Hyprland stops
  // drawing it. Its last buffer stays available for Map.
  void hide(const SP<Layout::ITarget>& target) {
    if (!target || isHiddenByCanvas(target) || !owns(target)) return;
    if (rowContains(target)) {
      rowRemove(target);
      recalculate();
    } else {
      CDwindleAlgorithm::removeTarget(target);
    }
    m_hidden.emplace_back(target);
    if (auto w = target->window()) w->setHidden(true);
    park(target);
  }

  // Every window this layout hides, parked where a capture of it works (park).
  void parkHidden() {
    for (const auto& ref : m_hidden)
      if (auto t = ref.lock()) park(t);
  }

  // `target` is about to reach this layout (a window an agent's app opens, or a claimed window moved
  // here from a workspace no monitor shows): when it does, in newTarget or
  // movedTarget, it goes straight to the Map, hidden, instead of tiling. The caller marks it just
  // before Hyprland hands it over; a mark not used then lapses (agent::ArriveHiddenMarks).
  void markArriveHidden(const SP<Layout::ITarget>& target) {
    if (target) m_arriveHidden.mark(target, agent::steadyNowMs());
  }

  // Put a window back into the working set; dwindle tiles it next to the others.
  void show(const SP<Layout::ITarget>& target) {
    if (!target || !isHiddenByCanvas(target)) return;
    unhide(target);
    if (m_row) {
      rowAdd(target, std::nullopt);
      return;
    }
    CDwindleAlgorithm::newTarget(target);
  }

  // Put a window back into the working set right of `anchor`, a window shown here (an agent
  // presenting a page beside its terminal): in the row, a new column just after the anchor's; in
  // dwindle, the anchor's tile split with the window on the right. The rest of the working set keeps
  // its place, and focus stays where it is. Without a usable anchor, as show().
  void showBeside(const SP<Layout::ITarget>& target, const SP<Layout::ITarget>& anchor) {
    if (!target || !isHiddenByCanvas(target)) return;
    if (!anchor || anchor == target || !owns(anchor) || isHiddenByCanvas(anchor)) {
      show(target);
      return;
    }
    if (m_row) {
      unhide(target);
      rowInsertRight(target, anchor);
      return;
    }
    placeNext(target, anchor->position().middle(), "preselect r");
  }

  // While the Map is open, dwindle's re-tiling (a tiled window closing, a monitor change) is
  // held back: the Map shows windows at their current sizes, and they only resize once the
  // user leaves the Map for the working set.
  //
  // A row-mode change is never made from here, only asked for: Hyprland recalculates from inside
  // its own loops (CLayoutManager::invalidateMonitorGeometries walks the live workspace list), and
  // entering or leaving the row takes every window out of the layout and puts it back, which can
  // change that list under the loop. Until the change runs, the workspace keeps its current mode.
  void recalculate(Layout::eRecalculateReason reason = Layout::RECALCULATE_REASON_UNKNOWN) override {
    if (m_frozen) {
      m_recalcPending = true;
      return;
    }
    if (rowModeStale()) syncGlassesRowsSoon();
    if (m_row) {
      rowRecalculate();
    } else {
      CDwindleAlgorithm::recalculate(reason);
    }
    // The monitor or its work area may have changed under the hidden windows.
    parkHidden();
  }

  // Frozen while the Map is open. Thawed as it closes, a window it set aside full width
  // (setFullWidthAside) is full width again.
  void setFrozen(bool frozen) {
    if (m_frozen == frozen) return;
    m_frozen = frozen;
    if (frozen) return;
    if (resumeFullWidth() || m_recalcPending) {
      m_recalcPending = false;
      recalculate();
    }
  }

  // Make the working set exactly the windows in `tree`, tiled the way they sit in Map:
  // dwindle's tree is rebuilt split by split with its own preselect + focal-point insert, so
  // it stays an ordinary dwindle tree afterwards. Every other window here ends up hidden.
  // In row mode the Map's arrangement becomes the row's columns instead, scrolled to the stop
  // nearest the windows' average center at `center_at` of the view's width (where the cards were
  // across the Map), or centered without it.
  void arrange(const TargetArrangement& tree, std::optional<double> center_at = std::nullopt) {
    setFrozen(false);
    std::vector<SP<Layout::ITarget>> chosen;
    tree.collect(chosen);
    std::erase_if(chosen, [&](const auto& t) { return !t || !owns(t); });
    if (chosen.empty()) return;

    syncRowMode();
    if (m_row) {
      rowArrange(tree, center_at);
    } else {
      // Take everything out of dwindle. Windows stay hidden until placed, so a placement that
      // hit-tests (dwindle:use_active_for_splits off) only finds windows already in the tree.
      for (const auto& t : targets()) {
        if (!isHiddenByCanvas(t)) {
          CDwindleAlgorithm::removeTarget(t);
          m_hidden.emplace_back(t);
        }
        if (auto w = t->window()) w->setHidden(true);
      }
      arrangeDwindle(tree);
    }
    // The windows left out keep the tiles they had, which in a row may be past the screen's edge.
    parkHidden();
  }

 private:
  // A hidden window moved where a capture of that one window works, if it isn't there already
  // (park::parkedBox): on its monitor, at a real size. Never drawn there: it is hidden.
  // `agent_arrival`: an agent's window arriving Map-only, which takes the agent's size for this
  // screen whatever it had (park::agentWindowSize).
  void park(const SP<Layout::ITarget>& target, bool agent_arrival = false);
  // The size `target` was parked at, or had when it was hidden, while it stays hidden (park).
  struct ParkSize {
    WP<Layout::ITarget> target;
    park::Size size;
  };
  std::optional<park::Size> keptParkSize(const SP<Layout::ITarget>& target) const {
    for (const auto& k : m_parkSizes)
      if (k.target.lock() == target) return k.size;
    return std::nullopt;
  }
  // Back in the working set: shown, and its parked size forgotten.
  void unhide(const SP<Layout::ITarget>& target) {
    std::erase_if(m_hidden, [&](const auto& ref) { return ref.lock() == target; });
    std::erase_if(m_parkSizes, [&](const ParkSize& k) { return k.target.lock() == target; });
    unhideWindow(target->window());
  }

  // Dwindle rebuilt from `tree`, every window in it already out of dwindle and hidden.
  void arrangeDwindle(const TargetArrangement& tree) {
    placeNext(tree.first(), std::nullopt, nullptr);
    build(tree, tree.first());
  }

  struct RowColumn {
    std::vector<WP<Layout::ITarget>> windows;  // top to bottom
    row::ColumnSize size = row::ColumnSize::kAuto;  // how its width is worked out (row::columnWidths)
    double scale = 1.0;                        // kCustom: times the screen's default width
    double split = 0.5;                        // the top window's share of two
    row::ColumnSize size_before_full = row::ColumnSize::kAuto;  // to go back to from SUPER+F
    double scale_before_full = 1.0;
    double offset_before_full = 0;             // and the row's scroll then
  };
  // SUPER+F or a width set by hand, kept with each window so it comes back with it (picked again
  // in the Map, say). Windows sized automatically keep nothing.
  struct KeptSize {
    WP<Layout::ITarget> target;
    row::ColumnSize size = row::ColumnSize::kAuto;
    double scale = 1.0;
  };
  void keepSize(const RowColumn& col);
  void restoreSize(RowColumn& col) const;
  // The Map closed: full width back on the columns setFullWidthAside narrowed. True if any changed.
  bool resumeFullWidth();

  bool rowContains(const SP<Layout::ITarget>& target) const;
  // `opened`: a window just opened, rather than one moved here or picked back from the Map.
  void rowAdd(const SP<Layout::ITarget>& target, std::optional<Vector2D> focal, bool opened = false);
  // A new column for `target` right after `anchor`'s (the last column without one), at the size it
  // kept (keepSize).
  void rowInsertRight(const SP<Layout::ITarget>& target, const SP<Layout::ITarget>& anchor);
  void rowRemove(const SP<Layout::ITarget>& target);
  void rowRecalculate();
  void rowResize(const Vector2D& delta, const SP<Layout::ITarget>& target, Layout::eRectCorner corner);
  SP<Layout::ITarget> rowNextCandidate(const SP<Layout::ITarget>& old);
  Config::ErrorResult rowLayoutMsg(std::string_view sv);
  std::optional<Vector2D> rowPredictSize();
  void rowSwap(const SP<Layout::ITarget>& a, const SP<Layout::ITarget>& b);
  void rowMoveInDirection(const SP<Layout::ITarget>& t, Math::eDirection dir);
  // `box` no larger than a window's maximum size, centered in it (row::withinMaxSize).
  static CBox withinMaxSize(CBox box, const std::optional<Vector2D>& max);
  void rowToggleSplit(size_t column, size_t index);
  void rowArrange(const TargetArrangement& tree, std::optional<double> center_at);
  void enterRow();
  void leaveRow();
  std::optional<CBox> rowArea() const;
  std::vector<double> rowWidths(double view_w) const;
  // How each column is sized (row::columnWidths works out the widths).
  std::vector<row::ColumnSizing> rowSizing() const;
  void rowPrune();

  void placeNext(const SP<Layout::ITarget>& t, std::optional<Vector2D> focal, const char* preselect) {
    if (!t || !isHiddenByCanvas(t)) return;
    std::erase_if(m_hidden, [&](const auto& ref) { return ref.lock() == t; });
    std::erase_if(m_parkSizes, [&](const ParkSize& k) { return k.target.lock() == t; });
    if (preselect) (void)CDwindleAlgorithm::layoutMsg(preselect);
    if (focal)
      CDwindleAlgorithm::movedTarget(t, focal);
    else
      CDwindleAlgorithm::newTarget(t);
    unhideWindow(t->window());
    for (const auto& placed : targets())
      if (!isHiddenByCanvas(placed)) placed->warpPositionSize();
  }

  // `anchor` is the window currently covering this subtree's whole area.
  void build(const TargetArrangement& node, const SP<Layout::ITarget>& anchor) {
    if (node.leaf() || node.children.size() != 2 || !anchor) return;
    const auto second = node.children[1].first();
    if (!second || !owns(second) || !isHiddenByCanvas(second)) return;
    placeNext(second, anchor->position().middle(), node.across ? "preselect r" : "preselect d");
    setSplitRatio(second, node.ratio);
    build(node.children[0], anchor);
    build(node.children[1], second);
  }

  // Right after `second` split its anchor, their shared parent is the split just made. Dwindle
  // only adjusts the focused window's parent split; its ratio is 2x the first child's share.
  void setSplitRatio(const SP<Layout::ITarget>& second, double share) {
    auto w = second->window();
    if (!w || !Desktop::focusState()) return;
    Desktop::focusState()->rawWindowFocus(w, Desktop::FOCUS_REASON_DESKTOP_STATE_CHANGE);
    const double ratio = std::clamp(2.0 * share, 0.1, 1.9);
    (void)CDwindleAlgorithm::layoutMsg(std::format("splitratio {:.4f} exact", ratio));
  }

  // A target marked to arrive Map-only, just remembered: hidden, never handed to dwindle or the
  // row (before syncRowMode, which would otherwise place it with the working set).
  // No layout places it, so park gives it its size: the agent's, for the screen it arrives on
  // (park::agentWindowSize), kept from then on, through the glasses coming or going.
  bool arriveHidden(const SP<Layout::ITarget>& target) {
    if (m_arriveHidden.empty() || !m_arriveHidden.take(target, agent::steadyNowMs())) return false;
    if (!isHiddenByCanvas(target)) m_hidden.emplace_back(target);
    if (auto w = target->window()) w->setHidden(true);
    park(target, /*agent_arrival=*/true);
    return true;
  }

  bool owns(const SP<Layout::ITarget>& target) const {
    return std::ranges::any_of(m_all, [&](const auto& ref) { return ref.lock() == target; });
  }

  void remember(const SP<Layout::ITarget>& target) {
    prune();
    if (!owns(target)) m_all.emplace_back(target);
  }

  void forget(const SP<Layout::ITarget>& target) {
    auto same_or_dead = [&](const WP<Layout::ITarget>& ref) {
      auto t = ref.lock();
      return !t || t == target;
    };
    std::erase_if(m_all, same_or_dead);
    std::erase_if(m_hidden, same_or_dead);
    std::erase_if(m_parkSizes, [&](const ParkSize& k) { return same_or_dead(k.target); });
    std::erase_if(m_keptSizes, [&](const KeptSize& k) { return same_or_dead(k.target); });
  }

  void prune() {
    auto dead = [](const WP<Layout::ITarget>& ref) { return !ref.lock(); };
    std::erase_if(m_all, dead);
    std::erase_if(m_hidden, dead);
    std::erase_if(m_parkSizes, [&](const ParkSize& k) { return dead(k.target); });
  }

  std::vector<WP<Layout::ITarget>> m_all;
  std::vector<WP<Layout::ITarget>> m_hidden;
  agent::ArriveHiddenMarks<WP<Layout::ITarget>> m_arriveHidden;
  std::vector<ParkSize> m_parkSizes;
  bool m_frozen = false;
  bool m_recalcPending = false;
  // The row's scroll as the Map set full width aside, to scroll back to as it closes.
  std::optional<double> m_offsetAsideFullWidth;
  // The windows whose columns it narrowed.
  std::vector<WP<Layout::ITarget>> m_asideFullWidth;

  bool m_row = false;
  bool m_syncing = false;
  bool m_warp = false;  // place without animation, as the row follows the fingers
  std::vector<RowColumn> m_columns;
  std::vector<KeptSize> m_keptSizes;
  double m_offset = 0;
  WP<Layout::ITarget> m_lastFocused;
  // Where the current swipe started.
  std::optional<double> m_scrollFrom;
  // Just placed from the Map: the next window focused there doesn't scroll the row.
  bool m_keepPlacement = false;
};

}  // namespace omarchy::canvas
