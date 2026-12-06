// SPDX-License-Identifier: MIT
// stereo-viewer: a 3D model in side-by-side stereo for XREAL glasses in their 3D (SBS) mode.
//
// A throwaway spike for Tapestry. The glasses in SBS mode take a 3840x1080 signal and show its
// left half to the left eye and its right half to the right one. This draws the model twice into
// those halves, from two eyes an IPD apart, through off-axis frusta (stereo.hpp), and turns the
// view with the head from the glasses' motion stream (imu.h) so the model stays put in the room.
//
//   stereo-viewer MODEL [options]       fullscreen side by side, on the glasses' output
//   --preview        a window on this screen instead (half size), for a check without glasses
//   --anaglyph       one red/cyan image instead of two halves (with --preview: red-cyan glasses)
//   --mono           one 1920x1080 image from between the eyes: the glasses refused 3D
//   --test-card      no model: a red L for the left eye, a blue R for the right, and a 0.2 m cube
//                    1.1 m ahead
//   --ipd MM (63)  --fov DEG (50, diagonal)  --screen-distance M (4)  --distance M (1.25)
//   --size M (0.5, the model's largest side)  --output NAME  --window WxH
//   --no-imu  --imu-host ADDR (169.254.2.1)  --imu-port N (52998)  --imu-axes x,-y,-z
//   --first-frame-cmd CMD    run CMD (sh -c) once the first frame is out
//   --screenshot PNG [--frames N]   draw N frames (3), save the last, exit
//
// Keys: Esc or Q quits, C recenters the head, arrows turn the model, space spins it.
#include "imu.h"
#include "model.hpp"
#include "stereo.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <GLES3/gl3.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include <spawn.h>
#include <algorithm>
#include <csignal>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern char** environ;

namespace {

using stereo::Eye;
using stereo::Mat4;

struct Options {
  std::string model;
  bool preview = false;
  bool anaglyph = false;
  bool mono = false;
  bool test_card = false;
  bool imu = true;
  bool spin = false;
  bool grid = true;
  stereo::StereoSetup setup;
  float distance = 1.25f;
  float size = 0.5f;
  std::string output;
  int window_w = 0, window_h = 0;
  std::string imu_host = "169.254.2.1";
  int imu_port = 52998;
  int axes[3] = {1, -2, -3};  // camera x, y, z from IMU axis (1-based, signed)
  std::string first_frame_cmd;
  std::string screenshot;
  int frames = 3;
};

void usage() {
  std::fputs(
      "usage: stereo-viewer [MODEL.glb|.gltf|.obj] [--preview] [--anaglyph] [--mono] [--test-card]\n"
      "       [--ipd MM] [--fov DEG] [--screen-distance M] [--distance M] [--size M] [--output NAME]\n"
      "       [--window WxH] [--no-imu] [--imu-host ADDR] [--imu-port N] [--imu-axes x,-y,-z]\n"
      "       [--spin] [--no-grid] [--first-frame-cmd CMD] [--screenshot PNG [--frames N]]\n",
      stderr);
}

bool parseAxes(const char* text, int out[3]) {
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
  return n == 3 && !*p;
}

bool parseArgs(int argc, char** argv, Options& o) {
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&]() -> const char* { return i + 1 < argc ? argv[++i] : nullptr; };
    auto number = [&](float& out) {
      const char* v = next();
      if (!v) return false;
      out = std::strtof(v, nullptr);
      return true;
    };
    if (a == "--preview") o.preview = true;
    else if (a == "--anaglyph") o.anaglyph = true;
    else if (a == "--mono") o.mono = true;
    else if (a == "--test-card") o.test_card = true;
    else if (a == "--no-imu") o.imu = false;
    else if (a == "--spin") o.spin = true;
    else if (a == "--no-grid") o.grid = false;
    else if (a == "--ipd") {
      float mm;
      if (!number(mm)) return false;
      o.setup.ipd = mm / 1000.0f;
    } else if (a == "--fov") {
      if (!number(o.setup.diagonal_fov_deg)) return false;
    } else if (a == "--screen-distance") {
      if (!number(o.setup.screen_distance)) return false;
    } else if (a == "--distance") {
      if (!number(o.distance)) return false;
    } else if (a == "--size") {
      if (!number(o.size)) return false;
    } else if (a == "--output") {
      const char* v = next();
      if (!v) return false;
      o.output = v;
    } else if (a == "--window") {
      const char* v = next();
      if (!v || std::sscanf(v, "%dx%d", &o.window_w, &o.window_h) != 2) return false;
    } else if (a == "--imu-host") {
      const char* v = next();
      if (!v) return false;
      o.imu_host = v;
    } else if (a == "--imu-port") {
      const char* v = next();
      if (!v) return false;
      o.imu_port = std::atoi(v);
    } else if (a == "--imu-axes") {
      const char* v = next();
      if (!v || !parseAxes(v, o.axes)) return false;
    } else if (a == "--first-frame-cmd") {
      const char* v = next();
      if (!v) return false;
      o.first_frame_cmd = v;
    } else if (a == "--screenshot") {
      const char* v = next();
      if (!v) return false;
      o.screenshot = v;
    } else if (a == "--frames") {
      const char* v = next();
      if (!v) return false;
      o.frames = std::max(1, std::atoi(v));
    } else if (a == "-h" || a == "--help") {
      return false;
    } else if (!a.empty() && a[0] != '-' && o.model.empty()) {
      o.model = a;
    } else {
      std::fprintf(stderr, "stereo-viewer: unknown argument %s\n", a.c_str());
      return false;
    }
  }
  if (o.model.empty() && !o.test_card) {
    std::fputs("stereo-viewer: give a model, or --test-card\n", stderr);
    return false;
  }
  if (o.setup.ipd <= 0 || o.setup.ipd > 0.1f || o.setup.diagonal_fov_deg <= 5 || o.setup.diagonal_fov_deg >= 170 ||
      o.setup.screen_distance <= 0.1f || o.distance <= 0.1f || o.size <= 0) {
    std::fputs("stereo-viewer: a number is out of range\n", stderr);
    return false;
  }
  return true;
}

