// Copyright 2026 HoloDesk. All rights reserved.
#ifndef HOLODESK_CORE_LAYOUT_SCENE_LAYOUT_H_
#define HOLODESK_CORE_LAYOUT_SCENE_LAYOUT_H_

#include "canvas_core/workspace_layout.h"

namespace holodesk::canvas {
enum class PagePersistence { kDurable, kSessionOnly };
struct ScenePage {
  PageRecord page;
  PagePersistence persistence = PagePersistence::kDurable;
};
struct Scene {
  SavedLayout layout;
  // Native observations contain no URL, title, profile owner or renderer data.
  // Accepted bounds here are a read-only projection of layout, not an author.
  std::vector<PageRecord> session_pages;
  bool operator==(const Scene&) const = default;
};
// The accepted scene is the only geometry authority. Persistence writes this
// derived subgraph, never private/runtime page bindings or sampled motion.
// Projection preserves allocator watermarks, prunes unavailable split/link
// branches and selects an available durable page without mutating the scene.
LayoutMigration ProjectDurableLayout(const SavedLayout& scene,
                                     const std::vector<ScenePage>& pages,
                                     const Policy& = {});
}  // namespace holodesk::canvas
#endif
