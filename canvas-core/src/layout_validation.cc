#include <functional>
#include <set>

#include "canvas_core/layout_types.h"

namespace holodesk::canvas {
std::string ValidateLayout(const Layout& l,
                           const Policy& policy,
                           bool nonoverlap,
                           const std::vector<Id>& native_windows) {
  if (!std::isfinite(l.camera_x)) return "Map camera must be finite.";
  if (!std::isfinite(l.camera_y) ||
      std::abs(l.camera_y) > kMapVerticalMargin + 1e-6)
    return "Map camera exceeds the five-percent vertical margin.";
  if (policy.max_cards && l.cards.size() > policy.max_cards)
    return "Canvas card capacity exceeded.";
  std::set<Id> cards, windows, nodes, leaves;
  for (const auto& c : l.cards) {
    const auto b = c.bounds;
    if (!c.id || !cards.insert(c.id).second)
      return "Duplicate or missing card identity.";
    const bool native = !c.windows.empty() &&
        std::ranges::find(native_windows, Top(c)) != native_windows.end();
    if (!std::isfinite(b.x) || !std::isfinite(b.y) || !std::isfinite(b.width) ||
        !std::isfinite(b.height) || b.width <= 0 || b.height <= 0 || b.y < 0 ||
        !std::isfinite(b.right()) || !std::isfinite(b.bottom()) ||
        (!native && b.bottom() > kBandHeight + 1e-6))
      return "Card exceeds the fixed vertical band.";
    if (c.windows.empty()) return "Empty stack.";
    for (auto w : c.windows)
      if (!w || !windows.insert(w).second)
        return "Duplicate or missing window identity.";
  }
  if (nonoverlap)
    for (std::size_t i = 0; i < l.cards.size(); ++i)
      for (std::size_t j = i + 1; j < l.cards.size(); ++j)
        if (Intersects(l.cards[i].bounds, l.cards[j].bounds))
          return "Map cards overlap.";
  std::set<Id> dock_ids, children;
  for (const auto& dock : l.map_docks)
    if (!dock.id || cards.contains(dock.id) || !dock_ids.insert(dock.id).second)
      return "Invalid or duplicate Map join identity.";
  for (const auto& dock : l.map_docks) {
    for (Id child : {dock.first, dock.second})
      if ((!cards.contains(child) && !dock_ids.contains(child)) ||
          !children.insert(child).second)
        return "A linked child is missing or belongs to multiple groups.";
    if (dock.attached && dock.attached != dock.first &&
        dock.attached != dock.second)
      return "A join attachment must refer to one of its children.";
  }
  std::set<Id> visiting;
  std::map<Id, Bounds> checked;
  std::string dock_error;
  std::function<Bounds(Id, int)> check_group = [&](Id id, int depth) -> Bounds {
    if (const auto* card = FindCard(l, id)) return card->bounds;
    if (checked.contains(id)) return checked.at(id);
    if (depth > 100 || !visiting.insert(id).second) {
      dock_error = "Linked groups contain a cycle.";
      return {};
    }
    const auto* dock = FindMapDockNode(l, id);
    if (!dock) {
      dock_error = "Missing linked group.";
      return {};
    }
    const auto a = check_group(dock->first, depth + 1),
               b = check_group(dock->second, depth + 1);
    auto near = [](double a, double b) { return std::abs(a - b) < 1e-5; };
    if (dock->axis == Axis::kAcross
            ? !(near(a.right(), b.x) && near(a.y, b.y) &&
                near(a.height, b.height))
            : !(near(a.bottom(), b.y) && near(a.x, b.x) &&
                near(a.width, b.width)))
      dock_error = "Linked branches must share a flush edge and span.";
    Bounds r{std::min(a.x, b.x), std::min(a.y, b.y),
             std::max(a.right(), b.right()) - std::min(a.x, b.x),
             std::max(a.bottom(), b.bottom()) - std::min(a.y, b.y)};
    visiting.erase(id);
    checked[id] = r;
    return r;
  };
  for (const auto& dock : l.map_docks) check_group(dock.id, 0);
  if (!dock_error.empty()) return dock_error;
  if (!l.cards.empty() && !cards.contains(l.active))
    return "Active card no longer exists.";
  std::string error;
  std::function<void(const Tile&, int)> check = [&](const Tile& t, int depth) {
    if (!error.empty()) return;
    if (depth > 100 || !t.id || !nodes.insert(t.id).second) {
      error = "Invalid tile identity or depth.";
      return;
    }
    if (t.leaf()) {
      if (!cards.contains(t.card) || !leaves.insert(t.card).second)
        error = "Duplicate or missing tile card.";
    } else {
      if (t.children.size() != 2 || !std::isfinite(t.ratio) || t.ratio <= 0 ||
          t.ratio >= 1) {
        error = "Invalid split.";
        return;
      }
      check(t.children[0], depth + 1);
      check(t.children[1], depth + 1);
    }
  };
  if (l.tree) check(*l.tree, 0);
  if (l.mode == Mode::kMultitask && !l.tree)
    return "Multitask requires a tile tree.";
  if (l.mode == Mode::kMultitask && !leaves.contains(l.active))
    return "Active multitask card is not in the visible tree.";
  if (l.cards.empty() && l.mode != Mode::kMap)
    return "An empty workspace must use Map.";
  return error;
}
}  // namespace holodesk::canvas
