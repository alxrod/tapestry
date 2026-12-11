// SPDX-License-Identifier: MIT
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
//   `hyprctl tapestry-xreal-hold` and waits for "held";
// - the lid: from the plug to the unplug (parked included), the plugin holds a logind
//   lid-switch block, so closing the lid doesn't suspend the laptop (and with it lock it, as
//   Omarchy locks before sleep). logind would only skip the suspend on its own while it counts an
//   external display as lit, which the glasses aren't while parked or blinking out for a mode
//   change. The block lasts exactly as long as the plugin wants it, or Hyprland runs: it ends
//   when the plugin closes its end of a pipe. Unplugged with the lid closed, the laptop suspends
//   as a closed laptop does. The idle lock and screen-off are left as they are;
// - a panel lit anyway while Omarchy's toggle still says off is turned off directly, with the
//   same hl.monitor rule the toggle file holds;
// - workspaces: the glasses are put on the panel's block of ten workspace numbers in Omarchy's
//   own state file (~/.local/state/omarchy/monitors/workspaces), which it reads on a reload. So
//   the panel's workspace 2 is the glasses' workspace 2, layout and all. tapestry.lua keeps
//   Omarchy from renumbering them onto Hyprland's FALLBACK output while the glasses blink out
//   (hl.plugin.tapestry.xreal_transition()), and the workspace showing on the screen that
//   went is shown again on the one that takes over.

#include "xreal.hpp"
#include "xreal_edge_fade.hpp"
#include "xreal_policy.hpp"
#include "glasses_island.hpp"
#include "glasses_row.hpp"
#include "screen_cover.hpp"

#include "hypr_compat.hpp"
#include <hyprland/src/config/values/types/BoolValue.hpp>
#include <hyprland/src/config/values/types/FloatValue.hpp>
#include <hyprland/src/debug/log/Logger.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/ipc/s1/S1.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopTimer.hpp>
#include <hyprland/src/managers/SessionLockManager.hpp>
#include <hyprland/src/managers/input/InputManager.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/pointer/PointerManager.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/render/pass/RectPassElement.hpp>
#include <hyprland/src/render/pass/TexPassElement.hpp>
#include <hyprland/src/state/MonitorState.hpp>
#include <hyprland/src/state/WorkspaceState.hpp>
#include <hyprland/src/workspace/HLWorkspace.hpp>
#include <hyprutils/os/Process.hpp>

#include <aquamarine/backend/Backend.hpp>
#include <aquamarine/input/Input.hpp>
#include <aquamarine/output/Output.hpp>
#include <cairo/cairo.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <functional>
#include <fstream>
#include <iterator>
#include <map>
#include <regex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <unistd.h>

extern "C" {
#include <lua.h>
}

