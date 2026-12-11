// SPDX-License-Identifier: MIT
// Map-only 9 KB 1-tile GL_REPEAT scrolling dotted ground + native Omarchy chrome.

#include "render_chrome.hpp"
#include "agent_claims.hpp"
#include "outline_render.hpp"
#include "app_icons.hpp"
#include "canvas_rounding.hpp"
#include "chrome_layout.hpp"
#include "dot_ground.hpp"
#include "render_native.hpp"
#include "wallpaper_contrast.hpp"

#include <cairo/cairo.h>
#include <hyprgraphics/image/Image.hpp>
#include <hyprland/src/config/ConfigValue.hpp>
#include <hyprland/src/config/shared/complex/ComplexDataTypes.hpp>
#include <hyprland/src/desktop/rule/windowRule/WindowRuleApplicator.hpp>
#include <hyprland/src/render/OpenGL.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/render/pass/PassElement.hpp>
#include <hyprland/src/render/pass/RectPassElement.hpp>
#include <hyprland/src/render/pass/TexPassElement.hpp>
#include <hyprutils/utils/ScopeGuard.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <atomic>
#include <thread>
#include <list>
#include <map>
#include <mutex>
#include <optional>
#include <set>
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

    // Fill the desk color (#121110 default); a clear desk leaves only the dot, over the wallpaper.
    const double dr = static_cast<double>((desk >> 24) & 0xFFu) / 255.0;
    const double dg = static_cast<double>((desk >> 16) & 0xFFu) / 255.0;
    const double db = static_cast<double>((desk >> 8) & 0xFFu) / 255.0;
    const double da = static_cast<double>(desk & 0xFFu) / 255.0;
    cairo_set_source_rgba(cr, dr, dg, db, da);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);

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

// The laptop (light and dark dots over the wallpaper) and the glasses draw the ground in different
// colors (themeFor); a tile each, so moving between them never rebuilds one every frame.
struct DotTileCaches {
  std::array<DotTileCache, 4> slots;
  size_t last = 0;

  SP<Render::ITexture> getOrBuild(const DotGroundParams& p, uint32_t desk, uint32_t dot) {
    const int s_m = static_cast<int>(std::llround(p.dot_solid_px * 1000.0));
    const int f_m = static_cast<int>(std::llround(p.dot_fade_px * 1000.0));
    for (size_t i = 0; i < slots.size(); ++i) {
      const auto& c = slots[i];
      if (c.tex && c.tile_px == p.tile_px && c.desk_rgba == desk && c.dot_rgba == dot &&
          c.solid_milli == s_m && c.fade_milli == f_m) {
        last = i;
        return c.tex;
      }
    }
    last = (last + 1) % slots.size();
    return slots[last].getOrBuild(p, desk, dot);
  }

  void clear() noexcept {
    for (auto& c : slots) c.clear();
  }
};

DotTileCaches g_dot_cache;

// An end of the island: the ground's color, less a half disc as tall as the bar, so the island's
// ends are round. Built at the exact pixel size it is drawn at.
struct IslandCapCache {
  int w_px = 0;
  int h_px = 0;
  uint32_t desk_rgba = 0;
  bool left = true;
  SP<Render::ITexture> tex;
};

std::array<IslandCapCache, 2> g_cap_cache;

// The ground's color over the dots near the screen's edges (edgeFadeCover), computed once at a
// fraction of the screen's size and stretched over it: the gradient is smooth enough for that.
constexpr int kEdgeFadeWidth = 1024;

struct EdgeFadeCache {
  uint32_t desk_rgba = 0;
  int w = 0;
  int h = 0;
  double fade = 0.0;
  double top = 0.0;
  SP<Render::ITexture> tex;
};

EdgeFadeCache g_edge_fade;

SP<Render::ITexture> edgeFade(const CBox& screen, double fade, double top_fade, uint32_t desk) {
  const int w = kEdgeFadeWidth;
  const int h = std::max(16, static_cast<int>(std::lround(kEdgeFadeWidth * screen.h / std::max(1.0, screen.w))));
  // The fades as shares of the screen's height, which is what the texture is scaled by.
  const double share = fade / std::max(1.0, screen.h);
  const double top = top_fade / std::max(1.0, screen.h);
  auto& c = g_edge_fade;
  if (c.tex && c.desk_rgba == desk && c.w == w && c.h == h && c.fade == share && c.top == top) return c.tex;
  if (!g_pHyprRenderer) return nullptr;

  cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
  if (!surf || cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS) {
    if (surf) cairo_surface_destroy(surf);
    return nullptr;
  }
  cairo_surface_flush(surf);
  auto* data = cairo_image_surface_get_data(surf);
  const int stride = cairo_image_surface_get_stride(surf);
  const double r = static_cast<double>((desk >> 24) & 0xFFu);
  const double g = static_cast<double>((desk >> 16) & 0xFFu);
  const double b = static_cast<double>((desk >> 8) & 0xFFu);
  for (int y = 0; y < h; ++y) {
    auto* row = reinterpret_cast<uint32_t*>(data + y * stride);
    for (int x = 0; x < w; ++x) {
      const double a = edgeFadeCover(x + 0.5, y + 0.5, w, h, share * h, top * h);
      // Cairo's ARGB32 is premultiplied.
      const auto ch = [a](double v) { return static_cast<uint32_t>(std::lround(v * a)); };
      row[x] = (static_cast<uint32_t>(std::lround(a * 255.0)) << 24) | (ch(r) << 16) | (ch(g) << 8) | ch(b);
    }
  }
  cairo_surface_mark_dirty(surf);
  c = {.desk_rgba = desk, .w = w, .h = h, .fade = share, .top = top, .tex = g_pHyprRenderer->createTexture(surf)};
  cairo_surface_destroy(surf);
  return c.tex;
}

// Right after the dots: the ground's color over them near the screen's edges.
void renderEdgeFade(Render::CRenderContext& ctx, PHLMONITOR mon, const holodesk::canvas::Bounds& draw_box,
                    const CanvasTheme& theme) {
  const auto& d = theme.dots;
  if (!(d.edge_fade > 0.0)) return;
  const auto screen = mon->logicalBox();
  auto tex = edgeFade(screen, std::clamp(d.edge_fade, 0.0, 0.5) * screen.h,
                      std::clamp(d.edge_fade_top, 0.0, 0.5) * screen.h, theme.map_bg);
  if (!tex) return;
  CTexPassElement::SRenderData td;
  td.tex = std::move(tex);
  td.box = toMonitorPxBox({0, 0, screen.w, screen.h}, mon->m_scale);
  td.clipBox = toMonitorPxBox(draw_box, mon->m_scale);
  td.a = 1.0f;
  hc::addPass(ctx, makeUnique<CTexPassElement>(td));
}

SP<Render::ITexture> islandCap(int w_px, int h_px, uint32_t desk, bool left) {
  auto& c = g_cap_cache[left ? 0 : 1];
  if (c.tex && c.w_px == w_px && c.h_px == h_px && c.desk_rgba == desk) return c.tex;
  if (w_px <= 0 || h_px <= 0 || !g_pHyprRenderer) return nullptr;

  cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w_px, h_px);
  if (!surf || cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS) {
    if (surf) cairo_surface_destroy(surf);
    return nullptr;
  }
  cairo_t* cr = cairo_create(surf);
  cairo_set_source_rgb(cr, static_cast<double>((desk >> 24) & 0xFFu) / 255.0,
                       static_cast<double>((desk >> 16) & 0xFFu) / 255.0,
                       static_cast<double>((desk >> 8) & 0xFFu) / 255.0);
  cairo_paint(cr);
  cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
  const double r = static_cast<double>(h_px) / 2.0;
  cairo_arc(cr, left ? static_cast<double>(w_px) : 0.0, r, r, 0.0, 2.0 * M_PI);
  cairo_fill(cr);
  cairo_destroy(cr);
  cairo_surface_flush(surf);

  c.tex = g_pHyprRenderer->createTexture(surf);
  cairo_surface_destroy(surf);
  c.w_px = w_px;
  c.h_px = h_px;
  c.desk_rgba = desk;
  c.left = left;
  return c.tex;
}

// Custom pass element for the 1-tile GL_REPEAT dotted ground.
// Overrides BOTH boundingBox(ctx) and opaqueRegion(ctx): an opaque ground lets Pass.cpp:55-59 cull
// the wallpaper under it; a clear one (dots only, over the blurred wallpaper) culls nothing.
class CDotGroundPassElement final : public IPassElement {
 public:
  struct SData {
    SP<Render::ITexture> tex;
    CBox logical_box;  // monitor-local logical coords (for boundingBox & opaqueRegion)
    CBox pixel_box;    // monitor-local physical pixels (for renderTexture)
    Vector2D uv_tl;
    Vector2D uv_br;
    float alpha = 1.0f;
    bool opaque = true;  // the tile's desk color is opaque
    // Only here (monitor px): the patches of the wallpaper this tile's dot color is for.
    std::optional<CRegion> region;
  };

  explicit CDotGroundPassElement(SData data) : m_data(std::move(data)) {}
  ~CDotGroundPassElement() override = default;

