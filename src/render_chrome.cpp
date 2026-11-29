// SPDX-License-Identifier: BSD-3-Clause
// Map-only 9 KB 1-tile GL_REPEAT scrolling dotted ground + native Omarchy chrome (R12'', R14').

#include "render_chrome.hpp"
#include "chrome_layout.hpp"
#include "dot_ground.hpp"

#include <cairo/cairo.h>
#include <hyprland/src/config/ConfigValue.hpp>
#include <hyprland/src/config/shared/complex/ComplexDataTypes.hpp>
#include <hyprland/src/render/OpenGL.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/render/pass/PassElement.hpp>
#include <hyprland/src/render/pass/RectPassElement.hpp>
#include <hyprland/src/render/pass/TexPassElement.hpp>
#include <hyprutils/utils/ScopeGuard.hpp>

#include <algorithm>
#include <cmath>
#include <list>
#include <string>
#include <tuple>
#include <unordered_map>

namespace omarchy::canvas {

namespace {

CHyprColor rgbaToHyprColor(uint32_t rgba, float alpha_mul = 1.0f) noexcept {
  const float r = static_cast<float>((rgba >> 24) & 0xFFu) / 255.0f;
  const float g = static_cast<float>((rgba >> 16) & 0xFFu) / 255.0f;
  const float b = static_cast<float>((rgba >> 8) & 0xFFu) / 255.0f;
  const float a = (static_cast<float>(rgba & 0xFFu) / 255.0f) * alpha_mul;
  return CHyprColor{r, g, b, a};
}

CBox toMonitorPxBox(const holodesk::canvas::Bounds& local_dip, double scale) noexcept {
  CBox b{local_dip.x, local_dip.y, local_dip.width, local_dip.height};
  b.scale(scale).round();
  return b;
}

// 9 KB 1-tile GL_REPEAT dot-grid cache (rebuilt only on tile_px / color / radius change).
struct DotTileCache {
  int tile_px = 0;
  uint32_t desk_rgba = 0;
  uint32_t dot_rgba = 0;
  int solid_milli = 0;
  int fade_milli = 0;
  SP<Render::ITexture> tex;

  SP<Render::ITexture> getOrBuild(const DotGroundParams& p, uint32_t desk, uint32_t dot) {
    const int s_m = static_cast<int>(std::llround(p.dot_solid_px * 1000.0));
    const int f_m = static_cast<int>(std::llround(p.dot_fade_px * 1000.0));
    if (tex && tile_px == p.tile_px && desk_rgba == desk && dot_rgba == dot &&
        solid_milli == s_m && fade_milli == f_m) {
      return tex;
    }

    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, p.tile_px, p.tile_px);
    if (!surf || cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS) {
      if (surf) cairo_surface_destroy(surf);
      return nullptr;
    }
    cairo_t* cr = cairo_create(surf);

    // Fill opaque desk color (#121110 default).
    const double dr = static_cast<double>((desk >> 24) & 0xFFu) / 255.0;
    const double dg = static_cast<double>((desk >> 16) & 0xFFu) / 255.0;
    const double db = static_cast<double>((desk >> 8) & 0xFFu) / 255.0;
    cairo_set_source_rgb(cr, dr, dg, db);
    cairo_paint(cr);

    // Paint single centered radial dot (#2f2b28 default, 0.75/1.25 DIP scaled radii).
    const double center = static_cast<double>(p.tile_px) * 0.5;
    const double r_solid = std::max(0.25, p.dot_solid_px);
    const double r_fade = std::max(r_solid + 0.25, p.dot_fade_px);
    const double mr = static_cast<double>((dot >> 24) & 0xFFu) / 255.0;
    const double mg = static_cast<double>((dot >> 16) & 0xFFu) / 255.0;
    const double mb = static_cast<double>((dot >> 8) & 0xFFu) / 255.0;
    const double ma = static_cast<double>(dot & 0xFFu) / 255.0;

