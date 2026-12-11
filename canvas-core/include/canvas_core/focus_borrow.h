// SPDX-License-Identifier: MIT
#ifndef HOLODESK_CORE_FOCUS_BORROW_H_
#define HOLODESK_CORE_FOCUS_BORROW_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace holodesk::canvas {

// Focus borrowing: an agent's hidden keys for a window whose app (Wayland client) also holds the
// user's keyboard focus. One client has one wl_keyboard focus, so the keys can only reach the
// agent's window if that client's keyboard is entered there for a moment. The compositor waits
// until the user is idle, enters the agent's surface on the client's keyboards alone (Hyprland's
// own focus, the active window, borders and IPC never move), sends the burst and enters the
// user's surface again, while the user's window is drawn from a snapshot so its blur repaint never
// shows. These are the pure rules: which apps may be borrowed from, when to wait, when the
// snapshot may go.

enum class BorrowMode {
  kBorrow,          // borrow once the user is idle and nothing defers it
  kWaitUntilLeave,  // never borrow: wait until the user's focus and pointer leave the app
  kRefuse,          // never borrow and never wait: refuse at once, as without borrowing
};

// How an agent's text goes in. Paste, the default, offers the text as the app's clipboard alone and
// sends one chord, whatever the length (deskpilot keeps the offer until the app has read it); keys
// sends every key (the slowest borrow, but works everywhere); ime commits it in one text-input-v3
// commit_string while focus is borrowed (the app must have text-input enabled: Chrome and Electron
// only with --enable-wayland-ime).
enum class TextMethod { kKeys, kPaste, kIme };

struct BorrowPolicy {
  BorrowMode mode = BorrowMode::kBorrow;
  TextMethod method = TextMethod::kPaste;
  std::string paste_chord = "ctrl+v";  // ctrl+shift+v for terminals
  std::uint32_t idle_ms = 1500;    // no user key or pointer event for this long
  std::uint32_t max_wait_ms = 30000;  // then the action is refused
  bool operator==(const BorrowPolicy&) const = default;
};

struct BorrowRule {
  std::string app_glob;  // matched against the window's class (app id); '*' and '?' wildcards
  BorrowPolicy policy;
};

struct BorrowRules {
  std::vector<BorrowRule> rules;  // first match wins
  BorrowPolicy fallback;          // for an app no rule matches
};

// Parses `glob=mode[ idle:MS][ wait:MS][ method:keys|paste|ime][ chord:CHORD]` rules separated by
// ';'. `mode` is `borrow`, `wait-until-user-leaves-app` (alias `wait`) or `refuse`. A rule whose
// glob is `*` sets the fallback. Malformed rules are skipped and described in `errors`.
BorrowRules ParseBorrowRules(std::string_view spec, std::vector<std::string>* errors = nullptr);
BorrowPolicy PolicyFor(const BorrowRules& rules, std::string_view app_class);
bool GlobMatch(std::string_view glob, std::string_view text);
std::string_view BorrowModeName(BorrowMode mode);
std::string_view TextMethodName(TextMethod method);

// What the compositor sees when an agent's action for a window comes up.
struct BorrowObservation {
  bool user_keyboard_in_app = false;  // the user's keyboard focus is on a surface of the window's client
  bool user_pointer_in_app = false;   // the user's pointer is on a surface of the window's client
  bool user_in_window = false;        // the user's keyboard focus is on the agent's window itself
  std::uint64_t user_idle_ms = 0;     // since the user's last key, button, scroll or motion
  bool popup_open = false;            // a mapped xdg_popup (menu, <select>, tooltip) of the client that
                                      // defers the borrow (PopupDefers)
  bool ime_composing = false;         // an input method has a preedit (uncommitted text) in the client
  bool button_held = false;           // a user pointer button is down (drag, text selection)
  bool key_held = false;              // a user key is down
  std::uint64_t waited_ms = 0;        // since the action was queued
};

enum class BorrowVerdict {
  kGoNow,   // the user isn't in the app: send as usual, no borrow
  kBorrow,  // borrow now
  kWait,    // poll again later
  kRefuse,  // give up with `reason`
};

struct BorrowDecision {
  BorrowVerdict verdict = BorrowVerdict::kWait;
  std::string reason;  // why it waits or refuses; a stable code first, e.g. "idle: ..."
};

BorrowDecision DecideBorrow(const BorrowPolicy& policy, const BorrowObservation& seen);

// Whether a mapped popup of the app defers a borrow for the agent's window. The deferral keeps a
// borrow from closing a menu the user has open, so only a popup the user can see and use counts. A
// popup in the agent's own window is the agent's: waiting on it locks the agent out, since the
// agent's own Escape or choice is what would close it. A popup in a window the user can't see (a
// Map-only window, an inactive tab of a group, a workspace not on screen) is nobody's to use.
bool PopupDefers(bool in_agents_window, bool user_cant_see_window);

// When the snapshot of the user's window may be dropped after a borrow: once the app has
// committed `min_commits` frames since its surface was entered again and `settle_ms` have passed,
// or after `max_ms` whatever it did (an app that draws nothing on focus).
struct ThawPolicy {
  std::uint32_t min_commits = 1;
  std::uint32_t settle_ms = 16;
  std::uint32_t max_ms = 250;
};
bool ThawReady(const ThawPolicy& policy, std::uint32_t commits_since_refocus,
               std::uint64_t ms_since_refocus);

}  // namespace holodesk::canvas

#endif  // HOLODESK_CORE_FOCUS_BORROW_H_