  std::vector<UP<IPassElement>> draw(HC_PASS_ARGS) override {
    HC_PASS_BIND_CTX
    if (!m_data.tex || !Render::GL::g_pHyprOpenGL) return {};
    Render::GL::CHyprOpenGLImpl::STextureRenderData rd;
    rd.allowCustomUV = true;
    rd.wrapX = WRAP_REPEAT;
    rd.wrapY = WRAP_REPEAT;
    rd.primarySurfaceUVTopLeft = m_data.uv_tl;
    rd.primarySurfaceUVBottomRight = m_data.uv_br;
    rd.a = m_data.alpha;
    CRegion damage;
    if (m_data.region) {
      damage = ctx.m_data.damage.copy().intersect(*m_data.region);
      if (damage.empty()) return {};
      rd.damage = &damage;
    }
    hc::renderTexture(ctx, m_data.tex, m_data.pixel_box, rd);
    return {};
  }

  bool needsLiveBlur(HC_PASS_ARGS) override { return false; }
  bool needsPrecomputeBlur(HC_PASS_ARGS) override { return false; }
  const char* passName() override { return "CDotGroundPassElement"; }
  ePassElementType type() override { return EK_CUSTOM; }

  std::optional<CBox> boundingBox(HC_PASS_ARGS) override { return m_data.logical_box; }
  CRegion opaqueRegion(HC_PASS_ARGS) override {
    return m_data.opaque && m_data.alpha >= 1.0f ? CRegion{m_data.logical_box} : CRegion{};
  }

 private:
  SData m_data;
};

// Custom clipped border pass element: wraps g_pHyprOpenGL->renderBorder with a scoped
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

  std::vector<UP<IPassElement>> draw(HC_PASS_ARGS) override {
    HC_PASS_BIND_CTX
    if (!Render::GL::g_pHyprOpenGL) return {};
    const CBox saved_clip = ctx.m_data.clipBox;
    ctx.m_data.clipBox = m_data.clip_px;
    Hyprutils::Utils::CScopeGuard restore([&]() { ctx.m_data.clipBox = saved_clip; });

    Render::GL::CHyprOpenGLImpl::SBorderRenderData bd;
    bd.borderSize = m_data.border_size;
    bd.round = m_data.round;
    bd.a = m_data.alpha;
    hc::renderBorder(ctx, m_data.pixel_box, m_data.grad, bd);
    return {};
  }

  bool needsLiveBlur(HC_PASS_ARGS) override { return false; }
  bool needsPrecomputeBlur(HC_PASS_ARGS) override { return false; }
  const char* passName() override { return "CClippedBorderPassElement"; }
  ePassElementType type() override { return EK_CUSTOM; }
  std::optional<CBox> boundingBox(HC_PASS_ARGS) override { return m_data.logical_box; }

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
  explicit RenderTextLru(size_t max_entries = 128) : max_entries_(max_entries) {}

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
    while (order_.size() > max_entries_) {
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
  size_t max_entries_;
  std::list<Entry> order_;
  std::unordered_map<TextCacheKey, std::list<Entry>::iterator, TextCacheKeyHash> map_;
};

RenderTextLru g_text_lru;
// A group's title as it is typed, and the part before the caret: every key makes new ones, so they
// churn through a few slots of their own instead of pushing the cards' titles out of g_text_lru.
RenderTextLru g_edit_lru(8);

// The minus on a window's card inside a group and on every group's card (a true minus sign, level
// with the X's middle) and a group's pencil.
const std::string kMinusGlyph = "\u2212";
const std::string kPencilGlyph = "\u270E";

// The go-to buttons the Map drew on each monitor's latest frame, by the claimed window whose tab
// carries it (drawnTabGoAt).
struct DrawnTabGo {
  agent::Address window = 0;
  outline::Rect box;  // monitor-local logical px
};
std::map<std::string, std::vector<DrawnTabGo>> g_tab_go;

// How wide each group card's title was drawn last, by workspace and card (drawnGroupTitleWidth).
std::map<std::pair<WorkspaceId, holodesk::canvas::Id>, double> g_group_title_w;
// The breadcrumb drawn last on each workspace's Map (drawnBreadcrumb), and whether a link was lit.
struct DrawnBreadcrumb {
  breadcrumb::Layout layout;
  bool lit = false;
};
std::map<WorkspaceId, DrawnBreadcrumb> g_breadcrumbs;

void emitRect(Render::CRenderContext& ctx, const holodesk::canvas::Bounds& local_dip,
              const CBox& clip_px, double scale, const CHyprColor& color, int round_px = 0) {
  if (local_dip.width <= 0.0 || local_dip.height <= 0.0) return;
  CRectPassElement::SRectData rd;
  rd.box = toMonitorPxBox(local_dip, scale);
  rd.color = color;
  rd.round = round_px;
  rd.clipBox = clip_px;
  hc::addPass(ctx, makeUnique<CRectPassElement>(rd));
}

// Returns how wide the text was drawn (logical px): 0 when it wasn't.
double emitText(Render::CRenderContext& ctx, const std::string& text,
                const holodesk::canvas::Bounds& target_local, const CBox& clip_px, double scale,
                uint32_t rgba, int logical_pt, bool center_x, float alpha = 1.0f) {
  if (alpha <= 0.0f || text.empty() || target_local.width <= 4.0 || target_local.height <= 4.0) return 0.0;
  const int pt_px = std::max(6, static_cast<int>(std::llround(logical_pt * scale)));
  const int max_w_px = quantizeTextMaxWidthPx(target_local.width, scale);
  if (max_w_px <= 0) return 0.0;
  auto tex = g_text_lru.get(text, rgba, pt_px, max_w_px);
  if (!tex || tex->m_size.x <= 0 || tex->m_size.y <= 0) return 0.0;

  const CBox area_px = toMonitorPxBox(target_local, scale);
  const double tx = center_x ? (area_px.x + std::max(0.0, (area_px.w - tex->m_size.x) * 0.5))
                             : area_px.x;
  const double ty = area_px.y + std::max(0.0, (area_px.h - tex->m_size.y) * 0.5);

  CTexPassElement::SRenderData td;
  td.tex = tex;
  td.box = CBox{tx, ty, tex->m_size.x, tex->m_size.y};
  td.a = std::clamp(alpha, 0.0f, 1.0f);
  td.clipRegion = CRegion{clip_px};
  hc::addPass(ctx, makeUnique<CTexPassElement>(td));
  return tex->m_size.x / scale;
}

// Window class -> icon file, from warmAppIcons; decoded icons by file and pixel size.
std::unordered_map<std::string, std::string> g_icon_files;
std::unordered_map<std::string, SP<Render::ITexture>> g_icon_textures;

SP<Render::ITexture> appIcon(const std::string& app_class, int px) {
  const auto file = g_icon_files.find(app_class);
  if (file == g_icon_files.end() || file->second.empty() || !g_pHyprRenderer) return nullptr;
  const std::string key = file->second + '@' + std::to_string(px);
  if (const auto it = g_icon_textures.find(key); it != g_icon_textures.end()) return it->second;
  SP<Render::ITexture> tex;
  Hyprgraphics::CImage image(file->second, Vector2D{static_cast<double>(px), static_cast<double>(px)});
  if (image.success())
    if (const auto surface = image.cairoSurface(); surface && surface->cairo())
      tex = g_pHyprRenderer->createTexture(surface->cairo());
  return g_icon_textures[key] = tex;
}

}  // namespace

// ---- Outlines (outline.hpp) ----

std::optional<Config::CGradientValueData> outlineColours(const outline::Outline& o, const PHLWINDOW& w) {
  static auto PACTIVEBORDER = CConfigValue<Config::IComplexConfigValue>("general:col.active_border");
  static auto PINACTIVEBORDER =
      CConfigValue<Config::IComplexConfigValue>("general:col.inactive_border");
  const auto theme = [&](outline::Paint p) -> std::optional<Config::CGradientValueData> {
    const auto* grad = static_cast<const Config::CGradientValueData*>(
        p == outline::Paint::kActive ? PACTIVEBORDER.ptr() : PINACTIVEBORDER.ptr());
    if (!grad) return std::nullopt;
    return *grad;
  };
  switch (o.paint) {
    case outline::Paint::kActive:
    case outline::Paint::kInactive:
      return theme(o.paint);
    case outline::Paint::kWindow:
      if (w && w->m_ruleApplicator && w->m_ruleApplicator->activeBorderColor().hasValue())
        return w->m_ruleApplicator->activeBorderColor().value();
      return theme(o.fallback);
    case outline::Paint::kFixed:
      return Config::CGradientValueData(rgbaToHyprColor(o.rgba));
  }
  return std::nullopt;
}

