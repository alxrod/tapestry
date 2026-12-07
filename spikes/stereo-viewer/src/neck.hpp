// SPDX-License-Identifier: MIT
// The head's turn in the camera's axes, and the neck model built on it.
//
// Camera frame (the viewer's, OpenGL's): x right, y up, z back (the eyes look down -z). At the
// neck origin (the IMU's calibration, or the last R) the camera frame is the head's frame and the
// world's: the glasses anchor the virtual screen there.
//
// The motion sensor's frame (from the 2026-12-06 capture, see README.md): turning left is -y on the
// gyro, turning right +y, looking up +x, tilting toward the right shoulder +z (predicted). With
// --imu-axes x,-y,-z (the default) camera x = imu x, camera y = -imu y, camera z = -imu z, so a
// turn left is a positive turn about camera +y, looking up a positive turn about camera +x.
//
// Neck model: the head turns about a pivot at the base of the neck; the point between the eyes
// sits `up` above and `forward` ahead of it. In the camera frame that offset is
// e = (0, up, -forward). After the head turns by R (relative to the neck origin) the eyes are at
// R e from the pivot, so they moved by t = R e - e. The viewer moves both eye cameras by t and does
// NOT turn them: the glasses already keep the image still in the room (3DoF), so only the
// translation they can't know about is left for the host. That's the motion parallax that makes
// a near model look near.
//
// Pure, so tests/neck_test.cpp drives it.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace neck {

struct Quat {
  float w = 1, x = 0, y = 0, z = 0;  // body to world, w + xi + yj + zk
};

inline Quat conj(const Quat& q) { return {q.w, -q.x, -q.y, -q.z}; }

inline Quat mul(const Quat& a, const Quat& b) {
  return {a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z, a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
          a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x, a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w};
}

inline Quat axisAngle(float ax, float ay, float az, float radians) {
  const float n = std::sqrt(ax * ax + ay * ay + az * az);
  const float s = std::sin(radians * 0.5f) / (n > 0 ? n : 1);
  return {std::cos(radians * 0.5f), ax * s, ay * s, az * s};
}

// Row-major 3x3, the same as imu_quat_to_matrix.
inline void toMatrix(const Quat& q, float m[9]) {
  const float w = q.w, x = q.x, y = q.y, z = q.z;
  m[0] = 1 - 2 * (y * y + z * z);
  m[1] = 2 * (x * y - w * z);
  m[2] = 2 * (x * z + w * y);
  m[3] = 2 * (x * y + w * z);
  m[4] = 1 - 2 * (x * x + z * z);
  m[5] = 2 * (y * z - w * x);
  m[6] = 2 * (x * z - w * y);
  m[7] = 2 * (y * z + w * x);
  m[8] = 1 - 2 * (x * x + y * y);
}

// "x,-y,-z" -> {1, -2, -3}: camera x, y, z from the IMU's axes (1-based, signed). The three axes
// must be distinct, so the mapping is a rotation or a reflection, never a collapse.
inline bool parseAxes(const char* text, int out[3]) {
  int n = 0;
  const char* p = text;
  while (*p && n < 3) {
    int sign = 1;
    if (*p == '-') {
      sign = -1;
      ++p;
    } else if (*p == '+') {
      ++p;
    }
    const int axis = *p == 'x' ? 1 : *p == 'y' ? 2 : *p == 'z' ? 3 : 0;
    if (!axis) return false;
    out[n++] = sign * axis;
    ++p;
    if (*p == ',') ++p;
  }
  if (n != 3 || *p) return false;
  const int a = std::abs(out[0]), b = std::abs(out[1]), c = std::abs(out[2]);
  return a != b && b != c && a != c;
}

