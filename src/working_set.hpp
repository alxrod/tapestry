// SPDX-License-Identifier: MIT
// Portable per-workspace CanvasEngine and working-set state: which windows dwindle tiles
// and which the canvas layout hides; and the window-group tree, one CanvasEngine per level.
#pragma once

#include "canvas_groups.hpp"
#include "title_edit.hpp"

#include "canvas_core/canvas_engine.h"
#include "canvas_core/map_push.h"
#include "canvas_core/workspace_layout.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace omarchy::canvas {

using WorkspaceId = uint32_t;
using WindowId = holodesk::canvas::Id;

// Map scroll glide time constant. Hyprland's touchpad deltas pan the Map about 4x as far as
// the fingers move (15 libinput px per 60 DIP notch, input.cpp), and a glide coasts
// speed x time constant, so this lands a flick about where macOS's 500 ms would at 1:1.
inline constexpr double kOmarchyScrollInertiaDecayMs = 150.0;

inline holodesk::canvas::Policy omarchyMapPolicy() {
  holodesk::canvas::Policy p;
  p.title_height = 30.0;
  p.control_size = 0.0;
  p.live_map = true;
  p.map_scroll_inertia_decay_ms = kOmarchyScrollInertiaDecayMs;
  // Map title bars hold only the title and a close badge, so they never need the taller
  // compact layout canvas-core uses to wrap controls on narrow cards.
  p.map_compact_title_width = 0.0;
  // A dragged card floats over the others; on release they move the least they can to clear it.
  // Otherwise cards never overlap, and at any zoom two are at least 24 px apart on screen.
  p.map_min_screen_gap = 24.0;
  return p;
}

// The room below every Map card for its title bar, which the plugin draws above the window's
// rectangle: the bar's fixed screen height in world units at the Map's zoom on this work area.
// One value for the whole Map, so it follows the screen the Map was last shown on.
inline void setMapTitleReserve(const holodesk::canvas::Bounds& work_area,
                               const holodesk::canvas::Policy& policy) {
  const double zoom = holodesk::canvas::MapScale(
      holodesk::canvas::AllocateCanvasViewport(work_area, holodesk::canvas::Mode::kMap).bounds);
  holodesk::canvas::MapTitleReserve() =
      zoom > 0 ? holodesk::canvas::MapTitleHeight(1e9, policy) / zoom : 0;
}

// Where a window that arrives Map-only gets its card: beside the working set, in
// the view the Map opens on (WorkspaceCanvasState::openOnWorkingSet: the working set's average
// card centre in the middle), so the user finds it there. `working` holds the working set's card
// bounds (not empty); the card is `w` x `h` world units; `view_width` is the Map's width in world
// units. The free spot in that view nearest the slot just right of the rightmost working card,
// else that slot, moved right past any card in the way.
inline holodesk::canvas::Bounds mapOnlyCardBounds(const holodesk::canvas::Layout& layout,
                                                  const std::vector<holodesk::canvas::Bounds>& working,
                                                  double view_width, double w, double h, double gap) {
  using holodesk::canvas::Bounds;
  using holodesk::canvas::kBandHeight;
  h = std::min(h, kBandHeight);
  const auto clamp_y = [&](double y) { return std::clamp(y, 0.0, kBandHeight - h); };
  const auto& rightmost = *std::ranges::max_element(working, {}, &Bounds::right);
  const double anchor_x = rightmost.right() + gap, anchor_y = clamp_y(rightmost.y);
  double sum = 0;
  for (const auto& b : working) sum += b.x + b.width / 2;
  const double view_x = sum / static_cast<double>(working.size()) - view_width / 2;
  const auto free = [&](const Bounds& r) {
    return std::ranges::none_of(layout.cards, [&](const holodesk::canvas::Card& c) {
      return holodesk::canvas::Intersects(r, c.bounds, gap);
    });
  };
  // Candidates sit beside or aligned with an existing card (as canvas-core's NewWindowBounds).
  std::vector<double> xs{anchor_x}, ys{anchor_y, 0, kBandHeight - h};
  for (const auto& c : layout.cards) {
    const auto& b = c.bounds;
    xs.insert(xs.end(), {b.right() + gap, b.x - gap - w, b.x, b.right() - w});
    ys.insert(ys.end(), {b.bottom() + gap, b.y - gap - h, b.y, b.bottom() - h});
  }
  std::optional<Bounds> best;
  double best_distance = 0;
  for (double x : xs)
    for (double y : ys) {
      const Bounds r{x, y, w, h};
      if (x < view_x || r.right() > view_x + view_width || y < 0 || r.bottom() > kBandHeight || !free(r))
        continue;
      const double distance = std::hypot(x - anchor_x, y - anchor_y);
      if (!best || distance < best_distance) {
        best = r;
        best_distance = distance;
      }
    }
  if (best) return *best;
  Bounds r{anchor_x, anchor_y, w, h};
  for (bool moved = true; moved;) {
    moved = false;
    for (const auto& c : layout.cards) {
      if (!holodesk::canvas::Intersects(r, c.bounds, gap)) continue;
      r.x = std::max(r.x, c.bounds.right() + gap);
      moved = true;
    }
  }
  return r;
}

// The free spot nearest top-left (`x`, `y`) for a card `w` x `h` whose collision footprint is `fh`
// tall (its bounds plus any title or stack reserve below): never over a footprint in `others` or
// closer than `gap` to one, and within the band. Candidates sit beside or aligned with the others,
// and past the rightmost of them, which is always free.
inline std::optional<holodesk::canvas::Bounds> nearestFreeSpot(const std::vector<holodesk::canvas::Bounds>& others,
                                                               double x, double y, double w, double h,
                                                               double fh, double gap) {
  using holodesk::canvas::Bounds;
  const double max_y = std::max(0.0, holodesk::canvas::kBandHeight - fh);
  const double want_y = std::clamp(y, 0.0, max_y);
  std::vector<double> xs{x}, ys{want_y, 0.0, max_y};
  double rightmost = x;
  for (const auto& o : others) {
    xs.insert(xs.end(), {o.right() + gap, o.x - gap - w});
    ys.insert(ys.end(), {o.bottom() + gap, o.y - gap - fh});
    rightmost = std::max(rightmost, o.right() + gap);
  }
  xs.push_back(rightmost);  // past every card: always free
  std::optional<Bounds> best;
  double best_d = 0;
  for (const double cx : xs)
    for (const double cy : ys) {
      if (cy < 0 || cy > max_y) continue;
      const Bounds fp{cx, cy, w, fh};
      if (std::ranges::any_of(others, [&](const Bounds& o) { return holodesk::canvas::Intersects(fp, o, gap - 1e-6); }))
        continue;
      const double d = std::hypot(cx - x, cy - want_y);
      if (!best || d < best_d) {
        best = Bounds{cx, cy, w, h};
        best_d = d;
      }
    }
  return best;
}

// Make room for a run of cards (`run`, by card id) put down among the others, like inserting
// into a row: cards overlapping the run's rows that start at or after its left edge move right past
// it; ones that start before it move left. Then canvas-core's repair is the safety net for anything
// still closer than the Map gap (a card keeps its own width, which can be wider than the room it
// was given): row by row first, which keeps the order, else the general repair, which always
// clears every pair, `anchor` staying put.
inline void pushAsideForCards(holodesk::canvas::Layout& draft, const std::set<holodesk::canvas::Id>& run,
                              holodesk::canvas::Id anchor, double gap) {
  double gx0 = 0, gx1 = 0, gy0 = 0, gy1 = 0;
  bool first = true;
  for (const auto& c : draft.cards) {
    if (!run.contains(c.id)) continue;
    gx0 = first ? c.bounds.x : std::min(gx0, c.bounds.x);
    gx1 = first ? c.bounds.right() : std::max(gx1, c.bounds.right());
    gy0 = first ? c.bounds.y : std::min(gy0, c.bounds.y);
    gy1 = first ? c.bounds.bottom() : std::max(gy1, c.bounds.bottom());
    first = false;
  }
  if (first) return;
  double push_right = 0, push_left = 0;
  for (const auto& c : draft.cards) {
    if (run.contains(c.id)) continue;
    if (c.bounds.bottom() <= gy0 || c.bounds.y >= gy1) continue;  // other rows
    if (c.bounds.right() <= gx0 - gap || c.bounds.x >= gx1 + gap) continue;  // already clear
    if (c.bounds.x >= gx0) push_right = std::max(push_right, gx1 + gap - c.bounds.x);
    else push_left = std::max(push_left, c.bounds.right() + gap - gx0);
  }
  for (auto& c : draft.cards) {
    if (run.contains(c.id) || c.bounds.bottom() <= gy0 || c.bounds.y >= gy1) continue;
    if (c.bounds.x >= gx0) c.bounds.x += push_right;
    else c.bounds.x -= push_left;
  }
  if (holodesk::canvas::MapCardsCrowded(draft.cards, gap)) {
    if (auto repaired = holodesk::canvas::RepairMapGroupsOnAxis(draft, holodesk::canvas::Axis::kAcross, gap))
      draft.cards = std::move(*repaired);
    if (holodesk::canvas::MapCardsCrowded(draft.cards, gap))
      draft.cards = holodesk::canvas::RepairMapGroups(draft, anchor, gap);
  }
}

// How the windows picked in Map sit relative to each other, as a binary split tree. Working
// mode builds dwindle's tree from it so the tiles keep the Map arrangement.
struct WorkingArrangement {
  WindowId window = 0;  // leaves only
  bool across = true;   // children side by side (true) or stacked (false)
  double ratio = 0.5;   // first child's share of the split
  std::vector<WorkingArrangement> children;  // empty (leaf) or exactly two

  bool leaf() const noexcept { return children.empty(); }

  WindowId firstWindow() const noexcept {
    return leaf() ? window : children.front().firstWindow();
  }

  void collectWindows(std::vector<WindowId>& out) const {
    if (leaf()) {
      out.push_back(window);
      return;
    }
    for (const auto& c : children) c.collectWindows(out);
  }

  // canvas-core Tile tree -> arrangement over each card's top window. Leaves without a
  // window drop out, and so do group cards, which are no windows to tile; a split left with one
  // child collapses into it.
  static std::optional<WorkingArrangement> fromTile(const holodesk::canvas::Tile& node,
                                                    const holodesk::canvas::Layout& layout) {
    if (node.leaf()) {
      const auto* card = holodesk::canvas::FindCard(layout, node.card);
      const WindowId top = card ? holodesk::canvas::Top(*card) : 0;
      if (!top || isGroupCard(top)) return std::nullopt;
      WorkingArrangement leaf;
      leaf.window = top;
      return leaf;
    }
    std::vector<WorkingArrangement> kids;
    for (const auto& child : node.children) {
      if (auto a = fromTile(child, layout)) kids.push_back(std::move(*a));
    }
    if (kids.empty()) return std::nullopt;
    if (kids.size() == 1) return std::move(kids.front());
    // Fold any n-ary split into nested binary splits, first child first.
    WorkingArrangement out;
    out.across = node.axis == holodesk::canvas::Axis::kAcross;
    out.ratio = std::clamp(node.ratio, 0.05, 0.95);
    while (kids.size() > 2) {
      WorkingArrangement tail;
      tail.across = out.across;
      tail.ratio = 0.5;
      tail.children = {std::move(kids[kids.size() - 2]), std::move(kids.back())};
      kids.pop_back();
      kids.back() = std::move(tail);
    }
    out.children = std::move(kids);
    return out;
  }
};

// Recover a binary split tree from tiled window rectangles (dwindle's tiles are a guillotine
// partition: every split is one straight cut across its region).
inline std::optional<WorkingArrangement> arrangementFromTiles(
    std::vector<std::pair<WindowId, holodesk::canvas::Bounds>> tiles) {
  if (tiles.empty()) return std::nullopt;
  if (tiles.size() == 1) {
    WorkingArrangement leaf;
    leaf.window = tiles.front().first;
    return leaf;
  }
  constexpr double kSlack = 24.0;  // gaps between tiles
  for (const bool across : {true, false}) {
    auto start = [&](const auto& t) { return across ? t.second.x : t.second.y; };
    auto end = [&](const auto& t) { return across ? t.second.right() : t.second.bottom(); };
    std::sort(tiles.begin(), tiles.end(), [&](const auto& a, const auto& b) { return start(a) < start(b); });
    double first_end = end(tiles.front());
    for (size_t i = 1; i < tiles.size(); ++i) {
      if (start(tiles[i]) + kSlack >= first_end) {  // a clean cut before tile i
        std::vector<std::pair<WindowId, holodesk::canvas::Bounds>> a(tiles.begin(), tiles.begin() + i);
        std::vector<std::pair<WindowId, holodesk::canvas::Bounds>> b(tiles.begin() + i, tiles.end());
        const double lo = start(tiles.front());
        double hi = lo;
        for (const auto& t : tiles) hi = std::max(hi, end(t));
        auto left = arrangementFromTiles(a);
        auto right = arrangementFromTiles(b);
        if (!left || !right) return std::nullopt;
        WorkingArrangement split;
        split.across = across;
        split.ratio = hi > lo ? std::clamp((start(tiles[i]) - lo) / (hi - lo), 0.05, 0.95) : 0.5;
        split.children = {std::move(*left), std::move(*right)};
        return split;
      }
      first_end = std::max(first_end, end(tiles[i]));
    }
  }
  return std::nullopt;  // not a guillotine partition
}

struct WorkingSetDiff {
  bool selection_committed = false;
  std::vector<WindowId> to_hide;
  std::vector<WindowId> to_show;
  std::vector<WindowId> selected;
  std::optional<WorkingArrangement> arrangement;  // set when Map picked the working set
  // Where the picked cards' average center was across the Map: 0 at its left edge, 1 at its
  // right. Set when the user picked them there.
  std::optional<double> map_center_x;
};

struct WindowRemoveOutcome {
  bool removed = false;
  bool should_auto_open_map = false;
  // The window was the last in the group being viewed, which went: the view is now its parent's
  // Map (WorkspaceCanvasState::viewedLevel).
  bool view_changed = false;
};

// Why an agent's group op (WorkspaceCanvasState::agentCreateGroup and the rest) was refused; the
// plugin replies each as one line (agent_cards.cpp).
enum class AgentGroupError : std::uint8_t {
  kNone,
  kNoSuchWindow,  // an item names no window this workspace has
  kNoSuchGroup,   // an item or the group named is no group here
  kInWorkingSet,  // an item is, or the group holds, a working-set window (`windows` names them)
  kBadTitle,      // not a title the user could type (validGroupTitle)
  kWouldNest,     // a group into itself or into a group inside it
  kRefused,       // canvas-core refused the change (a Map holding too many cards, say)
};

