// SPDX-License-Identifier: MIT
// The per-eye cameras: off-axis (asymmetric) frusta through one shared virtual screen.
//
// Both eyes look through the same rectangle, the glasses' virtual screen: `screen_distance` ahead
// of the head, as wide and tall as the glasses' field of view makes it there. Each eye sits
// `ipd/2` to its side and its frustum is skewed so that its edges still pass through that
// rectangle's edges. A point on the virtual screen then lands on the same pixel in both eyes
// (zero parallax), nearer points cross (they come out of the screen), farther ones don't.
// This is the parallel-axis, off-axis setup of stereo displays; toed-in cameras would add
// vertical parallax at the edges.
//
// Matrices are column-major, as OpenGL takes them. Pure, so tests/stereo_test.cpp drives it.
#pragma once

#include <cmath>

namespace stereo {

struct Mat4 {
  float m[16];  // column-major: m[col * 4 + row]
  float& at(int row, int col) { return m[col * 4 + row]; }
  float at(int row, int col) const { return m[col * 4 + row]; }
};

inline Mat4 identity() {
  Mat4 r{};
  for (int i = 0; i < 4; ++i) r.at(i, i) = 1;
  return r;
}

inline Mat4 operator*(const Mat4& a, const Mat4& b) {
  Mat4 r{};
  for (int i = 0; i < 4; ++i) {
    for (int j = 0; j < 4; ++j) {
      float s = 0;
      for (int k = 0; k < 4; ++k) s += a.at(i, k) * b.at(k, j);
      r.at(i, j) = s;
    }
  }
  return r;
}

inline Mat4 translate(float x, float y, float z) {
  Mat4 r = identity();
  r.at(0, 3) = x;
  r.at(1, 3) = y;
  r.at(2, 3) = z;
  return r;
}

inline Mat4 scale(float s) {
  Mat4 r = identity();
  r.at(0, 0) = r.at(1, 1) = r.at(2, 2) = s;
  return r;
}

inline Mat4 rotateX(float a) {
  Mat4 r = identity();
  r.at(1, 1) = std::cos(a);
  r.at(1, 2) = -std::sin(a);
  r.at(2, 1) = std::sin(a);
  r.at(2, 2) = std::cos(a);
  return r;
}

inline Mat4 rotateY(float a) {
  Mat4 r = identity();
  r.at(0, 0) = std::cos(a);
  r.at(0, 2) = std::sin(a);
  r.at(2, 0) = -std::sin(a);
  r.at(2, 2) = std::cos(a);
  return r;
}

// A 3x3 rotation given row-major.
inline Mat4 fromRotation(const float r[9]) {
  Mat4 out = identity();
  for (int i = 0; i < 3; ++i) {
    for (int j = 0; j < 3; ++j) out.at(i, j) = r[i * 3 + j];
  }
  return out;
}

inline Mat4 transposed(const Mat4& a) {
  Mat4 r{};
  for (int i = 0; i < 4; ++i) {
    for (int j = 0; j < 4; ++j) r.at(i, j) = a.at(j, i);
  }
  return r;
}

inline Mat4 frustum(float l, float r, float b, float t, float n, float f) {
  Mat4 m{};
  m.at(0, 0) = 2 * n / (r - l);
  m.at(0, 2) = (r + l) / (r - l);
  m.at(1, 1) = 2 * n / (t - b);
  m.at(1, 2) = (t + b) / (t - b);
  m.at(2, 2) = -(f + n) / (f - n);
  m.at(2, 3) = -2 * f * n / (f - n);
  m.at(3, 2) = -1;
  return m;
}

struct StereoSetup {
  float ipd = 0.063f;              // metres between the pupils
  float diagonal_fov_deg = 50.0f;  // the glasses' per-eye diagonal field of view
  float screen_distance = 4.0f;    // metres to the virtual screen: where both eyes' pixels meet
  float near_plane = 0.05f;
  float far_plane = 100.0f;
};

enum class Eye { kLeft = -1, kCenter = 0, kRight = 1 };

struct EyeCamera {
  Mat4 projection;
  Mat4 view;       // world to eye
  float position[3];  // the eye in the world
};

// `aspect` is the eye's viewport width over its height; `head` turns the head's frame into the
// world's (rotation only: the head stays at the origin).
inline EyeCamera eyeCamera(Eye eye, float aspect, const StereoSetup& s, const Mat4& head) {
  const float tan_diag = std::tan(s.diagonal_fov_deg * 3.14159265f / 360.0f);
  const float diag = std::sqrt(aspect * aspect + 1.0f);
  const float half_w = s.screen_distance * tan_diag * aspect / diag;
  const float half_h = s.screen_distance * tan_diag / diag;
  const float e = static_cast<float>(static_cast<int>(eye)) * s.ipd * 0.5f;
  const float k = s.near_plane / s.screen_distance;
  EyeCamera cam;
  cam.projection = frustum((-half_w - e) * k, (half_w - e) * k, -half_h * k, half_h * k, s.near_plane, s.far_plane);
  cam.view = translate(-e, 0, 0) * transposed(head);
  // The eye's offset turned into the world: head * (e, 0, 0).
  for (int i = 0; i < 3; ++i) cam.position[i] = head.at(i, 0) * e;
  return cam;
}

// Where a world point lands, in normalized device coordinates (x, y).
inline void project(const EyeCamera& cam, const float p[3], float out[2]) {
  const Mat4 vp = cam.projection * cam.view;
  float c[4];
  for (int i = 0; i < 4; ++i) c[i] = vp.at(i, 0) * p[0] + vp.at(i, 1) * p[1] + vp.at(i, 2) * p[2] + vp.at(i, 3);
  out[0] = c[0] / c[3];
  out[1] = c[1] / c[3];
}

}  // namespace stereo
