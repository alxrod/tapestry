// SPDX-License-Identifier: BSD-3-Clause
// The glasses are looked at every few seconds; the time since the last look counts the way the
// glasses were then, on today's date. Time asleep doesn't count: the steady clock stops in
// suspend. The file is rewritten (atomically) about once a minute while there is new time, when
// the glasses come or go, and when the plugin unloads, so a crash loses at most a minute.

#include "glasses_time.hpp"
#include "glasses_time_log.hpp"
#include "xreal.hpp"

#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopTimer.hpp>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <system_error>

#include <unistd.h>

namespace omarchy::canvas {
namespace {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

constexpr auto kLookEvery = std::chrono::seconds(5);
constexpr auto kWriteEvery = std::chrono::seconds(60);
// A look that comes much later than planned (a stalled event loop) counts no more than this.
constexpr auto kLongestGap = std::chrono::minutes(2);

struct Look {
  Clock::time_point at;
  bool connected = false;
  bool in_use = false;
};

struct GlassesTime {
  SP<CEventLoopTimer> timer;
  glasses_time::Days days;
  std::optional<Look> last;
  std::optional<Clock::time_point> written;
  bool unwritten = false;
};

GlassesTime g_time;

fs::path filePath() {
  if (const char* state = std::getenv("XDG_STATE_HOME"); state && *state)
    return fs::path(state) / "omarchy-canvas" / "glasses-time.tsv";
  const char* home = std::getenv("HOME");
  return fs::path(home && *home ? home : "/tmp") / ".local/state/omarchy-canvas/glasses-time.tsv";
}

std::string today() {
  try {
    const auto now = std::chrono::zoned_time(std::chrono::current_zone(),
                                             std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()));
    return std::format("{:%F}", now);
  } catch (...) {
    return std::format("{:%F}", std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()));
  }
}

void writeFile() noexcept {
  try {
    const auto path = filePath();
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    const auto tmp = fs::path(path).concat(std::format(".{}.tmp", getpid()));
    {
      std::ofstream out(tmp, std::ios::trunc);
      out << glasses_time::format(g_time.days);
      if (!out.flush()) {
        fs::remove(tmp, ec);
        return;
      }
    }
    fs::rename(tmp, path, ec);
    if (ec) fs::remove(tmp, ec);
    g_time.written = Clock::now();
    g_time.unwritten = false;
  } catch (...) {
    // Keeping the log must never take the plugin down.
  }
}

void look() {
  const auto now = Clock::now();
  const Look current{now, xrealGlassesConnected(), xrealGlassesInUse()};
  bool changed = false;
  if (g_time.last) {
    const auto gap = std::min(now - g_time.last->at, Clock::duration(kLongestGap));
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(gap).count();
    if (g_time.last->connected && ms > 0) {
      glasses_time::add(g_time.days, today(), ms, true, g_time.last->in_use);
      g_time.unwritten = true;
    }
    changed = g_time.last->connected != current.connected;
  }
  g_time.last = current;
  if (g_time.unwritten && (changed || !g_time.written || now - *g_time.written >= kWriteEvery)) writeFile();
}

}  // namespace

void installGlassesTime() {
  g_time = {};
  {
    std::ifstream in(filePath());
    if (in) g_time.days = glasses_time::parse(std::string(std::istreambuf_iterator<char>(in), {}));
  }
  look();
  if (!g_pEventLoopManager) return;
  g_time.timer = makeShared<CEventLoopTimer>(
      kLookEvery,
      [](SP<CEventLoopTimer> self, void*) {
        look();
        self->updateTimeout(kLookEvery);
      },
      nullptr);
  g_pEventLoopManager->addTimer(g_time.timer);
}

void removeGlassesTime() {
  if (g_time.timer && g_pEventLoopManager) g_pEventLoopManager->removeTimer(g_time.timer);
  look();
  if (g_time.unwritten) writeFile();
  g_time = {};
}

}  // namespace omarchy::canvas
