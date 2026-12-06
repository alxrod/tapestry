// SPDX-License-Identifier: MIT
// Which of the plugin's Hyprland function hooks installed, and so which features are on.
//
// Hyprland can only install a function hook on x86_64: on any other CPU (aarch64 included)
// CFunctionHook::hook() returns false without trying. The plugin then still loads, with the
// `canvas` layout and everything else that needs no hook, and turns off only the features below
// whose hooks are missing. runtime.cpp fills a HookStatus at load; the features ask it.
//
// Portable (no Hyprland headers), so the bookkeeping is unit tested on any host.
#pragma once

#include <array>
#include <bitset>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

namespace omarchy::canvas::hooks {

enum class Hook : uint8_t {
  kRenderWindow,
  kDamageSurface,
  kDamageWindow,
  kRecheckSolitary,
  kInvalidateMonitorGeometries,
  kSetPositionGlobal,
  kRenderLayer,
  kSetNewParent,
  kChangeFloatingMode,
  kCommitWindow,
};
inline constexpr std::size_t kHookCount = 10;

struct HookSpec {
  Hook id;
  // Short name, as asked for by HookStatus::installed(std::string_view).
  std::string_view name;
  // Qualified Hyprland function, and the start of its argument list when the name is overloaded.
  std::string_view symbol;
  std::string_view args;
};

// In the order runtime.cpp installs them.
inline constexpr std::array<HookSpec, kHookCount> kHooks{{
    {Hook::kRenderWindow, "renderWindow", "Render::IHyprRenderer::renderWindow", ""},
    {Hook::kDamageSurface, "damageSurface", "Render::IHyprRenderer::damageSurface", ""},
    {Hook::kDamageWindow, "damageWindow", "Render::IHyprRenderer::damageWindow", ""},
    {Hook::kRecheckSolitary, "recheckSolitary", "Monitor::CMonitor::recheckSolitary", ""},
    {Hook::kInvalidateMonitorGeometries, "invalidateMonitorGeometries",
     "Layout::CLayoutManager::invalidateMonitorGeometries", ""},
    {Hook::kSetPositionGlobal, "setPositionGlobal", "Layout::CWindowTarget::setPositionGlobal",
     "Layout::STargetBox const&"},
    {Hook::kRenderLayer, "renderLayer", "Render::IHyprRenderer::renderLayer", ""},
    {Hook::kSetNewParent, "setNewParent", "CXDGToplevelResource::setNewParent", ""},
    {Hook::kChangeFloatingMode, "changeFloatingMode", "Layout::CLayoutManager::changeFloatingMode", ""},
    {Hook::kCommitWindow, "commitWindow", "Desktop::View::CWindow::commitWindow", ""},
}};

// runtime.cpp looks a hook's spec up by its enum value.
constexpr bool hooksInEnumOrder() {
  for (std::size_t i = 0; i < kHooks.size(); ++i) {
    if (static_cast<std::size_t>(kHooks[i].id) != i) return false;
  }
  return true;
}
static_assert(hooksInEnumOrder());

constexpr uint32_t bit(Hook h) { return 1u << static_cast<uint8_t>(h); }

enum class Feature : uint8_t {
  // The Map (SUPER+E): it draws windows itself, so Hyprland must not draw or damage them, and
  // must not scan a fullscreen window out directly over it.
  kMap,
  // The bar as an island on XREAL glasses, drawn right after Hyprland draws the bar.
  kGlassesIsland,
  // A window tagged aspect:WxH keeps its shape when fullscreen or maximized (tiled, it keeps it
  // without a hook).
  kAspectLockFullscreen,
  // Slightly rounded windows on canvas workspaces, set just before Hyprland draws each one.
  kRoundedCorners,
  // The guard against Hyprland's crash when a monitor comes back while workspaces change
  // (runtime.cpp, hookInvalidateMonitorGeometries); Hyprland's own code runs without it.
  kHotplugCrashGuard,
  // A dialog whose app names its parent only just after it opens (folio's file chooser) is still
  // the agent's when that parent is: without the hook it stays where it opened, over the user's
  // windows, with their keyboard.
  kAgentLateDialogs,
  // On a tapestry an app window a rule floats as it opens tiles instead, and the float toggle
  // (keybind, dispatch, gesture) leaves it tiled. It needs setNewParent as well: a dialog whose
  // app names its parent only after it opens (folio's file chooser) floats again then. Without
  // both, windows float on a tapestry as anywhere else. commitWindow asks such a window for its
  // tile's size before it first draws, as Hyprland does for a tiled one; without it the window
  // draws its first frames at its own size inside a full tile.
  kTiledOnly,
};

struct FeatureSpec {
  Feature id;
  std::string_view label;
  uint32_t needs;
};

// In the order `tapestry status` lists them.
inline constexpr std::array<FeatureSpec, 7> kFeatures{{
    {Feature::kMap, "Map",
     bit(Hook::kRenderWindow) | bit(Hook::kDamageSurface) | bit(Hook::kDamageWindow) |
         bit(Hook::kRecheckSolitary)},
    {Feature::kGlassesIsland, "glasses island", bit(Hook::kRenderLayer)},
    {Feature::kAspectLockFullscreen, "aspect lock in fullscreen", bit(Hook::kSetPositionGlobal)},
    {Feature::kRoundedCorners, "rounded corners", bit(Hook::kRenderWindow)},
    {Feature::kHotplugCrashGuard, "monitor hotplug crash guard",
     bit(Hook::kInvalidateMonitorGeometries)},
    {Feature::kAgentLateDialogs, "agent dialogs parented late", bit(Hook::kSetNewParent)},
    {Feature::kTiledOnly, "no floating windows on a tapestry",
     bit(Hook::kChangeFloatingMode) | bit(Hook::kSetNewParent) | bit(Hook::kCommitWindow)},
}};

// Why hooks are missing.
enum class Reason : uint8_t {
  kNone,
  // Not x86_64: Hyprland's hook() is x86_64-only.
  kUnsupportedCpu,
  // OMARCHY_CANVAS_SIMULATE_NO_HOOKS was set when the plugin loaded.
  kSimulated,
  // x86_64, but Hyprland turned a hook down (another plugin already hooks that function, or the
  // function's start couldn't be relocated).
  kRefused,
};

// What `tapestry status` prints in its parentheses.
constexpr std::string_view reasonShort(Reason r) {
  switch (r) {
    case Reason::kUnsupportedCpu: return "no hooks on this CPU";
    case Reason::kSimulated: return "hooks off by OMARCHY_CANVAS_SIMULATE_NO_HOOKS";
    case Reason::kRefused: return "Hyprland refused hooks";
    case Reason::kNone: break;
  }
  return "";
}

constexpr std::string_view reasonLong(Reason r) {
  switch (r) {
    case Reason::kUnsupportedCpu: return "Hyprland can't install function hooks on this CPU";
    case Reason::kSimulated:
      return "OMARCHY_CANVAS_SIMULATE_NO_HOOKS treats every function hook as failed";
    case Reason::kRefused:
      return "Hyprland refused some function hooks (another plugin may hook the same functions)";
    case Reason::kNone: break;
  }
  return "";
}

// The reason when a hook failed: the CPU first, since on it no hook can ever install.
constexpr Reason failureReason(bool x86_64, bool simulated) {
  if (simulated) return Reason::kSimulated;
  return x86_64 ? Reason::kRefused : Reason::kUnsupportedCpu;
}

// OMARCHY_CANVAS_SIMULATE_NO_HOOKS: set, non-empty and not "0".
inline bool simulateNoHooks(const char* value) {
  return value && *value && std::string_view(value) != "0";
}

inline bool simulateNoHooksFromEnvironment() {
  return simulateNoHooks(std::getenv("OMARCHY_CANVAS_SIMULATE_NO_HOOKS"));
}

class HookStatus {
 public:
  void markInstalled(Hook h) { installed_.set(static_cast<uint8_t>(h)); }
  void reset() {
    installed_.reset();
    reason_ = Reason::kNone;
  }
  void setReason(Reason r) { reason_ = r; }
  Reason reason() const { return reason_; }

