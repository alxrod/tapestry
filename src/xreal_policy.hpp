#pragma once
// XREAL glasses: recognising them from their EDID, and what the plugin does when they come and go.
//
// When XREAL glasses are plugged in, they become the only display: the laptop panel turns off,
// and X1-chip glasses (One, One Pro, 1S) are switched to their 32:9 ultrawide signal and shown at
// 125%. The detection and the timings come from HoloDesk (holodesk-os docs/xreal-glasses.md),
// where they were measured on a One Pro.
//
// - The glasses come up in their regular 1920x1080 mode on every plug. The one-shot
//   /usr/lib/omarchy-tapestry/xreal-ultrawide asks them for ultrawide once per plug.
// - Changing mode re-plugs the glasses' DisplayPort side for about 1.6 s while their USB side
//   stays. Omarchy's monitor watcher would light the panel in that gap, so the plugin holds the
//   watcher's lock until the glasses come back, their USB device goes, or 4 s pass. The one-shot
//   asks for that hold before it changes their mode (`arm`), since the watcher is often still
//   busy with the plug itself when the switch fires.
// - From the plug until they show ultrawide, the glasses are kept black (the veil): their regular
//   mode only lasts until the switch, about 3 s on software 2.1.0, and a desktop laid out at
//   1920x1080 for that long only to jump to 32:9 is a flash of the wrong screen. Back in
//   ultrawide, it stays a moment longer (settling) while the desktop finds its final shape: the
//   125% scale, the bar, the bar's island. It lifts once those are in place, when the one-shot says
//   no mode change is coming, or after its deadline whatever happens. The cursor is hidden with it. The glasses need video to start, so black is the most that can be
//   hidden: without a signal they show their own "no signal" screen instead.
// - Off the head, the laptop panel takes over: /usr/lib/omarchy-tapestry/xreal-wear watches the
//   glasses' motion sensor and says when they come off and go back on. Off, the plugin turns their
//   output off and the panel on (park), which Hyprland and Omarchy handle as the glasses going: their
//   workspace shows on the panel, the bar goes back to the laptop's. Back on, the reverse (unpark),
//   and the glasses come back as from a plug, still in ultrawide. Their motion sensor streams with
//   their output off. Either way the screen that takes over is kept black (veil_panel_ says which)
//   until it has settled: the panel for a moment while its workspace and bar land, the glasses as
//   after a plug.
// - Should the panel light anyway, it goes back off when the glasses return, as long as Omarchy's
//   "laptop display off" toggle is still on: turning the panel on from Omarchy's menu clears it.
// - With the lid closed, the panel can't be seen, so it never takes over: off the head, the
//   glasses go dark instead (black, which leaves their pixels unlit; their output stays on, so the
//   workspaces stay where they are), and back on they show again. Opening the lid while they are
//   dark hands over to the panel as above; closing it while the panel has taken over brings the
//   glasses back, dark. Closing the lid never suspends while the glasses are plugged in: the plugin
//   holds a logind lid-switch block from the plug to the unplug (xreal.cpp).
// - The glasses stand in for the panel, so they share its workspaces: Omarchy gives each monitor
//   a block of ten workspace numbers, and the glasses get the panel's (shareBlock). Workspace 2
//   stays 2, with its saved layout, and SUPER+2 means the same on both. The workspace that was
//   showing on the screen that went is shown again on the one that takes over.
//
// Header-only and Hyprland-free so tests/plugin_core_tests.cc can drive it.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace omarchy::canvas::xreal {