namespace omarchy::canvas {
namespace {

namespace fs = std::filesystem;
using xreal::BarState;
using xreal::barCommandFor;
using xreal::barStateFor;
using xreal::Kind;

constexpr const char* kUltrawideSwitch = "/usr/lib/omarchy-tapestry/xreal-ultrawide";
constexpr const char* kWearWatch = "/usr/lib/omarchy-tapestry/xreal-wear";
// Omarchy loads every file in its toggles directory on each reload; this one turns the glasses'
// output off while they are off the head.
constexpr const char* kGlassesOffToggle = "tapestry-glasses-off.lua";
constexpr auto kHoldTick = std::chrono::milliseconds(100);
constexpr auto kStartupSettle = std::chrono::milliseconds(1500);
// After the screen change, once Omarchy has placed the workspaces.
constexpr auto kFocusSettle = std::chrono::milliseconds(600);
// The workspace to show again is only wanted for so long after its screen went.
constexpr int64_t kFocusWantedMs = 20000;
// After the glasses go, Omarchy's workspace placement still waits for the panel to come back.
constexpr int64_t kTransitionMs = 10000;
// How often to make sure the wear watcher runs while it should.
constexpr auto kWearCheck = std::chrono::milliseconds(10000);
// The panel taking over from parked glasses is black until it has been lit this long, its
// workspace shown and its bar drawn.
constexpr int64_t kPanelQuietMs = 700;
// Black frames to send the glasses before their output goes, and the longest to wait for them.
constexpr int kParkBlackFrames = 3;
// The panel: as many as its swapchain can hold, so no old frame is left to show when it next lights.
constexpr int kPanelBlackFrames = 4;
constexpr auto kParkBlackoutWait = std::chrono::milliseconds(300);

struct XrealConfig {
  SP<Config::Values::CBoolValue> panelOff;
  SP<Config::Values::CBoolValue> ultrawide;
  SP<Config::Values::CFloatValue> ultrawideScale;
  SP<Config::Values::CBoolValue> shareWorkspaces;
  SP<Config::Values::CBoolValue> veil;
  SP<Config::Values::CBoolValue> wearSwitch;
  SP<Config::Values::CFloatValue> edgeFade;
  SP<Config::Values::CFloatValue> edgeFadeCorner;
};

// The edge fade's two strips (left, right), built at the size they are drawn at.
struct EdgeFadeStrips {
  int band = 0;
  int corner = 0;
  int height = 0;
  std::array<SP<Render::ITexture>, 2> tex;
};

struct XrealState {
  XrealConfig cfg;
  EdgeFadeStrips edgeFade;
  // The safe areas last written to safe-area.json.
  std::vector<std::pair<std::string, xreal::SafeInsets>> safeAreas;
  bool safeAreasWritten = false;
  hc::CommandHandle safeAreaCommand;
  xreal::Connection connection;
  // Connectors showing glasses, by name. Their EDID is gone from sysfs once they unplug.
  std::map<std::string, Kind> glasses;
  std::vector<CHyprSignalListener> listeners;
  SP<CEventLoopTimer> holdTimer;
  hc::CommandHandle holdCommand;
  hc::CommandHandle unveilCommand;
  hc::CommandHandle wornCommand;
  SP<CEventLoopTimer> veilTimer;
  SP<CEventLoopTimer> wearTimer;
  // The glasses' connectors while parked, so they are black from their first frame back.
  std::vector<std::string> parkedConnectors;
  // When the panel last lit, and when any monitor last changed mode or layout, for its veil while
  // it takes over from parked glasses: glasses losing video can make the panel set its mode again
  // a moment after it lit.
  int64_t panelShownMs = 0;
  int64_t monitorChangedMs = 0;
  CHyprSignalListener panelModeListener;
  // Back on the head: the workspace the panel showed goes back to the glasses.
  bool unparking = false;
  // What xreal-wear last said: worn or not. Unknown without a watcher (the Air line, or before its
  // first word); cleared when the glasses go.
  std::optional<bool> worn;
  // Off the head: the glasses painted black until a few black frames have gone out, before their
  // output goes. Glasses keep showing the last frame they got, so this is what they come back to.
  bool parkBlackout = false;
  int blackFrames = 0;
  SP<CEventLoopTimer> parkTimer;
  // The same for the panel before it goes off (back on the head, or a plug): a panel keeps its
  // last frame too, and shows it again for a moment as it next lights.
  bool panelBlackout = false;
  int panelBlackFrames = 0;
  std::function<void()> afterPanelBlackout;
  SP<CEventLoopTimer> panelBlackTimer;
  // The panel taking over: watched until a frame reaches it, noted if none does (xreal::PanelWatch).
  xreal::PanelWatch panelWatch;
  std::string panelWatchReason;
  CHyprSignalListener panelPresentListener;
  SP<CEventLoopTimer> panelWatchTimer;
  // Parked glasses were unplugged: the reload that drops their rule is watched for too.
  bool watchPanelAfterReload = false;
  // Glasses whose cursor is drawn in software while veiled, so the veil covers it too.
  std::vector<PHLMONITORREF> cursorLocked;
  // The scale the glasses settle at, when the plugin set one on their return in ultrawide.
  std::optional<double> settleScale;
  int watcherLock = -1;
  // The write end of the pipe whose reader holds the logind lid-switch block; -1 without one.
  int lidBlock = -1;
  // Listening to every lid switch Hyprland has (a laptop has one; tablet-mode switches are skipped).
  struct LidSwitch {
    WP<Aquamarine::ISwitch> device;
    CHyprSignalListener fire;
  };
  std::vector<LidSwitch> lidSwitches;
  SP<CEventLoopTimer> startupTimer;
  SP<CEventLoopTimer> focusTimer;
  // The workspace itself, not its number: Omarchy may renumber it on the way (2 to 32 and back).
  PHLWORKSPACEREF wantedWorkspace;
  int64_t wantedUntilMs = 0;
  std::optional<int64_t> connectionEndedMs;
  // What the bar (and with it the theme) was last told.
  std::optional<BarState> barApplied;
  // Set once the plugin has looked at the monitors after loading. Until then it can't tell
  // whether glasses are in, so the bar is left alone: the config reload that follows every load
  // would otherwise un-gather it while glasses are in, for the 1.5 s until the look, and for good
  // if the shell missed the change back.
  bool monitorsSeen = false;
  // A monitor taken for glasses by `tapestry glasses-simulate on` (xreal::Simulation), its
  // deadline's timer, and the hyprctl command that starts, ends and reports it.
  std::optional<xreal::Simulation> simulation;
  SP<CEventLoopTimer> simulationTimer;
  hc::CommandHandle simulateCommand;
  // A simulation in ultrawide: the monitor rule that puts its own mode, place and scale back.
  std::string simulationRestore;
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
  if (g_xreal.cfg.wearSwitch) s.wear_switch = g_xreal.cfg.wearSwitch->value();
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

// Detached, with output in the journal under tapestry-xreal.
void spawn(std::vector<std::string> argv) {
  std::vector<std::string> args = {"-t", "tapestry-xreal"};
  args.insert(args.end(), argv.begin(), argv.end());
  Hyprutils::OS::CProcess proc("systemd-cat", args);
  if (!proc.runAsync()) {
    LOG(Hyprutils::CLI::LOG_WARN, "tapestry: xreal: could not start {}", argv.front());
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

// --- The lid: closing it doesn't suspend while the glasses are in --------------------------

// `systemd-inhibit --what=handle-lid-switch --mode=block ... cat`, with cat reading a pipe whose
// write end only the plugin has (close-on-exec, so no other child inherits it). The block ends when
// the plugin closes that end, or when Hyprland goes, as the kernel closes it then: cat reads EOF and
// exits, and systemd-inhibit with it. A block left behind by a crash would keep a closed laptop
// awake for good. Started detached (forked twice), so nothing here has to wait on it later.
bool holdLidBlock() {
  if (g_xreal.lidBlock >= 0) return true;
  // Everything the child needs, made before the fork: after it, only async-signal-safe calls.
  std::vector<std::string> args = {"systemd-inhibit", "--what=handle-lid-switch", "--mode=block",
                                   "--who=tapestry",  "--why=XREAL glasses plugged in", "cat"};
  std::vector<char*> argv;
  for (auto& a : args) argv.push_back(a.data());
  argv.push_back(nullptr);
  int fds[2];
  if (pipe2(fds, O_CLOEXEC) != 0) return false;
  const pid_t child = fork();
  if (child < 0) {
    close(fds[0]);
    close(fds[1]);
    return false;
  }
  if (child == 0) {
    if (fork() == 0) {
      setsid();
      dup2(fds[0], STDIN_FILENO);  // dup2 leaves the copy without close-on-exec
      close_range(3, ~0U, 0);      // none of Hyprland's other files
      execvp(argv[0], argv.data());
      _exit(127);
    }
    _exit(0);
  }
  close(fds[0]);
  waitpid(child, nullptr, 0);
  g_xreal.lidBlock = fds[1];
  return true;
}

void releaseLidBlock() {
  if (g_xreal.lidBlock < 0) return;
  close(g_xreal.lidBlock);
  g_xreal.lidBlock = -1;
}

// Held exactly while the glasses are plugged in, parked or not. Looked at after every change the
// connection makes (apply).
void updateLidBlock() {
  // Simulated glasses keep the laptop's lid as it is: closing it suspends as usual.
  const bool want = g_xreal.connection.pluggedIn() && !g_xreal.simulation;
  if (want == (g_xreal.lidBlock >= 0)) return;
  if (want) {
    const bool held = holdLidBlock();
    // Started, not yet granted: `systemd-inhibit --list` shows whether logind took it.
    xrealTrace(held ? "lid: lid-switch block started (systemd-inhibit, who: tapestry)"
                    : "lid: could not start systemd-inhibit; closing the lid may suspend",
               false, true);
    if (!held) LOG(Hyprutils::CLI::LOG_WARN, "tapestry: xreal: could not hold the lid-switch block");
  } else {
    releaseLidBlock();
    xrealTrace("lid: glasses gone; the lid does what logind says again", false, true);
  }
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
  const fs::path tmp = path.string() + ".tapestry";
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
      if (ws && hc::numberedID(ws) == id) return ws;
    }
    return nullptr;
  };
  bool changed = false;
  std::erase_if(entries, [&](const xreal::MergedWorkspace& e) {
    if (e.identity != panel_identity) return false;
    const auto ws = find(e.id);
    if (!ws) return true;  // gone: the record is stale
    if (find(e.origin)) return false;
    hc::changeID(ws, e.origin);
    changed = true;
    return true;
  });
  std::ofstream(path, std::ios::binary | std::ios::trunc) << xreal::formatMerged(entries);
  if (changed) LOG(Hyprutils::CLI::LOG_DEBUG, "tapestry: xreal: workspaces back to the panel's numbers");
}

bool xrealTransition() {
  if (g_xreal.connection.holding()) return true;
  return g_xreal.connectionEndedMs && nowMs() - *g_xreal.connectionEndedMs < kTransitionMs;
}

// hl.plugin.tapestry.xreal_transition() -> true while the glasses blink out or just went.
int luaXrealTransition(lua_State* L) {
  lua_pushboolean(L, xrealTransition() ? 1 : 0);
  return 1;
}

std::string simulatedUltrawideMode() {
  return std::format("{}x{}@60", xreal::kUltrawideWidth, xreal::kUltrawideHeight);
}

double simulatedUltrawideScale() {
  return settings().ultrawide_scale > 0 ? settings().ultrawide_scale : 1.0;
}

// Simulated ultrawide needs a monitor that can show 32:9: one offering the mode, or a headless
// output (any mode), never one that would fall back to something else.
bool canShowUltrawide(const PHLMONITOR& mon) {
  if (observe(mon, Kind::kGlasses).offers_ultrawide) return true;
  const auto backend = mon->m_output ? mon->m_output->getBackend() : nullptr;
  return backend && backend->type() == Aquamarine::AQ_BACKEND_HEADLESS;
}

// hl.plugin.tapestry.xreal_monitor_rules() -> a list of { output, mode, position, scale }: the
// ultrawide scale of the glasses that should have it (xreal::scaleRuleWanted), as monitor rules.
// tapestry.lua applies them on every config pass. The plugin sets the scale at runtime when the
// glasses arrive, and a reload would otherwise show them at Hyprland's own scale until it set it
// again: a jump of the whole desktop seconds after they came back, when a theme change reloads.
int luaXrealMonitorRules(lua_State* L) {
  lua_newtable(L);
  if (!State::monitorState()) return 1;
  const xreal::Settings s = settings();
  int i = 0;
  for (const auto& mon : State::monitorState()->monitors()) {
    if (!mon || !mon->m_enabled || !plainName(mon->m_name)) continue;
    const auto it = g_xreal.glasses.find(mon->m_name);
    if (it == g_xreal.glasses.end()) continue;
    // Simulated in ultrawide: the 32:9 mode it was switched to, which a config pass (a theme set
    // reloads) would otherwise take back to the monitor's own.
    if (g_xreal.simulation && g_xreal.simulation->ultrawide && g_xreal.simulation->connector == mon->m_name) {
      lua_newtable(L);
      lua_pushstring(L, mon->m_name.c_str());
      lua_setfield(L, -2, "output");
      lua_pushstring(L, simulatedUltrawideMode().c_str());
      lua_setfield(L, -2, "mode");
      lua_pushstring(L, std::format("{}x{}", static_cast<int>(mon->m_position.x), static_cast<int>(mon->m_position.y)).c_str());
      lua_setfield(L, -2, "position");
      lua_pushnumber(L, simulatedUltrawideScale());
      lua_setfield(L, -2, "scale");
      lua_rawseti(L, -2, ++i);
      continue;
    }
    if (!xreal::scaleRuleWanted(observe(mon, it->second), s, g_xreal.connection.parked())) continue;
    lua_newtable(L);
    lua_pushstring(L, mon->m_name.c_str());
    lua_setfield(L, -2, "output");
    lua_pushstring(L, "preferred");
    lua_setfield(L, -2, "mode");
    lua_pushstring(L, "auto");
    lua_setfield(L, -2, "position");
    lua_pushnumber(L, s.ultrawide_scale);
    lua_setfield(L, -2, "scale");
    lua_rawseti(L, -2, ++i);
  }
  return 1;
}

// The workspace showing on a screen about to go, to show again on the one that takes over.
// One still waiting to be shown wins: the panel goes, then the glasses blink out for ultrawide
// before it was shown, still on whatever workspace Hyprland gave them.
void rememberWorkspace(const PHLMONITOR& mon, bool replace = false) {
  if (!mon || !mon->m_activeWorkspace) return;
  if (!replace && g_xreal.wantedWorkspace && nowMs() <= g_xreal.wantedUntilMs) return;
  const auto id = hc::numberedID(mon->m_activeWorkspace);
  if (!id || *id <= 0) return;
  g_xreal.wantedWorkspace = mon->m_activeWorkspace;
  g_xreal.wantedUntilMs = nowMs() + kFocusWantedMs;
}

bool focusPending() {
  return g_xreal.wantedWorkspace && nowMs() <= g_xreal.wantedUntilMs;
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
          const auto id = hc::numberedID(ws);
          if (!id || *id <= 0) return;
          spawn({"hyprctl", "dispatch", std::format("hl.dsp.focus({{ workspace = \"{}\" }})", *id)});
        },
        nullptr);
    g_pEventLoopManager->addTimer(g_xreal.focusTimer);
  } else {
    g_xreal.focusTimer->updateTimeout(kFocusSettle);
  }
}

