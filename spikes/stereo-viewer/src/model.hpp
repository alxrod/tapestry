// SPDX-License-Identifier: MIT
// Loading a model into flat triangle lists, ready to upload: glTF 2.0 (.glb/.gltf) through cgltf
// and stb_image, Wavefront OBJ through tinyobjloader. Node transforms are baked into the vertices;
// only what a quick look needs is kept: positions, normals (flat ones made when missing), UVs,
// vertex colors, the base color and its texture.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace stereo {

struct Vertex {
  float pos[3];
  float normal[3];
  float uv[2];
  float color[4];
};

struct Image {
  int width = 0;
  int height = 0;
  std::vector<uint8_t> rgba;  // tightly packed, top row first
};

struct Primitive {
  std::vector<Vertex> vertices;
  std::vector<uint32_t> indices;
  std::array<float, 4> base_color{1, 1, 1, 1};
  int image = -1;  // into Model::images
};

struct Model {
  std::vector<Primitive> primitives;
  std::vector<Image> images;
  float min[3] = {0, 0, 0};
  float max[3] = {0, 0, 0};
  size_t triangles = 0;
};

// False with `error` set when the file can't be read or holds no triangles.
bool loadModel(const std::string& path, Model& out, std::string& error);

}  // namespace stereo