// The EDID manufacturer ID of XREAL's glasses ("MRG", registered to Nreal, XREAL's former name).
inline constexpr std::string_view kManufacturer = "MRG";
// EDID product codes of the X1-chip glasses: One Pro, One, 1S.
inline constexpr uint16_t kX1ProductCodes[] = {0x4100, 0x4101, 0x4102};
// The USB vendor ID of XREAL's glasses.
inline constexpr std::string_view kUsbVendor = "3318";
// The 32:9 signal of the X1-chip glasses' ultrawide mode.
inline constexpr int kUltrawideWidth = 3840;
inline constexpr int kUltrawideHeight = 1080;
// 125% gives a 3072x864 logical desktop; 150% made every element feel far too large on a One Pro.
inline constexpr double kUltrawideScale = 1.25;
// A mode change took 1.6 s on the One Pro.
inline constexpr int64_t kReplugHoldMs = 4000;
// From the one-shot's request to the re-plug: the setter, then the glasses dropping their signal.
inline constexpr int64_t kArmedHoldMs = 8000;
// The longest the glasses stay black after a plug, if the switch never answers.
inline constexpr int64_t kVeilMs = 12000;
// The panel taking over from glasses off the head: the longest it stays black.
inline constexpr int64_t kParkVeilMs = 3000;
// Back in ultrawide: the longest to wait for the scale, the bar and its island.
inline constexpr int64_t kVeilSettleMs = 3000;
// The island has settled once it hasn't moved for this long: a new bar reports where its widgets
// sit before it has its full width (600 ms later on a One Pro), and the bar's widget looks for a
// move twice a second.
inline constexpr int64_t kIslandQuietMs = 600;
// How often to look whether the desktop has settled.
inline constexpr int64_t kSettleCheckMs = 100;
// SPIKE (the 3D viewer): the longest the glasses stay black from the plug until the viewer's first
// frame. Longer than kVeilMs: the side-by-side switch waits for the glasses to start (about 3 s),
// re-plugs them (1.6 s), and only then does the viewer start.
inline constexpr int64_t kViewerVeilMs = 20000;

struct Edid {
  std::string manufacturer;
  uint16_t product = 0;
  std::string name;  // the monitor-name descriptor, if any
};

inline std::optional<Edid> parseEdid(std::span<const uint8_t> bytes) {
  static constexpr uint8_t kHeader[8] = {0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00};
  if (bytes.size() < 128) return std::nullopt;
  for (size_t i = 0; i < 8; ++i) {
    if (bytes[i] != kHeader[i]) return std::nullopt;
  }
  Edid edid;
  const uint16_t packed = static_cast<uint16_t>((bytes[8] << 8) | bytes[9]);
  for (int shift : {10, 5, 0}) {
    const int value = (packed >> shift) & 0x1f;
    edid.manufacturer.push_back(value >= 1 && value <= 26 ? static_cast<char>('A' + value - 1) : '?');
  }
  edid.product = static_cast<uint16_t>(bytes[10] | (bytes[11] << 8));
  for (size_t start : {54u, 72u, 90u, 108u}) {
    const auto d = bytes.subspan(start, 18);
    if (d[0] != 0 || d[1] != 0 || d[2] != 0 || d[3] != 0xfc) continue;
    std::string text;
    for (size_t i = 5; i < 18 && d[i] != 0x0a; ++i) {
      text.push_back(d[i] >= 0x20 && d[i] < 0x7f ? static_cast<char>(d[i]) : ' ');
    }
    const auto first = text.find_first_not_of(' ');
    const auto last = text.find_last_not_of(' ');
    edid.name = first == std::string::npos ? "" : text.substr(first, last - first + 1);
    break;
  }
  return edid;
}

enum class Kind {
  kNone,              // not XREAL glasses
  kGlasses,           // the Air line and unknown models: panel off, no mode switch
  kUltrawideGlasses,  // X1-chip glasses with a 3840x1080 ultrawide mode
};

inline Kind classify(const std::optional<Edid>& edid) {
  if (!edid || edid->manufacturer != kManufacturer) return Kind::kNone;
  for (uint16_t code : kX1ProductCodes) {
    if (edid->product == code) return Kind::kUltrawideGlasses;
  }
  if (edid->name.starts_with("XREAL One") || edid->name == "XREAL 1S") {
    return Kind::kUltrawideGlasses;
  }
  return Kind::kGlasses;
}

inline bool builtInConnector(std::string_view name) {
  return name.starts_with("eDP-") || name.starts_with("LVDS-") || name.starts_with("DSI-");
}

struct Settings {
  bool panel_off = true;
  bool ultrawide = true;
  double ultrawide_scale = kUltrawideScale;
  bool share_workspaces = true;
  bool veil = true;  // black from the plug until ultrawide
  bool wear_switch = false;  // the panel while the glasses are off the head (tapestry wear on)
  // SPIKE: `tapestry viewer` armed the 3D viewer. X1-chip glasses plugged in then show it, side
  // by side, instead of the canvas: no ultrawide switch, no 125% scale, no edge fade, no glasses
  // bar or theme, no wear watcher. The panel still goes off, the hold and the veil still apply.
  bool viewer = false;
};

