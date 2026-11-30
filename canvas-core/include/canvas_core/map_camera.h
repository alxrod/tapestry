#ifndef HOLODESK_CORE_LAYOUT_MAP_CAMERA_H_
#define HOLODESK_CORE_LAYOUT_MAP_CAMERA_H_
#include "canvas_core/motion_plan.h"

namespace holodesk::canvas {
inline constexpr double kMapCameraQuietMs = 120;
inline constexpr double kMapCameraReturnMs = 700;
// Notifications use the design system's slow ease to frame a Map window.
inline constexpr double kMapFrameWindowMs = 360;
// A background pan's release velocity comes from its last 60 ms of pointer
// samples. Samples spanning under 8 ms are a queued burst, not a measurement.
inline constexpr double kMapPanVelocityWindowMs = 60;
inline constexpr double kMapPanMinimumSpanMs = 8;
// Release speeds in DIPs per second. Slower releases stop where they are.
inline constexpr double kMapGlideMinimumSpeed = 100;
inline constexpr double kMapGlideMaximumSpeed = 5000;
// One wheel notch pans Map this many screen DIPs; precise trackpad deltas
// arrive as fractions of a notch and pan in proportion.
inline constexpr double kMapWheelNotchDips = 60;
// Precise trackpad scrolling continues after the fingers lift on a platform
// that sends no momentum of its own (Linux). The continuation starts at the
// precise deltas' velocity over their last kMapPanVelocityWindowMs, as a
// background drag's glide does, within the same speed limits. It decays
// exponentially, approximating macOS trackpad momentum, which the Mac path
// receives as wheel deltas: this time constant is Apple's normal scroll
// deceleration rate (UIScrollView), a factor of 0.998 per millisecond
// (1 / -ln 0.998 ms). It stops once the screen speed falls below
// kMapScrollInertiaStopSpeed DIPs per second, under a fifth of a DIP per frame.
inline constexpr double kMapScrollInertiaDecayMs = 499.5;
inline constexpr double kMapScrollInertiaStopSpeed = 10;
class MapPanVelocity {
 public:
  MapPanVelocity();
  ~MapPanVelocity();
  MapPanVelocity(const MapPanVelocity&);
  MapPanVelocity& operator=(const MapPanVelocity&);
  MapPanVelocity(MapPanVelocity&&) noexcept;
  MapPanVelocity& operator=(MapPanVelocity&&) noexcept;
  void Sample(Point, double now_ms);
  // Horizontal pointer velocity in DIPs per second, measured to the release.
  // A pointer that rested through the window, or a burst, measures zero.
  double ReleaseX(double now_ms) const;

 private:
  struct Entry { double time_ms = 0, x = 0; };
  std::vector<Entry> entries_;
};
// Horizontal camera motion in world coordinates. A background pan glides on
// Hermite, while framing a window uses the design system's ease. A trackpad
// scroll's continuation instead decays exponentially with time constant
// `decay_ms` (positive only for it), from `x.velocity` at the start to rest
// exactly at `x.to` after `duration_ms`.
struct CameraGlide {
  double start_ms = 0, duration_ms = kMapCameraReturnMs;
  ScalarMotion x;
  MotionCurve curve = MotionCurve::kHermite;
  double decay_ms = 0;
  bool scroll_inertia() const { return decay_ms > 0; }
};
// Pointer velocity is in screen DIPs per second; the camera moves opposite.
std::optional<CameraGlide> PlanMapCameraGlide(double camera_x,
    double pointer_velocity_x, Bounds viewport, double now_ms);
// A precise scroll's continuation after lift-off. The velocity is the scroll's
// pointer-equivalent screen DIPs per second (a drag that pans as far); slower
// scrolls than kMapGlideMinimumSpeed stop where they are.
// `decay_ms` is the exponential time constant (Policy::map_scroll_inertia_decay_ms).
std::optional<CameraGlide> PlanMapScrollInertia(double camera_x,
    double scroll_velocity_x, Bounds viewport, double now_ms,
    double decay_ms = kMapScrollInertiaDecayMs);
ScalarSample SampleCameraGlide(const CameraGlide&, double now_ms);
MapCameraPose SampleMapCameraPose(Point position, const CameraMotion* returning,
                                 double wheel_time_ms, double now_ms,
                                 const CameraGlide* glide = nullptr);
// Compose once against the camera already carried by the frame. Recomposition
// is idempotent, including velocities; no window curve or authored size changes.
MotionFrame ComposeMapCamera(MotionFrame, Bounds viewport, MapCameraPose);
bool ValidMapCameraPose(const MapCameraPose&);
// Preserve authored edges that already occupy the observed renderer pixels.
// Only visibly displaced edges need conversion from the physical frame. This
// prevents a camera-only grab from rounding the entire world's page geometry.
std::optional<Bounds> RestoreMapWorldBounds(Bounds authored, Bounds presented,
    Bounds viewport, Point camera, double pixels_per_dip,
    double screen_inset = 0);
}  // namespace holodesk::canvas
#endif
