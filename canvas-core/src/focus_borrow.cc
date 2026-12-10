// SPDX-License-Identifier: MIT
#include "canvas_core/focus_borrow.h"

#include <charconv>

namespace holodesk::canvas {
namespace {

std::string_view Trim(std::string_view s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
  return s;
}

bool ParseMs(std::string_view text, std::uint32_t& out) {
  if (text.empty() || text.size() > 7) return false;
  std::uint32_t value = 0;
  const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (ec != std::errc{} || end != text.data() + text.size()) return false;
  out = value;
  return true;
}

void Error(std::vector<std::string>* errors, std::string_view rule, std::string_view why) {
  if (errors) errors->push_back(std::string(rule) + ": " + std::string(why));
}

}  // namespace

std::string_view TextMethodName(TextMethod method) {
  switch (method) {
    case TextMethod::kKeys: return "keys";
    case TextMethod::kPaste: return "paste";
    case TextMethod::kIme: return "ime";
  }
  return "keys";
}

std::string_view BorrowModeName(BorrowMode mode) {
  switch (mode) {
    case BorrowMode::kBorrow: return "borrow";
    case BorrowMode::kWaitUntilLeave: return "wait-until-user-leaves-app";
    case BorrowMode::kRefuse: return "refuse";
  }
  return "borrow";
}

bool GlobMatch(std::string_view glob, std::string_view text) {
  // Iterative wildcard match with one backtrack point for the last '*'.
  std::size_t g = 0, t = 0, star = std::string_view::npos, mark = 0;
  while (t < text.size()) {
    if (g < glob.size() && (glob[g] == '?' || glob[g] == text[t])) {
      ++g;
      ++t;
    } else if (g < glob.size() && glob[g] == '*') {
      star = g++;
      mark = t;
    } else if (star != std::string_view::npos) {
      g = star + 1;
      t = ++mark;
    } else {
      return false;
    }
  }
  while (g < glob.size() && glob[g] == '*') ++g;
  return g == glob.size();
}

BorrowRules ParseBorrowRules(std::string_view spec, std::vector<std::string>* errors) {
  BorrowRules out;
  while (!spec.empty()) {
    const auto semi = spec.find(';');
    const auto raw = Trim(spec.substr(0, semi));
    spec = semi == std::string_view::npos ? std::string_view{} : spec.substr(semi + 1);
    if (raw.empty()) continue;
    const auto eq = raw.find('=');
    if (eq == std::string_view::npos) {
      Error(errors, raw, "expected app=mode");
      continue;
    }
    const auto glob = Trim(raw.substr(0, eq));
    auto rest = Trim(raw.substr(eq + 1));
    if (glob.empty()) {
      Error(errors, raw, "no app");
      continue;
    }
    BorrowPolicy policy = out.fallback;
    bool ok = true, have_mode = false;
    while (!rest.empty()) {
      const auto sp = rest.find(' ');
      const auto word = rest.substr(0, sp);
      rest = sp == std::string_view::npos ? std::string_view{} : Trim(rest.substr(sp + 1));
      if (word == "borrow") {
        policy.mode = BorrowMode::kBorrow;
        have_mode = true;
      } else if (word == "wait-until-user-leaves-app" || word == "wait") {
        policy.mode = BorrowMode::kWaitUntilLeave;
        have_mode = true;
      } else if (word == "refuse") {
        policy.mode = BorrowMode::kRefuse;
        have_mode = true;
      } else if (word.starts_with("idle:")) {
        ok = ParseMs(word.substr(5), policy.idle_ms) && ok;
      } else if (word.starts_with("wait:")) {
        ok = ParseMs(word.substr(5), policy.max_wait_ms) && ok;
      } else if (word == "method:keys") {
        policy.method = TextMethod::kKeys;
      } else if (word == "method:paste") {
        policy.method = TextMethod::kPaste;
      } else if (word == "method:ime") {
        policy.method = TextMethod::kIme;
      } else if (word.starts_with("chord:") && word.size() > 6) {
        policy.paste_chord = std::string(word.substr(6));
      } else {
        ok = false;
      }
    }
    if (!ok || !have_mode) {
      Error(errors, raw, have_mode ? "bad option" : "no mode (borrow, wait-until-user-leaves-app, refuse)");
      continue;
    }
    if (glob == "*")
      out.fallback = policy;
    else
      out.rules.push_back({std::string(glob), policy});
  }
  return out;
}

BorrowPolicy PolicyFor(const BorrowRules& rules, std::string_view app_class) {
  for (const auto& rule : rules.rules) {
    if (GlobMatch(rule.app_glob, app_class)) return rule.policy;
  }
  return rules.fallback;
}

bool PopupDefers(bool in_agents_window, bool user_cant_see_window) {
  return !in_agents_window && !user_cant_see_window;
}

BorrowDecision DecideBorrow(const BorrowPolicy& policy, const BorrowObservation& seen) {
  if (!seen.user_keyboard_in_app && !seen.user_pointer_in_app) return {BorrowVerdict::kGoNow, {}};
  if (policy.mode == BorrowMode::kRefuse)
    return {BorrowVerdict::kRefuse, "policy: this app is set to refuse agent input while the user is in it"};
  // Why it would wait now; the reason a refusal after the wait names.
  std::string wait;
  if (seen.user_in_window)
    wait = "window: the user is in this window";
  else if (policy.mode == BorrowMode::kWaitUntilLeave)
    wait = "policy: this app is set to wait until the user leaves it";
  else if (seen.button_held)
    wait = "button: the user holds a pointer button (a drag or selection)";
  else if (seen.key_held)
    wait = "key: the user holds a key";
  else if (seen.popup_open)
    wait = "popup: the app has a menu or popup open";
  else if (seen.ime_composing)
    wait = "ime: an input method is composing in the app";
  else if (seen.user_idle_ms < policy.idle_ms)
    wait = "idle: the user is active in the app";
  if (wait.empty()) return {BorrowVerdict::kBorrow, {}};
  if (seen.waited_ms >= policy.max_wait_ms) return {BorrowVerdict::kRefuse, "waited too long; " + wait};
  return {BorrowVerdict::kWait, std::move(wait)};
}

bool ThawReady(const ThawPolicy& policy, std::uint32_t commits_since_refocus,
               std::uint64_t ms_since_refocus) {
  if (ms_since_refocus >= policy.max_ms) return true;
  return commits_since_refocus >= policy.min_commits && ms_since_refocus >= policy.settle_ms;
}

}  // namespace holodesk::canvas
