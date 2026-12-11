// SPDX-License-Identifier: MIT
// Portable per-workspace CanvasEngine and working-set state: which windows dwindle tiles
// and which the canvas layout hides.
#pragma once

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
  // window drop out; a split left with one child collapses into it.
  static std::optional<WorkingArrangement> fromTile(const holodesk::canvas::Tile& node,
                                                    const holodesk::canvas::Layout& layout) {
    if (node.leaf()) {
      const auto* card = holodesk::canvas::FindCard(layout, node.card);
      const WindowId top = card ? holodesk::canvas::Top(*card) : 0;
      if (!top) return std::nullopt;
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
};

class WorkspaceCanvasState {
 public:
  explicit WorkspaceCanvasState(holodesk::canvas::Bounds viewport = {0, 0, 1920, 1080})
      : engine_(holodesk::canvas::Layout{}, omarchyMapPolicy()) {
    setMapTitleReserve(viewport, engine_.policy());
    engine_.SetViewport(viewport, 0.0);
  }

  holodesk::canvas::CanvasEngine& engine() noexcept { return engine_; }
  const holodesk::canvas::CanvasEngine& engine() const noexcept { return engine_; }

  bool mapOpen() const noexcept { return map_open_; }
  void setMapOpen(bool open) noexcept {
    map_open_ = open;
    if (!open) picked_.clear();
  }

  // Shift-click picks in the Map: windows gathered one at a time, wherever their cards are, that
  // go to Working mode together when Shift is let go. In the order they were picked.
  const std::vector<WindowId>& pickedWindows() const noexcept { return picked_; }
  bool picking() const noexcept { return !picked_.empty(); }
  bool isPicked(WindowId id) const noexcept {
    return std::find(picked_.begin(), picked_.end(), id) != picked_.end();
  }
  void clearPick() noexcept { picked_.clear(); }

  // Add `id` to the pick, or take it back out if it is already there. Returns whether it is
  // picked now.
  bool togglePick(WindowId id) {
    if (!map_open_ || !ownsWindow(id)) return false;
    if (const auto it = std::find(picked_.begin(), picked_.end(), id); it != picked_.end()) {
      picked_.erase(it);
      return false;
    }
    picked_.push_back(id);
    return true;
  }

  // A Shift-held marquee adds the windows it touches to the pick instead of leaving the Map with
  // them. Returns whether the engine was drawing one.
  bool pickMarquee(double now) {
    const auto& g = engine_.gesture();
    if (!map_open_ || g.kind != holodesk::canvas::GestureKind::kSelection) return false;
    const auto cards = g.selection;
    engine_.Cancel(now);
    for (const auto card_id : cards) {
      const auto* card = holodesk::canvas::FindCard(engine_.layout(), card_id);
      const WindowId top = card ? holodesk::canvas::Top(*card) : 0;
      if (top && ownsWindow(top) && !isPicked(top)) picked_.push_back(top);
    }
    return true;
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
    return win && engine_.PerformForWindow(win, holodesk::canvas::Action::kClose, now);
  }

  // Turn the pick into the Map's selection, as if it had been marqueed: one window focuses it,
  // several tile together, laid out the way their cards sit relative to each other. The next
  // consumeMapSelectionIfReady() then leaves the Map with them. The pick is used up either way;
  // false when nothing usable was picked or the windows can't share the screen.
  bool commitPick(double now) {
    auto picked = std::exchange(picked_, {});
    std::erase_if(picked, [&](WindowId w) { return !ownsWindow(w); });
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

  // The window sizes last given to this workspace's engine as its native geometry, and the scale
  // its cards are at. Each publication is the engine's next configuration, and the engine refuses
  // one that isn't newer than the last it took: the count is kept here, with the engine it
  // numbers, so it moves with the engine when a workspace is renumbered and starts again with a
  // new one.
  struct PublishedSizes {
    std::uint32_t configuration = 0;
    std::map<WindowId, std::pair<double, double>> sizes;
    double scale = 0;  // world units per logical pixel; 0 until the first publication
    std::uint32_t refusals = 0;  // publications the engine refused since the last it took
  };
  const PublishedSizes& publishedSizes() const noexcept { return published_; }

  enum class Publication { kUnchanged, kWindowsLeft, kPublished, kRefused };

  // Give the engine every window's size (logical pixels) as a card at `scale`. The window's size
  // is the card's, and the Map never asks the app for another: a minimum and maximum of the size
  // itself leave canvas-core no resize to request (one the plugin never sends would hold the card
  // at the size it asked for), and no corners to resize the card by. kPublished when the engine
  // took it (its cards now have these sizes); kUnchanged and kWindowsLeft when there was nothing
  // to give it.
  Publication publishNativeSizes(std::map<WindowId, std::pair<double, double>> sizes, double scale) {
    if (published_.configuration != 0 && published_.sizes == sizes) return Publication::kUnchanged;
    // A window leaving an open Map (closed, moved away, floated) resizes no other window: the
    // tiling is frozen while the Map is open, and removeWindow already took its card away.
    // Publishing again would lay the working set out again, which scrolls the Map back to it when
    // the user had scrolled part of it off screen: the other cards and the scroll stay as they are.
    if (map_open_ && published_.configuration != 0 && onlyWindowsLeft(published_.sizes, sizes)) {
      published_.sizes = std::move(sizes);
      return Publication::kWindowsLeft;
    }
    std::map<holodesk::canvas::Id, holodesk::canvas::NativeWindowConstraint> observations;
    for (const auto& [wid, wh] : sizes) {
      if (!engine_.TrackNativeWindow(wid)) continue;
      holodesk::canvas::NativeWindowConstraint c;
      c.geometry.available = true;
      c.geometry.extent = {wh.first, wh.second};
      c.geometry.minimum = c.geometry.maximum = c.geometry.extent;
      c.logical_to_world = scale;
      observations.emplace(wid, c);
    }
    // A refusal leaves every window tracked above without a size: canvas-core then draws no card
    // for it, though the card is still there to click.
    if (!engine_.PublishNativeGeometry({1, published_.configuration + 1}, std::move(observations), 1.0)) {
      ++published_.refusals;
      return Publication::kRefused;
    }
    published_.refusals = 0;
    ++published_.configuration;
    published_.sizes = std::move(sizes);
    published_.scale = scale;
    return Publication::kPublished;
  }

  // A window joins this workspace's Map: in the working set (`tiled`), or Map-only. A Map-only
  // window's card goes beside the working set where the Map opens (mapOnlyCardBounds), at
  // `card_size` (world units) when it is known; any other new card where canvas-core puts a new
  // window.
  bool admitWindow(WindowId id, bool tiled, double now,
                   std::optional<std::pair<double, double>> card_size = std::nullopt) {
    if (!id) return false;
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
    auto draft = engine_.layout();
    auto bounds = holodesk::canvas::NewWindowBounds(draft, engine_.viewport(), engine_.policy());
    if (!tiled) {
      std::vector<holodesk::canvas::Bounds> working;
      std::set<holodesk::canvas::Id> seen;
      for (WindowId wid : active_) {
        const auto* card = holodesk::canvas::WindowCard(draft, wid);
        if (card && seen.insert(card->id).second) working.push_back(card->bounds);
      }
      const auto view = engine_.viewport();
      const double zoom = holodesk::canvas::MapScale(view);
      if (!working.empty() && zoom > 0) {
        const double w = card_size && card_size->first > 0 ? card_size->first : holodesk::canvas::kNewWindowWidth;
        const double h = card_size && card_size->second > 0 ? card_size->second : holodesk::canvas::kNewWindowHeight;
        bounds = mapOnlyCardBounds(draft, working, view.width / zoom, w, h, engine_.policy().map_gap);
      }
    }
    if (!holodesk::canvas::AdmitLayoutWindow(draft, id, 0, /*background=*/true, bounds, engine_.policy(),
                                             holodesk::canvas::AdmissionPlacement::kSeparateCard)) {
      return false;
    }
    if (!engine_.ObserveMembership(draft, now)) return false;
    if (!map_open_) engine_.Deactivate(now);
    if (tiled)
      active_.insert(id);
    else
      hidden_.insert(id);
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
    // Push aside like inserting into a row: cards overlapping the group's rows that start at
    // or after its left edge move right past it; ones that start before it move left.
    std::set<holodesk::canvas::Id> group;
    double gx0 = 0, gx1 = 0, gy0 = 0, gy1 = 0;
    first = true;
    for (const auto& c : draft.cards) {
      bool member = false;
      for (const auto& t : tiles) member |= holodesk::canvas::Top(c) == t.first;
      if (!member) continue;
      group.insert(c.id);
      gx0 = first ? c.bounds.x : std::min(gx0, c.bounds.x);
      gx1 = first ? c.bounds.right() : std::max(gx1, c.bounds.right());
      gy0 = first ? c.bounds.y : std::min(gy0, c.bounds.y);
      gy1 = first ? c.bounds.bottom() : std::max(gy1, c.bounds.bottom());
      first = false;
    }
    const double gap = engine_.policy().map_gap;
    double push_right = 0, push_left = 0;
    for (const auto& c : draft.cards) {
      if (group.contains(c.id)) continue;
      if (c.bounds.bottom() <= gy0 || c.bounds.y >= gy1) continue;  // other rows
      if (c.bounds.right() <= gx0 - gap || c.bounds.x >= gx1 + gap) continue;  // already clear
      if (c.bounds.x >= gx0) push_right = std::max(push_right, gx1 + gap - c.bounds.x);
      else push_left = std::max(push_left, c.bounds.right() + gap - gx0);
    }
    for (auto& c : draft.cards) {
      if (group.contains(c.id) || c.bounds.bottom() <= gy0 || c.bounds.y >= gy1) continue;
      if (c.bounds.x >= gx0) c.bounds.x += push_right;
      else c.bounds.x -= push_left;
    }
    // canvas-core's repair is the safety net for anything still closer than the Map gap (a card
    // keeps its own width, which can be wider than its tile): row by row first, which keeps the
    // tiles' order, else the general repair, which always clears every pair.
    if (holodesk::canvas::MapCardsCrowded(draft.cards, gap)) {
      if (auto repaired = holodesk::canvas::RepairMapGroupsOnAxis(draft, holodesk::canvas::Axis::kAcross, gap))
        draft.cards = std::move(*repaired);
      if (holodesk::canvas::MapCardsCrowded(draft.cards, gap))
        draft.cards = holodesk::canvas::RepairMapGroups(draft, anchor_card_id, gap);
    }
    // Keep the working set in view: if it isn't all on screen where the camera is, centre it.
    // (canvas-core's Map projection: screen x = view.x + (world x - camera_x) * MapScale(view).)
    {
      const auto view = engine_.viewport();
      const double zoom = holodesk::canvas::MapScale(view);
      double lo = 0, hi = 0;
      bool any = false;
      for (const auto& c : draft.cards) {
        if (!group.contains(c.id)) continue;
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
  // working set, the cards in the middle of the screen). Cards an agent placed (placeCard) stay
  // where it put them, with the ground either side of them, so its clusters stay apart. The Map
  // scrolls so the middle of the
  // screen is at the average of the working set's centres, wherever it was before. A new window's
  // width is about 0.44 band heights; a 16:10 laptop shows about 1.8 of Map and a 9:16 portrait
  // screen 0.62, so wherever the Map is scrolled between its first and last card, a card is on
  // screen.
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
      if (placed_.contains(holodesk::canvas::Top(c)) && hidden_.contains(holodesk::canvas::Top(c)))
        pinned.push_back(c.id);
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

  // An agent puts Map-only window `id`'s card with its top-left at world `x`, `y` (`tapestry-agent
  // place`): there, or at the free spot nearest it, never over another card or closer than the
  // Map gap to one, and within the band. The card is placed from then on: the Map's tidying on
  // opening leaves it and the ground beside it (openOnWorkingSet), until the user drags it
  // (userMovedCard). Its bounds where it went; none for a window that isn't Map-only here.
  std::optional<holodesk::canvas::Bounds> placeCard(WindowId id, double x, double y, double now) {
    using holodesk::canvas::Bounds;
    if (!hidden_.contains(id) || !std::isfinite(x) || !std::isfinite(y)) return std::nullopt;
    auto draft = engine_.layout();
    holodesk::canvas::Card* card = nullptr;
    for (auto& c : draft.cards) {
      if (holodesk::canvas::Top(c) == id) card = &c;
    }
    if (!card) return std::nullopt;
    const double gap = engine_.policy().map_gap;
    const double w = card->bounds.width, h = card->bounds.height;
    // Its collision footprint is taller than its bounds by any stack reserve.
    const double fh = holodesk::canvas::MapCollisionFootprint(*card).height;
    const double max_y = std::max(0.0, holodesk::canvas::kBandHeight - fh);
    std::vector<Bounds> others;
    for (const auto& c : draft.cards) {
      if (c.id != card->id) others.push_back(holodesk::canvas::MapCollisionFootprint(c));
    }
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
    if (!best) return std::nullopt;
    card->bounds = *best;
    if (!(draft == engine_.layout()) &&
        !engine_.ObserveLayout(std::move(draft), now, holodesk::canvas::MotionReason::kTile))
      return std::nullopt;
    if (!map_open_) engine_.Deactivate(now);
    const auto* placed = holodesk::canvas::WindowCard(engine_.layout(), id);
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
  // cards. Each placed Map-only card goes back to where the agent asked for it, or the free spot
  // nearest that (placeCard), left to right. True when any moved.
  bool reapplyPlacements(double now) {
    std::vector<std::pair<WindowId, holodesk::canvas::Point>> wanted;
    for (const auto& [id, p] : placed_) {
      if (hidden_.contains(id)) wanted.emplace_back(id, p.want);
    }
    std::ranges::sort(wanted, {}, [](const auto& e) { return e.second.x; });
    bool moved = false;
    for (const auto& [id, want] : wanted) {
      const auto* card = holodesk::canvas::WindowCard(engine_.layout(), id);
      if (!card || (card->bounds.x == want.x && card->bounds.y == want.y)) continue;
      const auto before = card->bounds;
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
    auto draft = engine_.layout();
    const auto* own = holodesk::canvas::WindowCard(draft, id);
    const auto view = engine_.viewport();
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
    const auto bounds = mapOnlyCardBounds(others, working, view.width / zoom, w, h, engine_.policy().map_gap);
    for (auto& c : draft.cards)
      if (c.id == own_id) c.bounds = bounds;
    if (!(draft == engine_.layout())) {
      engine_.ObserveLayout(std::move(draft), now, holodesk::canvas::MotionReason::kTile);
      if (!map_open_) engine_.Deactivate(now);
    }
    return true;
  }

  // The user dragged card `card` in the Map: its windows are no longer where an agent placed them.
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

  // Leaving Map with nothing picked: make `id` the whole working set, like a double-click.
  WorkingSetDiff selectOnly(WindowId id, double now) {
    WorkingSetDiff diff;
    if (!ownsWindow(id)) return diff;
    engine_.Cancel(now);
    engine_.Deactivate(now);
    setMapOpen(false);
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

  // The hidden window whose card is nearest `world` (a closed card's centre), if any.
  std::optional<WindowId> nearestHiddenWindow(std::optional<holodesk::canvas::Point> world) const {
    std::optional<WindowId> best;
    double best_d = 0;
    for (const auto& card : engine_.layout().cards) {
      const WindowId top = holodesk::canvas::Top(card);
      if (!top || !hidden_.contains(top)) continue;
      double d = 0;
      if (world) {
        const double dx = card.bounds.x + card.bounds.width / 2 - world->x;
        const double dy = card.bounds.y + card.bounds.height / 2 - world->y;
        d = dx * dx + dy * dy;
      }
      if (!best || d < best_d) {
        best = top;
        best_d = d;
      }
    }
    return best;
  }

  // World centre of the card holding `id`, if it has one.
  std::optional<holodesk::canvas::Point> cardCentre(WindowId id) const {
    const auto* card = holodesk::canvas::WindowCard(engine_.layout(), id);
    if (!card) return std::nullopt;
    return holodesk::canvas::Point{card->bounds.x + card->bounds.width / 2,
                                   card->bounds.y + card->bounds.height / 2};
  }

  // Where the last closed tiled window's card was; leaving an empty Map picks nearest to it.
  std::optional<holodesk::canvas::Point> last_closed_centre;

  WindowRemoveOutcome removeWindow(WindowId id, double now) {
    WindowRemoveOutcome out;
    if (!ownsWindow(id)) return out;
    out.removed = true;
    if (active_.contains(id)) last_closed_centre = cardCentre(id);
    active_.erase(id);
    hidden_.erase(id);
    placed_.erase(id);
    std::erase(picked_, id);
    engine_.ClosedWindow(id, /*approved=*/true, now);
    keepCardsUnstacked(now);
    if (!map_open_) engine_.Deactivate(now);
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

    if (l.mode == holodesk::canvas::Mode::kFocus) {
      if (const WindowId active = engine_.active_window()) {
        diff.selected.push_back(active);
        WorkingArrangement leaf;
        leaf.window = active;
        diff.arrangement = leaf;
      }
    } else if (l.mode == holodesk::canvas::Mode::kMultitask && l.tree) {
      diff.arrangement = WorkingArrangement::fromTile(*l.tree, l);
      if (diff.arrangement) diff.arrangement->collectWindows(diff.selected);
    }
    diff.map_center_x = mapCenterX(diff.selected);

    // Always settle back to Mode::kMap cleanly so re-opening Map has zero phantom zoom.
    engine_.Perform(holodesk::canvas::Action::kMap, now);
    engine_.Deactivate(now);
    setMapOpen(false);

    if (diff.selected.empty()) return diff;
    diff.selection_committed = true;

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

  std::vector<WindowId> takeCloseEffects() {
    std::vector<WindowId> closes;
    for (const auto& eff : engine_.TakeEffects()) {
      if (eff.kind == holodesk::canvas::EffectKind::kCloseWindow && eff.window != 0) {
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

 private:
  // Map cards don't stack: canvas-core merges two cards only when their windows share a stack
  // context, so each window gets one of its own. Cards still swap places.
  void keepCardsUnstacked(double now) {
    holodesk::canvas::StackContexts contexts;
    for (WindowId w : active_) contexts.emplace(w, std::to_string(w));
    for (WindowId w : hidden_) contexts.emplace(w, std::to_string(w));
    engine_.SetStackContexts(std::move(contexts), now);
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
  PublishedSizes published_;
  bool map_open_ = false;
};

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
