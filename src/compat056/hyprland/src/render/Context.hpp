// SPDX-License-Identifier: MIT
#pragma once
// Hyprland 0.56 keeps one global render state on g_pHyprRenderer; 0.57 passes a CRenderContext.
// This facade gives 0.56 code the 0.57 shape: references into the global state.
#include <hyprland/src/render/Renderer.hpp>
#include <functional>
#include <optional>
namespace Render {
  struct CRenderContext {
    SRenderData& m_data;
    CRenderPass& m_pass;
    bool&        m_blockSurfaceFeedback;
    eRenderMode  m_mode;
    static CRenderContext& current() {
      static std::optional<CRenderContext> c;  // the render thread only
      c.reset();
      c.emplace(CRenderContext{g_pHyprRenderer->m_renderData, g_pHyprRenderer->m_renderPass,
                               g_pHyprRenderer->m_bBlockSurfaceFeedback,
                               // m_renderMode is protected on 0.56; the stages Tapestry draws in
                               // (PRE_WINDOW.. LAST_MOMENT, renderLayer) come from renderMonitor's normal pass.
                               RENDER_MODE_NORMAL});
      return *c;
    }
  };
}
