// Copyright 2026 HoloDesk. All rights reserved.
#include "canvas_core/workspace_layout.h"

#include <functional>
#include <limits>
#include <set>

namespace holodesk::canvas {
namespace {
void SelectVisibleCard(Layout& layout) {
  if (layout.cards.empty()) {
    layout.mode = Mode::kMap;
    layout.active = 0;
    layout.tree.reset();
    return;
  }
  if (!FindCard(layout, layout.active)) layout.active = layout.cards.front().id;
  if (layout.mode == Mode::kMultitask) {
    if (!layout.tree) {
      layout.mode = Mode::kFocus;
    } else if (!FindLeaf(*layout.tree, layout.active)) {
      const Tile* node = &*layout.tree;
      while (!node->leaf()) node = &node->children.front();
      layout.active = node->card;
    }
  }
}
}  // namespace

Bounds NewWindowBounds(const Layout& layout, Bounds host, const Policy& policy) {
  const auto map = AllocateCanvasViewport(host, Mode::kMap).bounds;
  const double scale = MapScale(map);
  const double w = kNewWindowWidth, h = kNewWindowHeight, gap = policy.map_gap;
  const Bounds view{layout.camera_x, 0, scale > 0 ? map.width / scale : 0,
                    kBandHeight};
  const Point center{view.x + view.width / 2, kBandHeight / 2};
  const auto centered = ClampMap({center.x - w / 2, center.y - h / 2, w, h});
  // Candidates sit beside or aligned with an existing window, or centered.
  std::vector<double> xs{centered.x}, ys{centered.y, 0, kBandHeight - h};
  for (const auto& card : layout.cards) {
    const auto& b = card.bounds;
    xs.insert(xs.end(), {b.right() + gap, b.x - gap - w, b.x, b.right() - w});
    ys.insert(ys.end(), {b.bottom() + gap, b.y - gap - h, b.y, b.bottom() - h});
  }
  std::optional<Bounds> best;
  double best_distance = std::numeric_limits<double>::infinity();
  for (double x : xs)
    for (double y : ys) {
      const Bounds r{x, y, w, h};
      if (x < view.x || r.right() > view.right() || y < 0 ||
          r.bottom() > kBandHeight ||
          std::ranges::any_of(layout.cards, [&](const Card& card) {
            return Intersects(r, card.bounds, gap);
          }))
        continue;
      const double distance =
          std::hypot(x + w / 2 - center.x, y + h / 2 - center.y);
      if (distance < best_distance) {
        best = r;
        best_distance = distance;
      }
    }
  return best.value_or(centered);
}

bool AdmitLayoutWindow(Layout& layout, Id window, Id opener, bool background,
                        Bounds standalone, const Policy& policy,
                        AdmissionPlacement placement) {
  if (!window || WindowCard(layout, window)) return false;
  auto* parent = opener ? const_cast<Card*>(WindowCard(layout, opener)) : nullptr;
  if (!parent && layout.mode != Mode::kMap &&
      placement == AdmissionPlacement::kStackAtActive)
    parent = FindCard(layout, layout.active);
  if (parent) {
    const Id card = parent->id;
    if (background) parent->windows.insert(parent->windows.end() - 1, window);
    else {
      parent->windows.push_back(window);
      layout.active = card;
    }
    // A card that now stacks shows edges; keep its neighbours clear of them.
    layout.cards = RepairMapGroups(layout, card, policy.map_gap);
  } else {
    if ((policy.max_cards && layout.cards.size() >= policy.max_cards) ||
        !layout.next_id || layout.next_id == std::numeric_limits<Id>::max())
      return false;
    const Id card = layout.next_id++;
    layout.cards.push_back({card, ClampMap(standalone), {window}});
    layout.cards = RepairMapGroups(layout, card, policy.map_gap);
    if (!background) {
      layout.active = card;
      if (layout.cards.size() == 1 || layout.mode != Mode::kMap) {
        layout.mode = Mode::kFocus;
        layout.camera_y = 0;
      }
    }
  }
  SelectVisibleCard(layout);
  return true;
}

void PruneLayoutWindow(Layout& layout, Id window) {
  const auto* dock = FindMapDock(layout, layout.active);
  Id partner = 0;
  if (dock)
    for (Id member : MapDockMembers(layout, *dock))
      if (member != layout.active) { partner = member; break; }
  for (auto& card : layout.cards) std::erase(card.windows, window);
  for (const auto& card : layout.cards)
    if (card.windows.empty() && layout.tree)
      layout.tree = RemoveLeaf(*layout.tree, card.id);
  std::erase_if(layout.cards, [](const auto& card) { return card.windows.empty(); });
  PruneMapDocks(layout);
  if (!FindCard(layout, layout.active) && FindCard(layout, partner))
    layout.active = partner;
  SelectVisibleCard(layout);
}

std::optional<Layout> RestoreLiveLayout(Layout next, const Layout& live,
                                       const Policy& policy,
                                       const LiveLayoutOptions& options) {
  std::vector<Id> removed;
  for (const auto& card : next.cards)
    for (Id window : card.windows)
      if (!WindowCard(live, window)) removed.push_back(window);
  for (Id window : removed) PruneLayoutWindow(next, window);
  const auto* active = FindCard(live, live.active);
  const Id new_active = options.activate_new_pages && active &&
                                !WindowCard(next, Top(*active))
                            ? Top(*active) : 0;
  next.next_id = std::max(next.next_id, live.next_id);
  for (const auto& current : live.cards) {
    std::vector<Id> missing;
    Card* target = nullptr;
    for (auto it = current.windows.rbegin(); it != current.windows.rend(); ++it) {
      auto* sibling = const_cast<Card*>(WindowCard(next, *it));
      if (sibling && !target) target = sibling;
    }
    for (Id window : current.windows)
      if (!WindowCard(next, window)) missing.push_back(window);
    if (missing.empty()) continue;
    if (!target) {
      const bool reserved = FindCard(next, current.id) ||
                            FindMapDockNode(next, current.id) ||
                            (next.tree && FindTile(*next.tree, current.id));
      if (reserved &&
          (!next.next_id || next.next_id == std::numeric_limits<Id>::max()))
        return {};
      const Id id = reserved ? next.next_id++ : current.id;
      next.cards.push_back({id, current.bounds, std::move(missing)});
    } else {
      for (Id window : missing) {
        // A background open stays behind the checkpoint's chosen top. An
        // observed foreground child remains visible and follows its parent
        // even when undo moves that parent back to a different card.
        if (window == Top(current)) target->windows.push_back(window);
        else target->windows.insert(target->windows.end() - 1, window);
      }
    }
  }
  if (new_active) {
    if (const auto* card = WindowCard(next, new_active)) {
      next.active = card->id;
      if (next.mode == Mode::kMultitask && next.tree &&
          !FindLeaf(*next.tree, card->id)) {
        next.mode = Mode::kFocus;
        next.camera_y = 0;
      }
    }
  }
  SelectVisibleCard(next);
  next.cards = RepairMapGroups(next, options.map_anchor, policy.map_gap);
  return next;
}

std::optional<Id> BindWindow(SavedLayout& saved, const std::string& page) {
  if (page.empty()) return {};
  std::set<Id> reserved;
  for (const auto& [name, id] : saved.window_ids)
    if (name.empty() || !id || id >= saved.next_window_id ||
        !reserved.insert(id).second) return {};
  if (const auto it = saved.window_ids.find(page); it != saved.window_ids.end())
    return it->second;
  if (!saved.next_window_id ||
      saved.next_window_id == std::numeric_limits<Id>::max()) return {};
  const Id id = saved.next_window_id++;
  saved.window_ids.emplace(page, id);
  return id;
}

std::string ValidateSavedLayout(const SavedLayout& saved,
                                const std::vector<PageRecord>& pages,
                                const Policy& policy) {
  if (saved.window_ids.size() != pages.size())
    return "Canvas bindings must cover every workspace page exactly once.";
  const auto& layout = saved.layout;
  if ((layout.mode != Mode::kMap && layout.mode != Mode::kFocus &&
       layout.mode != Mode::kMultitask) ||
      (layout.return_mode != Mode::kFocus &&
       layout.return_mode != Mode::kMultitask))
    return "Invalid canvas mode.";
  if (auto error = ValidateLayout(layout, policy); !error.empty()) return error;
  std::map<Id, std::string> contexts;
  std::set<std::string> names;
  for (const auto& page : pages) {
    const auto it = saved.window_ids.find(page.id);
    if (page.id.empty() || !names.insert(page.id).second ||
        it == saved.window_ids.end() || !it->second ||
        it->second >= saved.next_window_id ||
        !contexts.emplace(it->second, page.stack_context).second)
      return "Invalid, duplicate or unreserved canvas page binding.";
  }
  std::set<Id> seen;
  Id max_node = 0;
  for (const auto& card : layout.cards) {
    if (!std::isfinite(card.bounds.right()) ||
        !std::isfinite(card.bounds.bottom()) ||
        card.bounds.right() <= card.bounds.x ||
        card.bounds.bottom() <= card.bounds.y)
      return "Canvas placement exceeds finite coordinates.";
    max_node = std::max(max_node, card.id);
    std::optional<std::string> context;
    for (Id window : card.windows) {
      const auto it = contexts.find(window);
      if (it == contexts.end() || !seen.insert(window).second)
        return "Canvas stack refers to an unavailable page.";
      if (context && *context != it->second)
        return "Canvas stacks cannot cross browsing or provider contexts.";
      context = it->second;
    }
  }
  if (seen.size() != pages.size())
    return "A workspace page has no canvas placement.";
  if (pages.empty() && layout.active != 0)
    return "An empty canvas cannot retain an active card.";
  for (const auto& dock : layout.map_docks) {
    if (dock.axis != Axis::kAcross && dock.axis != Axis::kDown)
      return "Invalid linked-group axis.";
    max_node = std::max(max_node, dock.id);
  }
  bool invalid_axis = false;
  std::function<void(const Tile&)> visit = [&](const Tile& node) {
    invalid_axis |= node.axis != Axis::kAcross && node.axis != Axis::kDown;
    max_node = std::max(max_node, node.id);
    for (const auto& child : node.children) visit(child);
  };
  if (layout.tree) visit(*layout.tree);
  if (invalid_axis) return "Invalid tile axis.";
  if (!layout.next_id || layout.next_id <= max_node || !saved.next_window_id)
    return "Canvas identity allocation would reuse a reserved identity.";
  return {};
}

LayoutMigration MigrateLegacyLayout(const std::vector<PageRecord>& pages,
                                    double horizontal_anchor,
                                    const std::string& active_page,
                                    const Policy& policy) {
  if (!std::isfinite(horizontal_anchor))
    return {{}, "Legacy canvas anchor must be finite."};
  if (policy.max_cards && pages.size() > policy.max_cards)
    return {{}, "The workspace has too many pages to migrate."};
  SavedLayout saved;
  saved.layout.camera_x = horizontal_anchor;
  for (const auto& page : pages) {
    auto bounds = page.bounds;
    if (page.id.empty() || saved.window_ids.contains(page.id) ||
        !std::isfinite(bounds.x) || !std::isfinite(bounds.y) ||
        !std::isfinite(bounds.width) || !std::isfinite(bounds.height) ||
        !std::isfinite(bounds.right()) || !std::isfinite(bounds.bottom()) ||
        bounds.width < 1 || bounds.height < 1 ||
        bounds.right() <= bounds.x || bounds.bottom() <= bounds.y)
      return {{}, "Legacy page identity or geometry is invalid."};
    if (bounds.height > kBandHeight) {
      bounds.width *= kBandHeight / bounds.height;
      bounds.height = kBandHeight;
    }
    bounds.height = std::max(bounds.height, policy.map_min_height);
    bounds = ClampMap(bounds);
    const auto window = BindWindow(saved, page.id);
    if (!window) return {{}, "Canvas page identity allocation failed."};
    const Id card = saved.layout.next_id++;
    saved.layout.cards.push_back({card, bounds, {*window}});
    if (saved.layout.active == 0 || page.id == active_page)
      saved.layout.active = card;
  }
  saved.layout.cards = RepairMapGroups(saved.layout, saved.layout.active,
                                       policy.map_gap);
  if (auto error = ValidateSavedLayout(saved, pages, policy); !error.empty())
    return {{}, error};
  return {std::move(saved), {}};
}

LayoutMigration ReconcileLivePages(SavedLayout saved,
                                   const std::vector<PageRecord>& pages,
                                   const PageAdmission& admission,
                                   const Policy& policy) {
  std::map<std::string, const PageRecord*> records;
  for (const auto& page : pages)
    if (page.id.empty() || !records.emplace(page.id, &page).second)
      return {{}, "Duplicate or empty live page identity."};
  for (auto it = saved.window_ids.begin(); it != saved.window_ids.end();) {
    if (records.contains(it->first)) { ++it; continue; }
    PruneLayoutWindow(saved.layout, it->second);
    it = saved.window_ids.erase(it);
  }
  for (const auto& page : pages) {
    if (saved.window_ids.contains(page.id)) continue;
    const auto id = BindWindow(saved, page.id);
    if (!id) return {{}, "Canvas page identity allocation failed."};
    Id opener = 0;
    if (page.id == admission.page && records.contains(admission.opener) &&
        records.at(admission.opener)->stack_context == page.stack_context) {
      const auto found = saved.window_ids.find(admission.opener);
      if (found != saved.window_ids.end()) opener = found->second;
    }
    const bool background = page.id != admission.page || admission.background;
    const auto placement = page.id == admission.page && admission.placement
        ? *admission.placement : AdmissionPlacement::kSeparateCard;
    if (!AdmitLayoutWindow(saved.layout, *id, opener, background, page.bounds,
                           policy, placement))
      return {{}, "Canvas card or identity limit reached."};
  }
  if (auto error = ValidateSavedLayout(saved, pages, policy); !error.empty())
    return {{}, error};
  return {std::move(saved), {}};
}

LayoutMigration RestoreSavedLayout(const SavedLayout& checkpoint,
                                   const SavedLayout& live,
                                   const std::vector<PageRecord>& pages,
                                   const Policy& policy) {
  for (const auto& [page, id] : live.window_ids) {
    const auto old = checkpoint.window_ids.find(page);
    if (old != checkpoint.window_ids.end() && old->second != id)
      return {{}, "History cannot replace a live canvas page identity."};
  }
  auto layout = RestoreLiveLayout(checkpoint.layout, live.layout, policy);
  if (!layout) return {{}, "Canvas identity allocation is exhausted."};
  SavedLayout restored = live;
  restored.layout = std::move(*layout);
  if (auto error = ValidateSavedLayout(restored, pages, policy); !error.empty())
    return {{}, error};
  return {std::move(restored), {}};
}

LayoutMigration RestoreSavedWindow(SavedLayout live, const SavedLayout& before,
                                   const std::string& page,
                                   const std::vector<PageRecord>& pages,
                                   const Policy& policy) {
  const auto binding = before.window_ids.find(page);
  if (binding == before.window_ids.end() || live.window_ids.contains(page))
    return {{}, "The pending close has no exclusive retained canvas identity."};
  const Id window = binding->second;
  const auto* original = WindowCard(before.layout, window);
  if (!original || WindowCard(live.layout, window))
    return {{}, "The retained canvas page identity is already in use."};
  // If only membership changed, restore the original linked/split topology as
  // well. Any intervening geometry edit takes the targeted merge path below.
  // This also makes compensation order irrelevant for a multi-page close.
  bool old_members_only = true;
  for (const auto& [name, id] : live.window_ids) {
    const auto old = before.window_ids.find(name);
    old_members_only &= old != before.window_ids.end() && old->second == id;
  }
  if (old_members_only) {
    auto current_pages = pages;
    std::erase_if(current_pages, [&](const auto& record) { return record.id == page; });
    auto removed = ReconcileLivePages(before, current_pages, {}, policy);
    if (removed.value) {
      removed.value->layout.next_id = live.layout.next_id;
      removed.value->next_window_id = live.next_window_id;
      if (*removed.value == live) {
        auto restored = ReconcileLivePages(before, pages, {}, policy);
        if (restored.value) {
          restored.value->layout.next_id = std::max(restored.value->layout.next_id, live.layout.next_id);
          restored.value->next_window_id = std::max(restored.value->next_window_id, live.next_window_id);
        }
        return restored;
      }
    }
  }
  live.next_window_id = std::max(live.next_window_id, before.next_window_id);
  live.window_ids.emplace(page, window);
  Card* target = nullptr;
  for (Id sibling : original->windows)
    if (const auto* current = WindowCard(live.layout, sibling)) {
      target = FindCard(live.layout, current->id);
      break;
    }
  if (target) {
    const auto index = std::find(original->windows.begin(), original->windows.end(), window);
    auto position = target->windows.end();
    for (auto it = index + 1; it != original->windows.end(); ++it) {
      position = std::find(target->windows.begin(), target->windows.end(), *it);
      if (position != target->windows.end()) break;
    }
    target->windows.insert(position, window);
  } else {
    Id card = original->id;
    if (FindCard(live.layout, card) || FindMapDockNode(live.layout, card)) {
      if (!live.layout.next_id || live.layout.next_id == std::numeric_limits<Id>::max())
        return {{}, "Canvas identity allocation is exhausted."};
      card = live.layout.next_id++;
    }
    live.layout.cards.push_back({card, original->bounds, {window}});
    live.layout.next_id = std::max(live.layout.next_id, before.layout.next_id);
    if (live.layout.active == 0) live.layout.active = card;
    live.layout.cards = RepairMapGroups(live.layout, live.layout.active, policy.map_gap);
  }
  if (auto error = ValidateSavedLayout(live, pages, policy); !error.empty())
    return {{}, error};
  return {std::move(live), {}};
}
}  // namespace holodesk::canvas
