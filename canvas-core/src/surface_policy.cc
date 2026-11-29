#include "canvas_core/surface_policy.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <optional>
#include <set>
namespace holodesk::canvas {
namespace {
std::optional<std::int64_t> PresentationDeadline(std::int64_t started_us,
                                               std::int64_t wait_us) {
  if (started_us <= 0 || wait_us <= 0 ||
      started_us > std::numeric_limits<std::int64_t>::max() - wait_us)
    return std::nullopt;
  return started_us + wait_us;
}
bool SameSize(Bounds a, Bounds b) {
  return std::abs(a.width - b.width) < .5 && std::abs(a.height - b.height) < .5;
}
}  // namespace
bool SurfacePresentationTiming::IsOnTime() const {
  const auto deadline = PresentationDeadline(started_us, wait_us);
  // Successful host feedback may use a display/vsync timestamp later than
  // callback delivery. Chromium validates that native feedback; our deadline
  // applies to its presentation stamp without imposing another clock order.
  return deadline && presented_us >= started_us && presented_us <= *deadline &&
         delivered_us >= started_us;
}
bool CanRequestSurfacePresentation(std::int64_t started_us, std::int64_t now_us,
                                   std::int64_t wait_us) {
  const auto deadline = PresentationDeadline(started_us, wait_us);
  return deadline && now_us >= started_us && now_us < *deadline;
}
bool SurfacePresentationRequest::Matches(const SurfacePresentationRequest& current,
                                         bool any_size) const {
  return ticket && generation && document && width > 0 && height > 0 &&
         ticket == current.ticket && generation == current.generation &&
         document == current.document &&
         (any_size ? current.width > 0 && current.height > 0
                   : width == current.width && height == current.height);
}
Bounds RetainedSampleBounds(Bounds content, double sample_width,
                            double sample_height, double page_width,
                            double device_scale) {
  const double width = std::isfinite(page_width) && page_width > 0
      ? page_width : content.width;
  if (!std::isfinite(sample_width) || !std::isfinite(sample_height) ||
      !std::isfinite(width) || sample_width <= 0 || sample_height <= 0 ||
      width <= 0)
    return {};
  // A sample captured for this rectangle, or within one DIP of its target
  // width (edge rounding), is drawn at its own pixels: resampling by a
  // fraction of a pixel blurs its text.
  if (std::isfinite(device_scale) && device_scale > 0) {
    const double tolerance = 2 * std::max(1.0, device_scale);
    const bool fits_view =
        std::abs(sample_width - content.width * device_scale) <= tolerance &&
        std::abs(sample_height - content.height * device_scale) <= tolerance;
    if (fits_view ||
        std::abs(sample_width - width * device_scale) <= std::max(1.0, device_scale))
      return {content.x, content.y, sample_width / device_scale,
              sample_height / device_scale};
  }
  return {content.x, content.y, width, sample_height * width / sample_width};
}
SamplePixels RetainedSampleBound(Mode destination, Bounds content,
                                 double device_scale) {
  if (!std::isfinite(content.width) || !std::isfinite(content.height) ||
      !std::isfinite(device_scale) || content.width <= 0 || content.height <= 0 ||
      device_scale <= 0)
    return {};
  if (destination != Mode::kMap) return {kMotionSampleAxis, kMotionSampleAxis};
  const auto axis = [&](double dip) {
    return int(std::clamp(std::ceil(dip * device_scale - 1e-6), 1.0,
                          double(kMaximumSampleAxis)));
  };
  return {axis(content.width), axis(content.height)};
}
SamplePixels RetainedSampleCaptureSize(double width, double height,
                                       double device_scale, SamplePixels maximum) {
  if (!std::isfinite(width) || !std::isfinite(height) ||
      !std::isfinite(device_scale) || width <= 0 || height <= 0 ||
      device_scale <= 0 || maximum.width <= 0 || maximum.height <= 0)
    return {};
  width *= device_scale;
  height *= device_scale;
  const double scale = std::min({1.0, maximum.width / width, maximum.height / height});
  const SamplePixels fit{std::max(1, int(std::floor(width * scale))),
                         std::max(1, int(std::floor(height * scale)))};
  // A page shaped like its display box fills it exactly, so it draws 1:1.
  // The box's DIP-rounded edges can shift its shape by up to a DIP on either
  // axis; the resulting stretch is a fraction of a percent.
  const double tolerance = 2 * std::max(1.0, std::ceil(device_scale));
  const double aspect = width / height;
  if (std::abs(maximum.height * aspect - maximum.width) <= tolerance ||
      std::abs(maximum.width / aspect - maximum.height) <= tolerance)
    if (std::abs(fit.width - maximum.width) <= 2 * tolerance &&
        std::abs(fit.height - maximum.height) <= 2 * tolerance)
      return maximum;
  return fit;
}
SurfacePolicy::Destinations SurfacePolicy::Plan(const Layout& l) const {
  Destinations result;
  std::set<Id> tiled;
  std::function<void(const Tile&)> collect = [&](const Tile& t) {
    if (t.leaf()) tiled.insert(t.card);
    for (const auto& child : t.children) collect(child);
  };
  if (l.tree) collect(*l.tree);
  const auto* focused_pair =
      l.mode == Mode::kFocus ? FindMapDock(l, l.active) : nullptr;
  const auto focused_members =
      focused_pair ? MapDockMembers(l, *focused_pair) : std::vector<Id>{};
  for (const auto& c : l.cards) {
    result.existing.insert(c.windows.begin(), c.windows.end());
    const Id top = Top(c);
    if (l.mode == Mode::kMap && live_map_) {
      if (visible_.contains(top)) result.live.insert(top);
    } else if (l.mode == Mode::kMap) {
      // Map pages stay dormant behind their samples. Only the resized window
      // and a page rendering once for its missing sample need a live surface.
      const auto surface = surfaces_.find(top);
      const bool rendering = surface != surfaces_.end() &&
          surface->second.sample_render &&
          surface->second.mode == SurfaceMode::kResumePending;
      ((top == interaction_ || rendering) ? result.live : result.preview).insert(top);
    } else if (l.mode == Mode::kFocus &&
             (l.active == c.id ||
              std::find(focused_members.begin(), focused_members.end(), c.id) !=
                  focused_members.end()))
      result.live.insert(top);
    else if (l.mode == Mode::kMultitask && tiled.contains(c.id))
      result.live.insert(top);
  }
  return result;
}
SurfacePolicy::SurfacePolicy(bool live_map) : live_map_(live_map) {}
SurfacePolicy::~SurfacePolicy() = default;
SurfacePolicy::SurfacePolicy(const SurfacePolicy&) = default;
SurfacePolicy& SurfacePolicy::operator=(const SurfacePolicy&) = default;
SurfacePolicy::SurfacePolicy(SurfacePolicy&&) noexcept = default;
SurfacePolicy& SurfacePolicy::operator=(SurfacePolicy&&) noexcept = default;
void SurfacePolicy::Reconcile(const Layout& l, bool retry_unavailable) {
  const bool was_map = map_;
  map_ = l.mode == Mode::kMap;
  if (live_map_ && !map_) visible_.clear();
  // A layout change waits for Map to settle again before capturing.
  settled_ = false;
  const auto [existing, live, preview] = Plan(l);
  std::erase_if(surfaces_,
                [&](auto& pair) { return !existing.contains(pair.first); });
  card_sizes_.clear();
  for (const auto& card : l.cards)
    for (const Id window : card.windows)
      card_sizes_[window] = {0, 0, card.bounds.width, card.bounds.height};
  sample_renders_.clear();
  for (auto id : existing) {
    auto [entry, inserted] = surfaces_.try_emplace(id);
    auto& s = entry->second;
    if (inserted) {
      s.generation = next_generation_++;
      // A page admitted into Map stands for the card it was admitted with.
      if (map_ && !live_map_) s.sampled = card_sizes_[id];
    }
    if (map_ && live_map_ && live.contains(id)) {
      // Map shows the real host immediately. It has no input or capture
      // handoff to fence while the owner produces its first frame.
      if (s.mode != SurfaceMode::kLive) {
        s.mode = SurfaceMode::kLive;
        s.generation = next_generation_++;
      }
    } else if (live.contains(id)) {
      // A Map page's own sample render stays unseen. Any other live
      // destination, including the resized Map window, is presented.
      if (!map_ || id == interaction_) s.sample_render = false;
      if (map_ && s.sample_render && s.mode == SurfaceMode::kResumePending &&
          !SameSize(render_sizes_[id], card_sizes_[id])) {
        // Resized before its frame arrived: capture once at the newer size.
        CancelSampleRender(id, s);
        RequestSampleRender(id);
        continue;
      }
      if (map_ && !s.sample_render) live_in_map_.insert(id);
      else if (!map_) live_in_map_.erase(id);
      if (s.mode == SurfaceMode::kUnavailable && !retry_unavailable) continue;
      if (s.mode != SurfaceMode::kLive &&
          s.mode != SurfaceMode::kResumePending) {
        s.mode = SurfaceMode::kResumePending;
        s.generation = next_generation_++;
      }
    } else if (preview.contains(id)) {
      switch (s.mode) {
        case SurfaceMode::kLive:
          // Capture the presented page now. Presented live in Map (a resize),
          // it was laid out at the card size. From Focus or Multitask the
          // sample keeps standing for the card size it stood for: it is stale
          // only if the card's Map size changed meanwhile (or was never known).
          s.mode = SurfaceMode::kRetainPending;
          s.generation = next_generation_++;
          if (was_map && live_in_map_.contains(id)) s.sampled = card_sizes_[id];
          break;
        case SurfaceMode::kResumePending:
          // A resize ended before its live frame arrived. Keep showing the
          // sample; a missing or stale one renders once at the card size.
          s.mode = s.has_preview ? SurfaceMode::kFrozen : SurfaceMode::kUnavailable;
          s.generation = next_generation_++;
          RequestSampleRender(id);
          break;
        case SurfaceMode::kHidden:
          s.generation = next_generation_++;
          if (s.has_preview) {
            s.mode = SurfaceMode::kFrozen;
            RequestSampleRender(id);
          } else {
            // A cached thumbnail shows something at once for the same card.
            s.mode = SurfaceMode::kRetainPending;
          }
          break;
        case SurfaceMode::kFrozen:
        case SurfaceMode::kUnavailable:
          RequestSampleRender(id);
          break;
        case SurfaceMode::kRetainPending:
          break;
      }
      live_in_map_.erase(id);
    } else {
      live_in_map_.erase(id);
      if (s.mode != SurfaceMode::kHidden) {
        s.mode = SurfaceMode::kHidden;
        s.generation = next_generation_++;
        s.sample_render = false;
      }
    }
  }
  std::erase_if(live_in_map_, [&](Id id) { return !surfaces_.contains(id); });
  std::erase_if(expired_resumes_, [&](const auto& pair) {
    const auto found = surfaces_.find(pair.first);
    return !live.contains(pair.first) || found == surfaces_.end() ||
           found->second.mode != SurfaceMode::kUnavailable ||
           found->second.generation != pair.second.generation ||
           found->second.document != pair.second.document;
  });
  StartSampleRenders();
}
bool SurfacePolicy::Stale(Id window, const Surface& s) const {
  const auto card = card_sizes_.find(window);
  return card != card_sizes_.end() && !SameSize(s.sampled, card->second);
}
void SurfacePolicy::RequestSampleRender(Id window) {
  const auto found = surfaces_.find(window);
  if (!map_ || live_map_ || found == surfaces_.end()) return;
  const auto& s = found->second;
  // A sample captured at the card's current size needs nothing. Otherwise the
  // page renders once, unless its render failed or the budget evicted it.
  const bool needed = s.mode == SurfaceMode::kUnavailable ||
      (s.mode == SurfaceMode::kFrozen && Stale(window, s));
  if (!needed || s.sample_failed || s.sample_render ||
      std::ranges::find(sample_renders_, window) != sample_renders_.end())
    return;
  sample_renders_.push_back(window);
}
void SurfacePolicy::CancelSampleRender(Id window, Surface& s) {
  s.sample_render = false;
  s.mode = s.has_preview ? SurfaceMode::kFrozen : SurfaceMode::kUnavailable;
  s.generation = next_generation_++;
  render_sizes_.erase(window);
}
void SurfacePolicy::StartSampleRenders() {
  std::erase_if(render_sizes_, [&](const auto& entry) {
    const auto found = surfaces_.find(entry.first);
    return found == surfaces_.end() || !found->second.sample_render;
  });
  if (!map_) {
    sample_renders_.clear();
    return;
  }
  if (!settled_) return;
  std::size_t active = render_sizes_.size();
  for (auto queued = sample_renders_.begin();
       queued != sample_renders_.end() && active < kMaxSampleRenders;) {
    const Id window = *queued;
    if (!visible_.contains(window)) {
      ++queued;  // Waits on screen order; the page has no frame off screen.
      continue;
    }
    queued = sample_renders_.erase(queued);
    const auto found = surfaces_.find(window);
    const auto card = card_sizes_.find(window);
    if (found == surfaces_.end() || card == card_sizes_.end()) continue;
    auto& s = found->second;
    if (s.sample_render || s.sample_failed ||
        (s.mode != SurfaceMode::kUnavailable &&
         !(s.mode == SurfaceMode::kFrozen && Stale(window, s))))
      continue;
    s.mode = SurfaceMode::kResumePending;
    s.generation = next_generation_++;
    s.sample_render = true;
    render_sizes_[window] = card->second;
    expired_resumes_.erase(window);
    ++active;
  }
}
void SurfacePolicy::SetMapVisibility(const Layout& layout, std::set<Id> visible) {
  if (!live_map_ || layout.mode != Mode::kMap || visible_ == visible) return;
  visible_ = std::move(visible);
  Reconcile(layout, /*retry_unavailable=*/false);
}
void SurfacePolicy::MapSettled(std::set<Id> visible) {
  if (!map_) return;
  settled_ = true;
  visible_ = std::move(visible);
  // A render that has not presented yet waits again for its window to return.
  for (auto& [window, s] : surfaces_) {
    if (!s.sample_render || s.mode != SurfaceMode::kResumePending ||
        visible_.contains(window))
      continue;
    CancelSampleRender(window, s);
    RequestSampleRender(window);
  }
  StartSampleRenders();
}
void SurfacePolicy::RefreshSample(Id window) {
  const auto found = surfaces_.find(window);
  if (!map_ || found == surfaces_.end() ||
      found->second.mode != SurfaceMode::kFrozen)
    return;
  found->second.sampled = {};  // Stale: the page it shows was still loading.
  RequestSampleRender(window);
  StartSampleRenders();
}
void SurfacePolicy::SampleLost(Id window) {
  const auto found = surfaces_.find(window);
  if (found == surfaces_.end() || found->second.mode != SurfaceMode::kFrozen)
    return;
  auto& s = found->second;
  s.has_preview = false;
  s.mode = SurfaceMode::kUnavailable;
  s.generation = next_generation_++;
  RequestSampleRender(window);
  StartSampleRenders();
}
bool SurfacePolicy::SampleUnavailable(Id window) const {
  const auto found = surfaces_.find(window);
  return found != surfaces_.end() &&
         found->second.mode == SurfaceMode::kUnavailable && found->second.sample_failed;
}
bool SurfacePolicy::RetryUnavailableWindow(const Layout& l, Id window) {
  const auto found = surfaces_.find(window);
  if (found == surfaces_.end() ||
      found->second.mode != SurfaceMode::kUnavailable ||
      !Plan(l).live.contains(window))
    return false;
  found->second.mode = SurfaceMode::kResumePending;
  found->second.generation = next_generation_++;
  expired_resumes_.erase(window);
  return true;
}
bool SurfacePolicy::Ready(Id id, Id generation, Id document, bool success,
                          Bounds captured) {
  auto it = surfaces_.find(id);
  if (it == surfaces_.end() || it->second.generation != generation ||
      it->second.document != document)
    return false;
  auto& s = it->second;
  // Explicit negative evidence also retires an expired receipt, without
  // allowing plain Ready(true) to revive an unavailable surface.
  if (!success) expired_resumes_.erase(id);
  if (s.mode != SurfaceMode::kRetainPending &&
      s.mode != SurfaceMode::kResumePending)
    return false;
  if (s.sample_render) {
    // The rendered page is captured next; the captured sample ends the render.
    if (success && s.mode == SurfaceMode::kResumePending) {
      s.mode = SurfaceMode::kRetainPending;
      s.generation = next_generation_++;
      return true;
    }
    s.sample_render = false;
    s.sample_failed = !success;
    if (success) {
      s.has_preview = true;
      if (const auto target = render_sizes_.find(id); target != render_sizes_.end())
        s.sampled = target->second;
    }
    s.mode = success ? SurfaceMode::kFrozen : SurfaceMode::kUnavailable;
    // The card may have changed size during the render: that is stale too.
    if (success) RequestSampleRender(id);
    StartSampleRenders();
    return true;
  }
  if (!success) {
    // A Map page that could not hand over or decode a sample renders once.
    const bool capture = s.mode == SurfaceMode::kRetainPending;
    s.mode = SurfaceMode::kUnavailable;
    if (capture) {
      RequestSampleRender(id);
      StartSampleRenders();
    }
    return true;
  }
  // A page that presented or was captured can render again for Map.
  s.sample_failed = false;
  expired_resumes_.erase(id);
  if (s.mode == SurfaceMode::kRetainPending) {
    s.has_preview = true;
    s.mode = SurfaceMode::kFrozen;
    // The page the capture shows stands for this card only if it was laid out
    // at the card's Map size; Focus and Multitask sizes are another shape.
    if (map_ && captured.width > 0 && captured.height > 0) {
      const auto extent = map_extents_.find(id);
      const bool card_shaped = extent != map_extents_.end() &&
          std::abs(captured.width - extent->second.width) <= 1 &&
          std::abs(captured.height - extent->second.height) <= 1;
      s.sampled = card_shaped ? card_sizes_[id] : Bounds{};
    }
    // A capture at another size (or none known) renders once at the card's.
    RequestSampleRender(id);
    StartSampleRenders();
  } else
    s.mode = SurfaceMode::kLive;
  return true;
}
bool SurfacePolicy::Expire(Id id, Id generation, Id document) {
  const auto found = surfaces_.find(id);
  if (found == surfaces_.end() || found->second.generation != generation ||
      found->second.document != document)
    return false;
  auto& surface = found->second;
  if (surface.mode != SurfaceMode::kRetainPending &&
      surface.mode != SurfaceMode::kResumePending)
    return false;
  if (surface.sample_render) {
    // A sample render has no late live frame to accept: it simply failed.
    expired_resumes_.erase(id);
    surface.sample_render = false;
    surface.sample_failed = true;
    surface.mode = SurfaceMode::kUnavailable;
    StartSampleRenders();
    return true;
  }
  const bool capture = surface.mode == SurfaceMode::kRetainPending;
  if (surface.mode == SurfaceMode::kResumePending)
    expired_resumes_[id] = {generation, document};
  else
    expired_resumes_.erase(id);
  surface.mode = SurfaceMode::kUnavailable;
  if (capture) {
    RequestSampleRender(id);
    StartSampleRenders();
  }
  return true;
}
bool SurfacePolicy::FollowsCardSize(Id window) const {
  const auto found = surfaces_.find(window);
  return map_ && window && window == interaction_ && found != surfaces_.end() &&
         !found->second.sample_render;
}
bool SurfacePolicy::CanReceivePresentation(const Layout& layout, Id id,
                                           Id generation, Id document) const {
  const auto found = surfaces_.find(id);
  if (found == surfaces_.end() || found->second.generation != generation ||
      found->second.document != document || !Plan(layout).live.contains(id))
    return false;
  if (found->second.mode == SurfaceMode::kResumePending) return true;
  const auto expired = expired_resumes_.find(id);
  return found->second.mode == SurfaceMode::kUnavailable &&
         expired != expired_resumes_.end() &&
         expired->second.generation == generation && expired->second.document == document;
}
bool SurfacePolicy::Presented(const Layout& layout, Id id, Id generation,
                              Id document, const SurfacePresentationTiming& timing) {
  if (!timing.IsOnTime() || !CanReceivePresentation(layout, id, generation, document))
    return false;
  auto& surface = surfaces_.at(id);
  expired_resumes_.erase(id);
  if (surface.sample_render) {
    surface.mode = SurfaceMode::kRetainPending;
    surface.generation = next_generation_++;
    return true;
  }
  surface.mode = SurfaceMode::kLive;
  surface.sample_failed = false;
  return true;
}
bool SurfacePolicy::RetainForMotion(Id id) {
  const auto found = surfaces_.find(id);
  if (found == surfaces_.end()) return false;
  auto& surface = found->second;
  if (surface.mode != SurfaceMode::kLive && surface.mode != SurfaceMode::kHidden)
    return false;
  surface.mode = SurfaceMode::kRetainPending;
  surface.generation = next_generation_++;
  expired_resumes_.erase(id);
  return true;
}
void SurfacePolicy::DocumentChanged(Id id) {
  expired_resumes_.erase(id);
  auto it = surfaces_.find(id);
  if (it == surfaces_.end()) return;
  auto& s = it->second;
  ++s.document;
  s.generation = next_generation_++;
  s.has_preview = false;
  s.sample_failed = false;
  // A live page keeps presenting while its next document loads; only a
  // retained sample belongs to the previous document. A pending resume
  // continues under the new generation. Map renders the new document once.
  if (s.mode == SurfaceMode::kFrozen || s.mode == SurfaceMode::kRetainPending ||
      s.mode == SurfaceMode::kUnavailable) {
    s.mode = SurfaceMode::kUnavailable;
    s.sample_render = false;
    RequestSampleRender(id);
    StartSampleRenders();
  }
}
void SurfacePolicy::PreviewEvicted(Id id) {
  expired_resumes_.erase(id);
  auto it = surfaces_.find(id);
  if (it == surfaces_.end()) return;
  auto& s = it->second;
  s.has_preview = false;
  // The budget chose to drop this sample. Rendering it again would only evict
  // another one, so Map explains the missing sample instead.
  if (s.mode == SurfaceMode::kFrozen) {
    s.mode = SurfaceMode::kUnavailable;
    s.sample_failed = true;
  }
  s.generation = next_generation_++;
}
void SurfacePolicy::Reset(const Layout& layout) {
  expired_resumes_.clear();
  for (auto& [id, s] : surfaces_) {
    (void)id;
    ++s.document;
    s.generation = next_generation_++;
    s.has_preview = false;
    s.sampled = {};
    s.sample_render = s.sample_failed = false;
    s.mode = SurfaceMode::kHidden;
  }
  render_sizes_.clear();
  live_in_map_.clear();
  Reconcile(layout);
}
}  // namespace holodesk::canvas
