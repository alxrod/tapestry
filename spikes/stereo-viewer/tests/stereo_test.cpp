// SPDX-License-Identifier: MIT
// The per-eye cameras (where points land in each eye) and loading the bundled models.
#include "model.hpp"
#include "stereo.hpp"

#include <cmath>
#include <cstdio>
#include <string>

namespace {

int failures = 0;
#define CHECK(cond)                                                                  \
  do {                                                                               \
    if (!(cond)) {                                                                   \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
      ++failures;                                                                    \
    }                                                                                \
  } while (0)

using namespace stereo;

bool near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) < eps; }

void TestParallax() {
  StereoSetup s;  // 63 mm, 50 deg, screen at 4 m
  const float aspect = 16.0f / 9.0f;
  const Mat4 head = identity();
  const EyeCamera left = eyeCamera(Eye::kLeft, aspect, s, head);
  const EyeCamera right = eyeCamera(Eye::kRight, aspect, s, head);
  const EyeCamera center = eyeCamera(Eye::kCenter, aspect, s, head);
  float l[2], r[2], c[2];

  // On the virtual screen: the same spot in both eyes.
  const float on_screen[3] = {0.3f, 0.1f, -s.screen_distance};
  project(left, on_screen, l);
  project(right, on_screen, r);
  CHECK(near(l[0], r[0]) && near(l[1], r[1]));

  // The screen's corner is the image's corner, in every eye.
  const float tan_diag = std::tan(s.diagonal_fov_deg * 3.14159265f / 360.0f);
  const float diag = std::sqrt(aspect * aspect + 1);
  const float corner[3] = {s.screen_distance * tan_diag * aspect / diag, s.screen_distance * tan_diag / diag,
                           -s.screen_distance};
  for (const EyeCamera* cam : {&left, &right, &center}) {
    project(*cam, corner, c);
    CHECK(near(c[0], 1.0f) && near(c[1], 1.0f));
  }

  // Nearer than the screen: crossed (left eye sees it further right). Farther: uncrossed.
  const float model[3] = {0, 0, -1.25f};
  project(left, model, l);
  project(right, model, r);
  CHECK(l[0] > 0 && r[0] < 0 && near(l[0], -r[0]));
  CHECK(near(l[1], r[1]));  // never any vertical parallax
  const float far[3] = {0, 0, -10.0f};
  project(left, far, l);
  project(right, far, r);
  CHECK(l[0] < r[0]);

  // The parallax at 1.25 m, in pixels of a 1920-wide eye: IPD * (D - z) / z on the screen.
  const float half_w = s.screen_distance * tan_diag * aspect / diag;
  const float expected = s.ipd * (s.screen_distance - 1.25f) / 1.25f / (2 * half_w) * 1920;
  project(left, model, l);
  project(right, model, r);
  CHECK(std::fabs((l[0] - r[0]) * 0.5f * 1920 - expected) < 0.5f);
}

void TestHeadTurn() {
  StereoSetup s;
  // Turned 20 degrees to the left (about +y): what was straight ahead is now to the right.
  const Mat4 head = rotateY(0.35f);
  const EyeCamera c = eyeCamera(Eye::kCenter, 16.0f / 9.0f, s, head);
  const float ahead[3] = {0, 0, -2};
  float p[2];
  project(c, ahead, p);
  CHECK(p[0] > 0.1f && near(p[1], 0));
  // The eyes turn with the head: the left eye's world position swings back.
  const EyeCamera l = eyeCamera(Eye::kLeft, 16.0f / 9.0f, s, head);
  CHECK(l.position[0] < 0 && l.position[2] > 0);
}

void TestModels(const std::string& dir) {
  Model m;
  std::string error;
  CHECK(loadModel(dir + "/knot.glb", m, error));
  CHECK(m.triangles == 96 * 10 * 2);
  CHECK(m.primitives.size() == 1);
  if (!m.primitives.empty()) {
    const Vertex& v = m.primitives[0].vertices[0];
    CHECK(near(std::sqrt(v.normal[0] * v.normal[0] + v.normal[1] * v.normal[1] + v.normal[2] * v.normal[2]), 1, 1e-3f));
    CHECK(v.color[3] == 1.0f && (v.color[0] != 1.0f || v.color[1] != 1.0f));
  }
  // The node's scale of 2 is baked in: the knot is about 2 * 1.7 m across.
  CHECK(m.max[0] - m.min[0] > 3.0f);

  CHECK(loadModel(dir + "/steps.obj", m, error));
  CHECK(m.triangles == 4 * 6 * 2);
  CHECK(m.primitives.size() == 2);  // two materials
  bool blue = false;
  for (const auto& p : m.primitives) blue = blue || near(p.base_color[2], 0.95f);
  CHECK(blue);
  CHECK(near(m.max[1], 0.6f));

  CHECK(!loadModel(dir + "/LICENSE", m, error) && !error.empty());
  CHECK(!loadModel(dir + "/missing.glb", m, error));
}

}  // namespace

int main(int argc, char** argv) {
  TestParallax();
  TestHeadTurn();
  TestModels(argc > 1 ? argv[1] : "models");
  if (failures) {
    std::fprintf(stderr, "stereo_test: %d failure(s)\n", failures);
    return 1;
  }
  std::puts("stereo_test: ok");
  return 0;
}