// --- GL --------------------------------------------------------------------------------------

const char* kVertex = R"(#version 300 es
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec2 a_uv;
layout(location = 3) in vec4 a_color;
uniform mat4 u_mvp;
uniform mat4 u_model;
out vec3 v_normal;
out vec3 v_world;
out vec2 v_uv;
out vec4 v_color;
void main() {
  vec4 w = u_model * vec4(a_pos, 1.0);
  v_world = w.xyz;
  v_normal = mat3(u_model) * a_normal;
  v_uv = a_uv;
  v_color = a_color;
  gl_Position = u_mvp * vec4(a_pos, 1.0);
}
)";

const char* kFragment = R"(#version 300 es
precision mediump float;
in vec3 v_normal;
in vec3 v_world;
in vec2 v_uv;
in vec4 v_color;
uniform vec4 u_base;
uniform sampler2D u_tex;
uniform bool u_has_tex;
uniform bool u_unlit;
uniform vec3 u_eye;
uniform vec3 u_light;
out vec4 o_color;
void main() {
  vec4 c = u_base * v_color;
  if (u_has_tex) c *= texture(u_tex, v_uv);
  if (u_unlit) {
    o_color = c;
    return;
  }
  vec3 n = normalize(v_normal);
  // Two-sided: whichever side faces the eye, whatever the winding.
  if (dot(n, u_eye - v_world) < 0.0) n = -n;
  float key = max(dot(n, normalize(u_light)), 0.0);
  float sky = 0.5 + 0.5 * n.y;
  o_color = vec4(c.rgb * (0.12 + 0.25 * sky + 0.75 * key), c.a);
}
)";

GLuint compile(GLenum type, const char* src) {
  const GLuint s = glCreateShader(type);
  glShaderSource(s, 1, &src, nullptr);
  glCompileShader(s);
  GLint ok = 0;
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    char log[2048];
    glGetShaderInfoLog(s, sizeof log, nullptr, log);
    std::fprintf(stderr, "stereo-viewer: shader: %s\n", log);
    std::exit(1);
  }
  return s;
}

struct Program {
  GLuint id = 0;
  GLint mvp, model, base, tex, has_tex, unlit, eye, light;
};

