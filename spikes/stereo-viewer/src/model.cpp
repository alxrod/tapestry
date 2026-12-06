// SPDX-License-Identifier: MIT
// See model.hpp.
#include "model.hpp"

#define CGLTF_IMPLEMENTATION
#include "cgltf.h"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO_WARNINGS
#include "stb_image.h"
#define TINYOBJLOADER_IMPLEMENTATION
#include "tiny_obj_loader.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>

namespace stereo {
namespace {

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
  return s;
}

std::string dirOf(const std::string& path) {
  const auto slash = path.find_last_of('/');
  return slash == std::string::npos ? std::string(".") : path.substr(0, slash);
}

bool decodeImage(const uint8_t* bytes, size_t size, Image& out) {
  int w = 0, h = 0, n = 0;
  stbi_uc* px = stbi_load_from_memory(bytes, static_cast<int>(size), &w, &h, &n, 4);
  if (!px) return false;
  out.width = w;
  out.height = h;
  out.rgba.assign(px, px + static_cast<size_t>(w) * h * 4);
  stbi_image_free(px);
  return true;
}

bool loadImageFile(const std::string& path, Image& out) {
  int w = 0, h = 0, n = 0;
  stbi_uc* px = stbi_load(path.c_str(), &w, &h, &n, 4);
  if (!px) return false;
  out.width = w;
  out.height = h;
  out.rgba.assign(px, px + static_cast<size_t>(w) * h * 4);
  stbi_image_free(px);
  return true;
}

void faceNormal(const float* a, const float* b, const float* c, float* n) {
  const float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
  const float v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
  n[0] = u[1] * v[2] - u[2] * v[1];
  n[1] = u[2] * v[0] - u[0] * v[2];
  n[2] = u[0] * v[1] - u[1] * v[0];
  const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
  if (len > 0) {
    n[0] /= len;
    n[1] /= len;
    n[2] /= len;
  } else {
    n[0] = 0;
    n[1] = 1;
    n[2] = 0;
  }
}

// Unshares the vertices and gives each triangle its own normal.
void makeFlatNormals(Primitive& p) {
  std::vector<Vertex> flat;
  flat.reserve(p.indices.size());
  for (size_t i = 0; i + 2 < p.indices.size(); i += 3) {
    Vertex v[3] = {p.vertices[p.indices[i]], p.vertices[p.indices[i + 1]], p.vertices[p.indices[i + 2]]};
    float n[3];
    faceNormal(v[0].pos, v[1].pos, v[2].pos, n);
    for (auto& x : v) {
      std::memcpy(x.normal, n, sizeof n);
      flat.push_back(x);
    }
  }
  p.vertices = std::move(flat);
  p.indices.resize(p.vertices.size());
  for (size_t i = 0; i < p.indices.size(); ++i) p.indices[i] = static_cast<uint32_t>(i);
}

void finish(Model& m) {
  bool first = true;
  m.triangles = 0;
  for (const auto& p : m.primitives) {
    m.triangles += p.indices.size() / 3;
    for (const auto& v : p.vertices) {
      for (int i = 0; i < 3; ++i) {
        if (first || v.pos[i] < m.min[i]) m.min[i] = v.pos[i];
        if (first || v.pos[i] > m.max[i]) m.max[i] = v.pos[i];
      }
      first = false;
    }
  }
}

// --- glTF ------------------------------------------------------------------------------------

struct GltfLoader {
  const cgltf_options* options;
  std::string dir;
  Model& model;
  std::map<const cgltf_image*, int> images;