struct AgentGroupResult {
  AgentGroupError error = AgentGroupError::kNone;
  GroupId group = 0;              // agentCreateGroup: the new group
  std::vector<WindowId> windows;  // kInWorkingSet: the working-set windows; agentCloseGroup: those to close
  std::optional<holodesk::canvas::Bounds> bounds;  // agentPlaceGroup: where the group's card went
  bool ok() const noexcept { return error == AgentGroupError::kNone; }
};

inline AgentGroupResult refusal(AgentGroupError why) {
  AgentGroupResult r;
  r.error = why;
  return r;
}

// What a pick in the Map is gathering cards for (WorkspaceCanvasState::togglePick): SUPER-clicks
// (and SUPER+A, every window) pick windows to take to focus mode together; Shift-clicks pick cards, windows and groups, to make a
// window group of.
enum class PickPurpose : std::uint8_t { kFocusMode, kGroup };
// The fewest cards a Shift pick makes a group of.
inline constexpr std::size_t kMinGroupPick = 2;

// What the plugin does after the user moves between levels in the Map (WorkspaceCanvasState::up,
// down, enter, escape, focusFromOutside). The model has already done its part; this says what is
// left for Hyprland's side.
enum class NavAction {
  // Nothing: refused (the Map isn't open, the top has no level above it), or the Map stays as it
  // was (a level holding only groups has nothing to show in focus mode).
  kNone,
  // The Map stays open, now on viewedLevel(): give the swapped-in engine the work area
  // (SetViewport), publish the windows' sizes again (its cards have only what they had when it
  // was left) and redraw.
  kSwitchedLevel,
  // Close the Map as today. The model has closed it already (setMapOpen(false)); first hide
  // diff.to_hide, windows still tiled that are no longer in the tiled level (moved out by a group
  // op while the Map was open), which focus mode no longer shows. diff.selection_committed is false.
  kCloseMap,
  // Leave the Map with diff, exactly as with consumeMapSelectionIfReady's (or selectOnly's): the
  // model closed the Map; apply diff, markArranged(*diff.arrangement), restore fullscreen.
  kCommitted,
};

struct NavResult {
  NavAction action = NavAction::kNone;
  // viewedLevel() is not what it was before the call: whatever the action, the engine changed
  // (levelsGeneration() moved too). For kCloseMap and kCommitted the Map is closing anyway.
  bool level_changed = false;
  // The level changed under a group op (the group viewed emptied and went), not by moving between
  // levels: the Map shows the new one at once, without the move between them (session.cpp).
  bool forced = false;
  WorkingSetDiff diff;  // kCloseMap and kCommitted
};

class WorkspaceCanvasState {
 public:
  explicit WorkspaceCanvasState(holodesk::canvas::Bounds viewport = {0, 0, 1920, 1080})
      : engine_(holodesk::canvas::Layout{}, omarchyMapPolicy()) {
    setMapTitleReserve(viewport, engine_.policy());
    engine_.SetViewport(viewport, 0.0);
    levels_.emplace(kTopLevel, Level{});
  }

  holodesk::canvas::CanvasEngine& engine() noexcept { return engine_; }
  const holodesk::canvas::CanvasEngine& engine() const noexcept { return engine_; }

  bool mapOpen() const noexcept { return map_open_; }
  void setMapOpen(bool open) noexcept {
    map_open_ = open;
    if (!open) picked_.clear();
  }

  // Picks in the Map: cards gathered one at a time (or by a marquee drawn with the modifier held),
  // wherever they are in the level viewed, that act together when the modifier is let go. A SUPER
  // pick takes its windows to focus mode (commitPick); a Shift pick makes a window group of its
  // cards, windows and groups alike (groupPick). One pick at a time: picking for the other
  // purpose drops the one under way. In the order they were picked.
  const std::vector<WindowId>& pickedWindows() const noexcept { return picked_; }
  bool picking() const noexcept { return !picked_.empty(); }
  bool picking(PickPurpose purpose) const noexcept { return picking() && pick_purpose_ == purpose; }
  bool isPicked(WindowId id) const noexcept {
    return std::find(picked_.begin(), picked_.end(), id) != picked_.end();
  }
  void clearPick() noexcept { picked_.clear(); }

  // Whether `id`'s card can join a pick for `purpose`: a card in the Map shown, and for focus mode
  // a window (a group's card is no window to tile; ownsWindow says so too).
  bool pickable(WindowId id, PickPurpose purpose) const {
    if (!map_open_ || levelOf(id) != viewed_) return false;
    return isGroupCard(id) ? purpose == PickPurpose::kGroup : ownsWindow(id);
  }

  // Add `id` to the pick, or take it back out if it is already there. Returns whether it is
  // picked now.
  bool togglePick(WindowId id, PickPurpose purpose = PickPurpose::kFocusMode) {
    if (!pickable(id, purpose)) return false;
    pickFor(purpose);
    if (const auto it = std::find(picked_.begin(), picked_.end(), id); it != picked_.end()) {
      picked_.erase(it);
      return false;
    }
    picked_.push_back(id);
    return true;
  }

  // A marquee drawn with the pick's modifier held adds the cards it touches to the pick instead of
  // leaving the Map with them. Returns whether the engine was drawing one.
  bool pickMarquee(double now, PickPurpose purpose = PickPurpose::kFocusMode) {
    const auto& g = engine_.gesture();
    if (!map_open_ || g.kind != holodesk::canvas::GestureKind::kSelection) return false;
    const auto cards = g.selection;
    engine_.Cancel(now);
    pickFor(purpose);
    for (const auto card_id : cards) {
      const auto* card = holodesk::canvas::FindCard(engine_.layout(), card_id);
      const WindowId top = card ? holodesk::canvas::Top(*card) : 0;
      if (top && pickable(top, purpose) && !isPicked(top)) picked_.push_back(top);
    }
    return true;
  }

  // SUPER+A in the Map: every window whose card is in the level viewed joins the focus-mode pick,
  // as a SUPER marquee over the whole level would (a stack's top window; a group's card is no window
  // to tile). Letting go of SUPER takes them all to focus mode. Returns whether anything is picked.
  bool pickAll() {
    if (!map_open_) return false;
    pickFor(PickPurpose::kFocusMode);
    for (const auto& card : engine_.layout().cards) {
      const WindowId top = holodesk::canvas::Top(card);
      if (top && pickable(top, PickPurpose::kFocusMode) && !isPicked(top)) picked_.push_back(top);
    }
    return picking();
  }

  // Shift let go: two or more picked cards become a group in the level viewed (createGroup, which
  // moves the tiled level along when they hold every tiled window). Fewer make none: a stray
  // Shift-click must not wrap a lone window in a group. The pick is used up either way. Returns
  // the new group, or 0.
  GroupId groupPick(double now) {
    if (pick_purpose_ != PickPurpose::kGroup) return 0;
    auto picked = std::exchange(picked_, {});
    std::erase_if(picked, [&](WindowId w) { return !pickable(w, PickPurpose::kGroup); });
    if (picked.size() < kMinGroupPick) return 0;
    return createGroup(viewed_, picked, now);
  }

  // The window whose card (title bar and stack badge included) is topmost under `p`, in
  // monitor-local coordinates, or 0 over the bare ground.
  WindowId windowAt(holodesk::canvas::Point p, double now) {
    const auto view = engine_.Project(now);
    for (auto it = view.cards.rbegin(); it != view.cards.rend(); ++it) {
      if (it->retiring || !it->window) continue;
      if (it->bounds.contains(p) || it->hits.title.contains(p) ||
          it->stack_cue.footprint.contains(p))
        return it->window;
    }
    return 0;
  }

  // SUPER+Q / SUPER+W in the Map: ask the window whose card is under the pointer to close (the
  // effect takeCloseEffects() hands out). Over the bare ground it closes nothing. Returns
  // whether a close was asked for.
  bool closeWindowAt(holodesk::canvas::Point p, double now) {
    if (!map_open_) return false;
    const WindowId win = windowAt(p, now);
    // A group's card closes nothing: it is no window.
    return win && !isGroupCard(win) && engine_.PerformForWindow(win, holodesk::canvas::Action::kClose, now);
  }

  // Turn the pick into the Map's selection, as if it had been marqueed: one window focuses it,
  // several tile together, laid out the way their cards sit relative to each other. The next
  // consumeMapSelectionIfReady() then leaves the Map with them. The pick is used up either way;
  // false when nothing usable was picked or the windows can't share the screen.
  bool commitPick(double now) {
    auto picked = std::exchange(picked_, {});
    if (pick_purpose_ != PickPurpose::kFocusMode) return false;  // a Shift pick makes a group
    std::erase_if(picked, [&](WindowId w) { return isGroupCard(w) || !ownsWindow(w); });
    if (!map_open_ || picked.empty()) return false;
    engine_.Cancel(now);
    if (picked.size() == 1)
      return engine_.PerformForWindow(picked.front(), holodesk::canvas::Action::kFocus, now);
    return engine_.TileWindows(picked, now);
  }

  const std::set<WindowId>& activeWindows() const noexcept { return active_; }
  const std::set<WindowId>& hiddenWindows() const noexcept { return hidden_; }

  bool ownsWindow(WindowId id) const noexcept {
    return active_.contains(id) || hidden_.contains(id);
  }

  bool isHiddenWindow(WindowId id) const noexcept { return hidden_.contains(id); }

  // Window sizes read now (`after`) differ from `before` only by windows this workspace no longer
  // has (closed, moved away, floated): every remaining window is the size it was, and none is new.
  // removeWindow already took their cards away, so there is nothing to publish again.
  bool onlyWindowsLeft(const std::map<WindowId, std::pair<double, double>>& before,
                       const std::map<WindowId, std::pair<double, double>>& after) const {
    if (after.size() >= before.size()) return false;
    for (const auto& [id, size] : after) {
      const auto it = before.find(id);
      if (it == before.end() || it->second != size) return false;
    }
    for (const auto& [id, size] : before) {
      if (!after.contains(id) && ownsWindow(id)) return false;
    }
    return true;
  }

  // The window sizes last given to the engine of the Map viewed as its native geometry, and the
  // scale its cards are at. Each publication is the engine's next configuration, and an engine
  // refuses one that isn't newer than the last it took: the count is kept here, with the engines it
  // numbers (the viewed one and every level's waiting in the level table), so it moves with them
  // when a workspace is renumbered and starts again only with a new workspace state. It is the
  // workspace's, not a level's, so it only grows for each level's engine too (canvas-core takes any
  // later configuration).
  struct PublishedSizes {
    std::uint32_t configuration = 0;
    // The last publication's sizes: the windows whose cards were in the Map viewed then.
    std::map<WindowId, std::pair<double, double>> sizes;
    double scale = 0;  // world units per logical pixel; 0 until the first publication
    std::uint32_t refusals = 0;  // publications the engine refused since the last it took
    // levelsGeneration() when published: a level switch or a card moved between levels leaves an
    // engine without the sizes published since, so they go again whatever changed.
    std::uint64_t levels_generation = 0;
    // Each window's size as last published, in whichever level's Map: whether a publication
    // brings a new size (and so re-lays out the working set) or only the same ones again.
    std::map<WindowId, std::pair<double, double>> window_sizes;
  };
  const PublishedSizes& publishedSizes() const noexcept { return published_; }

  enum class Publication {
    kUnchanged,    // the same sizes to the same engine: nothing given
    kWindowsLeft,  // only windows gone from an open Map: nothing given, nothing moves
    kPublished,    // taken, and a card's size or the card scale is new
    kRepublished,  // taken, every size as before: a level switch or a group op alone, no card moved
    kRefused,      // the engine refused it: the cards of windows new since the last one stay blank
  };

  // Give the Map viewed every window's size there (logical pixels) as a card at `scale`, and its
  // group cards their fixed size (nativeCardConstraints, below the class). kPublished or
  // kRepublished when the engine took it (its cards now have these sizes); only kPublished brings
  // a size that is new, which lays the working set out again.
  Publication publishNativeSizes(std::map<WindowId, std::pair<double, double>> sizes, double scale);

  // A window joins this workspace's Map: in the working set (`tiled`), or Map-only. A Map-only
  // window's card goes beside the working set where the Map opens (mapOnlyCardBounds), at
  // `card_size` (world units) when it is known; any other new card where canvas-core puts a new
  // window. A new window's card goes in the tiled level (whose windows focus mode shows, and where
  // the Map opens), except a Map-only one arriving while the Map is open, which goes in the level
  // viewed. A window the user launches while the Map views a nested level belongs in that level
  // however it arrives, but from here a launch looks like an agent's window arriving tiled: the
  // plugin's launch path says so with admitWindowToLevel(viewedLevel(), ...). One this workspace
  // already has keeps its card, in whichever level holds it.
  bool admitWindow(WindowId id, bool tiled, double now,
                   std::optional<std::pair<double, double>> card_size = std::nullopt) {
    return admitWindowToLevel(map_open_ && !tiled ? viewed_ : tiled_, id, tiled, now, card_size);
  }

  // admitWindow, a new window's card going in `level`'s Map (which needn't be the one viewed).
  bool admitWindowToLevel(LevelId level, WindowId id, bool tiled, double now,
                          std::optional<std::pair<double, double>> card_size = std::nullopt) {
    if (!id || isGroupCard(id)) return false;
    if (ownsWindow(id)) {
      if (tiled) {
        hidden_.erase(id);
        active_.insert(id);
      } else {
        active_.erase(id);
        hidden_.insert(id);
      }
      return true;
    }
    auto* eng = engineFor(level);
    if (!eng) return false;
    auto draft = eng->layout();
    // The view is the viewed engine's: a waiting level's Map was last sized when it was shown, and
    // the screen may have changed since.
    const auto view = engine_.viewport();
    auto bounds = holodesk::canvas::NewWindowBounds(draft, view, eng->policy());
    if (!tiled) {
      std::vector<holodesk::canvas::Bounds> working;
      std::set<holodesk::canvas::Id> seen;
      for (WindowId wid : active_) {
        const auto* card = holodesk::canvas::WindowCard(draft, wid);
        if (card && seen.insert(card->id).second) working.push_back(card->bounds);
      }
      const double zoom = holodesk::canvas::MapScale(view);
      if (!working.empty() && zoom > 0) {
        const double w = card_size && card_size->first > 0 ? card_size->first : holodesk::canvas::kNewWindowWidth;
        const double h = card_size && card_size->second > 0 ? card_size->second : holodesk::canvas::kNewWindowHeight;
        bounds = mapOnlyCardBounds(draft, working, view.width / zoom, w, h, eng->policy().map_gap);
      }
    }
    if (!holodesk::canvas::AdmitLayoutWindow(draft, id, 0, /*background=*/true, bounds, eng->policy(),
                                             holodesk::canvas::AdmissionPlacement::kSeparateCard)) {
      return false;
    }
    if (!eng->ObserveMembership(draft, now)) return false;
    settle(level, now);
    if (tiled)
      active_.insert(id);
    else
      hidden_.insert(id);
    window_level_[id] = level;
    keepCardsUnstacked(now);
    return true;
  }

