// Copyright 2026 HoloDesk. All rights reserved.
#include "canvas_core/scene_layout.h"

namespace holodesk::canvas {
LayoutMigration ProjectDurableLayout(const SavedLayout& scene,
                                     const std::vector<ScenePage>& pages,
                                     const Policy& policy) {
  std::vector<PageRecord> all, durable;
  for (const auto& record : pages) {
    if (record.persistence != PagePersistence::kDurable &&
        record.persistence != PagePersistence::kSessionOnly)
      return {{}, "Invalid canvas page persistence scope."};
    all.push_back(record.page);
    if (record.persistence == PagePersistence::kDurable)
      durable.push_back(record.page);
  }
  if (auto error = ValidateSavedLayout(scene, all, policy); !error.empty())
    return {{}, error};
  return ReconcileLivePages(scene, durable, {}, policy);
}
}  // namespace holodesk::canvas
