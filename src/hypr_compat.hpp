// SPDX-License-Identifier: MIT
// Hyprland 0.56 (Omarchy stable) vs 0.57 (rc, edge): the few calls whose shape differs.
// On 0.57 every wrapper is the native call. Delete the 0.56 halves when stable leaves 0.56.
#pragma once

#ifndef OMARCHY_CANVAS_HYPRLAND_MINOR
#error "CMake sets OMARCHY_CANVAS_HYPRLAND_MINOR"
#endif

#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/desktop/view/window/WindowPresentation.hpp>
#include <hyprland/src/workspace/HLWorkspace.hpp>
#include <hyprland/src/render/Context.hpp>
#include <hyprland/src/ipc/s1/S1.hpp>
#include <hyprland/src/render/OpenGL.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/debug/log/Logger.hpp>
#include <hyprland/src/plugins/PluginAPI.hpp>
#include <hyprland/src/managers/input/InputManager.hpp>
#include <hyprland/src/desktop/view/Popup.hpp>
#include <hyprland/src/state/WorkspaceState.hpp>
#if OMARCHY_CANVAS_HYPRLAND_MINOR >= 57
#include <hyprland/src/ipc/s2/S2.hpp>
#include <hyprland/src/layout/target/WindowTarget.hpp>
#include <hyprland/src/state/workspace/Resolver.hpp>
#else
#include <hyprland/src/helpers/MiscFunctions.hpp>
#include <hyprland/src/managers/EventManager.hpp>
#include <hyprland/src/protocols/XDGDialog.hpp>
#include <hyprland/src/protocols/XDGShell.hpp>
#include <hyprland/src/xwayland/XSurface.hpp>
#include <hyprland/src/managers/XWaylandManager.hpp>
#endif

#include "focus_reason.hpp"

#include <cstdint>
#include <format>
#include <functional>
#include <optional>
#include <string>

#if OMARCHY_CANVAS_HYPRLAND_MINOR >= 57
#define HC_PASS_ARGS Render::CRenderContext& ctx
#define HC_PASS_BIND_CTX
#else
#define HC_PASS_ARGS
#define HC_PASS_BIND_CTX auto& ctx = Render::CRenderContext::current();
#ifndef LOG
#define LOG(level, fmt, ...) Log::logger->log(level, fmt __VA_OPT__(, ) __VA_ARGS__)
#endif
namespace Input {
  using ModifierMask = uint32_t;
  inline constexpr uint32_t HL_MODIFIER_SHIFT = ::HL_MODIFIER_SHIFT, HL_MODIFIER_CTRL = ::HL_MODIFIER_CTRL,
                            HL_MODIFIER_ALT = ::HL_MODIFIER_ALT, HL_MODIFIER_META = ::HL_MODIFIER_META;
}
#endif