namespace {

// An outline's label (outline::Label): on a pill in the outline's first colour, in the box's
// top-left corner, with black or white text, whichever reads better on it.
void drawOutlineLabel(Render::CRenderContext& ctx, const PHLMONITOR& mon,
                      const holodesk::canvas::Bounds& box_local, const outline::Label& label,
                      const Config::CGradientValueData& colours, float alpha, const CBox& clip_px) {
  if (label.text.empty() || colours.m_colors.empty()) return;
  const double scale = mon->m_scale;
  const auto& fill = colours.m_colors.front();
  const double luma = 0.2126 * fill.r + 0.7152 * fill.g + 0.0722 * fill.b;
  const uint32_t ink = luma > 0.55 ? 0x000000FFu : 0xFFFFFFFFu;
  constexpr int kPt = 20;
  constexpr double kPillH = 40.0, kPad = 14.0, kInset = 12.0;
  const double max_w = std::max(kPillH, box_local.width - 2 * kInset);
  auto tex = g_text_lru.get(label.text, ink, std::max(6, static_cast<int>(std::llround(kPt * scale))),
                            quantizeTextMaxWidthPx(max_w - 2 * kPad, scale));
  if (!tex) return;
  const double text_w = tex->m_size.x / scale;
  // In the box's corner, but never off screen (or into the glasses' fade) when the box is.
  const auto place = tour::pillPlace({box_local.x, box_local.y, box_local.width, box_local.height},
                                     std::min(max_w, std::max(kPillH, text_w + 2 * kPad)), kPillH, kInset,
                                     label.visible);
  if (!place) return;
  const holodesk::canvas::Bounds pill{place->x, place->y, place->w, place->h};
  CHyprColor solid = fill;
  solid.a = alpha;
  // A pill where windows are rounded; square, like everything else, where they are not.
  const int pill_round = canvasCornerRadius() > 0.0 ? static_cast<int>(std::llround(kPillH / 2.0 * scale)) : 0;
  emitRect(ctx, pill, clip_px, scale, solid, pill_round);
  const CBox pill_px = toMonitorPxBox(pill, scale);
  CTexPassElement::SRenderData td;
  td.tex = tex;
  td.box = CBox{pill_px.x + std::max(0.0, (pill_px.w - tex->m_size.x) * 0.5),
                pill_px.y + std::max(0.0, (pill_px.h - tex->m_size.y) * 0.5), tex->m_size.x, tex->m_size.y};
  td.a = alpha;
  td.clipRegion = CRegion{pill_px};
  hc::addPass(ctx, makeUnique<CTexPassElement>(td));
}

// The tabs' names, by name, size, room and ink: a handful of agents at most. Bold, unlike the
// other chrome text (g_text_lru), as deskpilot's cursor tags are.
struct TabText {
  std::string text;
  uint32_t ink = 0;
  int pt_px = 0, max_w_px = 0;
  SP<Render::ITexture> tex;
};
std::list<TabText> g_tab_text;

SP<Render::ITexture> tabText(const std::string& text, uint32_t ink, int pt_px, int max_w_px) {
  for (auto it = g_tab_text.begin(); it != g_tab_text.end(); ++it) {
    if (it->text == text && it->ink == ink && it->pt_px == pt_px && it->max_w_px == max_w_px) {
      g_tab_text.splice(g_tab_text.begin(), g_tab_text, it);
      return it->tex;
    }
  }
  if (!g_pHyprRenderer || max_w_px <= 0) return nullptr;
  auto tex = g_pHyprRenderer->renderText(text, rgbaToHyprColor(ink), pt_px, false, "monospace", max_w_px, 600);
  if (!tex) return nullptr;
  g_tab_text.push_front({text, ink, pt_px, max_w_px, tex});
  if (g_tab_text.size() > 16) g_tab_text.pop_back();
  return tex;
}

// A rectangle of `box` (device px) with only its top corners rounded: Hyprland rounds all four or
// none, so the rounded one runs on below and is clipped back.
void topRoundedRect(Render::CRenderContext& ctx, const CBox& box, int round_px, const CHyprColor& c,
                    const CBox& clip_px) {
  if (box.w <= 0 || box.h <= 0) return;
  CRectPassElement::SRectData rd;
  rd.box = CBox{box.x, box.y, box.w, box.h + round_px};
  rd.color = c;
  rd.round = round_px;
  rd.clipBox = clip_px.empty() ? box : box.intersection(clip_px);
  if (rd.clipBox.empty()) return;
  hc::addPass(ctx, makeUnique<CRectPassElement>(rd));
}

}  // namespace

std::optional<outline::Rect> drawOutlineTab(Render::CRenderContext& ctx, const PHLMONITOR& mon, const CBox& outer,
                                            double radius, const outline::Label& label, float alpha,
                                            const CBox& clip_px) {
  if (!mon || label.text.empty() || !(alpha > 0.F) || !g_pHyprRenderer) return std::nullopt;
  const double scale = mon->m_scale;
  const outline::Rect ring{outer.x, outer.y, outer.w, outer.h};
  const auto room = outline::tabTextRoom(ring, radius, label.go);
  if (!room) return std::nullopt;
  const int pt_px = std::max(6, static_cast<int>(std::lround(outline::kTabTextPt * scale)));
  const auto tex = tabText(label.text, label.ink, pt_px, static_cast<int>(std::floor(*room * scale)));
  if (!tex || tex->m_size.x <= 0 || tex->m_size.y <= 0) return std::nullopt;
  const auto tab = outline::labelTab(ring, radius, tex->m_size.x / scale, label.go);
  if (!tab) return std::nullopt;

  const auto px = [scale](const outline::Rect& r) {
    CBox b{r.x * scale, r.y * scale, r.w * scale, r.h * scale};
    return b.round();
  };
  const CBox box = px(tab->box);
  const int round_px = static_cast<int>(std::lround(outline::kTabCorner * scale));
  const int edge_px = std::max(1, static_cast<int>(std::lround(outline::kTabEdge * scale)));

  // The edge, then the fill inside it on the top and sides; the bottom stands on the ring.
  topRoundedRect(ctx, box, round_px, rgbaToHyprColor(label.edge, alpha), clip_px);
  topRoundedRect(ctx, CBox{box.x + edge_px, box.y + edge_px, box.w - 2.0 * edge_px, box.h - edge_px},
                 std::max(0, round_px - edge_px), rgbaToHyprColor(label.fill, alpha), clip_px);

  CRectPassElement::SRectData pip;
  pip.box = px(tab->pip);
  pip.color = rgbaToHyprColor(label.ink, alpha * 0.9F);
  pip.round = static_cast<int>(pip.box.w / 2.0);
  pip.clipBox = clip_px;
  hc::addPass(ctx, makeUnique<CRectPassElement>(pip));

  CTexPassElement::SRenderData td;
  td.tex = tex;
  td.box = CBox{std::round(tab->text_x * scale), std::round(box.y + (box.h - tex->m_size.y) / 2.0),
                tex->m_size.x, tex->m_size.y};
  td.a = alpha;
  if (!clip_px.empty()) td.clipRegion = CRegion{clip_px};
  hc::addPass(ctx, makeUnique<CTexPassElement>(td));

  if (!tab->go) return std::nullopt;
  // The go-to button: a hairline in the ink, then the arrow centred in its square.
  const CBox go = px(*tab->go);
  CRectPassElement::SRectData rule;
  const int rule_px = std::max(1, static_cast<int>(std::lround(outline::kTabGoRule * scale)));
  rule.box = CBox{go.x, go.y + edge_px + 3.0 * scale, static_cast<double>(rule_px), go.h - edge_px - 6.0 * scale}.round();
  rule.color = rgbaToHyprColor(label.ink, alpha * 0.45F);
  rule.clipBox = clip_px;
  hc::addPass(ctx, makeUnique<CRectPassElement>(rule));
  if (const auto arrow = tabText(outline::kTabGoGlyph, label.ink, pt_px, static_cast<int>(go.w));
      arrow && arrow->m_size.x > 0 && arrow->m_size.y > 0) {
    CTexPassElement::SRenderData ad;
    ad.tex = arrow;
    ad.box = CBox{std::round(go.x + rule_px + (go.w - rule_px - arrow->m_size.x) / 2.0),
                  std::round(go.y + (go.h + edge_px - arrow->m_size.y) / 2.0), arrow->m_size.x, arrow->m_size.y};
    ad.a = alpha;
    if (!clip_px.empty()) ad.clipRegion = CRegion{clip_px};
    hc::addPass(ctx, makeUnique<CTexPassElement>(ad));
  }
  return tab->go;
}

std::optional<outline::Rect> drawOutline(Render::CRenderContext& ctx, const PHLMONITOR& mon,
                 const holodesk::canvas::Bounds& box_local, const outline::Outline& o,
                 const Config::CGradientValueData& colours, float alpha, const CBox& clip_px,
                 double corner_scale) {
  if (!mon || !g_pHyprRenderer || box_local.width <= 0.0 || box_local.height <= 0.0) return std::nullopt;
  static auto PBORDERSIZE = CConfigValue<Config::INTEGER>("general:border_size");
  const double scale = mon->m_scale;
  const auto ring = outline::ringAround(o, box_local.x, box_local.y, box_local.width, box_local.height,
                                        canvasCornerRadius() * corner_scale);
  const holodesk::canvas::Bounds ring_box{ring.x, ring.y, ring.w, ring.h};

  // Hyprland draws a border outside its box, the box's rounding inside it. The stroke is in device
  // px, though Hyprland's renderBorder scales the width by the monitor itself: a card's outline is
  // twice as wide as configured on HiDPI (known, tracked separately).
  CClippedBorderPassElement::SData bd;
  bd.logical_box = CBox{ring_box.x, ring_box.y, ring_box.width, ring_box.height};
  bd.pixel_box = toMonitorPxBox(ring_box, scale);
  bd.clip_px = clip_px;
  bd.grad = colours;
  bd.border_size = outline::strokePx(o, static_cast<double>(*PBORDERSIZE), scale);
  bd.round = std::max(0, static_cast<int>(std::llround(ring.radius * scale)));
  const int stroke = bd.border_size;
  bd.alpha = alpha;
  hc::addPass(ctx, makeUnique<CClippedBorderPassElement>(std::move(bd)));

  if (!o.label) return std::nullopt;
  if (o.label->style == outline::LabelStyle::kTab) {
    // On the ring's outer edge: Hyprland draws `stroke` (scaling it itself) outside the ring's box.
    const CBox outer = CBox{ring_box.x, ring_box.y, ring_box.width, ring_box.height}.expand(stroke);
    return drawOutlineTab(ctx, mon, outer, ring.radius + stroke, *o.label, alpha, clip_px);
  }
  drawOutlineLabel(ctx, mon, box_local, *o.label, colours, alpha, clip_px);
  return std::nullopt;
}