  int image(const cgltf_image* img) {
    if (!img) return -1;
    if (auto it = images.find(img); it != images.end()) return it->second;
    Image out;
    bool ok = false;
    if (img->buffer_view) {
      const auto* bytes = static_cast<const uint8_t*>(cgltf_buffer_view_data(img->buffer_view));
      ok = bytes && decodeImage(bytes, img->buffer_view->size, out);
    } else if (img->uri && std::strncmp(img->uri, "data:", 5) == 0) {
      const char* comma = std::strstr(img->uri, "base64,");
      if (comma) {
        const char* b64 = comma + 7;
        size_t len = std::strlen(b64);
        size_t size = len / 4 * 3;
        if (len >= 1 && b64[len - 1] == '=') --size;
        if (len >= 2 && b64[len - 2] == '=') --size;
        void* data = nullptr;
        if (cgltf_load_buffer_base64(options, size, b64, &data) == cgltf_result_success) {
          ok = decodeImage(static_cast<const uint8_t*>(data), size, out);
          std::free(data);
        }
      }
    } else if (img->uri) {
      std::string uri = img->uri;
      cgltf_decode_uri(uri.data());
      uri.resize(std::strlen(uri.c_str()));
      ok = loadImageFile(dir + "/" + uri, out);
    }
    int index = -1;
    if (ok) {
      index = static_cast<int>(model.images.size());
      model.images.push_back(std::move(out));
    } else {
      std::fprintf(stderr, "stereo-viewer: a texture could not be read; using the base color\n");
    }
    images[img] = index;
    return index;
  }

  void primitive(const cgltf_primitive& prim, const float* world) {
    if (prim.type != cgltf_primitive_type_triangles) {
      std::fprintf(stderr, "stereo-viewer: skipping a non-triangle primitive\n");
      return;
    }
    if (prim.has_draco_mesh_compression) {
      std::fprintf(stderr, "stereo-viewer: skipping a Draco-compressed primitive (not supported)\n");
      return;
    }
    const cgltf_accessor *pos = nullptr, *nrm = nullptr, *uv = nullptr, *col = nullptr;
    for (cgltf_size i = 0; i < prim.attributes_count; ++i) {
      const auto& a = prim.attributes[i];
      if (a.type == cgltf_attribute_type_position) pos = a.data;
      if (a.type == cgltf_attribute_type_normal) nrm = a.data;
      if (a.type == cgltf_attribute_type_texcoord && a.index == 0) uv = a.data;
      if (a.type == cgltf_attribute_type_color && a.index == 0) col = a.data;
    }
    if (!pos || pos->count == 0) return;
    Primitive p;
    // Normals go through the cofactor of the upper 3x3, which is the inverse transpose scaled.
    auto m = [&](int r, int c) { return world[c * 4 + r]; };
    const float cof[9] = {
        m(1, 1) * m(2, 2) - m(1, 2) * m(2, 1), m(1, 2) * m(2, 0) - m(1, 0) * m(2, 2), m(1, 0) * m(2, 1) - m(1, 1) * m(2, 0),
        m(0, 2) * m(2, 1) - m(0, 1) * m(2, 2), m(0, 0) * m(2, 2) - m(0, 2) * m(2, 0), m(0, 1) * m(2, 0) - m(0, 0) * m(2, 1),
        m(0, 1) * m(1, 2) - m(0, 2) * m(1, 1), m(0, 2) * m(1, 0) - m(0, 0) * m(1, 2), m(0, 0) * m(1, 1) - m(0, 1) * m(1, 0),
    };
    p.vertices.resize(pos->count);
    for (cgltf_size i = 0; i < pos->count; ++i) {
      Vertex& v = p.vertices[i];
      float x[3] = {0, 0, 0};
      cgltf_accessor_read_float(pos, i, x, 3);
      for (int r = 0; r < 3; ++r) v.pos[r] = m(r, 0) * x[0] + m(r, 1) * x[1] + m(r, 2) * x[2] + m(r, 3);
      float n[3] = {0, 1, 0};
      if (nrm) cgltf_accessor_read_float(nrm, i, n, 3);
      float tn[3];
      for (int r = 0; r < 3; ++r) tn[r] = cof[r * 3 + 0] * n[0] + cof[r * 3 + 1] * n[1] + cof[r * 3 + 2] * n[2];
      const float len = std::sqrt(tn[0] * tn[0] + tn[1] * tn[1] + tn[2] * tn[2]);
      for (int r = 0; r < 3; ++r) v.normal[r] = len > 0 ? tn[r] / len : n[r];
      v.uv[0] = v.uv[1] = 0;
      if (uv) cgltf_accessor_read_float(uv, i, v.uv, 2);
      v.color[0] = v.color[1] = v.color[2] = v.color[3] = 1;
      if (col) cgltf_accessor_read_float(col, i, v.color, cgltf_num_components(col->type));
    }
    if (prim.indices) {
      p.indices.resize(prim.indices->count);
      for (cgltf_size i = 0; i < prim.indices->count; ++i) {
        p.indices[i] = static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, i));
      }
    } else {
      p.indices.resize(pos->count);
      for (cgltf_size i = 0; i < pos->count; ++i) p.indices[i] = static_cast<uint32_t>(i);
    }
    // Whole triangles only, and none that point past the vertices.
    std::vector<uint32_t> kept;
    kept.reserve(p.indices.size());
    for (size_t i = 0; i + 2 < p.indices.size(); i += 3) {
      if (p.indices[i] >= p.vertices.size() || p.indices[i + 1] >= p.vertices.size() ||
          p.indices[i + 2] >= p.vertices.size()) {
        continue;
      }
      kept.insert(kept.end(), {p.indices[i], p.indices[i + 1], p.indices[i + 2]});
    }
    p.indices = std::move(kept);
    if (!nrm) makeFlatNormals(p);
    if (const cgltf_material* mat = prim.material) {
      if (mat->has_pbr_metallic_roughness) {
        const auto& pbr = mat->pbr_metallic_roughness;
        std::copy(pbr.base_color_factor, pbr.base_color_factor + 4, p.base_color.begin());
        if (pbr.base_color_texture.texture) p.image = image(pbr.base_color_texture.texture->image);
      } else if (mat->has_pbr_specular_glossiness) {
        const auto& sg = mat->pbr_specular_glossiness;
        std::copy(sg.diffuse_factor, sg.diffuse_factor + 4, p.base_color.begin());
        if (sg.diffuse_texture.texture) p.image = image(sg.diffuse_texture.texture->image);
      }
    }
    if (!p.indices.empty()) model.primitives.push_back(std::move(p));
  }

  void node(const cgltf_node* n) {
    if (n->mesh) {
      float world[16];
      cgltf_node_transform_world(n, world);
      for (cgltf_size i = 0; i < n->mesh->primitives_count; ++i) primitive(n->mesh->primitives[i], world);
    }
    for (cgltf_size i = 0; i < n->children_count; ++i) node(n->children[i]);
  }
};