// Glasses as Hyprland shows them when they arrive or the config reloads.
struct Arrival {
  Kind kind = Kind::kNone;
  bool offers_ultrawide = false;   // the EDID lists 3840x1080
  bool showing_ultrawide = false;  // Hyprland drives them at 3840x1080
  bool panel_enabled = false;      // the built-in panel is lit
  bool panel_off_toggle = false;   // Omarchy's "laptop display off" toggle is on
  bool scale_saved = false;        // Omarchy's monitor panel saved a scale for them
  double scale = 1.0;
};

struct Actions {
  bool disable_panel = false;  // through Omarchy's toggle, or straight off when it's already on
  bool start_ultrawide_switch = false;
  bool apply_ultrawide_scale = false;
  bool begin_hold = false;
  bool end_hold = false;
  bool recover_panel = false;  // the hold ended without the glasses: let Omarchy light the panel
  bool veil = false;           // keep the glasses black until the veil's deadline
  bool unveil = false;         // show them again
  bool start_wear_watch = false;  // run xreal-wear (one per session; it exits when they unplug)
  bool park = false;           // off the head: their output off, the panel on
  bool unpark = false;         // back on: their output on, the panel off
  bool forget_park = false;    // unplugged while parked: their output rule goes, the panel stays
  bool darken = false;         // off the head with the lid closed: the glasses black, output on
  bool undarken = false;       // show them again
  bool start_viewer = false;   // SPIKE: run the 3D viewer's launcher on these glasses
  bool stop_viewer = false;    // SPIKE: the glasses went: stop it
};

// Whether glasses showing as `a` should be at the ultrawide scale. The plugin sets it when they
// arrive, and tapestry.lua says it again on every config pass (hl.plugin.tapestry.xreal_monitor_rules),
// since a reload otherwise puts them back at Hyprland's own scale for a moment. Not when Omarchy's
// monitor panel saved a scale for them (that one wins), nor while parked: their output is off then.
// Nor while the 3D viewer shows (SPIKE): it wants the glasses' pixels one to one.
inline bool scaleRuleWanted(const Arrival& a, const Settings& s, bool parked, bool viewing = false) {
  return a.kind == Kind::kUltrawideGlasses && a.showing_ultrawide && !a.scale_saved &&
         s.ultrawide_scale > 0 && !parked && !viewing;
}

// One connection of glasses, from plug to unplug, spanning their mode-change re-plugs.
class Connection {
 public:
  // The glasses appeared, or came back from a mode-change re-plug.
  Actions arrived(const Arrival& a, const Settings& s, int64_t now_ms) {
    Actions out;
    if (veil_panel_) {
      // Glasses back while the panel's veil was up: it was the panel's, not theirs.
      veil_panel_ = false;
      out.unveil = unveil().unveil;
    }
    if (hold_deadline_ms_) {
      hold_deadline_ms_.reset();
      out.end_hold = true;
    }
    const bool plugged = !connected_;
    if (plugged) {
      connected_ = true;
      panel_handled_ = false;
      // SPIKE: armed, these glasses show the 3D viewer until they are unplugged, whatever the flag
      // says meanwhile. Started once per plug: the side-by-side switch's re-plug comes back here
      // still connected. Its first frame lifts the veil (tapestry-xreal-unveil).
      viewing_ = s.viewer && a.kind == Kind::kUltrawideGlasses;
      if (viewing_) {
        out.start_viewer = true;
        if (s.veil) {
          veil_deadline_ms_ = now_ms + kViewerVeilMs;
          out.veil = true;
        }
      }
      // Watched even with the switch off: the time with the glasses counts only while they are worn.
      // Not under the viewer, which reads the same motion stream for the head.
      if (a.kind == Kind::kUltrawideGlasses && !viewing_) out.start_wear_watch = true;
    }
    parked_ = false;
    present_ = true;
    if (s.panel_off && a.panel_enabled) {
      // Once per connection; after that only while Omarchy's toggle still says off, so a panel the
      // user turns back on stays on through later re-plugs.
      out.disable_panel = !panel_handled_ || a.panel_off_toggle;
    }
    if (s.panel_off) panel_handled_ = true;
    if (a.kind == Kind::kUltrawideGlasses && s.ultrawide && !a.offers_ultrawide && !viewing_) {
      out.start_ultrawide_switch = true;  // the one-shot itself runs once per USB attach
      // Only on the plug: a later return to regular mode is the wearer's, from their menu.
      if (plugged && s.veil) {
        veil_deadline_ms_ = now_ms + kVeilMs;
        out.veil = true;
      }
    }
    out.apply_ultrawide_scale = !viewing_ && wantsScale(a, s);
    // The viewer's veil waits for its first frame, not for the canvas to settle.
    if (veil_deadline_ms_ && a.showing_ultrawide && !settling_ && !viewing_) {
      veil_deadline_ms_ = now_ms + kVeilSettleMs;
      settling_ = true;
      out.veil = true;
    }
    return out;
  }

