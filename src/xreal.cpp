// SPDX-License-Identifier: BSD-3-Clause
// XREAL glasses as the only display. See xreal_policy.hpp for what happens and why.
//
// Everything the plugin changes goes through Omarchy's own commands, so Omarchy's menu and its
// monitor watcher stay in charge of the panel:
// - panel off: what `omarchy-hyprland-monitor-internal off` does ("Laptop display off"): its
//   toggle file and a reload, without its "Laptop display disabled" notice, which would sit on the
//   glasses as they come up. With the panel mirrored, or no plain panel name, Omarchy's command;
// - panel back after a hold that ended without the glasses: `... recover`, as Omarchy's watcher
//   does on an unplug;
// - during the mode-change re-plug: Omarchy's watcher lock, $XDG_RUNTIME_DIR/
//   omarchy-monitor-clamshell.lock, which its watcher only ever tries (flock -n), so it skips
//   relighting the panel while the glasses are away. The one-shot asks for it first with
//   `hyprctl canvas-xreal-hold` and waits for "held". A logind lid-switch inhibitor covers the
//   same gap, when no external display is lit and a closed lid would otherwise suspend;
// - a panel lit anyway while Omarchy's toggle still says off is turned off directly, with the
//   same hl.monitor rule the toggle file holds;
// - workspaces: the glasses are put on the panel's block of ten workspace numbers in Omarchy's
//   own state file (~/.local/state/omarchy/monitors/workspaces), which it reads on a reload. So
//   the panel's workspace 2 is the glasses' workspace 2, layout and all. canvas.lua keeps
//   Omarchy from renumbering them onto Hyprland's FALLBACK output while the glasses blink out
//   (hl.plugin.omarchy_canvas.xreal_transition()), and the workspace showing on the screen that
//   went is shown again on the one that takes over.

#include "xreal.hpp"
#include "xreal_policy.hpp"
#include "glasses_island.hpp"
#include "glasses_row.hpp"

#include <hyprland/src/config/values/types/BoolValue.hpp>
#include <hyprland/src/config/values/types/FloatValue.hpp>
#include <hyprland/src/debug/log/Logger.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/ipc/s1/S1.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopTimer.hpp>
#include <hyprland/src/managers/SessionLockManager.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/pointer/PointerManager.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/render/pass/RectPassElement.hpp>
#include <hyprland/src/state/MonitorState.hpp>
#include <hyprland/src/state/WorkspaceState.hpp>
#include <hyprland/src/workspace/HLWorkspace.hpp>
#include <hyprutils/os/Process.hpp>

#include <aquamarine/output/Output.hpp>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

extern "C" {
#include <lua.h>
}

