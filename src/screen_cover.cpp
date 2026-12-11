// SPDX-License-Identifier: MIT
#include "screen_cover.hpp"

#include "hypr_compat.hpp"
#include "screen_cover_policy.hpp"

#if OMARCHY_CANVAS_HYPRLAND_MINOR >= 57
#include <hyprland/src/debug/log/Logger.hpp>
#include <hyprland/src/ipc/s1/S1.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopTimer.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/render/Framebuffer.hpp>
#include <hyprland/src/render/OpenGL.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/render/pass/PassElement.hpp>
#include <hyprland/src/render/pass/RectPassElement.hpp>
#include <hyprland/src/render/pass/TexPassElement.hpp>
#include <hyprland/src/state/MonitorState.hpp>

#include <chrono>
#include <format>
#include <memory>
#include <unordered_map>
#endif

namespace omarchy::canvas {

#if OMARCHY_CANVAS_HYPRLAND_MINOR >= 57

namespace {

int64_t nowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

// One screen's frame as it was before the switch.
struct Shot {
  SP<Render::IFramebuffer> fb;
  Vector2D size;  // monitor pixels, transformed
  bool captured = false;
};

struct CoverState {
  std::unordered_map<std::string, std::shared_ptr<Shot>> shots;
  bool capturing = false;
  int64_t capture_started_ms = 0;
  std::vector<std::function<void()>> changes;  // waiting for the capture
  std::optional<cover::Hold> hold;
  uint64_t id = 0;       // the hold a release names; a stale one names an older hold
  bool claimed = false;  // a command started under the hold lifts it when it exits
  SP<CEventLoopTimer> timer;
  std::vector<CHyprSignalListener> listeners;
  hc::CommandHandle command;
} g_cover;

const cover::Timing kTiming{};

std::vector<PHLMONITOR> showingMonitors() {
  std::vector<PHLMONITOR> out;
  if (!State::monitorState()) return out;
  for (const auto& mon : State::monitorState()->monitors()) {
    if (mon && mon->m_enabled && mon->m_dpmsStatus && mon->m_name != "FALLBACK") out.push_back(mon);
  }
  return out;
}

PHLMONITOR monitorNamed(const std::string& name) {
  for (const auto& mon : showingMonitors()) {
    if (mon->m_name == name) return mon;
  }
  return nullptr;
}

void kick(const PHLMONITOR& mon) {
  if (!mon || !g_pHyprRenderer) return;
  g_pHyprRenderer->damageMonitor(mon);
  mon->scheduleFrame(Aquamarine::IOutput::AQ_SCHEDULE_ANIMATION);
}

void kickCovered() {
  for (const auto& [name, shot] : g_cover.shots) kick(monitorNamed(name));
}

void armTimer(std::optional<std::chrono::milliseconds> wait);

void endCover() {
  const bool had = g_cover.hold.has_value();
  g_cover.hold.reset();
  g_cover.claimed = false;
  if (had) kickCovered();
  g_cover.shots.clear();
  armTimer(std::nullopt);
}

void lift(int64_t now) {
  if (!g_cover.hold || g_cover.hold->done_ms) return;
  g_cover.hold->done_ms = now;
  const int64_t wait = std::max<int64_t>(cover::fadeFrom(*g_cover.hold, kTiming) - now, 0);
  armTimer(std::chrono::milliseconds(wait));
}

// A change run under the hold: the hold waits for what it started, if anything.
void runUnderHold(std::function<void()>& change) {
  g_cover.claimed = false;
  if (g_cover.hold) g_cover.hold->done_ms.reset();
  change();
  if (!g_cover.claimed) lift(nowMs());
}

void finishCapture() {
  if (!g_cover.capturing) return;
  g_cover.capturing = false;
  std::erase_if(g_cover.shots, [](const auto& kv) { return !kv.second->captured; });
  auto changes = std::move(g_cover.changes);
  g_cover.changes.clear();
  if (g_cover.shots.empty()) {
    LOG(Hyprutils::CLI::LOG_DEBUG, "tapestry: cover: no screen captured; switching uncovered");
    for (auto& change : changes) change();
    return;
  }
  g_cover.hold = cover::Hold{nowMs(), std::nullopt};
  ++g_cover.id;
  armTimer(std::chrono::milliseconds(kTiming.max_ms));
  for (auto& change : changes) runUnderHold(change);
  kickCovered();
}

void onTimer() {
  if (g_cover.capturing) {
    finishCapture();
    return;
  }
  if (!g_cover.hold) return;
  // The fade starts (or the hold ran out): frames from here until it's over (RENDER_POST).
  kickCovered();
}

void armTimer(std::optional<std::chrono::milliseconds> wait) {
  if (!g_pEventLoopManager) return;
  if (!g_cover.timer) {
    if (!wait) return;
    g_cover.timer = makeShared<CEventLoopTimer>(*wait, [](SP<CEventLoopTimer>, void*) { onTimer(); }, nullptr);
    g_pEventLoopManager->addTimer(g_cover.timer);
  } else {
    g_cover.timer->updateTimeout(wait);
  }
}

// Last in the frame: copies what the frame ended with into the shot.
class CCapturePassElement final : public IPassElement {
 public:
  explicit CCapturePassElement(std::shared_ptr<Shot> shot) : m_shot(std::move(shot)) {}

