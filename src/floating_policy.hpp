// SPDX-License-Identifier: MIT
// Which windows a tapestry keeps tiled. On a tapestry every app window is a card in the canvas:
// one a window rule floats as it opens (Omarchy floats its own TUIs by class) tiles instead, and
// the float toggle can't float one. Real dialogs and pinned windows still float. session.cpp
// gathers the facts from Hyprland; this half has no Hyprland in it, so the tests can run it.
#pragma once

namespace omarchy::canvas {

struct FloatFacts {
  // On a workspace whose layout is tapestry (not a special workspace).
  bool on_tapestry = false;
  // A window Hyprland floats by its own nature, before any rule: one with a parent (also one its
  // app names after it opened, as folio's file chooser does), a fixed size, an X11 dialog, splash
  // or menu type, a modal, transient or override-redirect one.
  bool dialog = false;
  // Pinned (a pin rule, picture-in-picture): it stays above every workspace, so it floats.
  bool pinned = false;
  // The window the mouse is dragging: Hyprland floats a tiled window for the drag and tiles it
  // again on release.
  bool dragged = false;
};

constexpr bool keepsTiled(const FloatFacts& f) noexcept {
  return f.on_tapestry && !f.dialog && !f.pinned && !f.dragged;
}

}  // namespace omarchy::canvas