namespace omarchy::canvas {
namespace {

namespace fs = std::filesystem;
using xreal::Kind;

constexpr const char* kUltrawideSwitch = "/usr/lib/omarchy-canvas/xreal-ultrawide";
constexpr auto kHoldTick = std::chrono::milliseconds(100);
constexpr auto kStartupSettle = std::chrono::milliseconds(1500);
// After the screen change, once Omarchy has placed the workspaces.
constexpr auto kFocusSettle = std::chrono::milliseconds(600);
// The workspace to show again is only wanted for so long after its screen went.
constexpr int64_t kFocusWantedMs = 20000;
// After the glasses go, Omarchy's workspace placement still waits for the panel to come back.
constexpr int64_t kTransitionMs = 10000;

struct XrealConfig {
  SP<Config::Values::CBoolValue> panelOff;
  SP<Config::Values::CBoolValue> ultrawide;
  SP<Config::Values::CFloatValue> ultrawideScale;
  SP<Config::Values::CBoolValue> shareWorkspaces;
  SP<Config::Values::CBoolValue> veil;
};

struct XrealState {
  XrealConfig cfg;
  xreal::Connection connection;
  // Connectors showing glasses, by name. Their EDID is gone from sysfs once they unplug.
  std::map<std::string, Kind> glasses;
  std::vector<CHyprSignalListener> listeners;
  SP<CEventLoopTimer> holdTimer;
  SP<IPC::Socket1::SCommand> holdCommand;
  SP<IPC::Socket1::SCommand> unveilCommand;
  SP<CEventLoopTimer> veilTimer;
  // Glasses whose cursor is drawn in software while veiled, so the veil covers it too.
  std::vector<PHLMONITORREF> cursorLocked;
  // The scale the glasses settle at, when the plugin set one on their return in ultrawide.
  std::optional<double> settleScale;
  int watcherLock = -1;
  SP<CEventLoopTimer> startupTimer;
  SP<CEventLoopTimer> focusTimer;
  // The workspace itself, not its number: Omarchy may renumber it on the way (2 to 32 and back).
  PHLWORKSPACEREF wantedWorkspace;
  int64_t wantedUntilMs = 0;
  std::optional<int64_t> connectionEndedMs;
  // What the bar was last told: gathered at the clock, or back as it was.
  std::optional<bool> barApplied;
  // Set once the plugin has looked at the monitors after loading. Until then it can't tell
  // whether glasses are in, so the bar is left alone: the config reload that follows every load
  // would otherwise un-gather it while glasses are in, for the 1.5 s until the look, and for good
  // if the shell missed the change back.
  bool monitorsSeen = false;
};

XrealState g_xreal;

int64_t nowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

xreal::Settings settings() {
  xreal::Settings s;
  if (g_xreal.cfg.panelOff) s.panel_off = g_xreal.cfg.panelOff->value();
  if (g_xreal.cfg.ultrawide) s.ultrawide = g_xreal.cfg.ultrawide->value();
  if (g_xreal.cfg.ultrawideScale) s.ultrawide_scale = g_xreal.cfg.ultrawideScale->value();
  if (g_xreal.cfg.shareWorkspaces) s.share_workspaces = g_xreal.cfg.shareWorkspaces->value();
  if (g_xreal.cfg.veil) s.veil = g_xreal.cfg.veil->value();
  return s;
}

// Connector names end up in Lua and command lines; only plain ones pass.
bool plainName(const std::string& name) {
  static const std::regex kPlain("^[A-Za-z0-9._-]+$");
  return std::regex_match(name, kPlain);
}

std::string readFile(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return {};
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// What Omarchy names a monitor by in its state files: what Lua reports as its description (make,
// model and serial, without m_description's connector suffix), or the connector without one.
std::string describedAs(const PHLMONITOR& mon) {
  return mon->m_shortDescription.empty() ? mon->m_name : mon->m_shortDescription;
}

// The connector's EDID, from /sys/class/drm/card*-<name>/edid.
std::optional<xreal::Edid> connectorEdid(const std::string& name) {
  std::error_code ec;
  for (const auto& entry : fs::directory_iterator("/sys/class/drm", ec)) {
    const std::string dir = entry.path().filename().string();
    const auto dash = dir.find('-');
    if (!dir.starts_with("card") || dash == std::string::npos || dir.substr(dash + 1) != name) continue;
    const std::string bytes = readFile(entry.path() / "edid");
    return xreal::parseEdid(std::span(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()));
  }
  return std::nullopt;
}

bool usbGlassesAttached() {
  std::error_code ec;
  for (const auto& entry : fs::directory_iterator("/sys/bus/usb/devices", ec)) {
    std::string vendor = readFile(entry.path() / "idVendor");
    while (!vendor.empty() && std::isspace(static_cast<unsigned char>(vendor.back()))) vendor.pop_back();
    if (vendor == xreal::kUsbVendor) return true;
  }
  return false;
}

bool panelEnabled() {
  if (!State::monitorState()) return false;
  for (const auto& mon : State::monitorState()->monitors()) {
    if (mon && mon->m_enabled && xreal::builtInConnector(mon->m_name)) return true;
  }
  return false;
}

fs::path stateHome() {
  if (const char* xdg = std::getenv("XDG_STATE_HOME"); xdg && *xdg) return xdg;
  const char* home = std::getenv("HOME");
  return fs::path(home ? home : "") / ".local/state";
}

// Whether Omarchy's monitor panel saved a scale for this monitor, which then wins.
bool scaleSaved(const PHLMONITOR& mon) {
  const fs::path dir = stateHome() / "omarchy/monitors";
  const std::string identity =
      xreal::identityFor(readFile(dir / "workspaces"), mon->m_name).value_or(describedAs(mon));
  return xreal::savedScaleFor(readFile(dir / "settings"), identity);
}

// Omarchy's "laptop display off" toggle: present while it's on.
bool panelOffToggle() {
  std::error_code ec;
  return fs::exists(stateHome() / "omarchy/toggles/hypr/internal-monitor-disable.lua", ec);
}

xreal::Arrival observe(const PHLMONITOR& mon, Kind kind) {
  xreal::Arrival a;
  a.kind = kind;
  if (mon->m_output) {
    for (const auto& mode : mon->m_output->modes) {
      if (mode && static_cast<int>(mode->pixelSize.x) == xreal::kUltrawideWidth &&
          static_cast<int>(mode->pixelSize.y) == xreal::kUltrawideHeight) {
        a.offers_ultrawide = true;
      }
    }
  }
  a.showing_ultrawide = static_cast<int>(mon->m_pixelSize.x) == xreal::kUltrawideWidth &&
                        static_cast<int>(mon->m_pixelSize.y) == xreal::kUltrawideHeight;
  a.panel_enabled = panelEnabled();
  a.panel_off_toggle = panelOffToggle();
  a.scale_saved = scaleSaved(mon);
  a.scale = mon->m_scale;
  return a;
}

// Detached, with output in the journal under omarchy-canvas-xreal.
void spawn(std::vector<std::string> argv) {
  std::vector<std::string> args = {"-t", "omarchy-canvas-xreal"};
  args.insert(args.end(), argv.begin(), argv.end());
  Hyprutils::OS::CProcess proc("systemd-cat", args);
  if (!proc.runAsync()) {
    LOG(Hyprutils::CLI::LOG_WARN, "omarchy-canvas: xreal: could not start {}", argv.front());
  }
}

bool takeWatcherLock() {
  if (g_xreal.watcherLock >= 0) return true;
  const char* runtime = std::getenv("XDG_RUNTIME_DIR");
  const std::string path = std::string(runtime && *runtime ? runtime : "/tmp") + "/omarchy-monitor-clamshell.lock";
  const int fd = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
  if (fd < 0) return false;
  if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
    close(fd);
    return false;
  }
  g_xreal.watcherLock = fd;
  return true;
}

void releaseWatcherLock() {
  if (g_xreal.watcherLock < 0) return;
  close(g_xreal.watcherLock);
  g_xreal.watcherLock = -1;
}

void apply(const xreal::Actions& act, const PHLMONITOR& mon);

// --- Workspaces: the glasses stand in for the panel ---------------------------------------

PHLMONITOR builtInMonitor() {
  if (!State::monitorState()) return nullptr;
  for (const auto& mon : State::monitorState()->allMonitors()) {
    if (mon && xreal::builtInConnector(mon->m_name)) return mon;
  }
  return nullptr;
}

// Put the glasses on the panel's workspace block in Omarchy's state. True when the file changed,
// which Omarchy only reads on a reload.
bool shareWorkspaces(const PHLMONITOR& glasses) {
  const auto panel = builtInMonitor();
  if (!panel || !glasses) return false;
  const fs::path path = stateHome() / "omarchy/monitors/workspaces";
  const auto next = xreal::shareBlock(readFile(path), panel->m_name, describedAs(panel),
                                      glasses->m_name, describedAs(glasses));
  if (!next) return false;
  const fs::path tmp = path.string() + ".omarchy-canvas";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << *next;
    if (!out) return false;
  }
  std::error_code ec;
  fs::rename(tmp, path, ec);
  return !ec;
}

// Workspaces Omarchy renumbered off the panel before the glasses shared its block (2 became 32)
// go back to their own numbers, as Omarchy itself does when their monitor returns. Done before
// the reload that makes Omarchy read the shared block, which would otherwise append them.
void restoreMergedWorkspaces(const std::string& panel_identity) {
  if (!State::workspaceState()) return;
  const fs::path path = stateHome() / "omarchy/monitors/workspaces-merged";
  auto entries = xreal::parseMerged(readFile(path));
  if (entries.empty()) return;
  const auto find = [](uint32_t id) -> PHLWORKSPACE {
    for (const auto& ws : State::workspaceState()->workspacesCopy()) {
      if (ws && ws->numberedID() == id) return ws;
    }
    return nullptr;
  };
  bool changed = false;
  std::erase_if(entries, [&](const xreal::MergedWorkspace& e) {
    if (e.identity != panel_identity) return false;
    const auto ws = find(e.id);
    if (!ws) return true;  // gone: the record is stale
    if (find(e.origin)) return false;
    ws->changeID(Workspace::SWorkspaceNumberedID{e.origin});
    changed = true;
    return true;
  });
  std::ofstream(path, std::ios::binary | std::ios::trunc) << xreal::formatMerged(entries);
  if (changed) LOG(Hyprutils::CLI::LOG_DEBUG, "omarchy-canvas: xreal: workspaces back to the panel's numbers");
}

bool xrealTransition() {
  if (g_xreal.connection.holding()) return true;
  return g_xreal.connectionEndedMs && nowMs() - *g_xreal.connectionEndedMs < kTransitionMs;
}

// hl.plugin.omarchy_canvas.xreal_transition() -> true while the glasses blink out or just went.
int luaXrealTransition(lua_State* L) {
  lua_pushboolean(L, xrealTransition() ? 1 : 0);
  return 1;
}

// The workspace showing on a screen about to go, to show again on the one that takes over.
// One still waiting to be shown wins: the panel goes, then the glasses blink out for ultrawide
// before it was shown, still on whatever workspace Hyprland gave them.
void rememberWorkspace(const PHLMONITOR& mon) {
  if (!mon || !mon->m_activeWorkspace) return;
  if (g_xreal.wantedWorkspace && nowMs() <= g_xreal.wantedUntilMs) return;
  const auto id = mon->m_activeWorkspace->numberedID();
  if (!id || *id <= 0) return;
  g_xreal.wantedWorkspace = mon->m_activeWorkspace;
  g_xreal.wantedUntilMs = nowMs() + kFocusWantedMs;
}

void showWantedWorkspace() {
  if (!g_xreal.wantedWorkspace || nowMs() > g_xreal.wantedUntilMs || !g_pEventLoopManager) return;
  // Each screen change pushes the focus back, so it lands after the last of them has settled.
  if (!g_xreal.focusTimer) {
    g_xreal.focusTimer = makeShared<CEventLoopTimer>(
        kFocusSettle,
        [](SP<CEventLoopTimer>, void*) {
          const auto ws = g_xreal.wantedWorkspace.lock();
          g_xreal.wantedWorkspace.reset();
          if (!ws || nowMs() > g_xreal.wantedUntilMs) return;
          const auto id = ws->numberedID();
          if (!id || *id <= 0) return;
          spawn({"hyprctl", "dispatch", std::format("hl.dsp.focus({{ workspace = \"{}\" }})", *id)});
        },
        nullptr);
    g_pEventLoopManager->addTimer(g_xreal.focusTimer);
  } else {
    g_xreal.focusTimer->updateTimeout(kFocusSettle);
  }
}

// The bar's side widgets beside the clock while glasses are plugged in, on every screen: with
// them the panel is off, and the bar has one layout for all. `omarchy-canvas bar` keeps both
// directions a no-op when already done, so a stale layout from a session that ended with the
// glasses in is put back at the first check.
void updateBar() {
  if (!g_xreal.monitorsSeen) return;
  const bool centered = g_xreal.connection.connected() && glassesCenterBar();
  if (g_xreal.barApplied == centered) return;
  g_xreal.barApplied = centered;
  if (centered) {
    spawn({"omarchy-canvas", "bar", "glasses"});
  } else {
    spawn({"omarchy-canvas", "bar", "laptop"});
  }
}

void connectionMayHaveEnded(bool was_connected) {
  if (was_connected && !g_xreal.connection.connected()) {
    g_xreal.connectionEndedMs = nowMs();
    updateBar();
  }
}

void onHoldTick() {
  // Omarchy's watcher may hold its lock for a moment of its own; keep trying while holding.
  if (g_xreal.connection.holding()) takeWatcherLock();
  const bool was_connected = g_xreal.connection.connected();
  apply(g_xreal.connection.tick(usbGlassesAttached(), nowMs()), nullptr);
  connectionMayHaveEnded(was_connected);
  if (g_xreal.connection.holding() && g_xreal.holdTimer) g_xreal.holdTimer->updateTimeout(kHoldTick);
}

void beginHold() {
  takeWatcherLock();
  spawn({"systemd-inhibit", "--what=handle-lid-switch", "--mode=block", "--who=omarchy-canvas",
         "--why=XREAL glasses changing mode", "sleep",
         std::to_string(xreal::kReplugHoldMs / 1000 + 1)});
  if (!g_xreal.holdTimer && g_pEventLoopManager) {
    g_xreal.holdTimer = makeShared<CEventLoopTimer>(
        kHoldTick, [](SP<CEventLoopTimer>, void*) { onHoldTick(); }, nullptr);
    g_pEventLoopManager->addTimer(g_xreal.holdTimer);
  } else if (g_xreal.holdTimer) {
    g_xreal.holdTimer->updateTimeout(kHoldTick);
  }
  LOG(Hyprutils::CLI::LOG_DEBUG, "omarchy-canvas: xreal: glasses changing mode; holding the panel off");
}

void endHold() {
  if (g_xreal.holdTimer) g_xreal.holdTimer->updateTimeout(std::nullopt);
  releaseWatcherLock();
}

// --- The veil: the glasses black from the plug until they show ultrawide ------------------

void damageGlasses() {
  if (!g_pHyprRenderer || !State::monitorState()) return;
  for (const auto& mon : State::monitorState()->monitors()) {
    if (mon && g_xreal.glasses.contains(mon->m_name)) g_pHyprRenderer->damageMonitor(mon);
  }
}

void onVeilTick();

// Wake at the veil's deadline, or not at all once it's lifted.
void scheduleVeil() {
  const auto deadline = g_xreal.connection.veilDeadline();
  if (!deadline) {
    if (g_xreal.veilTimer) g_xreal.veilTimer->updateTimeout(std::nullopt);
    return;
  }
  int64_t wait_ms = std::max<int64_t>(0, *deadline - nowMs());
  // Settling: look every so often whether the desktop is in place, frames or not.
  if (g_xreal.connection.settling()) wait_ms = std::min(wait_ms, xreal::kSettleCheckMs);
  const auto wait = std::chrono::milliseconds(wait_ms);
  if (!g_xreal.veilTimer && g_pEventLoopManager) {
    g_xreal.veilTimer = makeShared<CEventLoopTimer>(
        wait, [](SP<CEventLoopTimer>, void*) { onVeilTick(); }, nullptr);
    g_pEventLoopManager->addTimer(g_xreal.veilTimer);
  } else if (g_xreal.veilTimer) {
    g_xreal.veilTimer->updateTimeout(wait);
  }
}

bool glassesSettled(const PHLMONITOR& mon);

void onVeilTick() {
  if (g_xreal.connection.settling() && State::monitorState()) {
    for (const auto& mon : State::monitorState()->monitors()) {
      if (!mon || !g_xreal.glasses.contains(mon->m_name) || !glassesSettled(mon)) continue;
      xrealTrace(std::format("settled: scale {:.3f}", mon->m_scale));
      apply(g_xreal.connection.settled(), nullptr);
      return;
    }
  }
  const auto deadline = g_xreal.connection.veilDeadline();
  if (deadline && nowMs() >= *deadline) xrealTrace("deadline reached");
  const auto act = g_xreal.connection.veilTick(nowMs());
  if (act.unveil) {
    apply(act, nullptr);
  } else {
    scheduleVeil();
  }
}

// A hardware cursor is its own plane, out of reach of anything drawn in the frame: while veiled,
// the glasses draw theirs in software, under the veil.
void hideCursors() {
  if (!State::monitorState() || !Pointer::mgr()) return;
  for (const auto& mon : State::monitorState()->monitors()) {
    if (!mon || !g_xreal.glasses.contains(mon->m_name)) continue;
    if (std::ranges::any_of(g_xreal.cursorLocked, [&](const auto& ref) { return ref.lock() == mon; })) continue;
    Pointer::mgr()->lockSoftwareForMonitor(mon);
    g_xreal.cursorLocked.emplace_back(mon);
  }
}

void showCursors() {
  for (const auto& ref : g_xreal.cursorLocked) {
    if (const auto mon = ref.lock(); mon && Pointer::mgr()) Pointer::mgr()->unlockSoftwareForMonitor(mon);
  }
  g_xreal.cursorLocked.clear();
}

// Back in ultrawide: the scale the plugin asked for has landed and the bar's island is drawn.
bool glassesSettled(const PHLMONITOR& mon) {
  if (g_xreal.settleScale && std::abs(mon->m_scale - *g_xreal.settleScale) > 0.001) return false;
  return glassesIslandSettled(mon, xreal::kIslandQuietMs);
}

// Last in every frame of veiled glasses, over windows, layers and the cursor alike.
void onRenderStage(const Event::SRenderStageEvent& event) {
  if (event.stage != RENDER_LAST_MOMENT || !event.context || !event.monitor || !g_pHyprRenderer) return;
  if (!g_xreal.connection.veiled() || !g_xreal.glasses.contains(event.monitor->m_name)) return;
  auto& ctx = event.context->get();
  if (ctx.m_mode != Render::RENDER_MODE_NORMAL) return;
  CRectPassElement::SRectData rd;
  rd.box = CBox{0, 0, event.monitor->m_pixelSize.x, event.monitor->m_pixelSize.y};
  rd.color = CHyprColor(0.0, 0.0, 0.0, 1.0);
  g_pHyprRenderer->addPassElement(ctx, makeUnique<CRectPassElement>(rd));
}

// Omarchy's "laptop display off" without its notice: the toggle file its off writes, in the same
// form, then the reload it runs. False when Omarchy's own command should decide (the panel
// mirrored, no single plain panel), which then notifies as usual.
bool quietPanelOff() {
  std::error_code ec;
  const fs::path toggles = stateHome() / "omarchy/toggles/hypr";
  if (fs::exists(toggles / "internal-monitor-mirror.lua", ec)) return false;
  const auto panel = builtInMonitor();
  if (!panel || !plainName(panel->m_name)) return false;
  fs::create_directories(toggles, ec);
  {
    std::ofstream out(toggles / "internal-monitor-disable.lua", std::ios::trunc);
    if (!out) return false;
    out << std::format("hl.monitor({{ output = \"{}\", disabled = true }})\n", panel->m_name);
    if (!out) return false;
  }
  spawn({"omarchy-restart-hyprctl"});
  return true;
}

void apply(const xreal::Actions& act, const PHLMONITOR& mon) {
  if (act.veil || act.unveil) {
    if (act.veil && !g_xreal.connection.settling()) xrealTrace("veil: black until ultrawide", true);
    else if (act.veil) xrealTrace(std::format("veil: settling on {}", mon ? mon->m_name : "?"));
    else xrealTrace("veil: lifted");
    scheduleVeil();
    if (act.unveil) {
      showCursors();
      g_xreal.settleScale.reset();
    } else {
      hideCursors();
    }
    damageGlasses();
    LOG(Hyprutils::CLI::LOG_DEBUG, "omarchy-canvas: xreal: glasses {}", act.unveil ? "shown" : "kept black");
  }
  if (act.begin_hold) beginHold();
  if (act.end_hold) endHold();
  if (act.recover_panel) spawn({"omarchy-hyprland-monitor-internal", "recover"});
  if (act.disable_panel) {
    if (!panelOffToggle()) {
      if (!quietPanelOff()) spawn({"omarchy-hyprland-monitor-internal", "off"});
    } else if (State::monitorState()) {
      // Omarchy's off would see its toggle on and do nothing.
      for (const auto& panel : State::monitorState()->monitors()) {
        if (!panel || !panel->m_enabled || !xreal::builtInConnector(panel->m_name) ||
            !plainName(panel->m_name)) {
          continue;
        }
        spawn({"hyprctl", "eval",
               std::format("hl.monitor({{ output = \"{}\", disabled = true }})", panel->m_name)});
      }
    }
  }
  if (act.start_ultrawide_switch) spawn({"python3", "-I", kUltrawideSwitch, "switch"});
  if (act.apply_ultrawide_scale && mon && plainName(mon->m_name)) {
    if (g_xreal.connection.settling()) g_xreal.settleScale = settings().ultrawide_scale;
    const std::string rule = std::format(
        "hl.monitor({{ output = \"{}\", mode = \"preferred\", position = \"auto\", scale = {:.3f} }})",
        mon->m_name, settings().ultrawide_scale);
    spawn({"hyprctl", "eval", rule});
  }
}

void onMonitorAdded(const PHLMONITOR& mon) {
  if (!mon) return;
  if (xreal::builtInConnector(mon->m_name)) {
    // The panel back after the glasses went: show what the glasses were showing.
    if (g_xreal.glasses.empty()) showWantedWorkspace();
    return;
  }
  const Kind kind = xreal::classify(connectorEdid(mon->m_name));
  if (kind == Kind::kNone) {
    g_xreal.glasses.erase(mon->m_name);
    return;
  }
  g_xreal.glasses[mon->m_name] = kind;
  const xreal::Settings s = settings();
  if (!g_xreal.connection.connected()) g_xreal.connectionEndedMs.reset();
  const bool shared = s.share_workspaces && shareWorkspaces(mon);
  if (shared) {
    if (const auto panel = builtInMonitor()) restoreMergedWorkspaces(describedAs(panel));
  }
  const xreal::Actions act = g_xreal.connection.arrived(observe(mon, kind), s, nowMs());
  xrealTrace(std::format("monitor added: {} {}x{} scale {:.3f}", mon->m_name, mon->m_pixelSize.x,
                         mon->m_pixelSize.y, mon->m_scale));
  // Omarchy's own panel-off reloads the config, which reads the shared block too.
  const bool off_reloads = act.disable_panel && !panelOffToggle();
  apply(act, mon);
  if (shared && !off_reloads) spawn({"omarchy-restart-hyprctl"});
  updateBar();
  // Back from a mode change: show the workspace they showed before. With the panel left on, show
  // the panel's now; otherwise once the panel has gone, which may still take a moment.
  if (act.end_hold || !s.panel_off) showWantedWorkspace();
}

// Before Hyprland places any workspace on new glasses. It hands a returning monitor the workspaces
// it last showed, so the panel's workspace 2 can be on the glasses before monitor.added, the panel
// left on a fresh workspace 1, and that is what the panel would show as it goes off.
void onMonitorPreAdded(const PHLMONITOR& mon) {
  if (!mon || xreal::builtInConnector(mon->m_name) || g_xreal.connection.connected()) return;
  if (xreal::classify(connectorEdid(mon->m_name)) == Kind::kNone) return;
  const auto panel = builtInMonitor();
  if (panel && panel->m_enabled) rememberWorkspace(panel);
}

void onMonitorPreRemoved(const PHLMONITOR& mon) {
  if (!mon) return;
  const bool glasses = g_xreal.glasses.contains(mon->m_name);
  const bool panel = xreal::builtInConnector(mon->m_name) && g_xreal.connection.connected();
  if (glasses || panel) rememberWorkspace(mon);
}

void onMonitorRemoved(const PHLMONITOR& mon) {
  if (!mon) return;
  if (xreal::builtInConnector(mon->m_name)) {
    // The panel off for the glasses: show what it was showing on them.
    if (g_xreal.connection.connected() && !g_xreal.glasses.empty()) showWantedWorkspace();
    return;
  }
  const auto it = g_xreal.glasses.find(mon->m_name);
  if (it == g_xreal.glasses.end()) return;
  g_xreal.glasses.erase(it);
  forgetGlassesIsland(mon->m_name);
  xrealTrace(std::format("monitor removed: {}", mon->m_name));
  if (!g_xreal.glasses.empty()) return;  // other glasses still show
  const bool was_connected = g_xreal.connection.connected();
  apply(g_xreal.connection.removed(usbGlassesAttached(), nowMs()), nullptr);
  connectionMayHaveEnded(was_connected);
}

// Omarchy reads its workspace blocks when its config module runs, at each reload, and until then
// writes back the ones it read, over the shared block, on every monitor change. Writing the shared
// block just before the reload is the one point it can't be written over before Omarchy reads it.
void onConfigPreReload() {
  if (!settings().share_workspaces || !State::monitorState()) return;
  for (const auto& mon : State::monitorState()->monitors()) {
    if (!mon || !mon->m_enabled || !g_xreal.glasses.contains(mon->m_name)) continue;
    shareWorkspaces(mon);
    if (const auto panel = builtInMonitor()) restoreMergedWorkspaces(describedAs(panel));
    return;
  }
}

// A reload re-applies the monitor rules, which puts the glasses back at Omarchy's scale.
void onConfigReloaded() {
  if (g_xreal.connection.veiled()) xrealTrace("config reloaded");
  updateBar();  // the settings may have changed
  if (!State::monitorState()) return;
  for (const auto& mon : State::monitorState()->monitors()) {
    if (!mon || !mon->m_enabled) continue;
    const auto it = g_xreal.glasses.find(mon->m_name);
    if (it == g_xreal.glasses.end()) continue;
    xreal::Actions act;
    act.apply_ultrawide_scale = xreal::Connection::wantsScale(observe(mon, it->second), settings());
    apply(act, mon);
  }
}

}  // namespace