  // Lay the working set out in the Map the way it is tiled: each tiled window's card goes where
  // the window sits on screen (scaled like the cards themselves), anchored on a card that was
  // already part of the working set, and every other card is pushed clear. Skipped when the
  // tiling is the one already laid out, so hand-placed cards stay put.
  bool arrangeMapLikeTiles(const std::vector<std::pair<WindowId, holodesk::canvas::Bounds>>& tiles,
                           double logical_to_world, double now, bool force = false) {
    if (tiles.size() < 2 || !(logical_to_world > 0)) return false;
    const auto arrangement = arrangementFromTiles(tiles);
    if (!arrangement) return false;
    const std::string signature = arrangementSignature(*arrangement);
    if (signature == arranged_signature_ && !force) return false;

    auto draft = engine_.layout();
    // Anchor: the first tiled window that was already laid out with this working set.
    const auto* anchor = &tiles.front();
    for (const auto& t : tiles) {
      if (arranged_windows_.contains(t.first)) {
        anchor = &t;
        break;
      }
    }
    const auto* anchor_card = holodesk::canvas::WindowCard(draft, anchor->first);
    if (!anchor_card) return false;
    const double ax = anchor_card->bounds.x, ay = anchor_card->bounds.y;
    const holodesk::canvas::Id anchor_card_id = anchor_card->id;
    // dwindle's gaps scale below the Map's minimum card gap, which would read as overlap; every
    // cut between tiles gets the Map gap on top, so neighbours stay neighbours.
    const double map_gap = engine_.policy().map_gap;
    auto cuts_before = [&](double edge, bool across) {
      int n = 0;
      std::set<long> seen;
      for (const auto& t : tiles) {
        const double cut = across ? t.second.right() : t.second.bottom();
        if (cut <= edge + 1 && seen.insert(std::lround(cut)).second) ++n;
      }
      return n;
    };
    const int anchor_cx = cuts_before(anchor->second.x, true), anchor_cy = cuts_before(anchor->second.y, false);
    // A card's title bar is drawn above its window, in the room MapTitleReserve keeps below
    // the card, so a card stacked under another starts the Map gap after that room.
    const double stacked_gap = map_gap + holodesk::canvas::MapTitleReserve();
    double top = 0, bottom = 0;
    bool first = true;
    for (const auto& [wid, rect] : tiles) {
      const auto* card = holodesk::canvas::WindowCard(draft, wid);
      if (!card || holodesk::canvas::Top(*card) != wid) return false;
      for (auto& c : draft.cards) {
        if (c.id != card->id) continue;
        c.bounds.x = ax + (rect.x - anchor->second.x) * logical_to_world +
                     (cuts_before(rect.x, true) - anchor_cx) * map_gap;
        c.bounds.y = ay + (rect.y - anchor->second.y) * logical_to_world +
                     (cuts_before(rect.y, false) - anchor_cy) * stacked_gap;
        top = first ? c.bounds.y : std::min(top, c.bounds.y);
        bottom = first ? c.bounds.bottom() : std::max(bottom, c.bounds.bottom());
        first = false;
      }
    }
    // Keep the group inside the Map band.
    double shift = 0;
    if (top < 0) shift = -top;
    else if (bottom > holodesk::canvas::kBandHeight) shift = holodesk::canvas::kBandHeight - bottom;
    if (shift != 0) {
      for (const auto& [wid, rect] : tiles) {
        for (auto& c : draft.cards)
          if (holodesk::canvas::Top(c) == wid) c.bounds.y += shift;
      }
    }
    // Push the other cards aside for the tiles' cards, as for any run put down among them.
    std::set<holodesk::canvas::Id> run;
    for (const auto& c : draft.cards) {
      bool member = false;
      for (const auto& t : tiles) member |= holodesk::canvas::Top(c) == t.first;
      if (member) run.insert(c.id);
    }
    pushAsideForCards(draft, run, anchor_card_id, engine_.policy().map_gap);
    // Keep the working set in view: if it isn't all on screen where the camera is, centre it.
    // (canvas-core's Map projection: screen x = view.x + (world x - camera_x) * MapScale(view).)
    {
      const auto view = engine_.viewport();
      const double zoom = holodesk::canvas::MapScale(view);
      double lo = 0, hi = 0;
      bool any = false;
      for (const auto& c : draft.cards) {
        if (!run.contains(c.id)) continue;
        lo = any ? std::min(lo, c.bounds.x) : c.bounds.x;
        hi = any ? std::max(hi, c.bounds.right()) : c.bounds.right();
        any = true;
      }
      if (any && zoom > 0) {
        const double visible_lo = draft.camera_x, visible_hi = draft.camera_x + view.width / zoom;
        if (lo < visible_lo || hi > visible_hi) draft.camera_x = (lo + hi) / 2 - view.width / 2 / zoom;
      }
    }
    arranged_signature_ = signature;
    arranged_windows_.clear();
    for (const auto& t : tiles) arranged_windows_.insert(t.first);
    if (draft.cards == engine_.layout().cards && draft.camera_x == engine_.layout().camera_x) return false;
    return engine_.ObserveLayout(std::move(draft), now, holodesk::canvas::MotionReason::kTile);
  }

  // Opening the Map from Working mode: bare ground between cards wider than a new window closes
  // up to that width (CompactMapGaps), the cards around the working set staying put (without a
  // working set, the cards in the middle of the screen). Cards an agent placed (placeCard: a
  // Map-only window's, or a group's) stay where it put them, with the ground either side of them,
  // so its clusters stay apart. The Map scrolls so the middle of the screen is at the average of
  // the working set's centres, wherever it was before. A new window's width is about 0.44 band
  // heights; a 16:10 laptop shows about 1.8 of Map and a 9:16 portrait screen 0.62, so wherever the
  // Map is scrolled between its first and last card, a card is on screen.
  // Only on opening; while the Map is up, the user's scrolling and placing stand.
  bool openOnWorkingSet(double now) {
    auto draft = engine_.layout();
    const auto centre = [&]() -> std::optional<double> {
      std::set<holodesk::canvas::Id> seen;
      double sum = 0;
      for (WindowId wid : active_) {
        const auto* card = holodesk::canvas::WindowCard(draft, wid);
        if (!card || !seen.insert(card->id).second) continue;
        sum += card->bounds.x + card->bounds.width / 2;
      }
      if (seen.empty()) return std::nullopt;
      return sum / static_cast<double>(seen.size());
    };
    const auto view = engine_.viewport();
    const double zoom = holodesk::canvas::MapScale(view);
    // Without a working set, what the Map was last showing stays put.
    const double screen_centre = zoom > 0 ? draft.camera_x + view.width / 2 / zoom : draft.camera_x;
    std::vector<holodesk::canvas::Id> pinned;
    for (const auto& c : draft.cards) {
      if (placementHolds(holodesk::canvas::Top(c))) pinned.push_back(c.id);
    }
    draft.cards = holodesk::canvas::CompactMapGaps(draft.cards, holodesk::canvas::kNewWindowWidth,
                                                   centre().value_or(screen_centre), pinned);
    // The centre again after compacting: a working set spread over several runs moves.
    if (const auto c = centre(); c && zoom > 0 && view.width > 0) {
      const double camera_x = *c - view.width / 2 / zoom;
      if (std::abs(camera_x - draft.camera_x) >= 0.5) draft.camera_x = camera_x;
    }
    if (draft == engine_.layout()) return false;
    return engine_.ObserveLayout(std::move(draft), now, holodesk::canvas::MotionReason::kTile);
  }

  // An agent puts Map-only window `id`'s card, or a group's card (groupCardId), with its top-left at
  // world `x`, `y` (`tapestry-agent place`): there, or at the free spot nearest it, never over
  // another card or closer than the Map gap to one, and within the band. The card is placed from
  // then on: the Map's tidying on opening leaves it and the ground beside it (openOnWorkingSet),
  // and a size sync that shifts it puts it back (reapplyPlacements), until the user drags it
  // (userMovedCard), it moves to another level, or its window or group goes. Its bounds where it
  // went; none for a window that isn't Map-only here or a group that isn't. `x`, `y` are in the
  // Map of the level the card is in.
  std::optional<holodesk::canvas::Bounds> placeCard(WindowId id, double x, double y, double now) {
    using holodesk::canvas::Bounds;
    if (!placeable(id) || !std::isfinite(x) || !std::isfinite(y)) return std::nullopt;
    const LevelId level = levelOf(id).value_or(viewed_);
    auto* eng = engineFor(level);
    if (!eng) return std::nullopt;
    auto draft = eng->layout();
    holodesk::canvas::Card* card = nullptr;
    for (auto& c : draft.cards) {
      if (holodesk::canvas::Top(c) == id) card = &c;
    }
    if (!card) return std::nullopt;
    // Its collision footprint is taller than its bounds by any stack reserve.
    const double fh = holodesk::canvas::MapCollisionFootprint(*card).height;
    std::vector<Bounds> others;
    for (const auto& c : draft.cards) {
      if (c.id != card->id) others.push_back(holodesk::canvas::MapCollisionFootprint(c));
    }
    const auto best = nearestFreeSpot(others, x, y, card->bounds.width, card->bounds.height, fh,
                                      eng->policy().map_gap);
    if (!best) return std::nullopt;
    card->bounds = *best;
    if (!(draft == eng->layout()) &&
        !eng->ObserveLayout(std::move(draft), now, holodesk::canvas::MotionReason::kTile))
      return std::nullopt;
    settle(level, now);
    const auto* placed = holodesk::canvas::WindowCard(eng->layout(), id);
    if (!placed) return std::nullopt;
    placed_[id] = Placement{{x, y}, placed->bounds};
    return placed->bounds;
  }

  // Whether an agent placed `id`'s card, and where it went (its bounds then).
  bool isPlaced(WindowId id) const noexcept { return placed_.contains(id); }
  std::optional<holodesk::canvas::Bounds> placedBounds(WindowId id) const {
    const auto it = placed_.find(id);
    if (it == placed_.end()) return std::nullopt;
    return it->second.bounds;
  }

  // Card sizes changed under placed cards (the plugin published windows' sizes, or a new card
  // scale with the glasses): canvas-core re-fits them with its own collision repair, which moves
  // cards. Each placed Map-only window's card and group's card goes back to where the agent asked
  // for it, or the free spot nearest that (placeCard), left to right. True when any moved.
  bool reapplyPlacements(double now) {
    std::vector<std::pair<WindowId, holodesk::canvas::Point>> wanted;
    for (const auto& [id, p] : placed_) {
      if (placementHolds(id)) wanted.emplace_back(id, p.want);
    }
    std::ranges::sort(wanted, {}, [](const auto& e) { return e.second.x; });
    bool moved = false;
    for (const auto& [id, want] : wanted) {
      const auto at = itemBounds(id);
      if (!at || (at->x == want.x && at->y == want.y)) continue;
      const auto before = *at;
      if (const auto now_at = placeCard(id, want.x, want.y, now); now_at && !(*now_at == before)) moved = true;
    }
    return moved;
  }

  // Working-set window `id` goes back to the Map (an agent stowing a page it presented): Map-only,
  // its card where an agent placed it if it was placed (placeCard), else where a window arriving
  // Map-only goes, beside the working set (mapOnlyCardBounds). False for a window that isn't in the
  // working set here.
  bool stowWindow(WindowId id, double now) {
    if (!active_.contains(id)) return false;
    active_.erase(id);
    hidden_.insert(id);
    if (const auto placed = placedBounds(id)) {
      (void)placeCard(id, placed->x, placed->y, now);
      return true;
    }
    // In the level its card is in, beside that level's working-set cards.
    const LevelId level = levelOf(id).value_or(viewed_);
    auto* eng = engineFor(level);
    if (!eng) return true;
    auto draft = eng->layout();
    const auto* own = holodesk::canvas::WindowCard(draft, id);
    const auto view = engine_.viewport();  // the screen's now, not the waiting level's last
    const double zoom = holodesk::canvas::MapScale(view);
    if (!own || active_.empty() || !(zoom > 0)) return true;
    const auto own_id = own->id;
    const double w = own->bounds.width, h = own->bounds.height;
    auto others = draft;
    std::erase_if(others.cards, [&](const holodesk::canvas::Card& c) { return c.id == own_id; });
    std::vector<holodesk::canvas::Bounds> working;
    std::set<holodesk::canvas::Id> seen;
    for (WindowId wid : active_) {
      const auto* card = holodesk::canvas::WindowCard(others, wid);
      if (card && seen.insert(card->id).second) working.push_back(card->bounds);
    }
    if (working.empty()) return true;
    const auto bounds = mapOnlyCardBounds(others, working, view.width / zoom, w, h, eng->policy().map_gap);
    for (auto& c : draft.cards)
      if (c.id == own_id) c.bounds = bounds;
    if (!(draft == eng->layout())) {
      eng->ObserveLayout(std::move(draft), now, holodesk::canvas::MotionReason::kTile);
      settle(level, now);
    }
    return true;
  }

  // The user dragged card `card` in the Map: its windows are no longer where an agent placed them.
  // A card id names a card in one engine only; the user drags in the Map shown, the viewed level's.
  void userMovedCard(holodesk::canvas::Id card) {
    const auto* c = holodesk::canvas::FindCard(engine_.layout(), card);
    if (!c) return;
    for (const auto w : c->windows) placed_.erase(w);
  }

  // The working set was laid out from the Map itself (a pick): that is already its Map layout.
  void markArranged(const WorkingArrangement& arrangement) {
    arranged_signature_ = arrangementSignature(arrangement);
    std::vector<WindowId> windows;
    arrangement.collectWindows(windows);
    arranged_windows_ = {windows.begin(), windows.end()};
  }

