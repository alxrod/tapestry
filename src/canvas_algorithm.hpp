// SPDX-License-Identifier: BSD-3-Clause
// The `canvas` tiled layout. Registered with HyprlandAPI::addTiledAlgo, so stock Omarchy's
// o.workspace_mode({ mode = "canvas" }) selects it through an ordinary workspace rule.
//
// Working mode is Hyprland's own dwindle, restricted to the windows selected in Map. Every
// other window on the workspace stays on the workspace but is hidden (CWindow::setHidden),
// which Hyprland already skips for rendering, pointer focus, and keyboard cycling, and
// suspends. Map draws all of them from their last buffers.
//
// Hyprland unhides every target when a workspace switches to another layout or this
// plugin unloads (CAlgorithm::updateTiledAlgo), so no window can be stranded hidden.
#pragma once

#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/layout/algorithm/tiled/dwindle/DwindleAlgorithm.hpp>
#include <hyprland/src/layout/target/Target.hpp>

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

namespace omarchy::canvas {

inline constexpr const char* kCanvasLayoutName = "canvas";

class CCanvasAlgorithm final : public Layout::Tiled::CDwindleAlgorithm {
 public:
  CCanvasAlgorithm() = default;
  ~CCanvasAlgorithm() override = default;

  std::optional<std::string> layoutName() const override { return std::string(kCanvasLayoutName); }

  // New windows join the working set, so opening an app shows it tiled like dwindle does.
  void newTarget(SP<Layout::ITarget> target) override {
    if (!target) return;
    remember(target);
    CDwindleAlgorithm::newTarget(target);
  }

  void movedTarget(SP<Layout::ITarget> target, std::optional<Vector2D> focal = std::nullopt) override {
    if (!target) return;
    remember(target);
    CDwindleAlgorithm::movedTarget(target, focal);
  }

  // Called when a window closes, moves to another workspace, or starts floating. A hidden
  // window carried elsewhere must not stay hidden there.
  void removeTarget(SP<Layout::ITarget> target) override {
    if (!target) return;
    const bool hidden = isHiddenByCanvas(target);
    forget(target);
    if (hidden) {
      if (auto w = target->window()) w->setHidden(false);
    } else {
      CDwindleAlgorithm::removeTarget(target);
    }
  }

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
    CDwindleAlgorithm::removeTarget(target);
    m_hidden.emplace_back(target);
    if (auto w = target->window()) w->setHidden(true);
  }

  // Put a window back into the working set; dwindle tiles it next to the others.
  void show(const SP<Layout::ITarget>& target) {
    if (!target || !isHiddenByCanvas(target)) return;
    std::erase_if(m_hidden, [&](const auto& ref) { return ref.lock() == target; });
    if (auto w = target->window()) w->setHidden(false);
    CDwindleAlgorithm::newTarget(target);
  }

 private:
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
  }

  void prune() {
    auto dead = [](const WP<Layout::ITarget>& ref) { return !ref.lock(); };
    std::erase_if(m_all, dead);
    std::erase_if(m_hidden, dead);
  }

  std::vector<WP<Layout::ITarget>> m_all;
  std::vector<WP<Layout::ITarget>> m_hidden;
};

}  // namespace omarchy::canvas
