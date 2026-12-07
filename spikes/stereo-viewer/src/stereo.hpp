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
// `screen_distance` is therefore not a free "convergence" knob: it should be where the glasses'
// optics put identical pixels of the two halves (their virtual image, about 4 m on the One family:
// XREAL quote the One Pro as a 171" screen at 4 m, which is also its 57 degree diagonal). With it
// right, a model at `distance` gets the vergence of a real object there (0.7 m: about 150 px of
// crossed disparity per 1920 px eye). Setting it to the model's distance instead puts the model's
// centre at zero parallax: easier to fuse, but the eyes then read the model as being at the
// glasses' image distance, with its depth stretched.
//
// The eyes can also move (the neck model, neck.hpp): `shift` moves both of them, in the screen's
// frame, and the frusta are re-skewed so they still pass through the same screen rectangle. That
// is head-coupled perspective: the screen (which the glasses hold still in the room) stays put,
// points on it don't move, nearer points slide against the head's motion and farther ones with it.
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
  float diagonal_fov_deg = 57.0f;  // the glasses' per-eye diagonal field of view (One Pro 57, One 50)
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
// world's (the old rotate mode; identity otherwise); `shift` moves both eyes, in the head's frame,
// with the virtual screen held still (the neck model; null for none).
inline EyeCamera eyeCamera(Eye eye, float aspect, const StereoSetup& s, const Mat4& head,
                           const float* shift = nullptr) {
  const float tan_diag = std::tan(s.diagonal_fov_deg * 3.14159265f / 360.0f);
  const float diag = std::sqrt(aspect * aspect + 1.0f);
  const float half_w = s.screen_distance * tan_diag * aspect / diag;
  const float half_h = s.screen_distance * tan_diag / diag;
  const float e = static_cast<float>(static_cast<int>(eye)) * s.ipd * 0.5f;
  // The eye in the head's frame; the screen is the rectangle +-half_w, +-half_h at z = -D.
  const float p[3] = {e + (shift ? shift[0] : 0.0f), shift ? shift[1] : 0.0f, shift ? shift[2] : 0.0f};
  const float to_screen = s.screen_distance + p[2];  // the eye's distance to the screen's plane
  const float k = s.near_plane / to_screen;
  EyeCamera cam;
  cam.projection = frustum((-half_w - p[0]) * k, (half_w - p[0]) * k, (-half_h - p[1]) * k, (half_h - p[1]) * k,
                           s.near_plane, s.far_plane);
  cam.view = translate(-p[0], -p[1], -p[2]) * transposed(head);
  // The eye turned into the world: head * p.
  for (int i = 0; i < 3; ++i) cam.position[i] = head.at(i, 0) * p[0] + head.at(i, 1) * p[1] + head.at(i, 2) * p[2];
  return cam;
}

// Crossed disparity, in pixels of a `eye_px`-wide eye, of a point straight ahead at `z` metres:
// IPD * (D - z) / z on the screen, over the screen's width. Positive: in front of the screen.
inline float disparityPixels(const StereoSetup& s, float aspect, float z, float eye_px) {
  const float tan_diag = std::tan(s.diagonal_fov_deg * 3.14159265f / 360.0f);
  const float half_w = s.screen_distance * tan_diag * aspect / std::sqrt(aspect * aspect + 1.0f);
  return s.ipd * (s.screen_distance - z) / z / (2 * half_w) * eye_px;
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