  // Leaving Map with nothing picked: make `id` the whole working set, like a double-click. Its
  // level becomes the tiled level (focus mode shows one level's windows), and the closed Map views
  // it.
  WorkingSetDiff selectOnly(WindowId id, double now) {
    WorkingSetDiff diff;
    if (!ownsWindow(id)) return diff;
    tiledLevelBecomes(levelOf(id).value_or(tiled_));
    engine_.Cancel(now);
    engine_.Deactivate(now);
    setMapOpen(false);
    viewTiledLevelWhileClosed(now);
    diff.selection_committed = true;
    diff.selected = {id};
    WorkingArrangement leaf;
    leaf.window = id;
    diff.arrangement = leaf;
    for (WindowId w : active_) {
      if (w != id) diff.to_hide.push_back(w);
    }
    if (hidden_.contains(id)) diff.to_show.push_back(id);
    for (WindowId w : diff.to_hide) {
      active_.erase(w);
      hidden_.insert(w);
    }
    hidden_.erase(id);
    active_.insert(id);
    return diff;
  }

  // World centre of the card holding `id` (a window, or a group's card), if it has one, in the
  // Map of the level it is in.
  std::optional<holodesk::canvas::Point> cardCentre(WindowId id) const {
    const auto b = itemBounds(id);
    if (!b) return std::nullopt;
    return holodesk::canvas::Point{b->x + b->width / 2, b->y + b->height / 2};
  }

  // Where the last closed tiled window's card was, in its level's Map; leaving the Map with nothing
  // tiled picks the window nearest it (escape).
  std::optional<holodesk::canvas::Point> last_closed_centre;
  LevelId last_closed_level = kTopLevel;

  WindowRemoveOutcome removeWindow(WindowId id, double now) {
    WindowRemoveOutcome out;
    if (!ownsWindow(id)) return out;
    out.removed = true;
    const LevelId level = levelOf(id).value_or(viewed_);
    if (active_.contains(id)) {
      last_closed_centre = cardCentre(id);
      last_closed_level = level;
    }
    const LevelId viewed_before = viewed_;
    active_.erase(id);
    hidden_.erase(id);
    placed_.erase(id);
    std::erase(picked_, id);
    window_level_.erase(id);
    for (auto& [l, lv] : levels_) std::erase(lv.focus_set, id);
    if (auto* eng = engineFor(level)) {
      eng->ClosedWindow(id, /*approved=*/true, now);
      settle(level, now);
    }
    // The last window out of a group leaves it empty: it goes, and so may the groups above it.
    removeEmptyGroups(level, now);
    followTreeChange({}, now);
    out.view_changed = viewed_ != viewed_before;
    keepCardsUnstacked(now);
    // R2': never strand a canvas workspace looking empty while hidden windows remain.
    if (!map_open_ && active_.empty() && !hidden_.empty()) {
      out.should_auto_open_map = true;
    }
    return out;
  }

  bool markShown(WindowId id) {
    if (!hidden_.contains(id)) return false;
    hidden_.erase(id);
    active_.insert(id);
    return true;
  }

  // The windows' cards as the Map draws them: their average center, as a share of the Map's
  // width.
  std::optional<double> mapCenterX(const std::vector<WindowId>& windows) const {
    const auto& l = engine_.layout();
    const auto host = engine_.viewport();
    if (!(host.width > 0)) return std::nullopt;
    const auto band = holodesk::canvas::AllocateCanvasViewport(host, holodesk::canvas::Mode::kMap).bounds;
    double sum = 0;
    int count = 0;
    for (WindowId w : windows) {
      const auto* card = holodesk::canvas::WindowCard(l, w);
      if (!card) continue;
      const auto shown = holodesk::canvas::ProjectMap(card->bounds, band, l.camera_x, l.camera_y);
      sum += shown.x + shown.width / 2;
      ++count;
    }
    if (count == 0) return std::nullopt;
    return (sum / count - host.x) / host.width;
  }

  // If CanvasEngine transitioned out of Mode::kMap (card double-click or marquee release),
  // extract the selected top-of-card working set, compute exact hide/show deltas, reset
  // CanvasEngine cleanly back to settled Mode::kMap (no 220 ms phantom motion), and close Map.
  WorkingSetDiff consumeMapSelectionIfReady(double now) {
    WorkingSetDiff diff;
    const auto& l = engine_.layout();
    if (l.mode == holodesk::canvas::Mode::kMap) return diff;

    // Group cards are no windows to tile: they drop out of the selection (fromTile drops them).
    bool groups_only = false;
    if (l.mode == holodesk::canvas::Mode::kFocus) {
      const WindowId active = engine_.active_window();
      groups_only = isGroupCard(active);
      if (active && !groups_only) {
        diff.selected.push_back(active);
        WorkingArrangement leaf;
        leaf.window = active;
        diff.arrangement = leaf;
      }
    } else if (l.mode == holodesk::canvas::Mode::kMultitask && l.tree) {
      diff.arrangement = WorkingArrangement::fromTile(*l.tree, l);
      if (diff.arrangement) diff.arrangement->collectWindows(diff.selected);
      groups_only = diff.selected.empty() && treeHoldsGroupCard(*l.tree, l);
    }
    diff.map_center_x = mapCenterX(diff.selected);

    // Always settle back to Mode::kMap cleanly so re-opening Map has zero phantom zoom.
    engine_.Perform(holodesk::canvas::Action::kMap, now);
    engine_.Deactivate(now);
    // Only groups selected: there is nothing to leave the Map with, so it stays open.
    if (groups_only) return diff;
    setMapOpen(false);

    if (diff.selected.empty()) {
      viewTiledLevelWhileClosed(now);
      return diff;
    }
    diff.selection_committed = true;
    // What was picked is in the level viewed, which is now the tiled one.
    tiledLevelBecomes(viewed_);

    const std::set<WindowId> desired(diff.selected.begin(), diff.selected.end());
    for (WindowId w : active_) {
      if (!desired.contains(w)) diff.to_hide.push_back(w);
    }
    for (WindowId w : diff.selected) {
      if (hidden_.contains(w)) diff.to_show.push_back(w);
    }
    for (WindowId w : diff.to_hide) {
      active_.erase(w);
      hidden_.insert(w);
    }
    for (WindowId w : diff.to_show) {
      hidden_.erase(w);
      active_.insert(w);
    }
    return diff;
  }

  // Promote a window when next-stack rotates the top of a stacked card that is currently
  // represented in the dwindle working set.
  WorkingSetDiff promoteStackTop(WindowId old_top, WindowId new_top) {
    WorkingSetDiff diff;
    if (!old_top || !new_top || old_top == new_top) return diff;
    if (active_.contains(old_top) && hidden_.contains(new_top)) {
      active_.erase(old_top);
      hidden_.insert(old_top);
      hidden_.erase(new_top);
      active_.insert(new_top);
      diff.selection_committed = true;
      diff.to_hide.push_back(old_top);
      diff.to_show.push_back(new_top);
      diff.selected.assign(active_.begin(), active_.end());
    }
    return diff;
  }

  // The windows the Map asked to close, the ones asked in a level's Map before it was left included.
  std::vector<WindowId> takeCloseEffects() {
    std::vector<WindowId> closes;
    auto effects = std::exchange(pending_effects_, {});
    for (auto& eff : engine_.TakeEffects()) effects.push_back(std::move(eff));
    for (const auto& eff : effects) {
      // A group's card closes nothing: it is no window.
      if (eff.kind == holodesk::canvas::EffectKind::kCloseWindow && eff.window != 0 && !isGroupCard(eff.window)) {
        closes.push_back(eff.window);
      }
    }
    return closes;
  }

  std::vector<WindowId> showAll() {
    std::vector<WindowId> result(hidden_.begin(), hidden_.end());
    for (WindowId w : result) active_.insert(w);
    hidden_.clear();
    setMapOpen(false);
    return result;
  }
  // ---- Levels and window groups ------------------------------------------------------------
  //
  // Every group is a level with its own Map: its own CanvasEngine. engine_ always holds the Map of
  // the level being viewed; every other level's engine waits in the level table, and viewing
  // another level swaps the engines (swapToLevel). Only the engine changes: a level's cards keep
  // their own layout, camera and history, and collision and push-apart run over one level's cards
  // as they do over the workspace's today. active_ and hidden_ stay the workspace's, as they mirror
  // what Hyprland tiles and hides, whatever level a window's card is in, so ownsWindow and every
  // reader of them is unchanged. A window's card is in exactly one level (levelOf); a group's card
  // is in its parent level's Map.

  LevelId viewedLevel() const noexcept { return viewed_; }
  bool hasLevel(LevelId level) const { return levels_.contains(level); }

  // Counts every change of which engine is viewed (swapToLevel, asked for or forced by a group
  // going) and of which engine a card is in (the group ops). A card moved to another engine has
  // none of the native geometry the plugin gave it in the one it left, and a swapped-in engine has
  // only what it had when it was left: the plugin publishes window sizes again when this changes.
  std::uint64_t levelsGeneration() const noexcept { return levels_generation_; }

  // View `level`'s Map: a gesture under way in the Map left is cancelled and the engines swap.
  // The pick is dropped: it was made among the cards of the level left. False for no such level.
  bool swapToLevel(LevelId level, double now) {
    const auto it = levels_.find(level);
    if (it == levels_.end()) return false;
    if (level == viewed_) return true;
    if (engine_.gesture().kind != holodesk::canvas::GestureKind::kIdle) engine_.Cancel(now);
    engine_.Deactivate(now);
    // A close the Map asked for and the plugin hasn't taken yet still happens (takeCloseEffects).
    for (auto& eff : engine_.TakeEffects()) pending_effects_.push_back(std::move(eff));
    const auto view = engine_.viewport();
    const auto host = hostViewport();
    std::swap(engine_, *it->second.engine);
    levels_.at(viewed_).engine = std::move(it->second.engine);
    it->second.engine.reset();
    viewed_ = level;
    // The Map is on the screen the level left was on (the plugin sets the exact work area again).
    if (!(engine_.viewport() == view)) engine_.SetViewport(host, now);
    picked_.clear();
    ++levels_generation_;
    keepTrailAbove();
    return true;
  }

  // `level`'s Map: the engine viewed for the level viewed, else the one waiting in the table.
  holodesk::canvas::CanvasEngine* engineFor(LevelId level) {
    if (level == viewed_) return &engine_;
    const auto it = levels_.find(level);
    return it == levels_.end() || !it->second.engine ? nullptr : &*it->second.engine;
  }
  const holodesk::canvas::CanvasEngine* engineFor(LevelId level) const {
    return const_cast<WorkspaceCanvasState*>(this)->engineFor(level);
  }

  // The level whose Map holds `item`'s card: a window's, or a group's card (its parent level).
  std::optional<LevelId> levelOf(WindowId item) const {
    if (isGroupCard(item)) {
      const GroupId g = groupOfCard(item);
      const auto it = levels_.find(g);
      if (g == kTopLevel || it == levels_.end()) return std::nullopt;
      return it->second.parent;
    }
    const auto it = window_level_.find(item);
    if (it == window_level_.end()) return std::nullopt;
    return it->second;
  }

  // What `level`'s Map holds, windows and group cards, in its cards' order.
  std::vector<WindowId> levelItems(LevelId level) const {
    std::vector<WindowId> out;
    if (const auto* eng = engineFor(level))
      for (const auto& card : eng->layout().cards) out.insert(out.end(), card.windows.begin(), card.windows.end());
    return out;
  }
  // Only its windows.
  std::vector<WindowId> levelWindows(LevelId level) const {
    auto out = levelItems(level);
    std::erase_if(out, [](WindowId w) { return isGroupCard(w); });
    return out;
  }

  // `item`'s card (a window's, or a group's) in the Map of the level it is in.
  std::optional<holodesk::canvas::Bounds> itemBounds(WindowId item) const {
    const auto level = levelOf(item);
    const auto* eng = level ? engineFor(*level) : nullptr;
    const auto* card = eng ? holodesk::canvas::WindowCard(eng->layout(), item) : nullptr;
    if (!card) return std::nullopt;
    return card->bounds;
  }

  // Every level's cards, the top level first, then the groups in the order they were made:
  // `visit(level, card)`. For the agents' `cards`, which list every window wherever it is.
  template <class Visit>
  void visitLevelCards(Visit&& visit) const {
    for (const auto& [level, lv] : levels_)
      if (const auto* eng = engineFor(level))
        for (const auto& card : eng->layout().cards) visit(level, card);
  }

  // The groups, in the order they were made; the ones whose cards are in `level`'s Map.
  std::vector<GroupId> groups() const {
    std::vector<GroupId> out;
    for (const auto& [level, lv] : levels_)
      if (level != kTopLevel) out.push_back(level);
    return out;
  }
  std::vector<GroupId> groupsAt(LevelId level) const {
    std::vector<GroupId> out;
    for (const auto& [g, lv] : levels_)
      if (g != kTopLevel && lv.parent == level) out.push_back(g);
    return out;
  }
  std::optional<LevelId> groupParent(GroupId group) const { return levelOf(groupCardId(group)); }
  std::vector<WindowId> groupMembers(GroupId group) const {
    return group == kTopLevel ? std::vector<WindowId>{} : levelItems(group);
  }
  // Every window inside `group`, in the groups inside it too, at any depth: its Map's cards in
  // order, a group's card standing for that group's windows in turn. Never a group's card. None for
  // the top level or no such group.
  std::vector<WindowId> groupWindowsDeep(GroupId group) const {
    std::vector<WindowId> out;
    if (group != kTopLevel && levels_.contains(group)) collectWindowsDeep(group, out, levels_.size());
    return out;
  }
  // Whether `level` is `group` or inside it, at any depth.
  bool isAncestorOrSelf(GroupId group, LevelId level) const {
    for (std::size_t hops = 0; hops <= levels_.size(); ++hops) {
      if (level == group) return true;
      if (level == kTopLevel) return false;
      const auto it = levels_.find(level);
      if (it == levels_.end()) return false;
      level = it->second.parent;
    }
    return false;
  }
  // `level`, or once it is gone (its group emptied or dissolved) the nearest level above it that
  // is still here.
  LevelId survivingLevel(LevelId level) const {
    while (level != kTopLevel && !levels_.contains(level)) {
      const auto it = removed_parent_.find(level);
      if (it == removed_parent_.end()) return kTopLevel;
      level = it->second;
    }
    return level;
  }

