// SPDX-License-Identifier: BSD-3-Clause
// Zero-draw-hook stock CSurfacePassElement Map card renderer (R13').

#include "render_native.hpp"
#include "canvas_rounding.hpp"

#include <hyprland/src/config/ConfigValue.hpp>
#include <hyprland/src/desktop/view/WLSurface.hpp>
#include <hyprland/src/protocols/core/Compositor.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/render/pass/SurfacePassElement.hpp>
#include <hyprutils/utils/ScopeGuard.hpp>

#include <algorithm>
#include <cmath>

namespace omarchy::canvas {

void renderNativeCardSurface(Render::CRenderContext& ctx, PHLMONITOR mon, PHLWINDOW w,
                             const holodesk::canvas::PresentedCard& card,
                             const holodesk::canvas::Bounds& draw_box_local,
                             bool send_frame_callbacks) {
  if (!mon || !w || !w->wlSurface()) return;
  const auto root = w->wlSurface()->resource();
  if (!root || !root->good() || !root->m_current.texture) return;

  const auto& content = card.hits.content;
  if (content.width <= 0.0 || content.height <= 0.0) return;

  // Clip content strictly to card content bounds intersected with monitor working area.
  const double cx1 = std::max(content.x, draw_box_local.x);
  const double cy1 = std::max(content.y, draw_box_local.y);
  const double cx2 = std::min(content.right(), draw_box_local.right());
  const double cy2 = std::min(content.bottom(), draw_box_local.bottom());
  if (cx2 <= cx1 || cy2 <= cy1) return;

  CBox clip_px{cx1, cy1, cx2 - cx1, cy2 - cy1};
  clip_px.scale(mon->m_scale).round();
  if (clip_px.w <= 0 || clip_px.h <= 0) return;

  const Vector2D geom = w->backend().isX11() ? Vector2D{} : w->backend().geometry().box.pos();
  const double unit_scale = w->backend().isX11() ? w->backend().surfaceScale() : 1.0;
  // Fit the window geometry (the app's own content box, without client-side shadow margins).
  const Vector2D geom_size =
      w->backend().isX11() ? Vector2D{} : w->backend().geometry().box.size();
  const double root_w =
      std::max(1.0, geom_size.x >= 1 ? geom_size.x : root->m_current.size.x / unit_scale);
  const double root_h =
      std::max(1.0, geom_size.y >= 1 ? geom_size.y : root->m_current.size.y / unit_scale);
  // Fill the card (cover, clipped to the content box). Map asks each window for its card's
  // shape, so once the app commits that size this is an exact fit; until then, or for an app
  // that refuses the size, the edge is cropped instead of leaving bare card behind it.
  const double sx = content.width / root_w;
  const double sy = content.height / root_h;
  const double scale = std::max(sx, sy);

  const Vector2D root_global{mon->m_position.x + content.x - geom.x * scale,
                             mon->m_position.y + content.y - geom.y * scale};

  // The window's corners, as the card's (canvas_rounding.hpp). Only the main surface is rounded:
  // subsurfaces and popups sit inside it.
  static auto PROUNDINGPOWER = CConfigValue<Config::FLOAT>("decoration:rounding_power");
  const double radius = std::min({canvasCornerRadius(), content.width / 2.0, content.height / 2.0});
  const int round_px = std::max(0, static_cast<int>(std::llround(radius * mon->m_scale)));

  const auto now = Time::steadyNow();
  root->breadthfirst(
      [&](SP<CWLSurfaceResource> surf, const Vector2D& offset, void*) {
        if (!surf || !surf->good() || !surf->m_current.texture) return;
        if (surf->m_current.size.x < 1 || surf->m_current.size.y < 1) return;

        CSurfacePassElement::SRenderData data;
        data.pMonitor = mon;
        data.pWindow = nullptr;  // prevents calculateUVForSurface RATIO < 1 cropping (R13')
        data.surface = surf;
        data.texture = surf->m_current.texture;
        data.pos = root_global + (offset / unit_scale) * scale;
        data.w = surf->m_current.size.x * scale / unit_scale;
        data.h = surf->m_current.size.y * scale / unit_scale;
        data.mainSurface = true;       // honors scaled w/h on subsurfaces too (SurfacePassElement.cpp:30)
        data.squishOversized = false;  // preserve aspect inside clipBox
        data.alpha = static_cast<float>(std::clamp(card.opacity, 0.0, 1.0));
        data.clipBox = clip_px;
        data.dontRound = surf != root || round_px <= 0;
        data.rounding = surf == root ? round_px : 0;
        data.roundingPower = static_cast<float>(*PROUNDINGPOWER);

        auto elem = makeUnique<CSurfacePassElement>(data);
        // 4-line RAII guard: pre-populate m_cachedTexBox with m_fillIgnoreSmall=true so
        // fixed-size / small() apps never blow out of their scaled Map card (0 draw hooks!).
        if (auto hl = Desktop::View::CWLSurface::fromResource(surf)) {
          const bool prev_ignore = hl->m_fillIgnoreSmall;
          hl->m_fillIgnoreSmall = true;
          Hyprutils::Utils::CScopeGuard restore(
              [&]() { hl->m_fillIgnoreSmall = prev_ignore; });
          (void)elem->getTexBox();
        }
        g_pHyprRenderer->addPassElement(ctx, std::move(elem));

        if (send_frame_callbacks && !ctx.m_blockSurfaceFeedback && surf->good()) {
          surf->frame(now);
        }
      },
      nullptr);
}

}  // namespace omarchy::canvas
