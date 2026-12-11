// SPDX-License-Identifier: MIT
// Plugin entrypoints & 4 Map-only render hooks, one layout-safety hook, one that keeps
// tagged windows at their shape in fullscreen (aspect_lock.cpp), one that draws the glasses' bar
// island (glasses_island.cpp), and one that sees a dialog's parent arrive after it opened
// (MapSession::onToplevelParentSet).
// 0 configure hooks, 0 input hooks; working mode is Hyprland's own dwindle.
//
// Every hook is optional: Hyprland installs function hooks only on x86_64, and a hook that doesn't
// install switches off just the features that need it (hook_status.hpp); the `canvas` layout and
// everything else still load. Each hook function below runs only once its hook installed, so the
// g_*Hook it calls through is set whenever it runs.

#include "runtime.hpp"
#include "agent_claims.hpp"
#include "window_outline.hpp"
#include "build_identity.hpp"
#include "dispatch.hpp"
#include "focus_borrow.hpp"
#include "input.hpp"
#include "canvas_algorithm.hpp"
#include "canvas_rounding.hpp"
#include "render_chrome.hpp"
#include "session.hpp"
#include "aspect_lock.hpp"
#include "glasses_island.hpp"
#include "glasses_row.hpp"
#include "glasses_time.hpp"
#include "hook_status.hpp"
#include "load_log.hpp"
#include "screen_cover.hpp"
#include "xreal.hpp"

#include "hypr_compat.hpp"
#include <hyprland/src/desktop/view/WLSurface.hpp>
#include <hyprland/src/layout/LayoutManager.hpp>
#include <hyprland/src/layout/space/Space.hpp>
#include <hyprland/src/layout/target/WindowTarget.hpp>
#include <hyprland/src/managers/SessionLockManager.hpp>
#include <hyprland/src/managers/fullscreen/FullscreenController.hpp>
#include <hyprland/src/protocols/XDGShell.hpp>
#include <hyprland/src/render/Context.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/state/MonitorState.hpp>
#include <hyprland/src/state/WorkspaceState.hpp>
#include <hyprland/src/workspace/HLWorkspace.hpp>

#include <cmath>
#include <stdexcept>
#include <type_traits>