  // Back in ultrawide, the scale, the bar and its island are in place: show the glasses.
  Actions settled() {
    if (!settling_) return {};
    return unveil();
  }

  // The wear watcher decided the glasses are on (true) or off the head.
  Actions worn(bool on, const Settings& s, int64_t now_ms) {
    Actions out;
    if (viewing_) return out;  // SPIKE: no wear watcher runs under the viewer; a stale one is ignored
    if (!on && lid_closed_) {
      // The panel can't be seen under the lid: nothing takes over, the glasses just go black.
      // Only that: the watcher says "off" again every few seconds, and a repeat must not fall
      // through to the park below.
      if (connected_ && present_ && !parked_ && !dark_ && s.wear_switch) {
        dark_ = true;
        out.darken = true;
      }
    } else if (on && dark_) {
      // Never parked at the same time: a closed lid unparks, and dark only comes under one.
      dark_ = false;
      out.undarken = true;
    } else if (on && parked_) {
      parked_ = false;
      out.unpark = true;
      // The glasses come back as from a plug: black until they have settled in ultrawide.
      veil_panel_ = false;
      settling_ = false;
      if (s.veil) {
        veil_deadline_ms_ = now_ms + kVeilMs;
        out.veil = true;
      }
    } else if (!on && connected_ && present_ && !parked_ && s.wear_switch) {
      parked_ = true;
      out.park = true;
      // The panel: black from the moment it lights until its workspace and bar are in place.
      if (s.veil) {
        veil_panel_ = true;
        settling_ = true;
        veil_deadline_ms_ = now_ms + kParkVeilMs;
        out.veil = true;
      }
    }
    return out;
  }

  // The wear watcher's stream ended: the glasses were unplugged.
  Actions gone() {
    Actions out;
    if (parked_) {
      parked_ = false;
      out.forget_park = true;
    }
    out.undarken = std::exchange(dark_, false);
    return out;
  }

  // The lid closed (true) or opened. Closed, the panel can't be seen: glasses the panel took over
  // from come back, dark until they are worn again. Opened, dark glasses hand over to the panel as
  // they would have with the lid open.
  Actions lid(bool closed, const Settings& s, int64_t now_ms) {
    Actions out;
    if (closed == lid_closed_) return out;
    lid_closed_ = closed;
    if (closed && parked_) {
      parked_ = false;
      out.unpark = true;
      dark_ = true;
      out.darken = true;
      // The panel's veil, if it is still up, goes with the panel; the dark covers the glasses.
      out.unveil = unveil().unveil;
    } else if (!closed && dark_) {
      dark_ = false;
      out.undarken = true;
      const Actions park = worn(false, s, now_ms);
      out.park = park.park;
      out.veil = park.veil;
    }
    return out;
  }

  // The one-shot ended without a mode change: nothing more to hide.
  Actions unveil() {
    Actions out;
    settling_ = false;
    veil_panel_ = false;
    if (veil_deadline_ms_) {
      veil_deadline_ms_.reset();
      out.unveil = true;
    }
    return out;
  }

  // The veil's deadline passed.
  Actions veilTick(int64_t now_ms) {
    Actions out;
    if (veil_deadline_ms_ && now_ms >= *veil_deadline_ms_) return unveil();
    return out;
  }

  // A config reload resets monitor rules, so the ultrawide scale goes back to auto.
  static bool wantsScale(const Arrival& a, const Settings& s) {
    return scaleRuleWanted(a, s, false) && std::abs(a.scale - s.ultrawide_scale) > 0.001;
  }

