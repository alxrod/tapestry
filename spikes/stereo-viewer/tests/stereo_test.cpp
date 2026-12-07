// SPDX-License-Identifier: MIT
// The per-eye cameras (where points land in each eye), the window and framebuffer sizes, and
// loading the bundled models.
#include "layout.hpp"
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
  StereoSetup s;  // 63 mm, 57 deg, screen at 4 m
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

void TestDefaults() {
  // v2's defaults: a 0.063 m IPD, the One Pro's 57 degrees, the screen at 4 m.
  StereoSetup s;
  CHECK(near(s.ipd, 0.063f) && near(s.diagonal_fov_deg, 57.0f) && near(s.screen_distance, 4.0f));
  // The model at 0.7 m comes well out of the screen: clearly crossed, about 150 px per 1920 px eye
  // (4.2 degrees nearer than the screen), and the same number as projecting does.
  const float aspect = 16.0f / 9.0f;
  const float px = disparityPixels(s, aspect, 0.7f, 1920);
  CHECK(px > 120 && px < 180);
  const EyeCamera left = eyeCamera(Eye::kLeft, aspect, s, identity());
  const EyeCamera right = eyeCamera(Eye::kRight, aspect, s, identity());
  const float model[3] = {0, 0, -0.7f};
  float l[2], r[2];
  project(left, model, l);
  project(right, model, r);
  CHECK(std::fabs((l[0] - r[0]) * 0.5f * 1920 - px) < 0.5f);
  // A 0.25 m model at 0.7 m spans about 38% of the eye's width: big, not lost in the view.
  const float edge_l[3] = {-0.125f, 0, -0.7f}, edge_r[3] = {0.125f, 0, -0.7f};
  const EyeCamera c = eyeCamera(Eye::kCenter, aspect, s, identity());
  project(c, edge_l, l);
  project(c, edge_r, r);
  CHECK((r[0] - l[0]) / 2 > 0.3f && (r[0] - l[0]) / 2 < 0.5f);
  // The zero-parallax plane at the model instead: no disparity there.
  StereoSetup at_model = s;
  at_model.screen_distance = 0.7f;
  CHECK(near(disparityPixels(at_model, aspect, 0.7f, 1920), 0));
}

void TestNeckShift() {
  // Both eyes moved 5 cm left (a head turn, the neck model): the virtual screen stays where it is.
  StereoSetup s;
  const float aspect = 16.0f / 9.0f;
  const float shift[3] = {-0.05f, 0.01f, 0.013f};
  const EyeCamera left = eyeCamera(Eye::kLeft, aspect, s, identity(), shift);
  const EyeCamera right = eyeCamera(Eye::kRight, aspect, s, identity(), shift);
  const EyeCamera still = eyeCamera(Eye::kLeft, aspect, s, identity());
  // The eye is where the shift puts it, and the view still looks straight ahead.
  CHECK(near(left.position[0], -s.ipd / 2 - 0.05f) && near(left.position[1], 0.01f) && near(left.position[2], 0.013f));
  CHECK(near(right.position[0], s.ipd / 2 - 0.05f));
  // The screen's corners are still the image's corners: the frusta re-skew, the screen holds still.
  const float tan_diag = std::tan(s.diagonal_fov_deg * 3.14159265f / 360.0f);
  const float diag = std::sqrt(aspect * aspect + 1);
  const float hw = s.screen_distance * tan_diag * aspect / diag, hh = s.screen_distance * tan_diag / diag;
  float c[2];
  const float corner[3] = {hw, hh, -s.screen_distance}, other[3] = {-hw, -hh, -s.screen_distance};
  project(left, corner, c);
  CHECK(near(c[0], 1) && near(c[1], 1));
  project(right, other, c);
  CHECK(near(c[0], -1) && near(c[1], -1));
  // Motion parallax: with the head 5 cm left, a near point (the model) slides right on the screen,
  // a far one slides left, a point on the screen doesn't move.
  float a[2], b[2];
  const float model[3] = {0, 0, -0.7f}, far[3] = {0, 0, -10}, on[3] = {0.2f, 0.1f, -s.screen_distance};
  project(still, model, a);
  project(left, model, b);
  CHECK(b[0] > a[0] + 0.05f);
  project(still, far, a);
  project(left, far, b);
  CHECK(b[0] < a[0]);
  project(still, on, a);
  project(left, on, b);
  CHECK(near(a[0], b[0]) && near(a[1], b[1]));
  // No shift is exactly v1's camera.
  const float zero[3] = {0, 0, 0};
  const EyeCamera same = eyeCamera(Eye::kLeft, aspect, s, identity(), zero);
  for (int i = 0; i < 16; ++i) CHECK(near(same.projection.m[i], still.projection.m[i]) && near(same.view.m[i], still.view.m[i]));
}

void TestFramebuffer() {
  using layout::Size;
  // The glasses' output on Hyprland at scale 1.25: a 3072x864 pt mode, 3840x1080 px.
  const Size mode{3072, 864};
  const float density = 1.25f;
  // Fullscreen asks for the mode's own logical size, and so gets exactly the output's pixels.
  const Size req = layout::windowRequest(true, mode, density, Size{3840, 1080});
  CHECK(req == mode);
  CHECK(layout::framebuffer(req, density) == (Size{3840, 1080}));
  // v1's bug, for the record: the pixel size asked for as points comes out 4800x1350.
  CHECK(layout::framebuffer(Size{3840, 1080}, density) == (Size{4800, 1350}));
  // At scale 1 nothing changes; windows ask for pixels / density.
  CHECK(layout::framebuffer(layout::windowRequest(true, Size{3840, 1080}, 1, Size{}), 1) == (Size{3840, 1080}));
  CHECK(layout::windowRequest(false, mode, density, Size{1920, 540}) == (Size{1536, 432}));
  CHECK(layout::framebuffer(layout::windowRequest(false, mode, density, Size{1920, 540}), density) == (Size{1920, 540}));
  CHECK(layout::windowRequest(false, Size{1024, 768}, 1, Size{3840, 1080}) == (Size{3840, 1080}));
  // Scale 2 (a HiDPI laptop panel) and a bad density.
  CHECK(layout::framebuffer(layout::windowRequest(true, Size{1920, 540}, 2, Size{}), 2) == (Size{3840, 1080}));
  CHECK(layout::framebuffer(Size{100, 50}, 0) == (Size{100, 50}));
  // The halves split the true pixel width, odd widths too.
  layout::Viewport l, r;
  layout::halves(3840, l, r);
  CHECK(l.x == 0 && l.w == 1920 && r.x == 1920 && r.w == 1920);
  layout::halves(1921, l, r);
  CHECK(l.w + r.w == 1921 && r.x == l.w);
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
  TestDefaults();
  TestNeckShift();
  TestFramebuffer();
  TestModels(argc > 1 ? argv[1] : "models");
  if (failures) {
    std::fprintf(stderr, "stereo_test: %d failure(s)\n", failures);
    return 1;
  }
  std::puts("stereo_test: ok");
  return 0;
}