Program makeProgram() {
  Program p;
  p.id = glCreateProgram();
  glAttachShader(p.id, compile(GL_VERTEX_SHADER, kVertex));
  glAttachShader(p.id, compile(GL_FRAGMENT_SHADER, kFragment));
  glLinkProgram(p.id);
  GLint ok = 0;
  glGetProgramiv(p.id, GL_LINK_STATUS, &ok);
  if (!ok) {
    std::fputs("stereo-viewer: the shaders did not link\n", stderr);
    std::exit(1);
  }
  p.mvp = glGetUniformLocation(p.id, "u_mvp");
  p.model = glGetUniformLocation(p.id, "u_model");
  p.base = glGetUniformLocation(p.id, "u_base");
  p.tex = glGetUniformLocation(p.id, "u_tex");
  p.has_tex = glGetUniformLocation(p.id, "u_has_tex");
  p.unlit = glGetUniformLocation(p.id, "u_unlit");
  p.eye = glGetUniformLocation(p.id, "u_eye");
  p.light = glGetUniformLocation(p.id, "u_light");
  return p;
}

struct Mesh {
  GLuint vao = 0, vbo = 0, ibo = 0;
  GLsizei count = 0;
  GLenum mode = GL_TRIANGLES;
  float base[4] = {1, 1, 1, 1};
  GLuint tex = 0;
};

Mesh upload(const std::vector<stereo::Vertex>& vertices, const std::vector<uint32_t>& indices, GLenum mode) {
  Mesh m;
  m.mode = mode;
  m.count = static_cast<GLsizei>(indices.size());
  glGenVertexArrays(1, &m.vao);
  glBindVertexArray(m.vao);
  glGenBuffers(1, &m.vbo);
  glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
  glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(stereo::Vertex), vertices.data(), GL_STATIC_DRAW);
  glGenBuffers(1, &m.ibo);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ibo);
  glBufferData(GL_ELEMENT_ARRAY_BUFFER, indices.size() * sizeof(uint32_t), indices.data(), GL_STATIC_DRAW);
  const GLsizei stride = sizeof(stereo::Vertex);
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(stereo::Vertex, pos)));
  glEnableVertexAttribArray(1);
  glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(stereo::Vertex, normal)));
  glEnableVertexAttribArray(2);
  glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(stereo::Vertex, uv)));
  glEnableVertexAttribArray(3);
  glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(stereo::Vertex, color)));
  glBindVertexArray(0);
  return m;
}

GLuint uploadImage(const stereo::Image& img) {
  GLuint t = 0;
  glGenTextures(1, &t);
  glBindTexture(GL_TEXTURE_2D, t);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, img.width, img.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, img.rgba.data());
  glGenerateMipmap(GL_TEXTURE_2D);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
  return t;
}

stereo::Vertex vertex(float x, float y, float z, float nx, float ny, float nz, const float c[4]) {
  stereo::Vertex v{};
  v.pos[0] = x;
  v.pos[1] = y;
  v.pos[2] = z;
  v.normal[0] = nx;
  v.normal[1] = ny;
  v.normal[2] = nz;
  std::memcpy(v.color, c, sizeof v.color);
  return v;
}

