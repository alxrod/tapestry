// SPDX-License-Identifier: MIT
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

std::optional<CardFit> windowFitInCard(PHLWINDOW w, const holodesk::canvas::Bounds& content) {
  if (!w || !w->wlSurface()) return std::nullopt;
  const auto root = w->wlSurface()->resource();
  if (!root || !root->good()) return std::nullopt;
  const double unit_scale = w->backend().isX11() ? w->backend().surfaceScale() : 1.0;
  // Fit the window geometry (the app's own content box, without client-side shadow margins).
  const Vector2D geom_size =
      w->backend().isX11() ? Vector2D{} : w->backend().geometry().box.size();
  const double root_w = geom_size.x >= 1 ? geom_size.x : root->m_current.size.x / unit_scale;
  const double root_h = geom_size.y >= 1 ? geom_size.y : root->m_current.size.y / unit_scale;
  // Fill the card (cover, clipped to the content box). Map asks each window for its card's
  // shape, so once the app commits that size this is an exact fit; until then, or for an app
  // that refuses the size, the edge is cropped instead of leaving bare card behind it.
  // The card is the window's shape less the same inset on every side, so a short or narrow window
  // is up to about 10% off it. Within 15%, the window is stretched to fit exactly (hard to see at
  // Map size), so its rounded corners are the card's: Hyprland rounds a window's own outline, which
  // a crop would cut square. Further off (mid-resize, or an app refusing its size), it is cropped.
  return fitWindowInCard(content, root_w, root_h);
}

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
  const auto fit = windowFitInCard(w, content);
  if (!fit) return;
  const double scale_x = fit->scale_x, scale_y = fit->scale_y;

  const Vector2D root_global{mon->m_position.x + content.x - geom.x * scale_x,
                             mon->m_position.y + content.y - geom.y * scale_y};

  // The window's corners, as the card's (canvas_rounding.hpp). Only the main surface is rounded:
  // subsurfaces and popups sit inside it.
  static auto PROUNDINGPOWER = CConfigValue<Config::FLOAT>("decoration:rounding_power");
  const double radius = std::min({canvasCornerRadius(), content.width / 2.0, content.height / 2.0});
  const int round_px = std::max(0, static_cast<int>(std::llround(radius * mon->m_scale)));

  // The card's title bar sits on the window, so only its bottom corners are the card's: rounding
  // the top two as well cut a notch into the window under the bar. Hyprland rounds all four corners
  // or none, so the main surface goes in two strips that don't overlap (a translucent card would
  // show the seam twice): the top square, and the bottom `round_px` rounded.
  CBox square_clip = clip_px, round_clip{};
  if (round_px > 0 && clip_px.h > round_px) {
    square_clip.h = clip_px.h - round_px;
    round_clip = {clip_px.x, clip_px.y + square_clip.h, clip_px.w, static_cast<double>(round_px)};
  }

  const auto now = Time::steadyNow();
  root->breadthfirst(
      [&](SP<CWLSurfaceResource> surf, const Vector2D& offset, void*) {
        if (!surf || !surf->good() || !surf->m_current.texture) return;
        if (surf->m_current.size.x < 1 || surf->m_current.size.y < 1) return;

        // `round` false draws it square but keeps `rounding` set: Hyprland still leaves the
        // corners out of the surface's opaque region, so what's under the rounded strip's
        // corners is drawn (the opaque region ignores the clip).
        const auto emit = [&](const CBox& clip, int rounding, bool round) {
          CSurfacePassElement::SRenderData data;
          data.pMonitor = mon;
          data.pWindow = nullptr;  // prevents calculateUVForSurface RATIO < 1 cropping (R13')
          data.surface = surf;
          data.texture = surf->m_current.texture;
          data.pos = root_global + Vector2D{offset.x * scale_x, offset.y * scale_y} / unit_scale;
          data.w = surf->m_current.size.x * scale_x / unit_scale;
          data.h = surf->m_current.size.y * scale_y / unit_scale;
          data.mainSurface = true;       // honors scaled w/h on subsurfaces too (SurfacePassElement.cpp:30)
          data.squishOversized = false;  // keep our scale inside clipBox
          data.alpha = static_cast<float>(std::clamp(card.opacity, 0.0, 1.0));
          data.clipBox = clip;
          data.dontRound = !round || rounding <= 0;
          data.rounding = std::max(0, rounding);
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
        };
        if (surf != root || round_px <= 0) {
          emit(clip_px, 0, false);
        } else if (round_clip.empty()) {  // a card no taller than its corners
          emit(clip_px, round_px, true);
        } else {
          emit(square_clip, round_px, false);
          emit(round_clip, round_px, true);
        }

        if (send_frame_callbacks && !ctx.m_blockSurfaceFeedback && surf->good()) {
          surf->frame(now);
        }
      },
      nullptr);
}

}  // namespace omarchy::canvas