  // The one-shot is about to change the glasses' mode: hold before their signal goes.
  Actions arm(int64_t now_ms) {
    Actions out;
    if (!connected_) return out;
    if (!hold_deadline_ms_) out.begin_hold = true;
    hold_deadline_ms_ = std::max(hold_deadline_ms_.value_or(0), now_ms + kArmedHoldMs);
    return out;
  }

  // The glasses' display went. With their USB device still attached, this is a mode change.
  Actions removed(bool usb_attached, int64_t now_ms) {
    Actions out;
    present_ = false;
    if (parked_) {
      // Turned off for the panel: the connection pauses here, and the glasses come back as from a
      // plug when they go back on. No hold: the panel is meant to light.
      connected_ = false;
      if (hold_deadline_ms_) {
        hold_deadline_ms_.reset();
        out.end_hold = true;
      }
      return out;  // the panel's veil carries on
    }
    if (connected_ && usb_attached) {
      if (!hold_deadline_ms_) out.begin_hold = true;
      hold_deadline_ms_ = std::max(hold_deadline_ms_.value_or(0), now_ms + kReplugHoldMs);
      return out;
    }
    connected_ = false;
    if (hold_deadline_ms_) {
      hold_deadline_ms_.reset();
      out.end_hold = true;
    }
    out.unveil = unveil().unveil;
    out.undarken = std::exchange(dark_, false);
    out.stop_viewer = std::exchange(viewing_, false);
    return out;
  }

  // While holding: unplugged, or waited too long. A hold armed for a mode change that never
  // came (the glasses refused it) just ends; the glasses are still there.
  Actions tick(bool usb_attached, int64_t now_ms) {
    Actions out;
    if (!hold_deadline_ms_) return out;
    if (present_) {
      if (now_ms < *hold_deadline_ms_) return out;
      hold_deadline_ms_.reset();
      out.end_hold = true;
      return out;
    }
    if (usb_attached && now_ms < *hold_deadline_ms_) return out;
    hold_deadline_ms_.reset();
    connected_ = false;
    out.end_hold = true;
    out.recover_panel = true;
    out.unveil = unveil().unveil;
    out.undarken = std::exchange(dark_, false);
    out.stop_viewer = std::exchange(viewing_, false);
    return out;
  }

  bool connected() const { return connected_; }
  // Plugged in: showing, or switched off for the panel while not worn. Closing the lid mustn't
  // suspend the laptop while this holds.
  bool pluggedIn() const { return connected_ || parked_; }
  // Off the head with the lid closed: black, their output still on.
  bool dark() const { return dark_; }
  bool lidClosed() const { return lid_closed_; }
  bool holding() const { return hold_deadline_ms_.has_value(); }
  bool veiled() const { return veil_deadline_ms_.has_value(); }
  bool settling() const { return settling_; }
  bool parked() const { return parked_; }
  // SPIKE: these glasses show the 3D viewer, from the plug to the unplug.
  bool viewing() const { return viewing_; }
  // The veil is on the panel taking over (parking), not on the glasses.
  bool veilOnPanel() const { return veil_panel_; }
  std::optional<int64_t> veilDeadline() const { return veil_deadline_ms_; }

 private:
  bool connected_ = false;
  bool present_ = false;
  bool panel_handled_ = false;
  std::optional<int64_t> hold_deadline_ms_;
  std::optional<int64_t> veil_deadline_ms_;
  bool settling_ = false;
  bool parked_ = false;
  bool veil_panel_ = false;
  bool dark_ = false;
  bool viewing_ = false;
  // The lid outlasts any one connection: it is the laptop's, not the glasses'.
  bool lid_closed_ = false;
};

// /proc/acpi/button/lid/*/state, "state:      closed" or "state:      open".
inline bool lidStateClosed(std::string_view text) {
  return text.find("closed") != std::string_view::npos;
}

// The panel taking over from parked glasses lights under the veil, so its first frames are black,
// and it has to show what Hyprland draws after that. Once it didn't (2026-12-03, the glasses
// unplugged while parked): Hyprland lit the panel, the veil lifted, and nothing more reached the
// screen until a suspend and resume set its mode again, so it stayed black. So the panel is
// watched until a frame reaches it: after its veil lifts, when parked glasses are unplugged, and
// after the reload that follows. With none in kPanelFrameMs the watch says so in xreal-plug.log
// and ends. It only watches: turning the panel's DPMS off and on to wake it froze the desktop
// twice on 2026-12-03 (Hyprland keeps a monitor's DPMS off across disabling and enabling it, and
// stops moving the hardware cursor on it), so the plugin leaves the panel's DPMS alone.
inline constexpr int64_t kPanelFrameMs = 1000;

