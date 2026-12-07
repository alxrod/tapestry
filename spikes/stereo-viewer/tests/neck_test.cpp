// SPDX-License-Identifier: MIT
// The neck model (neck.hpp): IMU quaternion -> the eyes' translation, with the axis mapping the
// 2026-12-06 capture found (turn left = -y gyro, look up = +x gyro, right shoulder = +z predicted).
#include "imu.h"
#include "neck.hpp"

#include <cmath>
#include <cstdio>

namespace {

int failures = 0;
#define CHECK(cond)                                                                  \
  do {                                                                               \
    if (!(cond)) {                                                                   \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
      ++failures;                                                                    \
    }                                                                                \
  } while (0)

using namespace neck;

constexpr float kDeg = 3.14159265f / 180.0f;
const int kAxes[3] = {1, -2, -3};  // the default --imu-axes x,-y,-z

bool near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) < eps; }
float norm(const float t[3]) { return std::sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]); }

void TestNoTurnNoShift() {
  const Model m;
  float t[3];
  offsetFromImu(Quat{}, Quat{}, kAxes, m, t);
  CHECK(near(t[0], 0) && near(t[1], 0) && near(t[2], 0));
  // Any orientation against itself (the neck origin just set there) is no shift either.
  const Quat q = mul(axisAngle(0, 1, 0, 0.7f), axisAngle(1, 0.2f, 0.1f, 0.4f));
  offsetFromImu(q, q, kAxes, m, t);
  CHECK(near(norm(t), 0));
}

void TestYawLeft() {
  const Model m;  // forward 0.10, up 0.08
  // 30 degrees to the left: the gyro turns about -y (the capture), i.e. about camera +y.
  const Quat q = axisAngle(0, -1, 0, 30 * kDeg);
  float t[3];
  offsetFromImu(Quat{}, q, kAxes, m, t);
  // The eyes swing left by forward * sin(30) and back by forward * (1 - cos(30)); no height change.
  CHECK(near(t[0], -m.forward * std::sin(30 * kDeg)));
  CHECK(near(t[1], 0));
  CHECK(near(t[2], m.forward * (1 - std::cos(30 * kDeg))));
  // Right is the mirror image.
  offsetFromImu(Quat{}, axisAngle(0, 1, 0, 30 * kDeg), kAxes, m, t);
  CHECK(near(t[0], m.forward * std::sin(30 * kDeg)) && near(t[1], 0));
}

void TestPitchUp() {
  const Model m;
  // Looking up 20 degrees: the gyro turns about +x (the capture), camera +x. Eyes at
  // (0, up, -forward) from the pivot swing up and back.
  float t[3];
  offsetFromImu(Quat{}, axisAngle(1, 0, 0, 20 * kDeg), kAxes, m, t);
  const float c = std::cos(20 * kDeg), s = std::sin(20 * kDeg);
  CHECK(near(t[0], 0));
  CHECK(near(t[1], c * m.up + s * m.forward - m.up));
  CHECK(near(t[2], s * m.up - c * m.forward + m.forward));
  CHECK(t[1] > 0 && t[2] > 0);
}

void TestRollRight() {
  const Model m;
  // Toward the right shoulder: +z on the gyro (predicted), camera -z. The eyes, above the pivot,
  // go right and a little down.
  float t[3];
  offsetFromImu(Quat{}, axisAngle(0, 0, 1, 15 * kDeg), kAxes, m, t);
  CHECK(near(t[0], m.up * std::sin(15 * kDeg)));
  CHECK(near(t[1], m.up * (std::cos(15 * kDeg) - 1)));
  CHECK(near(t[2], 0));
}

void TestRelativeToOrigin() {
  const Model m;
  // Recentered while turned 40 degrees left, then turned 30 degrees back right: relative to the
  // origin that's 30 degrees right, whatever the absolute pose.
  const Quat origin = axisAngle(0, -1, 0, 40 * kDeg);
  const Quat now = axisAngle(0, -1, 0, 10 * kDeg);
  float t[3], expect[3];
  offsetFromImu(origin, now, kAxes, m, t);
  offsetFromImu(Quat{}, axisAngle(0, 1, 0, 30 * kDeg), kAxes, m, expect);
  for (int i = 0; i < 3; ++i) CHECK(near(t[i], expect[i]));
}

void TestClamp() {
  Model m;
  m.forward = 0.3f;
  m.up = 0.3f;
  m.max_offset = 0.3f;
  float t[3];
  offsetFromImu(Quat{}, axisAngle(0, 1, 0, 170 * kDeg), kAxes, m, t);
  CHECK(near(norm(t), 0.3f));
}