void xrealTrace(const std::string& line, bool fresh) {
  if (!fresh && !g_xreal.connection.veiled()) return;
  static int64_t start = 0;
  if (fresh) start = nowMs();
  std::error_code ec;
  const fs::path dir = stateHome() / "omarchy-canvas";
  fs::create_directories(dir, ec);
  std::ofstream out(dir / "xreal-plug.log", fresh ? std::ios::trunc : std::ios::app);
  out << std::format("{:6} {}\n", nowMs() - start, line);
}

bool xrealGlassesOn(const std::string& connector) {
  return g_xreal.glasses.contains(connector);
}

bool xrealInTransition() {
  return xrealTransition();
}

bool xrealGlassesConnected() {
  return g_xreal.connection.connected();
}

bool xrealGlassesInUse() {
  if (!g_xreal.connection.connected()) return false;
  if (g_pSessionLockManager && g_pSessionLockManager->isSessionLocked()) return false;
  // Blinking out to change mode: still in use, though no screen shows them for a moment.
  if (g_xreal.connection.holding()) return true;
  if (!State::monitorState()) return false;
  for (const auto& mon : State::monitorState()->monitors()) {
    if (mon && mon->m_enabled && mon->m_dpmsStatus && g_xreal.glasses.contains(mon->m_name)) return true;
  }
  return false;
}

