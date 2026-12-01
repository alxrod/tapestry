// SPDX-License-Identifier: BSD-3-Clause
// Plugin entrypoints & 4 Map-only render hooks (R7'), one layout-safety hook, and one that keeps
// tagged windows at their shape in fullscreen (aspect_lock.cpp).
// 0 configure hooks, 0 input hooks, 0 draw hooks; working mode is Hyprland's own dwindle.

#include "runtime.hpp"
#include "build_identity.hpp"
#include "dispatch.hpp"
#include "input.hpp"
#include "canvas_algorithm.hpp"
#include "canvas_rounding.hpp"
#include "render_chrome.hpp"
#include "session.hpp"
#include "aspect_lock.hpp"
#include "glasses_island.hpp"
#include "glasses_row.hpp"
#include "glasses_time.hpp"
#include "load_log.hpp"
#include "xreal.hpp"

#include <hyprland/src/desktop/view/WLSurface.hpp>
#include <hyprland/src/layout/LayoutManager.hpp>
#include <hyprland/src/layout/space/Space.hpp>
#include <hyprland/src/layout/target/WindowTarget.hpp>
#include <hyprland/src/managers/SessionLockManager.hpp>
#include <hyprland/src/managers/fullscreen/FullscreenController.hpp>
#include <hyprland/src/render/Context.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/state/MonitorState.hpp>
#include <hyprland/src/state/WorkspaceState.hpp>
#include <hyprland/src/workspace/HLWorkspace.hpp>

#include <cmath>
#include <stdexcept>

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


using RenderWindowFn = void (*)(Render::IHyprRenderer*, Render::CRenderContext&, PHLWINDOW,
                                PHLMONITOR, const Render::SWindowRenderPresentation&,
                                const Time::steady_tp&, bool, Render::eRenderPassMode, bool, bool);
using DamageSurfaceFn = void (*)(Render::IHyprRenderer*, SP<CWLSurfaceResource>, double, double,
                                 double);
using DamageWindowFn = void (*)(Render::IHyprRenderer*, PHLWINDOW, bool);
using RecheckSolitaryFn = void (*)(Monitor::CMonitor*);
using SetWindowPositionFn = void (*)(Layout::CWindowTarget*, const Layout::STargetBox&, uint8_t);
using RenderLayerFn = void (*)(Render::IHyprRenderer*, Render::CRenderContext&, PHLLS, PHLMONITOR,
                               const Time::steady_tp&, bool, bool, bool);

bool shouldSuppressForMap(PHLWINDOW w, PHLMONITOR mon, bool standalone) noexcept {
  if (standalone || !w || !mon) return false;
  return g_session.mapDrawsWindow(w, mon);
}