// The head's turn in the camera's axes: R_cam = A R_imu A^T, A taking IMU axes to camera ones.
inline void cameraRotation(const Quat& q_imu, const int axes[3], float out[9]) {
  float r[9];
  toMatrix(q_imu, r);
  float a[9] = {0};
  for (int i = 0; i < 3; ++i) a[i * 3 + (std::abs(axes[i]) - 1)] = axes[i] > 0 ? 1.0f : -1.0f;
  float ar[9] = {0};
  for (int i = 0; i < 9; ++i) out[i] = 0;
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j)
      for (int k = 0; k < 3; ++k) ar[i * 3 + j] += a[i * 3 + k] * r[k * 3 + j];
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j)
      for (int k = 0; k < 3; ++k) out[i * 3 + j] += ar[i * 3 + k] * a[j * 3 + k];
}

// The turn since the neck origin: R_origin^T R_now, in the origin's body frame.
inline Quat relative(const Quat& origin, const Quat& now) { return mul(conj(origin), now); }

struct Model {
  float forward = 0.10f;     // metres from the pivot to the eyes, forward
  float up = 0.08f;          // and up
  float max_offset = 0.30f;  // |t| is clamped to this (2 * |e| is ~0.26 m anyway)
};

// t = R e - e, R in camera axes, clamped to `max_offset`.
inline void offset(const float r_cam[9], const Model& m, float t[3]) {
  const float e[3] = {0, m.up, -m.forward};
  for (int i = 0; i < 3; ++i) t[i] = r_cam[i * 3 + 0] * e[0] + r_cam[i * 3 + 1] * e[1] + r_cam[i * 3 + 2] * e[2] - e[i];
  const float n = std::sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
  if (n > m.max_offset && n > 0) {
    for (int i = 0; i < 3; ++i) t[i] *= m.max_offset / n;
  }
}

// From the IMU's quaternions straight to the eyes' translation in camera axes.
inline void offsetFromImu(const Quat& origin, const Quat& now, const int axes[3], const Model& m, float t[3]) {
  float r[9];
  cameraRotation(relative(origin, now), axes, r);
  offset(r, m, t);
}

// A head pose in plain words, for --neck-debug: yaw > 0 turns left, pitch > 0 looks up, roll > 0
// tips toward the right shoulder (degrees). Returned in the IMU's frame for `axes`, so the debug
// path goes through the same mapping as the real one.
inline Quat imuFromHeadAngles(float yaw_deg, float pitch_deg, float roll_deg, const int axes[3]) {
  const float k = 3.14159265f / 180.0f;
  // In camera axes: yaw about +y, pitch about +x, roll about -z (right shoulder down).
  const Quat cam = mul(mul(axisAngle(0, 1, 0, yaw_deg * k), axisAngle(1, 0, 0, pitch_deg * k)),
                       axisAngle(0, 0, -1, roll_deg * k));
  // A R(u) A^T = R(det(A) A u): the IMU-frame axis is det(A) A^T applied to the camera-frame one.
  float a[9] = {0};
  for (int i = 0; i < 3; ++i) a[i * 3 + (std::abs(axes[i]) - 1)] = axes[i] > 0 ? 1.0f : -1.0f;
  const float det = a[0] * (a[4] * a[8] - a[5] * a[7]) - a[1] * (a[3] * a[8] - a[5] * a[6]) +
                    a[2] * (a[3] * a[7] - a[4] * a[6]);
  const float c[3] = {cam.x, cam.y, cam.z};
  float v[3] = {0, 0, 0};
  for (int j = 0; j < 3; ++j)
    for (int i = 0; i < 3; ++i) v[j] += det * a[i * 3 + j] * c[i];
  return {cam.w, v[0], v[1], v[2]};
}

// One-pole low-pass toward `target`, time constant `tau` seconds (0: none, no added latency).
inline void smooth(float state[3], const float target[3], float dt, float tau) {
  const float a = tau > 0 ? 1.0f - std::exp(-std::max(dt, 0.0f) / tau) : 1.0f;
  for (int i = 0; i < 3; ++i) state[i] += a * (target[i] - state[i]);
}

}  // namespace neck