void installXreal(HANDLE handle) {
  // hl.config({ plugin = { omarchy_canvas = { xreal_panel_off = false } } }) and so on.
  g_xreal.cfg.panelOff = makeShared<Config::Values::CBoolValue>(
      "plugin:omarchy_canvas:xreal_panel_off",
      "Turn the laptop panel off while XREAL glasses are plugged in", true);
  g_xreal.cfg.ultrawide = makeShared<Config::Values::CBoolValue>(
      "plugin:omarchy_canvas:xreal_ultrawide",
      "Switch XREAL One-family glasses to their 32:9 ultrawide mode when plugged in", true);
  g_xreal.cfg.ultrawideScale = makeShared<Config::Values::CFloatValue>(
      "plugin:omarchy_canvas:xreal_ultrawide_scale",
      "Scale for XREAL glasses in ultrawide mode, unless Omarchy's monitor panel saved one (0 leaves it alone)",
      xreal::kUltrawideScale, Config::Values::SFloatValueOptions{.min = 0.0, .max = 4.0});
  HyprlandAPI::addConfigValueV2(handle, g_xreal.cfg.panelOff);
  HyprlandAPI::addConfigValueV2(handle, g_xreal.cfg.ultrawide);
  g_xreal.cfg.shareWorkspaces = makeShared<Config::Values::CBoolValue>(
      "plugin:omarchy_canvas:xreal_share_workspaces",
      "Give XREAL glasses the laptop panel's workspaces, as if they were the same screen", true);
  HyprlandAPI::addConfigValueV2(handle, g_xreal.cfg.ultrawideScale);
  HyprlandAPI::addConfigValueV2(handle, g_xreal.cfg.shareWorkspaces);
  g_xreal.cfg.veil = makeShared<Config::Values::CBoolValue>(
      "plugin:omarchy_canvas:xreal_veil",
      "Keep XREAL glasses black from the plug until they show ultrawide", true);
  HyprlandAPI::addConfigValueV2(handle, g_xreal.cfg.veil);
  HyprlandAPI::addLuaFunction(handle, "omarchy_canvas", "xreal_transition", luaXrealTransition);

  // The one-shot's request before it changes the glasses' mode. "held" once the watcher lock is.
  g_xreal.holdCommand = HyprlandAPI::registerHyprCtlCommand(
      handle, IPC::Socket1::SCommand{
                  "canvas-xreal-hold",
                  IPC::Socket1::COMMAND_MATCH_EXACT,
                  [](const IPC::Socket1::SRequest&) -> IPC::Socket1::SResponse {
                    apply(g_xreal.connection.arm(nowMs()), nullptr);
                    if (!g_xreal.connection.holding()) return std::string("idle");
                    return std::string(takeWatcherLock() ? "held" : "waiting");
                  },
              });

  // The one-shot ended without a mode change: show the glasses now.
  g_xreal.unveilCommand = HyprlandAPI::registerHyprCtlCommand(
      handle, IPC::Socket1::SCommand{
                  "canvas-xreal-unveil",
                  IPC::Socket1::COMMAND_MATCH_EXACT,
                  [](const IPC::Socket1::SRequest&) -> IPC::Socket1::SResponse {
                    xrealTrace("the one-shot says no mode change is coming");
                    apply(g_xreal.connection.unveil(), nullptr);
                    return std::string("ok");
                  },
              });

  auto& ev = Event::bus()->m_events;
  g_xreal.listeners.push_back(ev.render.stage.listen([](Event::SRenderStageEvent e) { onRenderStage(e); }));
  g_xreal.listeners.push_back(ev.monitor.preAdded.listen([](PHLMONITOR mon) { onMonitorPreAdded(mon); }));
  g_xreal.listeners.push_back(ev.monitor.added.listen([](PHLMONITOR mon) { onMonitorAdded(mon); }));
  g_xreal.listeners.push_back(ev.monitor.preRemoved.listen([](PHLMONITOR mon) { onMonitorPreRemoved(mon); }));
  g_xreal.listeners.push_back(ev.monitor.removed.listen([](PHLMONITOR mon) { onMonitorRemoved(mon); }));
  g_xreal.listeners.push_back(ev.config.preReload.listen([]() { onConfigPreReload(); }));
  g_xreal.listeners.push_back(ev.config.reloaded.listen([]() { onConfigReloaded(); }));

  // Glasses already plugged in when the plugin loads. Loading it reloads the config once more, so
  // wait for that to settle: a workspace renumbered in the middle of it would lose its canvas.
  if (g_pEventLoopManager) {
    g_xreal.startupTimer = makeShared<CEventLoopTimer>(
        kStartupSettle,
        [](SP<CEventLoopTimer>, void*) {
          if (!State::monitorState()) return;
          for (const auto& mon : State::monitorState()->monitors()) {
            if (mon && mon->m_enabled) onMonitorAdded(mon);
          }
          // After every monitor, so a panel looked at before the glasses doesn't count as "no
          // glasses" for a moment.
          g_xreal.monitorsSeen = true;
          updateBar();
        },
        nullptr);
    g_pEventLoopManager->addTimer(g_xreal.startupTimer);
  }
}

void removeXreal(HANDLE handle) {
  if (g_xreal.holdCommand) HyprlandAPI::unregisterHyprCtlCommand(handle, g_xreal.holdCommand);
  if (g_xreal.unveilCommand) HyprlandAPI::unregisterHyprCtlCommand(handle, g_xreal.unveilCommand);
  if (g_xreal.veilTimer && g_pEventLoopManager) g_pEventLoopManager->removeTimer(g_xreal.veilTimer);
  showCursors();
  if (g_xreal.startupTimer && g_pEventLoopManager) g_pEventLoopManager->removeTimer(g_xreal.startupTimer);
  if (g_xreal.holdTimer && g_pEventLoopManager) g_pEventLoopManager->removeTimer(g_xreal.holdTimer);
  if (g_xreal.focusTimer && g_pEventLoopManager) g_pEventLoopManager->removeTimer(g_xreal.focusTimer);
  releaseWatcherLock();
  g_xreal = {};
}

}  // namespace omarchy::canvas