class PanelWatch {
 public:
  enum class Verdict { kWait, kNoFrame };

  void arm(int64_t now_ms) { since_ms_ = now_ms; }

  // A frame reached the panel: how long after the watch began, if one was running. It ends there.
  std::optional<int64_t> presented(int64_t now_ms) {
    if (!since_ms_) return std::nullopt;
    const int64_t took = now_ms - *since_ms_;
    since_ms_.reset();
    return took;
  }

  // No frame yet: wait until the deadline, then say none came. The watch ends either way.
  Verdict tick(int64_t now_ms) {
    if (!since_ms_ || now_ms < *since_ms_ + kPanelFrameMs) return Verdict::kWait;
    since_ms_.reset();
    return Verdict::kNoFrame;
  }

  void cancel() { since_ms_.reset(); }
  bool watching() const { return since_ms_.has_value(); }
  std::optional<int64_t> deadline() const {
    if (!since_ms_) return std::nullopt;
    return *since_ms_ + kPanelFrameMs;
  }

 private:
  std::optional<int64_t> since_ms_;
};

// Omarchy's saved monitor settings (~/.local/state/omarchy/monitors/settings): one line per
// monitor, mode, position, scale, [transform,] identity, tab-separated. True when the line for
// `identity` carries a scale.
inline bool savedScaleFor(std::string_view settings, std::string_view identity) {
  size_t pos = 0;
  while (pos < settings.size()) {
    size_t end = settings.find('\n', pos);
    if (end == std::string_view::npos) end = settings.size();
    const std::string_view line = settings.substr(pos, end - pos);
    pos = end + 1;
    std::vector<std::string_view> fields;
    size_t f = 0;
    while (true) {
      const size_t tab = line.find('\t', f);
      fields.push_back(line.substr(f, tab == std::string_view::npos ? std::string_view::npos : tab - f));
      if (tab == std::string_view::npos) break;
      f = tab + 1;
    }
    if (fields.size() >= 4 && fields.back() == identity) return !fields[2].empty();
  }
  return false;
}

// Omarchy's monitor-workspaces state (~/.local/state/omarchy/monitors/workspaces): block,
// connector, identity. The identity for `connector`, if listed.
inline std::optional<std::string> identityFor(std::string_view workspaces, std::string_view connector) {
  size_t pos = 0;
  while (pos < workspaces.size()) {
    size_t end = workspaces.find('\n', pos);
    if (end == std::string_view::npos) end = workspaces.size();
    const std::string_view line = workspaces.substr(pos, end - pos);
    pos = end + 1;
    const size_t a = line.find('\t');
    if (a == std::string_view::npos) continue;
    const size_t b = line.find('\t', a + 1);
    if (b == std::string_view::npos) continue;
    if (line.substr(a + 1, b - a - 1) == connector) return std::string(line.substr(b + 1));
  }
  return std::nullopt;
}