namespace {

// ---- The wallpaper under the ground, off the glasses (wallpaper_contrast.hpp) ----

double nowMs() noexcept {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Omarchy's current wallpaper: the background plugin shows what this link names.
std::filesystem::path wallpaperLink() {
  const char* state = std::getenv("XDG_STATE_HOME");
  const char* home = std::getenv("HOME");
  const std::filesystem::path base = state && *state ? std::filesystem::path(state)
                                                     : std::filesystem::path(home && *home ? home : "/tmp") / ".local/state";
  return base / "omarchy/current/background";
}

// The wallpaper's brightness grid, read off the render thread: a new wallpaper (another file, or
// the same one rewritten) is read once, and until it is the dots keep the last one's colors.
// A plain thread, not std::async: a future's shared state touches thread-local storage, which
// would make the plugin import the loader's __tls_get_addr.
struct WallpaperLuma {
  std::mutex mutex;
  std::shared_ptr<const wallpaper::LumaGrid> grid;  // guarded by mutex
  std::string loaded_key;                           // path and mtime of the grid's file
  std::string pending_key;
  std::thread pending;
  std::atomic<bool> reading = false;
  double checked_ms = -1e18;
};
WallpaperLuma g_wallpaper;

std::shared_ptr<const wallpaper::LumaGrid> wallpaperLuma() {
  auto& w = g_wallpaper;
  const double now = nowMs();
  if (now - w.checked_ms >= 1000.0 && !w.reading.load()) {
    w.checked_ms = now;
    std::error_code ec;
    const auto path = std::filesystem::canonical(wallpaperLink(), ec);
    std::string key;
    if (!ec) {
      const auto mtime = std::filesystem::last_write_time(path, ec);
      if (!ec) key = path.string() + '@' + std::to_string(mtime.time_since_epoch().count());
    }
    if (!key.empty() && key != w.loaded_key && key != w.pending_key) {
      w.pending_key = key;
      if (w.pending.joinable()) w.pending.join();  // finished: `reading` is off
      w.reading = true;
      w.pending = std::thread([path = path.string(), key]() {
        Hyprgraphics::CImage image(path);
        std::shared_ptr<const wallpaper::LumaGrid> grid;
        if (image.success())
          if (const auto surface = image.cairoSurface(); surface && surface->cairo()) {
            cairo_surface_t* s = surface->cairo();
            cairo_surface_flush(s);
            // Cairo's ARGB32 in memory, little-endian: blue, green, red, alpha.
            grid = std::make_shared<const wallpaper::LumaGrid>(wallpaper::poolLuma(
                cairo_image_surface_get_data(s), cairo_image_surface_get_width(s),
                cairo_image_surface_get_height(s), cairo_image_surface_get_stride(s), 2, 1, 0));
          }
        {
          std::lock_guard lock(g_wallpaper.mutex);
          g_wallpaper.loaded_key = key;  // a file that won't decode isn't tried again until it changes
          if (grid && grid->valid()) g_wallpaper.grid = std::move(grid);
        }
        g_wallpaper.reading = false;
      });
    }
  }
  std::lock_guard lock(w.mutex);
  return w.grid;
}

// The wallpaper ground on one monitor: its blur, the dots' ink pattern (wallpaper_contrast.hpp,
// set again only when the ground settles or the wallpaper changes) and, in monitor px, the cells
// of each ink where the dots are this frame.
struct WallpaperGround {
  wallpaper::BlurState blur;
  bool settled = false;
  std::shared_ptr<const wallpaper::LumaGrid> grid;
  wallpaper::InkMap map;
  double sw = 0, sh = 0, scale = 0;
  int map_tile = 0;
  unsigned map_version = 0;
  // The regions, for the dots where they were last drawn.
  unsigned regions_version = ~0u;
  CBox regions_box;
  int regions_tile = 0;
  double regions_ox = 0, regions_oy = 0;
  CRegion light, dark;
};
std::unordered_map<std::string, WallpaperGround> g_ground;

// The cell of the dot grid at the box's left / top edge (world index), and where it starts (px).
struct FirstCell {
  long long index;
  double start;
};
FirstCell firstCell(double box_start, double offset, double phase, double t) {
  // Cells start at box_start + offset + j * t; the one before the first whole one covers the edge.
  return {std::llround((phase - offset) / t) - 1, box_start + phase - t};
}

void inkGround(WallpaperGround& g, const PHLMONITOR& mon, const std::shared_ptr<const wallpaper::LumaGrid>& grid,
               const CBox& box, const DotGroundParams& p, bool settled) {
  const auto screen = mon->logicalBox();
  const double t = p.tile_px, s = mon->m_scale;
  const auto fx = firstCell(box.x, p.offset_px_x, p.phase_px_x, t);
  const auto fy = firstCell(box.y, p.offset_px_y, p.phase_px_y, t);
  const int cols = static_cast<int>(std::ceil((box.x + box.w - fx.start) / t));
  const int rows = static_cast<int>(std::ceil((box.y + box.h - fy.start) / t));
  // A new wallpaper, screen or first sight colors at once; otherwise only once the ground settles.
  const bool fresh = !g.map.valid() || g.grid != grid || g.sw != screen.w || g.sh != screen.h || g.scale != s;
  if (fresh || (settled && (!g.settled || g.map_tile != p.tile_px))) {
    const double gain = std::pow(1.0 - DotGroundTokens::kWallpaperRestDim, 2.2);  // the rest dim, in linear light
    g.map = wallpaper::buildInkMap(*grid, screen.w, screen.h, fx.start / s, fy.start / s, t / s, cols, rows,
                                   fx.index, fy.index, gain);
    g.grid = grid;
    g.sw = screen.w;
    g.sh = screen.h;
    g.scale = s;
    g.map_tile = p.tile_px;
    ++g.map_version;
  }
  g.settled = settled;
  if (g.regions_version == g.map_version && g.regions_box == box && g.regions_tile == p.tile_px &&
      g.regions_ox == p.offset_px_x && g.regions_oy == p.offset_px_y)
    return;
  g.regions_version = g.map_version;
  g.regions_box = box;
  g.regions_tile = p.tile_px;
  g.regions_ox = p.offset_px_x;
  g.regions_oy = p.offset_px_y;
  g.light = {};
  g.dark = {};
  for (int r = 0; r < rows; ++r) {
    const double y0 = fy.start + r * t;
    for (int c = 0; c < cols;) {
      const bool ink = g.map.darkAt(fx.index + c, fy.index + r);
      int end = c + 1;
      while (end < cols && g.map.darkAt(fx.index + end, fy.index + r) == ink) ++end;
      (ink ? g.dark : g.light).add(CBox{fx.start + c * t, y0, (end - c) * t, t});
      c = end;
    }
  }
  g.dark.intersect(box);
  g.light.intersect(box);
}

}  // namespace

bool groundBlurSettling(const PHLMONITOR& mon) noexcept {
  if (!mon) return false;
  const auto it = g_ground.find(mon->m_name);
  return it != g_ground.end() && it->second.blur.amount > 0.0;
}

void renderDotGroundPass(Render::CRenderContext& ctx, PHLMONITOR mon, const MonitorMapFrame& frame,
                         const CanvasTheme& theme) {
  if (!mon || !g_pHyprRenderer) return;
  const auto params = computeDotGround(frame.map_viewport, frame.draw_box, frame.camera_x,
                                       frame.camera_y, mon->m_scale, theme.dots);
  const CBox pixel_box = toMonitorPxBox(frame.draw_box, mon->m_scale);
  const auto ground = [&](uint32_t desk, uint32_t dot, std::optional<CRegion> region) {
    auto tex = g_dot_cache.getOrBuild(params, desk, dot);
    if (!tex) return;
    CDotGroundPassElement::SData data;
    data.tex = std::move(tex);
    data.opaque = !theme.wallpaper;
    data.region = std::move(region);
    data.logical_box =
        CBox{frame.draw_box.x, frame.draw_box.y, frame.draw_box.width, frame.draw_box.height};
    data.pixel_box = pixel_box;
    data.uv_tl = Vector2D{params.uv_left, params.uv_top};
    data.uv_br = Vector2D{params.uv_right, params.uv_bottom};
    hc::addPass(ctx, makeUnique<CDotGroundPassElement>(std::move(data)));
  };
  if (!theme.wallpaper) {
    ground(theme.map_bg, theme.map_dot, std::nullopt);
    renderEdgeFade(ctx, mon, frame.draw_box, theme);
    return;
  }

  // The wallpaper Hyprland has just drawn: a little dimmed and softened at rest, fully blurred
  // while the camera moves (Hyprland's blur of the background, computed once, not every frame).
  // The wallpaper stays put; the dots scroll over it with the camera.
  auto& g = g_ground[mon->m_name];
  const double now = nowMs();
  const double amount = wallpaper::stepBlur(g.blur, frame.camera_x, frame.camera_y,
                                            holodesk::canvas::MapScale(frame.map_viewport), now);
  const double e = amount * amount * (3.0 - 2.0 * amount);  // smoothstep
  CRectPassElement::SRectData rd;
  rd.box = pixel_box;
  rd.color = CHyprColor{0.0f, 0.0f, 0.0f,
                        static_cast<float>(DotGroundTokens::kWallpaperRestDim +
                                           (DotGroundTokens::kWallpaperMoveDim - DotGroundTokens::kWallpaperRestDim) * e)};
  rd.blur = true;
  rd.xray = true;
  rd.blurA = static_cast<float>(DotGroundTokens::kWallpaperRestBlur + (1.0 - DotGroundTokens::kWallpaperRestBlur) * e);
  rd.clipBox = pixel_box;
  hc::addPass(ctx, makeUnique<CRectPassElement>(rd));

  // Clear tiles but for their dot: white dots where the wallpaper is dark, black where it is light.
  if (const auto grid = wallpaperLuma()) {
    const bool settled = now - g.blur.last_move_ms >= wallpaper::BlurTiming{}.hold_ms;
    inkGround(g, mon, grid, pixel_box, params, settled);
    if (!g.light.empty()) ground(0, DotGroundTokens::kWallpaperLightDotRgba, g.light);
    if (!g.dark.empty()) ground(0, DotGroundTokens::kWallpaperDarkDotRgba, g.dark);
    return;
  }
  // Until the wallpaper has been read: the ink for the theme's background.
  const auto bg = theme.map_bg;
  const bool dark_ink = wallpaper::darkInkOn(wallpaper::luminance(bg >> 24, (bg >> 16) & 0xFF, (bg >> 8) & 0xFF));
  ground(0, dark_ink ? DotGroundTokens::kWallpaperDarkDotRgba : DotGroundTokens::kWallpaperLightDotRgba,
         std::nullopt);
}

void renderCardChromeUnder(Render::CRenderContext& ctx, PHLMONITOR mon,
                           const holodesk::canvas::PresentedCard& card, PHLWINDOW w,
                           bool /*active_in_dwindle*/,
                           const holodesk::canvas::Bounds& draw_box_local,
                           const CanvasTheme& theme, bool inside_group) {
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

  // Rounded corners (canvas_rounding.hpp): the card's top two on the header, its bottom two on the
  // content. Each is a rounded rect running `radius` past its edge into the other, clipped back to
  // its own part, so only the card's outer corners are round.
  const double radius = std::min({canvasCornerRadius(), card.bounds.width / 2.0, card.bounds.height / 2.0});
  const int round_px = std::max(0, static_cast<int>(std::llround(radius * scale)));
  // Inside a window group a window's card has a minus left of its X (hit by input.cpp): the title
  // stops short of it.
  const auto header = computeCardHeaderLayout(card, inside_group);
  const auto clipTo = [&](const holodesk::canvas::Bounds& part) {
    return toMonitorPxBox(part, scale).intersection(clip_px);
  };

  // The backdrop is drawn under the window. While the card fades, each layer is translucent, so it
  // would show through the window and the card would fade as a pale slab instead of as one piece.
  // It fades on a much steeper curve: gone until the card is nearly opaque, so the window fades
  // straight onto the ground, and back in full just before the end so a translucent terminal
  // never shows the dots through it.
  const float behind = alpha >= 1.0f ? 1.0f : std::pow(alpha, 8.0f);

  // Card content backdrop (prevents transparent terminals bleeding dot grid before surface draws).
  const auto& content = card.hits.content;
  emitRect(ctx, {content.x, content.y - radius, content.width, content.height + radius},
           clipTo(content), scale, rgbaToHyprColor(theme.map_bg, behind), round_px);

  // Flat 30 px native Omarchy titlebar header (matches omarchy-hyprland-titlebars look). The window
  // meets it square (render_native.cpp), so it stops where the window starts; the rounded rect runs
  // on past that only so its own bottom corners are clipped off.
  emitRect(ctx, {header.bar.x, header.bar.y, header.bar.width, header.bar.height + 2.0 * radius},
           clipTo(header.bar), scale, rgbaToHyprColor(theme.titlebar_bg, alpha), round_px);

  const std::string title = (w && !hc::title(w).empty()) ? hc::title(w) : "Window";
  emitText(ctx, title, header.title_text, clip_px, scale, theme.titlebar_fg, 12, false, alpha);

  if (header.stack_badge.width > 0.0) {
    emitRect(ctx, header.stack_badge, clip_px, scale,
             rgbaToHyprColor(theme.titlebar_fg, alpha * 0.14f),
             static_cast<int>(std::llround(3.0 * scale)));
    emitText(ctx, std::to_string(card.stack_size), header.stack_badge, clip_px, scale,
             theme.titlebar_fg, 11, true, alpha);
  }
  if (header.close_badge.width > 0.0) {
    emitText(ctx, "×", header.close_badge, clip_px, scale, theme.titlebar_fg, 12, true, alpha);
  }
  if (header.minus_badge.width > 0.0) {
    emitText(ctx, kMinusGlyph, header.minus_badge, clip_px, scale, theme.titlebar_fg, 12, true, alpha);
  }
}

void renderCardChromeOver(Render::CRenderContext& ctx, PHLMONITOR mon,
                          const holodesk::canvas::PresentedCard& card, PHLWINDOW w, bool highlight,
                          const holodesk::canvas::Bounds& draw_box_local,
                          const CanvasTheme& theme) {
  if (!mon || !g_pHyprRenderer) return;
  const double scale = mon->m_scale;
  const CBox clip_px = toMonitorPxBox(draw_box_local, scale);
  const float alpha = static_cast<float>(std::clamp(card.opacity, 0.0, 1.0));

  // The card's outline (outline::forCard): an agent's window wears its ring here too, in the
  // window's own override colour, as in focus mode (window_outline.cpp sets it; a window rule or
  // set_prop colour wins over it there and here alike).
  // A claim whose agent works from a window still open gets the go-to button on its tab, and the
  // Map's input finds it where this drew it (drawnTabGoAt).
  const agent::Claim* claim = agentClaims().claims().empty() ? nullptr : agentClaimOn(w);
  const auto card_outline = outline::forCard(highlight, claim, claim && agentGotoWindow(w));
  const auto colours = outlineColours(card_outline, w);
  if (colours) {
    if (const auto go = drawOutline(ctx, mon, card.bounds, card_outline, *colours, alpha, clip_px))
      g_tab_go[mon->m_name].push_back({windowAddress(w), *go});
  }

  // The agent's cursor: a ring where it last acted on the window, fading out (session.cpp keeps
  // damaging the Map while one shows), in the ring's colour.
  if (!claim || !colours || !claim->mark || !claim->mark->point) return;
  const double cursor_alpha = agent::markCursorAlpha(*claim, g_session.nowMs());
  if (!(cursor_alpha > 0.0)) return;
  const auto fit = cardFitForWindow(w, card.hits.content);
  if (!fit) return;
  const auto& point = *claim->mark->point;
  const auto at = windowPointOnCard(card.hits.content, *fit, {point.x, point.y});
  // Only at a point on the window, and kept to the card and the Map's viewport.
  if (!card.hits.content.contains(at)) return;
  const CBox card_clip = toMonitorPxBox(card.bounds, scale).intersection(clip_px);
  if (card_clip.empty()) return;
  // Hyprland draws a border outside its box, the box's rounding inside it, and scales the
  // border's width itself: a box of the ring's inner diameter, rounded to a circle, with the
  // stroke in logical px (agent::cursorRing). The box is built in whole device px around the
  // point's pixel, so the circle is centred and round.
  const auto geom = agent::cursorRing(scale);
  const double cx = std::round(at.x * scale), cy = std::round(at.y * scale);
  const double r = std::max(1.0, std::round(geom.inner * scale));
  const double outer = geom.inner + geom.stroke;
  CClippedBorderPassElement::SData cd;
  cd.logical_box = CBox{at.x - outer, at.y - outer, 2.0 * outer, 2.0 * outer};
  cd.pixel_box = CBox{cx - r, cy - r, 2.0 * r, 2.0 * r};
  cd.clip_px = card_clip;
  cd.grad = *colours;
  cd.border_size = static_cast<int>(agent::kCursorStroke);  // logical: Hyprland scales it
  cd.round = static_cast<int>(r);
  cd.alpha = alpha * static_cast<float>(cursor_alpha);
  hc::addPass(ctx, makeUnique<CClippedBorderPassElement>(std::move(cd)));
}

namespace {

holodesk::canvas::Bounds intersect(const holodesk::canvas::Bounds& a, const holodesk::canvas::Bounds& b) {
  const double x = std::max(a.x, b.x), y = std::max(a.y, b.y);
  return {x, y, std::max(0.0, std::min(a.right(), b.right()) - x),
          std::max(0.0, std::min(a.bottom(), b.bottom()) - y)};
}

// `b`'s corners in device px: the card's radius times `corner_scale` (a nested group's thumbnails
// are scaled-down cards), at most half its width or height.
int roundPx(const holodesk::canvas::Bounds& b, double scale, double corner_scale = 1.0) {
  const double radius = std::min({canvasCornerRadius() * corner_scale, b.width / 2.0, b.height / 2.0});
  return std::max(0, static_cast<int>(std::llround(radius * scale)));
}

// The title as it is typed, in the title's room `area`: scrolled so the caret stays in view
// (titleScroll), highlighted when all of it is selected, with a steady caret. An empty title shows
// "Untitled group" dimmed behind the caret. Returns how wide it shows (for the pencil after it).
double drawTitleEditor(Render::CRenderContext& ctx, const PHLMONITOR& mon, const holodesk::canvas::Bounds& area,
                       const CBox& clip_px, const TitleEdit& edit, const CanvasTheme& theme, float alpha) {
  const double scale = mon->m_scale;
  const CBox area_clip = toMonitorPxBox(area, scale).intersection(clip_px);
  if (area_clip.empty()) return 0.0;
  const CHyprColor ink = rgbaToHyprColor(theme.titlebar_fg, alpha);
  if (edit.text().empty()) {
    const double shown = emitText(ctx, std::string(kUntitledGroupTitle), area, area_clip, scale, theme.titlebar_fg,
                                  12, false, alpha * 0.5f);
    emitRect(ctx, caretRect(area, 0.0, 0.0), area_clip, scale, ink);
    return shown;
  }
  // Unellipsized while typed: a long title scrolls instead of being cut short.
  constexpr int kTypedMaxWidthPx = 8192;
  const int pt_px = std::max(6, static_cast<int>(std::llround(12 * scale)));
  const auto tex = g_edit_lru.get(edit.text(), theme.titlebar_fg, pt_px, kTypedMaxWidthPx);
  if (!tex || tex->m_size.x <= 0 || tex->m_size.y <= 0) return 0.0;
  const double text_w = tex->m_size.x / scale;
  // The caret after the text before it, measured by drawing that the same way (monospace, but a
  // glyph from a fallback font needn't be one cell wide).
  const std::string before(edit.textBeforeCaret());
  double caret_w = 0.0;
  if (before == edit.text()) {
    caret_w = text_w;
  } else if (!before.empty()) {
    if (const auto pre = g_edit_lru.get(before, theme.titlebar_fg, pt_px, kTypedMaxWidthPx)) caret_w = pre->m_size.x / scale;
  }
  const double scroll = titleScroll(caret_w, area.width);
  const double left = area.x - scroll;
  if (edit.allSelected()) {
    emitRect(ctx, {left, area.y + area.height * 0.2, text_w, area.height * 0.6}, area_clip, scale,
             rgbaToHyprColor(theme.titlebar_fg, alpha * 0.3f), static_cast<int>(std::llround(2.0 * scale)));
  }
  const CBox area_px = toMonitorPxBox(area, scale);
  CTexPassElement::SRenderData td;
  td.tex = tex;
  td.box = CBox{std::round(left * scale), area_px.y + std::max(0.0, (area_px.h - tex->m_size.y) * 0.5),
                tex->m_size.x, tex->m_size.y};
  td.a = std::clamp(alpha, 0.0f, 1.0f);
  td.clipRegion = CRegion{area_clip};
  hc::addPass(ctx, makeUnique<CTexPassElement>(td));
  if (!edit.allSelected()) emitRect(ctx, caretRect(area, caret_w, scroll), area_clip, scale, ink);
  return std::clamp(text_w - scroll, 0.0, area.width);
}

// A window's thumbnail at `rect`, clipped to `clip` (logical): its current committed frame on a
// backdrop, its agent's ring if one has claimed it. Hyprland's surface pass element sends the
// surface its frame callbacks whenever it is drawn, as it does for the Map's hidden cards, so a
// hidden app that keeps drawing keeps its thumbnail up to date. Its corners are the card's radius
// times `corner_scale`.
void drawWindowThumb(Render::CRenderContext& ctx, const PHLMONITOR& mon, holodesk::canvas::Id item,
                     const holodesk::canvas::Bounds& rect, const holodesk::canvas::Bounds& clip, float alpha,
                     const CanvasTheme& theme, double corner_scale = 1.0) {
  if (rect.width < 1.0 || rect.height < 1.0 || clip.width <= 0.0 || clip.height <= 0.0) return;
  const double scale = mon->m_scale;
  const CBox clip_px = toMonitorPxBox(clip, scale);
  // Under the window, so a translucent one shows the card, not the ground or the other thumbnails.
  emitRect(ctx, rect, clip_px, scale, rgbaToHyprColor(theme.map_bg, alpha), roundPx(rect, scale, corner_scale));
  const auto w = g_session.findWindowById(item);
  if (!w || !hc::mapped(w)) return;
  holodesk::canvas::PresentedCard thumb;
  thumb.window = item;
  thumb.bounds = rect;
  thumb.hits.content = rect;
  thumb.opacity = alpha;
  renderNativeCardSurface(ctx, mon, w, thumb, clip, /*send_frame_callbacks=*/false, /*title_bar=*/false,
                          canvasCornerRadius() * corner_scale);
  if (agentClaims().claims().empty()) return;
  const auto ring = outline::forThumbnail(agentClaimOn(w));
  if (!ring) return;
  if (const auto colours = outlineColours(*ring, w))
    drawOutline(ctx, mon, rect, *ring, *colours, alpha, clip_px, corner_scale);
}

// A group's thumbnail (nestedGroupShape): open, a small group card (its body the card's tint, over
// the card's already blurred body, so no blur of its own; a title strip, its title), its members
// following in the plan; closed, an outline and its title.
void drawGroupThumbFrame(Render::CRenderContext& ctx, const PHLMONITOR& mon, const WorkspaceCanvasState& st,
                         const ThumbDraw& d, float alpha, const CanvasTheme& theme) {
  const auto& rect = d.rect;
  if (rect.width < 1.0 || rect.height < 1.0 || d.clip.width <= 0.0 || d.clip.height <= 0.0) return;
  const double scale = mon->m_scale;
  const CBox clip_px = toMonitorPxBox(d.clip, scale);
  const int round_px = roundPx(rect, scale, d.corner_scale);
  if (d.group.open) {
    emitRect(ctx, rect, clip_px, scale, rgbaToHyprColor(groupBodyTint(theme.map_bg, theme.titlebar_bg), alpha),
             round_px);
    // The strip, rounded at the top only: the rounded rect runs on below it and is clipped back.
    const CBox strip_clip = toMonitorPxBox(d.group.strip, scale).intersection(clip_px);
    if (!strip_clip.empty())
      emitRect(ctx, {rect.x, rect.y, rect.width, d.group.strip.height + 2.0 * round_px / scale}, strip_clip, scale,
               rgbaToHyprColor(theme.titlebar_bg, alpha), round_px);
  } else {
    emitRect(ctx, rect, clip_px, scale, rgbaToHyprColor(theme.titlebar_bg, alpha * 0.6f), round_px);
  }
  const auto ring = outline::forCard(false, nullptr);
  if (const auto colours = outlineColours(ring, nullptr))
    drawOutline(ctx, mon, rect, ring, *colours, alpha, clip_px, d.corner_scale);
  // The title stays on its own thumbnail (its strip, when open), inside what the parents show.
  const CBox title_clip = toMonitorPxBox(intersect(d.group.open ? d.group.strip : rect, d.clip), scale);
  if (d.group.title.width > 0.0 && d.group.title_pt > 0 && !title_clip.empty()) {
    const std::string title = st.groupTitle(groupOfCard(d.item));
    emitText(ctx, groupDisplayTitle(title), d.group.title, title_clip, scale, theme.titlebar_fg, d.group.title_pt,
             /*center_x=*/!d.group.open, alpha * (title.empty() ? 0.5f : 1.0f));
  }
}

// One member on a group's card at `rect`, clipped to `clip` (logical): a window's thumbnail; a
// nested group's drawn as a small group card with its own members inside, and theirs, down to
// where they would be too small to read (planNestedGroupThumb). Drawn from the windows' surfaces
// every frame, as the card's own members are: nothing is kept per group.
void drawGroupMember(Render::CRenderContext& ctx, const PHLMONITOR& mon, const WorkspaceCanvasState& st,
                     holodesk::canvas::Id item, const holodesk::canvas::Bounds& rect,
                     const holodesk::canvas::Bounds& clip, float alpha, const CanvasTheme& theme) {
  if (rect.width < 1.0 || rect.height < 1.0 || clip.width <= 0.0 || clip.height <= 0.0) return;
  if (!isGroupCard(item)) {
    drawWindowThumb(ctx, mon, item, rect, clip, alpha, theme);
    return;
  }
  const auto members_of = [&](GroupId g) {
    std::vector<std::pair<holodesk::canvas::Id, holodesk::canvas::Bounds>> out;
    if (const auto* eng = st.engineFor(g))
      for (const auto& c : eng->layout().cards)
        if (const auto top = holodesk::canvas::Top(c)) out.emplace_back(top, c.bounds);
    return out;
  };
  for (const auto& d : planNestedGroupThumb(groupOfCard(item), rect, clip, members_of)) {
    if (isGroupCard(d.item)) drawGroupThumbFrame(ctx, mon, st, d, alpha, theme);
    else drawWindowThumb(ctx, mon, d.item, d.rect, d.clip, alpha, theme, d.corner_scale);
  }
}

}  // namespace

void renderGroupCard(Render::CRenderContext& ctx, PHLMONITOR mon, const holodesk::canvas::PresentedCard& card,
                     const WorkspaceCanvasState& st, const GroupCardLook& look,
                     const holodesk::canvas::Bounds& draw_box_local, const CanvasTheme& theme) {
  if (!mon || !g_pHyprRenderer || !isGroupCard(card.window)) return;
  const GroupId group = groupOfCard(card.window);
  if (!st.hasLevel(group)) return;
  const float alpha = static_cast<float>(std::clamp(card.opacity, 0.0, 1.0));
  if (!(alpha > 0.0f)) return;
  const double scale = mon->m_scale;
  const CBox clip_px = toMonitorPxBox(draw_box_local, scale);
  const double radius = std::min({canvasCornerRadius(), card.bounds.width / 2.0, card.bounds.height / 2.0});
  const int round_px = std::max(0, static_cast<int>(std::llround(radius * scale)));
  const auto clipTo = [&](const holodesk::canvas::Bounds& part) {
    return toMonitorPxBox(part, scale).intersection(clip_px);
  };

  // The body, see-through (groupBodyTint): what lies behind the card blurred, as Hyprland blurs
  // behind a translucent window, under the tint. The blur fades with the card. A drop target's lit
  // up as the stack merge's target is. Its bottom corners are the card's, as
  // renderCardChromeUnder's content (square with the system's square corners).
  const auto& content = card.hits.content;
  const holodesk::canvas::Bounds body_ext{content.x, content.y - radius, content.width, content.height + radius};
  {
    CRectPassElement::SRectData rd;
    rd.box = toMonitorPxBox(body_ext, scale);
    rd.color = rgbaToHyprColor(groupBodyTint(theme.map_bg, theme.titlebar_bg), alpha);
    rd.round = round_px;
    rd.blur = true;
    rd.blurA = alpha;
    rd.clipBox = clipTo(content);
    if (!rd.clipBox.empty()) hc::addPass(ctx, makeUnique<CRectPassElement>(rd));
  }
  if (look.drop_target)
    emitRect(ctx, body_ext, clipTo(content), scale, rgbaToHyprColor(theme.titlebar_fg, alpha * 0.18f), round_px);

  // The title bar, as a window's.
  const auto plain = computeCardHeaderLayout(card);
  emitRect(ctx, {plain.bar.x, plain.bar.y, plain.bar.width, plain.bar.height + 2.0 * radius}, clipTo(plain.bar),
           scale, rgbaToHyprColor(theme.titlebar_bg, alpha), round_px);
  double title_w = 0.0;
  if (look.edit) {
    title_w = drawTitleEditor(ctx, mon, plain.title_text, clip_px, *look.edit, theme, alpha);
  } else {
    const std::string title = st.groupTitle(group);
    title_w = emitText(ctx, groupDisplayTitle(title), plain.title_text, clip_px, scale, theme.titlebar_fg, 12, false,
                       alpha * (title.empty() ? 0.5f : 1.0f));
  }
  g_group_title_w[{look.workspace, card.window}] = title_w;
  const auto header = computeCardHeaderLayout(card, /*inside_group=*/false, title_w);
  if ((look.hovered || look.edit) && header.pencil_badge.width > 0.0)
    emitText(ctx, kPencilGlyph, header.pencil_badge, clip_px, scale, theme.titlebar_fg, 12, true,
             alpha * (look.edit ? 1.0f : 0.8f));
  // Its X closes every window inside it (input.cpp), drawn as a window's.
  if (header.close_badge.width > 0.0)
    emitText(ctx, "×", header.close_badge, clip_px, scale, theme.titlebar_fg, 12, true, alpha);
  // Its minus unpacks it a level up (input.cpp), drawn as a window's.
  if (header.minus_badge.width > 0.0)
    emitText(ctx, kMinusGlyph, header.minus_badge, clip_px, scale, theme.titlebar_fg, 12, true, alpha);

  // The members, laid out as the group's own Map has them (group_thumbs.hpp). A group among them is
  // drawn as a small group card with its own members inside it, in turn, until they would be too
  // small to read (drawGroupMember). Only the group cards in view are drawn, so a window is drawn
  // at most once a frame however deep it sits.
  if (const auto* eng = look.members ? st.engineFor(group) : nullptr) {
    const auto body = groupBodyRect(card);
    std::vector<holodesk::canvas::Bounds> inner;
    std::vector<holodesk::canvas::Id> items;
    for (const auto& c : eng->layout().cards) {
      const auto top = holodesk::canvas::Top(c);
      if (!top) continue;
      inner.push_back(c.bounds);
      items.push_back(top);
    }
    const auto rects = groupThumbRects(inner, body);
    const auto in_body = intersect(body, draw_box_local);
    for (std::size_t i = 0; i < items.size(); ++i) {
      // A card still on its way in from where it was in the Map isn't held to the body yet.
      const bool moving = look.blend && look.blend->moving(items[i], look.now);
      const auto rect = moving ? look.blend->at(items[i], rects[i], look.now) : rects[i];
      drawGroupMember(ctx, mon, st, items[i], rect, moving ? draw_box_local : in_body, alpha, theme);
    }
  }

  // Its frame in the title bar's colour, over the rest, or a window card's highlight
  // (renderCardChromeOver) when it is picked, selected or a drop target.
  const auto ring = outline::forGroupCard(look.highlight || look.drop_target, theme.titlebar_bg);
  if (const auto colours = outlineColours(ring, nullptr))
    drawOutline(ctx, mon, card.bounds, ring, *colours, alpha, clip_px);
}

void renderThumbnail(Render::CRenderContext& ctx, PHLMONITOR mon, const WorkspaceCanvasState& st,
                     holodesk::canvas::Id item, const holodesk::canvas::Bounds& rect,
                     const holodesk::canvas::Bounds& clip, int depth, double corner_scale, float alpha,
                     const CanvasTheme& theme) {
  if (!mon || !g_pHyprRenderer || !(alpha > 0.0f)) return;
  if (!isGroupCard(item)) {
    drawWindowThumb(ctx, mon, item, rect, clip, alpha, theme, corner_scale);
    return;
  }
  if (!st.hasLevel(groupOfCard(item))) return;
  const int level = std::max(1, depth);
  ThumbDraw d{item, rect, clip, level, nestedGroupShape(rect, level)};
  d.corner_scale = corner_scale;
  drawGroupThumbFrame(ctx, mon, st, d, alpha, theme);
}

void beginDrawnTabGo(const PHLMONITOR& mon) {
  if (mon) g_tab_go[mon->m_name].clear();
}

PHLWINDOW drawnTabGoAt(const PHLMONITOR& mon, double x, double y) {
  if (!mon) return nullptr;
  const auto it = g_tab_go.find(mon->m_name);
  if (it == g_tab_go.end()) return nullptr;
  // The last drawn is on top.
  for (auto go = it->second.rbegin(); go != it->second.rend(); ++go) {
    if (outline::contains(go->box, x, y)) return windowAtAddress(go->window);
  }
  return nullptr;
}

std::optional<double> drawnGroupTitleWidth(WorkspaceId ws, holodesk::canvas::Id card_window) {
  const auto it = g_group_title_w.find({ws, card_window});
  if (it == g_group_title_w.end()) return std::nullopt;
  return it->second;
}

void pruneGroupTitleWidths(const std::function<bool(WorkspaceId, holodesk::canvas::Id)>& keep) {
  std::erase_if(g_group_title_w, [&](const auto& e) { return !keep(e.first.first, e.first.second); });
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
      hc::addPass(ctx, makeUnique<CClippedBorderPassElement>(std::move(bd)));
    }
  }
}