  // A group's title, empty when it has none (it shows as kUntitledGroupTitle).
  std::string groupTitle(GroupId group) const {
    const auto it = levels_.find(group);
    return group == kTopLevel || it == levels_.end() ? std::string{} : it->second.title;
  }
  bool renameGroup(GroupId group, std::string title) {
    const auto it = levels_.find(group);
    if (group == kTopLevel || it == levels_.end()) return false;
    it->second.title = std::move(title);
    return true;
  }

  // The windows focus mode last showed from `level`, in order, which it shows again when the
  // level is tiled once more. Kept as given; whoever restores it keeps only the level's own windows.
  const std::vector<WindowId>& levelFocusSet(LevelId level) const {
    static const std::vector<WindowId> none;
    const auto it = levels_.find(level);
    return it == levels_.end() ? none : it->second.focus_set;
  }
  void setLevelFocusSet(LevelId level, std::vector<WindowId> windows) {
    if (const auto it = levels_.find(level); it != levels_.end()) it->second.focus_set = std::move(windows);
  }

  // `items` (windows and group cards, all in `level`'s Map) become a new group inside `level`. Its
  // card takes their place: at the free spot nearest their bounding box's centre, at the fixed
  // group-card size. Inside, they keep where they sit relative to each other, shifted so the
  // group's own Map starts at x = 0, its camera on them. Returns the group, or 0 when an item
  // isn't in `level` (or is named twice) or there are none. Any number of items makes a group;
  // how many the user must pick is the caller's rule.
  //
  // Every group op here keeps the navigator in step (followTreeChange): if it moved every tiled
  // window into one level, that level is the tiled one now; a level it removed is replaced by the
  // nearest one above it.
  GroupId createGroup(LevelId level, const std::vector<WindowId>& items, double now) {
    const auto before = tiledWindowsInTiledLevel();
    const GroupId g = createGroupHere(level, items, now);
    followTreeChange(before, now);
    return g;
  }

  // `item` (a window, or a group's card) goes into `group`, beside the cards already there. Never
  // a group into itself or into a group inside it. False when refused or already there.
  bool joinGroup(WindowId item, GroupId group, double now) {
    if (group == kTopLevel) return false;
    return moveToLevel(item, group, now);
  }

  // `item` goes into `level`'s Map (the top level's included), beside its working-set cards, else
  // beside its rightmost card: how a window in another level comes into the one tiled. The level
  // it left goes if that left it empty.
  bool moveToLevel(WindowId item, LevelId level, double now) {
    const auto before = tiledWindowsInTiledLevel();
    const bool moved = moveToLevelHere(item, level, now);
    followTreeChange(before, now);
    return moved;
  }

  // An agent presents `window`, which is in another level's Map: it joins the tiled level first,
  // so focus mode keeps showing one level's windows. True when it is in the tiled level now.
  bool joinTiledLevel(WindowId window, double now) {
    if (isGroupCard(window) || !ownsWindow(window)) return false;
    return levelOf(window) == tiled_ || moveToLevel(window, tiled_, now);
  }

  // The minus on a window's card in a group (minusItem): `item` goes up to the group's parent
  // level, beside the group's card. The group goes if that emptied it. Any item can be lifted, a
  // group's card too, though the Map offers it only for windows. False at the top level.
  bool liftItem(WindowId item, double now) {
    const auto from = levelOf(item);
    if (!from || *from == kTopLevel) return false;
    const auto before = tiledWindowsInTiledLevel();
    const LevelId parent = levels_.at(*from).parent;
    const bool moved = moveItem(item, parent, itemBounds(groupCardId(*from)), now);
    followTreeChange(before, now);
    return moved;
  }

  // `group` comes apart: its cards go to its parent's Map where its card was (their left edge at
  // the card's, each keeping its place relative to the others) and the cards there move aside for
  // them. Any group can be dissolved: the minus on a group's card does it (minusItem), and the
  // group-tree fuzz exercises it alongside the other ops.
  bool dissolveGroup(GroupId group, double now) {
    const auto before = tiledWindowsInTiledLevel();
    const bool done = dissolveGroupHere(group, now);
    followTreeChange(before, now);
    return done;
  }

  // ---- Group ops from an agent (`tapestry-agent group-*`, `place WS gN`) ------------------------
  //
  // An agent organizes the Map-only windows it opened for the user into groups. Items are windows
  // (their plugin ids) and groups' cards (groupCardId), in any level of this workspace. Nothing here
  // touches the user's working set: a working-set window is refused as an item, and a group holding
  // one is never closed, so an agent can't take the user's on-screen work into a group or close
  // it. Each op's items are checked whole before anything moves; a move the Map itself refuses
  // partway (it holds no more cards) leaves the items before it where they went, and the reply
  // says so. The Map may be open or closed; the
  // navigator follows each op as it follows the Map's own (followTreeChange), so the view and the
  // tiled level change only as those rules say.

  // `items` become a new group titled `title` at the top level: each item goes to the top level's Map
  // first (moveToLevel), wherever it was. A window arriving Map-only lands in the tiled level, which
  // may be a group, and a group made where the items are would land inside whatever group they share;
  // the top level is the one place an agent can always find its group again.
  AgentGroupResult agentCreateGroup(std::vector<WindowId> items, std::string_view title, double now) {
    AgentGroupResult r = checkAgentItems(items);
    if (!r.ok()) return r;
    if (!validGroupTitle(title)) return refusal(AgentGroupError::kBadTitle);
    for (const WindowId item : items) {
      if (isGroupCard(item) && !levels_.contains(groupOfCard(item))) continue;
      if (levelOf(item) != kTopLevel && !moveToLevel(item, kTopLevel, now))
        return refusal(AgentGroupError::kRefused);
    }
    // A group named among the items goes if an item inside it moved out and left it empty.
    std::erase_if(items,
                  [&](WindowId item) { return isGroupCard(item) && !levels_.contains(groupOfCard(item)); });
    r.group = createGroup(kTopLevel, items, now);
    if (!r.group) return refusal(AgentGroupError::kRefused);
    renameGroup(r.group, std::string(title));
    return r;
  }

  // `items` go into `level`'s Map (a group's, or the top level's), each beside its cards as
  // moveToLevel puts it; one already there stays. A group the move empties goes.
  AgentGroupResult agentMoveItems(LevelId level, std::vector<WindowId> items, double now) {
    if (level != kTopLevel && !levels_.contains(level)) return refusal(AgentGroupError::kNoSuchGroup);
    AgentGroupResult r = checkAgentItems(items);
    if (!r.ok()) return r;
    for (const WindowId item : items)
      if (isGroupCard(item) && isAncestorOrSelf(groupOfCard(item), level))
        return refusal(AgentGroupError::kWouldNest);
    for (const WindowId item : items) {
      if (isGroupCard(item) && !levels_.contains(groupOfCard(item))) continue;  // emptied by a move before
      if (levelOf(item) != level && !moveToLevel(item, level, now)) return refusal(AgentGroupError::kRefused);
    }
    return r;
  }

  AgentGroupResult agentRenameGroup(GroupId group, std::string_view title) {
    if (group == kTopLevel || !levels_.contains(group)) return refusal(AgentGroupError::kNoSuchGroup);
    if (!validGroupTitle(title)) return refusal(AgentGroupError::kBadTitle);
    renameGroup(group, std::string(title));
    return {};
  }

  // The windows to close to close `group`: every window inside it (groupWindowsDeep), which the
  // plugin asks to close politely, each app free to ask about unsaved work or refuse, as the X on a
  // group's card does. Nothing changes here: the group goes as its last window closes
  // (removeEmptyGroups). Refused, naming them, while it holds a working-set window.
  AgentGroupResult agentCloseGroup(GroupId group) const {
    if (group == kTopLevel || !levels_.contains(group)) return refusal(AgentGroupError::kNoSuchGroup);
    AgentGroupResult r;
    for (const WindowId w : groupWindowsDeep(group))
      if (active_.contains(w)) r.windows.push_back(w);
    if (!r.windows.empty()) {
      r.error = AgentGroupError::kInWorkingSet;
      return r;
    }
    r.windows = groupWindowsDeep(group);
    return r;
  }

  // `group`'s card with its top-left at `x`, `y` in its parent's Map, placed as placeCard places a
  // Map-only window's.
  AgentGroupResult agentPlaceGroup(GroupId group, double x, double y, double now) {
    if (group == kTopLevel || !levels_.contains(group)) return refusal(AgentGroupError::kNoSuchGroup);
    AgentGroupResult r;
    r.bounds = placeCard(groupCardId(group), x, y, now);
    if (!r.bounds) r.error = AgentGroupError::kRefused;
    return r;
  }

  // ---- Group ops from the Map's pointer ---------------------------------------------------------

  // The minus on `item`'s card in the Map viewed (chrome_layout.hpp's CardControlHit::kMinus). A
  // window's card inside a group goes up one level (liftItem); a window at the top has no minus. A
  // group's card, at the top or inside a group, unpacks the group (dissolveGroup): its cards,
  // windows and the groups inside it alike, go to the Map it is in where its card was, and the group
  // goes. A nested group moves up whole. Nothing closes.
  bool minusItem(WindowId item, double now) {
    if (!map_open_ || levelOf(item) != viewed_) return false;
    if (isGroupCard(item)) {
      // As the X does: a gesture under way ends first, even if the Map then refuses the unpack.
      if (engine_.gesture().kind != holodesk::canvas::GestureKind::kIdle) engine_.Cancel(now);
      return dissolveGroup(groupOfCard(item), now);
    }
    if (viewed_ == kTopLevel) return false;
    return liftItem(item, now);
  }

  // The close X on `item`'s card in the Map viewed (CardControlHit::kClose). A window's asks that
  // window to close, as the engine's own X does. A group's asks every window inside it to close, in
  // the groups inside it too (groupWindowsDeep), at once and with no confirmation. Either way the
  // plugin takes the closes (takeCloseEffects) and asks each app politely, so one may ask about
  // unsaved work first, or refuse: the group keeps what stays open, and goes once its last window
  // has (removeEmptyGroups). True when a close was asked for.
  bool closeItem(WindowId item, double now) {
    if (!map_open_) return false;
    if (!isGroupCard(item)) return engine_.PerformForWindow(item, holodesk::canvas::Action::kClose, now);
    if (levelOf(item) != viewed_) return false;
    // As the engine's own close does: a gesture under way ends first.
    if (engine_.gesture().kind != holodesk::canvas::GestureKind::kIdle) engine_.Cancel(now);
    const auto windows = groupWindowsDeep(groupOfCard(item));
    for (WindowId w : windows)
      pending_effects_.push_back({holodesk::canvas::EffectKind::kCloseWindow, w, false});
    return !windows.empty();
  }

  // The item a card drag in the Map viewed is moving (kMapMove: by its title bar), or 0.
  WindowId draggedItem() const {
    const auto& g = engine_.gesture();
    if (g.kind != holodesk::canvas::GestureKind::kMapMove) return 0;
    if (g.window) return g.window;
    const auto* card = holodesk::canvas::FindCard(engine_.layout(), g.card);
    return card ? holodesk::canvas::Top(*card) : 0;
  }

  // While a card is dragged by its title bar: the group whose card is the one under `p`
  // (monitor-local) besides the dragged card, which the dragged card joins if let go there; 0 for
  // none (bare ground, a window's card, no drag, or a press that hasn't moved yet). Never the
  // dragged group itself or a group inside it.
  GroupId dropTargetAt(holodesk::canvas::Point p, double now) {
    const auto& g = engine_.gesture();
    const WindowId dragged = draggedItem();
    if (!map_open_ || !dragged || !g.moved) return 0;
    const auto view = engine_.Project(now);
    for (auto it = view.cards.rbegin(); it != view.cards.rend(); ++it) {
      if (it->card == g.card || it->window == dragged || it->retiring) continue;
      if (!it->bounds.contains(p) && !it->hits.title.contains(p)) continue;
      if (!isGroupCard(it->window)) return 0;
      const GroupId target = groupOfCard(it->window);
      if (isGroupCard(dragged) && isAncestorOrSelf(groupOfCard(dragged), target)) return 0;
      return levels_.contains(target) ? target : 0;
    }
    return 0;
  }

  // The pointer moved to `p` during whatever gesture is under way: remember the drop target there
  // (dropTarget). True when it changed.
  bool trackDropTarget(holodesk::canvas::Point p, double now) {
    // With no groups there is nothing to drop onto: no projection on every pointer move.
    if (levels_.size() == 1) return std::exchange(drop_target_, 0) != 0;
    const GroupId target = dropTargetAt(p, now);
    return std::exchange(drop_target_, target) != target;
  }
  // The group whose card the dragged card would join if let go now, for the Map to highlight; 0
  // for none. Only while that drag lasts.
  GroupId dropTarget() const {
    const auto& g = engine_.gesture();
    if (!map_open_ || g.kind != holodesk::canvas::GestureKind::kMapMove || !g.moved) return 0;
    return levels_.contains(drop_target_) ? drop_target_ : 0;
  }

  // The group whose card's title bar is topmost under `p` (monitor-local) in the Map viewed, while
  // no gesture is under way: its pencil shows (render_chrome.cpp). 0 for none (a window's card,
  // a group's body, the bare ground, or a drag).
  GroupId titleBarAt(holodesk::canvas::Point p, double now) {
    if (!map_open_ || levels_.size() == 1) return 0;
    if (engine_.gesture().kind != holodesk::canvas::GestureKind::kIdle) return 0;
    const auto view = engine_.Project(now);
    for (auto it = view.cards.rbegin(); it != view.cards.rend(); ++it) {
      if (it->retiring || !it->window) continue;
      if (!it->bounds.contains(p) && !it->hits.title.contains(p)) continue;
      if (!isGroupCard(it->window) || !it->hits.title.contains(p)) return 0;
      const GroupId g = groupOfCard(it->window);
      return levels_.contains(g) ? g : 0;
    }
    return 0;
  }
  // The pointer moved to `p`: remember the title bar under it (hoveredTitle). True when that changed.
  bool trackTitleHover(holodesk::canvas::Point p, double now) {
    const GroupId g = titleBarAt(p, now);
    return std::exchange(hovered_title_, g) != g;
  }
  // The group whose title bar the pointer is over, in the Map viewed; 0 for none.
  GroupId hoveredTitle() const {
    if (!map_open_ || !hovered_title_ || !levels_.contains(hovered_title_)) return 0;
    return levelOf(groupCardId(hovered_title_)) == viewed_ ? hovered_title_ : 0;
  }
  void clearTitleHover() noexcept { hovered_title_ = 0; }