// Omarchy's monitor-workspaces state, one line per monitor ever seen: block, connector (while
// plugged in), identity. The content with the glasses on the panel's block, or nullopt when they
// already share it or the panel isn't listed. The glasses are found by connector, else identity;
// unlisted glasses are added, as Omarchy itself would list them.
inline std::optional<std::string> shareBlock(std::string_view content, std::string_view panel_connector,
                                             std::string_view panel_identity,
                                             std::string_view glasses_connector,
                                             std::string_view glasses_identity) {
  struct Row {
    std::string block, connector, identity, raw;
    bool parsed = false;
  };
  std::vector<Row> rows;
  size_t pos = 0;
  while (pos < content.size()) {
    size_t end = content.find('\n', pos);
    if (end == std::string_view::npos) end = content.size();
    const std::string_view line = content.substr(pos, end - pos);
    pos = end + 1;
    if (line.empty()) continue;
    Row row;
    row.raw = std::string(line);
    const size_t a = line.find('\t');
    const size_t b = a == std::string_view::npos ? a : line.find('\t', a + 1);
    if (b != std::string_view::npos) {
      row.block = std::string(line.substr(0, a));
      row.connector = std::string(line.substr(a + 1, b - a - 1));
      row.identity = std::string(line.substr(b + 1));
      row.parsed = !row.block.empty() &&
                   row.block.find_first_not_of("0123456789") == std::string::npos;
    }
    rows.push_back(std::move(row));
  }
  const auto isPanel = [&](const Row& r) {
    return r.parsed && ((!panel_connector.empty() && r.connector == panel_connector) ||
                        (!panel_identity.empty() && r.identity == panel_identity));
  };
  const auto isGlasses = [&](const Row& r) {
    return r.parsed && !isPanel(r) &&
           ((!glasses_connector.empty() && r.connector == glasses_connector) ||
            (!glasses_identity.empty() && r.identity == glasses_identity));
  };
  const auto panel = std::ranges::find_if(rows, isPanel);
  if (panel == rows.end()) return std::nullopt;
  const std::string block = panel->block;
  auto glasses = std::ranges::find_if(rows, isGlasses);
  if (glasses != rows.end() && glasses->block == block) return std::nullopt;
  if (glasses == rows.end()) {
    if (glasses_identity.empty()) return std::nullopt;
    Row row;
    row.block = block;
    row.connector = std::string(glasses_connector);
    row.identity = std::string(glasses_identity);
    row.parsed = true;
    rows.push_back(std::move(row));
  } else {
    glasses->block = block;
  }
  std::string out;
  for (const auto& r : rows) {
    out += r.parsed ? r.block + "\t" + r.connector + "\t" + r.identity : r.raw;
    out += '\n';
  }
  return out;
}

// Omarchy's record of workspaces renumbered into another monitor's block while theirs was gone
// (~/.local/state/omarchy/monitors/workspaces-merged): id, original id, original identity.
struct MergedWorkspace {
  uint32_t id = 0;
  uint32_t origin = 0;
  std::string identity;
};

inline std::vector<MergedWorkspace> parseMerged(std::string_view content) {
  std::vector<MergedWorkspace> out;
  size_t pos = 0;
  while (pos < content.size()) {
    size_t end = content.find('\n', pos);
    if (end == std::string_view::npos) end = content.size();
    const std::string_view line = content.substr(pos, end - pos);
    pos = end + 1;
    const size_t a = line.find('\t');
    const size_t b = a == std::string_view::npos ? a : line.find('\t', a + 1);
    if (b == std::string_view::npos) continue;
    const auto number = [](std::string_view text) -> std::optional<uint32_t> {
      if (text.empty() || text.size() > 9 || text.find_first_not_of("0123456789") != std::string_view::npos) {
        return std::nullopt;
      }
      return static_cast<uint32_t>(std::stoul(std::string(text)));
    };
    const auto id = number(line.substr(0, a));
    const auto origin = number(line.substr(a + 1, b - a - 1));
    if (!id || !origin || *id == 0 || *origin == 0) continue;
    out.push_back({*id, *origin, std::string(line.substr(b + 1))});
  }
  return out;
}

inline std::string formatMerged(const std::vector<MergedWorkspace>& entries) {
  std::string out;
  for (const auto& e : entries) out += std::format("{}\t{}\t{}\n", e.id, e.origin, e.identity);
  return out;
}

// What the bar and theme should be, from whether glasses are in and parked. Worn: the bar gathered
// at the clock and the glasses' light theme. Parked (off the head, still plugged in): the laptop's
// bar back, but the theme stays, so taking the glasses off doesn't restart apps for a theme change.
// Unplugged: the laptop's bar and the user's own theme. `tapestry bar` does each, and does
// nothing when it's already done.
enum class BarState { Laptop, Glasses, Parked };

// Parked first: off the head, the glasses' output is off, and once Hyprland has removed it they
// count as not connected while they stay parked. They are still parked, not unplugged: the laptop
// shows, with its bar and the user's theme (`tapestry bar laptop parked`). Unplugged while parked,
// the connection forgets the park (gone).
inline BarState barStateFor(bool connected, bool parked) {
  if (parked) return BarState::Parked;
  return connected ? BarState::Glasses : BarState::Laptop;
}

