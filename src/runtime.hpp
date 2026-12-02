// SPDX-License-Identifier: BSD-3-Clause
// Hyprland >=0.57.1 plugin host (R7'): the canvas layout, and optional function hooks (hook_status.hpp).
#pragma once

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/plugins/PluginAPI.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>

#include "hook_status.hpp"

#include <string>
#include <vector>

namespace omarchy::canvas {

struct PluginRuntime {
  HANDLE handle = nullptr;
  std::vector<CFunctionHook*> installedHooks;
  std::vector<CHyprSignalListener> listeners;
  bool canvasLayoutRegistered = false;
  // Which hooks installed (hook_status.hpp). Hooks that didn't leave their features off.
  hooks::HookStatus hookStatus;
  // OMARCHY_CANVAS_SIMULATE_NO_HOOKS at load: every hook is looked up but none installed.
  bool simulateNoHooks = false;

  void install(HANDLE h);
  void uninstall();
  // The installed hook, or nullptr when Hyprland couldn't install it (always, off x86_64).
  // Throws when the function is missing or ambiguous: the plugin and Hyprland don't match.
  CFunctionHook* hook(hooks::Hook id, void* fn);

  bool hookInstalled(hooks::Hook id) const { return hookStatus.installed(id); }
  bool hookInstalled(std::string_view name) const { return hookStatus.installed(name); }
  bool featureAvailable(hooks::Feature f) const { return hookStatus.available(f); }
};

extern PluginRuntime g_runtime;

}  // namespace omarchy::canvas
