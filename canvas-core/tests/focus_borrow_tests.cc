// SPDX-License-Identifier: MIT
#include <iostream>

#include "canvas_core/focus_borrow.h"

using namespace holodesk::canvas;
namespace {
int checks = 0, failures = 0;
#define CHECK(...) do { ++checks; if (!(__VA_ARGS__)) { ++failures; \
  std::cerr << __LINE__ << " " << #__VA_ARGS__ << '\n'; } } while (false)

BorrowObservation InApp() {
  BorrowObservation seen;
  seen.user_keyboard_in_app = true;
  seen.user_idle_ms = 5000;
  return seen;
}

void Globs() {
  CHECK(GlobMatch("*", ""));
  CHECK(GlobMatch("*", "google-chrome"));
  CHECK(GlobMatch("chrome-*", "chrome-discord.com__app-Default"));
  CHECK(!GlobMatch("chrome-*", "google-chrome"));
  CHECK(GlobMatch("*discord*", "chrome-discord.com__app-Default"));
  CHECK(GlobMatch("a?c", "abc"));
  CHECK(!GlobMatch("a?c", "ac"));
  CHECK(GlobMatch("a*b*c", "axxbyyc"));
  CHECK(!GlobMatch("a*b*c", "axxbyy"));
  CHECK(GlobMatch("Slack", "Slack"));
  CHECK(!GlobMatch("slack", "Slack"));  // classes are matched as written
}

void Parsing() {
  std::vector<std::string> errors;
  auto rules = ParseBorrowRules("", &errors);
  CHECK(rules.rules.empty() && errors.empty());
  CHECK(PolicyFor(rules, "anything") == BorrowPolicy{});
  // Agents paste unless a rule says otherwise: keys and ime are opt-in.
  CHECK(PolicyFor(rules, "google-chrome").method == TextMethod::kPaste);
  CHECK(PolicyFor(ParseBorrowRules("*=borrow idle:800"), "x").method == TextMethod::kPaste);
  CHECK(PolicyFor(ParseBorrowRules("x=borrow method:keys"), "x").method == TextMethod::kKeys);

  rules = ParseBorrowRules(
      " *discord* = wait-until-user-leaves-app ; chrome-*=borrow idle:800 wait:5000;"
      "*=borrow idle:2000; Slack=refuse",
      &errors);
  CHECK(errors.empty());
  CHECK(rules.rules.size() == 3);
  CHECK(PolicyFor(rules, "chrome-discord.com__app-Default").mode == BorrowMode::kWaitUntilLeave);
  const auto web = PolicyFor(rules, "chrome-example.com__app-Default");
  CHECK(web.mode == BorrowMode::kBorrow && web.idle_ms == 800 && web.max_wait_ms == 5000);
  // The fallback's options carry into rules after it; `Slack` came after `*`.
  CHECK(PolicyFor(rules, "Slack").mode == BorrowMode::kRefuse);
  CHECK(PolicyFor(rules, "Slack").idle_ms == 2000);
  CHECK(PolicyFor(rules, "google-chrome").idle_ms == 2000);
  CHECK(PolicyFor(rules, "google-chrome").mode == BorrowMode::kBorrow);

  rules = ParseBorrowRules("foot=borrow method:paste chord:ctrl+shift+v; *=borrow method:paste; vim=borrow method:keys; ed=borrow method:ime", &errors);
  CHECK(errors.empty());
  CHECK(PolicyFor(rules, "foot").method == TextMethod::kPaste && PolicyFor(rules, "foot").paste_chord == "ctrl+shift+v");
  CHECK(PolicyFor(rules, "google-chrome").method == TextMethod::kPaste && PolicyFor(rules, "google-chrome").paste_chord == "ctrl+v");
  CHECK(PolicyFor(rules, "vim").method == TextMethod::kKeys);  // after `*`, so it starts from paste and sets keys
  CHECK(PolicyFor(rules, "ed").method == TextMethod::kIme);
  CHECK(TextMethodName(TextMethod::kPaste) == "paste");
  errors.clear();
  rules = ParseBorrowRules("a=borrow method:fax; b=borrow chord:", &errors);
  CHECK(errors.size() == 2 && rules.rules.empty());

  rules = ParseBorrowRules("x=wait", &errors);
  CHECK(PolicyFor(rules, "x").mode == BorrowMode::kWaitUntilLeave);

  errors.clear();
  rules = ParseBorrowRules("noequals; =borrow; a=; b=borrow idle:x; c=jump; d=borrow idle:99999999; e=borrow", &errors);
  CHECK(errors.size() == 6);
  CHECK(rules.rules.size() == 1 && rules.rules[0].app_glob == "e");
  CHECK(BorrowModeName(BorrowMode::kWaitUntilLeave) == "wait-until-user-leaves-app");
}

void Decisions() {
  const BorrowPolicy policy;  // borrow, idle 1500, wait 30000

  BorrowObservation away;
  away.user_idle_ms = 0;
  away.popup_open = true;  // a popup elsewhere doesn't matter when the user isn't in the app
  CHECK(DecideBorrow(policy, away).verdict == BorrowVerdict::kGoNow);
  CHECK(DecideBorrow({BorrowMode::kRefuse}, away).verdict == BorrowVerdict::kGoNow);

  auto seen = InApp();
  CHECK(DecideBorrow(policy, seen).verdict == BorrowVerdict::kBorrow);

  // Pointer alone counts as being in the app.
  seen = InApp();
  seen.user_keyboard_in_app = false;
  seen.user_pointer_in_app = true;
  CHECK(DecideBorrow(policy, seen).verdict == BorrowVerdict::kBorrow);

  seen = InApp();
  seen.user_idle_ms = 1499;
  auto d = DecideBorrow(policy, seen);
  CHECK(d.verdict == BorrowVerdict::kWait && d.reason.starts_with("idle:"));
  seen.user_idle_ms = 1500;
  CHECK(DecideBorrow(policy, seen).verdict == BorrowVerdict::kBorrow);

  // Each deferral holds even when the user is idle, in this precedence.
  seen = InApp();
  seen.popup_open = true;
  CHECK(DecideBorrow(policy, seen).reason.starts_with("popup:"));
  seen.ime_composing = true;
  CHECK(DecideBorrow(policy, seen).reason.starts_with("popup:"));
  seen.popup_open = false;
  CHECK(DecideBorrow(policy, seen).reason.starts_with("ime:"));
  seen.key_held = true;
  CHECK(DecideBorrow(policy, seen).reason.starts_with("key:"));
  seen.button_held = true;
  CHECK(DecideBorrow(policy, seen).reason.starts_with("button:"));
  CHECK(DecideBorrow(policy, seen).verdict == BorrowVerdict::kWait);

  // Waiting gives up after max_wait_ms, naming what it waited on.
  seen.waited_ms = 30000;
  d = DecideBorrow(policy, seen);
  CHECK(d.verdict == BorrowVerdict::kRefuse && d.reason.find("button:") != std::string::npos);

  // wait-until-user-leaves-app never borrows, however idle.
  BorrowPolicy leave;
  leave.mode = BorrowMode::kWaitUntilLeave;
  leave.idle_ms = 0;
  leave.max_wait_ms = 100;
  seen = InApp();
  seen.user_idle_ms = 1'000'000;
  d = DecideBorrow(leave, seen);
  CHECK(d.verdict == BorrowVerdict::kWait && d.reason.starts_with("policy:"));
  seen.waited_ms = 100;
  CHECK(DecideBorrow(leave, seen).verdict == BorrowVerdict::kRefuse);
  seen.user_keyboard_in_app = false;
  CHECK(DecideBorrow(leave, seen).verdict == BorrowVerdict::kGoNow);

  // The user typing in the agent's own window is never borrowed from; it waits like leave-only.
  seen = InApp();
  seen.user_in_window = true;
  d = DecideBorrow(policy, seen);
  CHECK(d.verdict == BorrowVerdict::kWait && d.reason.starts_with("window:"));
  seen.waited_ms = 30000;
  CHECK(DecideBorrow(policy, seen).verdict == BorrowVerdict::kRefuse);

  // refuse refuses at once.
  seen = InApp();
  CHECK(DecideBorrow({BorrowMode::kRefuse}, seen).verdict == BorrowVerdict::kRefuse);
}

void Popups() {
  // Only a popup the user can see and use defers: the agent's own dropdown never locks it out.
  CHECK(PopupDefers(false, false));   // a menu open in the user's window
  CHECK(!PopupDefers(true, false));   // the agent's <select>, in the window it acts on
  CHECK(!PopupDefers(false, true));   // another Map-only window of the agent's, or one off screen
  CHECK(!PopupDefers(true, true));
}

void Thaw() {
  const ThawPolicy policy;  // 1 commit, 16 ms, 250 ms cap
  CHECK(!ThawReady(policy, 0, 0));
  CHECK(!ThawReady(policy, 1, 10));   // committed, too soon
  CHECK(ThawReady(policy, 1, 16));
  CHECK(!ThawReady(policy, 0, 200));  // nothing committed yet
  CHECK(ThawReady(policy, 0, 250));   // the cap
  CHECK(ThawReady({2, 0, 1000}, 2, 0));
  CHECK(!ThawReady({2, 0, 1000}, 1, 999));
}

}  // namespace

int main() {
  Globs();
  Parsing();
  Decisions();
  Popups();
  Thaw();
  std::cout << checks << " checks, " << failures << " failures\n";
  return failures ? 1 : 0;
}