void hookRenderWindow(Render::IHyprRenderer* self, Render::CRenderContext& ctx, PHLWINDOW w,
                      PHLMONITOR mon, const Render::SWindowRenderPresentation& presentation,
                      const Time::steady_tp& now, bool decorate, Render::eRenderPassMode mode,
                      bool ignore, bool standalone) noexcept {
  if (shouldSuppressForMap(w, mon, standalone)) return;
  applyCanvasRounding(w);
  reinterpret_cast<RenderWindowFn>(g_renderWindowHook->m_original)(
      self, ctx, w, mon, presentation, now, decorate, mode, ignore, standalone);
}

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
// until the walk ends; otherwise this does exactly what Hyprland 0.57.2's does.
void hookInvalidateMonitorGeometries(Layout::CLayoutManager* /*self*/, PHLMONITOR mon) noexcept {
  if (!State::workspaceState()) return;
  for (const auto& ws : State::workspaceState()->workspacesCopy()) {
    if (!ws || ws->m_monitor != mon) continue;
    const auto space = ws->space();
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
void hookRenderLayer(Render::IHyprRenderer* self, Render::CRenderContext& ctx, PHLLS layer,
                     PHLMONITOR mon, const Time::steady_tp& now, bool popups, bool lockscreen,
                     bool workspaceScene) noexcept {
  reinterpret_cast<RenderLayerFn>(g_renderLayerHook->m_original)(self, ctx, layer, mon, now, popups,
                                                                 lockscreen, workspaceScene);
  drawGlassesIsland(ctx, layer, mon, popups, lockscreen);
}

void hookRecheckSolitary(Monitor::CMonitor* mon) noexcept {
  reinterpret_cast<RecheckSolitaryFn>(g_solitaryHook->m_original)(mon);
  if (!mon) return;
  const auto self = mon->m_self.lock();
  if (self && g_session.isMapOpenOn(self)) {
    mon->m_solitaryClient.reset();
  }
}

}  // namespace

CFunctionHook* PluginRuntime::hook(const std::string& name, void* fn, const std::string& args) {
  auto matches = HyprlandAPI::findFunctionsByName(handle, name.substr(name.rfind(':') + 1));
  std::erase_if(matches, [&](const auto& m) {
    return !m.demangled.starts_with(name + "(" + args);
  });
  if (matches.size() != 1) {
    throw std::runtime_error("omarchy-canvas: missing or ambiguous Hyprland hook: " + name);
  }
  auto* h = HyprlandAPI::createFunctionHook(handle, matches[0].address, fn);
  if (!h || !h->hook()) {
    throw std::runtime_error("omarchy-canvas: failed to install Hyprland hook: " + name);
  }
  hooks.push_back(h);
  return h;
}

void PluginRuntime::install(HANDLE h) {
  handle = h;

  // The `canvas` layout. Stock Omarchy's o.workspace_mode({ mode = "canvas" }) selects it with
  // an ordinary workspace rule, and general.layout = "canvas" makes it the default. Registering
  // it also re-evaluates every workspace, so saved canvas workspaces switch over immediately.
  canvasLayoutRegistered = HyprlandAPI::addTiledAlgo(
      handle, kCanvasLayoutName, &typeid(CCanvasAlgorithm),
      []() -> UP<Layout::ITiledAlgorithm> { return makeUnique<CCanvasAlgorithm>(); });
  if (!canvasLayoutRegistered) {
    throw std::runtime_error("omarchy-canvas: failed to register the canvas layout");
  }

  g_renderWindowHook =
      hook("Render::IHyprRenderer::renderWindow", reinterpret_cast<void*>(hookRenderWindow));
  g_damageSurfaceHook =
      hook("Render::IHyprRenderer::damageSurface", reinterpret_cast<void*>(hookDamageSurface));
  g_damageWindowHook =
      hook("Render::IHyprRenderer::damageWindow", reinterpret_cast<void*>(hookDamageWindow));
  g_solitaryHook =
      hook("Monitor::CMonitor::recheckSolitary", reinterpret_cast<void*>(hookRecheckSolitary));
  g_invalidateGeometriesHook =
      hook("Layout::CLayoutManager::invalidateMonitorGeometries",
           reinterpret_cast<void*>(hookInvalidateMonitorGeometries));
  g_setWindowPositionHook = hook("Layout::CWindowTarget::setPositionGlobal",
                                 reinterpret_cast<void*>(hookSetWindowPosition),
                                 "Layout::STargetBox const&");
  g_renderLayerHook =
      hook("Render::IHyprRenderer::renderLayer", reinterpret_cast<void*>(hookRenderLayer));


  g_session.install(handle);
  installDispatch(handle);
  installMapInput(handle);
  installXreal(handle);
  installGlassesRow(handle);
  installGlassesIsland(handle);
  installCanvasRounding(handle);
  installAspectLock(handle);
  installGlassesTime();
}

void PluginRuntime::uninstall() {
  removeGlassesTime();
  removeAspectLock(handle);
  removeCanvasRounding();
  removeGlassesIsland(handle);
  removeGlassesRow();
  removeXreal(handle);
  removeMapInput();
  removeDispatch(handle);
  g_session.uninstall();
  resetChromeCaches();

  if (g_pHyprRenderer) {
    g_pHyprRenderer->context().m_pass.removeAllOfType("CDotGroundPassElement");
    g_pHyprRenderer->context().m_pass.removeAllOfType("CClippedBorderPassElement");
  }

  listeners.clear();
  for (auto it = hooks.rbegin(); it != hooks.rend(); ++it) {
    HyprlandAPI::removeFunctionHook(handle, *it);
  }
  hooks.clear();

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
        "omarchy-canvas: rebuild required; Hyprland ABI hash differs from build headers");
  }
  if (HyprlandAPI::getHyprlandVersion(handle).hash != GIT_COMMIT_HASH) {
    throw std::runtime_error(
        "omarchy-canvas: rebuild required; Hyprland commit differs from build headers");
  }

  try {
    omarchy::canvas::g_runtime.install(handle);
  } catch (...) {
    omarchy::canvas::g_runtime.uninstall();
    throw;
  }
  omarchy::canvas::logPluginEvent("load");

  return {"omarchy-canvas", "Infinite scrolling canvas Map mode backed by native Hyprland dwindle",
          "Omarchy", "0.1.0"};
}

APICALL EXPORT void PLUGIN_EXIT() {
  omarchy::canvas::logPluginEvent("unload-start");
  omarchy::canvas::g_runtime.uninstall();
  omarchy::canvas::logPluginEvent("unload-done");
}
