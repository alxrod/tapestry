// Copyright 2026 HoloDesk. All rights reserved.
#ifndef HOLODESK_CORE_LAYOUT_WORKSPACE_LAYOUT_H_
#define HOLODESK_CORE_LAYOUT_WORKSPACE_LAYOUT_H_

#include "canvas_core/layout_types.h"

namespace holodesk::canvas {
// Durable browser/provider identities remain opaque to layout algorithms.
// The adapter supplies a context key; pages with different keys cannot stack.
struct PageRecord {
  std::string id, stack_context;
  // Legacy authored geometry, read only during migration. Accepted placement
  // belongs to SavedLayout::layout rather than this adapter observation.
  Bounds bounds;
  bool operator==(const PageRecord&) const = default;
};
struct SavedLayout {
  Layout layout;
  std::map<std::string, Id> window_ids;
  Id next_window_id = 1;
  bool operator==(const SavedLayout&) const = default;
};
// Allocate monotonically, without hashes or array indexes. A failed allocation
// leaves the value unchanged. Undo must retain the accepted allocator watermark.
std::optional<Id> BindWindow(SavedLayout&, const std::string& page_id);
enum class AdmissionPlacement { kStackAtActive, kSeparateCard };
// A new standalone window: kNewWindowWidth x kNewWindowHeight inside the band,
// in the Map view this host shows at the layout's camera. It takes the free
// spot beside existing windows nearest the view's center; a view with no room
// centers it, and admission moves the windows it lands on aside.
Bounds NewWindowBounds(const Layout&, Bounds host, const Policy& = {});
// Native lifecycle observations. These mutate membership without an undo
// checkpoint, surface callbacks or viewport-dependent feasibility decisions.
// A window that joins no stack gets a new card at `standalone`; windows it
// lands on move aside. Placement controls the fallback when there is no opener.
bool AdmitLayoutWindow(Layout&, Id window, Id opener, bool background,
                        Bounds standalone, const Policy& = {},
                        AdmissionPlacement = AdmissionPlacement::kStackAtActive);
void PruneLayoutWindow(Layout&, Id window);
struct LiveLayoutOptions {
  // A pointer-held Map group keeps its position while new owners are nudged.
  Id map_anchor = 0;
  bool activate_new_pages = true;
};
std::optional<Layout> RestoreLiveLayout(Layout checkpoint, const Layout& live,
                                       const Policy& = {},
                                       const LiveLayoutOptions& = {});
std::string ValidateSavedLayout(const SavedLayout&,
                                const std::vector<PageRecord>&,
                                const Policy& = {});
struct LayoutMigration {
  std::optional<SavedLayout> value;
  std::string error;
};
struct PageAdmission {
  // Only an explicitly related open names an opener. Without a live,
  // compatible opener the page gets its own card.
  std::string page, opener;
  bool background = true;
  // Override the active-card fallback only for page, not other observations.
  std::optional<AdmissionPlacement> placement = std::nullopt;
};
// Reconcile native membership without changing surviving bindings or creating
// an undo checkpoint. Only newly admitted standalone cards read PageRecord bounds.
LayoutMigration ReconcileLivePages(SavedLayout, const std::vector<PageRecord>&,
                                   const PageAdmission& = {},
                                   const Policy& = {});
LayoutMigration RestoreSavedLayout(const SavedLayout& checkpoint,
                                   const SavedLayout& live,
                                   const std::vector<PageRecord>&,
                                   const Policy& = {});
// Compensation for a canceled native close restores its reserved identity and
// placement without rolling back unrelated accepted layout changes.
LayoutMigration RestoreSavedWindow(SavedLayout live, const SavedLayout& before,
                                   const std::string& page,
                                   const std::vector<PageRecord>&,
                                   const Policy& = {});
// horizontal_anchor is already in world units, computed at the legacy adapter
// boundary. Short pages grow to the Map minimum height, keeping their width.
// Oversize pages shrink proportionally to the fixed band. Band clamping and
// collision repair then place the cards.
LayoutMigration MigrateLegacyLayout(const std::vector<PageRecord>&,
                                    double horizontal_anchor,
                                    const std::string& active_page,
                                    const Policy& = {});
}  // namespace holodesk::canvas
#endif