void renderBreadcrumb(Render::CRenderContext& ctx, PHLMONITOR mon, const MonitorMapFrame& frame,
                      const CanvasTheme& theme, float alpha, const BreadcrumbPointer* pointer) {
  const WorkspaceId ws = frame.workspace_id;
  // Only where there are groups to be in: a workspace without any looks as it always did.
  if (!mon || !g_pHyprRenderer || !frame.breadcrumb) {
    if (pointer) g_breadcrumbs.erase(ws);
    return;
  }
  const double scale = mon->m_scale;
  const uint32_t ink = theme.titlebar_fg;
  const int pt_px = std::max(6, static_cast<int>(std::llround(12 * scale)));
  const int title_max_px = quantizeTextMaxWidthPx(breadcrumb::kMaxTitleWidth, scale);
  const int mark_max_px = quantizeTextMaxWidthPx(64, scale);
  const auto width_of = [scale](const SP<Render::ITexture>& t) {
    return t && t->m_size.x > 0 ? t->m_size.x / scale : 0.0;
  };

  // Each part's text, measured as it will be drawn: the level viewed in bold, as the agents' tabs.
  std::vector<LevelId> path;
  for (const auto& [level, title] : frame.breadcrumb_path) path.push_back(level);
  const auto home = g_text_lru.get(std::string(breadcrumb::kHomeGlyph), ink, pt_px, mark_max_px);
  const auto separator = g_text_lru.get(std::string(breadcrumb::kSeparator), ink, pt_px, mark_max_px);
  const auto ellipsis = g_text_lru.get(std::string(breadcrumb::kEllipsis), ink, pt_px, mark_max_px);
  breadcrumb::Widths widths{width_of(home), {}, width_of(separator), width_of(ellipsis)};
  std::vector<SP<Render::ITexture>> titles;
  for (std::size_t i = 0; i < path.size(); ++i) {
    const std::string& title = frame.breadcrumb_path[i].second;
    titles.push_back(i + 1 == path.size() ? tabText(title, ink, pt_px, title_max_px)
                                          : g_text_lru.get(title, ink, pt_px, title_max_px));
    widths.groups.push_back(width_of(titles.back()));
  }
  const auto area = frame.ui_area.width > 0.0 && frame.ui_area.height > 0.0 ? frame.ui_area : frame.map_viewport;
  auto layout = breadcrumb::layout(path, widths, area, frame.breadcrumb_top);

  const CBox clip_px = toMonitorPxBox(frame.draw_box, scale);
  const CBox pill_px = toMonitorPxBox(layout.pill, scale);
  const CBox pill_clip = pill_px.intersection(clip_px);
  const auto lit = pointer ? breadcrumb::litLink(layout, pointer->at, pointer->map_has_pointer, pointer->on_marker,
                                                 pointer->gesture_active)
                           : std::nullopt;
  if (alpha > 0.0f && !pill_clip.empty()) {
    emitRect(ctx, layout.pill, clip_px, scale, rgbaToHyprColor(theme.titlebar_bg, 0.92f * alpha),
             static_cast<int>(std::llround(breadcrumb::kHeight / 2 * scale)));
    for (std::size_t i = 0; i < layout.segments.size(); ++i) {
      const auto& seg = layout.segments[i];
      SP<Render::ITexture> tex;
      float strength = 1.0f;
      switch (seg.kind) {
        case breadcrumb::Kind::kHome: tex = home; break;
        case breadcrumb::Kind::kGroup: tex = seg.index < titles.size() ? titles[seg.index] : nullptr; break;
        case breadcrumb::Kind::kSeparator: tex = separator; break;
        case breadcrumb::Kind::kEllipsis: tex = ellipsis; break;
      }
      if (seg.kind == breadcrumb::Kind::kSeparator || seg.kind == breadcrumb::Kind::kEllipsis) strength = 0.45f;
      else if (!seg.current) strength = 0.7f;
      // The link under the pointer: a soft backdrop, as the stack badge has, and full-strength text.
      if (lit == i) {
        emitRect(ctx, {seg.box.x, seg.box.y + 4, seg.box.width, seg.box.height - 8}, pill_clip, scale,
                 rgbaToHyprColor(ink, alpha * 0.14f), static_cast<int>(std::llround(4.0 * scale)));
        strength = 1.0f;
      }
      if (!tex || tex->m_size.x <= 0 || tex->m_size.y <= 0) continue;
      CTexPassElement::SRenderData td;
      td.tex = tex;
      td.box = CBox{std::round(seg.text.x * scale), pill_px.y + std::round((pill_px.h - tex->m_size.y) * 0.5),
                    tex->m_size.x, tex->m_size.y};
      td.a = std::clamp(alpha * strength, 0.0f, 1.0f);
      td.clipRegion = CRegion{pill_clip};
      hc::addPass(ctx, makeUnique<CTexPassElement>(td));
    }
  }
  if (pointer) g_breadcrumbs[ws] = {std::move(layout), lit.has_value()};
}