// A unit cube around the origin, each face its own color, so turning it is easy to follow.
Mesh cubeMesh() {
  static const float faces[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
  static const float colors[6][4] = {{0.9f, 0.3f, 0.3f, 1}, {0.3f, 0.9f, 0.9f, 1}, {0.4f, 0.9f, 0.4f, 1},
                                     {0.9f, 0.4f, 0.9f, 1}, {0.95f, 0.85f, 0.3f, 1}, {0.3f, 0.4f, 0.95f, 1}};
  std::vector<stereo::Vertex> v;
  std::vector<uint32_t> idx;
  for (int f = 0; f < 6; ++f) {
    const float* n = faces[f];
    // Two axes across the face.
    float u[3] = {n[1], n[2], n[0]};
    float w[3] = {n[1] * u[2] - n[2] * u[1], n[2] * u[0] - n[0] * u[2], n[0] * u[1] - n[1] * u[0]};
    const uint32_t base = static_cast<uint32_t>(v.size());
    for (int k = 0; k < 4; ++k) {
      const float su = (k == 1 || k == 2) ? 0.5f : -0.5f;
      const float sw = (k >= 2) ? 0.5f : -0.5f;
      v.push_back(vertex(n[0] * 0.5f + u[0] * su + w[0] * sw, n[1] * 0.5f + u[1] * su + w[1] * sw,
                         n[2] * 0.5f + u[2] * su + w[2] * sw, n[0], n[1], n[2], colors[f]));
    }
    for (uint32_t k : {0u, 1u, 2u, 0u, 2u, 3u}) idx.push_back(base + k);
  }
  return upload(v, idx, GL_TRIANGLES);
}

// A floor grid of lines every `step`, `half` metres to each side, from `z_near` to `z_far` ahead
// (negative z). Kept wholly in front of the eyes: lines running back past the eye clip badly.
Mesh gridMesh(float half, float z_near, float z_far, float step) {
  const float c[4] = {0.28f, 0.30f, 0.34f, 1};
  std::vector<stereo::Vertex> v;
  std::vector<uint32_t> idx;
  auto line = [&](float x0, float z0, float x1, float z1) {
    idx.push_back(static_cast<uint32_t>(v.size()));
    v.push_back(vertex(x0, 0, z0, 0, 1, 0, c));
    idx.push_back(static_cast<uint32_t>(v.size()));
    v.push_back(vertex(x1, 0, z1, 0, 1, 0, c));
  };
  for (float x = -half; x <= half + 1e-4f; x += step) line(x, z_near, x, z_far);
  for (float z = z_near; z >= z_far - 1e-4f; z -= step) line(-half, z, half, z);
  return upload(v, idx, GL_LINES);
}

// A 5x7 block letter as quads in normalized device coordinates: `x`, `y` its top left, `cell`
// one cell's height, `aspect` the viewport's width over height (so the cells come out square).
Mesh glyphMesh(const char* const rows[7], float x, float y, float cell, float aspect, const float color[4]) {
  std::vector<stereo::Vertex> v;
  std::vector<uint32_t> idx;
  const float cw = cell / aspect;
  for (int r = 0; r < 7; ++r) {
    for (int c = 0; c < 5; ++c) {
      if (rows[r][c] != '#') continue;
      const float x0 = x + c * cw, x1 = x0 + cw, y0 = y - r * cell, y1 = y0 - cell;
      const uint32_t base = static_cast<uint32_t>(v.size());
      v.push_back(vertex(x0, y0, 0, 0, 0, 1, color));
      v.push_back(vertex(x1, y0, 0, 0, 0, 1, color));
      v.push_back(vertex(x1, y1, 0, 0, 0, 1, color));
      v.push_back(vertex(x0, y1, 0, 0, 0, 1, color));
      for (uint32_t k : {0u, 1u, 2u, 0u, 2u, 3u}) idx.push_back(base + k);
    }
  }
  return upload(v, idx, GL_TRIANGLES);
}

const char* const kGlyphL[7] = {"#....", "#....", "#....", "#....", "#....", "#....", "#####"};
const char* const kGlyphR[7] = {"####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#"};

void draw(const Program& p, const Mesh& m, const Mat4& mvp, const Mat4& model, bool unlit) {
  glUniformMatrix4fv(p.mvp, 1, GL_FALSE, mvp.m);
  glUniformMatrix4fv(p.model, 1, GL_FALSE, model.m);
  glUniform4fv(p.base, 1, m.base);
  glUniform1i(p.unlit, unlit ? 1 : 0);
  glUniform1i(p.has_tex, m.tex ? 1 : 0);
  if (m.tex) {
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m.tex);
    glUniform1i(p.tex, 0);
  }
  glBindVertexArray(m.vao);
  glDrawElements(m.mode, m.count, GL_UNSIGNED_INT, nullptr);
}

// --- Displays and the window -----------------------------------------------------------------

SDL_DisplayID pickDisplay(const std::string& want, bool preview) {
  int count = 0;
  SDL_DisplayID* ids = SDL_GetDisplays(&count);
  SDL_DisplayID chosen = 0, wide = 0;
  for (int i = 0; i < count; ++i) {
    const char* name = SDL_GetDisplayName(ids[i]);
    const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(ids[i]);
    const int pw = mode ? static_cast<int>(mode->w * mode->pixel_density) : 0;
    const int ph = mode ? static_cast<int>(mode->h * mode->pixel_density) : 0;
    std::fprintf(stderr, "stereo-viewer: display %u \"%s\" %dx%d px @ %.2f Hz\n", ids[i], name ? name : "?", pw, ph,
                 mode ? mode->refresh_rate : 0.0f);
    if (!want.empty() && name && std::strstr(name, want.c_str())) chosen = ids[i];
    if (!wide && pw == 3840 && ph == 1080) wide = ids[i];
  }
  SDL_free(ids);
  if (chosen) return chosen;
  if (!want.empty()) std::fprintf(stderr, "stereo-viewer: no display named like %s\n", want.c_str());
  if (!preview && wide) return wide;
  return SDL_GetPrimaryDisplay();
}