    cairo_pattern_t* pat = cairo_pattern_create_radial(center, center, 0.0, center, center, r_fade);
    cairo_pattern_add_color_stop_rgba(pat, 0.0, mr, mg, mb, ma);
    cairo_pattern_add_color_stop_rgba(pat, std::clamp(r_solid / r_fade, 0.0, 1.0), mr, mg, mb, ma);
    cairo_pattern_add_color_stop_rgba(pat, 1.0, mr, mg, mb, 0.0);
    cairo_set_source(cr, pat);
    cairo_paint(cr);
    cairo_pattern_destroy(pat);
    cairo_destroy(cr);
    cairo_surface_flush(surf);

    tex = g_pHyprRenderer ? g_pHyprRenderer->createTexture(surf) : nullptr;
    cairo_surface_destroy(surf);
    tile_px = p.tile_px;
    desk_rgba = desk;
    dot_rgba = dot;
    solid_milli = s_m;
    fade_milli = f_m;
    return tex;
  }

  void clear() noexcept {
    tex.reset();
    tile_px = 0;
  }
};

DotTileCache g_dot_cache;

// Custom pass element for the 1-tile GL_REPEAT dotted ground (R12'').
// Overrides BOTH boundingBox(ctx) and opaqueRegion(ctx) so Pass.cpp:55-59 culls occluded wallpaper.
class CDotGroundPassElement final : public IPassElement {
 public:
  struct SData {
    SP<Render::ITexture> tex;
    CBox logical_box;  // monitor-local logical coords (for boundingBox & opaqueRegion)
    CBox pixel_box;    // monitor-local physical pixels (for renderTexture)
    Vector2D uv_tl;
    Vector2D uv_br;
  };

  explicit CDotGroundPassElement(SData data) : m_data(std::move(data)) {}
  ~CDotGroundPassElement() override = default;

  std::vector<UP<IPassElement>> draw(Render::CRenderContext& ctx) override {
    if (!m_data.tex || !Render::GL::g_pHyprOpenGL) return {};
    Render::GL::CHyprOpenGLImpl::STextureRenderData rd;
    rd.allowCustomUV = true;
    rd.wrapX = WRAP_REPEAT;
    rd.wrapY = WRAP_REPEAT;
    rd.primarySurfaceUVTopLeft = m_data.uv_tl;
    rd.primarySurfaceUVBottomRight = m_data.uv_br;
    rd.a = 1.0f;
    Render::GL::g_pHyprOpenGL->renderTexture(ctx, m_data.tex, m_data.pixel_box, rd);
    return {};
  }

  bool needsLiveBlur(Render::CRenderContext&) override { return false; }
  bool needsPrecomputeBlur(Render::CRenderContext&) override { return false; }
  const char* passName() override { return "CDotGroundPassElement"; }
  ePassElementType type() override { return EK_CUSTOM; }

  std::optional<CBox> boundingBox(Render::CRenderContext&) override { return m_data.logical_box; }
  CRegion opaqueRegion(Render::CRenderContext&) override { return CRegion{m_data.logical_box}; }

 private:
  SData m_data;
};

// Custom clipped border pass element (R14'): wraps g_pHyprOpenGL->renderBorder with a scoped
// ctx.m_data.clipBox since stock CBorderPassElement has no clipBox field.
class CClippedBorderPassElement final : public IPassElement {
 public:
  struct SData {
    CBox logical_box;
    CBox pixel_box;
    CBox clip_px;
    Config::CGradientValueData grad;
    int border_size = 2;
    int round = 0;
    float alpha = 1.0f;
  };

  explicit CClippedBorderPassElement(SData data) : m_data(std::move(data)) {}
  ~CClippedBorderPassElement() override = default;

  std::vector<UP<IPassElement>> draw(Render::CRenderContext& ctx) override {
    if (!Render::GL::g_pHyprOpenGL) return {};
    const CBox saved_clip = ctx.m_data.clipBox;
    ctx.m_data.clipBox = m_data.clip_px;
    Hyprutils::Utils::CScopeGuard restore([&]() { ctx.m_data.clipBox = saved_clip; });

    Render::GL::CHyprOpenGLImpl::SBorderRenderData bd;
    bd.borderSize = m_data.border_size;
    bd.round = m_data.round;
    bd.a = m_data.alpha;
    Render::GL::g_pHyprOpenGL->renderBorder(ctx, m_data.pixel_box, m_data.grad, bd);
    return {};
  }