// The bar's side widgets beside the clock while the glasses show, on every screen: with them the
// panel is off, and the bar has one layout for all. Parked, the panel has the screen to itself and
// gets its own bar back; the shell redraws every bar at a switch, which neither screen shows: the
// glasses are off by then, and the panel is still black under its veil (and the reverse coming
// back, where the glasses' veil waits for the island, which only a gathered bar has).
// `tapestry bar` keeps both directions a no-op when already done, so a stale layout from a
// session that ended with the glasses in is put back at the first check.
void updateBar() {
  if (!g_xreal.monitorsSeen) return;
  const BarState state = barStateFor(g_xreal.connection.connected(), g_xreal.connection.parked());
  if (g_xreal.barApplied == state) return;
  g_xreal.barApplied = state;
  // Under a screen cover (a simulated switch) the cover lifts once the bar and theme are done.
  spawn(releasingCover(barCommandFor(state)));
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
  // The lid needs nothing here: its block lasts the whole plug (updateLidBlock).
  if (!g_xreal.holdTimer && g_pEventLoopManager) {
    g_xreal.holdTimer = makeShared<CEventLoopTimer>(
        kHoldTick, [](SP<CEventLoopTimer>, void*) { onHoldTick(); }, nullptr);
    g_pEventLoopManager->addTimer(g_xreal.holdTimer);
  } else if (g_xreal.holdTimer) {
    g_xreal.holdTimer->updateTimeout(kHoldTick);
  }
  LOG(Hyprutils::CLI::LOG_DEBUG, "tapestry: xreal: glasses changing mode; holding the panel off");
}

void endHold() {
  if (g_xreal.holdTimer) g_xreal.holdTimer->updateTimeout(std::nullopt);
  releaseWatcherLock();
}

// --- The veil: the screen taking over black until it has settled ----------------------------

// The glasses from the plug until they show ultrawide, or the panel taking over from parked ones.
// Whether the veil draws black over this monitor this frame.
bool blackedOut(const PHLMONITOR& mon) {
  return mon && g_xreal.panelBlackout && xreal::builtInConnector(mon->m_name);
}

// Simulated glasses off the head (`tapestry glasses-simulate unworn`): parked, with their one
// screen kept on and black where real glasses would have turned their output off.
bool simulatedOffHead(const PHLMONITOR& mon) {
  return mon && g_xreal.simulation && g_xreal.connection.parked() && mon->m_name == g_xreal.simulation->connector;
}

bool veiledMonitor(const PHLMONITOR& mon) {
  // Going off for the panel, or dark off the head with the lid closed: black, cursor included.
  if (mon && (g_xreal.parkBlackout || g_xreal.connection.dark()) && g_xreal.glasses.contains(mon->m_name)) {
    return true;
  }
  if (simulatedOffHead(mon)) return true;
  if (!mon || !g_xreal.connection.veiled()) return false;
  if (g_xreal.connection.veilOnPanel()) return xreal::builtInConnector(mon->m_name);
  return g_xreal.glasses.contains(mon->m_name) ||
         std::ranges::find(g_xreal.parkedConnectors, mon->m_name) != g_xreal.parkedConnectors.end();
}