  // The dragged card is let go at `p`. Over a group's card (dropTargetAt) it joins that group: the
  // drag is undone first, so nothing is left half-moved if the join is refused. True when the
  // release was this one's (the engine's gesture is over); otherwise it is the engine's as usual.
  bool dropIntoGroup(holodesk::canvas::Point p, double now) {
    const GroupId target = dropTargetAt(p, now);
    const WindowId item = draggedItem();
    drop_target_ = 0;
    if (!target || !item) return false;
    engine_.Cancel(now);
    joinGroup(item, target, now);
    return true;
  }

  // ---- Moving between levels ---------------------------------------------------------------
  //
  // Two levels matter at once. The tiled level is the one whose windows focus mode shows: active_
  // holds only its windows whenever the Map is closed, and the Map opens on it. The viewed level is
  // the one whose Map is in engine_. Climbing out of a group or clicking into one changes only the
  // viewed level; nothing is tiled or hidden while the Map is open. Hyprland's tiling is frozen
  // while the Map is up, and applying a working-set diff moves the keyboard focus, so re-tiling on
  // every level change would leave Esc an undo to do. Instead the tiled level changes only when the
  // Map is left with a selection (consumeMapSelectionIfReady, selectOnly), and every other way out
  // (escape, down at the tiled level) goes back to the tiled level's Map and closes it as before.
  //
  // The trail is the levels climbed out of with up(), the latest last: down() retraces it back to
  // where the user was before going into focus mode, so up, up, down, down ends where it started.
  // Clicking into a group (enter) or leaving the Map with a selection starts a new path and clears
  // it; a level on it that goes is dropped from it.
  //
  // Each level remembers the windows focus mode last showed from it (levelFocusSet), saved as the
  // tiled level moves elsewhere, so going back down into it shows them again.

  LevelId tiledLevel() const noexcept { return tiled_; }
  const std::vector<LevelId>& trail() const noexcept { return trail_; }

  // The Map opens (before its engine is sized, laid out and drawn): it shows the tiled level, with
  // no trail. True when that swapped engines (the plugin publishes the windows' sizes again).
  // Every close already leaves the tiled level viewed (checkGroupTree holds it), so this is only a
  // guard against a raw swapToLevel or setMapOpen(false) made while the Map was closed.
  bool openOnTiledLevel(double now) {
    trail_.clear();
    const LevelId before = viewed_;
    swapToLevel(tiled_, now);
    return viewed_ != before;
  }

  // SUPER+E or a swipe straight up in a group's Map: its parent's Map, scrolled to the group's card.
  // Nothing at the top (kNone).
  NavResult up(double now) {
    NavResult r;
    if (!map_open_ || viewed_ == kTopLevel || !levels_.contains(viewed_)) return r;
    const LevelId child = viewed_;
    if (!swapToLevel(levels_.at(child).parent, now)) return r;
    trail_.push_back(child);
    engine_.FrameWindow(groupCardId(child), now);
    r.action = NavAction::kSwitchedLevel;
    r.level_changed = true;
    return r;
  }

  // A click on the Map's breadcrumb (breadcrumb.hpp): straight to `ancestor`, a level the viewed
  // one is inside, as if up() were pressed once for each level between. Each level climbed out of
  // goes on the trail, so down() retraces them one at a time, and every Map passed is scrolled to
  // the card of the group it was left for, as up() leaves it. Any other level, the viewed one
  // included, is refused (kNone).
  NavResult jumpTo(LevelId ancestor, double now) {
    if (!map_open_ || ancestor == viewed_ || !levels_.contains(ancestor) || !isAncestorOrSelf(ancestor, viewed_))
      return {};
    NavResult r;
    for (std::size_t hops = 0; viewed_ != ancestor && hops < levels_.size(); ++hops)
      if (up(now).action != NavAction::kSwitchedLevel) break;
    r.level_changed = true;
    r.action = NavAction::kSwitchedLevel;
    return r;
  }

  // The groups from the one at the top down to `level` (`level` last), as the breadcrumb names
  // them; empty for the top level or no such level.
  std::vector<GroupId> levelPath(LevelId level) const {
    std::vector<GroupId> path;
    for (std::size_t hops = 0; level != kTopLevel && hops < levels_.size(); ++hops) {
      const auto it = levels_.find(level);
      if (it == levels_.end()) return {};
      path.push_back(level);
      level = it->second.parent;
    }
    std::ranges::reverse(path);
    return path;
  }

  // SUPER+SHIFT+E or a swipe straight down: back down the trail one level; with no trail, toward
  // focus mode. Above the tiled level (a group op made a group of the tiled windows from here, or
  // the trail was cut), one level down the path to it, so down, down reaches its focus mode as if
  // the user had climbed out of it. At the tiled level, closing the Map as Esc does. At any other
  // level (one clicked into) its windows go to focus mode: the ones focus mode last showed from
  // it, else its window nearest the middle of the view, through the same commit as a SUPER pick. A
  // level holding only groups has nothing to show: the Map stays (kNone).
  NavResult down(double now) {
    if (!map_open_) return {};
    if (!trail_.empty()) {
      const LevelId back = trail_.back();
      trail_.pop_back();
      return viewLevel(back, now);
    }
    if (viewed_ == tiled_) return closeOnTiledLevel(now);
    if (isAncestorOrSelf(viewed_, tiled_)) {
      LevelId next = tiled_;
      while (levels_.at(next).parent != viewed_) next = levels_.at(next).parent;
      return viewLevel(next, now);
    }
    const auto own = levelWindows(viewed_);
    std::vector<WindowId> show;
    for (const WindowId w : levelFocusSet(viewed_))
      if (std::ranges::find(own, w) != own.end() && std::ranges::find(show, w) == show.end()) show.push_back(w);
    if (show.empty())
      if (const auto w = nearestWindowIn(viewed_, levelViewCentre(viewed_), /*descend=*/false)) show = {*w};
    if (show.empty()) return {};
    return commitWindows(show, now);
  }

  // A click on a group's card body: its Map, as a new path (the trail cleared). Any level may be
  // entered (the plugin's jump to a window in another level enters that window's level).
  NavResult enter(LevelId level, double now) {
    if (!map_open_ || !levels_.contains(level)) return {};
    trail_.clear();
    return viewLevel(level, now);
  }

  // Esc, and every other plain close of the Map: back to the tiled level's Map, then close it as
  // today (kCloseMap). A window a group op took out of the tiled level while the Map was open is
  // hidden. With nothing tiled, leaving would show an empty desktop: the tiled level's window
  // nearest the one closed last goes to focus mode alone (kCommitted); failing one there, the
  // nearest in the groups inside it, then in the levels above it. With no windows at all, the Map
  // stays (kNone): no Esc ever leaves the user on an empty desktop or a Map that won't close
  // while windows remain.
  NavResult escape(double now) {
    if (!map_open_) return {};
    trail_.clear();
    const LevelId before = viewed_;
    swapToLevel(tiled_, now);
    auto r = closeOnTiledLevel(now);
    r.level_changed = viewed_ != before;
    return r;
  }

  // Focus came from outside the Map (alt-tab, a notification, focuswindow) to `window`. One in
  // another level than the tiled one is shown alone and its level becomes the tiled one, as
  // selectOnly (kCommitted, the Map closed if it was open). One in the tiled level, or not this
  // workspace's, is the caller's as today (kNone).
  NavResult focusFromOutside(WindowId window, double now) {
    NavResult r;
    if (isGroupCard(window) || !ownsWindow(window) || levelOf(window) == tiled_) return r;
    const LevelId before = viewed_;
    r.diff = selectOnly(window, now);
    r.level_changed = viewed_ != before;
    if (r.diff.selection_committed) r.action = NavAction::kCommitted;
    return r;
  }

  // What is wrong with the group tree, or empty when it is whole: every window this workspace
  // owns has one card, in the level the index says; every group has one card, in its parent's
  // Map, and something inside it; every chain of parents reaches the top; no card is anything else.
  // For tests.
  std::string checkGroupTree() const {
    const auto name = [](WindowId id) {
      return isGroupCard(id) ? "group " + std::to_string(groupOfCard(id)) : "window " + std::to_string(id);
    };
    if (!levels_.contains(kTopLevel)) return "no top level";
    if (!levels_.contains(viewed_)) return "the viewed level " + std::to_string(viewed_) + " is gone";
    if (!levels_.contains(tiled_)) return "the tiled level " + std::to_string(tiled_) + " is gone";
    if (!map_open_ && viewed_ != tiled_)
      return "the closed Map views level " + std::to_string(viewed_) + ", not the tiled level " + std::to_string(tiled_);
    {
      LevelId above = viewed_;
      for (auto it = trail_.rbegin(); it != trail_.rend(); above = *it++) {
        if (!levels_.contains(*it)) return "level " + std::to_string(*it) + " on the trail is gone";
        if (*it == above || !isAncestorOrSelf(above, *it))
          return "level " + std::to_string(*it) + " on the trail isn't inside level " + std::to_string(above);
      }
    }
    std::map<WindowId, std::vector<LevelId>> seen;
    for (const auto& [level, lv] : levels_) {
      if ((level == viewed_) != !lv.engine) return "level " + std::to_string(level) + "'s engine is misplaced";
      for (const auto& card : engineFor(level)->layout().cards) {
        if (card.windows.size() != 1) return "a card in level " + std::to_string(level) + " stacks";
        for (const WindowId w : card.windows) seen[w].push_back(level);
      }
    }
    for (const WindowId w : active_)
      if (hidden_.contains(w)) return name(w) + " is both tiled and hidden";
    std::set<WindowId> owned(active_.begin(), active_.end());
    owned.insert(hidden_.begin(), hidden_.end());
    for (const WindowId w : owned) {
      const auto it = window_level_.find(w);
      if (it == window_level_.end()) return name(w) + " has no level";
      if (seen[w] != std::vector<LevelId>{it->second})
        return name(w) + " has " + std::to_string(seen[w].size()) + " card(s), not one in level " +
               std::to_string(it->second);
    }
    for (const auto& [w, level] : window_level_)
      if (!owned.contains(w)) return name(w) + " is indexed but not owned";
    // A placement outlives a stay in the working set (stowWindow puts the card back), not the window;
    // a group's goes with its group.
    for (const auto& [w, placement] : placed_) {
      if (isGroupCard(w) && (groupOfCard(w) == kTopLevel || !levels_.contains(groupOfCard(w))))
        return name(w) + " is placed but gone";
      if (!isGroupCard(w) && !owned.contains(w)) return name(w) + " is placed but not owned";
    }
    for (const WindowId w : picked_)
      if (levelOf(w) != viewed_) return name(w) + " is picked outside the level viewed";
    for (const auto& [g, lv] : levels_) {
      if (g == kTopLevel) continue;
      if (!levels_.contains(lv.parent)) return name(groupCardId(g)) + "'s parent is gone";
      if (seen[groupCardId(g)] != std::vector<LevelId>{lv.parent})
        return name(groupCardId(g)) + " has " + std::to_string(seen[groupCardId(g)].size()) +
               " card(s), not one in level " + std::to_string(lv.parent);
      if (!isAncestorOrSelf(kTopLevel, g)) return name(groupCardId(g)) + "'s parents never reach the top";
      if (levelItems(g).empty()) return name(groupCardId(g)) + " is empty";
    }
    for (const auto& [w, levels] : seen) {
      const bool known = isGroupCard(w) ? levels_.contains(groupOfCard(w)) && groupOfCard(w) != kTopLevel
                                        : owned.contains(w);
      if (!known) return "a card for " + name(w) + ", which isn't here";
    }
    return {};
  }

 private:
  // An agent's items (agentCreateGroup, agentMoveItems): named once each (a repeat is dropped),
  // every one a window or group here, and no working-set window among them or inside them.
  AgentGroupResult checkAgentItems(std::vector<WindowId>& items) const {
    std::set<WindowId> seen;
    std::erase_if(items, [&](WindowId item) { return !seen.insert(item).second; });
    if (items.empty()) return refusal(AgentGroupError::kNoSuchWindow);
    for (const WindowId item : items) {
      if (isGroupCard(item) && (groupOfCard(item) == kTopLevel || !levels_.contains(groupOfCard(item))))
        return refusal(AgentGroupError::kNoSuchGroup);
      if (!isGroupCard(item) && !ownsWindow(item)) return refusal(AgentGroupError::kNoSuchWindow);
    }
    // A group's card counts by the windows inside it, at any depth, as agentCloseGroup's do: a
    // group holding the user's working set is theirs to move, not an agent's.
    AgentGroupResult r;
    for (const WindowId item : items) {
      if (!isGroupCard(item)) {
        if (active_.contains(item)) r.windows.push_back(item);
        continue;
      }
      for (const WindowId w : groupWindowsDeep(groupOfCard(item)))
        if (active_.contains(w)) r.windows.push_back(w);
    }
    if (!r.windows.empty()) r.error = AgentGroupError::kInWorkingSet;
    return r;
  }

  // Whose card an agent may place (placeCard): a Map-only window's, or a group's here.
  bool placeable(WindowId id) const {
    if (isGroupCard(id)) return groupOfCard(id) != kTopLevel && levels_.contains(groupOfCard(id));
    return hidden_.contains(id);
  }
  // Whether `id`'s placement holds now: placed, and still placeable (a window presented into the
  // working set keeps its placement for when it is stowed, but the working set lays its card out).
  bool placementHolds(WindowId id) const { return placed_.contains(id) && placeable(id); }

  // The pick gathers for `purpose` from now on: one gathered for the other is dropped.
  void pickFor(PickPurpose purpose) {
    if (pick_purpose_ == purpose) return;
    picked_.clear();
    pick_purpose_ = purpose;
  }

  // One level of the group tree: the top level, or a group.
  struct Level {
    // Its Map, while another level's is viewed; empty while it is viewed (engine_ holds it then).
    std::optional<holodesk::canvas::CanvasEngine> engine;
    LevelId parent = kTopLevel;  // a group's: the level whose Map holds its card
    std::string title;           // a group's; empty shows kUntitledGroupTitle
    std::vector<WindowId> focus_set;
  };

