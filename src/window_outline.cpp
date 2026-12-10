// SPDX-License-Identifier: MIT
// A window's outline in focus mode (window_outline.hpp).
//
// The ring is the window's own border in the outline's colour. The label is a window decoration
// of tapestry's own: Hyprland draws no text on a border. The decoration is positioned absolutely,
// reserves nothing and is non-solid, so the window's layout and its other decorations don't move
// for it; its extent above the window only widens what Hyprland damages when the window changes,
// so the label is redrawn as the window moves. It draws with the window (workspace switches,
// fades and moves included), under the window's popups, and reads the window's outline as it
// draws. Hyprland 0.57 only: the 0.56 plugin takes no claims (kAgentSupported), and no other
// outline in focus mode has a label.

#include "window_outline.hpp"

#include "agent_claims.hpp"
#include "outline.hpp"
#include "outline_render.hpp"

#include "hypr_compat.hpp"
#include <hyprland/src/config/ConfigValue.hpp>
#include <hyprland/src/config/shared/complex/ComplexDataTypes.hpp>
#include <hyprland/src/desktop/rule/windowRule/WindowRuleApplicator.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/managers/fullscreen/FullscreenController.hpp>
#include <hyprland/src/render/Renderer.hpp>
#if OMARCHY_CANVAS_HYPRLAND_MINOR >= 57
#include <hyprland/src/desktop/view/window/WindowPresentation.hpp>
#include <hyprland/src/render/WindowRenderPresentation.hpp>
#include <hyprland/src/render/decorations/IHyprWindowDecoration.hpp>
#endif

namespace omarchy::canvas {

namespace {

using Desktop::Types::PRIORITY_LAYOUT;

HANDLE g_handle = nullptr;

Config::CGradientValueData gradientOf(uint32_t c) {
  return Config::CGradientValueData(CHyprColor(((c >> 24) & 0xFF) / 255.F, ((c >> 16) & 0xFF) / 255.F,
                                               ((c >> 8) & 0xFF) / 255.F, (c & 0xFF) / 255.F));
}

std::optional<outline::Outline> wanted(const PHLWINDOW& w) {
  return outline::forWindow(agentClaimOn(w));
}

#if OMARCHY_CANVAS_HYPRLAND_MINOR >= 57

class CLabelDecoration final : public IHyprWindowDecoration {
 public:
  explicit CLabelDecoration(PHLWINDOW w) : IHyprWindowDecoration(w) {}

  SDecorationPositioningInfo getPositioningInfo() override {
    SDecorationPositioningInfo info;
    info.policy = DECORATION_POSITION_ABSOLUTE;
    info.edges = DECORATION_EDGE_TOP;
    // The border and the tab above it: only what Hyprland damages with the window.
    info.desiredExtents = {{borderSize(), borderSize() + outline::kTabHeight}, {0, 0}};
    info.reserved = false;
    return info;
  }

  void onPositioningReply(const SDecorationPositioningReply&) override {}

  void draw(Render::CRenderContext& ctx, PHLMONITOR mon, float const& a,
            const Render::SWindowRenderPresentation& presentation) override {
    const auto w = owningWindow();
    if (!w || !mon || hidden(w)) return;
    const auto o = wanted(w);
    if (!o || !o->label || o->label->style != outline::LabelStyle::kTab) return;
    const double border = borderSize();
    CBox outer = w->getWindowMainSurfaceBox();
    outer.translate(presentation.workspaceOffset + presentation.floatingOffset - mon->m_position);
    outer.expand(border);
    // Hyprland's border is rounded this much outside (CHyprBorderDecoration: OUTERROUND, with no
    // correction at the default rounding power of 2).
    drawOutlineTab(ctx, mon, outer, w->presentation().rounding() + border, *o->label, a);
  }

  eDecorationType getDecorationType() override { return DECORATION_CUSTOM; }
  void updateWindow(PHLWINDOW) override {}

  void damageEntire() override {
    const auto w = owningWindow();
    if (!w || !g_pHyprRenderer) return;
    const CBox box = w->getWindowMainSurfaceBox();
    const double border = borderSize();
    CBox strip{box.x - border, box.y - border - outline::kTabHeight, box.w + 2.0 * border, outline::kTabHeight};
    g_pHyprRenderer->damageBox(strip.expand(2));
  }

  eDecorationLayer getDecorationLayer() override { return DECORATION_LAYER_OVER; }
  uint64_t getDecorationFlags() override { return DECORATION_NON_SOLID; }
  std::string getDisplayName() override { return "tapestry outline label"; }

 private:
  // As Hyprland's border (CHyprBorderDecoration::borderSize): none on a fullscreen window or one
  // a rule keeps undecorated, and on those no label either.
  static bool hidden(const PHLWINDOW& w) {
    return (Fullscreen::controller() && Fullscreen::controller()->isFullscreen(w)) ||
           !w->m_ruleApplicator->decorate().valueOrDefault();
  }

  double borderSize() const {
    static auto PBORDERSIZE = CConfigValue<Config::INTEGER>("general:border_size");
    const auto w = owningWindow();
    if (!w || hidden(w)) return 0;
    return static_cast<double>(w->m_ruleApplicator->borderSize().valueOr(*PBORDERSIZE));
  }
};

CLabelDecoration* labelOn(const PHLWINDOW& w) {
  if (!w) return nullptr;
  for (const auto& d : w->presentation().decorations()) {
    if (auto* label = dynamic_cast<CLabelDecoration*>(d.get())) return label;
  }
  return nullptr;
}

// The label decoration on `w` while its outline has a label, off it otherwise; drawn again
// either way (the name or its colours may have changed).
void applyLabel(const PHLWINDOW& w, bool want) {
  if (!g_handle) return;
  auto* label = labelOn(w);
  if (want && !label && hc::mapped(w)) {
    HyprlandAPI::addWindowDecoration(g_handle, w, makeShared<CLabelDecoration>(w));
    label = labelOn(w);
  }
  if (label) label->damageEntire();
  if (!want && label) HyprlandAPI::removeWindowDecoration(g_handle, label);
}

#else

void applyLabel(const PHLWINDOW&, bool) {}

#endif

}  // namespace

void applyWindowOutline(const PHLWINDOW& w) {
  if (!w || !w->m_ruleApplicator) return;
  auto& rules = *w->m_ruleApplicator;
  const auto want = wanted(w);
  // Focus mode only colours what Hyprland draws: a fixed colour, whatever the window's focus.
  if (want && want->paint == outline::Paint::kFixed) {
    rules.activeBorderColor().set(gradientOf(want->rgba), PRIORITY_LAYOUT);
    rules.inactiveBorderColor().set(gradientOf(want->rgba), PRIORITY_LAYOUT);
  } else {
    rules.activeBorderColor().unset(PRIORITY_LAYOUT);
    rules.inactiveBorderColor().unset(PRIORITY_LAYOUT);
  }
  applyLabel(w, want && want->label);
}

void installWindowOutline(HANDLE handle) { g_handle = handle; }

void removeWindowOutline() { g_handle = nullptr; }

}  // namespace omarchy::canvas
