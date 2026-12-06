// SPDX-License-Identifier: MIT
// Keeps windows tagged `aspect:<width>x<height>` at that shape (aspect_lock.hpp).
//
// Hyprland's pseudo-tiling already does the fitting: a pseudo-tiled window is drawn at its pseudo
// size, scaled down evenly to fit its tile and centered (Layout::ITarget, WindowTarget.cpp). The
// pseudo size here is far larger than any tile and of the window's shape, so the window fills its
// tile one way. Hyprland changes that size on a resize of a pseudo-tiled window
// (CLayoutManager::resizeTarget, each side on its own), and a user can toggle pseudo-tiling off;
// either is put back on the next frame.
//
// Fullscreen and maximized windows don't tile, so pseudo-tiling doesn't reach them: Hyprland sets
// them to the whole monitor or work area through CWindowTarget::setPositionGlobal. runtime.cpp
// hooks that call and asks keptFullscreenBox for the box of the window's shape instead. The window
// stays fullscreen (keys, the bar and focus behave as for any fullscreen window); it just doesn't
// cover the strips beside or above and below it.
//
// Before the plugin unloads, `tapestry disable` runs `hyprctl tapestry-aspect release`: every
// window goes back to an ordinary tile while the plugin is still fully running, and nothing is
// re-applied until it loads again. Unloading itself then leaves windows alone (a window still
// pseudo-tiled when the plugin goes, as on a Hyprland exit, keeps its shape).
#include "aspect_lock.hpp"

#include "aspect.hpp"
#include "runtime.hpp"

#include "hypr_compat.hpp"
#include <hyprland/src/desktop/rule/windowRule/WindowRuleApplicator.hpp>
#include <hyprland/src/desktop/state/WindowState.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/ipc/s1/S1.hpp>
#include <hyprland/src/layout/space/Space.hpp>
#include <hyprland/src/layout/target/Target.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/managers/fullscreen/FullscreenController.hpp>
#include <hyprland/src/output/Monitor.hpp>

#include <cmath>
#include <vector>