namespace omarchy::canvas {

PluginRuntime g_runtime;

namespace {

CFunctionHook* g_renderWindowHook = nullptr;
CFunctionHook* g_damageSurfaceHook = nullptr;
CFunctionHook* g_damageWindowHook = nullptr;
CFunctionHook* g_solitaryHook = nullptr;
CFunctionHook* g_invalidateGeometriesHook = nullptr;
CFunctionHook* g_setWindowPositionHook = nullptr;
CFunctionHook* g_renderLayerHook = nullptr;
CFunctionHook* g_setParentHook = nullptr;
CFunctionHook* g_changeFloatingModeHook = nullptr;
CFunctionHook* g_commitWindowHook = nullptr;


#if OMARCHY_CANVAS_HYPRLAND_MINOR >= 57
using RenderWindowFn = void (*)(Render::IHyprRenderer*, Render::CRenderContext&, PHLWINDOW,
                                PHLMONITOR, const Render::SWindowRenderPresentation&,
                                const Time::steady_tp&, bool, Render::eRenderPassMode, bool, bool);
#else
using RenderWindowFn = void (*)(Render::IHyprRenderer*, PHLWINDOW, PHLMONITOR, const Time::steady_tp&,
                                bool, Render::eRenderPassMode, bool, bool);
#endif
using DamageSurfaceFn = void (*)(Render::IHyprRenderer*, SP<CWLSurfaceResource>, double, double,
                                 double);
using DamageWindowFn = void (*)(Render::IHyprRenderer*, PHLWINDOW, bool);
using RecheckSolitaryFn = void (*)(Monitor::CMonitor*);
using SetWindowPositionFn = void (*)(Layout::CWindowTarget*, const Layout::STargetBox&, uint8_t);
using SetNewParentFn = void (*)(CXDGToplevelResource*, SP<CXDGToplevelResource>);
using ChangeFloatingModeFn = void (*)(Layout::CLayoutManager*, SP<Layout::ITarget>);
#if OMARCHY_CANVAS_HYPRLAND_MINOR >= 57
using CommitWindowFn = void (*)(Desktop::View::CWindow*, bool);
#else
using CommitWindowFn = void (*)(Desktop::View::CWindow*);
#endif
#if OMARCHY_CANVAS_HYPRLAND_MINOR >= 57
using RenderLayerFn = void (*)(Render::IHyprRenderer*, Render::CRenderContext&, PHLLS, PHLMONITOR,
                               const Time::steady_tp&, bool, bool, bool);
#else
using RenderLayerFn = void (*)(Render::IHyprRenderer*, PHLLS, PHLMONITOR, const Time::steady_tp&, bool, bool);
#endif

bool shouldSuppressForMap(PHLWINDOW w, PHLMONITOR mon, bool standalone) noexcept {
  if (standalone || !w || !mon) return false;
  return g_session.mapDrawsWindow(w, mon);
}

#if OMARCHY_CANVAS_HYPRLAND_MINOR >= 57
void hookRenderWindow(Render::IHyprRenderer* self, Render::CRenderContext& ctx, PHLWINDOW w,
                      PHLMONITOR mon, const Render::SWindowRenderPresentation& presentation,
                      const Time::steady_tp& now, bool decorate, Render::eRenderPassMode mode,
                      bool ignore, bool standalone) noexcept {
  if (shouldSuppressForMap(w, mon, standalone)) return;
  if (!standalone && focusBorrowRenderWindow(ctx, w, mon, mode, now)) return;
  applyCanvasRounding(w);
  reinterpret_cast<RenderWindowFn>(g_renderWindowHook->m_original)(
      self, ctx, w, mon, presentation, now, decorate, mode, ignore, standalone);
}
#else
void hookRenderWindow(Render::IHyprRenderer* self, PHLWINDOW w, PHLMONITOR mon, const Time::steady_tp& now,
                      bool decorate, Render::eRenderPassMode mode, bool ignore, bool standalone) noexcept {
  if (shouldSuppressForMap(w, mon, standalone)) return;
  applyCanvasRounding(w);
  reinterpret_cast<RenderWindowFn>(g_renderWindowHook->m_original)(self, w, mon, now, decorate, mode,
                                                                   ignore, standalone);
}
#endif

void hookDamageSurface(Render::IHyprRenderer* self, SP<CWLSurfaceResource> surface, double x,
                       double y, double scale) noexcept {
  if (surface && g_session.anyMapOpen()) {
    auto hl = Desktop::View::CWLSurface::fromResource(surface);
    auto w = hl ? Desktop::View::CWindow::fromView(hl->view()) : nullptr;
    if (w) {
      if (const auto mon = g_session.mapMonitorForWindow(w)) {
        g_session.damageNativeSurfaceInMap(mon, w, hl, surface);
        return;
      }
    }
  }
  reinterpret_cast<DamageSurfaceFn>(g_damageSurfaceHook->m_original)(self, surface, x, y, scale);
}

void hookDamageWindow(Render::IHyprRenderer* self, PHLWINDOW w, bool force) noexcept {
  if (w && g_session.anyMapOpen()) {
    const auto mon = w->m_monitor.lock();
    if (shouldSuppressForMap(w, mon, /*standalone=*/false)) return;
  }
  reinterpret_cast<DamageWindowFn>(g_damageWindowHook->m_original)(self, w, force);
}

// Hyprland's CLayoutManager::invalidateMonitorGeometries, walking a copy of the workspace list.
// Hyprland's own walks the live list (a filtered view of State's vector) and calls each layout's
// recalculate() inside the loop; a workspace created or destroyed by anything that recalculate
// sets off moves the vector under the iterator, which then reads freed memory. That is how
// unplugging XREAL glasses with the laptop panel off crashed Hyprland as the panel came back
// (Monitor::onConnect -> arrangeLayersForMonitor -> here). The copy keeps every workspace alive
// until the walk ends; otherwise this does exactly what Hyprland 0.56's and 0.57's do.
void hookInvalidateMonitorGeometries(Layout::CLayoutManager* /*self*/, PHLMONITOR mon) noexcept {
  if (!State::workspaceState()) return;
  for (const auto& ws : State::workspaceState()->workspacesCopy()) {
    if (!ws || ws->m_monitor != mon) continue;
    const auto space = hc::space(ws);
    if (!space) continue;
    space->recheckWorkArea();
    space->recalculate(Layout::RECALCULATE_REASON_INVALIDATE_MONITOR_GEOMETRIES);
  }
}

// Hyprland's CWindowTarget::setPositionGlobal, which also places fullscreen and maximized windows:
// one with a shape to keep gets the box of that shape inside the given area (aspect_lock.cpp).
void hookSetWindowPosition(Layout::CWindowTarget* self, const Layout::STargetBox& box,
                           uint8_t flags) noexcept {
  const auto original = reinterpret_cast<SetWindowPositionFn>(g_setWindowPositionHook->m_original);
  if (self) {
    if (const auto kept = keptFullscreenBox(self->window(), box.logicalBox)) {
      Layout::STargetBox fitted{.logicalBox = *kept, .visualBox = {}};
      if (!box.visualBox.empty()) {
        fitted.visualBox = keptFullscreenBox(self->window(), box.visualBox).value_or(*kept);
      }
      original(self, fitted, flags);
      return;
    }
  }
  original(self, box, flags);
}

// The bar island on XREAL glasses goes right over the bar, under anything drawn after it.
#if OMARCHY_CANVAS_HYPRLAND_MINOR >= 57
void hookRenderLayer(Render::IHyprRenderer* self, Render::CRenderContext& ctx, PHLLS layer,
                     PHLMONITOR mon, const Time::steady_tp& now, bool popups, bool lockscreen,
                     bool workspaceScene) noexcept {
  reinterpret_cast<RenderLayerFn>(g_renderLayerHook->m_original)(self, ctx, layer, mon, now, popups,
                                                                 lockscreen, workspaceScene);
  drawGlassesIsland(ctx, layer, mon, popups, lockscreen);
}
#else
void hookRenderLayer(Render::IHyprRenderer* self, PHLLS layer, PHLMONITOR mon, const Time::steady_tp& now,
                     bool popups, bool lockscreen) noexcept {
  reinterpret_cast<RenderLayerFn>(g_renderLayerHook->m_original)(self, layer, mon, now, popups, lockscreen);
  drawGlassesIsland(Render::CRenderContext::current(), layer, mon, popups, lockscreen);
}
#endif

// Hyprland's CXDGToplevelResource::setNewParent, which xdg_toplevel.set_parent and xdg-foreign's
// set_parent_of call (a portal's file chooser naming the app window it is for, across processes).
// Hyprland's own code always runs first; then a window that opened a moment ago, not as the
// agent's, may turn out to be the agent's by its new parent. No window yet (a parent set before the
// window exists) or no parent (one unset) is nothing to decide.
void hookSetNewParent(CXDGToplevelResource* self, SP<CXDGToplevelResource> parent) noexcept {
  reinterpret_cast<SetNewParentFn>(g_setParentHook->m_original)(self, parent);
  if (!self || !parent) return;
  if (const auto w = self->m_window.lock()) g_session.onToplevelParentSet(w);
}

// Every float toggle goes through here: the keybind, `hl.dsp.window.float`, the float gesture and
// a mouse drag of a tiled window. On a tapestry an app window stays tiled, so the toggle does
// nothing to it; a dialog, a pinned window and the drag (keepsTiled) toggle as usual, and so does
// tiling a window that floats.
void hookChangeFloatingMode(Layout::CLayoutManager* self, SP<Layout::ITarget> target) noexcept {
  if (target && !target->floating() && g_session.keepsTiled(target->window())) return;
  reinterpret_cast<ChangeFloatingModeFn>(g_changeFloatingModeHook->m_original)(self, target);
}

// Every commit of every window comes through here: a first commit (before the window maps, when
// Hyprland sends the size it asks the client for) goes to onInitialCommit, any later one to
// onWindowCommit, which returns at once unless the window is on a tapestry.
#if OMARCHY_CANVAS_HYPRLAND_MINOR >= 57
void hookCommitWindow(Desktop::View::CWindow* self, bool initialCommit) noexcept {
  reinterpret_cast<CommitWindowFn>(g_commitWindowHook->m_original)(self, initialCommit);
  if (!self) return;
  if (initialCommit) g_session.onInitialCommit(self->m_self.lock());
  else g_session.onWindowCommit(self->m_self.lock());
}
#else
void hookCommitWindow(Desktop::View::CWindow* self) noexcept {
  const bool initial = self && !self->m_isX11 && self->m_xdgSurface && self->m_xdgSurface->m_initialCommit;
  reinterpret_cast<CommitWindowFn>(g_commitWindowHook->m_original)(self);
  if (!self) return;
  if (initial) g_session.onInitialCommit(self->m_self.lock());
  else g_session.onWindowCommit(self->m_self.lock());
}
#endif

void hookRecheckSolitary(Monitor::CMonitor* mon) noexcept {
  reinterpret_cast<RecheckSolitaryFn>(g_solitaryHook->m_original)(mon);
  if (!mon) return;
  const auto self = mon->m_self.lock();
  if (self && g_session.isMapOpenOn(self)) {
    mon->m_solitaryClient.reset();
  }
}

// Each hook pinned to the Hyprland member it replaces, on whichever Hyprland this builds against
// (stable and git builds differ): the trampoline's parameters, after `self`, must be exactly the
// member's, and the pointer type it calls the original through must match the trampoline. A
// wrong trampoline then fails the build instead of corrupting the compositor's stack. Explicit
// instantiation skips access checks, so protected members can be named.
template <typename F> struct HookShape;
template <typename R, typename C, typename... A> struct HookShape<R (*)(C*, A...) noexcept> {
  using Member = R (C::*)(A...);
  using Original = R (*)(C*, A...);
};
template <auto Trampoline, typename HookShape<decltype(Trampoline)>::Member, typename Original>
struct PinnedHook {
  static_assert(std::is_same_v<typename HookShape<decltype(Trampoline)>::Original, Original>,
                "the original is called through a pointer type that differs from its trampoline");
};
template struct PinnedHook<&hookRenderWindow, &Render::IHyprRenderer::renderWindow, RenderWindowFn>;
template struct PinnedHook<&hookDamageSurface, &Render::IHyprRenderer::damageSurface, DamageSurfaceFn>;
template struct PinnedHook<&hookDamageWindow, &Render::IHyprRenderer::damageWindow, DamageWindowFn>;
template struct PinnedHook<&hookRecheckSolitary, &Monitor::CMonitor::recheckSolitary, RecheckSolitaryFn>;
template struct PinnedHook<&hookInvalidateMonitorGeometries, &Layout::CLayoutManager::invalidateMonitorGeometries,
                           void (*)(Layout::CLayoutManager*, PHLMONITOR)>;
template struct PinnedHook<&hookSetWindowPosition, &Layout::CWindowTarget::setPositionGlobal, SetWindowPositionFn>;
template struct PinnedHook<&hookRenderLayer, &Render::IHyprRenderer::renderLayer, RenderLayerFn>;
template struct PinnedHook<&hookSetNewParent, &CXDGToplevelResource::setNewParent, SetNewParentFn>;
template struct PinnedHook<&hookChangeFloatingMode, &Layout::CLayoutManager::changeFloatingMode,
                           ChangeFloatingModeFn>;
template struct PinnedHook<&hookCommitWindow, &Desktop::View::CWindow::commitWindow, CommitWindowFn>;

}  // namespace

CFunctionHook* PluginRuntime::hook(hooks::Hook id, void* fn) {
  const auto& spec = hooks::kHooks[static_cast<std::size_t>(id)];
  const std::string name(spec.symbol);
  auto matches = HyprlandAPI::findFunctionsByName(handle, name.substr(name.rfind(':') + 1));
  std::erase_if(matches, [&](const auto& m) {
    return !m.demangled.starts_with(name + "(" + std::string(spec.args));
  });
  // A function that isn't there (or is overloaded past recognition) means this plugin was built
  // against another Hyprland: that stays fatal, whatever the CPU.
  if (matches.size() != 1) {
    throw std::runtime_error("tapestry: missing or ambiguous Hyprland hook: " + name);
  }
  if (simulateNoHooks) return nullptr;
  auto* h = HyprlandAPI::createFunctionHook(handle, matches[0].address, fn);
  if (!h) return nullptr;
  if (!h->hook()) {
    // Never active, so removing it restores nothing; it only frees Hyprland's record of it.
    HyprlandAPI::removeFunctionHook(handle, h);
    return nullptr;
  }
  installedHooks.push_back(h);
  hookStatus.markInstalled(id);
  return h;
}

void PluginRuntime::install(HANDLE h) {
  handle = h;

  // The `tapestry` layout. Stock Omarchy's o.workspace_mode({ mode = "tapestry" }) selects it with
  // an ordinary workspace rule, and general.layout = "tapestry" makes it the default. Registering
  // it also re-evaluates every workspace, so saved canvas workspaces switch over immediately.
  canvasLayoutRegistered = HyprlandAPI::addTiledAlgo(
      handle, kCanvasLayoutName, &typeid(CCanvasAlgorithm),
      []() -> UP<Layout::ITiledAlgorithm> { return makeUnique<CCanvasAlgorithm>(); });
  if (!canvasLayoutRegistered) {
    throw std::runtime_error("tapestry: failed to register the tapestry layout");
  }

  hookStatus.reset();
  simulateNoHooks = hooks::simulateNoHooksFromEnvironment();
  g_renderWindowHook = hook(hooks::Hook::kRenderWindow, reinterpret_cast<void*>(hookRenderWindow));
  g_damageSurfaceHook = hook(hooks::Hook::kDamageSurface, reinterpret_cast<void*>(hookDamageSurface));
  g_damageWindowHook = hook(hooks::Hook::kDamageWindow, reinterpret_cast<void*>(hookDamageWindow));
  g_solitaryHook = hook(hooks::Hook::kRecheckSolitary, reinterpret_cast<void*>(hookRecheckSolitary));
  g_invalidateGeometriesHook = hook(hooks::Hook::kInvalidateMonitorGeometries,
                                    reinterpret_cast<void*>(hookInvalidateMonitorGeometries));
  g_setWindowPositionHook =
      hook(hooks::Hook::kSetPositionGlobal, reinterpret_cast<void*>(hookSetWindowPosition));
  g_renderLayerHook = hook(hooks::Hook::kRenderLayer, reinterpret_cast<void*>(hookRenderLayer));
  g_setParentHook = hook(hooks::Hook::kSetNewParent, reinterpret_cast<void*>(hookSetNewParent));
  g_changeFloatingModeHook =
      hook(hooks::Hook::kChangeFloatingMode, reinterpret_cast<void*>(hookChangeFloatingMode));
  g_commitWindowHook = hook(hooks::Hook::kCommitWindow, reinterpret_cast<void*>(hookCommitWindow));
  if (!hookStatus.allInstalled()) {
#if defined(__x86_64__)
    constexpr bool x86_64 = true;
#else
    constexpr bool x86_64 = false;
#endif
    hookStatus.setReason(hooks::failureReason(x86_64, simulateNoHooks));
  }

  g_session.install(handle);
  installDispatch(handle);
  installMapInput(handle);
  installXreal(handle);
  installScreenCover(handle);
  installGlassesRow(handle);
  installGlassesIsland(handle);
  installCanvasRounding(handle);
  installAspectLock(handle);
  installGlassesTime();
  installWindowOutline(handle);
  installAgentClaims(handle);
  installFocusBorrow(handle);

  // Once, after everything else loaded: which features are off, and why.
  if (!hookStatus.allInstalled()) {
    HyprlandAPI::addNotification(handle, hooks::loadNotification(hookStatus),
                                 CHyprColor{1.0, 0.6, 0.2, 1.0}, 15000);
  }
}

void PluginRuntime::uninstall() {
  // First, while the Map and the rest are still up: no window keeps the agent ring.
  removeFocusBorrow(handle);
  removeAgentClaims();
  removeWindowOutline();  // after: the claims gave every window its outline back
  removeGlassesTime();
  removeAspectLock(handle);
  removeCanvasRounding();
  removeGlassesIsland(handle);
  removeGlassesRow();
  removeScreenCover(handle);
  removeXreal(handle);
  removeMapInput();
  removeDispatch(handle);
  g_session.uninstall();
  resetChromeCaches();

  if (g_pHyprRenderer) {
    hc::mainPass().removeAllOfType("CDotGroundPassElement");
    hc::mainPass().removeAllOfType("CClippedBorderPassElement");
  }

  listeners.clear();
  // Only hooks that installed are in `installedHooks`; one that didn't was freed in hook().
  for (auto it = installedHooks.rbegin(); it != installedHooks.rend(); ++it) {
    HyprlandAPI::removeFunctionHook(handle, *it);
  }
  installedHooks.clear();
  g_renderWindowHook = g_damageSurfaceHook = g_damageWindowHook = g_solitaryHook = nullptr;
  g_invalidateGeometriesHook = g_setWindowPositionHook = g_renderLayerHook = g_setParentHook = nullptr;
  g_changeFloatingModeHook = g_commitWindowHook = nullptr;
  hookStatus.reset();

  // Swaps canvas workspaces back to dwindle; Hyprland unhides every window on the way.
  if (canvasLayoutRegistered) {
    HyprlandAPI::removeAlgo(handle, kCanvasLayoutName);
    canvasLayoutRegistered = false;
  }

  if (State::monitorState()) {
    for (const auto& mon : State::monitorState()->monitors()) {
      if (mon) {
        mon->m_scheduledRecalc = true;
        if (g_pHyprRenderer) g_pHyprRenderer->damageBox(mon->logicalBox());
      }
    }
  }
}

}  // namespace omarchy::canvas