bool loadGltf(const std::string& path, Model& out, std::string& error) {
  cgltf_options options{};
  cgltf_data* data = nullptr;
  if (cgltf_parse_file(&options, path.c_str(), &data) != cgltf_result_success) {
    error = "not a glTF file cgltf can read";
    return false;
  }
  if (cgltf_load_buffers(&options, data, path.c_str()) != cgltf_result_success) {
    cgltf_free(data);
    error = "its buffers could not be loaded";
    return false;
  }
  GltfLoader loader{&options, dirOf(path), out, {}};
  const cgltf_scene* scene = data->scene ? data->scene : (data->scenes_count ? &data->scenes[0] : nullptr);
  if (scene) {
    for (cgltf_size i = 0; i < scene->nodes_count; ++i) loader.node(scene->nodes[i]);
  } else {
    for (cgltf_size i = 0; i < data->nodes_count; ++i) {
      if (!data->nodes[i].parent) loader.node(&data->nodes[i]);
    }
  }
  cgltf_free(data);
  return true;
}

// --- OBJ -------------------------------------------------------------------------------------

bool loadObj(const std::string& path, Model& out, std::string& error) {
  tinyobj::ObjReaderConfig config;
  config.triangulate = true;
  config.vertex_color = true;
  config.mtl_search_path = dirOf(path);
  tinyobj::ObjReader reader;
  if (!reader.ParseFromFile(path, config)) {
    error = reader.Error().empty() ? "not an OBJ file tinyobjloader can read" : reader.Error();
    return false;
  }
  const auto& attrib = reader.GetAttrib();
  const auto& materials = reader.GetMaterials();
  std::map<int, Primitive> byMaterial;
  for (const auto& shape : reader.GetShapes()) {
    size_t offset = 0;
    for (size_t f = 0; f < shape.mesh.num_face_vertices.size(); ++f) {
      const size_t count = shape.mesh.num_face_vertices[f];
      const int mat = f < shape.mesh.material_ids.size() ? shape.mesh.material_ids[f] : -1;
      if (count != 3) {
        offset += count;
        continue;
      }
      Primitive& p = byMaterial[mat];
      Vertex v[3];
      bool has_normals = true;
      for (int k = 0; k < 3; ++k) {
        const auto& idx = shape.mesh.indices[offset + k];
        for (int r = 0; r < 3; ++r) v[k].pos[r] = attrib.vertices[3 * idx.vertex_index + r];
        if (idx.normal_index >= 0) {
          for (int r = 0; r < 3; ++r) v[k].normal[r] = attrib.normals[3 * idx.normal_index + r];
        } else {
          has_normals = false;
        }
        v[k].uv[0] = v[k].uv[1] = 0;
        if (idx.texcoord_index >= 0) {
          v[k].uv[0] = attrib.texcoords[2 * idx.texcoord_index];
          v[k].uv[1] = 1.0f - attrib.texcoords[2 * idx.texcoord_index + 1];  // OBJ's v runs up
        }
        v[k].color[3] = 1;
        for (int r = 0; r < 3; ++r) {
          const size_t ci = 3 * static_cast<size_t>(idx.vertex_index) + r;
          v[k].color[r] = ci < attrib.colors.size() ? attrib.colors[ci] : 1.0f;
        }
      }
      if (!has_normals) {
        float n[3];
        faceNormal(v[0].pos, v[1].pos, v[2].pos, n);
        for (auto& x : v) std::memcpy(x.normal, n, sizeof n);
      }
      for (auto& x : v) {
        p.indices.push_back(static_cast<uint32_t>(p.vertices.size()));
        p.vertices.push_back(x);
      }
      offset += 3;
    }
  }
  const std::string dir = dirOf(path);
  std::map<std::string, int> textures;
  for (auto& [mat, p] : byMaterial) {
    if (mat >= 0 && mat < static_cast<int>(materials.size())) {
      const auto& m = materials[mat];
      p.base_color = {m.diffuse[0], m.diffuse[1], m.diffuse[2], m.dissolve};
      if (!m.diffuse_texname.empty()) {
        auto it = textures.find(m.diffuse_texname);
        if (it == textures.end()) {
          Image img;
          int index = -1;
          if (loadImageFile(dir + "/" + m.diffuse_texname, img)) {
            index = static_cast<int>(out.images.size());
            out.images.push_back(std::move(img));
          } else {
            std::fprintf(stderr, "stereo-viewer: texture %s could not be read\n", m.diffuse_texname.c_str());
          }
          it = textures.emplace(m.diffuse_texname, index).first;
        }
        p.image = it->second;
      }
    }
    if (!p.indices.empty()) out.primitives.push_back(std::move(p));
  }
  return true;
}

}  // namespace

bool loadModel(const std::string& path, Model& out, std::string& error) {
  out = Model{};
  const std::string name = lower(path);
  bool ok = false;
  if (name.ends_with(".glb") || name.ends_with(".gltf")) {
    ok = loadGltf(path, out, error);
  } else if (name.ends_with(".obj")) {
    ok = loadObj(path, out, error);
  } else {
    error = "not a .glb, .gltf or .obj file";
    return false;
  }
  if (!ok) return false;
  finish(out);
  if (out.triangles == 0) {
    error = "no triangles in it";
    return false;
  }
  return true;
}

}  // namespace stereo