void TestMappingMatchesTheFilter() {
  // camera rotation = A R A^T: a pure -y gyro turn is camera +y, and the matrix is the filter's.
  const Quat q = axisAngle(0, -1, 0, 0.5f);
  float r[9];
  cameraRotation(q, kAxes, r);
  CHECK(near(r[0], std::cos(0.5f)) && near(r[2], std::sin(0.5f)) && near(r[4], 1));
  float mine[9], theirs[9];
  const Quat odd = axisAngle(0.3f, -0.8f, 0.5f, 1.1f);
  toMatrix(odd, mine);
  imu_quat_to_matrix(imu_quat{odd.w, odd.x, odd.y, odd.z}, theirs);
  for (int i = 0; i < 9; ++i) CHECK(near(mine[i], theirs[i]));
}

void TestFilterEndToEnd() {
  // The real filter, fed a left turn the way the glasses report one (gyro -y at 1 kHz), the head
  // upright (the accelerometer's reaction to gravity along -y, up): the eyes go left.
  imu_filter f;
  imu_filter_init(&f, 0.2);
  const float rest[6] = {0, 0, 0, 0, -9.81f, 0};
  for (int i = 0; i < 200; ++i) imu_filter_update(&f, rest, 0.001f);
  CHECK(f.calibrated);
  const Quat origin{f.q.w, f.q.x, f.q.y, f.q.z};
  const float rate = 30 * kDeg / 0.5f;  // 30 degrees in half a second
  // Turning about the head's own up axis (-y), as the capture's left turns did.
  const float turn[6] = {0, -rate, 0, 0, -9.81f, 0};
  for (int i = 0; i < 500; ++i) imu_filter_update(&f, turn, 0.001f);
  const Model m;
  float t[3];
  offsetFromImu(origin, Quat{f.q.w, f.q.x, f.q.y, f.q.z}, kAxes, m, t);
  CHECK(t[0] < -0.04f && t[0] > -0.06f);  // about -forward * sin(30) = -0.05
  CHECK(std::fabs(t[1]) < 0.01f);
}

void TestDebugPose() {
  // --neck-debug yaw=30 goes through the same mapping and lands where a real 30 degree left turn does.
  const Model m;
  float t[3], expect[3];
  offsetFromImu(Quat{}, imuFromHeadAngles(30, 0, 0, kAxes), kAxes, m, t);
  offsetFromImu(Quat{}, axisAngle(0, -1, 0, 30 * kDeg), kAxes, m, expect);
  for (int i = 0; i < 3; ++i) CHECK(near(t[i], expect[i]));
  offsetFromImu(Quat{}, imuFromHeadAngles(0, 20, 0, kAxes), kAxes, m, t);
  CHECK(t[1] > 0 && near(t[0], 0));
  // With a reflected mapping too (det -1): the head pose still comes out the same in camera axes.
  const int odd[3] = {-1, -2, -3};
  offsetFromImu(Quat{}, imuFromHeadAngles(30, 10, 5, odd), odd, m, t);
  offsetFromImu(Quat{}, imuFromHeadAngles(30, 10, 5, kAxes), kAxes, m, expect);
  for (int i = 0; i < 3; ++i) CHECK(near(t[i], expect[i]));
}

void TestSmoothing() {
  float s[3] = {0, 0, 0};
  const float target[3] = {0.1f, 0, 0};
  smooth(s, target, 0.016f, 0);  // no smoothing: straight there
  CHECK(near(s[0], 0.1f));
  float g[3] = {0, 0, 0};
  smooth(g, target, 0.015f, 0.015f);  // one time constant: 63% of the way
  CHECK(near(g[0], 0.1f * (1 - std::exp(-1.0f)), 1e-5f));
}

void TestParseAxes() {
  int a[3];
  CHECK(parseAxes("x,-y,-z", a) && a[0] == 1 && a[1] == -2 && a[2] == -3);
  CHECK(parseAxes("+z,x,y", a) && a[0] == 3 && a[1] == 1 && a[2] == 2);
  CHECK(!parseAxes("x,x,z", a));  // not a rotation
  CHECK(!parseAxes("x,y", a));
  CHECK(!parseAxes("x,y,w", a));
}

}  // namespace

int main() {
  TestNoTurnNoShift();
  TestYawLeft();
  TestPitchUp();
  TestRollRight();
  TestRelativeToOrigin();
  TestClamp();
  TestMappingMatchesTheFilter();
  TestFilterEndToEnd();
  TestDebugPose();
  TestSmoothing();
  TestParseAxes();
  if (failures) {
    std::fprintf(stderr, "neck_test: %d failure(s)\n", failures);
    return 1;
  }
  std::puts("neck_test: ok");
  return 0;
}