inline std::vector<std::string> barCommandFor(BarState state) {
  switch (state) {
    case BarState::Glasses: return {"tapestry", "bar", "glasses"};
    case BarState::Parked: return {"tapestry", "bar", "laptop", "parked"};
    case BarState::Laptop: break;
  }
  return {"tapestry", "bar", "laptop"};
}

// --- Simulated glasses (`tapestry glasses-simulate on`) ------------------------------------
//
// A monitor already showing is taken for plugged-in glasses, for working on glasses mode without
// glasses. It goes through the same Connection as a plug (arrived, then removed as an unplug), so
// everything that asks "are these glasses?" says yes for it: the bar gathered at the clock and the
// glasses' theme (`tapestry bar glasses`), the island, the black dotted ground, the edge fade and
// Working mode as a row. What needs the glasses themselves stays off: the panel isn't turned off,
// no ultrawide switch, no veil, no wear watcher, no shared workspace block, no lid-switch block,
// and the time isn't counted as time in the glasses.
//
// The simulation lives only in the plugin's memory: logging out, Hyprland ending or the plugin
// reloading ends it, and the next session's first look puts the laptop's bar and theme back, as
// after a session that ended with real glasses in. An optional deadline ends it on its own.
// Real glasses plugged in end it (they take over as from a fresh plug), and it won't start while
// real ones are in.

// Seconds a simulation may be asked to last: up to a week.
inline constexpr int64_t kSimulateMaxSeconds = 7 * 24 * 3600;

// Simulated glasses: Kind::kGlasses (no ultrawide switch, no wear watcher) with these settings.
inline Settings simulatedSettings(Settings s) {
  s.panel_off = false;
  s.ultrawide = false;
  s.share_workspaces = false;
  s.veil = false;
  s.wear_switch = false;
  return s;
}

struct Simulation {
  std::string connector;
  std::optional<int64_t> until_ms;  // ends on its own then; none: until `off` or the session ends
};

// `hyprctl tapestry-xreal-simulate on CONNECTOR [SECONDS] | off | status`.
struct SimulateRequest {
  enum class Verb { kOn, kOff, kStatus };
  Verb verb = Verb::kStatus;
  std::string connector;
  std::optional<int64_t> seconds;
};

inline std::optional<SimulateRequest> parseSimulate(std::string_view args) {
  std::vector<std::string_view> words;
  size_t pos = 0;
  while (pos < args.size()) {
    while (pos < args.size() && args[pos] == ' ') ++pos;
    if (pos >= args.size()) break;
    const size_t end = std::min(args.find(' ', pos), args.size());
    words.push_back(args.substr(pos, end - pos));
    pos = end;
  }
  SimulateRequest req;
  if (words.empty() || (words.size() == 1 && words[0] == "status")) return req;
  if (words.size() == 1 && words[0] == "off") {
    req.verb = SimulateRequest::Verb::kOff;
    return req;
  }
  if (words[0] != "on" || words.size() < 2 || words.size() > 3) return std::nullopt;
  // Connector names end up in command lines and Lua: plain ones only.
  const auto plain = [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
           c == '.';
  };
  if (words[1].size() > 64 || !std::ranges::all_of(words[1], plain)) return std::nullopt;
  req.verb = SimulateRequest::Verb::kOn;
  req.connector = std::string(words[1]);
  if (words.size() == 3) {
    const auto s = words[2];
    if (s.empty() || s.size() > 7 || s.find_first_not_of("0123456789") != std::string_view::npos) return std::nullopt;
    const int64_t seconds = std::stoll(std::string(s));
    if (seconds <= 0 || seconds > kSimulateMaxSeconds) return std::nullopt;
    req.seconds = seconds;
  }
  return req;
}

// The plugin's answer, one line: "simulated CONNECTOR [SECONDS_LEFT]", "connected" (real glasses
// plugged in) or "none". Seconds round up: one with time left never says 0.
inline std::string simulateStatus(const std::optional<Simulation>& sim, bool real_connected, int64_t now_ms) {
  if (sim) {
    if (!sim->until_ms) return "simulated " + sim->connector;
    const int64_t left_ms = std::max<int64_t>(*sim->until_ms - now_ms, 0);
    return std::format("simulated {} {}", sim->connector, (left_ms + 999) / 1000);
  }
  return real_connected ? "connected" : "none";
}

}  // namespace omarchy::canvas::xreal