  std::vector<UP<IPassElement>> draw(Render::CRenderContext& ctx) override {
    const auto src = ctx.m_data.currentFB ? ctx.m_data.currentFB->getTexture() : nullptr;
    if (!src || !g_pHyprRenderer || !Render::GL::g_pHyprOpenGL) return {};
    auto& shot = *m_shot;
    if (!shot.fb) shot.fb = g_pHyprRenderer->createFB("tapestry-cover");
    if (!shot.fb) return {};
    if (!shot.fb->isAllocated() || shot.fb->m_size != shot.size) {
      if (!shot.fb->alloc(static_cast<int>(shot.size.x), static_cast<int>(shot.size.y))) return {};
    }
    shot.fb->setImageDescription(ctx.m_data.currentFB->imageDescription());
    const CRegion whole{0, 0, shot.size.x, shot.size.y};
    {
      auto bound = g_pHyprRenderer->bindTempFB(ctx, shot.fb);
      Render::GL::g_pHyprOpenGL->blend(false);
      Render::GL::CHyprOpenGLImpl::STextureRenderData rd;
      rd.damage = &whole;
      rd.a = 1.F;
      rd.allowDim = false;
      hc::renderTexture(ctx, src, CBox{{}, shot.size}, rd);
      // The screen's own alpha is whatever its layers left (mostly 0): the held frame is a
      // picture, opaque everywhere, or fading it would add it onto the live screen.
      glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
      Render::GL::CHyprOpenGLImpl::SRectRenderData opaque;
      opaque.damage = &whole;
      Render::GL::g_pHyprOpenGL->renderRect(ctx, CBox{{}, shot.size}, CHyprColor(0.0, 0.0, 0.0, 1.0), opaque);
      glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
      Render::GL::g_pHyprOpenGL->blend(true);
    }
    shot.captured = true;
    return {};
  }

  bool needsLiveBlur(Render::CRenderContext&) override { return false; }
  bool needsPrecomputeBlur(Render::CRenderContext&) override { return false; }
  const char* passName() override { return "CScreenCoverCapture"; }
  ePassElementType type() override { return EK_CUSTOM; }
  bool disableSimplification(Render::CRenderContext&) override { return true; }

