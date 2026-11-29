#include "canvas_core/motion_plan.h"

namespace holodesk::canvas {
double ResistMapCameraY(double raw) {
  return kMapVerticalMargin * raw / (kMapVerticalMargin + std::abs(raw));
}
double UnresistedMapCameraY(double offset) {
  offset = ClampMapCameraY(offset);
  return kMapVerticalMargin * offset /
         std::max(.001, kMapVerticalMargin - std::abs(offset));
}
double SampleMapCameraReturn(double from, double elapsed_ms) {
  // Critically damped return: starts at rest, never overshoots, and settles
  // below a display pixel before the finite end of the animation.
  return SampleCameraMotion({0,0,700,.01,{from,0,0},MotionCurve::kSpring},elapsed_ms).value;
}
}  // namespace holodesk::canvas
