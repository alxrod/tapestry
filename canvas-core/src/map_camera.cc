#include "canvas_core/map_camera.h"

#include <algorithm>
#include <cmath>

namespace holodesk::canvas {
MapPanVelocity::MapPanVelocity() = default;
MapPanVelocity::~MapPanVelocity() = default;
MapPanVelocity::MapPanVelocity(const MapPanVelocity&) = default;
MapPanVelocity& MapPanVelocity::operator=(const MapPanVelocity&) = default;
MapPanVelocity::MapPanVelocity(MapPanVelocity&&) noexcept = default;
MapPanVelocity& MapPanVelocity::operator=(MapPanVelocity&&) noexcept = default;
void MapPanVelocity::Sample(Point point, double now) {
  if (!std::isfinite(point.x) || !std::isfinite(now) ||
      (!entries_.empty() && now < entries_.back().time_ms)) return;
  std::erase_if(entries_, [&](const Entry& entry) {
    return entry.time_ms < now - kMapPanVelocityWindowMs;
  });
  entries_.push_back({now, point.x});
}
double MapPanVelocity::ReleaseX(double now) const {
  if (!std::isfinite(now) || entries_.empty() || now < entries_.back().time_ms)
    return 0;
  // Net travel over the window, measured up to the release itself: a pointer
  // that slows or rests before release throws proportionally less.
  const auto oldest = std::find_if(entries_.begin(), entries_.end(),
      [&](const Entry& entry) { return entry.time_ms >= now - kMapPanVelocityWindowMs; });
  if (oldest == entries_.end() || now - oldest->time_ms < kMapPanMinimumSpanMs)
    return 0;
  return (entries_.back().x - oldest->x) / (now - oldest->time_ms) * 1000;
}
std::optional<CameraGlide> PlanMapCameraGlide(double camera_x, double pointer,
                                              Bounds viewport, double now) {
  const double scale = MapScale(viewport);
  if (!std::isfinite(camera_x) || !std::isfinite(pointer) || !std::isfinite(now) ||
      !std::isfinite(scale) || scale <= 0 || std::abs(pointer) < kMapGlideMinimumSpeed)
    return {};
  const double velocity =
      -std::clamp(pointer, -kMapGlideMaximumSpeed, kMapGlideMaximumSpeed) / scale;
  CameraGlide glide{now, kMapCameraReturnMs, {camera_x, camera_x, velocity}};
  // With the endpoint a third of the way along the release tangent, the
  // Hermite curve decelerates as v(1-t)^2: monotonic, at rest on landing.
  glide.x.to += velocity * glide.duration_ms / 1000 / 3;
  return glide;
}
std::optional<CameraGlide> PlanMapScrollInertia(double camera_x, double scroll,
                                                Bounds viewport, double now,
                                                double decay_ms) {
  const double scale = MapScale(viewport);
  if (!std::isfinite(camera_x) || !std::isfinite(scroll) || !std::isfinite(now) ||
      !std::isfinite(scale) || scale <= 0 || std::abs(scroll) < kMapGlideMinimumSpeed ||
      !std::isfinite(decay_ms) || decay_ms <= 0)
    return {};
  const double screen =
      std::clamp(scroll, -kMapGlideMaximumSpeed, kMapGlideMaximumSpeed);
  const double tau = decay_ms;
  // Screen speed falls as e^(-t/tau): it reaches the stop speed at tau ln(v/s).
  const double duration =
      tau * std::log(std::abs(screen) / kMapScrollInertiaStopSpeed);
  const double velocity = -screen / scale;
  CameraGlide glide{now, duration, {camera_x, camera_x, velocity}};
  glide.decay_ms = tau;
  glide.x.to += velocity * tau / 1000 * (1 - std::exp(-duration / tau));
  return glide;
}
ScalarSample SampleCameraGlide(const CameraGlide& glide, double now) {
  if (glide.scroll_inertia()) {
    const double elapsed = std::max(0.0, now - glide.start_ms);
    if (!(elapsed < glide.duration_ms)) return {glide.x.to, 0};
    const double remaining = std::exp(-elapsed / glide.decay_ms);
    return {glide.x.from +
                glide.x.velocity * glide.decay_ms / 1000 * (1 - remaining),
            glide.x.velocity * remaining};
  }
  return SampleScalar(glide.x, std::max(0.0, now - glide.start_ms),
                      glide.duration_ms, glide.curve);
}
MapCameraPose SampleMapCameraPose(Point position, const CameraMotion* returning,
                                 double wheel_time, double now, const CameraGlide* glide) {
  MapCameraPose pose{position, {}, false, now};
  if (returning) {
    const auto y = SampleCameraMotion(*returning, now);
    pose.position.y = y.value;
    pose.velocity.y = y.velocity;
    pose.active = y.value != returning->y.to || y.velocity != 0;
    pose.deadline_ms = returning->start_ms + returning->duration_ms;
  } else if (wheel_time >= 0) {
    pose.active = true;
    pose.deadline_ms = wheel_time + kMapCameraQuietMs + kMapCameraReturnMs;
  }
  if (glide) {
    const auto x = SampleCameraGlide(*glide, now);
    pose.position.x = x.value;
    pose.velocity.x = x.velocity;
    pose.active |= x.value != glide->x.to || x.velocity != 0;
    pose.deadline_ms = std::max(pose.deadline_ms, glide->start_ms + glide->duration_ms);
  }
  return pose;
}
MotionFrame ComposeMapCamera(MotionFrame frame, Bounds viewport, MapCameraPose pose) {
  if (!frame.camera) return frame;
  const auto previous = *frame.camera;
  const double scale = MapScale(viewport);
  for (auto& sample : frame.samples) {
    sample.bounds.x += (previous.position.x - pose.position.x) * scale;
    sample.bounds.y += (previous.position.y - pose.position.y) * scale;
    sample.velocity.x += (previous.velocity.x - pose.velocity.x) * scale;
    sample.velocity.y += (previous.velocity.y - pose.velocity.y) * scale;
  }
  // Window progress and waiting stay independent of camera continuation.
  frame.animating = frame.waiting || frame.progress < 1 || pose.active;
  frame.camera = pose;
  return frame;
}
bool ValidMapCameraPose(const MapCameraPose& pose) {
  return std::isfinite(pose.position.x) && std::isfinite(pose.position.y) &&
      std::isfinite(pose.velocity.x) && std::isfinite(pose.velocity.y) &&
      std::isfinite(pose.deadline_ms) && pose.deadline_ms >= 0 &&
      ClampMapCameraY(pose.position.y) == pose.position.y;
}
std::optional<Bounds> RestoreMapWorldBounds(Bounds authored, Bounds presented,
    Bounds viewport, Point camera, double pixels, double screen_inset) {
  const auto finite=[](Bounds b) {
    return std::isfinite(b.x) && std::isfinite(b.y) && std::isfinite(b.width) &&
        std::isfinite(b.height) && std::isfinite(b.right()) && std::isfinite(b.bottom());
  };
  if (!finite(authored) || !finite(presented) || !finite(viewport) ||
      authored.width<=0 || authored.height<=0 || presented.width<=0 ||
      presented.height<=0 || viewport.width<=0 || viewport.height<=0 ||
      !std::isfinite(camera.x) || !std::isfinite(camera.y) ||
      !std::isfinite(pixels) || pixels<0 ||
      !std::isfinite(screen_inset) || screen_inset<0) return {};
  const auto expected=ProjectMapCard(authored,viewport,camera.x,camera.y,
                                      screen_inset);
  if (!finite(expected)) return {};
  const auto expanded=UnprojectMapCard(presented,viewport,camera.x,camera.y,
                                        screen_inset);
  auto start=Point{expanded.x,expanded.y};
  auto end=Point{expanded.right(),expanded.bottom()};
  const auto same=[&](double a,double b) {
    return pixels==0 ? a==b : std::isfinite(a*pixels) && std::isfinite(b*pixels) &&
        std::round(a*pixels)==std::round(b*pixels);
  };
  if (same(expected.x,presented.x)) start.x=authored.x;
  if (same(expected.y,presented.y)) start.y=authored.y;
  if (same(expected.right(),presented.right())) end.x=authored.right();
  if (same(expected.bottom(),presented.bottom())) end.y=authored.bottom();
  const Bounds restored{start.x,start.y,end.x-start.x,end.y-start.y};
  if (!finite(restored) || restored.width<=0 || restored.height<=0) return {};
  return restored;
}
}  // namespace holodesk::canvas