const breadcrumb::Layout* drawnBreadcrumb(WorkspaceId ws) {
  const auto it = g_breadcrumbs.find(ws);
  return it == g_breadcrumbs.end() ? nullptr : &it->second.layout;
}

bool drawnBreadcrumbLit(WorkspaceId ws) {
  const auto it = g_breadcrumbs.find(ws);
  return it != g_breadcrumbs.end() && it->second.lit;
}

void pruneBreadcrumbs(const std::function<bool(WorkspaceId)>& keep) {
  std::erase_if(g_breadcrumbs, [&](const auto& e) { return !keep(e.first); });
}

void renumberDrawnGroupChrome(WorkspaceId old_id, WorkspaceId new_id) {
  renumberWorkspaceKeys(g_group_title_w, old_id, new_id);
  renumberWorkspaceKeys(g_breadcrumbs, old_id, new_id);
}

void warmAppIcons(const std::vector<std::string>& classes) {
  const auto dirs = app_icons::dataDirs();
  const auto entries = app_icons::readEntries(dirs);
  // Only these classes are looked up again: another monitor's open Map keeps its icons.
  const std::set<std::string> unique(classes.begin(), classes.end());
  for (const auto& app_class : unique)
    g_icon_files[app_class] =
        app_icons::iconFile(app_icons::iconName(entries, app_class), dirs).string();
}