void runDetached(const std::string& cmd) {
  if (cmd.empty()) return;
  std::signal(SIGCHLD, SIG_IGN);  // nothing waits for it
  pid_t pid;
  const char* argv[] = {"/bin/sh", "-c", cmd.c_str(), nullptr};
  if (posix_spawn(&pid, "/bin/sh", nullptr, nullptr, const_cast<char* const*>(argv), environ) != 0) {
    std::fprintf(stderr, "stereo-viewer: could not run the first-frame command\n");
  }
}

bool saveScreenshot(const std::string& path, int w, int h) {
  std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
  std::vector<uint8_t> flipped(px.size());
  const size_t row = static_cast<size_t>(w) * 4;
  for (int y = 0; y < h; ++y) std::memcpy(&flipped[y * row], &px[(h - 1 - y) * row], row);
  for (size_t i = 3; i < flipped.size(); i += 4) flipped[i] = 255;
  return stbi_write_png(path.c_str(), w, h, 4, flipped.data(), static_cast<int>(row)) != 0;
}

// The head's turn in the camera's axes: R_cam = A R_imu A^T, A taking IMU axes to camera ones.
Mat4 headFrom(const imu_quat& q, const int axes[3]) {
  float r[9];
  imu_quat_to_matrix(q, r);
  float a[9] = {0};
  for (int i = 0; i < 3; ++i) a[i * 3 + (std::abs(axes[i]) - 1)] = axes[i] > 0 ? 1.0f : -1.0f;
  float ar[9] = {0}, out[9] = {0};
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j)
      for (int k = 0; k < 3; ++k) ar[i * 3 + j] += a[i * 3 + k] * r[k * 3 + j];
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j)
      for (int k = 0; k < 3; ++k) out[i * 3 + j] += ar[i * 3 + k] * a[j * 3 + k];
  return stereo::fromRotation(out);
}

}  // namespace