namespace hc {

#if OMARCHY_CANVAS_HYPRLAND_MINOR >= 57
using Workspace = ::Workspace::CHLWorkspace;
using CommandHandle = SP<IPC::Socket1::SCommand>;
inline bool mapped(const PHLWINDOW& w) { return w->mapped(); }
inline bool isFloating(const PHLWINDOW& w) { return w->isFloating(); }
inline bool isX11(const PHLWINDOW& w) { return w->backend().isX11(); }
inline Vector2D geometryPos(const PHLWINDOW& w) { return w->backend().geometry().box.pos(); }
inline Vector2D geometrySize(const PHLWINDOW& w) { return w->backend().geometry().box.size(); }
inline double surfaceScale(const PHLWINDOW& w) { return w->backend().surfaceScale(); }
inline bool unmanagedLike(const PHLWINDOW& w) {
  const auto t = w->backend().traits();
  return t.overrideRedirect || t.modal || t.transient;
}
// A Wayland window with a modal dialog open on it, which general:modal_parent_blocking keeps from
// taking focus (CFocusState::fullWindowFocus's own test).
inline bool waylandModalParent(const PHLWINDOW& w) {
  return !w->backend().isX11() && w->backend().traits().hasModalChild;
}
inline void close(const PHLWINDOW& w) { w->backend().close(); }
inline uint32_t x11ID(const PHLWINDOW& w) { return static_cast<uint32_t>(w->backend().clientID().id); }
inline std::string title(const PHLWINDOW& w) { return w->metadata().title(); }
inline std::string appID(const PHLWINDOW& w) { return w->metadata().appID(); }
inline uint64_t stableID(const PHLWINDOW& w) { return w->metadata().stableID(); }
inline void updateDecorations(const PHLWINDOW& w) { w->presentation().updateDecorations(); }
inline bool pinned(const PHLWINDOW& w) { return static_cast<bool>(w->m_state & Desktop::View::WINDOW_STATE_PINNED); }
// Floats by its own nature, before any window rule (Hyprland's suggestsFloat: a parent, a fixed
// size, an X11 dialog type), or is modal, transient or override-redirect.
inline bool floatsByNature(const PHLWINDOW& w) { return w->suggestsFloat() || unmanagedLike(w); }
// Tiled after all, before Hyprland hands the window to the layout (between window.openEarly and
// CLayoutManager::newTarget): what a `float = false` window rule does there.
inline void tileAtOpen(const PHLWINDOW& w) { w->windowTarget()->setFloatingInitial(false); }
// floatsByNature as the window's first commit sees it, before it maps (its pending state).
inline bool floatsByNatureAtCommit(const PHLWINDOW& w) { return w->suggestsFloat(true) || unmanagedLike(w); }
// The size a window's first configure asks for, sent before it maps (CWindow::commitWindow).
inline void configureInitialSize(const PHLWINDOW& w, const Vector2D& size) {
  w->backend().configure(CBox{{}, size}, w->m_monitor.lock());
}
inline bool exclusiveKeyboardLayer() { return !g_pInputManager->m_exclusiveKeyboardLSes.empty(); }
template <class WS> std::optional<uint32_t> numberedID(const WS& ws) { return ws->numberedID(); }
template <class WS> auto space(const WS& ws) { return ws->space(); }
template <class WS> bool isSpecial(const WS& ws) { return ws->type() == ::Workspace::eWorkspaceType::SPECIAL; }
template <class WS> void changeID(const WS& ws, uint32_t id) { ws->changeID(::Workspace::SWorkspaceNumberedID{id}); }
inline void addPass(Render::CRenderContext& ctx, UP<IPassElement>&& e) { g_pHyprRenderer->addPassElement(ctx, std::move(e)); }
inline auto& mainPass() { return g_pHyprRenderer->context().m_pass; }
template <class... A> void renderTexture(Render::CRenderContext& ctx, A&&... a) { Render::GL::g_pHyprOpenGL->renderTexture(ctx, std::forward<A>(a)...); }
template <class... A> void renderBorder(Render::CRenderContext& ctx, A&&... a) { Render::GL::g_pHyprOpenGL->renderBorder(ctx, std::forward<A>(a)...); }
using RenderStageEvent = Event::SRenderStageEvent;
inline auto listenRenderStage(std::function<void(const RenderStageEvent&)> fn) {
  return Event::bus()->m_events.render.stage.listen([fn](Event::SRenderStageEvent e) { fn(e); });
}
inline auto& workspaceCreated() { return Event::bus()->m_events.workspace.createdLate; }
inline pid_t pid(const PHLWINDOW& w) { return w->backend().pid(); }
inline PHLWINDOW parent(const PHLWINDOW& w) { return w->backend().parent(); }
inline bool overrideRedirect(const PHLWINDOW& w) { return w->backend().traits().overrideRedirect; }
inline void setNoInitialFocus(const PHLWINDOW& w, bool on) {
  if (on)
    w->m_state |= Desktop::View::WINDOW_STATE_NO_INITIAL_FOCUS;
  else
    w->m_state &= ~Desktop::View::WINDOW_STATE_NO_INITIAL_FOCUS;
}
inline void refreshDecorationValues(const PHLWINDOW& w) { w->presentation().refreshValues(); }
inline SP<Desktop::View::CPopup> popupHead(const PHLWINDOW& w) { return w->popupHead(); }
inline bool mapped(const SP<Desktop::View::CPopup>& p) { return p->mapped(); }
template <class WS> std::string workspaceName(const WS& ws) { return ws->addressableName(); }
inline void postWindowMoved(const PHLWINDOW& w, const PHLWORKSPACE& ws) {
  if (!IPC::Socket2::sock()) return;
  const auto addr = std::format("{:x}", reinterpret_cast<uintptr_t>(w.get()));
  IPC::Socket2::sock()->postEvent({.event = "movewindow", .data = std::format("{},{}", addr, ws->addressableName())});
  IPC::Socket2::sock()->postEvent(
      {.event = "movewindowv2", .data = std::format("{},{},{}", addr, ws->addressableName(), ws->displayName())});
}
// An event of our own on Hyprland's event socket (socket2): `EVENT>>DATA`.
inline void postEvent(const std::string& event, const std::string& data) {
  if (auto& socket = IPC::Socket2::sock()) socket->postEvent({.event = event, .data = data});
}
inline PHLWORKSPACE createNumberedWorkspace(uint32_t id, const PHLMONITOR& on) {
  if (!on || !State::workspaceState() || !State::Workspace::resolver()) return nullptr;
  const auto target = State::Workspace::resolver()->getWorkspaceTargetFromString(std::to_string(id));
  return target.valid() ? State::workspaceState()->create(target, on, false) : nullptr;
}
inline void workspaceReady(const PHLWORKSPACE& ws) { ws->ready(); }
inline bool focusReasonIn(Desktop::eFocusReason reason, std::initializer_list<Desktop::eFocusReason> set) {
  return omarchy::canvas::focusReasonIn(reason, set, /*bit_flags=*/true);
}
#else
using Workspace = ::CWorkspace;
using CommandHandle = SP<SHyprCtlCommand>;
inline bool mapped(const PHLWINDOW& w) { return w->m_isMapped; }
inline bool isFloating(const PHLWINDOW& w) { return w->m_isFloating; }
inline bool isX11(const PHLWINDOW& w) { return w->m_isX11; }
inline Vector2D geometryPos(const PHLWINDOW& w) {
  return !w->m_isX11 && w->m_xdgSurface ? w->m_xdgSurface->m_current.geometry.pos() : Vector2D{};
}
inline Vector2D geometrySize(const PHLWINDOW& w) {
  return !w->m_isX11 && w->m_xdgSurface ? w->m_xdgSurface->m_current.geometry.size() : Vector2D{};
}
inline double surfaceScale(const PHLWINDOW& w) { return w->m_X11SurfaceScaledBy; }
// 0.57's backend traits, from the same fields: override-redirect, modal (an X11 hint or an
// xdg-dialog), transient (an X11 hint or an xdg parent).
inline bool unmanagedLike(const PHLWINDOW& w) {
  if (w->m_isX11) {
    const auto x = w->m_xwaylandSurface.lock();
    return x && (x->m_overrideRedirect || x->m_modal || x->m_transient);
  }
  const auto tl = w->m_xdgSurface ? w->m_xdgSurface->m_toplevel.lock() : nullptr;
  return tl && ((tl->m_dialog && tl->m_dialog->modal) || tl->m_parent);
}
inline bool waylandModalParent(const PHLWINDOW& w) {
  return w->m_xdgSurface && w->m_xdgSurface->m_toplevel && w->m_xdgSurface->m_toplevel->anyChildModal();
}
inline void close(const PHLWINDOW& w) { w->sendClose(); }
inline uint32_t x11ID(const PHLWINDOW& w) { return w->m_xwaylandSurface ? w->m_xwaylandSurface->m_xID : 0; }
inline std::string title(const PHLWINDOW& w) { return w->m_title; }
inline std::string appID(const PHLWINDOW& w) { return w->m_class; }
inline uint64_t stableID(const PHLWINDOW& w) { return w->m_stableID; }
inline void updateDecorations(const PHLWINDOW& w) { w->updateWindowDecos(); }
inline bool pinned(const PHLWINDOW& w) { return w->m_pinned; }
// m_requestsFloat is what CHyprXWaylandManager::shouldBeFloated said as the window mapped.
inline bool floatsByNature(const PHLWINDOW& w) { return w->m_requestsFloat || unmanagedLike(w); }
inline void tileAtOpen(const PHLWINDOW& w) { w->m_isFloating = false; }
inline bool floatsByNatureAtCommit(const PHLWINDOW& w) {
  return g_pXWaylandManager->shouldBeFloated(w, true) || unmanagedLike(w);
}
inline void configureInitialSize(const PHLWINDOW& w, const Vector2D& size) {
  if (!w->m_isX11 && w->m_xdgSurface && w->m_xdgSurface->m_toplevel) w->m_xdgSurface->m_toplevel->setSize(size);
}
inline bool exclusiveKeyboardLayer() { return !g_pInputManager->m_exclusiveLSes.empty(); }
template <class WS> std::optional<uint32_t> numberedID(const WS& ws) {
  return ws && ws->m_id > 0 && !ws->m_isSpecialWorkspace ? std::optional<uint32_t>(ws->m_id) : std::nullopt;
}
template <class WS> auto space(const WS& ws) { return ws->m_space; }
template <class WS> bool isSpecial(const WS& ws) { return ws->m_isSpecialWorkspace; }
template <class WS> void changeID(const WS& ws, uint32_t id) {
  if (!id || !numberedID(ws)) return;  // as 0.57's changeID: no 0, and only a numbered workspace
  ws->changeID(id);
}
inline void addPass(Render::CRenderContext&, UP<IPassElement>&& e) { g_pHyprRenderer->addPassElement(std::move(e)); }
inline auto& mainPass() { return g_pHyprRenderer->m_renderPass; }
template <class... A> void renderTexture(Render::CRenderContext&, A&&... a) { Render::GL::g_pHyprOpenGL->renderTexture(std::forward<A>(a)...); }
template <class... A> void renderBorder(Render::CRenderContext&, A&&... a) { Render::GL::g_pHyprOpenGL->renderBorder(std::forward<A>(a)...); }
// 0.56's render.stage carries only the stage. RENDER_PRE and RENDER_POST come outside
// begin()/end(), so they get no context. The monitor is the one render.pre last named, which is
// right for the stages renderMonitor emits; stages from a snapshot or screenshare render carry the
// last monitor renderMonitor drew instead. The render.pre listener lives until the .so unloads.
struct RenderStageEvent {
  eRenderStage stage;
  PHLMONITOR monitor;
  std::optional<std::reference_wrapper<Render::CRenderContext>> context;
};
inline PHLMONITORREF& renderingMonitor() { static PHLMONITORREF m; return m; }
inline auto listenRenderStage(std::function<void(const RenderStageEvent&)> fn) {
  static auto pre = Event::bus()->m_events.render.pre.listen([](PHLMONITOR m) { renderingMonitor() = m; });
  return Event::bus()->m_events.render.stage.listen([fn](eRenderStage s) {
    RenderStageEvent e{s, renderingMonitor().lock(), std::nullopt};
    if (s != RENDER_PRE && s != RENDER_POST) e.context = std::ref(Render::CRenderContext::current());
    fn(e);
  });
}
inline auto& workspaceCreated() { return Event::bus()->m_events.workspace.created; }
inline pid_t pid(const PHLWINDOW& w) { return w->getPID(); }
// 0.56's parent() is 0.57's backend parent: the X11 transient-for, or the xdg parent (an
// xdg-foreign one included), only while it is mapped.
inline PHLWINDOW parent(const PHLWINDOW& w) { return w->parent(); }
inline bool overrideRedirect(const PHLWINDOW& w) { return w->isX11OverrideRedirect(); }
inline void setNoInitialFocus(const PHLWINDOW& w, bool on) { w->m_noInitialFocus = on; }
// 0.57's refreshValues: border colours, opacity and dim from the window's rules, then decorations.
inline void refreshDecorationValues(const PHLWINDOW& w) { w->updateDecorationValues(); }
inline SP<Desktop::View::CPopup> popupHead(const PHLWINDOW& w) { return w->m_popupHead; }
inline bool mapped(const SP<Desktop::View::CPopup>& p) { return p->m_mapped; }
template <class WS> std::string workspaceName(const WS& ws) { return ws->m_name; }
// What CWindow::moveToWorkspace tells event-driven clients, in each version's own format: 0.56's
// movewindowv2 is id,name, 0.57's addressable name,display name.
inline void postWindowMoved(const PHLWINDOW& w, const PHLWORKSPACE& ws) {
  if (!g_pEventManager) return;
  const auto addr = std::format("{:x}", reinterpret_cast<uintptr_t>(w.get()));
  g_pEventManager->postEvent(SHyprIPCEvent{.event = "movewindow", .data = std::format("{},{}", addr, ws->m_name)});
  g_pEventManager->postEvent(
      SHyprIPCEvent{.event = "movewindowv2", .data = std::format("{},{},{}", addr, ws->m_id, ws->m_name)});
}
// An event of our own on Hyprland's event socket (socket2): `EVENT>>DATA`.
inline void postEvent(const std::string& event, const std::string& data) {
  if (g_pEventManager) g_pEventManager->postEvent(SHyprIPCEvent{.event = event, .data = data});
}
// Numbered workspace `id`, made the way a window rule's workspace is (CWindow::mapWindow): on its
// bound monitor if a workspace rule gives one, else on `on`. 0.57 resolves a workspace target and
// waits for workspaceReady once the window is on it; 0.56 names it by id and announces it at once.
inline PHLWORKSPACE createNumberedWorkspace(uint32_t id, const PHLMONITOR& on) {
  if (!on || !State::workspaceState()) return nullptr;
  const auto target = getWorkspaceIDNameFromString(std::to_string(id));
  if (target.id == WORKSPACE_INVALID) return nullptr;
  return State::workspaceState()->create(target.id, on->m_id, target.name, false);
}
// 0.56 announces a workspace as it makes it (workspace.created, which workspaceCreated() is).
inline void workspaceReady(const PHLWORKSPACE&) {}
// 0.56's eFocusReason is a plain numbered enum, not bit flags: a reason is in a set only if it
// equals one of its entries. 0.56 has one CLICK where 0.57 also has CLICK_DOWN and CLICK_UP.
inline bool focusReasonIn(Desktop::eFocusReason reason, std::initializer_list<Desktop::eFocusReason> set) {
  return omarchy::canvas::focusReasonIn(reason, set, /*bit_flags=*/false);
}
#endif

}  // namespace hc