void renderEdgeMarkers(Render::CRenderContext& ctx, PHLMONITOR mon, const MonitorMapFrame& frame,
                       const CanvasTheme& theme, float alpha) {
  if (!mon || !g_pHyprRenderer || !(alpha > 0.0f)) return;
  const double scale = mon->m_scale;
  const CBox clip_px = toMonitorPxBox(frame.draw_box, scale);
  constexpr double kChevron = 14;
  for (const auto& m : frame.markers) {
    const auto& b = m.box;
    emitRect(ctx, b, clip_px, scale, rgbaToHyprColor(theme.titlebar_bg, 0.92f * alpha),
             static_cast<int>(std::llround(b.height / 2 * scale)));
    // The chevron on the side the window is out past; the app on the other.
    const holodesk::canvas::Bounds chevron{m.left ? b.x + 2 : b.right() - kChevron - 2, b.y,
                                           kChevron, b.height};
    const holodesk::canvas::Bounds face{m.left ? b.x + kChevron : b.x + 6, b.y + 4,
                                        b.width - kChevron - 6, b.height - 8};
    emitText(ctx, m.left ? "‹" : "›", chevron, clip_px, scale, theme.titlebar_fg, 13, true, alpha);
    if (m.more) {
      emitText(ctx, "+" + std::to_string(m.more), face, clip_px, scale, theme.titlebar_fg, 11, true,
               alpha);
      continue;
    }
    if (!m.label.empty()) {  // a window group's: its title's first letter
      emitText(ctx, m.label, face, clip_px, scale, theme.titlebar_fg, 12, true, alpha);
      continue;
    }
    const auto w = g_session.findWindowById(m.window);
    const std::string app_class = w ? hc::appID(w) : std::string{};
    const double side = std::min(face.width, face.height);
    const holodesk::canvas::Bounds icon{face.x + (face.width - side) / 2,
                                        face.y + (face.height - side) / 2, side, side};
    if (auto tex = appIcon(app_class, static_cast<int>(std::llround(side * scale)))) {
      CTexPassElement::SRenderData td;
      td.tex = std::move(tex);
      td.box = toMonitorPxBox(icon, scale);
      td.a = std::clamp(alpha, 0.0f, 1.0f);
      td.clipRegion = CRegion{clip_px};
      hc::addPass(ctx, makeUnique<CTexPassElement>(td));
    } else {
      emitText(ctx, app_icons::initial(app_class), face, clip_px, scale, theme.titlebar_fg, 12, true,
               alpha);
    }
  }
}

