// SPDX-License-Identifier: BSD-3-Clause
// 4-hook Map-only Hyprland >=0.57.1 plugin host (R7').
#pragma once

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/plugins/PluginAPI.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>

#include <string>
#include <vector>

namespace omarchy::canvas {

struct PluginRuntime {
  HANDLE handle = nullptr;
  std::vector<CFunctionHook*> hooks;
  std::vector<CHyprSignalListener> listeners;
  bool canvasLayoutRegistered = false;

  void install(HANDLE h);
  void uninstall();
  CFunctionHook* hook(const std::string& name, void* fn, const std::string& args = "");
};

extern PluginRuntime g_runtime;

}  // namespace omarchy::canvas
