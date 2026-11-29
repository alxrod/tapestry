// SPDX-License-Identifier: BSD-3-Clause
// Portable per-workspace CanvasEngine and working-set state: which windows dwindle tiles
// and which the canvas layout hides (R2', R8'').
#pragma once

#include "canvas_core/canvas_engine.h"
#include "canvas_core/workspace_layout.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace omarchy::canvas {

using WorkspaceId = uint32_t;
using WindowId = holodesk::canvas::Id;

inline holodesk::canvas::Policy omarchyMapPolicy() {
  holodesk::canvas::Policy p;
  p.title_height = 30.0;
  p.control_size = 0.0;
  p.live_map = true;
  return p;
}

struct WorkingSetDiff {
  bool selection_committed = false;
  std::vector<WindowId> to_hide;
  std::vector<WindowId> to_show;
  std::vector<WindowId> selected;
};

struct WindowRemoveOutcome {
  bool removed = false;
  bool should_auto_open_map = false;
};

class WorkspaceCanvasState {
 public:
  explicit WorkspaceCanvasState(holodesk::canvas::Bounds viewport = {0, 0, 1920, 1080})
      : engine_(holodesk::canvas::Layout{}, omarchyMapPolicy()) {
    engine_.SetViewport(viewport, 0.0);
  }

  holodesk::canvas::CanvasEngine& engine() noexcept { return engine_; }
  const holodesk::canvas::CanvasEngine& engine() const noexcept { return engine_; }

  bool mapOpen() const noexcept { return map_open_; }
  void setMapOpen(bool open) noexcept { map_open_ = open; }

  const std::set<WindowId>& activeWindows() const noexcept { return active_; }
  const std::set<WindowId>& hiddenWindows() const noexcept { return hidden_; }

  bool ownsWindow(WindowId id) const noexcept {
    return active_.contains(id) || hidden_.contains(id);
  }

  bool isHiddenWindow(WindowId id) const noexcept { return hidden_.contains(id); }

  bool admitWindow(WindowId id, bool tiled, double now) {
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
    if (!holodesk::canvas::AdmitLayoutWindow(
            draft, id, 0, /*background=*/true,
            holodesk::canvas::NewWindowBounds(draft, engine_.viewport(), engine_.policy()),
            engine_.policy(), holodesk::canvas::AdmissionPlacement::kSeparateCard)) {
      return false;
    }
    if (!engine_.ObserveMembership(draft, now)) return false;
    if (!map_open_) engine_.Deactivate(now);
    if (tiled)
      active_.insert(id);
    else
      hidden_.insert(id);
    return true;
  }

  WindowRemoveOutcome removeWindow(WindowId id, double now) {
    WindowRemoveOutcome out;
    if (!ownsWindow(id)) return out;
    out.removed = true;
    active_.erase(id);
    hidden_.erase(id);
    engine_.ClosedWindow(id, /*approved=*/true, now);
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

  // If CanvasEngine transitioned out of Mode::kMap (card double-click or marquee release),
  // extract the selected top-of-card working set, compute exact hide/show deltas, reset
  // CanvasEngine cleanly back to settled Mode::kMap (no 220 ms phantom motion), and close Map.
  WorkingSetDiff consumeMapSelectionIfReady(double now) {
    WorkingSetDiff diff;
    const auto& l = engine_.layout();
    if (l.mode == holodesk::canvas::Mode::kMap) return diff;

    if (l.mode == holodesk::canvas::Mode::kFocus) {
      if (const WindowId active = engine_.active_window()) diff.selected.push_back(active);
    } else if (l.mode == holodesk::canvas::Mode::kMultitask && l.tree) {
      collectTileTops(*l.tree, l, diff.selected);
    }

    // Always settle back to Mode::kMap cleanly so re-opening Map has zero phantom zoom.
    engine_.Perform(holodesk::canvas::Action::kMap, now);
    engine_.Deactivate(now);
    map_open_ = false;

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
    map_open_ = false;
    return result;
  }

 private:
  static void collectTileTops(const holodesk::canvas::Tile& node,
                              const holodesk::canvas::Layout& layout,
                              std::vector<WindowId>& out) {
    if (node.leaf()) {
      if (const auto* card = holodesk::canvas::FindCard(layout, node.card)) {
        if (const WindowId top = holodesk::canvas::Top(*card)) out.push_back(top);
      }
      return;
    }
    for (const auto& child : node.children) collectTileTops(child, layout, out);
  }

  holodesk::canvas::CanvasEngine engine_;
  std::set<WindowId> active_;
  std::set<WindowId> hidden_;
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
