// SPDX-License-Identifier: MIT
#pragma once
// Hyprland 0.56 keeps one global render state on g_pHyprRenderer; 0.57 passes a CRenderContext.
// This facade gives 0.56 code the 0.57 shape for the fields Tapestry reads: references into the
// global state, built once, and the render mode as far as 0.56 makes it public.
#include <hyprland/src/render/Renderer.hpp>
namespace Render {
  struct CRenderContext {
    SRenderData& m_data;
    bool&        m_blockSurfaceFeedback;
    eRenderMode  m_mode = RENDER_MODE_NORMAL;
    static CRenderContext& current() {
      static CRenderContext c{g_pHyprRenderer->m_renderData, g_pHyprRenderer->m_bBlockSurfaceFeedback};
      // m_renderMode is protected on 0.56, but a snapshot (the full fake render 0.57 reports)
      // sets the public m_bRenderingSnapshot. Other buffer renders still read as normal.
      c.m_mode = g_pHyprRenderer->m_bRenderingSnapshot ? RENDER_MODE_FULL_FAKE : RENDER_MODE_NORMAL;
      return c;
    }
  };
}