APICALL EXPORT std::string PLUGIN_API_VERSION() { return HYPRLAND_API_VERSION; }

APICALL EXPORT PLUGIN_DESCRIPTION_INFO PLUGIN_INIT(HANDLE handle) {
#ifdef OMARCHY_CANVAS_HYPRLAND_BUILD_ID
  omarchy::canvas::verifyExecutableBuildId(OMARCHY_CANVAS_HYPRLAND_BUILD_ID);
#endif
  if (std::string(__hyprland_api_get_hash()) != __hyprland_api_get_client_hash()) {
    throw std::runtime_error(
        "tapestry: rebuild required; Hyprland ABI hash differs from build headers; run: tapestry rebuild");
  }
  if (HyprlandAPI::getHyprlandVersion(handle).hash != GIT_COMMIT_HASH) {
    throw std::runtime_error(
        "tapestry: rebuild required; Hyprland commit differs from build headers; run: tapestry rebuild");
  }

  try {
    omarchy::canvas::g_runtime.install(handle);
  } catch (...) {
    omarchy::canvas::g_runtime.uninstall();
    throw;
  }
  omarchy::canvas::logPluginEvent("load");
  omarchy::canvas::writeDisabledFeatures(
      omarchy::canvas::hooks::stateFileContents(omarchy::canvas::g_runtime.hookStatus));

  return {"tapestry", "Tapestry: an infinite scrolling Map backed by native Hyprland dwindle",
          "Omarchy", OMARCHY_CANVAS_VERSION};
}

APICALL EXPORT void PLUGIN_EXIT() {
  omarchy::canvas::logPluginEvent("unload-start");
  omarchy::canvas::g_runtime.uninstall();
  omarchy::canvas::writeDisabledFeatures("");
  omarchy::canvas::logPluginEvent("unload-done");
}