void damageAll() {
  if (!g_pHyprRenderer || !State::monitorState()) return;
  for (const auto& mon : State::monitorState()->monitors()) {
    if (mon) g_pHyprRenderer->damageMonitor(mon);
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

// The panel taking over: lit a moment, its workspace shown.
bool panelSettled(const PHLMONITOR& mon) {
  const int64_t last = std::max(g_xreal.panelShownMs, g_xreal.monitorChangedMs);
  return mon->m_enabled && g_xreal.panelShownMs > 0 && nowMs() - last >= kPanelQuietMs && !focusPending();
}

void watchPanel(const std::string& reason);

void onVeilTick() {
  // The panel's veil lifting: from here on what Hyprland draws has to reach it.
  const bool on_panel = g_xreal.connection.veilOnPanel();
  if (g_xreal.connection.settling() && State::monitorState()) {
    for (const auto& mon : State::monitorState()->monitors()) {
      if (!veiledMonitor(mon)) continue;
      if (!(on_panel ? panelSettled(mon) : glassesSettled(mon))) continue;
      xrealTrace(std::format("settled: scale {:.3f}", mon->m_scale));
      const auto act = g_xreal.connection.settled();
      apply(act, nullptr);
      if (on_panel && act.unveil) watchPanel("its veil lifted");
      return;
    }
  }
  const auto deadline = g_xreal.connection.veilDeadline();
  if (deadline && nowMs() >= *deadline) xrealTrace("deadline reached");
  const auto act = g_xreal.connection.veilTick(nowMs());
  if (act.unveil) {
    apply(act, nullptr);
    if (on_panel) watchPanel("its veil lifted at the deadline");
  } else {
    scheduleVeil();
  }
}

// A hardware cursor is its own plane, out of reach of anything drawn in the frame: while veiled,
// the glasses draw theirs in software, under the veil.
void hideCursors() {
  if (!State::monitorState() || !Pointer::mgr()) return;
  for (const auto& mon : State::monitorState()->monitors()) {
    if (!veiledMonitor(mon)) continue;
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
  return !focusPending() && glassesIslandSettled(mon, xreal::kIslandQuietMs);
}

// Last in every frame of veiled glasses, over windows, layers and the cursor alike.
void park();

// The black frames are out (or took too long): now the glasses' output can go.
void finishParkBlackout() {
  if (!g_xreal.parkBlackout) return;
  xrealTrace(std::format("glasses black ({} frames); output off", g_xreal.blackFrames));
  park();
  g_xreal.parkBlackout = false;
}

void finishPanelBlackout() {
  if (!g_xreal.panelBlackout) return;
  g_xreal.panelBlackout = false;
  xrealTrace("panel blackout ends", false, true);
  xrealTrace(std::format("panel black ({} frames); panel off", g_xreal.panelBlackFrames));
  if (auto then = std::move(g_xreal.afterPanelBlackout)) then();
  g_xreal.afterPanelBlackout = nullptr;
}

void hideCursors();

// Paint the lit panel black for a few frames, then run `then` (which turns it off). Without a lit
// panel, `then` runs at once.
void blackOutPanelThen(std::function<void()> then) {
  const auto panel = builtInMonitor();
  if (!panel || !panel->m_enabled || !g_pEventLoopManager) {
    then();
    return;
  }
  if (g_xreal.panelBlackout) {
    // Already on its way off: run this too once it is black.
    auto before = std::move(g_xreal.afterPanelBlackout);
    g_xreal.afterPanelBlackout = [before = std::move(before), then = std::move(then)] {
      if (before) before();
      then();
    };
    return;
  }
  g_xreal.panelBlackout = true;
  g_xreal.panelBlackFrames = 0;
  xrealTrace("panel blackout starts", false, true);  // the start of a put-on's trace
  g_xreal.afterPanelBlackout = std::move(then);
  if (g_pHyprRenderer) g_pHyprRenderer->damageMonitor(panel);
  panel->scheduleFrame(Aquamarine::IOutput::AQ_SCHEDULE_ANIMATION);
  if (!g_xreal.panelBlackTimer) {
    g_xreal.panelBlackTimer = makeShared<CEventLoopTimer>(
        kParkBlackoutWait, [](SP<CEventLoopTimer>, void*) { finishPanelBlackout(); }, nullptr);
    g_pEventLoopManager->addTimer(g_xreal.panelBlackTimer);
  } else {
    g_xreal.panelBlackTimer->updateTimeout(kParkBlackoutWait);
  }
}

// --- The panel watch: a frame has to reach the panel once it has taken over -----------------

void onPanelWatchTick();

void schedulePanelWatch(std::chrono::milliseconds wait) {
  if (!g_pEventLoopManager) return;
  if (!g_xreal.panelWatchTimer) {
    g_xreal.panelWatchTimer = makeShared<CEventLoopTimer>(
        wait, [](SP<CEventLoopTimer>, void*) { onPanelWatchTick(); }, nullptr);
    g_pEventLoopManager->addTimer(g_xreal.panelWatchTimer);
  } else {
    g_xreal.panelWatchTimer->updateTimeout(wait);
  }
}

void stopPanelWatch() {
  g_xreal.panelWatch.cancel();
  g_xreal.panelPresentListener.reset();
  if (g_xreal.panelWatchTimer) g_xreal.panelWatchTimer->updateTimeout(std::nullopt);
}

void onPanelPresented() {
  const auto took = g_xreal.panelWatch.presented(nowMs());
  if (!took) return;  // the listener goes at the next tick, not from inside its own signal
  xrealTrace(std::format("panel: a frame reached it {} ms after {}", *took, g_xreal.panelWatchReason), false,
             true);
}

// Ask the panel for a frame, and listen for one reaching the screen.
void askPanelForFrame(const PHLMONITOR& panel) {
  g_xreal.panelPresentListener = panel->m_events.presented.listen([](Time::steady_tp) { onPanelPresented(); });
  if (g_pHyprRenderer) g_pHyprRenderer->damageMonitor(panel);
  panel->scheduleFrame(Aquamarine::IOutput::AQ_SCHEDULE_ANIMATION);
}

void watchPanel(const std::string& reason) {
  stopPanelWatch();
  const auto panel = builtInMonitor();
  if (!panel || !panel->m_enabled || !panel->m_dpmsStatus || !panel->m_output) {
    xrealTrace(std::format("panel: {}, but it isn't lit ({}); not watched", reason,
                           !panel                ? "no panel"
                           : !panel->m_enabled   ? "disabled"
                           : !panel->m_dpmsStatus ? "DPMS off"
                                                  : "no output"),
               false, true);
    return;
  }
  g_xreal.panelWatchReason = reason;
  g_xreal.panelWatch.arm(nowMs());
  askPanelForFrame(panel);
  schedulePanelWatch(std::chrono::milliseconds(xreal::kPanelFrameMs));
}

void onPanelWatchTick() {
  const auto panel = builtInMonitor();
  if (!panel || !panel->m_enabled || !panel->m_output) {
    if (g_xreal.panelWatch.watching()) xrealTrace("panel: went off while watched; watch ends", false, true);
    stopPanelWatch();
    return;
  }
  if (!panel->m_dpmsStatus) {
    // Blanked by something else (idle, the lid).
    if (g_xreal.panelWatch.watching()) xrealTrace("panel: blanked while watched; watch ends", false, true);
    stopPanelWatch();
    return;
  }
  switch (g_xreal.panelWatch.tick(nowMs())) {
    case xreal::PanelWatch::Verdict::kWait:
      if (const auto deadline = g_xreal.panelWatch.deadline()) {
        schedulePanelWatch(std::chrono::milliseconds(std::max<int64_t>(0, *deadline - nowMs())));
      } else {
        stopPanelWatch();  // a frame came: done
      }
      return;
    case xreal::PanelWatch::Verdict::kNoFrame:
      // Only noted: the plugin leaves the panel's DPMS alone (see xreal::PanelWatch).
      xrealTrace(std::format("panel: no frame reached it in {} ms after {} (output {}); left as it is",
                             xreal::kPanelFrameMs, g_xreal.panelWatchReason,
                             panel->m_output->state->state().enabled ? "on" : "off"),
                 false, true);
      LOG(Hyprutils::CLI::LOG_WARN, "tapestry: xreal: no frame reached {} in {} ms after {}", panel->m_name,
          xreal::kPanelFrameMs, g_xreal.panelWatchReason);
      stopPanelWatch();
      return;
  }
}

// --- The edge fade: the glasses' screen going to black at its left and right edges ----------

// One side's black, `band` wide down the middle of the edge and `band` + `corner` wide at the top
// and bottom, where it rounds the clear middle's corners. `left`: the edge is on its left.
SP<Render::ITexture> edgeFadeStrip(int band, int corner, int height, bool left) {
  const int w = band + corner;
  cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, height);
  if (!surf || cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS) {
    if (surf) cairo_surface_destroy(surf);
    return nullptr;
  }
  cairo_surface_flush(surf);
  auto* data = cairo_image_surface_get_data(surf);
  const int stride = cairo_image_surface_get_stride(surf);
  for (int j = 0; j < height; ++j) {
    auto* row = reinterpret_cast<uint32_t*>(data + j * stride);
    for (int i = 0; i < w; ++i) {
      const double x = (left ? i : w - 1 - i) + 0.5;  // the pixel's center, in from the edge
      const double black = xreal::edgeFadeBlackAt(x, j + 0.5, height, band, corner);
      row[i] = static_cast<uint32_t>(std::lround(black * 255.0)) << 24;  // black, premultiplied
    }
  }
  cairo_surface_mark_dirty(surf);
  auto tex = g_pHyprRenderer->createTexture(surf);
  cairo_surface_destroy(surf);
  return tex;
}

// The fade on this monitor as renderEdgeFade draws it: none unless it shows glasses.
xreal::EdgeFadeShape edgeFadeShapeOf(const PHLMONITOR& mon) {
  if (!mon || !g_xreal.glasses.contains(mon->m_name)) return {};
  return xreal::edgeFadeShape(g_xreal.cfg.edgeFade ? g_xreal.cfg.edgeFade->value() : 0.0,
                              g_xreal.cfg.edgeFadeCorner ? g_xreal.cfg.edgeFadeCorner->value() : 0.0,
                              mon->m_pixelSize.x, std::lround(mon->m_pixelSize.y));
}

// Over everything on the glasses, last in the frame: black down the left and right edges.
void renderEdgeFade(Render::CRenderContext& ctx, const PHLMONITOR& mon) {
  const double w = mon->m_pixelSize.x;
  const int h = static_cast<int>(std::lround(mon->m_pixelSize.y));
  const auto [band, corner] = edgeFadeShapeOf(mon);
  const int side = band + corner;
  if (band <= 0 || h <= 0) return;
  auto& strips = g_xreal.edgeFade;
  if (strips.band != band || strips.corner != corner || strips.height != h) {
    strips = {.band = band,
              .corner = corner,
              .height = h,
              .tex = {edgeFadeStrip(band, side - band, h, true), edgeFadeStrip(band, side - band, h, false)}};
  }
  const std::array<CBox, 2> boxes = {CBox{0, 0, double(side), double(h)},
                                     CBox{w - side, 0, double(side), double(h)}};
  for (size_t i = 0; i < boxes.size(); ++i) {
    if (!strips.tex[i]) continue;
    CTexPassElement::SRenderData td;
    td.tex = strips.tex[i];
    td.box = boxes[i];
    hc::addPass(ctx, makeUnique<CTexPassElement>(td));
  }
}

// --- The safe area: where UI keeps clear of the edge fade ------------------------------------

std::vector<std::pair<std::string, xreal::SafeInsets>> safeAreas() {
  std::vector<std::pair<std::string, xreal::SafeInsets>> out;
  if (!State::monitorState()) return out;
  for (const auto& mon : State::monitorState()->monitors())
    if (mon && mon->m_enabled) out.emplace_back(mon->m_name, xrealSafeArea(mon));
  return out;
}

// $XDG_RUNTIME_DIR/tapestry/safe-area.json, which the shell plugins watch; empty without a
// runtime dir.
fs::path safeAreaFile() {
  const char* runtime = std::getenv("XDG_RUNTIME_DIR");
  if (!runtime || !*runtime) return {};
  return fs::path(runtime) / "tapestry" / "safe-area.json";
}

// Write the file when a screen's safe area changes: glasses in or out, a scale or a fade setting
// changed. Checked every frame (a few numbers a screen), so nothing that moves it is missed.
void publishSafeAreas() {
  auto now = safeAreas();
  if (g_xreal.safeAreasWritten && now == g_xreal.safeAreas) return;
  // Tried once per change, not every frame after a failed write.
  g_xreal.safeAreas = now;
  g_xreal.safeAreasWritten = true;
  const auto path = safeAreaFile();
  if (path.empty()) return;
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  const auto tmp = fs::path(path).concat(".tmp");
  {
    std::ofstream out(tmp, std::ios::trunc);
    out << xreal::safeAreasJson(now) << '\n';
    if (!out) return;
  }
  fs::rename(tmp, path, ec);  // whole, never half-written, for the shell's file watch
}

void onRenderStage(const hc::RenderStageEvent& event) {
  if (event.stage == RENDER_POST && g_xreal.panelBlackout && event.monitor &&
      xreal::builtInConnector(event.monitor->m_name)) {
    xrealTrace(std::format("panel black frame {}", g_xreal.panelBlackFrames + 1), false, true);
    if (++g_xreal.panelBlackFrames >= kPanelBlackFrames) {
      finishPanelBlackout();
    } else {
      // Damage alone doesn't bring the panel's next frame soon: ask for it.
      if (g_pHyprRenderer) g_pHyprRenderer->damageMonitor(event.monitor);
      event.monitor->scheduleFrame(Aquamarine::IOutput::AQ_SCHEDULE_ANIMATION);
    }
    return;
  }
  if (event.stage == RENDER_POST && g_xreal.parkBlackout && event.monitor &&
      g_xreal.glasses.contains(event.monitor->m_name)) {
    if (++g_xreal.blackFrames >= kParkBlackFrames) {
      finishParkBlackout();
    } else {
      if (g_pHyprRenderer) g_pHyprRenderer->damageMonitor(event.monitor);  // another black frame
      event.monitor->scheduleFrame(Aquamarine::IOutput::AQ_SCHEDULE_ANIMATION);
    }
    return;
  }
  if (event.stage != RENDER_LAST_MOMENT || !event.context || !event.monitor || !g_pHyprRenderer) return;
  publishSafeAreas();
  auto& ctx = event.context->get();
  if (ctx.m_mode != Render::RENDER_MODE_NORMAL) return;
  if (!veiledMonitor(event.monitor) && !blackedOut(event.monitor)) {
    if (g_xreal.glasses.contains(event.monitor->m_name)) renderEdgeFade(ctx, event.monitor);
    return;
  }
  CRectPassElement::SRectData rd;
  rd.box = CBox{0, 0, event.monitor->m_pixelSize.x, event.monitor->m_pixelSize.y};
  rd.color = CHyprColor(0.0, 0.0, 0.0, 1.0);
  hc::addPass(ctx, makeUnique<CRectPassElement>(rd));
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

// --- Off the head: the panel takes over ----------------------------------------------------

fs::path togglesDir() {
  return stateHome() / "omarchy/toggles/hypr";
}

// The panel's scale as Omarchy keeps it for turning the panel back on (its clamshell watcher reads
// the same file), else 1.
std::string panelScale() {
  std::string text = readFile(togglesDir() / "internal-monitor-scale");
  while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.pop_back();
  static const std::regex kScale("^[0-9]+([.][0-9]+)?$");
  return std::regex_match(text, kScale) ? text : "1";
}

// Monitor rules applied at once, in one go, with no config reload: a reload sets every monitor's
// mode again, and each of those shows on the glasses as a blink to black.
void evalRules(const std::string& rules) {
  if (!rules.empty()) spawn({"hyprctl", "eval", rules});
}

// Off: the panel on, then the glasses' output off, in one step, so there is never no screen for
// the workspaces to fall back to. The toggles say the same for later reloads, and for Omarchy, which
// would otherwise light the panel itself: the glasses' own toggle off, Omarchy's "laptop display
// off" gone. Hyprland watches every toggle file it loaded and reloads when one changes, so that
// reload comes a moment after the rules, while the panel is still black under its veil.
std::string parkRules() {
  std::string rules;
  if (const auto panel = builtInMonitor(); panel && plainName(panel->m_name)) {
    rules += std::format(
        "hl.monitor({{ output = \"{}\", disabled = false, mode = \"preferred\", position = \"auto\", scale = {} }})\n",
        panel->m_name, panelScale());
  }
  return rules;
}

void park() {
  std::string off;
  for (const auto& name : g_xreal.parkedConnectors) {
    if (plainName(name)) off += std::format("hl.monitor({{ output = \"{}\", disabled = true }})\n", name);
  }
  if (off.empty()) return;
  evalRules(parkRules() + off);
  updateBar();  // the laptop's own bar, while the panel lights under its veil
  std::error_code ec;
  fs::create_directories(togglesDir(), ec);
  std::ofstream(togglesDir() / kGlassesOffToggle, std::ios::trunc) << off;
  fs::remove(togglesDir() / "internal-monitor-disable.lua", ec);
}

// Back on: the panel black first, while nothing else changes (a toggle changed now would reload
// and turn it off before its black frames went out), then the glasses on at their ultrawide scale
// and the panel off, and the toggles to match. Black is what the panel shows when it next lights:
// a panel keeps its last frame.
void unpark(bool panel_off) {
  const double scale = settings().ultrawide_scale > 0 ? settings().ultrawide_scale : 1.0;
  std::string rules;
  for (const auto& name : g_xreal.parkedConnectors) {
    if (!plainName(name)) continue;
    rules += std::format(
        "hl.monitor({{ output = \"{}\", disabled = false, mode = \"preferred\", position = \"auto\", scale = {:.3f} }})\n",
        name, scale);
  }
  std::string panel_rule;
  if (panel_off) {
    if (const auto panel = builtInMonitor(); panel && plainName(panel->m_name)) {
      panel_rule = std::format("hl.monitor({{ output = \"{}\", disabled = true }})\n", panel->m_name);
    }
  }
  blackOutPanelThen([rules = rules + panel_rule, panel_rule] {
    evalRules(rules);
    std::error_code ec;
    if (!panel_rule.empty()) std::ofstream(togglesDir() / "internal-monitor-disable.lua", std::ios::trunc) << panel_rule;
    fs::remove(togglesDir() / kGlassesOffToggle, ec);
  });
}

// Unplugged while parked: the toggle goes, and a reload drops the rule keeping their connector
// off, or the next plug would stay dark.
void forgetPark() {
  std::error_code ec;
  fs::remove(togglesDir() / kGlassesOffToggle, ec);
  g_xreal.parkedConnectors.clear();
  g_xreal.watchPanelAfterReload = true;
  spawn({"omarchy-restart-hyprctl"});
}

// The wear watcher holds this lock while it runs.
bool wearWatcherRunning() {
  const char* runtime = std::getenv("XDG_RUNTIME_DIR");
  if (!runtime || !*runtime) return true;  // it couldn't run either
  const std::string path = std::string(runtime) + "/omarchy-canvas/xreal-glasses/wear.lock";
  const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) return false;
  const bool free = flock(fd, LOCK_EX | LOCK_NB) == 0;
  close(fd);  // releases it again if taken
  return !free;
}

// The watcher stopped while the glasses are in, or while the panel stands in for them: without it,
// nothing would bring the glasses back. Looked at every kWearCheck, and right after a reload that
// turned wear detection off.
void onWearCheck() {
  // Wear detection turned off (`tapestry wear off`) while the glasses were off the head:
  // they come back as if put on, and stay on from then.
  // Simulated glasses are taken off and put on by hand, wear detection on for them or not.
  if ((g_xreal.connection.parked() || g_xreal.connection.dark()) && !settings().wear_switch && !g_xreal.simulation) {
    xrealTrace("wear detection off: unparking", false, true);
    apply(g_xreal.connection.worn(true, settings(), nowMs()), nullptr);
  }
  const bool ultrawide = std::ranges::any_of(g_xreal.glasses, [](const auto& g) {
    return g.second == Kind::kUltrawideGlasses;
  });
  // Simulated glasses have no sensor to watch.
  const bool wanted =
      !g_xreal.simulation && (g_xreal.connection.parked() || (g_xreal.connection.connected() && ultrawide));
  if (wanted && !wearWatcherRunning()) {
    LOG(Hyprutils::CLI::LOG_DEBUG, "tapestry: xreal: wear watcher not running; starting it");
    spawn({"python3", "-I", kWearWatch});
  }
  if (g_xreal.wearTimer) g_xreal.wearTimer->updateTimeout(kWearCheck);
}

// A toggle left from a session that ended parked would keep plugged-in glasses dark.
void clearStalePark() {
  std::error_code ec;
  if (fs::remove(togglesDir() / kGlassesOffToggle, ec)) spawn({"omarchy-restart-hyprctl"});
}

void applyActions(const xreal::Actions& act, const PHLMONITOR& mon);

PHLMONITOR simulatedMonitor() {
  if (!g_xreal.simulation || !State::monitorState()) return nullptr;
  for (const auto& mon : State::monitorState()->monitors()) {
    if (mon && mon->m_name == g_xreal.simulation->connector) return mon;
  }
  return nullptr;
}

// A park of simulated glasses. Real ones go black, their output goes and the panel lights in their
// place; here one screen is both, so it stays on, black from now on (veiledMonitor), and stops being
// glasses: the island, the edge fade and Working mode's row go as they do with the panel, and the
// bar goes back to the laptop's (parked). The workspace it showed is carried across as on a park.
void parkSimulated() {
  const std::string name = g_xreal.simulation->connector;
  const auto mon = simulatedMonitor();
  if (mon) rememberWorkspace(mon, true);
  g_xreal.glasses.erase(name);
  forgetGlassesIsland(name);
  xrealTrace(std::format("simulate: {} off the head: black, the laptop's layout", name), false, true);
  hideCursors();
  damageAll();
  updateBar();
  syncGlassesRowsSoon();
  showWantedWorkspace();
}

// Back on: glasses again, shown, with the workspace the stand-in panel showed, as on an unpark.
void unparkSimulated() {
  const std::string name = g_xreal.simulation->connector;
  const auto mon = simulatedMonitor();
  if (mon) rememberWorkspace(mon, true);
  g_xreal.glasses[name] = Kind::kGlasses;
  xrealTrace(std::format("simulate: {} back on the head", name), false, true);
  showCursors();
  hideCursors();  // still black for another reason (dark under a closed lid)
  damageAll();
  updateBar();
  syncGlassesRowsSoon();
  showWantedWorkspace();
}

void apply(const xreal::Actions& act, const PHLMONITOR& mon) {
  applyActions(act, mon);
  updateLidBlock();
}

void applyActions(const xreal::Actions& act, const PHLMONITOR& mon) {
  // First: the unpark below can return early, and a lid closing over the panel unparks into dark.
  if (act.darken || act.undarken) {
    xrealTrace(act.darken ? "dark: off the head with the lid closed" : "dark: shown again", false, true);
    // Cursors locked for what is still black stay so; the rest are given back.
    showCursors();
    hideCursors();
    damageAll();
  }
  if (act.park && g_xreal.simulation) {
    parkSimulated();
  } else if (act.park) {
    g_xreal.parkedConnectors.clear();
    for (const auto& [name, kind] : g_xreal.glasses) g_xreal.parkedConnectors.push_back(name);
    if (State::monitorState()) {
      for (const auto& m : State::monitorState()->monitors()) {
        if (m && g_xreal.glasses.contains(m->m_name)) rememberWorkspace(m, true);
      }
    }
    // Black first: the glasses hold whatever they showed last once their output goes.
    xrealTrace("park: glasses black, then the panel");
    g_xreal.parkBlackout = true;
    g_xreal.blackFrames = 0;
    hideCursors();
    damageAll();
    if (g_pEventLoopManager) {
      if (!g_xreal.parkTimer) {
        g_xreal.parkTimer = makeShared<CEventLoopTimer>(
            kParkBlackoutWait, [](SP<CEventLoopTimer>, void*) { finishParkBlackout(); }, nullptr);
        g_pEventLoopManager->addTimer(g_xreal.parkTimer);
      } else {
        g_xreal.parkTimer->updateTimeout(kParkBlackoutWait);
      }
    } else {
      finishParkBlackout();
    }
  }
  if (act.unpark && g_xreal.simulation) {
    unparkSimulated();
  } else if (act.unpark) {
    const bool never_left = g_xreal.parkBlackout;
    if (never_left) {
      // Back on before their output even went: nothing to undo but the black.
      g_xreal.parkBlackout = false;
      g_xreal.unparking = false;
      unpark(settings().panel_off);
      apply(g_xreal.connection.unveil(), nullptr);
      damageAll();
      return;
    }
    if (const auto panel = builtInMonitor(); panel && panel->m_enabled) rememberWorkspace(panel, true);
    g_xreal.unparking = true;
    unpark(settings().panel_off);
  }
  // Simulated glasses ended off the head: their screen was never turned off, so there is no rule
  // to drop and nothing to reload; endSimulation makes it no longer glasses.
  if (act.forget_park && !g_xreal.simulation) forgetPark();
  if (act.start_wear_watch) spawn({"python3", "-I", kWearWatch});
  if (act.veil || act.unveil) {
    if (act.veil && !g_xreal.connection.settling()) xrealTrace("veil: black until ultrawide", true);
    else if (act.veil) xrealTrace(std::format("veil: settling on {}", mon ? mon->m_name : "?"));
    else xrealTrace("veil: lifted", false, true);
    scheduleVeil();
    if (act.unveil) {
      showCursors();
      hideCursors();  // still black for another reason (dark glasses)
      g_xreal.settleScale.reset();
    } else {
      hideCursors();
    }
    damageAll();
    LOG(Hyprutils::CLI::LOG_DEBUG, "tapestry: xreal: glasses {}", act.unveil ? "shown" : "kept black");
  }
  if (act.begin_hold) beginHold();
  if (act.end_hold) endHold();
  if (act.recover_panel) spawn({"omarchy-hyprland-monitor-internal", "recover"});
  if (act.disable_panel) {
    if (!panelOffToggle()) {
      blackOutPanelThen([] {
        if (!quietPanelOff()) spawn({"omarchy-hyprland-monitor-internal", "off"});
      });
    } else if (State::monitorState()) {
      // Omarchy's off would see its toggle on and do nothing.
      for (const auto& panel : State::monitorState()->monitors()) {
        if (!panel || !panel->m_enabled || !xreal::builtInConnector(panel->m_name) ||
            !plainName(panel->m_name)) {
          continue;
        }
        const std::string rule = std::format("hl.monitor({{ output = \"{}\", disabled = true }})", panel->m_name);
        blackOutPanelThen([rule] { spawn({"hyprctl", "eval", rule}); });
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

// --- Simulated glasses: a monitor taken for glasses (xreal::Simulation) ---------------------

bool simulatedOn(const std::string& connector) {
  return g_xreal.simulation && g_xreal.simulation->connector == connector;
}

// As an unplug: the connection ends and, unless real glasses are taking over (`bar` false), the
// laptop's bar and theme come back.
void endSimulation(bool bar, const char* why) {
  if (!g_xreal.simulation) return;
  const std::string name = g_xreal.simulation->connector;
  // Off the head: unplugged while parked or dark, as the wear watcher reports an unplug.
  if (g_xreal.connection.parked() || g_xreal.connection.dark()) {
    apply(g_xreal.connection.gone(), nullptr);
    damageAll();
  }
  const bool was_ultrawide = g_xreal.simulation->ultrawide;
  g_xreal.simulation.reset();
  if (g_xreal.simulationTimer) g_xreal.simulationTimer->updateTimeout(std::nullopt);
  // Back to the monitor's own mode, place and scale, from before it went ultrawide.
  if (was_ultrawide && !g_xreal.simulationRestore.empty()) spawn({"hyprctl", "eval", g_xreal.simulationRestore});
  g_xreal.simulationRestore.clear();
  g_xreal.glasses.erase(name);
  forgetGlassesIsland(name);
  xrealTrace(std::format("simulate: {} no longer glasses ({})", name, why), false, true);
  LOG(Hyprutils::CLI::LOG_DEBUG, "tapestry: xreal: simulated glasses on {} ended: {}", name, why);
  // No USB device to hold for: the connection ends here, as when glasses are pulled out.
  if (g_xreal.glasses.empty()) apply(g_xreal.connection.removed(false, nowMs()), nullptr);
  if (bar) updateBar();
  syncGlassesRowsSoon();
  damageAll();
}

void scheduleSimulationEnd() {
  if (!g_pEventLoopManager) return;
  const auto until = g_xreal.simulation ? g_xreal.simulation->until_ms : std::nullopt;
  const auto wait = until ? std::optional(std::chrono::milliseconds(std::max<int64_t>(*until - nowMs(), 0)))
                          : std::nullopt;
  if (!g_xreal.simulationTimer) {
    if (!wait) return;
    g_xreal.simulationTimer = makeShared<CEventLoopTimer>(
        *wait,
        [](SP<CEventLoopTimer>, void*) {
          if (g_xreal.simulation && g_xreal.simulation->until_ms && nowMs() >= *g_xreal.simulation->until_ms) {
            coverThen([] {
              if (g_xreal.simulation && g_xreal.simulation->until_ms && nowMs() >= *g_xreal.simulation->until_ms) {
                endSimulation(true, "its time ran out");
              }
            });
          }
        },
        nullptr);
    g_pEventLoopManager->addTimer(g_xreal.simulationTimer);
  } else {
    g_xreal.simulationTimer->updateTimeout(wait);
  }
}

// The monitor arrives as glasses would, through the same connection; only what needs real glasses
// is left out (xreal::simulatedSettings, and Kind::kGlasses: no ultrawide switch, no wear watcher).
void startSimulation(const PHLMONITOR& mon, std::optional<int64_t> seconds, bool ultrawide = false) {
  const std::optional<int64_t> until =
      seconds ? std::optional<int64_t>(nowMs() + *seconds * 1000) : std::nullopt;
  if (simulatedOn(mon->m_name)) {
    g_xreal.simulation->until_ms = until;  // asked again: only the deadline changes
    scheduleSimulationEnd();
    return;
  }
  endSimulation(false, "moved to another monitor");
  g_xreal.simulation = xreal::Simulation{mon->m_name, until, ultrawide};
  g_xreal.glasses[mon->m_name] = Kind::kGlasses;
  g_xreal.connectionEndedMs.reset();
  xrealTrace(std::format("simulate: {} shown as glasses{}", mon->m_name,
                         seconds ? std::format(" for {} s", *seconds) : std::string()),
             false, true);
  const auto s = xreal::simulatedSettings(settings());
  apply(g_xreal.connection.arrived(observe(mon, Kind::kGlasses), s, nowMs()), mon);
  if (ultrawide) {
    // As One-family glasses after a plug: 32:9 at the ultrawide scale, where the monitor is.
    const std::string pos =
        std::format("{}x{}", static_cast<int>(mon->m_position.x), static_cast<int>(mon->m_position.y));
    g_xreal.simulationRestore = std::format(
        "hl.monitor({{ output = \"{}\", mode = \"{}x{}@{:.3f}\", position = \"{}\", scale = {:.3f} }})", mon->m_name,
        static_cast<int>(mon->m_pixelSize.x), static_cast<int>(mon->m_pixelSize.y), mon->m_refreshRate, pos,
        mon->m_scale);
    spawn({"hyprctl", "eval",
           std::format("hl.monitor({{ output = \"{}\", mode = \"{}\", position = \"{}\", scale = {:.3f} }})",
                       mon->m_name, simulatedUltrawideMode(), pos, simulatedUltrawideScale())});
  }
  updateBar();
  scheduleSimulationEnd();
  syncGlassesRowsSoon();
  damageAll();
}

std::string onSimulateCommand(std::string_view args) {
  const auto req = xreal::parseSimulate(args);
  if (!req) return "usage: tapestry-xreal-simulate on <monitor> [seconds] [ultrawide] | off | worn | unworn | status";
  using Verb = xreal::SimulateRequest::Verb;
  const bool real = g_xreal.connection.connected() || g_xreal.connection.parked();
  // A switch either way happens under a screen cover (screen_cover.hpp), so it runs a frame or two
  // later; the reply says what it will be.
  if (req->verb == Verb::kOff && g_xreal.simulation) {
    coverThen([] { endSimulation(true, "turned off"); });
    return xreal::simulateStatus(std::nullopt, real, nowMs());
  }
  if (req->verb == Verb::kWorn || req->verb == Verb::kUnworn) {
    if (!g_xreal.simulation) {
      if (g_xreal.connection.connected() || g_xreal.connection.parked()) {
        return "refused: real XREAL glasses are plugged in; their wear sensor says whether they are worn";
      }
      return "refused: no glasses are simulated (tapestry glasses-simulate on)";
    }
    // The wear watcher's own path, as if it had said on or off.
    const bool on = req->verb == Verb::kWorn;
    xrealTrace(std::format("simulate: {}", on ? "worn" : "unworn"), false, true);
    apply(g_xreal.connection.worn(on, xreal::simulatedWearSettings(settings()), nowMs()), simulatedMonitor());
  }
  if (req->verb == Verb::kOn) {
    if (!g_xreal.simulation && (g_xreal.connection.connected() || g_xreal.connection.parked())) {
      return "refused: XREAL glasses are plugged in";
    }
    PHLMONITOR target;
    if (State::monitorState()) {
      for (const auto& mon : State::monitorState()->monitors()) {
        if (mon && mon->m_enabled && mon->m_name == req->connector) target = mon;
      }
    }
    if (!target || target->m_name == "FALLBACK") return "refused: no monitor " + req->connector + " is showing";
    if (req->ultrawide && !simulatedOn(target->m_name) && !canShowUltrawide(target)) {
      return std::format("refused: {} can't show {}x{}; ultrawide needs a monitor with that mode, or a headless "
                         "output",
                         target->m_name, xreal::kUltrawideWidth, xreal::kUltrawideHeight);
    }
    if (!simulatedOn(target->m_name)) {
      const std::string name = target->m_name;
      const auto seconds = req->seconds;
      const bool ultrawide = req->ultrawide;
      coverThen([name, seconds, ultrawide] {
        if (g_xreal.connection.connected() || g_xreal.connection.parked()) return;  // real glasses came first
        for (const auto& mon : State::monitorState()->monitors()) {
          if (mon && mon->m_enabled && mon->m_name == name) startSimulation(mon, seconds, ultrawide);
        }
      });
      const auto until = seconds ? std::optional<int64_t>(nowMs() + *seconds * 1000) : std::nullopt;
      return xreal::simulateStatus(xreal::Simulation{name, until, ultrawide}, real, nowMs());
    }
    startSimulation(target, req->seconds);
  }
  return xreal::simulateStatus(g_xreal.simulation, g_xreal.connection.connected() || g_xreal.connection.parked(),
                               nowMs(), g_xreal.connection.parked() || g_xreal.connection.dark());
}

void onMonitorAdded(const PHLMONITOR& mon) {
  if (!mon) return;
  // Already glasses (the plugin's first look after loading, say): left as they are.
  if (simulatedOn(mon->m_name)) return;
  if (xreal::builtInConnector(mon->m_name)) {
    g_xreal.panelShownMs = nowMs();
    g_xreal.panelModeListener = mon->m_events.modeChanged.listen([] {
      g_xreal.monitorChangedMs = nowMs();
      xrealTrace("panel mode set", false, g_xreal.panelBlackout);
    });
    if (veiledMonitor(mon)) {
      hideCursors();
      xrealTrace(std::format("panel lit: {}", mon->m_name));
    }
    // The panel back after the glasses went, or taking over from parked ones (which may still be
    // going in the same reload): show what the glasses were showing.
    if (g_xreal.glasses.empty() || g_xreal.connection.parked()) showWantedWorkspace();
    return;
  }
  const Kind kind = xreal::classify(connectorEdid(mon->m_name));
  if (kind == Kind::kNone) {
    g_xreal.glasses.erase(mon->m_name);
    return;
  }
  // Real glasses take over from simulated ones, as a fresh plug; the bar stays gathered.
  endSimulation(false, "real glasses plugged in");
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
  // Back on the head, the shared block is still what Omarchy read last; no reload needed, and none
  // wanted: it would blink the glasses as they come back.
  if (shared && !off_reloads && !g_xreal.unparking) spawn({"omarchy-restart-hyprctl"});
  updateBar();
  // Back from a mode change: show the workspace they showed before. With the panel left on, show
  // the panel's now; otherwise once the panel has gone, which may still take a moment. Back on the
  // head: the panel's, whichever of the two changes of that reload comes first.
  if (act.end_hold || !s.panel_off || g_xreal.unparking) showWantedWorkspace();
  g_xreal.unparking = false;
  g_xreal.parkedConnectors.clear();
}

// Before Hyprland places any workspace on new glasses. It hands a returning monitor the workspaces
// it last showed, so the panel's workspace 2 can be on the glasses before monitor.added, the panel
// left on a fresh workspace 1, and that is what the panel would show as it goes off.
void onMonitorPreAdded(const PHLMONITOR& mon) {
  if (!mon || xreal::builtInConnector(mon->m_name)) return;
  if (g_xreal.connection.connected() && !g_xreal.simulation) return;
  if (xreal::classify(connectorEdid(mon->m_name)) == Kind::kNone) return;
  endSimulation(false, "real glasses plugged in");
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
  if (simulatedOn(mon->m_name)) {
    endSimulation(true, "its monitor went");
    return;
  }
  if (xreal::builtInConnector(mon->m_name)) {
    if (g_xreal.panelWatch.watching()) xrealTrace("panel: off; watch ends", false, true);
    stopPanelWatch();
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
  const bool parked = g_xreal.connection.parked();
  apply(g_xreal.connection.removed(usbGlassesAttached(), nowMs()), nullptr);
  connectionMayHaveEnded(was_connected);
  // Off the head: the panel shows what they showed, whether it lit before or after they went.
  if (parked) showWantedWorkspace();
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

// --- The lid's state: closed, the panel can't take over -------------------------------------

void onLid(bool closed) {
  if (closed == g_xreal.connection.lidClosed()) return;
  xrealTrace(closed ? "lid closed" : "lid opened", false, g_xreal.connection.pluggedIn());
  apply(g_xreal.connection.lid(closed, settings(), nowMs()), nullptr);
}

// The lid as the kernel has it, for when the plugin loads: Hyprland's switches only say when it
// changes. Open when there is no lid to read.
bool lidClosedNow() {
  std::error_code ec;
  for (const auto& entry : fs::directory_iterator("/proc/acpi/button/lid", ec)) {
    if (xreal::lidStateClosed(readFile(entry.path() / "state"))) return true;
  }
  return false;
}

// Listen to each lid switch Hyprland has. Looked at again on every reload, in case one came later.
void listenToLids() {
  std::erase_if(g_xreal.lidSwitches, [](const XrealState::LidSwitch& s) { return s.device.expired(); });
  if (!g_pInputManager) return;
  for (const auto& sw : g_pInputManager->m_switches) {
    const auto dev = sw.pDevice.lock();
    if (!dev) continue;
    if (std::ranges::any_of(g_xreal.lidSwitches, [&](const auto& s) { return s.device.lock() == dev; })) continue;
    g_xreal.lidSwitches.push_back(
        {dev, dev->events.fire.listen([](const Aquamarine::ISwitch::SFireEvent& e) {
           // On is closed, as in Hyprland's switch:on:Lid Switch binds.
           if (e.type == Aquamarine::ISwitch::AQ_SWITCH_TYPE_LID) onLid(e.enable);
         })});
  }
}

// A reload re-applies the monitor rules, which puts the glasses back at Omarchy's scale.
void onConfigReloaded() {
  listenToLids();
  if (g_xreal.connection.veiled()) xrealTrace("config reloaded");
  if (std::exchange(g_xreal.watchPanelAfterReload, false)) watchPanel("the reload after the unplug");
  // Not from inside the reload: bringing the glasses back reloads the config again.
  if ((g_xreal.connection.parked() || g_xreal.connection.dark()) && !settings().wear_switch && g_xreal.wearTimer) {
    g_xreal.wearTimer->updateTimeout(std::chrono::milliseconds(50));
  }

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

void xrealTrace(const std::string& line, bool fresh, bool always) {
  if (!fresh && !always && !g_xreal.connection.veiled() && !g_xreal.parkBlackout) return;
  static int64_t start = 0;
  if (fresh) start = nowMs();
  std::error_code ec;
  const fs::path dir = stateHome() / "tapestry";
  fs::create_directories(dir, ec);
  std::ofstream out(dir / "xreal-plug.log", fresh ? std::ios::trunc : std::ios::app);
  out << std::format("{:6} {}\n", nowMs() - start, line);
}

xreal::SafeInsets xrealSafeArea(const PHLMONITOR& mon) {
  return mon ? xreal::safeInsets(edgeFadeShapeOf(mon), mon->m_scale) : xreal::SafeInsets{};
}

bool xrealGlassesOn(const std::string& connector) {
  return g_xreal.glasses.contains(connector);
}

bool xrealInTransition() {
  return xrealTransition();
}

bool xrealGlassesConnected() {
  // Plugged in: showing, or switched off while not worn. Simulated glasses aren't: no time in them
  // is counted (the connection is theirs alone while they are simulated).
  if (g_xreal.simulation) return false;
  return g_xreal.connection.connected() || g_xreal.connection.parked();
}

bool xrealGlassesInUse() {
  if (!xrealGlassesConnected()) return false;
  if (g_pSessionLockManager && g_pSessionLockManager->isSessionLocked()) return false;
  // Worn, as xreal-wear decides from the glasses' wear and motion sensors: on the head counts,
  // lying on the desk doesn't, whether or not the panel took over.
  if (g_xreal.worn) return *g_xreal.worn;
  if (!g_xreal.connection.connected()) return false;
  // Blinking out to change mode: still in use, though no screen shows them for a moment.
  if (g_xreal.connection.holding()) return true;
  if (!State::monitorState()) return false;
  for (const auto& mon : State::monitorState()->monitors()) {
    if (mon && mon->m_enabled && mon->m_dpmsStatus && g_xreal.glasses.contains(mon->m_name)) return true;
  }
  return false;
}

void installXreal(HANDLE handle) {
  // hl.config({ plugin = { tapestry = { xreal_panel_off = false } } }) and so on.
  g_xreal.cfg.panelOff = makeShared<Config::Values::CBoolValue>(
      "plugin:tapestry:xreal_panel_off",
      "Turn the laptop panel off while XREAL glasses are plugged in", true);
  g_xreal.cfg.ultrawide = makeShared<Config::Values::CBoolValue>(
      "plugin:tapestry:xreal_ultrawide",
      "Switch XREAL One-family glasses to their 32:9 ultrawide mode when plugged in", true);
  g_xreal.cfg.ultrawideScale = makeShared<Config::Values::CFloatValue>(
      "plugin:tapestry:xreal_ultrawide_scale",
      "Scale for XREAL glasses in ultrawide mode, unless Omarchy's monitor panel saved one (0 leaves it alone)",
      xreal::kUltrawideScale, Config::Values::SFloatValueOptions{.min = 0.0, .max = 4.0});
  HyprlandAPI::addConfigValueV2(handle, g_xreal.cfg.panelOff);
  HyprlandAPI::addConfigValueV2(handle, g_xreal.cfg.ultrawide);
  g_xreal.cfg.shareWorkspaces = makeShared<Config::Values::CBoolValue>(
      "plugin:tapestry:xreal_share_workspaces",
      "Give XREAL glasses the laptop panel's workspaces, as if they were the same screen", true);
  HyprlandAPI::addConfigValueV2(handle, g_xreal.cfg.ultrawideScale);
  HyprlandAPI::addConfigValueV2(handle, g_xreal.cfg.shareWorkspaces);
  g_xreal.cfg.veil = makeShared<Config::Values::CBoolValue>(
      "plugin:tapestry:xreal_veil",
      "Keep XREAL glasses black from the plug until they show ultrawide", true);
  HyprlandAPI::addConfigValueV2(handle, g_xreal.cfg.veil);
  g_xreal.cfg.wearSwitch = makeShared<Config::Values::CBoolValue>(
      "plugin:tapestry:xreal_wear_switch",
      "Show the laptop panel instead of XREAL glasses while they are off the head (off by default)", false);
  HyprlandAPI::addConfigValueV2(handle, g_xreal.cfg.wearSwitch);
  g_xreal.cfg.edgeFade = makeShared<Config::Values::CFloatValue>(
      "plugin:tapestry:xreal_edge_fade",
      "Fade XREAL glasses' screen to black at its left and right edges over this share of its height at 32:9, "
      "scaled down to a fifth of it at 16:9 (0: off)",
      xreal::kEdgeFade, Config::Values::SFloatValueOptions{.min = 0.0, .max = 0.25});
  g_xreal.cfg.edgeFadeCorner = makeShared<Config::Values::CFloatValue>(
      "plugin:tapestry:xreal_edge_fade_corner",
      "Round the corners of the XREAL glasses' edge fade by this share of the screen's height at 32:9, scaled "
      "with the fade (0: square)",
      xreal::kEdgeFadeCorner, Config::Values::SFloatValueOptions{.min = 0.0, .max = 0.5});
  HyprlandAPI::addConfigValueV2(handle, g_xreal.cfg.edgeFade);
  HyprlandAPI::addConfigValueV2(handle, g_xreal.cfg.edgeFadeCorner);
  HyprlandAPI::addLuaFunction(handle, "tapestry", "xreal_transition", luaXrealTransition);
  HyprlandAPI::addLuaFunction(handle, "tapestry", "xreal_monitor_rules", luaXrealMonitorRules);

  // Every screen's safe area, as safe-area.json has it.
  g_xreal.safeAreaCommand = HyprlandAPI::registerHyprCtlCommand(
      handle, IPC::Socket1::SCommand{
                  "tapestry-safe-area",
                  IPC::Socket1::COMMAND_MATCH_EXACT,
                  [](const IPC::Socket1::SRequest&) -> IPC::Socket1::SResponse {
                    return xreal::safeAreasJson(safeAreas());
                  },
              });
  // The one-shot's request before it changes the glasses' mode. "held" once the watcher lock is.
  g_xreal.holdCommand = HyprlandAPI::registerHyprCtlCommand(
      handle, IPC::Socket1::SCommand{
                  "tapestry-xreal-hold",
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
                  "tapestry-xreal-unveil",
                  IPC::Socket1::COMMAND_MATCH_EXACT,
                  [](const IPC::Socket1::SRequest&) -> IPC::Socket1::SResponse {
                    xrealTrace("the one-shot says no mode change is coming");
                    apply(g_xreal.connection.unveil(), nullptr);
                    return std::string("ok");
                  },
              });

  // xreal-wear: the glasses went on or came off the head, or were unplugged.
  g_xreal.wornCommand = HyprlandAPI::registerHyprCtlCommand(
      handle, IPC::Socket1::SCommand{
                  "tapestry-xreal-worn",
                  IPC::Socket1::COMMAND_MATCH_PREFIX,
                  [](const IPC::Socket1::SRequest& req) -> IPC::Socket1::SResponse {
                    std::string_view arg = req.command;
                    arg.remove_prefix(std::min(arg.size(), std::string_view("tapestry-xreal-worn").size()));
                    while (!arg.empty() && arg.front() == ' ') arg.remove_prefix(1);
                    if (arg == "status") {
                      // What a watcher starting up should assume: the panel showing means off.
                    } else if (arg == "on" || arg == "off") {
                      g_xreal.worn = arg == "on";
                      apply(g_xreal.connection.worn(arg == "on", settings(), nowMs()), nullptr);
                    } else if (arg == "gone") {
                      g_xreal.worn.reset();
                      const auto act = g_xreal.connection.gone();
                      if (act.forget_park) xrealTrace("unplugged while parked", false, true);
                      apply(act, nullptr);
                      if (act.forget_park) watchPanel("the glasses were unplugged while parked");
                    } else {
                      return std::string("usage: tapestry-xreal-worn <on|off|gone|status>");
                    }
                    // xreal-wear starts from this: "parked" (the panel stands in, or the glasses
                    // are dark under a closed lid) means off the head.
                    const bool off = g_xreal.connection.parked() || g_xreal.connection.dark();
                    return std::string(off ? "parked" : "shown");
                  },
              });

  // `tapestry glasses-simulate`: a showing monitor taken for glasses, until off, a deadline, the
  // monitor going, real glasses or the end of the session.
  g_xreal.simulateCommand = HyprlandAPI::registerHyprCtlCommand(
      handle, IPC::Socket1::SCommand{
                  "tapestry-xreal-simulate",
                  IPC::Socket1::COMMAND_MATCH_PREFIX,
                  [](const IPC::Socket1::SRequest& req) -> IPC::Socket1::SResponse {
                    std::string_view arg = req.command;
                    arg.remove_prefix(std::min(arg.size(), std::string_view("tapestry-xreal-simulate").size()));
                    return onSimulateCommand(arg);
                  },
              });
  clearStalePark();
  // The lid as it is now; Hyprland's lid switch says when it changes from here.
  g_xreal.connection.lid(lidClosedNow(), settings(), nowMs());
  listenToLids();
  if (g_pEventLoopManager) {
    g_xreal.wearTimer = makeShared<CEventLoopTimer>(
        kWearCheck, [](SP<CEventLoopTimer>, void*) { onWearCheck(); }, nullptr);
    g_pEventLoopManager->addTimer(g_xreal.wearTimer);
  }

  auto& ev = Event::bus()->m_events;
  g_xreal.listeners.push_back(ev.monitor.layoutChanged.listen([] {
    g_xreal.monitorChangedMs = nowMs();
    if (g_xreal.connection.veiled()) xrealTrace("monitor layout changed");
  }));
  g_xreal.listeners.push_back(hc::listenRenderStage([](const hc::RenderStageEvent& e) { onRenderStage(e); }));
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
  if (g_xreal.safeAreaCommand) HyprlandAPI::unregisterHyprCtlCommand(handle, g_xreal.safeAreaCommand);
  if (const auto path = safeAreaFile(); !path.empty()) {
    std::error_code ec;
    fs::remove(path, ec);  // without the plugin there is no fade, so no safe area
  }
  if (g_xreal.holdCommand) HyprlandAPI::unregisterHyprCtlCommand(handle, g_xreal.holdCommand);
  if (g_xreal.unveilCommand) HyprlandAPI::unregisterHyprCtlCommand(handle, g_xreal.unveilCommand);
  if (g_xreal.wornCommand) HyprlandAPI::unregisterHyprCtlCommand(handle, g_xreal.wornCommand);
  if (g_xreal.connection.parked()) unpark(false);
  if (g_xreal.veilTimer && g_pEventLoopManager) g_pEventLoopManager->removeTimer(g_xreal.veilTimer);
  if (g_xreal.wearTimer && g_pEventLoopManager) g_pEventLoopManager->removeTimer(g_xreal.wearTimer);
  if (g_xreal.parkTimer && g_pEventLoopManager) g_pEventLoopManager->removeTimer(g_xreal.parkTimer);
  if (g_xreal.panelBlackTimer && g_pEventLoopManager) g_pEventLoopManager->removeTimer(g_xreal.panelBlackTimer);
  stopPanelWatch();
  if (g_xreal.panelWatchTimer && g_pEventLoopManager) g_pEventLoopManager->removeTimer(g_xreal.panelWatchTimer);
  showCursors();
  if (g_xreal.startupTimer && g_pEventLoopManager) g_pEventLoopManager->removeTimer(g_xreal.startupTimer);
  if (g_xreal.holdTimer && g_pEventLoopManager) g_pEventLoopManager->removeTimer(g_xreal.holdTimer);
  if (g_xreal.focusTimer && g_pEventLoopManager) g_pEventLoopManager->removeTimer(g_xreal.focusTimer);
  releaseWatcherLock();
  releaseLidBlock();
  // A simulation ends with the plugin; the next load's first look puts the laptop's bar back.
  if (g_xreal.simulateCommand) HyprlandAPI::unregisterHyprCtlCommand(handle, g_xreal.simulateCommand);
  if (g_xreal.simulationTimer && g_pEventLoopManager) g_pEventLoopManager->removeTimer(g_xreal.simulationTimer);
  g_xreal = {};
}

}  // namespace omarchy::canvas