  bool installed(Hook h) const { return installed_.test(static_cast<uint8_t>(h)); }
  // By short name ("renderWindow"); an unknown name is not installed.
  bool installed(std::string_view name) const {
    for (const auto& spec : kHooks) {
      if (spec.name == name) return installed(spec.id);
    }
    return false;
  }
  bool allInstalled() const { return installed_.all(); }

  bool available(Feature f) const {
    for (const auto& spec : kFeatures) {
      if (spec.id == f) return (mask() & spec.needs) == spec.needs;
    }
    return false;
  }

  std::vector<std::string_view> missingHooks() const {
    std::vector<std::string_view> out;
    for (const auto& spec : kHooks) {
      if (!installed(spec.id)) out.push_back(spec.name);
    }
    return out;
  }

  std::vector<std::string_view> disabledFeatures() const {
    std::vector<std::string_view> out;
    for (const auto& spec : kFeatures) {
      if (!available(spec.id)) out.push_back(spec.label);
    }
    return out;
  }

 private:
  uint32_t mask() const { return static_cast<uint32_t>(installed_.to_ulong()); }

  std::bitset<kHookCount> installed_;
  Reason reason_ = Reason::kNone;
};

inline std::string join(const std::vector<std::string_view>& parts, std::string_view sep) {
  std::string out;
  for (const auto& p : parts) {
    if (!out.empty()) out += sep;
    out += p;
  }
  return out;
}

// ~/.local/state/tapestry/disabled-features, which `tapestry status` reads. Empty
// when every hook installed: the file is then removed rather than written.
inline std::string stateFileContents(const HookStatus& s) {
  if (s.allInstalled()) return "";
  std::string out =
      "# Written by the tapestry plugin at load: features off because Hyprland function "
      "hooks didn't install.\n";
  out += "reason=" + std::string(reasonShort(s.reason())) + "\n";
  out += "features=" + join(s.disabledFeatures(), ", ") + "\n";
  out += "hooks=" + join(s.missingHooks(), " ") + "\n";
  return out;
}

// The one notification at load. Empty when every hook installed.
inline std::string loadNotification(const HookStatus& s) {
  if (s.allInstalled()) return "";
  return "tapestry: " + std::string(reasonLong(s.reason())) +
         ", so these are off: " + join(s.disabledFeatures(), ", ") +
         ". The tapestry layout works as usual.";
}

}  // namespace omarchy::canvas::hooks