  // Map cards don't stack: canvas-core merges two cards only when their windows share a stack
  // context, so each window gets one of its own. Cards still swap places. Every level's Map gets
  // them, group cards included: an engine with no contexts at all lets any two cards merge.
  void keepCardsUnstacked(double now) {
    holodesk::canvas::StackContexts contexts;
    for (WindowId w : active_) contexts.emplace(w, std::to_string(w));
    for (WindowId w : hidden_) contexts.emplace(w, std::to_string(w));
    for (const auto& [g, lv] : levels_)
      if (g != kTopLevel) contexts.emplace(groupCardId(g), "group " + std::to_string(g));
    for (auto& [level, lv] : levels_)
      if (lv.engine) lv.engine->SetStackContexts(contexts, now);
    engine_.SetStackContexts(std::move(contexts), now);
  }

  // After a change to `level`'s Map: a Map not on screen (another level's, or any while the Map is
  // closed) has no motion to play, so it settles at once.
  void settle(LevelId level, double now) {
    if (level == viewed_ && map_open_) return;
    if (auto* eng = engineFor(level)) eng->Deactivate(now);
  }

  // The work area the viewed engine was given (SetViewport): its Map band less the margins
  // canvas-core keeps above and below it (AllocateCanvasViewport). New levels' Maps get it.
  holodesk::canvas::Bounds hostViewport() const {
    const auto v = engine_.viewport();
    if (engine_.layout().mode != holodesk::canvas::Mode::kMap) return v;
    const double h = v.height / (1 - 2 * holodesk::canvas::kMapCanvasMargin);
    return {v.x, v.y - holodesk::canvas::kMapCanvasMargin * h, v.width, h};
  }

  static bool treeHoldsGroupCard(const holodesk::canvas::Tile& node, const holodesk::canvas::Layout& layout) {
    if (node.leaf()) {
      const auto* card = holodesk::canvas::FindCard(layout, node.card);
      return card && isGroupCard(holodesk::canvas::Top(*card));
    }
    return std::ranges::any_of(node.children, [&](const auto& c) { return treeHoldsGroupCard(c, layout); });
  }

  // ---- The navigator's own steps ----

  // The windows focus mode shows from the tiled level now.
  std::vector<WindowId> tiledWindowsInTiledLevel() const {
    std::vector<WindowId> out;
    for (const WindowId w : active_)
      if (levelOf(w) == tiled_) out.push_back(w);
    return out;
  }

  // The tiled level changes to `level` (a selection there, or a group op that moved every tiled
  // window there): the level left remembers what focus mode showed from it.
  void retile(LevelId level) {
    if (level == tiled_) return;
    if (levels_.contains(tiled_)) setLevelFocusSet(tiled_, tiledWindowsInTiledLevel());
    tiled_ = level;
  }

  // Leaving the Map with a selection in `level`: it is the tiled level, and the path down is done.
  void tiledLevelBecomes(LevelId level) {
    trail_.clear();
    retile(level);
  }

  // After a group op or a window closing. `tiled_before` was tiledWindowsInTiledLevel() before
  // it. Every one of those windows now in one other level: that level is the tiled one (so making
  // a group of all the tiled windows tiles the group; some of them only, and the ones moved are
  // hidden as the Map closes, closeOnTiledLevel). Then any level that went is replaced by the
  // nearest one above it that is still here; the view already was (removeEmptyGroups, dissolve).
  // A closed Map follows the tiled level.
  void followTreeChange(const std::vector<WindowId>& tiled_before, double now) {
    std::optional<LevelId> moved_to;
    bool one_level = !tiled_before.empty();
    for (const WindowId w : tiled_before) {
      const auto l = levelOf(w);
      if (!l) continue;  // closed
      if (moved_to && *moved_to != *l) one_level = false;
      moved_to = l;
    }
    if (one_level && moved_to && *moved_to != tiled_) retile(*moved_to);
    tiled_ = survivingLevel(tiled_);
    keepTrailAbove();
    viewTiledLevelWhileClosed(now);
  }

  // The closed Map always views the tiled level, the one it opens on: every close ends here.
  void viewTiledLevelWhileClosed(double now) {
    if (!map_open_ && viewed_ != tiled_) swapToLevel(tiled_, now);
  }

  // The trail holds levels that are here, each inside the level after it and the last inside the
  // one viewed. A group op that moved a group on it elsewhere breaks the path there: the levels
  // below the break go from it.
  void keepTrailAbove() {
    std::erase_if(trail_, [&](LevelId l) { return !levels_.contains(l); });
    LevelId above = viewed_;
    for (std::size_t i = trail_.size(); i-- > 0;) {
      if (trail_[i] == above || !isAncestorOrSelf(above, trail_[i])) {
        trail_.erase(trail_.begin(), trail_.begin() + static_cast<std::ptrdiff_t>(i) + 1);
        return;
      }
      above = trail_[i];
    }
  }

  // The Map stays open, now on `level`.
  NavResult viewLevel(LevelId level, double now) {
    NavResult r;
    const LevelId before = viewed_;
    if (!swapToLevel(level, now)) return r;
    r.level_changed = viewed_ != before;
    if (r.level_changed) r.action = NavAction::kSwitchedLevel;
    return r;
  }

  // Close the Map, viewing the tiled level (escape).
  NavResult closeOnTiledLevel(double now) {
    NavResult r;
    std::vector<WindowId> strays;
    for (const WindowId w : active_)
      if (levelOf(w) != tiled_) strays.push_back(w);
    if (strays.size() == active_.size()) {
      // Nothing tiled from the tiled level.
      const auto near = last_closed_level == tiled_ && last_closed_centre ? last_closed_centre : levelViewCentre(tiled_);
      std::optional<WindowId> pick = nearestWindowIn(tiled_, near, /*descend=*/true);
      for (LevelId l = tiled_; !pick && l != kTopLevel && levels_.contains(l);) {
        l = levels_.at(l).parent;
        pick = nearestWindowIn(l, levelViewCentre(l), /*descend=*/true);
      }
      if (!pick) return r;
      r.diff = selectOnly(*pick, now);
      if (r.diff.selection_committed) r.action = NavAction::kCommitted;
      return r;
    }
    engine_.Cancel(now);
    engine_.Deactivate(now);
    setMapOpen(false);
    for (const WindowId w : strays) {
      active_.erase(w);
      hidden_.insert(w);
    }
    r.diff.to_hide = std::move(strays);
    r.action = NavAction::kCloseMap;
    return r;
  }

  // Leave the Map with `windows` (in the level viewed) as through a SUPER pick; if they can't share
  // the screen, the first of them alone.
  NavResult commitWindows(const std::vector<WindowId>& windows, double now) {
    NavResult r;
    pick_purpose_ = PickPurpose::kFocusMode;
    picked_ = windows;
    if (!commitPick(now)) {
      picked_ = {windows.front()};
      if (!commitPick(now)) return r;
    }
    r.diff = consumeMapSelectionIfReady(now);
    if (r.diff.selection_committed) r.action = NavAction::kCommitted;
    return r;
  }

  // The middle of what `level`'s Map shows, in its world coordinates (at the screen's zoom now).
  std::optional<holodesk::canvas::Point> levelViewCentre(LevelId level) const {
    const auto* eng = engineFor(level);
    const double zoom = holodesk::canvas::MapScale(engine_.viewport());
    if (!eng || !(zoom > 0)) return std::nullopt;
    return holodesk::canvas::Point{eng->layout().camera_x + engine_.viewport().width / 2 / zoom,
                                   holodesk::canvas::kBandHeight / 2};
  }

  // `level`'s window whose card is nearest `near` (any, without it). With none there and
  // `descend`, a window inside its group cards, the nearest group first, at any depth.
  std::optional<WindowId> nearestWindowIn(LevelId level, std::optional<holodesk::canvas::Point> near,
                                          bool descend) const {
    const auto* eng = engineFor(level);
    if (!eng) return std::nullopt;
    std::vector<std::pair<double, WindowId>> windows, groups;
    for (const auto& card : eng->layout().cards) {
      const WindowId top = holodesk::canvas::Top(card);
      if (!top) continue;
      double d = 0;
      if (near) {
        const double dx = card.bounds.x + card.bounds.width / 2 - near->x;
        const double dy = card.bounds.y + card.bounds.height / 2 - near->y;
        d = dx * dx + dy * dy;
      }
      if (isGroupCard(top)) groups.emplace_back(d, top);
      else if (ownsWindow(top)) windows.emplace_back(d, top);
    }
    if (!windows.empty()) return std::ranges::min(windows).second;
    if (!descend) return std::nullopt;
    std::ranges::sort(groups);
    for (const auto& [d, card] : groups) {
      const LevelId inner = groupOfCard(card);
      if (const auto w = nearestWindowIn(inner, levelViewCentre(inner), true)) return w;
    }
    return std::nullopt;
  }

  // The group ops themselves (createGroup, moveToLevel, dissolveGroup), before the navigator
  // follows what they did.
  GroupId createGroupHere(LevelId level, const std::vector<WindowId>& items, double now) {
    using holodesk::canvas::Bounds;
    auto* eng = engineFor(level);
    if (!eng || items.empty()) return 0;
    const std::set<WindowId> unique(items.begin(), items.end());
    if (unique.size() != items.size()) return 0;
    for (const WindowId item : items)
      if (levelOf(item) != level) return 0;
    if (level == viewed_ && eng->gesture().kind != holodesk::canvas::GestureKind::kIdle) eng->Cancel(now);

    // The members' cards, in the order the Map has them, and the box around them; the footprints
    // of the cards staying.
    std::vector<holodesk::canvas::Card> members;
    std::vector<Bounds> others;
    double x0 = 0, x1 = 0, y0 = 0, y1 = 0;
    for (const auto& c : eng->layout().cards) {
      if (!unique.contains(holodesk::canvas::Top(c))) {
        others.push_back(holodesk::canvas::MapCollisionFootprint(c));
        continue;
      }
      const bool first = members.empty();
      x0 = first ? c.bounds.x : std::min(x0, c.bounds.x);
      x1 = first ? c.bounds.right() : std::max(x1, c.bounds.right());
      y0 = first ? c.bounds.y : std::min(y0, c.bounds.y);
      y1 = first ? c.bounds.bottom() : std::max(y1, c.bounds.bottom());
      members.push_back(c);
    }
    holodesk::canvas::Layout inner;
    for (const auto& c : members)
      inner.cards.push_back({inner.next_id++, {c.bounds.x - x0, c.bounds.y, c.bounds.width, c.bounds.height}, c.windows});
    const auto view = engine_.viewport();  // the screen's now, not a waiting level's last
    const double zoom = holodesk::canvas::MapScale(view);
    if (zoom > 0) inner.camera_x = (x1 - x0) / 2 - view.width / 2 / zoom;
    inner.active = inner.cards.front().id;

    const GroupId g = next_group_++;
    Level lv;
    lv.parent = level;
    lv.engine.emplace(std::move(inner), omarchyMapPolicy());
    lv.engine->SetViewport(hostViewport(), now);
    lv.engine->Deactivate(now);
    levels_.emplace(g, std::move(lv));

    // The group's card where they were, clear of the cards staying, in the same change that takes
    // theirs out: if the Map refuses it, nothing has moved.
    const double gap = eng->policy().map_gap;
    const Bounds size{0, 0, kGroupCardWidth, kGroupCardHeight};
    const double fh = holodesk::canvas::MapCollisionFootprint({0, size, {groupCardId(g)}}).height;
    const double cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
    const auto spot = nearestFreeSpot(others, cx - kGroupCardWidth / 2, cy - kGroupCardHeight / 2,
                                      kGroupCardWidth, kGroupCardHeight, fh, gap);
    if (!attachCards(level, {{groupCardId(g), spot.value_or(Bounds{x1 + gap, y0, kGroupCardWidth, kGroupCardHeight})}},
                     /*push_aside=*/false, now, items)) {
      levels_.erase(g);
      return 0;
    }
    for (const WindowId item : items) moveIndex(item, g);
    settle(level, now);
    keepCardsUnstacked(now);
    ++levels_generation_;
    return g;
  }

  bool moveToLevelHere(WindowId item, LevelId level, double now) {
    const auto* eng = engineFor(level);
    if (!eng) return false;
    std::optional<holodesk::canvas::Bounds> anchor;
    for (const bool working_only : {true, false}) {
      for (const auto& c : eng->layout().cards) {
        if (working_only && !active_.contains(holodesk::canvas::Top(c))) continue;
        if (!anchor || c.bounds.right() > anchor->right()) anchor = c.bounds;
      }
      if (anchor) break;
    }
    return moveItem(item, level, anchor, now);
  }

  bool dissolveGroupHere(GroupId group, double now) {
    if (group == kTopLevel || !levels_.contains(group)) return false;
    const LevelId parent = levels_.at(group).parent;
    const auto card = itemBounds(groupCardId(group));
    const auto inner = engineFor(group)->layout();
    std::vector<std::pair<WindowId, holodesk::canvas::Bounds>> members;
    double left = 0;
    bool first = true;
    for (const auto& c : inner.cards) {
      left = first ? c.bounds.x : std::min(left, c.bounds.x);
      first = false;
    }
    for (const auto& c : inner.cards) {
      auto b = c.bounds;
      b.x += (card ? card->x : 0) - left;
      for (const WindowId item : c.windows) members.emplace_back(item, b);
    }
    // The members in and the group's card out in one change: if the Map refuses it, nothing moved.
    if (!attachCards(parent, members, /*push_aside=*/true, now, {groupCardId(group)})) return false;
    if (viewed_ == group) swapToLevel(parent, now);
    for (const auto& [item, b] : members) moveIndex(item, parent);
    dropLevel(group);
    settle(parent, now);
    keepCardsUnstacked(now);
    ++levels_generation_;
    return true;
  }

  // `item`'s card is now in `level`'s Map. Where an agent placed it, and the pick it was in, were
  // in the level it left.
  void moveIndex(WindowId item, LevelId level) {
    if (isGroupCard(item))
      levels_.at(groupOfCard(item)).parent = level;
    else
      window_level_[item] = level;
    placed_.erase(item);
    std::erase(picked_, item);
  }

  // groupWindowsDeep's walk; `depth` bounds it by the number of levels, as isAncestorOrSelf's.
  void collectWindowsDeep(GroupId group, std::vector<WindowId>& out, std::size_t depth) const {
    if (depth == 0) return;
    for (WindowId item : levelItems(group)) {
      if (isGroupCard(item)) collectWindowsDeep(groupOfCard(item), out, depth - 1);
      else out.push_back(item);
    }
  }