  bool needsLiveBlur(Render::CRenderContext&) override { return false; }
  bool needsPrecomputeBlur(Render::CRenderContext&) override { return false; }
  const char* passName() override { return "CClippedBorderPassElement"; }
  ePassElementType type() override { return EK_CUSTOM; }
  std::optional<CBox> boundingBox(Render::CRenderContext&) override { return m_data.logical_box; }

 private:
  SData m_data;
};

// Bounded LRU cache for IHyprRenderer::renderText (pixel-scaled pt & 16 px bucketed maxWidth, R14').
struct TextCacheKey {
  std::string text;
  uint32_t rgba = 0;
  int pt_px = 0;
  int max_w_px = 0;

  bool operator==(const TextCacheKey&) const = default;
};

struct TextCacheKeyHash {
  size_t operator()(const TextCacheKey& k) const noexcept {
    size_t h = std::hash<std::string>{}(k.text);
    h ^= std::hash<uint32_t>{}(k.rgba) + 0x9e3779b9u + (h << 6) + (h >> 2);
    h ^= std::hash<int>{}(k.pt_px) + 0x9e3779b9u + (h << 6) + (h >> 2);
    h ^= std::hash<int>{}(k.max_w_px) + 0x9e3779b9u + (h << 6) + (h >> 2);
    return h;
  }
};

class RenderTextLru {
 public:
  static constexpr size_t kMaxEntries = 128;

  SP<Render::ITexture> get(const std::string& text, uint32_t rgba, int pt_px, int max_w_px) {
    if (text.empty() || pt_px <= 0 || max_w_px <= 0 || !g_pHyprRenderer) return nullptr;
    TextCacheKey key{text, rgba, pt_px, max_w_px};
    if (const auto it = map_.find(key); it != map_.end()) {
      order_.splice(order_.begin(), order_, it->second);
      return it->second->second;
    }
    auto tex = g_pHyprRenderer->renderText(text, rgbaToHyprColor(rgba), pt_px, false, "monospace",
                                           max_w_px, 400);
    if (!tex) return nullptr;
    order_.emplace_front(key, tex);
    map_[key] = order_.begin();
    while (order_.size() > kMaxEntries) {
      map_.erase(order_.back().first);
      order_.pop_back();
    }
    return tex;
  }

  void clear() noexcept {
    map_.clear();
    order_.clear();
  }

 private:
  using Entry = std::pair<TextCacheKey, SP<Render::ITexture>>;
  std::list<Entry> order_;
  std::unordered_map<TextCacheKey, std::list<Entry>::iterator, TextCacheKeyHash> map_;
};

RenderTextLru g_text_lru;

void emitRect(Render::CRenderContext& ctx, const holodesk::canvas::Bounds& local_dip,
              const CBox& clip_px, double scale, const CHyprColor& color, int round_px = 0) {
  if (local_dip.width <= 0.0 || local_dip.height <= 0.0) return;
  CRectPassElement::SRectData rd;
  rd.box = toMonitorPxBox(local_dip, scale);
  rd.color = color;
  rd.round = round_px;
  rd.clipBox = clip_px;
  g_pHyprRenderer->addPassElement(ctx, makeUnique<CRectPassElement>(rd));
}

void emitText(Render::CRenderContext& ctx, const std::string& text,
              const holodesk::canvas::Bounds& target_local, const CBox& clip_px, double scale,
              uint32_t rgba, int logical_pt, bool center_x) {
  if (text.empty() || target_local.width <= 4.0 || target_local.height <= 4.0) return;
  const int pt_px = std::max(6, static_cast<int>(std::llround(logical_pt * scale)));
  const int max_w_px = quantizeTextMaxWidthPx(target_local.width, scale);
  if (max_w_px <= 0) return;
  auto tex = g_text_lru.get(text, rgba, pt_px, max_w_px);
  if (!tex || tex->m_size.x <= 0 || tex->m_size.y <= 0) return;

  const CBox area_px = toMonitorPxBox(target_local, scale);
  const double tx = center_x ? (area_px.x + std::max(0.0, (area_px.w - tex->m_size.x) * 0.5))
                             : area_px.x;
  const double ty = area_px.y + std::max(0.0, (area_px.h - tex->m_size.y) * 0.5);

  CTexPassElement::SRenderData td;
  td.tex = tex;
  td.box = CBox{tx, ty, tex->m_size.x, tex->m_size.y};
  td.a = 1.0f;
  td.clipRegion = CRegion{clip_px};
  g_pHyprRenderer->addPassElement(ctx, makeUnique<CTexPassElement>(td));
}

}  // namespace