int main(int argc, char** argv) {
  Options o;
  if (!parseArgs(argc, argv, o)) {
    usage();
    return 2;
  }

  stereo::Model model;
  if (!o.test_card) {
    std::string error;
    if (!stereo::loadModel(o.model, model, error)) {
      std::fprintf(stderr, "stereo-viewer: %s: %s\n", o.model.c_str(), error.c_str());
      return 1;
    }
    std::fprintf(stderr, "stereo-viewer: %s: %zu triangles, %zu textures\n", o.model.c_str(), model.triangles,
                 model.images.size());
  }

  SDL_SetAppMetadata("Tapestry stereo viewer", "0.1", "tapestry-stereo-viewer");
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    std::fprintf(stderr, "stereo-viewer: SDL: %s\n", SDL_GetError());
    return 1;
  }
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
  SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
  SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

  const bool windowed = o.preview || !o.screenshot.empty();
  const SDL_DisplayID display = pickDisplay(o.output, windowed);
  int ww = o.window_w, wh = o.window_h;
  if (!ww || !wh) {
    // Half size for a look on the laptop: 1920x540 side by side, 960x540 for one image.
    const bool one_image = o.mono || o.anaglyph;
    ww = windowed ? (one_image ? 960 : 1920) : (o.mono ? 1920 : 3840);
    wh = windowed ? 540 : 1080;
  }
  SDL_PropertiesID props = SDL_CreateProperties();
  SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, "Tapestry stereo viewer");
  SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_OPENGL_BOOLEAN, true);
  SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_HIGH_PIXEL_DENSITY_BOOLEAN, true);
  SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_FULLSCREEN_BOOLEAN, !windowed);
  SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, SDL_WINDOWPOS_CENTERED_DISPLAY(display));
  SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, SDL_WINDOWPOS_CENTERED_DISPLAY(display));
  SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, ww);
  SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, wh);
  SDL_Window* window = SDL_CreateWindowWithProperties(props);
  SDL_DestroyProperties(props);
  if (!window) {
    std::fprintf(stderr, "stereo-viewer: window: %s\n", SDL_GetError());
    return 1;
  }
  SDL_GLContext gl = SDL_GL_CreateContext(window);
  if (!gl) {
    std::fprintf(stderr, "stereo-viewer: GLES 3.0 context: %s\n", SDL_GetError());
    return 1;
  }
  SDL_GL_MakeCurrent(window, gl);
  if (!SDL_GL_SetSwapInterval(1)) std::fprintf(stderr, "stereo-viewer: no vsync: %s\n", SDL_GetError());
  if (!windowed) SDL_HideCursor();
  std::fprintf(stderr, "stereo-viewer: GL %s on %s\n", glGetString(GL_VERSION), glGetString(GL_RENDERER));

  const Program prog = makeProgram();
  std::vector<Mesh> meshes;
  std::vector<GLuint> textures;
  for (const auto& img : model.images) textures.push_back(uploadImage(img));
  for (const auto& p : model.primitives) {
    Mesh m = upload(p.vertices, p.indices, GL_TRIANGLES);
    std::memcpy(m.base, p.base_color.data(), sizeof m.base);
    if (p.image >= 0 && p.image < static_cast<int>(textures.size())) m.tex = textures[p.image];
    meshes.push_back(m);
  }
  const Mesh cube = cubeMesh();
  const Mesh grid = gridMesh(1.5f, -0.5f, -(std::max(o.distance, 1.1f) + 1.5f), 0.25f);

  // The model centered, its largest side `size`, `distance` ahead, tipped toward the eyes a little
  // so its top shows. The test card's cube is 0.2 m, its center 1.1 m ahead.
  float center[3] = {0, 0, 0}, extent = 1;
  for (int i = 0; i < 3; ++i) {
    center[i] = 0.5f * (model.min[i] + model.max[i]);
    extent = i == 0 ? model.max[i] - model.min[i] : std::max(extent, model.max[i] - model.min[i]);
  }
  if (extent <= 0) extent = 1;
  const float model_scale = o.size / extent;
  const float floor_y = o.test_card ? -0.35f : -0.5f * (model.max[1] - model.min[1]) * model_scale - 0.02f;

  imu_reader* imu = o.imu && o.screenshot.empty() ? imu_start(o.imu_host.c_str(), o.imu_port, 1.5) : nullptr;

  const float kTip = o.test_card ? 0.0f : 0.25f;
  float yaw = 0, pitch = kTip;
  bool running = true, first = true;
  int frame = 0;
  Uint64 last = SDL_GetTicksNS(), log_start = last, worst = 0;
  int log_frames = 0;
  imu_state last_state = IMU_UNREACHABLE;
  while (running) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_EVENT_QUIT) running = false;
      if (e.type == SDL_EVENT_KEY_DOWN) {
        switch (e.key.key) {
          case SDLK_ESCAPE:
          case SDLK_Q: running = false; break;
          case SDLK_C:
            if (imu) imu_recenter(imu);
            yaw = 0;
            pitch = kTip;
            break;
          case SDLK_LEFT: yaw -= 0.15f; break;
          case SDLK_RIGHT: yaw += 0.15f; break;
          case SDLK_UP: pitch -= 0.15f; break;
          case SDLK_DOWN: pitch += 0.15f; break;
          case SDLK_SPACE: o.spin = !o.spin; break;
          default: break;
        }
      }
    }
    const Uint64 now = SDL_GetTicksNS();
    const float dt = static_cast<float>(now - last) * 1e-9f;
    worst = std::max(worst, now - last);
    last = now;
    if (o.spin) yaw += 0.4f * dt;

    Mat4 head = stereo::identity();
    if (imu) {
      imu_quat q;
      const imu_state s = imu_get(imu, &q);
      if (s != last_state) {
        std::fprintf(stderr, "stereo-viewer: imu: %s\n",
                     s == IMU_TRACKING ? "tracking" : s == IMU_CALIBRATING ? "calibrating" : "static view");
        last_state = s;
      }
      if (s != IMU_UNREACHABLE || q.w != 1.0f) head = headFrom(q, o.axes);
    }

    int pw = 0, ph = 0;
    SDL_GetWindowSizeInPixels(window, &pw, &ph);
    glViewport(0, 0, pw, ph);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glUseProgram(prog.id);
    const float light[3] = {0.4f, 0.8f, 0.5f};
    glUniform3fv(prog.light, 1, light);

    struct View {
      Eye eye;
      int x, w;
      GLboolean mask[3];
    };
    std::vector<View> views;
    if (o.mono) {
      views.push_back({Eye::kCenter, 0, pw, {GL_TRUE, GL_TRUE, GL_TRUE}});
    } else if (o.anaglyph) {
      views.push_back({Eye::kLeft, 0, pw, {GL_TRUE, GL_FALSE, GL_FALSE}});
      views.push_back({Eye::kRight, 0, pw, {GL_FALSE, GL_TRUE, GL_TRUE}});
    } else {
      views.push_back({Eye::kLeft, 0, pw / 2, {GL_TRUE, GL_TRUE, GL_TRUE}});
      views.push_back({Eye::kRight, pw / 2, pw - pw / 2, {GL_TRUE, GL_TRUE, GL_TRUE}});
    }
    for (const View& v : views) {
      glViewport(v.x, 0, v.w, ph);
      glColorMask(v.mask[0], v.mask[1], v.mask[2], GL_TRUE);
      glClear(GL_DEPTH_BUFFER_BIT);
      glEnable(GL_DEPTH_TEST);
      const float aspect = static_cast<float>(v.w) / static_cast<float>(ph);
      const stereo::EyeCamera cam = stereo::eyeCamera(v.eye, aspect, o.setup, head);
      glUniform3fv(prog.eye, 1, cam.position);
      const Mat4 vp = cam.projection * cam.view;
      if (o.grid) {
        const Mat4 at = stereo::translate(0, floor_y, 0);
        draw(prog, grid, vp * at, at, true);
      }
      if (o.test_card) {
        const Mat4 m = stereo::translate(0, 0, -1.1f) * stereo::rotateY(yaw + 0.6f) * stereo::rotateX(pitch + 0.4f) *
                       stereo::scale(0.2f);
        draw(prog, cube, vp * m, m, false);
      } else {
        const Mat4 m = stereo::translate(0, 0, -o.distance) * stereo::rotateX(pitch) * stereo::rotateY(yaw) *
                       stereo::scale(model_scale) * stereo::translate(-center[0], -center[1], -center[2]);
        for (const Mesh& mesh : meshes) draw(prog, mesh, vp * m, m, false);
      }
      if (o.test_card && v.eye != Eye::kCenter) {
        // The eye's letter, flat on its half: it must reach that eye alone.
        glDisable(GL_DEPTH_TEST);
        static const float red[4] = {1, 0.15f, 0.1f, 1}, blue[4] = {0.15f, 0.35f, 1, 1};
        const bool left = v.eye == Eye::kLeft;
        const Mesh g = glyphMesh(left ? kGlyphL : kGlyphR, left ? -0.8f : 0.55f, 0.8f, 0.09f, aspect,
                                 left ? red : blue);
        draw(prog, g, stereo::identity(), stereo::identity(), true);
        glDeleteBuffers(1, &g.vbo);
        glDeleteBuffers(1, &g.ibo);
        glDeleteVertexArrays(1, &g.vao);
      }
    }
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    ++frame;
    if (!o.screenshot.empty() && frame >= o.frames) {
      const bool ok = saveScreenshot(o.screenshot, pw, ph);
      std::fprintf(stderr, "stereo-viewer: %s %s (%dx%d)\n", ok ? "saved" : "could not save", o.screenshot.c_str(),
                   pw, ph);
      running = false;
      if (!ok) return 1;
    }
    SDL_GL_SwapWindow(window);
    if (first) {
      first = false;
      std::fprintf(stderr, "stereo-viewer: first frame out at %dx%d px (%s)\n", pw, ph,
                   o.mono ? "mono" : o.anaglyph ? "anaglyph" : "side by side");
      runDetached(o.first_frame_cmd);
    }
    ++log_frames;
    if (now - log_start >= 5'000'000'000ull) {
      std::fprintf(stderr, "stereo-viewer: %.1f fps, worst frame %.1f ms, imu %.0f records/s\n",
                   log_frames / ((now - log_start) * 1e-9), worst * 1e-6, imu ? imu_rate(imu) : 0.0);
      log_start = now;
      log_frames = 0;
      worst = 0;
    }
  }
  imu_stop(imu);
  SDL_GL_DestroyContext(gl);
  SDL_DestroyWindow(window);
  SDL_Quit();
  return 0;
}