 private:
  std::shared_ptr<Shot> m_shot;
};

void onRenderStage(const hc::RenderStageEvent& e) {
  if (!e.monitor) return;
  const auto it = g_cover.shots.find(e.monitor->m_name);
  if (it == g_cover.shots.end()) return;
  const auto& shot = it->second;
  if (e.stage == RENDER_POST) {
    if (g_cover.capturing) {
      if (!shot->captured) {
        kick(e.monitor);  // the next frame, whole
        return;
      }
      const bool all = std::ranges::all_of(g_cover.shots, [](const auto& kv) { return kv.second->captured; });
      if (all) armTimer(std::chrono::milliseconds(0));  // the change runs outside the frame
      return;
    }
    if (!g_cover.hold) return;
    const int64_t now = nowMs();
    if (cover::over(*g_cover.hold, now, kTiming)) {
      endCover();
    } else if (now >= cover::fadeFrom(*g_cover.hold, kTiming)) {
      kick(e.monitor);  // the next step of the fade
    }
    return;
  }
  if (e.stage != RENDER_LAST_MOMENT || !e.context) return;
  auto& ctx = e.context->get();
  if (ctx.m_mode != Render::RENDER_MODE_NORMAL) return;
  if (g_cover.capturing) {
    if (shot->captured) return;
    // Only a whole frame is the screen as it is; a partial one waits for the next.
    CRegion missing{0, 0, shot->size.x, shot->size.y};
    missing.subtract(ctx.m_data.damage);
    if (!missing.empty()) return;
    hc::addPass(ctx, makeUnique<CCapturePassElement>(shot));
    return;
  }
  if (!g_cover.hold || !shot->captured || !shot->fb) return;
  const double a = cover::heldAlpha(*g_cover.hold, nowMs(), kTiming);
  if (a <= 0.0) return;
  const Vector2D screen = e.monitor->m_transformedSize;
  const auto r = cover::heldBox(shot->size.x, shot->size.y, screen.x, screen.y);
  const CBox held{r.x, r.y, r.w, r.h};
  // The screen changed shape under the hold: black where the held frame doesn't reach.
  for (const CBox& bar : {CBox{0, 0, screen.x, held.y}, CBox{0, held.y + held.h, screen.x, screen.y - held.y - held.h},
                          CBox{0, held.y, held.x, held.h}, CBox{held.x + held.w, held.y, screen.x - held.x - held.w, held.h}}) {
    if (bar.w < 0.5 || bar.h < 0.5) continue;
    CRectPassElement::SRectData rd;
    rd.box = bar;
    rd.color = CHyprColor(0.0, 0.0, 0.0, a);
    hc::addPass(ctx, makeUnique<CRectPassElement>(rd));
  }
  CTexPassElement::SRenderData td;
  td.tex = shot->fb->getTexture();
  td.box = held;
  td.a = static_cast<float>(a);
  hc::addPass(ctx, makeUnique<CTexPassElement>(std::move(td)));
}

std::string onCoverCommand(std::string_view args) {
  // `hyprctl tapestry-cover done ID`, from releasingCover's wrapper.
  while (!args.empty() && args.front() == ' ') args.remove_prefix(1);
  if (!args.starts_with("done")) return "usage: tapestry-cover done ID";
  args.remove_prefix(4);
  while (!args.empty() && args.front() == ' ') args.remove_prefix(1);
  if (!g_cover.hold) return "no cover";
  if (std::to_string(g_cover.id) != args) return "stale";
  lift(nowMs());
  return "ok";
}

}  // namespace

void installScreenCover(HANDLE handle) {
  g_cover.listeners.push_back(hc::listenRenderStage([](const hc::RenderStageEvent& e) { onRenderStage(e); }));
  g_cover.command = HyprlandAPI::registerHyprCtlCommand(
      handle, IPC::Socket1::SCommand{
                  "tapestry-cover",
                  IPC::Socket1::COMMAND_MATCH_PREFIX,
                  [](const IPC::Socket1::SRequest& req) -> IPC::Socket1::SResponse {
                    std::string_view arg = req.command;
                    arg.remove_prefix(std::min(arg.size(), std::string_view("tapestry-cover").size()));
                    return onCoverCommand(arg);
                  },
              });
}

void removeScreenCover(HANDLE handle) {
  if (g_cover.command) HyprlandAPI::unregisterHyprCtlCommand(handle, g_cover.command);
  if (g_cover.timer && g_pEventLoopManager) g_pEventLoopManager->removeTimer(g_cover.timer);
  const bool had = g_cover.hold.has_value() || g_cover.capturing;
  auto changes = std::move(g_cover.changes);
  g_cover.listeners.clear();
  if (had) kickCovered();
  g_cover = {};
  for (auto& change : changes) change();
  if (g_pHyprRenderer) hc::mainPass().removeAllOfType("CScreenCoverCapture");
}

void coverThen(std::function<void()> change) {
  if (g_cover.capturing) {
    g_cover.changes.push_back(std::move(change));
    return;
  }
  // Still held from a switch a moment ago: this one joins it, and the hold waits for both.
  if (g_cover.hold && nowMs() < cover::fadeFrom(*g_cover.hold, kTiming)) {
    runUnderHold(change);
    return;
  }
  endCover();
  for (const auto& mon : showingMonitors()) {
    auto shot = std::make_shared<Shot>();
    shot->size = mon->m_transformedSize;
    g_cover.shots[mon->m_name] = std::move(shot);
  }
  if (g_cover.shots.empty() || !g_pEventLoopManager) {
    g_cover.shots.clear();
    change();
    return;
  }
  g_cover.capturing = true;
  g_cover.capture_started_ms = nowMs();
  g_cover.changes.push_back(std::move(change));
  armTimer(std::chrono::milliseconds(kTiming.capture_ms));
  kickCovered();
}

std::vector<std::string> releasingCover(std::vector<std::string> argv) {
  if (!g_cover.hold || argv.empty()) return argv;
  g_cover.claimed = true;
  std::vector<std::string> out = {"sh", "-c", std::format("\"$@\"; exec hyprctl tapestry-cover done {}", g_cover.id),
                                  "sh"};
  out.insert(out.end(), argv.begin(), argv.end());
  return out;
}

#else

void installScreenCover(HANDLE) {}
void removeScreenCover(HANDLE) {}
void coverThen(std::function<void()> change) { change(); }
std::vector<std::string> releasingCover(std::vector<std::string> argv) { return argv; }

#endif

}  // namespace omarchy::canvas