void renderDotGroundPass(Render::CRenderContext& ctx, PHLMONITOR mon, const MonitorMapFrame& frame,
                         const CanvasTheme& theme) {
  if (!mon || !g_pHyprRenderer) return;
  const auto params = computeDotGround(frame.map_viewport, frame.draw_box, frame.camera_x,
                                       frame.camera_y, mon->m_scale);
  auto tex = g_dot_cache.getOrBuild(params, theme.map_bg, theme.map_dot);
  if (!tex) return;

  CDotGroundPassElement::SData data;
  data.tex = std::move(tex);
  data.logical_box =
      CBox{frame.draw_box.x, frame.draw_box.y, frame.draw_box.width, frame.draw_box.height};
  data.pixel_box = toMonitorPxBox(frame.draw_box, mon->m_scale);
  data.uv_tl = Vector2D{params.uv_left, params.uv_top};
  data.uv_br = Vector2D{params.uv_right, params.uv_bottom};
  g_pHyprRenderer->addPassElement(ctx, makeUnique<CDotGroundPassElement>(std::move(data)));
}

void renderCardChromeUnder(Render::CRenderContext& ctx, PHLMONITOR mon,
                           const holodesk::canvas::PresentedCard& card, PHLWINDOW w,
                           bool /*active_in_dwindle*/,
                           const holodesk::canvas::Bounds& draw_box_local,
                           const CanvasTheme& theme) {
  if (!mon || !g_pHyprRenderer) return;
  const double scale = mon->m_scale;
  const CBox clip_px = toMonitorPxBox(draw_box_local, scale);
  const float alpha = static_cast<float>(std::clamp(card.opacity, 0.0, 1.0));

  // Layered bottom stack edges (drawn behind card body).
  for (std::size_t i = card.stack_cue.edges; i > 0; --i) {
    const auto& edge = card.stack_cue.edge_bounds[i - 1];
    const float shade = (i == 1) ? 0.85f : 0.65f;
    emitRect(ctx, edge, clip_px, scale, rgbaToHyprColor(theme.titlebar_bg, alpha * shade));
  }

  // Card content backdrop (prevents transparent terminals bleeding dot grid before surface draws).
  emitRect(ctx, card.hits.content, clip_px, scale, rgbaToHyprColor(theme.map_bg, alpha));

  // Flat 30 px native Omarchy titlebar header (matches omarchy-hyprland-titlebars look).
  const auto header = computeCardHeaderLayout(card);
  emitRect(ctx, header.bar, clip_px, scale, rgbaToHyprColor(theme.titlebar_bg, alpha));

  const std::string title = (w && !w->metadata().title().empty()) ? w->metadata().title() : "Window";
  emitText(ctx, title, header.title_text, clip_px, scale, theme.titlebar_fg, 12, false);

  if (header.stack_badge.width > 0.0) {
    emitRect(ctx, header.stack_badge, clip_px, scale,
             rgbaToHyprColor(theme.titlebar_fg, alpha * 0.14f),
             static_cast<int>(std::llround(3.0 * scale)));
    emitText(ctx, std::to_string(card.stack_size), header.stack_badge, clip_px, scale,
             theme.titlebar_fg, 11, true);
  }
  if (header.close_badge.width > 0.0) {
    emitText(ctx, "×", header.close_badge, clip_px, scale, theme.titlebar_fg, 12, true);
  }
}