namespace omarchy::canvas {
namespace {

struct Locked {
  PHLWINDOWREF window;
  double ratio = 1;
};

std::vector<Locked> g_locked;
std::vector<CHyprSignalListener> g_listeners;
hc::CommandHandle g_releaseCommand;
uint64_t g_applySeq = 0;
// After `tapestry-aspect release`: windows tile as usual until the plugin loads again.
bool g_released = false;

Vector2D wantedPseudoSize(double ratio) {
  const auto s = aspect::fillSize(ratio);
  return {s.w, s.h};
}

bool drifted(const PHLWINDOW& w, double ratio) {
  const auto t = w ? w->layoutTarget() : nullptr;
  if (!t || t->floating()) return false;
  const auto want = wantedPseudoSize(ratio);
  const auto have = t->pseudoSize();
  return !t->isPseudo() || std::abs(have.x - want.x) > 0.5 || std::abs(have.y - want.y) > 0.5;
}

void apply(const PHLWINDOW& w, double ratio) {
  const auto t = w ? w->layoutTarget() : nullptr;
  if (!t || t->floating()) return;
  const auto want = wantedPseudoSize(ratio);
  const auto have = t->pseudoSize();
  if (std::abs(have.x - want.x) > 0.5 || std::abs(have.y - want.y) > 0.5) t->setPseudoSize(want);
  t->setPseudo(true);
}

// A window that lost its tag tiles as usual again.
void release(const PHLWINDOW& w) {
  if (const auto t = w ? w->layoutTarget() : nullptr) t->setPseudo(false);
}

// A fullscreen or maximized window is placed again, as Hyprland's fullscreen handler places it,
// so a new, changed or removed shape (or a release) takes effect at once.
void placeFullscreen(const PHLWINDOW& w) {
  const auto t = w ? w->layoutTarget() : nullptr;
  const auto ws = w ? w->m_workspace : nullptr;
  const auto mon = ws ? ws->m_monitor.lock() : nullptr;
  auto& fs = Fullscreen::controller();
  if (!t || !mon || !fs) return;
  const auto mode = fs->getFullscreenModes(w).internal;
  CBox area;
  if (mode == Fullscreen::FSMODE_FULLSCREEN) {
    area = mon->logicalBox();
  } else if (mode == Fullscreen::FSMODE_MAXIMIZED && hc::space(ws)) {
    area = hc::space(ws)->workArea(t->floating());
  } else {
    return;
  }
  fs->m_windowPosSettingQueued = true;
  t->setPositionGlobal(area);
  fs->m_windowPosSettingQueued = false;
}

// The window's layout lays its workspace out again: a row on the glasses sizes the window's column
// from its shape.
void relayout(const PHLWINDOW& w) {
  const auto t = w ? w->layoutTarget() : nullptr;
  if (t && t->space()) t->space()->recalculate();
}

void track(const PHLWINDOW& w) {
  if (!w) return;
  const auto ratio = windowAspect(w);
  const auto it = std::ranges::find_if(g_locked, [&](const Locked& l) { return l.window.lock() == w; });
  if (!ratio) {
    if (it != g_locked.end()) {
      release(w);
      g_locked.erase(it);
      relayout(w);
      placeFullscreen(w);
    }
    return;
  }
  const bool changed = it == g_locked.end() || it->ratio != *ratio;
  if (it == g_locked.end()) {
    g_locked.push_back({w, *ratio});
  } else {
    it->ratio = *ratio;
  }
  if (g_released) return;
  apply(w, *ratio);
  if (changed) {
    relayout(w);
    placeFullscreen(w);
  }
}

// Every window back to an ordinary tile, and none locked again until the plugin reloads.
void releaseAll() {
  g_released = true;
  if (g_applySeq != 0 && g_pEventLoopManager) g_pEventLoopManager->removeDoLater(g_applySeq);
  g_applySeq = 0;
  for (const auto& l : g_locked) {
    if (const auto w = l.window.lock()) {
      release(w);
      relayout(w);
      placeFullscreen(w);
    }
  }
}

// Put back what a resize or a toggle changed, after the frame being drawn.
void applySoon() {
  if (g_applySeq != 0 || !g_pEventLoopManager) return;
  g_applySeq = g_pEventLoopManager->doLater([] {
    g_applySeq = 0;
    std::erase_if(g_locked, [](const Locked& l) { return !l.window.lock(); });
    for (const auto& l : g_locked) {
      if (const auto w = l.window.lock(); drifted(w, l.ratio)) apply(w, l.ratio);
    }
  });
}

void onFrame() {
  if (g_released) return;
  for (const auto& l : g_locked) {
    if (drifted(l.window.lock(), l.ratio)) {
      applySoon();
      return;
    }
  }
}

}  // namespace

std::optional<double> windowAspect(const PHLWINDOW& w) {
  if (!w || !w->m_ruleApplicator) return std::nullopt;
  return aspect::fromTags(w->m_ruleApplicator->m_tagKeeper.getTags());
}

std::optional<CBox> keptFullscreenBox(const PHLWINDOW& w, const CBox& area) {
  auto& fs = Fullscreen::controller();
  if (g_released || !w || !fs) return std::nullopt;
  // Only the setPositionGlobal hook puts a window at this box; without it the window covers the
  // whole area, so there is no uncovered ground either (keptFullscreenGround). Tiled windows keep
  // their shape regardless: pseudo-tiling needs no hook.
  if (!g_runtime.featureAvailable(hooks::Feature::kAspectLockFullscreen)) return std::nullopt;
  const auto it = std::ranges::find_if(g_locked, [&](const Locked& l) { return l.window.lock() == w; });
  if (it == g_locked.end()) return std::nullopt;
  const auto mode = fs->getFullscreenModes(w).internal;
  if (mode != Fullscreen::FSMODE_FULLSCREEN && mode != Fullscreen::FSMODE_MAXIMIZED) return std::nullopt;
  const auto r = aspect::fitInside({area.x, area.y, area.w, area.h}, it->ratio);
  return CBox{r.x, r.y, r.w, r.h};
}

std::optional<CBox> keptFullscreenGround(const PHLMONITOR& mon) {
  auto& fs = Fullscreen::controller();
  if (g_released || !mon || !fs) return std::nullopt;
  const auto ws = mon->m_activeWorkspace;
  const auto w = ws ? fs->getFullscreenWindow(ws) : nullptr;
  if (!w) return std::nullopt;
  const auto t = w->layoutTarget();
  const auto mode = fs->getFullscreenModes(w).internal;
  CBox area;
  if (mode == Fullscreen::FSMODE_FULLSCREEN) {
    area = mon->logicalBox();
  } else if (mode == Fullscreen::FSMODE_MAXIMIZED && hc::space(ws)) {
    area = hc::space(ws)->workArea(t && t->floating());
  } else {
    return std::nullopt;
  }
  const auto kept = keptFullscreenBox(w, area);
  if (!kept || (std::abs(kept->w - area.w) < 1 && std::abs(kept->h - area.h) < 1)) return std::nullopt;
  return CBox{area.x - mon->m_position.x, area.y - mon->m_position.y, area.w, area.h};
}

void installAspectLock(HANDLE handle) {
  g_released = false;
  g_releaseCommand = HyprlandAPI::registerHyprCtlCommand(
      handle, IPC::Socket1::SCommand{
                  "tapestry-aspect",
                  IPC::Socket1::COMMAND_MATCH_PREFIX,
                  [](const IPC::Socket1::SRequest& req) -> IPC::Socket1::SResponse {
                    if (req.command.ends_with("release")) {
                      releaseAll();
                      return std::string("released");
                    }
                    return std::string(g_released ? "released" : "locking");
                  },
              });
  auto& ev = Event::bus()->m_events;
  // Tags set by a window rule are there when the window opens; ones an app or a script sets
  // later, or changes, arrive as a rules update.
  g_listeners.push_back(ev.window.open.listen([](PHLWINDOW w) { track(w); }));
  g_listeners.push_back(ev.window.updateRules.listen([](PHLWINDOW w) { track(w); }));
  g_listeners.push_back(ev.window.floating.listen([](PHLWINDOW w) { track(w); }));
  g_listeners.push_back(ev.window.destroy.listen([](PHLWINDOWREF) {
    std::erase_if(g_locked, [](const Locked& l) { return !l.window.lock(); });
  }));
  g_listeners.push_back(ev.render.pre.listen([](PHLMONITOR) { onFrame(); }));
  if (Desktop::windowState()) {
    for (const auto& w : Desktop::windowState()->windows()) {
      if (w && hc::mapped(w)) track(w);
    }
  }
}

void removeAspectLock(HANDLE handle) {
  g_listeners.clear();
  if (g_applySeq != 0 && g_pEventLoopManager) g_pEventLoopManager->removeDoLater(g_applySeq);
  g_applySeq = 0;
  if (g_releaseCommand) HyprlandAPI::unregisterHyprCtlCommand(handle, g_releaseCommand);
  g_releaseCommand.reset();
  // No window is touched here: `tapestry-aspect release` already put them back (aspect_lock.cpp).
  g_locked.clear();
}

}  // namespace omarchy::canvas