void renderIslandStrip(Render::CRenderContext& ctx, PHLMONITOR mon, const MonitorMapFrame& phase,
                       const island::Cut& cut, const CanvasTheme& theme, float alpha) {
  if (!mon || !g_pHyprRenderer || !(alpha > 0.0f)) return;
  const double scale = mon->m_scale;
  // Every edge in whole pixels, from the same rounding, so the ground and the caps meet exactly.
  const auto px = [scale](const holodesk::canvas::Bounds& b) {
    const double x0 = std::round(b.x * scale), y0 = std::round(b.y * scale);
    return CBox{x0, y0, std::round(b.right() * scale) - x0, std::round(b.bottom() * scale) - y0};
  };

  for (const auto& piece : {cut.left_ground, cut.right_ground}) {
    const auto box = px(piece);
    if (box.w <= 0 || box.h <= 0) continue;
    // The dots of the ground below, carried on up to the island: same viewport and camera.
    const auto params = computeDotGround(phase.map_viewport, piece, phase.camera_x, phase.camera_y, scale, theme.dots);
    auto tex = g_dot_cache.getOrBuild(params, theme.map_bg, theme.map_dot);
    if (!tex) continue;
    CDotGroundPassElement::SData data;
    data.tex = std::move(tex);
    data.logical_box = CBox{piece.x, piece.y, piece.width, piece.height};
    data.pixel_box = box;
    data.uv_tl = Vector2D{params.uv_left, params.uv_top};
    data.uv_br = Vector2D{params.uv_right, params.uv_bottom};
    data.alpha = alpha;
    hc::addPass(ctx, makeUnique<CDotGroundPassElement>(std::move(data)));
    renderEdgeFade(ctx, mon, piece, theme);
  }

  for (const bool left : {true, false}) {
    const auto box = px(left ? cut.left_cap : cut.right_cap);
    if (box.w <= 0 || box.h <= 0) continue;
    auto tex = islandCap(static_cast<int>(box.w), static_cast<int>(box.h), theme.map_bg, left);
    if (!tex) continue;
    CTexPassElement::SRenderData td;
    td.tex = std::move(tex);
    td.box = box;
    td.a = alpha;
    hc::addPass(ctx, makeUnique<CTexPassElement>(td));
  }
}

void renderTourHighlight(Render::CRenderContext& ctx, PHLMONITOR mon,
                         const holodesk::canvas::Bounds& box_local, const std::string& label,
                         const tour::Rect& visible) {
  if (!mon || !g_pHyprRenderer) return;
  const auto highlight = outline::forTour(label, visible);
  const auto colours = outlineColours(highlight, nullptr);
  if (!colours || colours->m_colors.empty()) return;
  const auto screen = mon->logicalBox();
  drawOutline(ctx, mon, box_local, highlight, *colours, 1.0f,
              toMonitorPxBox({0, 0, screen.w, screen.h}, mon->m_scale));
}

void resetChromeCaches() noexcept {
  g_tab_text.clear();
  g_dot_cache.clear();
  g_ground.clear();
  if (g_wallpaper.pending.joinable()) g_wallpaper.pending.join();  // before the plugin's code goes
  {
    std::lock_guard lock(g_wallpaper.mutex);
    g_wallpaper.grid.reset();
    g_wallpaper.loaded_key.clear();
  }
  g_wallpaper.pending_key.clear();
  g_wallpaper.checked_ms = -1e18;
  for (auto& c : g_cap_cache) c.tex.reset();
  g_edge_fade = {};
  g_text_lru.clear();
  g_edit_lru.clear();
  g_group_title_w.clear();
  g_tab_go.clear();
  g_breadcrumbs.clear();
  g_icon_files.clear();
  g_icon_textures.clear();
}

}  // namespace omarchy::canvas