void renderCardChromeOver(Render::CRenderContext& ctx, PHLMONITOR mon,
                          const holodesk::canvas::PresentedCard& card, bool active_in_dwindle,
                          const holodesk::canvas::Bounds& draw_box_local,
                          const CanvasTheme& theme) {
  if (!mon || !g_pHyprRenderer) return;
  const double scale = mon->m_scale;
  const CBox clip_px = toMonitorPxBox(draw_box_local, scale);

  // Read live native Omarchy Hyprland border_size, active/inactive border gradients, and rounding.
  static auto PBORDERSIZE = CConfigValue<Config::INTEGER>("general:border_size");
  static auto PROUNDING = CConfigValue<Config::INTEGER>("decoration:rounding");
  static auto PACTIVEBORDER = CConfigValue<Config::IComplexConfigValue>("general:col.active_border");
  static auto PINACTIVEBORDER =
      CConfigValue<Config::IComplexConfigValue>("general:col.inactive_border");

  const int border_px = std::max(1, static_cast<int>(std::llround(*PBORDERSIZE * scale)));
  const int round_px = std::max(0, static_cast<int>(std::llround(*PROUNDING * scale)));
  const bool highlight = card.active || active_in_dwindle;
  const auto* grad_ptr = static_cast<const Config::CGradientValueData*>(
      highlight ? PACTIVEBORDER.ptr() : PINACTIVEBORDER.ptr());

  if (grad_ptr) {
    CClippedBorderPassElement::SData bd;
    bd.logical_box =
        CBox{card.bounds.x, card.bounds.y, card.bounds.width, card.bounds.height};
    bd.pixel_box = toMonitorPxBox(card.bounds, scale);
    bd.clip_px = clip_px;
    bd.grad = *grad_ptr;
    bd.border_size = border_px;
    bd.round = round_px;
    bd.alpha = static_cast<float>(std::clamp(card.opacity, 0.0, 1.0));
    g_pHyprRenderer->addPassElement(ctx, makeUnique<CClippedBorderPassElement>(std::move(bd)));
  }

  // Subtle bottom-left and bottom-right corner resize cues.
  for (const auto& cue : computeCornerCues(card)) {
    emitRect(ctx, cue, clip_px, scale,
             rgbaToHyprColor(theme.titlebar_fg,
                             static_cast<float>(std::clamp(card.opacity, 0.0, 1.0)) * 0.35f));
  }
}

void renderMapOverlays(Render::CRenderContext& ctx, PHLMONITOR mon, const MonitorMapFrame& frame,
                       const CanvasTheme& theme) {
  if (!mon || !g_pHyprRenderer) return;
  const double scale = mon->m_scale;
  const CBox clip_px = toMonitorPxBox(frame.draw_box, scale);

  // Stack-merge drop highlight over target titlebar.
  if (frame.presentation.drop.valid && frame.presentation.drop_opacity > 0.01) {
    emitRect(ctx, frame.presentation.drop_target_box, clip_px, scale,
             rgbaToHyprColor(theme.titlebar_fg,
                             static_cast<float>(frame.presentation.drop_opacity) * 0.25f));
  }

  // Left-drag marquee selection box.
  if (frame.presentation.selection_box) {
    const auto& sel = *frame.presentation.selection_box;
    emitRect(ctx, sel, clip_px, scale, rgbaToHyprColor(theme.titlebar_fg, 0.14f));

    static auto PACTIVEBORDER =
        CConfigValue<Config::IComplexConfigValue>("general:col.active_border");
    if (const auto* grad = static_cast<const Config::CGradientValueData*>(PACTIVEBORDER.ptr())) {
      CClippedBorderPassElement::SData bd;
      bd.logical_box = CBox{sel.x, sel.y, sel.width, sel.height};
      bd.pixel_box = toMonitorPxBox(sel, scale);
      bd.clip_px = clip_px;
      bd.grad = *grad;
      bd.border_size = std::max(1, static_cast<int>(std::llround(2.0 * scale)));
      bd.round = static_cast<int>(std::llround(4.0 * scale));
      bd.alpha = 0.9f;
      g_pHyprRenderer->addPassElement(ctx, makeUnique<CClippedBorderPassElement>(std::move(bd)));
    }
  }
}

void resetChromeCaches() noexcept {
  g_dot_cache.clear();
  g_text_lru.clear();
}

}  // namespace omarchy::canvas