  // A group's level is gone (emptied or dissolved); survivingLevel finds the way up from it. Its card
  // leaves any pick it was in.
  void dropLevel(GroupId group) {
    std::erase(picked_, groupCardId(group));
    auto& lv = levels_.at(group);
    if (lv.engine)
      for (auto& eff : lv.engine->TakeEffects()) pending_effects_.push_back(std::move(eff));
    removed_parent_[group] = lv.parent;
    placed_.erase(groupCardId(group));
    levels_.erase(group);
  }

  // Put cards for `cards` (item, bounds) into `level`'s Map, taking `remove`'s cards out of it in the
  // same change. Pushing aside, the others make room for the new cards as a run
  // (pushAsideForCards); otherwise they are expected at free spots. False, and the Map unchanged,
  // when canvas-core refuses the result (more cards than a Map may hold, say).
  bool attachCards(LevelId level, const std::vector<std::pair<WindowId, holodesk::canvas::Bounds>>& cards,
                   bool push_aside, double now, const std::vector<WindowId>& remove = {}) {
    auto* eng = engineFor(level);
    if (!eng || cards.empty()) return false;
    auto draft = eng->layout();
    for (const WindowId item : remove) holodesk::canvas::PruneLayoutWindow(draft, item);
    std::set<holodesk::canvas::Id> added;
    for (const auto& [item, b] : cards) {
      const holodesk::canvas::Id id = draft.next_id++;
      draft.cards.push_back({id, holodesk::canvas::ClampMap(b), {item}});
      added.insert(id);
    }
    // A Map its last card left has no active card, which a Map with cards must have.
    if (!holodesk::canvas::FindCard(draft, draft.active)) draft.active = *added.begin();
    const double gap = eng->policy().map_gap;
    if (push_aside)
      pushAsideForCards(draft, added, *added.begin(), gap);
    else if (holodesk::canvas::MapCardsCrowded(draft.cards, gap))
      draft.cards = holodesk::canvas::RepairMapGroups(draft, *added.begin(), gap);
    if (!eng->ObserveMembership(draft, now)) return false;
    // What left the Map leaves its native geometry and history too, as for a window that closed.
    for (const WindowId item : remove) eng->ClosedWindow(item, /*approved=*/true, now);
    // Membership takes in the new cards; every card then goes where the draft has it.
    std::map<WindowId, holodesk::canvas::Bounds> wanted;
    for (const auto& c : draft.cards) wanted[holodesk::canvas::Top(c)] = c.bounds;
    auto exact = eng->layout();
    for (auto& c : exact.cards)
      if (const auto it = wanted.find(holodesk::canvas::Top(c)); it != wanted.end()) c.bounds = it->second;
    if (!(exact == eng->layout()))
      eng->ObserveLayout(std::move(exact), now, holodesk::canvas::MotionReason::kTile);
    return true;
  }

  // `item` from its level to `target`'s Map, at the free spot nearest the right of `anchor` (the
  // left of the Map without one), at its own size. Its card goes into `target`'s Map first and
  // leaves its own only once that took: a refused move changes nothing.
  bool moveItem(WindowId item, LevelId target, std::optional<holodesk::canvas::Bounds> anchor, double now) {
    const auto from = levelOf(item);
    if (!from || *from == target || !levels_.contains(target)) return false;
    if (isGroupCard(item) && isAncestorOrSelf(groupOfCard(item), target)) return false;
    auto* src = engineFor(*from);
    const auto* card = src ? holodesk::canvas::WindowCard(src->layout(), item) : nullptr;
    if (!card) return false;
    const auto b = card->bounds;
    const double fh = holodesk::canvas::MapCollisionFootprint(*card).height;
    auto* dst = engineFor(target);
    const double gap = dst->policy().map_gap;
    std::vector<holodesk::canvas::Bounds> others;
    for (const auto& c : dst->layout().cards) others.push_back(holodesk::canvas::MapCollisionFootprint(c));
    const double x = anchor ? anchor->right() + gap : 0, y = anchor ? anchor->y : b.y;
    const auto spot = nearestFreeSpot(others, x, y, b.width, b.height, fh, gap);
    if (!attachCards(target, {{item, spot.value_or(holodesk::canvas::Bounds{x, y, b.width, b.height})}},
                     /*push_aside=*/false, now))
      return false;
    settle(target, now);
    src->ClosedWindow(item, /*approved=*/true, now);
    settle(*from, now);
    moveIndex(item, target);
    removeEmptyGroups(*from, now);
    keepCardsUnstacked(now);
    ++levels_generation_;
    return true;
  }

  // Groups left with nothing in them go, from `level` up: each one's card leaves its parent's
  // Map. One being viewed hands the view to its parent first.
  void removeEmptyGroups(LevelId level, double now) {
    while (level != kTopLevel && levels_.contains(level) && levelItems(level).empty()) {
      const LevelId parent = levels_.at(level).parent;
      if (viewed_ == level) swapToLevel(parent, now);
      if (auto* eng = engineFor(parent)) {
        eng->ClosedWindow(groupCardId(level), /*approved=*/true, now);
        settle(parent, now);
      }
      dropLevel(level);
      ++levels_generation_;
      level = parent;
    }
  }

  static std::string arrangementSignature(const WorkingArrangement& a) {
    if (a.leaf()) return std::to_string(a.window);
    return std::string(a.across ? "(" : "[") + arrangementSignature(a.children[0]) + " " +
           arrangementSignature(a.children[1]) + (a.across ? ")" : "]");
  }

  holodesk::canvas::CanvasEngine engine_;
  std::string arranged_signature_;
  std::set<WindowId> arranged_windows_;
  std::set<WindowId> active_;
  std::set<WindowId> hidden_;
  // Cards an agent placed, and where (placeCard).
  struct Placement {
    holodesk::canvas::Point want;    // the top-left the agent asked for
    holodesk::canvas::Bounds bounds;  // where the card went
  };
  std::map<WindowId, Placement> placed_;
  std::vector<WindowId> picked_;
  PickPurpose pick_purpose_ = PickPurpose::kFocusMode;
  // The group under the card being dragged, as the pointer last moved (dropTarget).
  GroupId drop_target_ = 0;
  GroupId hovered_title_ = 0;  // trackTitleHover
  PublishedSizes published_;
  bool map_open_ = false;
  // The group tree. levels_ always holds kTopLevel; viewed_ is the level whose Map is in engine_.
  std::map<LevelId, Level> levels_;
  LevelId viewed_ = kTopLevel;
  // The navigator: the level focus mode shows, and the levels climbed out of (the latest last).
  LevelId tiled_ = kTopLevel;
  std::vector<LevelId> trail_;
  GroupId next_group_ = 1;
  std::map<WindowId, LevelId> window_level_;   // every owned window's level
  std::map<GroupId, LevelId> removed_parent_;  // a removed group's parent then (survivingLevel)
  std::uint64_t levels_generation_ = 0;
  // Effects a level's engine raised before it was left or removed, and the closes a group's X
  // asked for (takeCloseEffects).
  std::vector<holodesk::canvas::Effect> pending_effects_;
};

// What the plugin publishes to the Map viewed as its cards' native geometry (CanvasEngine::
// PublishNativeGeometry), from `sizes`, its windows' sizes in logical pixels, at `scale` world units
// per logical pixel. Only the cards in that Map: a window whose card is in another level's Map gets
// its size there once that level is viewed again (a level switch moves levelsGeneration). Each
// window's card is its window's size, with a minimum and maximum of that size itself, which leaves
// canvas-core no resize to ask the app for and no corners to resize the card by. A group's card is
// held the same way at the fixed group-card size, kGroupCardWidth x kGroupCardHeight world units
// whatever the scale, so it can't be resized either and reads as one window's card.
inline std::map<holodesk::canvas::Id, holodesk::canvas::NativeWindowConstraint> nativeCardConstraints(
    const WorkspaceCanvasState& st, const std::map<WindowId, std::pair<double, double>>& sizes, double scale) {
  std::map<holodesk::canvas::Id, holodesk::canvas::NativeWindowConstraint> out;
  if (!(scale > 0)) return out;
  const auto fixed = [&](double w, double h) {
    holodesk::canvas::NativeWindowConstraint c;
    c.geometry.available = true;
    c.geometry.extent = {w, h};
    c.geometry.minimum = c.geometry.maximum = c.geometry.extent;
    c.logical_to_world = scale;
    return c;
  };
  const LevelId viewed = st.viewedLevel();
  for (const auto& [wid, wh] : sizes)
    if (!isGroupCard(wid) && st.levelOf(wid) == viewed) out.emplace(wid, fixed(wh.first, wh.second));
  for (const GroupId g : st.groupsAt(viewed))
    out.emplace(groupCardId(g), fixed(kGroupCardWidth / scale, kGroupCardHeight / scale));
  return out;
}

inline WorkspaceCanvasState::Publication WorkspaceCanvasState::publishNativeSizes(
    std::map<WindowId, std::pair<double, double>> sizes, double scale) {
  auto& pub = published_;
  if (pub.configuration != 0 && pub.levels_generation == levels_generation_) {
    if (pub.sizes == sizes) return Publication::kUnchanged;
    // A window leaving an open Map (closed, moved away, floated) resizes no other window: the
    // tiling is frozen while the Map is open, and removeWindow already took its card away.
    // Publishing again would lay the working set out again, which scrolls the Map back to it when
    // the user had scrolled part of it off screen: the other cards, their scale and the scroll stay
    // as they are. Only while no card moved between levels (levelsGeneration): a level switch, a
    // group op, or a group emptied by the close republishes.
    if (map_open_ && onlyWindowsLeft(pub.sizes, sizes)) {
      pub.sizes = std::move(sizes);
      return Publication::kWindowsLeft;
    }
  }
  // Whether a window's size is new: one sized for the first time, or not the size it was last
  // published at in whichever level's Map. A level switch or a group op alone republishes the same
  // sizes, which moves no card and must not snap hand-dragged working-set cards back. A new card
  // scale resizes every card as a new window size would (a window that joins or leaves the level
  // viewed can change it).
  const bool sizes_changed = scale != pub.scale || std::ranges::any_of(sizes, [&](const auto& entry) {
                               const auto it = pub.window_sizes.find(entry.first);
                               return it == pub.window_sizes.end() || it->second != entry.second;
                             });
  auto observations = nativeCardConstraints(*this, sizes, scale);
  std::erase_if(observations, [&](const auto& o) { return !engine_.TrackNativeWindow(o.first); });
  // A refusal leaves every window tracked above without a size: canvas-core then draws no card for
  // it, though the card is still there to click.
  if (!engine_.PublishNativeGeometry({1, pub.configuration + 1}, std::move(observations), 1.0)) {
    ++pub.refusals;
    return Publication::kRefused;
  }
  pub.refusals = 0;
  ++pub.configuration;
  pub.sizes = std::move(sizes);
  pub.scale = scale;
  pub.levels_generation = levels_generation_;
  std::erase_if(pub.window_sizes, [&](const auto& entry) { return !ownsWindow(entry.first); });
  for (const auto& [wid, wh] : pub.sizes) pub.window_sizes[wid] = wh;
  return sizes_changed ? Publication::kPublished : Publication::kRepublished;
}

// What is kept per workspace outside its WorkspaceCanvasState (the group cards' title widths, the
// breadcrumb drawn, the blends into a group's card) follows it when Omarchy renumbers it, as
// WorkspaceCanvasManager::renameWorkspace moves the state: `old_id`'s entries go to `new_id`, and
// whatever `new_id` held goes, as the state it belonged to did. Keyed by the workspace, or by a
// pair whose first is the workspace.
template <typename V>
void renumberWorkspaceKeys(std::map<WorkspaceId, V>& m, WorkspaceId old_id, WorkspaceId new_id) {
  if (old_id == new_id) return;
  m.erase(new_id);
  auto node = m.extract(old_id);
  if (!node) return;
  node.key() = new_id;
  m.insert(std::move(node));
}
template <typename T, typename V>
void renumberWorkspaceKeys(std::map<std::pair<WorkspaceId, T>, V>& m, WorkspaceId old_id, WorkspaceId new_id) {
  if (old_id == new_id) return;
  std::erase_if(m, [&](const auto& e) { return e.first.first == new_id; });
  std::vector<typename std::map<std::pair<WorkspaceId, T>, V>::node_type> moved;
  for (auto it = m.begin(); it != m.end();) {
    if (it->first.first == old_id) moved.push_back(m.extract(it++));
    else ++it;
  }
  for (auto& node : moved) {
    node.key().first = new_id;
    m.insert(std::move(node));
  }
}

class WorkspaceCanvasManager {
 public:
  WorkspaceCanvasState& ensureState(WorkspaceId id,
                                    holodesk::canvas::Bounds viewport = {0, 0, 1920, 1080}) {
    auto [it, inserted] = states_.try_emplace(id, viewport);
    return it->second;
  }

  WorkspaceCanvasState* findState(WorkspaceId id) noexcept {
    const auto it = states_.find(id);
    return it == states_.end() ? nullptr : &it->second;
  }

  const WorkspaceCanvasState* findState(WorkspaceId id) const noexcept {
    const auto it = states_.find(id);
    return it == states_.end() ? nullptr : &it->second;
  }

  std::vector<WindowId> eraseWorkspace(WorkspaceId id) {
    const auto it = states_.find(id);
    if (it == states_.end()) return {};
    auto shown = it->second.showAll();
    states_.erase(it);
    return shown;
  }

  // Re-key state when monitor-workspaces.lua renumbers a workspace (CHLWorkspace::changeID).
  bool renameWorkspace(WorkspaceId old_id, WorkspaceId new_id) {
    if (old_id == 0 || new_id == 0 || old_id == new_id) return false;
    const auto sit = states_.find(old_id);
    if (sit == states_.end()) return false;
    auto node = states_.extract(sit);
    node.key() = new_id;
    states_.erase(new_id);
    states_.insert(std::move(node));
    return true;
  }

  std::optional<WorkspaceId> workspaceOwningWindow(WindowId win_id) const noexcept {
    for (const auto& [ws_id, state] : states_) {
      if (state.ownsWindow(win_id)) return ws_id;
    }
    return std::nullopt;
  }

  std::map<WorkspaceId, WorkspaceCanvasState>& states() noexcept { return states_; }
  const std::map<WorkspaceId, WorkspaceCanvasState>& states() const noexcept { return states_; }

 private:
  std::map<WorkspaceId, WorkspaceCanvasState> states_;
};

}  // namespace omarchy::canvas
