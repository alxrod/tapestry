#include <functional>
#include <iostream>
#include <limits>
#include <random>
#include <set>
#include <stdexcept>

#include "canvas_core/canvas_engine.h"
#include "canvas_core/map_push.h"
#include "canvas_core/native_surface_readiness.h"
#include "scene_fixture.h"

using namespace holodesk::canvas;
namespace {
int checks = 0, failures = 0;
#define CHECK(...)                                                             \
  do {                                                                         \
    ++checks;                                                                  \
    if (!(__VA_ARGS__)) {                                                      \
      std::cerr << __FILE__ << ":" << __LINE__ << " " << #__VA_ARGS__ << "\n"; \
      ++failures;                                                              \
    }                                                                          \
  } while (false)
bool Near(double a, double b) { return std::abs(a - b) < 1e-5; }
// A gutterless divider reports its empty band on the line itself.
bool ZeroBandAtLine(const Divider& d) {
  return d.gutter == (d.axis == Axis::kAcross
                          ? Bounds{d.line.x, d.line.y, 0, d.line.height}
                          : Bounds{d.line.x, d.line.y, d.line.width, 0});
}
std::set<Id> Windows(const Layout& l) {
  std::set<Id> out;
  for (auto& c : l.cards) out.insert(c.windows.begin(), c.windows.end());
  return out;
}
void Cover(const TileGeometry& g, Bounds v) {
  CHECK(g.feasible);
  double area = 0;
  for (std::size_t i = 0; i < g.panes.size(); ++i) {
    const auto a = g.panes[i].bounds;
    area += a.width * a.height;
    CHECK(a.width > 0 && a.height > 0);
    CHECK(a.x >= v.x - 1e-6 && a.y >= v.y - 1e-6 &&
          a.right() <= v.right() + 1e-6 && a.bottom() <= v.bottom() + 1e-6);
    for (std::size_t j = i + 1; j < g.panes.size(); ++j)
      CHECK(!Intersects(a, g.panes[j].bounds));
  }
  CHECK(Near(area, v.width * v.height));
}
void Geometry() {
  CHECK(kBandHeight == 2905);
  for (auto v : {Bounds{0, 0, 900, 700}, Bounds{25, 72, 1600, 1000}}) {
    auto b = Bounds{-800, 75, 640, 830};
    auto screen = ProjectMap(b, v, -900);
    auto p = ToWorld({screen.x, screen.y}, v, -900);
    CHECK(Near(p.x, b.x) && Near(p.y, b.y));
    CHECK(Near(ProjectMap({0, 0, 100, kBandHeight}, v, 0).height, v.height));
  }
  CHECK(ClampMap({1, -5, 20, 3000}).height == 2905);
  CHECK(ClampMap({1, 2800, 20, 500}).bottom() == 2905);
  auto l = ExampleScene("two-row-desk");
  CHECK(SelectRectangle(l.cards, {0, 0, 1, kBandHeight}).size() == 2);
  CHECK(SelectRectangle(l.cards, {640, 0, 70, kBandHeight}).empty());
  CHECK(SelectionBounds({600, 60}, {800, 890}) ==
        SelectionBounds({800, 890}, {600, 60}));
  CHECK(SelectRectangle(l.cards, {600, 60, 200, 830}) ==
        std::vector<Id>({1, 2}));
  CHECK(SelectRectangle(l.cards, {0, 890, 100, 160}).empty());
  CHECK(SelectRectangle(l.cards, {100, 100, 0, 20}).empty());
  CHECK(SelectRectangle(l.cards, {100, 100, 20, 0}).empty());
}
void MapCardsKeepAVisibleGapWithoutChangingWorldLayout() {
  Policy policy;
  Layout layout;
  layout.cards = {{1, {0, 100, 1000, 830}, {11}},
                  {2, {1020, 100, 1000, 830}, {12}}};
  layout.active = 1;
  const auto before = layout.cards;
  for (double height : {624.0, 764.0}) {
    const Bounds host{18, 92, 1020, height};
    const auto viewport = AllocateCanvasViewport(host, Mode::kMap).bounds;
    const auto placements = LayoutPlacements(layout, viewport, policy);
    CHECK(placements.size() == 2);
    if (placements.size() != 2) continue;
    const auto left = placements[0].bounds;
    const auto right = placements[1].bounds;
    CHECK(Near(right.x - left.right(),
               policy.map_gap * MapScale(viewport) +
                   2 * MapCardInset(before[0].bounds, viewport, policy)));
    CHECK(Near(right.x - left.right(),
               2 * (policy.map_gap * MapScale(viewport) +
                    2 * policy.map_card_inset)));
    CHECK(right.x - left.right() > policy.pane_gutter);
    CHECK(Near(UnprojectMapCard(left, viewport, 0, 0,
                                MapCardInset(before[0].bounds, viewport, policy))
                   .width,
               before[0].bounds.width));
    CanvasEngine engine(layout, policy);
    engine.SetViewport(host, 0);
    const auto shown = engine.Project(1000);
    CHECK(shown.cards.size() == 2);
    if (shown.cards.size() == 2) {
      CHECK(shown.cards[0].bounds == left);
      CHECK(shown.cards[0].hits.title.x == left.x);
      CHECK(shown.cards[0].hits.resize.right() <= left.right() +
            policy.resize_outset);
    }
    CHECK(engine.layout().cards == before);
  }
}
void Collision() {
  std::mt19937 rng(7201);
  for (int n = 1; n <= 40; ++n) {
    Layout l;
    for (int i = 0; i < n; ++i)
      l.cards.push_back({static_cast<Id>(i + 1),
                         {static_cast<double>(rng() % 1000) - 500,
                          static_cast<double>(rng() % 1200),
                          200.0 + rng() % 600, 200.0 + rng() % 600},
                         {static_cast<Id>(i + 1000)}});
    const auto before = l.cards;
    const Id edited = 1;
    const auto desired = ClampMap({0, 0, 500, 2905});
    l.cards = RepairMap(l.cards, edited, desired);
    l.active = 1;
    CHECK(ValidateLayout(l, Policy{}).empty());
    CHECK(l.cards[0].bounds == desired);
    CHECK(RepairMap(l.cards, 0, {}) == l.cards);
    for (std::size_t i = 1; i < l.cards.size(); ++i) {
      CHECK(l.cards[i].bounds.width == before[i].bounds.width);
      CHECK(l.cards[i].bounds.height == before[i].bounds.height);
    }
    CHECK(RepairMap(before, edited, desired) == l.cards);
  }
  Layout coincident;
  for (Id i = 1; i <= 30; ++i)
    coincident.cards.push_back({i, {0, 0, 600, 2905}, {i + 100}});
  coincident.cards = RepairMap(coincident.cards, 1, {0, 0, 600, 2905});
  coincident.active = 1;
  CHECK(ValidateLayout(coincident, Policy{}).empty());
}
void Tiles() {
  Policy policy;
  auto l = ExampleScene("two-row-desk");
  Bounds v{0, 0, 1001, 703};
  Id next = 100;
  auto tree = BuildTiles(l.cards, v, policy, &next);
  CHECK(tree.has_value());
  if (!tree) return;
  for (double scale : {1.0, 1.25, 2.0})
    Cover(PlaceTree(*tree, v, policy, scale), v);
  Id repeated = 100;
  CHECK(BuildTiles(l.cards, v, policy, &repeated) == tree);
  auto before = PlaceTree(*tree, v, policy);
  const Id divider = before.dividers.front().node;
  // The divider pulled to its leading minimum.
  const auto measure = MeasureSplit(*tree, divider, v, policy);
  CHECK(measure);
  if (measure) FindTile(*tree, divider)->ratio = measure->lo / measure->length;
  Cover(PlaceTree(*tree, v, policy), v);
  CHECK(TreeMinimum(*tree, policy).width <= v.width);
  Id small = 100;
  CHECK(!BuildTiles(l.cards, {0, 0, 100, 100}, policy, &small));
  for (int n = 1; n <= 24; ++n) {
    std::vector<Card> cards;
    for (int i = 0; i < n; ++i)
      cards.push_back({static_cast<Id>(i + 1),
                       {i * 600.0, 0, 500, 700},
                       {static_cast<Id>(i + 1000)}});
    Id id = 100;
    auto t = BuildTiles(cards, {0, 0, 1920, 1080}, policy, &id);
    CHECK(t.has_value());
    if (t) Cover(PlaceTree(*t, {0, 0, 1920, 1080}, policy), {0, 0, 1920, 1080});
  }
}
// A tall pane beside two stacked ones: the root splits across, and a nested
// split divides the right side.
Tile GutterTree() {
  return {10, 0, Axis::kAcross, .5,
          {{11, 1, Axis::kAcross, .5, {}},
           {12, 0, Axis::kDown, .5,
            {{13, 2, Axis::kAcross, .5, {}},
             {14, 3, Axis::kAcross, .5, {}}}}}};
}
// Approved November 3, 2026: Multitask panes keep an 8 DIP gutter between
// neighbours and an 8 DIP inset from the working area's edges; the divider's
// hit band is the gutter plus 4 DIP of each pane. Focus stays edge to edge.
void MultitaskGuttersAndDividerBands() {
  Policy p;
  CHECK(p.pane_gutter == 8 && p.pane_inset == 8 && p.divider_hit_outset == 4);
  const Bounds v{0, 0, 1000, 700};
  const Tile tree = GutterTree();
  const auto g = PlaceTree(tree, v, p, 1, MultitaskSpacing(p));
  CHECK(g.feasible && g.panes.size() == 3 && g.dividers.size() == 2);
  if (g.panes.size() != 3 || g.dividers.size() != 2) return;
  // 984 x 684 inside the inset; each split shares its extent less one gutter.
  CHECK(g.panes[0].bounds == Bounds{8, 8, 488, 684});
  CHECK(g.panes[1].bounds == Bounds{504, 8, 488, 338});
  CHECK(g.panes[2].bounds == Bounds{504, 354, 488, 338});
  CHECK(g.dividers[0].gutter == Bounds{496, 8, 8, 684});
  CHECK(g.dividers[0].line == Bounds{500, 8, 0, 684});
  CHECK(g.dividers[0].hit == Bounds{492, 8, 16, 684});
  CHECK(g.dividers[1].gutter == Bounds{504, 346, 488, 8});
  CHECK(g.dividers[1].hit == Bounds{504, 342, 488, 16});
  auto native = p;
  native.pane_bottom_reserve = 3;
  const auto reserved = PlaceTree(tree, v, native, 1, MultitaskSpacing(native));
  CHECK(reserved.feasible && reserved.panes.size() == 3 &&
        reserved.dividers.size() == 2);
  if (reserved.panes.size() == 3 && reserved.dividers.size() == 2) {
    CHECK(reserved.panes.front().bounds == Bounds{8, 8, 488, 681});
    CHECK(reserved.dividers.front().gutter == Bounds{496, 8, 8, 681});
    const auto cue = PlaceStackCue(reserved.panes.back().bounds, 3,
                                   Mode::kMultitask, v, native);
    CHECK(cue.edges == 2 && cue.edge_bounds.back().bottom() == v.bottom() - 5);
  }
  // Minimums add one gutter per split; the inset comes off the host.
  const auto minimum = TreeMinimum(tree, p, p.pane_gutter);
  CHECK(minimum.width == 368 && minimum.height == 248);
  CHECK(TreeMinimum(tree, p).width == 360);
  CHECK(PlaceTree(tree, {0, 0, 384, 264}, p, 1, MultitaskSpacing(p)).feasible);
  CHECK(!PlaceTree(tree, {0, 0, 383, 264}, p, 1, MultitaskSpacing(p)).feasible);
  // The share partition Map projection uses is unchanged.
  Cover(PlaceTree(tree, v, p), v);
  // Device pixels: the split and the far side of its gutter are both on grid.
  const auto scaled = PlaceTree(tree, {.25, 0, 1001, 700}, p, 1.5, MultitaskSpacing(p));
  for (const auto& pane : scaled.panes) {
    CHECK(Near(pane.bounds.x * 1.5, std::round(pane.bounds.x * 1.5)) ||
          Near(pane.bounds.x, 8.25));
    CHECK(Near(pane.bounds.right() * 1.5, std::round(pane.bounds.right() * 1.5)) ||
          Near(pane.bounds.right(), 993.25));
  }

  // The outer inset's corners and the junctions of gutter and inset belong to
  // a pane as well; only points beyond the spacing have no pane.
  const auto placed = PlaceTree(tree, v, p, 1, MultitaskSpacing(p)).panes;
  const auto owner = [&](Point point) {
    const auto* pane = PaneAt(placed, point, p);
    return pane ? pane->card : Id{0};
  };
  CHECK(owner({0, 0}) == 1 && owner({2, 2}) == 1 && owner({0, 699}) == 1);
  CHECK(owner({999, 0}) == 2 && owner({999, 699}) == 3);
  CHECK(owner({500, 1}) != 0 && owner({500, 699}) != 0 && owner({1, 350}) == 1);
  CHECK(owner({-10, -10}) == 0 && owner({1010, 710}) == 0);

  CanvasEngine e(ExampleScene("two-row-desk"));
  e.SetViewport(v, 0);
  e.Perform(Action::kTileAll, 0);
  CHECK(e.layout().mode == Mode::kMultitask);
  const auto view = e.Project(1000);
  CHECK(view.cards.size() == 6 && !view.dividers.empty());
  for (std::size_t i = 0; i < view.cards.size(); ++i) {
    const auto a = view.cards[i].bounds;
    CHECK(a.x >= 8 - 1e-6 && a.y >= 8 - 1e-6 && a.right() <= 992 + 1e-6 &&
          a.bottom() <= 692 + 1e-6);
    for (std::size_t j = i + 1; j < view.cards.size(); ++j)
      CHECK(!Intersects(a, view.cards[j].bounds, p.pane_gutter));
  }
  // Inside the band a divider wins over the pane's title drag.
  const auto divider = view.dividers.front();
  const Point into_pane = divider.axis == Axis::kAcross
      ? Point{divider.gutter.x - 3, divider.gutter.y + 20}
      : Point{divider.gutter.x + 20, divider.gutter.bottom() + 3};
  CHECK(e.PointerDown(into_pane, 1, 1, 1100));
  CHECK(e.gesture().kind == GestureKind::kDivider && e.gesture().node == divider.node);
  e.Cancel(1110);
  const Point beyond = divider.axis == Axis::kAcross
      ? Point{divider.gutter.x - 5, divider.gutter.y + 20}
      : Point{divider.gutter.x + 20, divider.gutter.bottom() + 5};
  CHECK(e.PointerDown(beyond, 1, 1, 1200));
  CHECK(e.gesture().kind != GestureKind::kDivider);
  e.Cancel(1210);
  // A drop in a gutter or the outer inset belongs to the nearest pane.
  const auto edge = view.cards.back().bounds;
  const auto inset_drop = PreviewDrop(e.layout(), view.cards.front().card,
                                      {edge.right() + 4, edge.y + edge.height / 2}, v, p);
  CHECK(inset_drop.card == view.cards.back().card && inset_drop.valid);
  e.Perform(Action::kFocus, 2000);
  CHECK(e.Project(3000).cards.front().bounds == v);
}
// Edge cases of the gutter geometry: hosts smaller than the spacing, device
// scales that leave the gutter and inset between pixels, nested gutters under a
// wider band, and the dividers that report no gutter.
void MultitaskGutterEdgeCases() {
  Policy p;
  const Tile tree = GutterTree();
  const auto spacing = MultitaskSpacing(p);
  // A host smaller than the inset and gutter has no negative extents anywhere.
  for (double scale : {1.0, 1.1, 1.5})
    for (double side : {0.0, 5.0, 10.0, 16.0, 20.0, 40.0, 200.0}) {
      const auto g = PlaceTree(tree, {0, 0, side, side}, p, scale, spacing);
      const double inner = std::max(0.0, side - 2 * p.pane_inset);
      const Bounds area{p.pane_inset, p.pane_inset, inner, inner};
      CHECK(!g.feasible);
      const auto inside = [&](Bounds b) {
        return b.width >= 0 && b.height >= 0 && b.x >= area.x - 1e-9 &&
               b.y >= area.y - 1e-9 && b.right() <= area.right() + 1e-9 &&
               b.bottom() <= area.bottom() + 1e-9;
      };
      for (const auto& pane : g.panes) CHECK(inside(pane.bounds));
      for (const auto& divider : g.dividers) CHECK(inside(divider.gutter));
    }
  // Scales that put the 8 DIP inset and gutter between device pixels keep a
  // tree placeable while it has any room, and at 1.1 even with none: the
  // gutter rounds down rather than push a child under its minimum.
  for (double scale : {1.1, 1.25, 1.3, 1.5, 2.0})
    for (double extra : {0.25, 0.5, 1.0, 3.0}) {
      const auto g = PlaceTree(tree, {0, 0, 384 + extra, 264 + extra}, p, scale, spacing);
      CHECK(g.feasible);
      for (const auto& pane : g.panes)
        CHECK(pane.bounds.width >= 180 - 1e-6 && pane.bounds.height >= 120 - 1e-6);
      for (const auto& divider : g.dividers) {
        const double gutter = divider.axis == Axis::kAcross ? divider.gutter.width
                                                            : divider.gutter.height;
        CHECK(std::abs(gutter - p.pane_gutter) <= 1 / scale + 1e-9);
      }
    }
  // Scale 1.3 is left out: at an exact minimum even the rounded-down gutter
  // cannot fit there. Production places at scale 1, 0.25 DIP of slack fits at
  // every scale, and an infeasible tree falls back to Map with a notice.
  for (double scale : {1.0, 1.1, 1.25, 1.5, 2.0})
    CHECK(PlaceTree(tree, {0, 0, 384, 264}, p, scale, spacing).feasible);

  // A band reaching into a nested gutter does not take its presses.
  auto layout = ExampleScene("two-row-desk");
  layout.cards.resize(3);
  layout.tree = tree;
  layout.next_id = 100;
  layout.mode = Mode::kMultitask;
  layout.active = 1;
  CanvasEngine nested(layout);
  nested.SetViewport({0, 0, 1000, 700}, 0);
  CHECK(nested.layout().mode == Mode::kMultitask);
  const auto shown = nested.Project(10);
  CHECK(shown.dividers.size() == 2);
  if (shown.dividers.size() != 2) return;
  // The root band (492..508) covers the nested gutter's left end (504..).
  CHECK(shown.dividers[0].hit.contains({506, 350}) &&
        shown.dividers[1].gutter.contains({506, 350}));
  CHECK(nested.PointerDown({506, 350}, 1, 1, 100));
  CHECK(nested.gesture().kind == GestureKind::kDivider &&
        nested.gesture().node == 12);
  nested.Cancel(110);
  CHECK(nested.PointerDown({498, 350}, 1, 1, 200));
  CHECK(nested.gesture().kind == GestureKind::kDivider &&
        nested.gesture().node == 10);
  nested.Cancel(210);
}
Layout StackSelectionScene() {
  Layout layout;
  layout.cards = {{1, {100, 100, 640, 830}, {1000, 1001, 1002, 1003}}};
  layout.active = 1;
  return layout;
}
void CheckSelectedLeaves(const Layout& layout, const std::vector<Id>& windows,
                         Bounds viewport, const Policy& policy = {}) {
  CHECK(ValidateLayout(layout, policy).empty());
  CHECK(layout.mode == Mode::kMultitask && layout.tree);
  if (!layout.tree) return;
  const auto geometry = PlaceTree(*layout.tree, viewport, policy);
  Cover(geometry, viewport);
  std::set<Id> shown;
  for (const auto& pane : geometry.panes) {
    const auto* card = FindCard(layout, pane.card);
    CHECK(card && shown.insert(Top(*card)).second);
  }
  CHECK(shown == std::set<Id>(windows.begin(), windows.end()));
  CHECK(geometry.panes.size() == windows.size());
}
void TiledWindowAcceptanceRequiresExactLeafSet() {
  Layout layout;
  layout.mode = Mode::kMultitask;
  layout.cards = {{1, {0, 0, 600, 800}, {1000, 1001}},
                  {2, {700, 0, 600, 800}, {2000}},
                  {3, {1400, 0, 600, 800}, {3000}}};
  layout.active = 1;
  layout.tree = Tile{100, 0, Axis::kAcross, .5,
                     {{101, 1, Axis::kAcross, .5, {}},
                      {102, 2, Axis::kAcross, .5, {}}}};
  const auto before = layout;
  CHECK(MatchesTiledWindows(layout, {1001, 2000}));
  CHECK(MatchesTiledWindows(layout, {2000, 1001}));
  for (const auto& requested : std::vector<std::vector<Id>>{
           {}, {1001}, {0, 2000}, {1001, 1001}, {1000, 2000},
           {1001, 9999}, {1001, 3000}, {1001, 2000, 3000}})
    CHECK(!MatchesTiledWindows(layout, requested));
  for (Mode mode : {Mode::kMap, Mode::kFocus}) {
    auto other = layout;
    other.mode = mode;
    CHECK(!MatchesTiledWindows(other, {1001, 2000}));
  }
  auto other = layout;
  other.tree.reset();
  CHECK(!MatchesTiledWindows(other, {1001, 2000}));
  other = layout;
  other.tree->children[1].card = 9999;
  CHECK(!MatchesTiledWindows(other, {1001, 2000}));
  other = layout;
  other.tree->children[1].card = 1;
  CHECK(!MatchesTiledWindows(other, {1001, 2000}));
  CHECK(!MatchesTiledWindows(other, {1001}));
  other = layout;
  other.cards[1].windows.clear();
  CHECK(!MatchesTiledWindows(other, {1001, 2000}));
  other = layout;
  other.cards[1].windows = {1001};
  CHECK(!MatchesTiledWindows(other, {1001}));
  other = layout;
  other.cards.front().windows = {1001, 1000};
  CHECK(!MatchesTiledWindows(other, {1001, 2000}));
  CHECK(MatchesTiledWindows(other, {1000, 2000}));
  other = layout;
  other.tree = Tile{101, 1, Axis::kAcross, .5, {}};
  CHECK(MatchesTiledWindows(other, {1001}));
  CHECK(!MatchesTiledWindows(other, {1001, 2000}));
  other = layout;
  other.tree->children[1] = Tile{103, 0, Axis::kDown, .5,
      {{102, 2, Axis::kAcross, .5, {}}, {104, 3, Axis::kAcross, .5, {}}}};
  std::vector<Id> requested{1001, 2000, 3000};
  do {
    CHECK(MatchesTiledWindows(other, requested));
  } while (std::next_permutation(requested.begin(), requested.end()));
  CHECK(!MatchesTiledWindows(other, {1001, 2000}));
  CHECK(layout == before);
}
void ExplicitWindowTilingPreservesStacksAndStableIdentities() {
  const Bounds viewport{0, 0, 1600, 1000};
  const auto initial = StackSelectionScene();
  const auto original = initial;
  const std::vector<Id> selected{1001, 1003, 1000};
  const auto tiled = TileSelectedWindows(initial, selected, viewport, {});
  CHECK(initial == original && tiled.value && tiled.error.empty());
  if (!tiled.value) return;
  const auto& layout = *tiled.value;
  CheckSelectedLeaves(layout, selected, viewport);
  CHECK(layout.active == 1);
  CHECK(FindCard(layout, 1)->windows == std::vector<Id>({1002, 1001}));
  CHECK(FindCard(layout, 100)->windows == std::vector<Id>({1003}));
  CHECK(FindCard(layout, 101)->windows == std::vector<Id>({1000}));
  CHECK(layout.next_id == 107);
  CHECK(Windows(layout) == Windows(initial));
  CHECK(layout.cards.front().bounds == initial.cards.front().bounds);
  CHECK(TileSelectedWindows(initial, selected, viewport, {}).value == tiled.value);

  auto pair = initial;
  pair.cards.front().windows = {1000, 1001};
  const auto parent_child = TileSelectedWindows(pair, {1000, 1001}, viewport, {});
  CHECK(parent_child.value);
  if (parent_child.value) {
    CheckSelectedLeaves(*parent_child.value, {1000, 1001}, viewport);
    CHECK(FindCard(*parent_child.value, 1)->windows == std::vector<Id>({1000}));
    CHECK(WindowCard(*parent_child.value, 1001)->id == 100);
    const auto panes = PlaceTree(*parent_child.value->tree, viewport, {}).panes;
    const auto a = std::find_if(panes.begin(), panes.end(),
                               [](const auto& p) { return p.card == 1; });
    const auto b = std::find_if(panes.begin(), panes.end(),
                               [](const auto& p) { return p.card == 100; });
    CHECK(a != panes.end() && b != panes.end() && a->bounds.right() <= b->bounds.x);
  }

  auto mixed = initial;
  mixed.cards.push_back({2, {1400, 100, 600, 830}, {2000, 2001}});
  mixed.cards.push_back({3, {3000, 100, 600, 830}, {3000}});
  const auto members = TileSelectedWindows(mixed, {1001, 2000, 1000}, viewport, {});
  CHECK(members.value);
  if (members.value) {
    CheckSelectedLeaves(*members.value, {1001, 2000, 1000}, viewport);
    CHECK(FindCard(*members.value, 1)->windows == std::vector<Id>({1002, 1003, 1001}));
    CHECK(FindCard(*members.value, 2)->windows == std::vector<Id>({2001, 2000}));
    CHECK(FindCard(*members.value, 3)->windows == mixed.cards.back().windows);
    CHECK(!FindLeaf(*members.value->tree, 3));
    CHECK(Windows(*members.value) == Windows(mixed));
  }
  Policy linked;
  linked.linking_enabled = true;
  auto grouped = ExampleScene("two-row-desk");
  grouped.cards.resize(3);
  CHECK(JoinMapDock(grouped, 1, {2, DropZone::kRight, {}, true}, linked));
  const auto exact = TileSelectedWindows(grouped, {1000, 1002}, viewport, linked);
  CHECK(exact.value);
  if (exact.value) {
    CheckSelectedLeaves(*exact.value, {1000, 1002}, viewport, linked);
    CHECK(!FindLeaf(*exact.value->tree, 2));
    CHECK(Windows(*exact.value) == Windows(grouped));
  }
}
void ExplicitWindowTilingUsesExistingSpatialPartition() {
  const Bounds viewport{0, 0, 2400, 1600};
  Layout layout;
  layout.cards = {{1, {0, 0, 500, 500}, {1000}},
                  {2, {600, 0, 500, 500}, {1001}},
                  {3, {0, 700, 1100, 500}, {1002}}};
  layout.active = 1;
  const auto tiled = TileSelectedWindows(layout, {1002, 1001, 1000}, viewport, {});
  CHECK(tiled.value);
  if (!tiled.value) return;
  CheckSelectedLeaves(*tiled.value, {1002, 1001, 1000}, viewport);
  CHECK(tiled.value->cards == layout.cards);
  Id next = layout.next_id;
  CHECK(tiled.value->tree == BuildWorkspaceTiles(layout, {1, 2, 3}, viewport, {}, &next));
  const auto panes = PlaceTree(*tiled.value->tree, viewport, {}).panes;
  auto bounds = [&](Id id) {
    for (const auto& pane : panes) if (pane.card == id) return pane.bounds;
    CHECK(false);
    return Bounds{};
  };
  CHECK(bounds(1).right() <= bounds(2).x);
  CHECK(bounds(1).bottom() <= bounds(3).y);
  CHECK(bounds(2).bottom() <= bounds(3).y);
  CHECK(bounds(3).width == viewport.width);
}
void ExplicitWindowTilingRejectsWithoutAllocatingOrChangingLayout() {
  const auto initial = StackSelectionScene();
  const Bounds viewport{0, 0, 1600, 1000};
  for (const auto& selected : std::vector<std::vector<Id>>{
           {}, {1000}, {1000, 1000}, {1000, 9999}, {1000, 0}}) {
    const auto result = TileSelectedWindows(initial, selected, viewport, {});
    CHECK(!result.value && !result.error.empty());
  }
  for (const auto small : {Bounds{0, 0, 100, 100}, Bounds{0, 0, 0, 800},
                            Bounds{0, 0, INFINITY, 800}})
    CHECK(!TileSelectedWindows(initial, {1000, 1001}, small, {}).value);
  Policy capped;
  capped.max_cards = 1;
  CHECK(!TileSelectedWindows(initial, {1000, 1001}, viewport, capped).value);
  auto invalid = initial;
  invalid.next_id = 1;
  CHECK(!TileSelectedWindows(invalid, {1000, 1001}, viewport, {}).value);
  invalid = initial;
  invalid.tree = Tile{200, 1, Axis::kAcross, .5, {}};
  CHECK(!TileSelectedWindows(invalid, {1000, 1001}, viewport, {}).value);
  invalid = initial;
  invalid.next_id = std::numeric_limits<Id>::max() - 3;
  CHECK(!TileSelectedWindows(invalid, {1000, 1001}, viewport, {}).value);
  invalid.next_id = std::numeric_limits<Id>::max() - 4;
  const auto boundary = TileSelectedWindows(invalid, {1000, 1001}, viewport, {});
  CHECK(boundary.value && boundary.value->next_id == std::numeric_limits<Id>::max());
  CHECK(initial == StackSelectionScene());
}
void StackTilesChooseAUsableArrangement() {
  const Policy policy;
  const auto row = PlanStackTiles({0, 0, 1000, 400}, 4, policy);
  CHECK(row && !row->grid && row->columns == 4 && row->rows == 1 &&
        Near(row->pane.width, 244) && Near(row->pane.height, 400));
  const auto column = PlanStackTiles({8, 8, 588, 684}, 3, policy);
  CHECK(column && !column->grid && column->columns == 1 && column->rows == 3 &&
        Near(column->pane.height, (684 - 16) / 3.0));
  const auto wide = PlanStackTiles({0, 0, 1000, 400}, 6, policy);
  CHECK(wide && wide->grid && wide->columns == 3 && wide->rows == 2 &&
        Near(wide->pane.width, 328) && Near(wide->pane.height, 196));
  const auto tall = PlanStackTiles({8, 8, 588, 684}, 6, policy);
  CHECK(tall && tall->grid && tall->columns == 2 && tall->rows == 3);
  CHECK(!PlanStackTiles({0, 0, 290, 684}, 10, policy));
  CHECK(!PlanStackTiles({0, 0, 1000, 400}, 1, policy));
  CHECK(!PlanStackTiles({0, 0, INFINITY, 400}, 4, policy));
}
Layout StackTilingMiddlePane() {
  Layout initial;
  initial.cards = {{1, {0, 60, 640, 830}, {101}},
                   {2, {710, 60, 640, 830}, {102, 103}},
                   {3, {1420, 60, 640, 830}, {104}}};
  initial.active = 1;
  initial.mode = Mode::kMultitask;
  initial.next_id = 20;
  initial.tree = Tile{10, 0, Axis::kAcross, .5,
                      {{11, 1, Axis::kAcross, .5, {}},
                       {12, 0, Axis::kAcross, .5,
                        {{13, 2, Axis::kAcross, .5, {}},
                         {14, 3, Axis::kAcross, .5, {}}}}}};
  return initial;
}
void StackTilingChangesOnlyItsOwnLeaf() {
  const Policy policy;
  const Bounds host{0, 0, 1200, 700};
  const Bounds map = AllocateCanvasViewport(host, Mode::kMap).bounds;
  const auto initial = StackTilingMiddlePane();
  const auto original = initial;
  const auto before = PlaceTree(*initial.tree, host, policy, 1, MultitaskSpacing(policy));
  CHECK(before.feasible && before.panes.size() == 3);
  const auto tiled = TileStackInPane(initial, 2, host, policy, map);
  CHECK(tiled.value && tiled.error.empty());
  CHECK(initial == original);
  if (!tiled.value || before.panes.size() != 3) return;
  const auto& layout = *tiled.value;
  CHECK(layout.active == 2 && layout.mode == Mode::kMultitask);
  CHECK(layout.cards.size() == 4 && ValidateLayout(layout, policy).empty());
  const auto* top = FindCard(layout, 2);
  CHECK(top && top->windows == std::vector<Id>{103});
  const auto* detached = WindowCard(layout, 102);
  CHECK(detached && detached->id != 2 && detached->windows == std::vector<Id>{102});
  CHECK(layout.tree);
  if (!layout.tree) return;
  const auto* leading_leaf = FindLeaf(*layout.tree, 2);
  CHECK(leading_leaf && leading_leaf->id == 13);
  for (Id id : {1, 3}) {
    const auto* peer = FindLeaf(*layout.tree, id);
    CHECK(peer && *peer == *FindLeaf(*initial.tree, id));
  }
  const auto after = PlaceTree(*layout.tree, host, policy, 1, MultitaskSpacing(policy));
  CHECK(after.feasible && after.panes.size() == 4);
  if (!detached || after.panes.size() != 4) return;
  CHECK(after.panes[0].card == 1 && after.panes[0].bounds == before.panes[0].bounds);
  CHECK(after.panes[1].card == 2 && after.panes[1].bounds == Bounds{604, 8, 290, 338});
  CHECK(after.panes[2].card == detached->id &&
        after.panes[2].bounds == Bounds{604, 354, 290, 338});
  CHECK(after.panes[3].card == 3 && after.panes[3].bounds == before.panes[2].bounds);

  auto invalid = initial;
  invalid.mode = Mode::kMap;
  CHECK(!TileStackInPane(invalid, 2, host, policy).value);
  CHECK(!TileStackInPane(initial, 1, host, policy).value);
  CHECK(!TileStackInPane(initial, 2, {0, 0, 100, 100}, policy).value);
  CHECK(TileStackInPane(initial, 2, host, policy, Bounds{}).value);
  const auto no_map_room = TileStackInPane(initial, 2, host, policy, Bounds{0, 0, 1200, 1});
  CHECK(no_map_room.value && no_map_room.error.empty());
  auto exact = initial;
  exact.active = 2;
  exact.tree = *FindLeaf(*initial.tree, 2);
  CHECK(PlanStackTiles({8.25, 8, 368, 120}, 2, policy));
  const auto no_pixel_boundary = TileStackInPane(exact, 2, {.25, 0, 384, 136}, policy, map);
  CHECK(!no_pixel_boundary.value && no_pixel_boundary.error == "Too many windows to tile here.");
  invalid = initial;
  invalid.next_id = 14;
  CHECK(!TileStackInPane(invalid, 2, host, policy).value);
  invalid.next_id = std::numeric_limits<Id>::max() - 2;
  CHECK(!TileStackInPane(invalid, 2, host, policy).value);
  invalid.next_id = std::numeric_limits<Id>::max() - 3;
  const auto last = TileStackInPane(invalid, 2, host, policy, map);
  CHECK(last.value && last.value->next_id == std::numeric_limits<Id>::max());
  auto capped = policy;
  capped.max_cards = 3;
  CHECK(!TileStackInPane(initial, 2, host, capped).value);
  auto crowded = initial;
  for (Id id = 110; id < 118; ++id) crowded.cards[1].windows.push_back(id);
  const auto refused = TileStackInPane(crowded, 2, host, policy);
  CHECK(!refused.value && refused.error == "Too many windows to tile here.");
  CHECK(initial == original);
}
void StackTilingFillsTheShortGridRowInWindowOrder() {
  const Policy policy;
  const Bounds host{0, 0, 920, 400};
  const auto plan = PlanStackTiles({8, 8, 904, 384}, 5, policy);
  CHECK(plan && plan->grid && plan->columns == 3 && plan->rows == 2);
  Layout initial;
  initial.cards = {{1, {0, 60, 640, 830}, {101, 102, 103, 104, 105}}};
  initial.active = 1;
  initial.mode = Mode::kMultitask;
  initial.next_id = 20;
  initial.tree = Tile{10, 1, Axis::kAcross, .5, {}};
  const auto tiled = TileStackInPane(initial, 1, host, policy, Bounds{0, 0, 1200, 900});
  CHECK(tiled.value && tiled.value->tree);
  if (!tiled.value || !tiled.value->tree) return;
  const auto panes = PlaceTree(*tiled.value->tree, host, policy, 1, MultitaskSpacing(policy));
  CHECK(panes.feasible && panes.panes.size() == 5);
  if (panes.panes.size() != 5) return;
  const std::vector<Bounds> expected{{8, 8, 296, 188}, {312, 8, 296, 188},
                                    {616, 8, 296, 188}, {8, 204, 448, 188},
                                    {464, 204, 448, 188}};
  for (std::size_t i = 0; i < expected.size(); ++i) {
    const auto& pane = panes.panes[i];
    const auto* card = FindCard(*tiled.value, pane.card);
    CHECK(card && card->windows == std::vector<Id>{105 - i});
    CHECK(pane.bounds == expected[i]);
  }
}
void StackTilingRetriesAGridWhenTheLineCannotSnap() {
  const Policy policy;
  const Bounds host{.25, 0, 760, 400};
  const auto spacing = MultitaskSpacing(policy);
  const auto line = PlanStackTiles({8.25, 8, 744, 384}, 4, policy);
  CHECK(line && !line->grid && line->columns == 4 && line->pane.width == 180);
  const Tile line_tree{30, 0, Axis::kAcross, .5,
      {{31, 0, Axis::kAcross, .5,
        {{32, 1, Axis::kAcross, .5, {}}, {33, 3, Axis::kAcross, .5, {}}}},
       {34, 0, Axis::kAcross, .5,
        {{35, 4, Axis::kAcross, .5, {}}, {36, 5, Axis::kAcross, .5, {}}}}}};
  CHECK(!PlaceTree(line_tree, host, policy, 1, spacing).feasible);

  Layout initial;
  initial.cards = {{1, {100, 60, 640, 830}, {101, 102, 103, 104}},
                   {2, {5000, 60, 640, 830}, {201}}};
  initial.active = 1;
  initial.mode = Mode::kMultitask;
  initial.next_id = 20;
  initial.tree = Tile{10, 1, Axis::kAcross, .5, {}};
  const auto original = initial;
  const auto result = TileStackInPane(initial, 1, host, policy, Bounds{0, 0, 1200, 900});
  CHECK(initial == original);
  CHECK(result.value && result.value->tree && result.error.empty());
  if (!result.value || !result.value->tree) return;
  const auto& layout = *result.value;
  CHECK(layout.next_id == initial.next_id + 9);
  CHECK(ValidateLayout(layout, policy).empty());
  const auto geometry = PlaceTree(*layout.tree, host, policy, 1, spacing);
  CHECK(geometry.feasible && geometry.panes.size() == 4);
  if (geometry.panes.size() != 4) return;
  const auto& panes = geometry.panes;
  CHECK(panes[0].bounds.y == panes[1].bounds.y && panes[2].bounds.y == panes[3].bounds.y);
  CHECK(panes[2].bounds.y == panes[0].bounds.bottom() + policy.pane_gutter);
  CHECK(panes[0].bounds.x == panes[2].bounds.x && panes[1].bounds.x == panes[3].bounds.x);
  const auto* leading = FindCard(layout, panes[0].card);
  const auto* beside = FindCard(layout, panes[1].card);
  const auto* below = FindCard(layout, panes[2].card);
  const auto* peer = FindCard(layout, 2);
  CHECK(leading && leading->id == 1 && leading->windows == std::vector<Id>{104});
  CHECK(peer && *peer == initial.cards[1]);
  if (!leading || !beside || !below) return;
  CHECK(leading->bounds.x == initial.cards[0].bounds.x);
  CHECK(beside->bounds.x >= leading->bounds.right() + policy.map_gap - 1e-6);
  CHECK(below->bounds.y >= leading->bounds.bottom() + policy.map_gap - 1e-6);
}
void StackTilingKeepsItsMultitaskPlanWhenMapCannotPack() {
  const Policy policy;
  const Bounds host{0, 0, 600, 800};
  const Bounds cramped_map{0, 0, 600, 400};
  Layout initial;
  initial.cards = {{1, {100, 60, 640, 830}, {101, 102, 103, 104}}};
  initial.active = 1;
  initial.mode = Mode::kMultitask;
  initial.next_id = 20;
  initial.tree = Tile{10, 1, Axis::kAcross, .5, {}};
  const auto original = initial;
  const auto preferred = TileStackInPane(initial, 1, host, policy,
      AllocateCanvasViewport(host, Mode::kMap).bounds);
  const auto cramped = TileStackInPane(initial, 1, host, policy, cramped_map);
  CHECK(initial == original);
  CHECK(preferred.value && cramped.value && cramped.error.empty());
  if (!preferred.value || !cramped.value) return;
  CHECK(preferred.value->tree == cramped.value->tree);
  CHECK(!MapFromTiles(*cramped.value, initial.cards, host, policy,
                      cramped_map, &*initial.tree));
  const auto panes = PlaceTree(*cramped.value->tree, host, policy, 1,
                               MultitaskSpacing(policy));
  CHECK(panes.feasible && panes.panes.size() == 4);
  CHECK(ValidateLayout(*cramped.value, policy, true).empty());
  CHECK(FindCard(*cramped.value, 1)->bounds == initial.cards[0].bounds);
  for (const auto& card : cramped.value->cards)
    if (card.id != 1)
      CHECK(card.bounds.x >= initial.cards[0].bounds.right() + policy.map_gap);

  const auto even_smaller = TileStackInPane(
      initial, 1, host, policy, Bounds{0, 0, 600, 100});
  CHECK(even_smaller.value && even_smaller.error.empty());
  if (even_smaller.value)
    CHECK(ValidateLayout(*even_smaller.value, policy, true).empty());
  CHECK(initial == original);
}

void StackTilingKeepsUncappedRowsShallow() {
  Policy policy;
  policy.max_cards = 0;
  constexpr std::size_t count = 104;
  const Bounds host{0, 0, 23000, 400};
  Layout initial;
  initial.cards = {{1, {0, 60, 640, 830}, {}}};
  for (std::size_t i = 0; i < count; ++i)
    initial.cards[0].windows.push_back(1000 + i);
  initial.active = 1;
  initial.mode = Mode::kMultitask;
  initial.next_id = 20;
  initial.tree = Tile{10, 1, Axis::kAcross, .5, {}};
  const auto result = TileStackInPane(initial, 1, host, policy, Bounds{0, 0, 1200, 900});
  CHECK(result.value && result.value->tree);
  if (!result.value || !result.value->tree) return;
  const auto& layout = *result.value;
  CHECK(ValidateLayout(layout, policy).empty() && layout.cards.size() == count);
  CHECK(layout.next_id == initial.next_id + 3 * (count - 1));
  const auto placed = PlaceTree(*layout.tree, host, policy, 1, MultitaskSpacing(policy));
  CHECK(placed.feasible && placed.panes.size() == count);
  if (placed.panes.size() != count) return;
  for (std::size_t i = 0; i < count; ++i) {
    const auto& pane = placed.panes[i];
    const auto* card = FindCard(layout, pane.card);
    CHECK(card && card->windows == std::vector<Id>{1000 + count - 1 - i});
    CHECK(pane.bounds.y == policy.pane_inset && pane.bounds.width >= policy.min_width);
    if (i > 0) CHECK(pane.bounds.x == placed.panes[i - 1].bounds.right() + policy.pane_gutter);
  }
}
void StackTileOffersFollowThePaneAndTheCommandUndoesOnce() {
  Policy policy;
  policy.reduced_motion = true;
  const Bounds host{0, 0, 1200, 700};
  const auto initial = StackTilingMiddlePane();
  CanvasEngine engine(initial, policy);
  engine.SetViewport(host, 0);
  const auto panes = [&](double now) {
    std::map<Id, PresentedCard> by_card;
    for (const auto& card : engine.Project(now).cards)
      if (!card.retiring) by_card.emplace(card.card, card);
    return by_card;
  };
  const auto before = panes(0);
  CHECK(before.size() == 3);
  if (before.size() != 3) return;
  const auto offer = before.at(2).tiling;
  CHECK(offer.windows == 2 && offer.tileable && !offer.blocked &&
        offer.reason == TileBlock::kNone);
  CHECK(before.at(1).tiling.windows == 0 && before.at(3).tiling.windows == 0);

  CHECK(engine.PerformForWindow(103, Action::kStackSpread, 100));
  const auto spread = engine.Project(100).stack_spread;
  CHECK(spread && spread->footer ==
        Bounds{spread->bounds.x, spread->bounds.bottom() - 16 - 28,
               spread->bounds.width, 28});
  CHECK(!engine.PerformForWindow(102, Action::kTileStack, 150));
  CHECK(engine.stack_spread_open());
  const auto original = engine.layout();
  CHECK(engine.PerformForWindow(103, Action::kTileStack, 200));
  CHECK(!engine.Project(200).stack_spread && !engine.animating(200));
  const auto after = panes(200);
  const auto* detached = WindowCard(engine.layout(), 102);
  CHECK(detached && detached->id != 2 && after.size() == 4);
  if (!detached || detached->id == 2 || after.size() != 4) return;
  CHECK(after.at(2).window == 103 && after.at(2).bounds == Bounds{604, 8, 290, 338});
  CHECK(after.at(detached->id).bounds == Bounds{604, 354, 290, 338});
  CHECK(after.at(1).bounds == before.at(1).bounds &&
        after.at(3).bounds == before.at(3).bounds);
  CHECK(after.at(2).tiling.windows == 0 && after.at(detached->id).tiling.windows == 0);
  CHECK(ValidateLayout(engine.layout(), policy).empty());

  const auto tiled = engine.layout();
  engine.Perform(Action::kUndo, 300);
  CHECK(engine.layout().cards == original.cards && engine.layout().tree == original.tree);
  CHECK(panes(300).at(2).tiling.tileable);
  const auto restored = engine.layout();
  engine.Perform(Action::kUndo, 400);
  CHECK(engine.layout() == restored);
  engine.Perform(Action::kRedo, 500);
  CHECK(engine.layout().cards == tiled.cards && engine.layout().tree == tiled.tree);

  // The menu can target a non-active stack without a preparatory selection.
  CanvasEngine menu(initial, policy);
  menu.SetViewport(host, 0);
  CHECK(menu.PerformForWindow(103, Action::kTileStack, 100));
  CHECK(menu.layout().active == 2 && menu.layout().cards.size() == 4);
  menu.Perform(Action::kUndo, 200);
  CHECK(menu.layout().active == initial.active && menu.layout().cards == initial.cards);

  CanvasEngine resized(initial, policy);
  resized.SetViewport(host, 0);
  resized.SetViewport({0, 0, 1200, 240}, 100);
  const auto narrow = resized.Project(100);
  const auto blocked = std::ranges::find(narrow.cards, Id{2}, &PresentedCard::card);
  CHECK(blocked != narrow.cards.end() && blocked->tiling.windows == 2 && blocked->tiling.blocked);
  resized.SetViewport(host, 200);
  const auto wide = resized.Project(200);
  const auto ready = std::ranges::find(wide.cards, Id{2}, &PresentedCard::card);
  CHECK(ready != wide.cards.end() && ready->tiling.tileable);

  for (auto mode : {Mode::kMap, Mode::kFocus}) {
    auto scene = initial;
    scene.active = 2;
    scene.mode = mode;
    CanvasEngine other(scene, policy);
    other.SetViewport(host, 0);
    CHECK(other.PerformForWindow(103, Action::kStackSpread, 100));
    const auto shown = other.Project(100);
    CHECK(shown.stack_spread && shown.stack_spread->footer == Bounds{});
    for (const auto& card : shown.cards) CHECK(card.tiling.windows == 0);
  }
}

void BlockedStackTileLeavesTheOpenSpreadAndHistoryIntact() {
  Policy policy;
  policy.reduced_motion = true;
  auto initial = StackTilingMiddlePane();
  for (Id window = 110; window < 118; ++window) initial.cards[1].windows.push_back(window);
  CanvasEngine engine(initial, policy);
  engine.SetViewport({0, 0, 1200, 700}, 0);
  CHECK(engine.PerformForWindow(117, Action::kStackSpread, 100));
  const auto shown = engine.Project(100);
  const auto pane = std::ranges::find(shown.cards, Id{2}, &PresentedCard::card);
  CHECK(pane != shown.cards.end() && pane->tiling.windows == 10 &&
        !pane->tiling.tileable && pane->tiling.blocked &&
        pane->tiling.reason == TileBlock::kTooManyWindows);
  CHECK(shown.stack_spread && shown.stack_spread->footer.height == policy.control_size);
  const auto before = engine.layout();
  const Id generation = engine.motion_plan().generation;
  CHECK(engine.PerformForWindow(117, Action::kTileStack, 200));
  CHECK(engine.notice() == "Too many windows to tile here.");
  CHECK(engine.layout() == before && engine.stack_spread_open() &&
        engine.motion_plan().generation == generation);
  engine.Perform(Action::kUndo, 300);
  CHECK(engine.layout() == before);
}

void ShortPaneTopSplitStartsBelowItsTitleBar() {
  Policy policy;
  policy.min_height = 60;
  const Bounds host{0, 0, 700, 330};
  Layout layout;
  layout.cards = {{1, {0, 60, 640, 830}, {101}},
                  {2, {0, 960, 640, 830}, {102}},
                  {3, {710, 60, 640, 830}, {103}}};
  layout.active = 3;
  layout.mode = Mode::kMultitask;
  layout.next_id = 20;
  layout.tree = Tile{10, 0, Axis::kAcross, .5,
                     {{11, 3, Axis::kAcross, .5, {}},
                      {12, 0, Axis::kDown, .5,
                       {{13, 1, Axis::kAcross, .5, {}},
                        {14, 2, Axis::kAcross, .5, {}}}}}};
  const auto drop = PreviewDrop(layout, 3, {523, 216}, host, policy);
  CHECK(drop.card == 2 && drop.zone == DropZone::kTop && drop.valid &&
        drop.highlight == Bounds{354, 169, 338, 76.5});
  policy.hairline_title_bars = true;
  const auto folded = PreviewDrop(layout, 3, {523, 181}, host, policy);
  CHECK(folded.zone == DropZone::kTop && folded.valid);
  const auto moving = PreviewDrop(layout, 3, {523, 181}, host, policy, {}, {}, {{2, .5}});
  CHECK(moving.zone == DropZone::kStack && moving.highlight.height == 20);
}

void PullingAStackMemberKeepsTheTargetAcrossTheGutter() {
  const Bounds viewport{0, 0, 1200, 700};
  Layout layout;
  layout.cards = {{1, {0, 60, 640, 830}, {101, 105}},
                  {2, {710, 60, 640, 830}, {102}},
                  {3, {1420, 60, 640, 830}, {104}}};
  layout.active = 1;
  layout.mode = Mode::kMultitask;
  layout.next_id = 20;
  layout.tree = Tile{10, 0, Axis::kAcross, .5,
                     {{11, 1, Axis::kAcross, .5, {}},
                      {12, 0, Axis::kAcross, .5,
                       {{13, 2, Axis::kAcross, .5, {}},
                        {14, 3, Axis::kAcross, .5, {}}}}}};
  Policy policy;
  policy.reduced_motion = true;
  const auto stack = PreviewStackDrop(layout, 1, 101, {950, 20}, viewport, policy);
  CHECK(stack.valid && stack.card == 3 && stack.zone == DropZone::kStack &&
        stack.highlight == Bounds{902, 8, 290, 40});
  const auto centre = PreviewDrop(layout, 1, {749, 350}, viewport, policy);
  CHECK(centre.valid && centre.card == 2 && centre.zone == DropZone::kCenter);
  const auto held = PreviewDrop(layout, 1, {898, 300}, viewport, policy, centre);
  CHECK(held.valid && held.card == centre.card && held.zone == centre.zone &&
        held.highlight == centre.highlight);
  const Point gutter{898, 300};
  const auto member_held =
      PreviewStackDrop(layout, 1, 101, gutter, viewport, policy, {}, stack);
  CHECK(member_held.valid && member_held.card == stack.card &&
        member_held.zone == stack.zone && member_held.highlight == stack.highlight);
  const auto fresh = PreviewStackDrop(layout, 1, 101, {900, 300}, viewport, policy);
  CHECK(fresh.valid && fresh.card == 3);
  auto constrained = policy;
  constrained.min_width = 294;
  const auto panes = LayoutPlacements(layout, viewport, constrained);
  const auto narrow = std::ranges::find(panes, Id{3}, &Placement::card);
  CHECK(narrow != panes.end());
  if (narrow == panes.end()) return;
  const auto edge = narrow->bounds;
  const Point near_left{edge.x + 1, edge.y + edge.height * .4};
  auto cannot_split_across = layout;
  CHECK(!DetachStackWindow(cannot_split_across, 1, 101,
                          {3, DropZone::kLeft, edge, true}, viewport, constrained));
  CHECK(cannot_split_across == layout);
  const auto feasible_side =
      PreviewStackDrop(layout, 1, 101, near_left, viewport, constrained);
  CHECK(feasible_side.valid && feasible_side.card == 3 &&
        feasible_side.zone == DropZone::kTop);

  const StackContexts different{{101, "work"}, {105, "work"},
                                {102, "home"}, {104, "home"}};
  const auto hidden = PreviewStackDrop(layout, 1, 101, gutter, viewport, policy,
                                       {}, stack, different);
  CHECK(!hidden.valid && hidden.card == 3 && hidden.zone == DropZone::kStack);
  CHECK(!PreviewStackDrop(layout, 1, 101, gutter, viewport, policy,
                         {}, hidden, different).valid);
  const auto fallback = PreviewStackDrop(layout, 1, 101, {950, 20}, viewport,
                                         policy, {}, {}, different);
  CHECK(fallback.valid && fallback.zone == DropZone::kTop);
  auto rejected = layout;
  CHECK(!DetachStackWindow(rejected, 1, 101, stack, viewport, policy, {}, different));
  CHECK(rejected == layout);
  CHECK(!StackWindowOnto(rejected, 2, 102, 3, policy));
  CHECK(!StackWindowOnto(rejected, 1, 101, 1, policy));

  auto hairline = policy;
  hairline.hairline_title_bars = true;
  CHECK(PreviewStackDrop(layout, 1, 101, {950, 12}, viewport, hairline)
            .highlight.height == 8);
  CHECK(PreviewStackDrop(layout, 1, 101, {950, 20}, viewport, hairline)
            .zone == DropZone::kTop);
  const auto bar_open = PreviewStackDrop(layout, 1, 101, {950, 20}, viewport,
                                         hairline, {}, {}, {}, {{3, 1}});
  CHECK(bar_open.valid && bar_open.zone == DropZone::kStack &&
        bar_open.highlight == stack.highlight);

  auto map = layout;
  map.mode = Mode::kMap;
  map.tree.reset();
  const auto title = MotionHitRegions(
      ProjectMapCard(FindCard(map, 2)->bounds, viewport, map.camera_x,
                     map.camera_y,
                     MapCardInset(FindCard(map, 2)->bounds, viewport, policy)),
      Mode::kMap, policy).title;
  const Point bar{title.x + title.width / 2, title.y + title.height / 2};
  const auto onto_map = PreviewStackDrop(map, 1, 101, bar, viewport, policy);
  CHECK(onto_map.valid && onto_map.card == 2 && onto_map.zone == DropZone::kStack &&
        onto_map.highlight == title);
  auto map_dropped = map;
  CHECK(DetachStackWindow(map_dropped, 1, 101, onto_map, viewport, policy));
  CHECK(FindCard(map_dropped, 2)->windows == std::vector<Id>({102, 101}));
  for (const auto& card : map.cards)
    CHECK(FindCard(map_dropped, card.id)->bounds == card.bounds);
  CHECK(PreviewStackDrop(map, 1, 101, bar, viewport, policy, {}, {}, different)
            .zone == DropZone::kNone);

  policy.reduced_motion = false;
  CanvasEngine engine(layout, policy);
  engine.SetViewport(viewport, 0);
  CHECK(engine.PerformForWindow(105, Action::kStackSpread, 100));
  const auto spread = engine.Project(400).stack_spread;
  CHECK(spread.has_value());
  if (!spread) return;
  const auto member = std::ranges::find(spread->members, Id{101}, &SpreadMember::window);
  CHECK(member != spread->members.end() && member->bounds.height > 0);
  if (member == spread->members.end() || member->bounds.height <= 0) return;
  const Point grip{member->bounds.x + 200, member->bounds.y + member->bounds.height / 2};
  CHECK(engine.PointerDown(grip, 1, 1, 500));
  CHECK(engine.gesture().kind == GestureKind::kStackDrag);
  engine.PointerMove({950, 20}, 520);
  CHECK(engine.gesture().drop.valid && engine.gesture().drop.zone == DropZone::kStack);
  engine.PointerMove(gutter, 540);
  CHECK(engine.gesture().drop.valid && engine.gesture().drop.card == 3);
  engine.PointerUp(gutter, 1, 560);
  const auto& committed = engine.layout();
  CHECK(committed.tree == layout.tree && committed.active == 3 &&
        committed.next_id == layout.next_id);
  CHECK(FindCard(committed, 1)->windows == std::vector<Id>({105}));
  CHECK(FindCard(committed, 3)->windows == std::vector<Id>({104, 101}));
  CHECK(FindCard(committed, 2)->bounds == FindCard(layout, 2)->bounds);
  CHECK(engine.motion_plan().reason == MotionReason::kStack);
  for (double t = 560; t <= 560 + policy.motion_ms; t += 5)
    CHECK(ValidatePresentedFrame(engine.motion_plan(), engine.Present(t)));
  engine.Perform(Action::kUndo, 1000);
  CHECK(engine.layout() == layout);
}

// A mode endpoint can be the last installed pane geometry long after a title
// bar moves on its own. Its old timestamp cannot change what that frame drew.
void HairlineHitsKeepTheBarThatWasActuallyDrawn() {
  auto layout = StackTilingMiddlePane();
  layout.mode = Mode::kMap;
  layout.tree.reset();
  Policy policy;
  policy.hairline_title_bars = true;
  CanvasEngine engine(layout, policy);
  engine.SetViewport({0, 0, 1200, 700}, 0);
  engine.Perform(Action::kTileAll, 100);
  CHECK(engine.layout().mode == Mode::kMultitask);
  engine.Tick(400);
  const auto endpoint = engine.Present(400);
  CHECK(!endpoint.animating && engine.ObservePresentation(endpoint));
  const auto initial = engine.ProjectFrame(endpoint);
  CHECK(!initial.cards.empty());
  if (initial.cards.empty()) return;
  const auto id = initial.cards.front().card;
  const auto tab = initial.cards.front().hairline.tab;
  const Point pointer{tab.x + tab.width / 2, tab.y + tab.height / 2};
  CHECK(tab.width > 0 && tab.height > 0);
  engine.PointerMove(pointer, 500);
  engine.Tick(900);
  const auto open = engine.Present(900);
  CHECK(!open.animating);
  CHECK(!DiffMotionFrames(endpoint, open).empty());

  engine.PointerLeave(910);
  engine.Tick(1500);
  const auto current = engine.Project(1500);
  const auto current_card = std::ranges::find(current.cards, id, &PresentedCard::card);
  CHECK(current_card != current.cards.end() && current_card->hairline.tab == tab);
  const auto earlier = engine.ProjectFrame(endpoint);
  const auto earlier_card = std::ranges::find(earlier.cards, id, &PresentedCard::card);
  CHECK(earlier_card != earlier.cards.end() && earlier_card->hairline.tab == tab);
  const auto earlier_open = engine.ProjectFrame(open);
  const auto earlier_open_card =
      std::ranges::find(earlier_open.cards, id, &PresentedCard::card);
  CHECK(earlier_open_card != earlier_open.cards.end() &&
        earlier_open_card->hairline.open && earlier_open_card->hairline.tab == Bounds{});
  CHECK(engine.PointerDown(pointer, 1, 1, 1600));
  CHECK(engine.gesture().kind == GestureKind::kTileDrag);
}

void HairlineIntentAndMotionKeepThePageAndTabStable() {
  const Bounds host{0, 0, 1200, 700};
  auto layout = StackTilingMiddlePane();
  Policy policy;
  policy.hairline_title_bars = true;
  CanvasEngine engine(layout, policy);
  engine.SetViewport(host, 0);
  const auto card = [&](Id id, double now) {
    const auto frame = engine.Project(now);
    const auto found = std::ranges::find(frame.cards, id, &PresentedCard::card);
    CHECK(found != frame.cards.end());
    return found != frame.cards.end() ? *found : PresentedCard{};
  };
  const auto folded = card(2, 0);
  CHECK(folded.hairline.shown && !folded.hairline.open && folded.hairline.drop == 0);
  CHECK(folded.hairline.bar == Bounds{604, -32, 290, 40});
  CHECK(folded.hairline.strip == Bounds{604, 8, 290, 8});
  CHECK(folded.hairline.tab == Bounds{676, 9, 32, 24});
  CHECK(folded.hits.title == folded.hairline.strip && folded.hits.stack == Bounds{});
  CHECK(folded.hits.content == Bounds{604, 16, 290, 676});
  CHECK(folded.content_extent == Bounds{0, 0, 290, 676});
  const auto applied_folded = engine.Present(0);
  CHECK(engine.CanHoldHairlinePose(applied_folded, 0));

  engine.PointerMove({690, 25}, 100);
  CHECK(engine.animating(179) && !card(2, 179).hairline.open);
  CHECK(!engine.CanHoldHairlinePose(applied_folded, 179));
  CHECK(!engine.CanHoldHairlinePose(engine.Present(200), 200));
  const auto opening = card(2, 180);
  CHECK(opening.hairline.open && opening.hairline.drop == 0);
  CHECK(opening.hairline.tab == folded.hairline.tab && opening.hits.stack == Bounds{});
  const auto dropping = card(2, 200);
  CHECK(dropping.hairline.drop > 0 && dropping.hairline.drop < .625);
  CHECK(dropping.hairline.tab == folded.hairline.tab);
  const auto overshoot = card(2, 320);
  CHECK(overshoot.hairline.drop > 1);
  CHECK(overshoot.hairline.bar.y > folded.bounds.y);
  CHECK(overshoot.hairline.tab == Bounds{});
  CHECK(overshoot.hits.content == folded.hits.content);
  const auto open = card(2, 400);
  CHECK(open.hairline.drop == 1 && open.hairline.tab == Bounds{});
  CHECK(open.hairline.bar == Bounds{604, 8, 290, 40} && open.hits.stack.width > 0);
  CHECK(open.hits.content == folded.hits.content && open.content_extent == folded.content_extent);
  CHECK(!card(1, 400).hairline.open);
  const auto applied_open = engine.Present(400);
  CHECK(engine.CanHoldHairlinePose(applied_open, 400));
  CHECK(!engine.CanHoldHairlinePose(applied_folded, 400));

  engine.FocusPane(103, 405);
  engine.PointerLeave(410);
  engine.OpenWindowMenu(103, 420);
  engine.FocusPane(0, 430);
  CHECK(card(2, 800).hairline.open);
  engine.OpenWindowMenu(0, 800);
  CHECK(card(2, 1099).hairline.open && engine.animating(1099));
  CHECK(!engine.CanHoldHairlinePose(applied_open, 1099));
  CHECK(!card(2, 1100).hairline.open && card(2, 1100).hairline.drop == 1);
  CHECK(card(2, 1100).hits.stack == Bounds{});
  CHECK(card(2, 1220).hairline.tab == folded.hairline.tab);
  CHECK(card(2, 1220).content_extent == folded.content_extent);

  CHECK(engine.PointerDown({690, 25}, 1, 1, 1300));
  CHECK(engine.gesture().kind == GestureKind::kTileDrag);
  engine.PointerMove({1030, 25}, 1310);
  CHECK(engine.gesture().drop.zone == DropZone::kTop);
  engine.Tick(1610);
  CHECK(engine.gesture().drop.zone == DropZone::kStack);
  CHECK(engine.gesture().drop.highlight.height == 40);
  engine.Cancel(1620);
  engine.Deactivate(1630);

  policy.reduced_motion = true;
  CanvasEngine reduced(layout, policy);
  reduced.SetViewport(host, 0);
  reduced.FocusPane(103, 10);
  CHECK(reduced.Project(89).cards[1].hairline.drop == 0);
  CHECK(reduced.Project(90).cards[1].hairline.drop == 1);
  reduced.FocusPane(0, 100);
  CHECK(reduced.Project(399).cards[1].hairline.drop == 1);
  CHECK(reduced.Project(400).cards[1].hairline.drop == 0);
  reduced.Perform(Action::kMap, 500);
  for (const auto& pane : reduced.Project(500).cards) CHECK(!pane.hairline.shown);
}

void AcceptedMembershipRefreshesTheStackTileOffer() {
  Policy policy;
  policy.reduced_motion = true;
  auto accepted = StackTilingMiddlePane();
  CanvasEngine engine(accepted, policy);
  engine.SetViewport({0, 0, 1200, 700}, 0);
  CHECK(engine.PerformForWindow(103, Action::kStackSpread, 100));

  const auto offer = [&](double now) {
    const auto frame = engine.Project(now);
    const auto pane = std::ranges::find(frame.cards, Id{2}, &PresentedCard::card);
    return pane == frame.cards.end() ? StackTiling{} : pane->tiling;
  };
  CHECK(offer(100).tileable);
  constexpr Id maximum = std::numeric_limits<Id>::max();
  accepted.next_id = maximum - 3;
  CHECK(engine.ObserveMembership(accepted, 200));
  CHECK(offer(200).tileable);

  ++accepted.next_id;
  CHECK(engine.ObserveMembership(accepted, 300));
  const auto exhausted = offer(300);
  CHECK(exhausted.windows == 2 && !exhausted.tileable && exhausted.blocked);
  CHECK(engine.stack_spread_open());
  const auto before = engine.layout();
  CHECK(before.next_id == accepted.next_id);
  CHECK(engine.PerformForWindow(103, Action::kTileStack, 400));
  CHECK(engine.layout() == before && engine.stack_spread_open());
}

void ExplicitWindowTilingEngineFailureHistoryAndInterruption() {
  const Bounds viewport{0, 0, 1600, 1000};
  auto initial = StackSelectionScene();
  initial.cards.push_back({2, {1400, 100, 600, 830}, {2000}});
  CanvasEngine engine(initial);
  engine.SetViewport(viewport, 0);
  const auto pane = engine.Project(10).cards.front();
  const Point start{pane.hits.title.x + 10, pane.hits.title.y + 10};
  engine.PointerDown(start, 1, 1, 10);
  engine.PointerMove({start.x + 30, start.y + 10}, 20);
  const auto before = engine.layout();
  const auto surfaces = engine.surface_policy().surfaces();
  const auto motion = engine.motion_plan();
  const auto frame = engine.Present(25);
  const auto gesture = engine.gesture();
  CHECK(!engine.TileWindows({1000, 1000}, 25));
  CHECK(engine.layout() == before && engine.surface_policy().surfaces() == surfaces);
  CHECK(engine.gesture().kind == gesture.kind && engine.gesture().current.x == gesture.current.x);
  CHECK(engine.motion_plan().generation == motion.generation);
  CHECK(engine.motion_plan().start_ms == motion.start_ms);
  CHECK(engine.motion_plan().duration_ms == motion.duration_ms);
  CHECK(DiffMotionFrames(engine.Present(25), frame).empty());
  CHECK(engine.TileWindows({1000, 1001}, 30));
  CheckSelectedLeaves(engine.layout(), {1000, 1001}, viewport);
  engine.Perform(Action::kUndo, 1000);
  CHECK(engine.layout().mode == initial.mode);
  CHECK(engine.layout().cards == initial.cards);
  CHECK(!engine.layout().tree);
  const auto restored = engine.layout();
  engine.Perform(Action::kUndo, 1100);
  CHECK(engine.layout() == restored);  // One successful selection, one checkpoint.
  engine.Perform(Action::kRedo, 1200);
  CheckSelectedLeaves(engine.layout(), {1000, 1001}, viewport);

  Policy waiting;
  waiting.wait_for_surfaces = true;
  CanvasEngine cramped(initial, waiting);
  cramped.SetViewport(viewport, 0);
  CHECK(cramped.TileWindows({1000, 1001}, 10));
  cramped.SetViewport({0, 0, 100, 100}, 20);
  auto control = cramped;
  const auto prior_layout = cramped.layout();
  const auto prior_surfaces = cramped.surface_policy().surfaces();
  const auto prior_frame = cramped.Present(25);
  const auto prior_motion = cramped.motion_plan();
  CHECK(!cramped.TileWindows({1000, 1001}, 25));
  CHECK(cramped.layout() == prior_layout);
  CHECK(cramped.surface_policy().surfaces() == prior_surfaces);
  CHECK(cramped.motion_plan().generation == prior_motion.generation);
  CHECK(cramped.motion_plan().start_ms == prior_motion.start_ms);
  CHECK(cramped.motion_plan().duration_ms == prior_motion.duration_ms);
  CHECK(DiffMotionFrames(cramped.Present(25), prior_frame).empty());
  cramped.Perform(Action::kUndo, 1000);
  control.Perform(Action::kUndo, 1000);
  CHECK(cramped.layout() == control.layout());
  cramped.Perform(Action::kRedo, 1200);
  control.Perform(Action::kRedo, 1200);
  CHECK(cramped.layout() == control.layout());

  CanvasEngine moving(initial);
  moving.SetViewport(viewport, 0);
  moving.Perform(Action::kFocus, 10);
  const auto shown = moving.Present(80);
  CHECK(shown.animating && moving.ObservePresentation(shown));
  CHECK(moving.TileWindows({1003, 2000}, 100));
  const auto interrupted = moving.Present(100);
  for (const auto& old : shown.samples) {
    if (old.window != 1003 || old.role != MotionRole::kPane) continue;
    const auto found = std::find_if(interrupted.samples.begin(), interrupted.samples.end(),
        [&](const auto& sample) { return sample.window == old.window && sample.role == old.role; });
    CHECK(found != interrupted.samples.end() && found->bounds == old.bounds);
  }
  CheckSelectedLeaves(moving.layout(), {1003, 2000}, viewport);
  Policy reduced;
  reduced.reduced_motion = true;
  CanvasEngine instant(initial, reduced, HistoryOwner::kWorkspace);
  instant.SetViewport(viewport, 0);
  CHECK(instant.TileWindows({1000, 1001}, 10));
  CHECK(!instant.Present(10).animating && !instant.Present(10).waiting);
  CHECK(instant.TakeEffects().empty());
  instant.Perform(Action::kUndo, 20);
  const auto effects = instant.TakeEffects();
  CHECK(effects.size() == 1 && effects.front().kind == EffectKind::kUndo);
}
void SpatialTiling() {
  Policy p;
  const Bounds viewport{0, 0, 2400, 1600};
  std::mt19937 random(731);
  auto check = [&](const std::vector<Card>& cards) {
    Id next = 100;
    auto tree = BuildTiles(cards, viewport, p, &next);
    CHECK(tree.has_value());
    if (!tree) return;
    const auto geometry = PlaceTree(*tree, viewport, p);
    Cover(geometry, viewport);
    for (const auto& a : cards)
      for (const auto& b : cards) {
        if (a.id == b.id) continue;
        const auto x =
            std::find_if(geometry.panes.begin(), geometry.panes.end(),
                         [&](const auto& q) { return q.card == a.id; })
                ->bounds;
        const auto y =
            std::find_if(geometry.panes.begin(), geometry.panes.end(),
                         [&](const auto& q) { return q.card == b.id; })
                ->bounds;
        if (a.bounds.right() <= b.bounds.x && a.bounds.y < b.bounds.bottom() &&
            b.bounds.y < a.bounds.bottom())
          CHECK(x.right() <= y.x + 1e-6);
        if (a.bounds.bottom() <= b.bounds.y && a.bounds.x < b.bounds.right() &&
            b.bounds.x < a.bounds.right())
          CHECK(x.bottom() <= y.y + 1e-6);
      }
    auto shuffled = cards;
    std::shuffle(shuffled.begin(), shuffled.end(), random);
    Id again = 100;
    CHECK(BuildTiles(shuffled, viewport, p, &again) == tree);
  };
  // A tall left window must stay left of both small right windows even when
  // area/aspect scores strongly favor placing it across the top of a grid.
  check({{1, {0, 0, 900, 2200}, {1000}},
         {2, {1000, 0, 500, 600}, {1001}},
         {3, {1000, 700, 500, 600}, {1002}}});
  for (int seed = 0; seed < 64; ++seed) {
    std::vector<Card> cards;
    for (int row = 0; row < 3; ++row)
      for (int col = 0; col < 3; ++col) {
        Id id = row * 3 + col + 1;
        cards.push_back({id,
                         {col * 1000.0, row * 950.0, 360.0 + random() % 540,
                          600.0 + random() % 250},
                         {1000 + id}});
      }
    check(cards);
  }
  // Enter through the actual selection reducer as well as the pure builder.
  auto l = ExampleScene("two-row-desk");
  l.cards[0].bounds.width = 400;
  l.cards[1].bounds.height = 650;
  CanvasEngine e(l);
  e.SetViewport(viewport, 0);
  e.PointerDown({1, 1}, 1, 1, 1000);
  e.PointerUp({2399, 1599}, 1, 1100);
  CHECK(e.layout().mode == Mode::kMultitask);
  CHECK(e.layout().cards == l.cards);
  check(l.cards);
}
void SpanningTiling() {
  // Reproduce the screenshot: three staggered upper cards, then a wide lower
  // card offset to the right of the leftmost card. Empty diagonal space must
  // not turn the upper-left card into a full-height sidebar.
  const std::vector<Card> cards = {{1, {0, 0, 640, 830}, {1000, 10000, 10001}},
                                   {6, {1120, 140, 640, 830}, {1005}},
                                   {5, {2920, 200, 640, 830}, {1004}},
                                   {2, {900, 1050, 2000, 1370}, {1001}}};
  Policy p;
  for (Bounds viewport : {Bounds{18, 92, 1244, 864}, Bounds{0, 0, 1920, 1080},
                          Bounds{0, 0, 900, 1200}}) {
    Id next = 100;
    const auto tree = BuildTiles(cards, viewport, p, &next);
    CHECK(tree.has_value());
    if (!tree) continue;
    const auto geometry = PlaceTree(*tree, viewport, p);
    Cover(geometry, viewport);
    auto find = [&](Id id) {
      return std::find_if(geometry.panes.begin(), geometry.panes.end(),
                          [id](const auto& pane) { return pane.card == id; })
          ->bounds;
    };
    const auto bottom = find(2);
    CHECK(Near(bottom.x, viewport.x));
    CHECK(Near(bottom.width, viewport.width));
    CHECK(Near(bottom.bottom(), viewport.bottom()));
    for (Id upper : {Id{1}, Id{6}, Id{5}}) {
      CHECK(Near(find(upper).y, viewport.y));
      CHECK(Near(find(upper).bottom(), bottom.y));
      CHECK(find(upper).height < viewport.height);
    }
    CHECK(find(1).right() <= find(6).x + 1e-6);
    CHECK(find(6).right() <= find(5).x + 1e-6);
    double total = 0;
    for (const auto& c : cards) total += c.bounds.width * c.bounds.height;
    CHECK(std::abs(bottom.width * bottom.height /
                       (viewport.width * viewport.height) -
                   cards.back().bounds.width * cards.back().bounds.height /
                       total) < .12);
  }
  // The same intent holds for a wide upper panel and tall left/right panels.
  // Reflecting or rotating the scene must not introduce a preferred direction.
  for (bool flip_x : {false, true})
    for (bool flip_y : {false, true})
      for (bool transpose : {false, true}) {
        auto transformed = cards;
        for (auto& c : transformed) {
          if (flip_x) c.bounds.x = 3560 - c.bounds.right();
          if (flip_y) c.bounds.y = 2420 - c.bounds.bottom();
          c.bounds.x *= .7;
          c.bounds.y *= .7;
          c.bounds.width *= .7;
          c.bounds.height *= .7;
          if (transpose) {
            std::swap(c.bounds.x, c.bounds.y);
            std::swap(c.bounds.width, c.bounds.height);
          }
        }
        const Bounds viewport{0, 0, 1800, 1200};
        Id next = 100;
        const auto tree = BuildTiles(transformed, viewport, p, &next);
        CHECK(tree.has_value());
        if (!tree) continue;
        const auto geometry = PlaceTree(*tree, viewport, p);
        Cover(geometry, viewport);
        const auto span =
            std::find_if(geometry.panes.begin(), geometry.panes.end(),
                         [](const auto& pane) { return pane.card == 2; })
                ->bounds;
        CHECK(
            transpose
                ? Near(span.y, viewport.y) && Near(span.height, viewport.height)
                : Near(span.x, viewport.x) && Near(span.width, viewport.width));
      }
}
void Edits() {
  const Bounds v{0, 0, 1200, 800};
  Policy p;
  for (auto zone :
       {DropZone::kLeft, DropZone::kRight, DropZone::kTop, DropZone::kBottom}) {
    auto l = ExampleScene("parent-with-children");
    Id next = 100;
    l.tree = BuildTiles(l.cards, v, p, &next);
    l.next_id = next;
    l.mode = Mode::kMultitask;
    const auto ids = Windows(l);
    const auto underlying = l.cards[0].windows[l.cards[0].windows.size() - 2];
    CHECK(SplitTop(l, 1, 2, zone, v, p));
    CHECK(Windows(l) == ids);
    CHECK(Top(*FindCard(l, 1)) == underlying);
    CHECK(ValidateLayout(l, p).empty());
    Cover(PlaceTree(*l.tree, v, p), v);
  }
  auto l = ExampleScene("parent-with-children");
  Id next = 100;
  l.tree = BuildTiles(l.cards, v, p, &next);
  l.next_id = next;
  const auto ids = Windows(l);
  const auto first = Top(l.cards[0]), second = Top(l.cards[1]);
  CHECK(SwapStacks(l, 1, 2));
  CHECK(Top(l.cards[0]) == second && Top(l.cards[1]) == first);
  CHECK(Windows(l) == ids);
  CHECK(!SwapStacks(l, 1, 1));
  auto geometry = PlaceTree(*l.tree, v, p);
  auto target = geometry.panes[1];
  const auto drop = PreviewDrop(l, geometry.panes[0].card,
                                {target.bounds.x + target.bounds.width / 2,
                                 target.bounds.y + target.bounds.height / 2},
                                v, p);
  CHECK(drop.valid && drop.zone == DropZone::kCenter);
}
void CheckMirrored(const Layout& working, Bounds viewport,
                   const std::vector<Card>& cards,
                   const Layout* resize_reference = nullptr,
                   Axis resized_axis = Axis::kAcross) {
  auto mapped = working;
  mapped.cards = cards;
  CHECK(ValidateLayout(mapped, Policy{}).empty());
  CHECK(Windows(mapped) == Windows(working));
  const auto panes = PlaceTree(*working.tree, viewport, Policy{}).panes;
  std::vector<Card> members;
  for (const auto& pane : panes)
    members.push_back(*FindCard(mapped, pane.card));
  const auto gap = MapSpacing(members, 20);
  for (const auto& a : panes) {
    const auto x = FindCard(mapped, a.card)->bounds;
    CHECK(x.width * MapScale(viewport) >= 72);
    CHECK(x.width + 1e-5 >= Policy{}.map_min_width);
    CHECK(x.height + 1e-5 >= Policy{}.map_min_height);
    CHECK(x.height <= MapMaxCardHeight(Policy{}) + 1e-5);
    if (resize_reference) {
      const auto original = FindCard(*resize_reference, a.card)->bounds;
      if (resized_axis == Axis::kAcross) {
        CHECK(x.y == original.y && x.height == original.height);
      } else {
        CHECK(x.x == original.x && x.width == original.width);
      }
      CHECK(x.width <= x.height * kMapResizeMaxAspect + 1e-5);
    } else {
      CHECK(x.width / x.height + 1e-5 >= kMapProjectedMinAspect);
      CHECK(x.width / x.height <= kMapProjectedMaxAspect + 1e-5);
    }
    CHECK(x.height * MapScale(viewport) + 1e-5 >=
          MapTitleHeight(x.width * MapScale(viewport), Policy{}) + 24);
    CHECK(FindCard(mapped, a.card)->windows ==
          FindCard(working, a.card)->windows);
    for (const auto& b : panes) {
      if (a.card == b.card) continue;
      const auto y = FindCard(mapped, b.card)->bounds;
      if (a.bounds.right() <= b.bounds.x + 1e-6 &&
          x.y < y.bottom() && y.y < x.bottom())
        CHECK(x.right() + 20 <= y.x + 1e-5);
      if (a.bounds.bottom() <= b.bounds.y + 1e-6 &&
          x.x < y.right() && y.x < x.right())
        CHECK(x.bottom() + 20 <= y.y + 1e-5);
    }
  }
  std::function<Bounds(const Tile&)> check_pack = [&](const Tile& tile) -> Bounds {
    if (tile.leaf()) return FindCard(mapped, tile.card)->bounds;
    const Bounds a = check_pack(tile.children[0]);
    const Bounds b = check_pack(tile.children[1]);
    if (tile.axis == Axis::kAcross) {
      CHECK(Near(a.right() + gap.width, b.x));
      CHECK(Near(a.y, b.y) && Near(a.height, b.height));
    } else {
      CHECK(Near(a.bottom() + gap.height, b.y));
      CHECK(Near(a.x, b.x) && Near(a.width, b.width));
    }
    return {std::min(a.x, b.x), std::min(a.y, b.y),
            std::max(a.right(), b.right()) - std::min(a.x, b.x),
            std::max(a.bottom(), b.bottom()) - std::min(a.y, b.y)};
  };
  if (!resize_reference) check_pack(*working.tree);
}
Layout TwoPaneWorkspace() {
  Layout l;
  l.cards = {{1, {0, 0, 640, 830}, {101}}, {2, {700, 0, 640, 830}, {102}}};
  l.active = 1;
  l.mode = Mode::kMultitask;
  l.next_id = 20;
  l.tree = Tile{10, 0, Axis::kAcross, .5,
                {{11, 1, Axis::kAcross, .5, {}}, {12, 2, Axis::kAcross, .5, {}}}};
  return l;
}
void MapPackingCannotBlockMultitaskDividers() {
  Policy policy;
  policy.map_min_height = 1000;
  const Bounds host{0, 0, 1000, 900};
  Layout original;
  for (Id id = 1; id <= 4; ++id)
    original.cards.push_back({id, {double((id - 1) * 1100), 0, 640, 1000},
                              {id + 100}});
  original.active = 1;
  original.mode = Mode::kMultitask;
  original.next_id = 20;
  original.tree = Tile{10, 0, Axis::kDown, .5,
      {{11, 0, Axis::kDown, .5,
        {{12, 1, Axis::kAcross, .5, {}}, {13, 2, Axis::kAcross, .5, {}}}},
       {14, 0, Axis::kDown, .5,
        {{15, 3, Axis::kAcross, .5, {}}, {16, 4, Axis::kAcross, .5, {}}}}}};
  CHECK(ValidateLayout(original, policy, true).empty());
  auto changed = original;
  FindTile(*changed.tree, 10)->ratio = .55;
  CHECK(MapFromTiles(changed, original.cards, host, policy,
                      AllocateCanvasViewport(host, Mode::kMap).bounds,
                      &*original.tree));

  CanvasEngine keys(original, policy);
  keys.SetViewport(host, 0);
  CHECK(keys.MoveDividerByKeyboard(10, policy.divider_key_step, 1000));
  CHECK(FindTile(*keys.layout().tree, 10)->ratio != .5);
  const auto accepted = keys.layout().cards;
  for (const auto& card : accepted) {
    const auto old = FindCard(original, card.id)->bounds;
    CHECK(card.bounds.x == old.x && card.bounds.width == old.width);
    CHECK(card.bounds.height <= MapMaxCardHeight(policy) + 1e-6);
  }
  CHECK(keys.notice().empty());
  keys.Perform(Action::kMap, 1400);
  CHECK(keys.layout().mode == Mode::kMap);
  CHECK(ValidateLayout(keys.layout(), policy, true).empty());
  CHECK(keys.layout().cards == accepted);

  CanvasEngine pointer(original, policy);
  pointer.SetViewport(host, 0);
  const auto divider = pointer.Project(1000).dividers.front();
  const Point grip{divider.hit.x + divider.hit.width / 2,
                   divider.hit.y + divider.hit.height / 2};
  CHECK(pointer.PointerDown(grip, 1, 1, 1000));
  pointer.PointerMove({grip.x, grip.y + 60}, 1010);
  pointer.PointerUp({grip.x, grip.y + 60}, 1, 1020);
  CHECK(FindTile(*pointer.layout().tree, 10)->ratio != .5);
  for (const auto& card : pointer.layout().cards) {
    const auto old = FindCard(original, card.id)->bounds;
    CHECK(card.bounds.x == old.x && card.bounds.width == old.width);
    CHECK(card.bounds.height <= MapMaxCardHeight(policy) + 1e-6);
  }
  CHECK(pointer.notice().empty());
  pointer.Perform(Action::kMap, 1400);
  CHECK(pointer.layout().mode == Mode::kMap);
  CHECK(ValidateLayout(pointer.layout(), policy, true).empty());
}
// Approved November 3, 2026: dividers snap to thirds and halves, release onto
// a 24 DIP grid, equalize on double-click and move by keyboard; a dragged or
// focused divider reports its extents and detents.
void DividerDetentsReleaseGridAndKeyboard() {
  Policy p;
  CHECK(p.divider_snap_distance == 12 && p.divider_release_grid == 24 &&
        p.divider_key_step == 24 && p.divider_key_large_step == 96);
  const Bounds v{0, 0, 1000, 700};
  const auto l = TwoPaneWorkspace();
  const auto split = MeasureSplit(*l.tree, 10, v, p);
  CHECK(split && split->origin == 8 && split->length == 976 && split->gutter == 8 &&
        split->lo == 180 && split->hi == 796 && split->leading == 488);
  if (!split) return;
  const double third = 976.0 / 3;
  const auto detents = SplitDetents(*split, .5);
  CHECK(detents.size() == 3);
  if (detents.size() == 3) {
    // Positions are the gutter centers the placed split would have: 333 and
    // 659 are the third and two thirds on the whole-pixel grid, plus 4.
    CHECK(detents[0].position == 337 && !detents[0].active);
    CHECK(detents[1].position == 500 && detents[1].active);
    CHECK(detents[2].position == 663 && !detents[2].active);
  }
  double held = 0;
  CHECK(Near(SnapDivider(*split, third + 11, held, p), third) && held == 1.0 / 3);
  CHECK(Near(SnapDivider(*split, third - 12, held, p), third) && held == 1.0 / 3);
  CHECK(SnapDivider(*split, third + 13, held, p) == third + 13 && held == 0);
  CHECK(SnapDivider(*split, 100, held, p) == 180 && held == 0);
  CHECK(SettleDivider(*split, 413, p) == 408);
  CHECK(SettleDivider(*split, 790, p) == 792);
  CHECK(SettleDivider(*split, 170, p) == 180);
  // A narrow split offers only the detents its minimums allow.
  const auto narrow = MeasureSplit(*l.tree, 10, {0, 0, 560, 700}, p);
  CHECK(narrow && SplitDetents(*narrow).size() == 1 &&
        SplitDetents(*narrow).front().fraction == .5);

  CanvasEngine e(l);
  e.SetViewport(v, 0);
  const auto divider = e.Project(1000).dividers.front();
  CHECK(divider.gutter == Bounds{496, 8, 8, 684});
  // The press keeps its offset: 2 DIP left of the gutter's center line.
  const Point grab{498, 300};
  CHECK(e.PointerDown(grab, 1, 1, 1000));
  e.PointerMove({338, 300}, 1010);
  auto readout = e.Project(1010).divider_readout;
  CHECK(readout && readout->dragging && readout->node == 10 &&
        readout->axis == Axis::kAcross);
  if (readout) {
    CHECK(readout->leading == 325 && readout->trailing == 651);
    CHECK(readout->divider == Bounds{333, 8, 8, 684});
    CHECK(readout->detents.size() == 3 && readout->detents[0].active);
    // The held detent's mark sits on the dragged gutter's center line.
    if (!readout->detents.empty())
      CHECK(readout->detents[0].position ==
            readout->divider.x + readout->divider.width / 2);
  }
  e.PointerMove({398, 300}, 1020);
  readout = e.Project(1020).divider_readout;
  CHECK(readout && readout->leading == 388 &&
        std::none_of(readout->detents.begin(), readout->detents.end(),
                     [](const auto& d) { return d.active; }));
  // Released off a detent, the leading pane rounds to the 24 DIP grid.
  e.PointerUp({403, 300}, 1, 1030);
  CHECK(Near(FindTile(*e.layout().tree, 10)->ratio, 384.0 / 976));
  CHECK(!e.Project(1300).divider_readout);
  CheckMirrored(e.layout(), v, e.layout().cards, &l);
  e.Perform(Action::kUndo, 1400);
  CHECK(FindTile(*e.layout().tree, 10)->ratio == .5);
  // Released on a detent, it stays there exactly.
  CHECK(e.PointerDown(grab, 1, 1, 2000));
  e.PointerMove({660, 300}, 2010);
  e.PointerUp({660, 300}, 1, 2020);
  CHECK(FindTile(*e.layout().tree, 10)->ratio == 2.0 / 3);
  // Escape cancels a drag.
  CHECK(e.PointerDown({662, 300}, 1, 1, 2500));
  e.PointerMove({760, 300}, 2510);
  e.Cancel(2520);
  CHECK(FindTile(*e.layout().tree, 10)->ratio == 2.0 / 3);
  // A double-click shares the split equally, as one undoable edit.
  const Point line{662, 300};
  CHECK(e.PointerDown(line, 1, 1, 3000));
  e.PointerUp(line, 1, 3010);
  CHECK(e.PointerDown(line, 1, 2, 3020));
  CHECK(e.gesture().kind == GestureKind::kIdle);
  CHECK(FindTile(*e.layout().tree, 10)->ratio == .5);
  CheckMirrored(e.layout(), v, e.layout().cards, &l);
  e.Perform(Action::kUndo, 3300);
  CHECK(FindTile(*e.layout().tree, 10)->ratio == 2.0 / 3);
  e.Perform(Action::kRedo, 3600);
  // Keyboard focus reports a readout without dragging; arrows move 24 or 96.
  const auto leading = [&](double time) {
    const auto shown = e.Project(time).divider_readout;
    CHECK(shown);
    return shown ? shown->leading : -1.0;
  };
  e.FocusDivider(10);
  readout = e.Project(4000).divider_readout;
  CHECK(readout && !readout->dragging && readout->leading == 488);
  CHECK(e.MoveDividerByKeyboard(10, p.divider_key_step, 4000));
  CHECK(leading(4300) == 512);
  CHECK(e.MoveDividerByKeyboard(10, -p.divider_key_large_step, 4400));
  CHECK(leading(4700) == 416);
  CHECK(e.MoveDividerByKeyboard(10, -1000, 4800));
  CHECK(leading(5100) == 180);
  CheckMirrored(e.layout(), v, e.layout().cards, &l);
  e.Perform(Action::kUndo, 5200);
  CHECK(leading(5500) == 416);
  CHECK(!e.MoveDividerByKeyboard(11, 24, 5600));
  e.FocusDivider(0);
  CHECK(!e.Project(6000).divider_readout);
}
// GutterTree's three panes: root 10 divides across, nested 12 divides down.
Layout ThreePaneWorkspace() {
  Layout l;
  l.cards = {{1, {0, 0, 640, 830}, {101}},
             {2, {700, 0, 640, 830}, {102}},
             {3, {1400, 0, 640, 830}, {103}}};
  l.active = 1;
  l.mode = Mode::kMultitask;
  l.next_id = 20;
  l.tree = GutterTree();
  return l;
}
// A nested vertical split measures, snaps, settles and moves within its own
// side of the workspace, not the whole working area.
void NestedVerticalDividerUsesItsOwnSplit() {
  Policy p;
  const Bounds v{0, 0, 1000, 700};
  const Layout l = ThreePaneWorkspace();
  const auto split = MeasureSplit(*l.tree, 12, v, p);
  CHECK(split && split->axis == Axis::kDown && split->origin == 8 &&
        split->length == 676 && split->lo == 120 && split->hi == 556 &&
        split->leading == 338);
  if (!split) return;
  const auto detents = SplitDetents(*split, 1.0 / 3);
  CHECK(detents.size() == 3 && detents[0].active && detents[1].position == 350);
  CanvasEngine e(l);
  e.SetViewport(v, 0);
  const auto divider = e.Project(1000).dividers.back();
  CHECK(divider.node == 12 && divider.gutter == Bounds{504, 346, 488, 8});
  // The press is 4 DIP above the center line; a pointer at 244 puts the line
  // at 248, within the snap distance of a third.
  CHECK(e.PointerDown({700, 346}, 1, 1, 1000));
  e.PointerMove({700, 244}, 1010);
  auto readout = e.Project(1010).divider_readout;
  CHECK(readout && readout->axis == Axis::kDown && readout->dragging &&
        readout->detents.size() == 3 && readout->detents[0].active);
  if (readout) CHECK(readout->leading == 225 && readout->trailing == 451);
  e.PointerMove({700, 304}, 1020);
  e.PointerUp({700, 304}, 1, 1030);
  CHECK(Near(FindTile(*e.layout().tree, 12)->ratio, 288.0 / 676));
  CHECK(FindTile(*e.layout().tree, 10)->ratio == .5);
  CHECK(e.MoveDividerByKeyboard(12, p.divider_key_large_step, 2000));
  CHECK(Near(FindTile(*e.layout().tree, 12)->ratio, 384.0 / 676));
  CHECK(e.MoveDividerByKeyboard(12, 1000, 2400));
  const auto limit = e.Project(3000).divider_readout;
  CHECK(limit && limit->leading == 556);
}
// The host counts a press within its double-click interval as the second of a
// double-click even when the first click dragged. Only a click that released
// without moving, on the same divider, pairs with it.
void DoubleClickNeedsAnUnmovedFirstClickOnTheSameDivider() {
  const Bounds v{0, 0, 1000, 700};
  CanvasEngine e(TwoPaneWorkspace());
  e.SetViewport(v, 0);
  CHECK(e.PointerDown({500, 300}, 1, 1, 1000));
  e.PointerMove({520, 300}, 1020);
  e.PointerUp({520, 300}, 1, 1040);
  const double dragged = FindTile(*e.layout().tree, 10)->ratio;
  CHECK(dragged != .5);
  CHECK(e.PointerDown({516, 300}, 1, 2, 1300));
  CHECK(e.gesture().kind == GestureKind::kDivider);
  CHECK(FindTile(*e.layout().tree, 10)->ratio == dragged);
  e.Cancel(1310);
  // Only the drag was an undoable edit.
  e.Perform(Action::kUndo, 1600);
  CHECK(FindTile(*e.layout().tree, 10)->ratio == .5);

  // An unmoved click on one divider does not pair with a press on another.
  CanvasEngine three(ThreePaneWorkspace());
  three.SetViewport(v, 0);
  CHECK(three.PointerDown({500, 300}, 1, 1, 1000));
  three.PointerUp({500, 300}, 1, 1010);
  CHECK(three.PointerDown({700, 350}, 1, 2, 1100));
  CHECK(three.gesture().kind == GestureKind::kDivider && three.gesture().node == 12);
  CHECK(FindTile(*three.layout().tree, 12)->ratio == .5);
  three.Cancel(1110);
  // Nor does a click survive a press elsewhere in between.
  CHECK(three.PointerDown({500, 300}, 1, 1, 2000));
  three.PointerUp({500, 300}, 1, 2010);
  CHECK(three.PointerDown({200, 300}, 1, 1, 2100));
  three.PointerUp({200, 300}, 1, 2110);
  CHECK(three.PointerDown({500, 300}, 1, 2, 2200));
  CHECK(three.gesture().kind == GestureKind::kDivider);
  three.Cancel(2210);
}
// A key step pressed while the previous one is still settling adds to the
// committed position, not the presented one; the readout's extents are the
// committed ones while its divider rectangle is where the gutter is drawn.
void KeyStepsDuringASettleAddUp() {
  Policy p;
  const Bounds v{0, 0, 1000, 700};
  const auto reference = TwoPaneWorkspace();
  CanvasEngine e(reference);
  e.SetViewport(v, 0);
  e.FocusDivider(10);
  CHECK(e.MoveDividerByKeyboard(10, p.divider_key_step, 1000));
  CHECK(e.MoveDividerByKeyboard(10, p.divider_key_step, 1060));
  CHECK(Near(FindTile(*e.layout().tree, 10)->ratio, 536.0 / 976));
  auto readout = e.Project(1100).divider_readout;
  CHECK(readout && readout->leading == 536 && readout->trailing == 440);
  if (readout) CHECK(readout->divider.x > 496 && readout->divider.x < 544);
  readout = e.Project(1400).divider_readout;
  CHECK(readout && readout->leading == 536 && readout->divider.x == 544);
  CheckMirrored(e.layout(), v, e.layout().cards, &reference);
  // Each press is its own undo step, back to committed positions.
  e.Perform(Action::kUndo, 1500);
  CHECK(Near(FindTile(*e.layout().tree, 10)->ratio, 512.0 / 976));
  e.Perform(Action::kUndo, 2000);
  CHECK(FindTile(*e.layout().tree, 10)->ratio == .5);
  // At a limit a press changes nothing: the settle keeps running and no edit
  // is recorded.
  CanvasEngine limit(TwoPaneWorkspace());
  limit.SetViewport(v, 0);
  CHECK(limit.MoveDividerByKeyboard(10, -1000, 1000));
  CHECK(limit.MoveDividerByKeyboard(10, -p.divider_key_step, 1060));
  CHECK(limit.Present(1100).animating);
  limit.Perform(Action::kUndo, 1500);
  CHECK(FindTile(*limit.layout().tree, 10)->ratio == .5);
}
// The snap distance is exact: a pointer 12 DIP from a detent snaps and keeps
// snapping, and one farther does not. With a length divisible by three the
// detents fall on whole DIPs, where a compiler that fuses
// `extent - fraction * length` into one rounding disagrees with one that does
// not. The layout library is built without contraction.
void SnapBoundariesDoNotDependOnFusedArithmetic() {
  Policy p;
  const SplitMeasure split{Axis::kAcross, 8, 600, 8, 180, 420, 300};
  for (const auto& [fraction, position] :
       {std::pair{1.0 / 3, 200.0}, std::pair{2.0 / 3, 400.0}})
    for (const double offset : {-12.0, 12.0}) {
      double held = 0;
      SnapDivider(split, position + offset, held, p);
      CHECK(held == fraction);
      held = fraction;
      SnapDivider(split, position + offset, held, p);
      CHECK(held == fraction);
      held = fraction;
      SnapDivider(split, position + offset * 13 / 12, held, p);
      CHECK(held == 0);
      held = 0;
      SnapDivider(split, position + offset * 13 / 12, held, p);
      CHECK(held == 0);
    }
}
// Detents are offered only where both sides' subtree minimums allow them: a
// side that is itself a split needs two panes and a gutter.
void DetentsRespectSubtreeMinimums() {
  Policy p;
  const Bounds v{0, 0, 1000, 700};
  Layout l = ThreePaneWorkspace();
  l.tree = Tile{10, 0, Axis::kAcross, .5,
                {{11, 1, Axis::kAcross, .5, {}},
                 {12, 0, Axis::kAcross, .5,
                  {{13, 2, Axis::kAcross, .5, {}},
                   {14, 3, Axis::kAcross, .5, {}}}}}};
  const auto split = MeasureSplit(*l.tree, 10, v, p);
  CHECK(split && split->lo == 180 && split->hi == 976 - 368);
  if (!split) return;
  // The trailing side needs 368 DIP, so two thirds (650.67) is not offered.
  const auto detents = SplitDetents(*split);
  CHECK(detents.size() == 2 && detents[0].fraction == 1.0 / 3 &&
        detents[1].fraction == 1.0 / 2);
  // Near the missing detent the extent only clamps; nothing holds.
  double held = 0;
  CHECK(SnapDivider(*split, 640, held, p) == 608 && held == 0);
  // The nested split's own range is its side of the tree.
  const auto nested = MeasureSplit(*l.tree, 12, v, p);
  CHECK(nested && nested->origin == 8 + 488 + 8 && nested->length == 480 &&
        nested->lo == 180 && nested->hi == 300);
  if (nested) CHECK(SplitDetents(*nested).size() == 1);
  CanvasEngine e(l);
  e.SetViewport(v, 0);
  e.FocusDivider(10);
  CHECK(e.MoveDividerByKeyboard(10, 1000, 1000));
  const auto readout = e.Project(2000).divider_readout;
  CHECK(readout && readout->leading == 608 && readout->detents.size() == 2);
}
// Keyboard focus belongs to a divider that is still there, in Multitask.
void DividerFocusEndsWithItsDivider() {
  const Bounds v{0, 0, 1000, 700};
  CanvasEngine e(ThreePaneWorkspace());
  e.SetViewport(v, 0);
  e.FocusDivider(12);
  e.Cancel(500);
  CHECK(e.focused_divider() == 12);
  // Map shows no dividers to focus, and the focus does not wait for Multitask.
  e.Perform(Action::kMap, 1000);
  CHECK(e.layout().mode == Mode::kMap && e.focused_divider() == 0);
  e.Perform(Action::kReturn, 2000);
  CHECK(e.layout().mode == Mode::kMultitask && e.focused_divider() == 0);
  CHECK(!e.Project(3000).divider_readout);
  // Closing a window collapses the nested split, so its focus ends too.
  e.FocusDivider(12);
  e.ClosedWindow(102, true, 4000);
  CHECK(e.layout().mode == Mode::kMultitask && e.layout().tree &&
        !FindTile(*e.layout().tree, 12));
  CHECK(e.focused_divider() == 0);
  // Deactivating the canvas drops focus from a divider that survives.
  e.FocusDivider(10);
  e.Cancel(5000);
  CHECK(e.focused_divider() == 10);
  e.Deactivate(5100);
  CHECK(e.focused_divider() == 0);
}
// Approved November 3, 2026: a stacked card reports min(members - 1, 2)
// layered edges below it, 6 and 12 DIP in Map and 3 and 6 DIP in Multitask,
// none in Focus, and Map collision keeps them clear of neighbours.
void StackEdgesAndFootprints() {
  Policy p;
  CHECK(p.map_stack_edge_drop_near == 6 && p.map_stack_edge_drop_far == 12);
  CHECK(p.multitask_stack_edge_drop_near == 3 &&
        p.multitask_stack_edge_drop_far == 6);
  CHECK(p.stack_edge_inset_near == 8 && p.stack_edge_inset_far == 16);
  CHECK(kMapStackEdgeReserve == 56);
  const Bounds card{100, 200, 300, 150};
  const auto pair = PlaceStackCue(card, 2, Mode::kMultitask, {0, 0, 1000, 700}, p);
  CHECK(pair.edges == 1 && pair.edge_bounds[0] == Bounds{108, 350, 284, 3} &&
        pair.footprint == Bounds{100, 200, 300, 153});
  const auto triple = PlaceStackCue(card, 5, Mode::kMultitask, {0, 0, 1000, 700}, p);
  CHECK(triple.edges == 2 && triple.edge_bounds[1] == Bounds{116, 350, 268, 6} &&
        triple.footprint.height == 156);
  CHECK(PlaceStackCue(card, 1, Mode::kMap, {0, 35, 1000, 630}, p).edges == 0);
  CHECK(PlaceStackCue(card, 3, Mode::kFocus, {0, 0, 1000, 700}, p).edges == 0);
  // At the reference band (630 DIP here) Map edges keep their full drop; a
  // smaller band shrinks them to the world reserve.
  const auto map = PlaceStackCue(card, 3, Mode::kMap, {0, 35, 1000, 630}, p);
  CHECK(map.edges == 2 && map.edge_bounds[0] == Bounds{108, 350, 284, 6} &&
        map.edge_bounds[1] == Bounds{116, 350, 268, 12});
  const Bounds small{0, 20, 600, 360};
  const auto shrunk = PlaceStackCue(card, 3, Mode::kMap, small, p);
  CHECK(Near(shrunk.edge_bounds[1].height, kMapStackEdgeReserve * MapScale(small)) &&
        Near(shrunk.edge_bounds[0].height, shrunk.edge_bounds[1].height / 2));

  // Collision: a neighbour 30 DIP below a stacked card moves clear of its
  // edges; the same pair without a stack stays byte-identical.
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {101, 102}}, {2, {0, 920, 640, 830}, {103}}};
  l.active = 1;
  const auto repaired = RepairMapGroups(l, 1, p.map_gap);
  CHECK(!Intersects(MapCollisionFootprint(repaired[0]), repaired[1].bounds, p.map_gap));
  CHECK(repaired[0].bounds == l.cards[0].bounds);
  auto single = l;
  single.cards[0].windows = {101};
  CHECK(RepairMapGroups(single, 1, p.map_gap) == single.cards);
  // The reserve is the stack's own wherever it sits: at the band's bottom the
  // edges hang into the canvas margin.
  CHECK(MapCollisionFootprint({3, {0, kBandHeight - 830, 640, 830}, {1, 2}}).height == 886);
  CHECK(MapCollisionFootprint({3, {0, 1000, 640, 830}, {1, 2}}).height == 886);

  // A dropped stacked card's edges follow it: lifted from the band's bottom it
  // clears a neighbour, and dropped at the bottom its card sits flush.
  Layout drop;
  drop.cards = {{1, {0, kBandHeight - 830, 640, 830}, {101, 102}},
                {2, {0, 1000, 640, 830}, {103}}};
  drop.active = 1;
  const auto lifted = DropMap(drop.cards, 1, {0, 150, 640, 830}, p);
  CHECK(lifted[0].bounds == Bounds{0, 150, 640, 830} && lifted[0].windows.size() == 2);
  CHECK(!Intersects(MapCollisionFootprint(lifted[0]), lifted[1].bounds, p.map_gap));
  drop.cards[0].bounds = {0, 60, 640, 830};
  const auto lowered = DropMap(drop.cards, 1, {0, kBandHeight, 640, 830}, p);
  CHECK(lowered[0].bounds == Bounds{0, kBandHeight - 830, 640, 830});
  CHECK(!Intersects(MapCollisionFootprint(lowered[0]), lowered[1].bounds, p.map_gap));

  // The engine presents the cue in Map and Multitask, and admitting a child
  // into a stack nudges the neighbour below it.
  CanvasEngine e(single);
  e.SetViewport({0, 0, 1000, 700}, 0);
  const auto shown = e.Project(1000);
  CHECK(shown.cards.size() == 2 && shown.cards[0].stack_cue.edges == 0);
  e.AdmitWindow(104, 101, false, 1000);
  CHECK(FindCard(e.layout(), 1)->windows.size() == 2);
  CHECK(!Intersects(MapCollisionFootprint(*FindCard(e.layout(), 1)),
                    FindCard(e.layout(), 2)->bounds, p.map_gap));
  CHECK(e.layout().mode == Mode::kMap);
  const auto stacked = e.Project(4000);
  const auto top = std::find_if(stacked.cards.begin(), stacked.cards.end(),
                                [](const auto& c) { return c.card == 1; });
  CHECK(top != stacked.cards.end() && top->stack_cue.edges == 1 &&
        top->stack_cue.edge_bounds[0].y == top->bounds.bottom());
  CHECK(e.TileWindows({104, 103}, 4000));
  const auto tiled = e.Project(5000);
  for (const auto& pane : tiled.cards)
    CHECK(pane.stack_cue.edges == (pane.card == 1 ? 1u : 0u) &&
          pane.stack_cue.footprint.bottom() <= 692 + 1e-6);

  // Map projection of a Multitask column keeps a stacked upper pane's edges
  // clear of the pane below it, even where the cards sat only a gap apart.
  Layout column;
  column.cards = {{1, {0, 60, 640, 830}, {101, 102}}, {2, {0, 910, 640, 830}, {103}}};
  column.active = 1;
  column.mode = Mode::kMultitask;
  column.next_id = 20;
  column.tree = Tile{10, 0, Axis::kDown, .5,
                     {{11, 1, Axis::kAcross, .5, {}}, {12, 2, Axis::kAcross, .5, {}}}};
  const auto projected = MapFromTiles(column, column.cards, {0, 0, 1000, 700}, p);
  CHECK(projected.has_value());
  if (projected) {
    const auto* upper = &(*projected)[0];
    const auto* lower = &(*projected)[1];
    CHECK(lower->bounds.y - upper->bounds.bottom() >= p.map_gap + kMapStackEdgeReserve - 1e-6);
  }
}
// A stacked card's reserve follows the collision work that moves, trims and
// groups cards: a trim measures the card's own height, a Map dock keeps its
// stacked members' edges clear, and a linked move measures where it lands.
void StackFootprintsCoverTrimsDocksAndPushes() {
  Policy p;
  // A drop never trims a stacked neighbour below the Map minimum height
  // because of its edges: at the minimum the neighbour moves out instead.
  const std::vector<Card> minimal = {{1, {0, 0, 640, 600}, {101}},
                                     {2, {0, 1000, 640, 600}, {102, 103}}};
  CHECK(p.map_min_height == 600);
  const auto moved = DropMap(minimal, 1, {0, 420, 640, 600}, p);
  CHECK(moved[1].bounds == Bounds{0, 1040, 640, 600});
  // Above the minimum the same trim still applies, to the card's own height.
  auto taller = minimal;
  taller[1].bounds.height = 800;
  const auto trimmed = DropMap(taller, 1, {0, 420, 640, 600}, p);
  CHECK(trimmed[1].bounds == Bounds{0, 1040, 640, 760});

  // A Map dock keeps its stacked members' edges clear of other cards.
  Layout dock;
  dock.cards = {{1, {0, 60, 640, 830}, {101, 102}},
                {2, {640, 60, 640, 830}, {103}},
                {3, {0, 910, 640, 830}, {104}}};
  dock.map_docks = {{50, 1, 2, Axis::kAcross, 2}};
  dock.active = 3;
  dock.next_id = 60;
  CHECK(ValidateLayout(dock, p, false).empty() && FindMapDock(dock, 1));
  const auto docked = RepairMapGroups(dock, 1, p.map_gap);
  CHECK(docked[0].bounds == dock.cards[0].bounds &&
        docked[1].bounds == dock.cards[1].bounds);
  CHECK(!Intersects(MapCollisionFootprint(docked[0]), docked[2].bounds, p.map_gap));
  // The same dock without the stack leaves its neighbour alone.
  auto flat = dock;
  flat.cards[0].windows = {101};
  CHECK(RepairMapGroups(flat, 1, p.map_gap) == flat.cards);

  // A linked move carries the reserve too: the card reaches the band's bottom,
  // and lifted from there it clears its new neighbour (a drag may touch, so
  // the push keeps no gap).
  Layout linked;
  linked.cards = {{1, {0, 60, 640, 830}, {101, 102}},
                  {2, {700, 60, 640, 830}, {103}}};
  linked.active = 1;
  const auto bottom = PushMapGroups(linked, 1, {0, kBandHeight - 830, 640, 830}, p.map_gap);
  CHECK(bottom[0].bounds == Bounds{0, kBandHeight - 830, 640, 830});
  linked.cards[0].bounds = {0, kBandHeight - 830, 640, 830};
  linked.cards[1].bounds = {0, 1000, 640, 830};
  const auto lifted = PushMapGroups(linked, 1, {0, 150, 640, 830}, p.map_gap);
  CHECK(lifted[0].bounds == Bounds{0, 150, 640, 830});
  CHECK(!Intersects(MapCollisionFootprint(lifted[0]), lifted[1].bounds));
  // A dock pushed to the bottom keeps its stacked member's reserve there too.
  Layout pair = dock;
  pair.cards.pop_back();
  const auto docked_bottom = PushMapGroups(
      pair, 1, {0, kBandHeight - 830, 1280, 830}, p.map_gap);
  CHECK(docked_bottom[0].bounds.bottom() == kBandHeight &&
        docked_bottom[1].bounds.bottom() == kBandHeight);
}
// A stacked card reserves kMapStackEdgeReserve below itself wherever it is,
// even at the band's bottom, where its edges hang into the canvas margin. The
// band measures the card, collision measures the footprint, and a repair never
// disturbs the result of an edit.
void StackReserveFollowsTheCardNotItsPosition() {
  Policy p;
  // A stacked card at the band's bottom pushed up by a drop keeps its edges
  // clear of the dropped card, and the result is a repair's fixed point.
  const std::vector<Card> bottom = {
      {1, {0, kBandHeight - 830, 640, 830}, {101, 102, 103}},
      {2, {1000, 0, 640, 600}, {104}}};
  const auto dropped = DropMap(bottom, 2, {0, 2305, 640, 600}, p);
  CHECK(dropped[1].bounds == Bounds{0, 2305, 640, 600});
  CHECK(!Intersects(MapCollisionFootprint(dropped[0]), dropped[1].bounds, p.map_gap));
  Layout settled;
  settled.cards = dropped;
  settled.active = 2;
  CHECK(RepairMapGroups(settled, 2, p.map_gap) == dropped);

  // A passive stacked card moves down as a single card does, though its
  // footprint would pass the band's bottom.
  Layout pushed;
  pushed.cards = {{1, {0, 100, 640, 830}, {101}}, {2, {0, 1500, 640, 1120}, {102, 103}}};
  pushed.active = 1;
  auto plain = pushed;
  plain.cards[1].windows = {102};
  const Bounds landing{0, 900, 640, 830};
  const auto pushed_down = PushMapGroups(pushed, 1, landing, p.map_gap);
  const auto plain_down = PushMapGroups(plain, 1, landing, p.map_gap);
  CHECK(plain_down[1].bounds.y == 1730);
  CHECK(pushed_down[1].bounds == plain_down[1].bounds);
  // Pushing again to the same place changes nothing.
  Layout again = pushed;
  again.cards = pushed_down;
  CHECK(PushMapGroups(again, 1, landing, p.map_gap) == pushed_down);

  // The stacked card's own height measures the shrink limit: a 125 DIP trim is
  // 14.6% of the footprint but 15.6% of the 800 DIP card, so the card moves.
  const std::vector<Card> crowded = {{1, {0, 505, 640, 600}, {101}},
                                     {2, {0, 1000, 640, 800}, {102, 103}}};
  const auto crowded_drop = DropMap(crowded, 1, {0, 505, 640, 600}, p);
  CHECK(crowded_drop[1].bounds == Bounds{0, 1125, 640, 800});

  // A stack that shrinks to one member releases its reserve: the neighbour
  // stays where it is, and the next edit may place a card as close as a gap.
  Layout stack;
  stack.cards = {{1, {0, 60, 640, 830}, {101, 102}}, {2, {0, 966, 640, 830}, {103}}};
  stack.active = 1;
  CanvasEngine shrinking(stack);
  shrinking.SetViewport({0, 0, 1000, 700}, 0);
  CHECK(shrinking.layout().cards == stack.cards);
  shrinking.ClosedWindow(102, true, 1000);
  CHECK(FindCard(shrinking.layout(), 1)->windows.size() == 1);
  CHECK(MapCollisionFootprint(*FindCard(shrinking.layout(), 1)).height == 830);
  CHECK(RepairMapGroups(shrinking.layout(), 1, p.map_gap) == shrinking.layout().cards);
  const auto closer = DropMap(shrinking.layout().cards, 2, {0, 910, 640, 830}, p);
  CHECK(closer[1].bounds.y == 910 && closer[0].bounds == Bounds{0, 60, 640, 830});

  // An old save, from before the reserve, loads as it is and the engine
  // repairs it, keeping the stack's edges clear.
  Layout old;
  old.cards = {{1, {0, 60, 640, 830}, {101, 102}}, {2, {0, 920, 640, 830}, {103}}};
  old.active = 1;
  CHECK(ValidateLayout(old, p).empty());
  CanvasEngine loaded(old);
  CHECK(ValidateLayout(loaded.layout(), p).empty());
  CHECK(!Intersects(MapCollisionFootprint(loaded.layout().cards[0]),
                    loaded.layout().cards[1].bounds, p.map_gap));

  // In a vertical Map dock a stacked upper member has its partner flush below
  // it: no room for edges, so none are shown or kept, and the partner stays
  // clear. A stacked lower member keeps its edges clear of the card below.
  Layout vertical;
  vertical.cards = {{1, {0, 60, 640, 830}, {101, 102}}, {2, {0, 890, 640, 830}, {103}},
                    {3, {0, 1740, 640, 830}, {104}}};
  vertical.map_docks = {{50, 1, 2, Axis::kDown, 2}};
  vertical.active = 1;
  vertical.next_id = 60;
  CHECK(ValidateLayout(vertical, p).empty());
  CHECK(RepairMapGroups(vertical, 1, p.map_gap) == vertical.cards);
  CanvasEngine docked(vertical, Policy{.linking_enabled = true});
  docked.SetViewport({0, 0, 1000, 700}, 0);
  const auto flush = docked.Project(1000);
  for (const auto& a : flush.cards)
    for (const auto& b : flush.cards)
      CHECK(a.card == b.card || !Intersects(a.stack_cue.footprint, b.bounds));
  CHECK(flush.cards[0].stack_size == 2 && flush.cards[0].stack_cue.edges == 0);
  // Joining a card below a stacked one makes the same flush pair.
  Layout joined;
  joined.cards = {{1, {0, 60, 640, 830}, {101, 102}},
                  {2, {1000, 1200, 640, 830}, {103}}};
  joined.active = 1;
  joined.next_id = 60;
  CHECK(JoinMapDock(joined, 2, {1, DropZone::kBottom, {}, true}, p));
  CHECK(joined.map_docks.size() == 1 && ValidateLayout(joined, p).empty());
  CHECK(MapDockCoversBelow(joined, joined.cards[0]) &&
        !MapDockCoversBelow(joined, joined.cards[1]));
  CHECK(MapCardFootprint(joined, joined.cards[0]) == joined.cards[0].bounds);
  vertical.cards[1].windows = {103, 105};
  vertical.cards[0].windows = {101};
  CHECK(RepairMapGroups(vertical, 1, p.map_gap)[2].bounds.y >=
        890 + 830 + kMapStackEdgeReserve + p.map_gap - 1e-6);
}
// With map_drag_floats off, a dragged Map card pushes its neighbours aside as
// it moves: no frame of the drag, and nothing after it, has cards overlapping,
// and a drag over a title bar never stacks. map_min_screen_gap keeps cards that
// far apart on screen at any zoom.
void MapDragPushesWithoutOverlap() {
  Policy policy;
  policy.reduced_motion = true;
  policy.map_drag_floats = false;
  policy.map_min_screen_gap = 24;
  const Bounds host{0, 0, 1000, 700};
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {101}},
             {2, {710, 60, 640, 830}, {102}},
             {3, {1420, 60, 640, 830}, {103}}};
  l.active = 2;
  l.return_mode = Mode::kMultitask;
  l.next_id = 20;
  l.tree = Tile{10, 0, Axis::kAcross, .5,
                {{11, 1, Axis::kAcross, .5, {}}, {12, 2, Axis::kAcross, .5, {}}}};
  CanvasEngine e(l, policy);
  e.SetViewport(host, 0);
  auto card = [&](Id id, double now) {
    const auto shown = e.Project(now).cards;
    return *std::find_if(shown.begin(), shown.end(),
                         [&](const auto& c) { return c.card == id; });
  };
  // On screen, every pair at least the minimum apart on one axis.
  auto apart = [&](double now) {
    const auto shown = e.Project(now).cards;
    for (std::size_t i = 0; i < shown.size(); ++i)
      for (std::size_t j = i + 1; j < shown.size(); ++j)
        if (Intersects(shown[i].bounds, shown[j].bounds, 24 - 1e-3)) return false;
    return true;
  };
  CHECK(apart(500));
  const auto target = card(1, 1000).hits.title;
  const auto title = card(2, 1000).hits.title;
  e.PointerDown({title.x + 10, title.y + 10}, 1, 1, 1000);
  bool clear = true;
  for (int step = 1; step <= 10; ++step) {
    const double t = step / 10.0;
    const Point to{title.x + 10 + (target.x + target.width / 2 - title.x - 10) * t,
                   title.y + 10 + (target.y + target.height / 2 - title.y - 10) * t};
    e.PointerMove(to, 1000 + step * 10);
    CHECK(!e.gesture().drop.valid);
    for (std::size_t i = 0; i < e.layout().cards.size(); ++i)
      for (std::size_t j = i + 1; j < e.layout().cards.size(); ++j)
        if (Intersects(e.layout().cards[i].bounds, e.layout().cards[j].bounds,
                       policy.map_gap - 1e-6))
          clear = false;
  }
  CHECK(clear);
  e.PointerUp({target.x + target.width / 2, target.y + target.height / 2}, 1, 1200);
  CHECK(e.layout().cards.size() == 3);
  CHECK(FindCard(e.layout(), 1)->windows == std::vector<Id>({101}));
  CHECK(FindCard(e.layout(), 1)->bounds != l.cards[0].bounds);  // pushed aside
  CHECK(ValidateLayout(e.layout(), policy).empty());
  CHECK(apart(5000));
  // A host's layout with cards closer than the gap, or overlapping, is
  // accepted with the gap restored.
  auto crowded = e.layout();
  crowded.cards[0].bounds = {0, 60, 640, 830};
  crowded.cards[1].bounds = {600, 60, 640, 830};
  crowded.cards[2].bounds = {1250, 60, 640, 830};
  CHECK(MapCardsCrowded(crowded.cards, policy.map_gap));
  CHECK(e.ObserveLayout(crowded, 6000, MotionReason::kTile));
  CHECK(!MapCardsCrowded(e.layout().cards, policy.map_gap));
  CHECK(apart(9000));
}
// Approved November 3, 2026: dropping a dragged Map card with the pointer on
// another card's title bar merges its members onto that stack, the dragged
// top on top, as one undoable transaction. Only eligible targets are shown.
void MapMergeIntoAStack() {
  Policy policy;
  policy.reduced_motion = true;
  const Bounds host{0, 0, 1000, 700};
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {101, 102}},
             {2, {710, 60, 640, 830}, {103}},
             {3, {1420, 60, 640, 830}, {104}}};
  l.active = 2;
  l.return_mode = Mode::kMultitask;
  l.next_id = 20;
  l.tree = Tile{10, 0, Axis::kAcross, .5,
                {{11, 1, Axis::kAcross, .5, {}}, {12, 2, Axis::kAcross, .5, {}}}};
  CanvasEngine e(l, policy);
  e.SetViewport(host, 0);
  const auto start = e.layout();
  // Undo restores the scene; the press that began a drag selected its card.
  auto restored = [&] {
    return e.layout().cards == start.cards && e.layout().tree == start.tree;
  };
  auto card = [&](Id id, double now) {
    const auto shown = e.Project(now).cards;
    return *std::find_if(shown.begin(), shown.end(),
                         [&](const auto& c) { return c.card == id; });
  };
  auto center = [](Bounds r) { return Point{r.x + r.width / 2, r.y + r.height / 2}; };
  auto drag = [&](Id source, Point to, double now) {
    const auto title = card(source, now).hits.title;
    e.PointerDown({title.x + 10, title.y + 10}, 1, 1, now);
    e.PointerMove(to, now + 10);
    const auto drop = e.Project(now + 10).drop;
    e.PointerUp(to, 1, now + 20);
    return drop;
  };
  // The target's whole screen-space title bar is the hotspot.
  const auto target = card(1, 1000).hits.title;
  const auto drop = drag(2, center(target), 1000);
  CHECK(drop.valid && drop.card == 1 && drop.zone == DropZone::kStack &&
        drop.highlight == target);
  CHECK(e.layout().cards.size() == 2 && !FindCard(e.layout(), 2));
  CHECK(FindCard(e.layout(), 1)->windows == std::vector<Id>({101, 102, 103}));
  CHECK(e.layout().active == 1 && e.active_window() == 103);
  CHECK(e.layout().tree && !FindLeaf(*e.layout().tree, 2));
  CHECK(ValidateLayout(e.layout(), policy).empty());
  e.Perform(Action::kUndo, 1100);
  CHECK(restored());
  e.Perform(Action::kRedo, 1120);
  CHECK(e.layout().cards.size() == 2 && !FindCard(e.layout(), 2) &&
        FindCard(e.layout(), 1)->windows == std::vector<Id>({101, 102, 103}));
  CHECK(e.layout().tree && !FindLeaf(*e.layout().tree, 2));
  e.Perform(Action::kUndo, 1140);
  CHECK(restored());
  // A stacked source keeps its order; its top becomes the target's top.
  CHECK(drag(1, center(card(3, 1200).hits.title), 1200).valid);
  CHECK(FindCard(e.layout(), 3)->windows == std::vector<Id>({104, 101, 102}));
  e.Perform(Action::kUndo, 1300);
  CHECK(restored());
  // Below the title bar the ordinary float-and-nudge applies.
  const auto body = card(1, 1400).bounds;
  const auto floated = drag(2, {body.x + body.width / 2, body.bottom() - 10}, 1400);
  CHECK(floated.card == 0 && e.layout().cards.size() == 3);
  e.Perform(Action::kUndo, 1500);
  CHECK(restored());
  // A different ownership or privacy context is never offered.
  e.SetStackContexts({{101, "normal"}, {102, "normal"}, {103, "private"}, {104, "normal"}}, 1600);
  const auto refused = drag(2, center(card(1, 1600).hits.title), 1600);
  CHECK(refused.card == 0 && !refused.valid);
  CHECK(e.layout().cards.size() == 3 &&
        FindCard(e.layout(), 1)->windows == std::vector<Id>({101, 102}));
  // New values reach a drag in flight at once: its target is withdrawn when a
  // context arrives that no longer matches, and offered again when it does.
  const auto target_title = card(1, 1700).hits.title;
  const Point held{std::max(target_title.x + 2, e.viewport().x + 2),
                   target_title.y + target_title.height / 2};
  const auto press = card(2, 1700).hits.title;
  e.PointerDown({press.x + 10, press.y + 10}, 1, 1, 1700);
  e.PointerMove(held, 1710);
  CHECK(e.Project(1710).drop.card == 0);
  e.SetStackContexts({}, 1710);
  CHECK(e.Project(1710).drop.valid && e.Project(1710).drop.card == 1);
  e.SetStackContexts({{101, "normal"}, {102, "normal"}, {103, "private"}}, 1710);
  CHECK(e.Project(1710).drop.card == 0);
  e.Cancel(1720);
  CHECK(e.layout().cards.size() == 3);
  e.SetStackContexts({{101, "normal"}, {102, "normal"}, {103, "private"}, {104, "normal"}}, 1720);
  CHECK(!MergeStacks(l, 2, 1, e.stack_contexts(), policy));
  CHECK(!MergeStacks(l, 2, 2, {}, policy) && !MergeStacks(l, 9, 1, {}, policy));
  CHECK(MergeStacks(l, 3, 1, e.stack_contexts(), policy) && l.cards.size() == 2);

  // A window missing from a non-empty map matches nothing, not even another
  // missing one; an empty map, as the lab supplies, lets everything stack.
  const Card one{1, {}, {101, 102}}, two{2, {}, {103}}, three{3, {}, {104}};
  CHECK(SameStackContext({}, one, two) && SameStackContext({}, two, three));
  CHECK(SameStackContext({{101, "a"}, {102, "a"}, {103, "a"}}, one, two));
  CHECK(!SameStackContext({{101, "a"}, {102, "a"}}, one, two));
  CHECK(!SameStackContext({{101, "a"}}, two, three));
  CHECK(!SameStackContext({{103, "a"}}, two, three));
  e.SetStackContexts({{101, "normal"}, {102, "normal"}}, 1800);
  CHECK(drag(2, center(card(1, 1800).hits.title), 1800).card == 0);
  CHECK(drag(3, center(card(2, 1900).hits.title), 1900).card == 0);
  CHECK(e.layout().cards.size() == 3);
}
// A merge is offered only to a pointer on the canvas: not outside the band the
// cards are drawn in, where a culled card's title still lies, and not on the
// Map HUD floating above it.
void MapMergeNeedsThePointerOnTheCanvas() {
  Policy policy;
  policy.reduced_motion = true;
  const Bounds host{0, 0, 1000, 700};
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {101}},
             {2, {710, 60, 640, 830}, {102}},
             {3, {1420, 60, 640, 830}, {103}}};
  l.active = 2;
  l.next_id = 20;
  const double scale = MapScale(AllocateCanvasViewport(host, Mode::kMap).bounds);
  // Card 1's title bar as drawn, even where the card is culled.
  const auto title = [&](const CanvasEngine& e) {
    return MotionHitRegions(
        ProjectMap(e.layout().cards[0].bounds, e.viewport(), e.layout().camera_x,
                   e.layout().camera_y), Mode::kMap, policy).title;
  };
  // Drag card 2 to `to`, return the target shown there, and release.
  const auto drag = [&](CanvasEngine& e, Point to) {
    Bounds from;
    for (const auto& c : e.Project(1000).cards)
      if (c.card == 2) from = c.hits.title;
    e.PointerDown({from.x + 30, from.y + 10}, 1, 1, 1000);
    e.PointerMove(to, 1010);
    const auto drop = e.Project(1010).drop;
    e.PointerUp(to, 1, 1020);
    return drop;
  };
  const auto engine = [&](Layout layout, Bounds hud = {}) {
    CanvasEngine e(std::move(layout), policy);
    e.SetViewport(host, 0, hud);
    return e;
  };
  // Panned until card 1 is culled, its title lies outside the window.
  auto culled = l;
  culled.camera_x = 750;
  auto away = engine(culled);
  const auto gone = title(away);
  CHECK(gone.right() < host.x);
  CHECK(drag(away, {gone.x + gone.width / 2, gone.y + 10}).card == 0);
  CHECK(away.layout().cards.size() == 3);
  // Half in view, the part of its title bar outside the window offers nothing
  // and the part inside does.
  auto straddling = l;
  straddling.camera_x = 50 / scale;
  auto outside = engine(straddling), inside = engine(straddling);
  const auto half = title(outside);
  CHECK(half.x < host.x && half.right() > host.x + 20);
  CHECK(drag(outside, {host.x - 20, half.y + 10}).card == 0);
  CHECK(outside.layout().cards.size() == 3);
  CHECK(drag(inside, {host.x + 10, half.y + 10}).card == 1);
  CHECK(inside.layout().cards.size() == 2);
  // The Map HUD floats above windows, so a title under it is not a target.
  auto open = engine(l);
  const auto bar = title(open);
  auto covered = engine(l, {bar.x - 5, bar.y - 5, bar.width + 10, bar.height + 10});
  CHECK(drag(covered, {bar.x + bar.width / 2, bar.y + 10}).card == 0);
  CHECK(covered.layout().cards.size() == 3);
  CHECK(drag(open, {bar.x + bar.width / 2, bar.y + 10}).card == 1);
  CHECK(open.layout().cards.size() == 2);
}
// A presented stack shows min(count - 1, 2) edges at every frame, whatever its
// top is doing: every presented copy of a card carries the edges its
// membership calls for at that moment, and a card that no longer exists shows
// none. A card whose members are spread, or springing back from a spread, has
// them as the members' own tucked edges instead. (These scenes have no linked
// partner or Focus card.)
void CheckStackEdges(const CanvasEngine& e, double now, const char* what) {
  const int failures_before = failures;
  const auto view = e.Project(now);
  for (const auto& copy : view.cards) {
    const auto* card = FindCard(e.layout(), copy.card);
    const bool spread = view.stack_spread && view.stack_spread->card == copy.card;
    CHECK(copy.stack_cue.edges ==
          (card && !spread ? std::min<std::size_t>(card->windows.size() - 1, 2) : 0));
  }
  if (failures != failures_before)
    std::cerr << "  (" << what << ", " << now << " ms)\n";
}
// Sample a transition from its start through its end and after it.
void CheckStackEdgesThrough(const CanvasEngine& e, double start,
                            const char* what) {
  for (double after : {0., 1., 20., 60., 110., 165., 219., 221., 400.})
    CheckStackEdges(e, start + after, what);
}
// Every transition that changes a stack's top keeps its edges on screen from
// the first frame to the last: a top change (also interrupted), closing the
// top down to one window, opening a child, detaching the top and merging
// stacks, whose removed card shows none.
void StackEdgesHoldThroughTopChangingTransitions() {
  Policy policy;  // motion on, as in the lab
  const Bounds host{0, 0, 1000, 700};
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {101, 102, 103}},
             {2, {710, 60, 640, 830}, {104}},
             {3, {1420, 60, 640, 830}, {105, 106}}};
  l.active = 1;
  l.next_id = 20;
  const auto fresh = [&] {
    CanvasEngine e(l, policy);
    e.SetViewport(host, 0);
    return e;
  };
  const auto center = [](Bounds r) { return Point{r.x + r.width / 2, r.y + r.height / 2}; };
  {
    auto e = fresh();
    CheckStackEdgesThrough(e, 900, "at rest");
    e.Perform(Action::kNextStack, 1000);
    CheckStackEdgesThrough(e, 1000, "next top");
    e.Perform(Action::kNextStack, 1100);
    CheckStackEdgesThrough(e, 1100, "next top, interrupted");
  }
  {
    auto e = fresh();
    e.ClosedWindow(103, true, 1000);
    CHECK(FindCard(e.layout(), 1)->windows.size() == 2);
    CheckStackEdgesThrough(e, 1000, "close top, three to two");
    e.ClosedWindow(102, true, 2000);
    CHECK(FindCard(e.layout(), 1)->windows.size() == 1);
    CheckStackEdgesThrough(e, 2000, "close top, two to one");
  }
  {
    auto e = fresh();
    e.AdmitWindow(110, 103, false, 1000);
    CHECK(FindCard(e.layout(), 1)->windows.size() == 4);
    CheckStackEdgesThrough(e, 1000, "open child, three to four");
    e.AdmitWindow(111, 104, false, 2000);
    CHECK(FindCard(e.layout(), 2)->windows.size() == 2);
    CheckStackEdgesThrough(e, 2000, "open child, one to two");
  }
  {
    auto e = fresh();
    e.Perform(Action::kStackSpread, 1000);
    const auto member = center(e.Project(1000).stack_spread->members.front().bounds);
    e.PointerDown(member, 1, 1, 1000);
    e.PointerMove({800, 300}, 1005);
    e.PointerUp({800, 300}, 1, 1010);
    CHECK(e.layout().cards.size() == 4 && FindCard(e.layout(), 1)->windows.size() == 2);
    CheckStackEdgesThrough(e, 1010, "detach top");
  }
  for (Id source : {Id{2}, Id{3}}) {
    auto e = fresh();
    const auto from = e.Project(1000).cards[source - 1].hits.title;
    const auto onto = center(e.Project(1000).cards[0].hits.title);
    e.PointerDown({from.x + 10, from.y + 10}, 1, 1, 1000);
    e.PointerMove(onto, 1005);
    e.PointerUp(onto, 1, 1010);
    CHECK(e.layout().cards.size() == 2 && !FindCard(e.layout(), source));
    CheckStackEdgesThrough(e, 1010, source == 2 ? "merge, one onto three"
                                                : "merge, two onto three");
    // The removed card's top window carries on as the target's new top,
    // springing into its slot; nothing of the card itself is left to fade out.
    const auto view = e.Project(1011);
    CHECK(std::none_of(view.cards.begin(), view.cards.end(),
                       [&](const auto& c) { return c.card == source; }));
    CHECK(std::any_of(view.cards.begin(), view.cards.end(), [&](const auto& c) {
      return c.card == 1 && c.window == Top(*FindCard(e.layout(), 1));
    }));
  }
}
// The merged stack is an ordinary stack afterwards: its edges are the fixed
// reserve collision keeps clear (even at the band's bottom) and no spread
// outlives the merge.
void MapMergeLeavesAConsistentStack() {
  Policy policy;  // motion on, as in the lab
  const Bounds host{0, 0, 1000, 700};
  Layout l;
  // Card 4 sits one ordinary gap below the target; its new edges need more.
  l.cards = {{1, {0, 60, 640, 830}, {101}},
             {2, {710, 60, 640, 830}, {102, 103}},
             {4, {0, 910, 640, 830}, {104}}};
  l.active = 2;
  l.next_id = 20;
  CanvasEngine e(l, policy);
  e.SetViewport(host, 0);
  auto title = [&](Id id, double now) {
    const auto shown = e.Project(now).cards;
    return std::find_if(shown.begin(), shown.end(),
                        [&](const auto& c) { return c.card == id; })->hits.title;
  };
  const auto from = title(2, 1000), onto = title(1, 1000);
  e.PointerDown({from.x + 10, from.y + 10}, 1, 1, 1000);
  e.PointerMove({onto.x + onto.width / 2, onto.y + onto.height / 2}, 1010);
  // A spread opened mid-drag on the dragged stack does not survive its merge.
  e.Perform(Action::kStackSpread, 1015);
  CHECK(e.stack_spread_open());
  CHECK(e.Project(1015).drop.zone == DropZone::kStack);
  e.PointerUp({onto.x + onto.width / 2, onto.y + onto.height / 2}, 1, 1020);
  const auto* merged = FindCard(e.layout(), 1);
  CHECK(merged && merged->windows == std::vector<Id>({101, 102, 103}));
  CHECK(!e.stack_spread_open() && !e.Project(1040).stack_spread);
  CHECK(ValidateLayout(e.layout(), policy).empty());
  // The three-window stack reserves its edges: the card below moved clear,
  // and the stack itself stayed where it was dropped.
  CHECK(merged && merged->bounds == l.cards[0].bounds);
  CHECK(!Intersects(MapCollisionFootprint(*merged), FindCard(e.layout(), 4)->bounds,
                    policy.map_gap));
  CHECK(FindCard(e.layout(), 4)->bounds.y >=
        merged->bounds.bottom() + kMapStackEdgeReserve + policy.map_gap - 1e-6);
  e.Perform(Action::kUndo, 2000);
  CHECK(e.layout().cards == l.cards);

  // A stacked target at the band's bottom takes the merge where it is: the
  // band bounds the card, and the edges hang into the canvas margin.
  Layout bottom;
  bottom.cards = {{1, {0, kBandHeight - 830, 640, 830}, {101}},
                  {2, {710, 60, 640, 830}, {102}}};
  bottom.active = 2;
  bottom.next_id = 20;
  CHECK(MergeStacks(bottom, 2, 1, {}, policy) && bottom.cards.size() == 1);
  CHECK(bottom.cards[0].bounds == Bounds{0, kBandHeight - 830, 640, 830});
  CHECK(bottom.active == 1 && ValidateLayout(bottom, policy).empty());
}
// Only feasible hotspots are shown: a split that leaves a pane below its
// minimum is not reported, though the engine keeps it for its release notice.
void OnlyFeasibleTargetsArePresented() {
  Policy policy;
  policy.reduced_motion = true;
  const Bounds host{0, 0, 400, 300};
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {101}},
             {2, {710, 60, 640, 830}, {102}},
             {3, {710, 950, 640, 830}, {103}}};
  l.active = 1;
  l.mode = Mode::kMultitask;
  l.next_id = 30;
  l.tree = Tile{10, 0, Axis::kAcross, .5,
                {{11, 1, Axis::kAcross, .5, {}},
                 {12, 0, Axis::kDown, .5,
                  {{13, 2, Axis::kAcross, .5, {}}, {14, 3, Axis::kAcross, .5, {}}}}}};
  CanvasEngine e(l, policy);
  e.SetViewport(host, 0);
  CHECK(e.layout().mode == Mode::kMultitask);
  const auto shown = e.Project(1000).cards;
  const auto pane = [&](Id id) {
    return std::find_if(shown.begin(), shown.end(),
                        [&](const auto& c) { return c.card == id; })->bounds;
  };
  const auto from = pane(1), top = pane(2);
  e.PointerDown({from.x + 10, from.y + 10}, 1, 1, 1000);
  // Near the lower edge of the right column's top pane: splitting it would
  // stack three 120 DIP panes in a column too short for them.
  const Point below{top.x + top.width / 2, top.bottom() - 2};
  e.PointerMove(below, 1010);
  CHECK(e.gesture().drop.card == 2 && e.gesture().drop.zone == DropZone::kBottom &&
        !e.gesture().drop.valid);
  CHECK(e.Project(1010).drop.card == 0 && !e.Project(1010).drop.valid);
  // A split that fits is shown; releasing over the infeasible one cancels.
  e.PointerMove({top.x + 2, top.y + top.height / 2}, 1020);
  CHECK(e.gesture().drop.valid && e.Project(1020).drop.card == 2);
  e.PointerMove(below, 1030);
  e.PointerUp(below, 1, 1040);
  CHECK(e.layout().cards == l.cards);
  // The same pane's title bar stacks the window instead, which fits.
  e.PointerDown({from.x + 10, from.y + 10}, 1, 1, 1100);
  e.PointerMove({top.x + top.width / 2, top.y + 2}, 1110);
  CHECK(e.Project(1110).drop.zone == DropZone::kStack && e.Project(1110).drop.valid);
  e.Cancel(1120);
}
// Approved November 3, 2026: in Multitask a pane's title-bar band stacks the
// dragged top onto it, carved out of the top zone; only feasible, eligible
// targets are shown.
void MultitaskStackOntoHotspots() {
  Policy policy;
  policy.reduced_motion = true;
  const Bounds host{0, 0, 1200, 700};
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {101}},
             {2, {710, 60, 640, 830}, {102, 103}},
             {3, {1420, 60, 640, 830}, {104}}};
  l.active = 1;
  l.mode = Mode::kMultitask;
  l.next_id = 20;
  l.tree = Tile{10, 0, Axis::kAcross, .5,
                {{11, 1, Axis::kAcross, .5, {}},
                 {12, 0, Axis::kAcross, .5,
                  {{13, 2, Axis::kAcross, .5, {}}, {14, 3, Axis::kAcross, .5, {}}}}}};
  CanvasEngine e(l, policy);
  e.SetViewport(host, 0);
  const auto start = e.layout();
  auto restored = [&] {
    return e.layout().cards == start.cards && e.layout().tree == start.tree;
  };
  auto pane = [&](Id id) {
    const auto shown = e.Project(0).cards;
    return std::find_if(shown.begin(), shown.end(),
                        [&](const auto& c) { return c.card == id; })->bounds;
  };
  CHECK(pane(1) == Bounds{8, 8, 588, 684} && pane(2) == Bounds{604, 8, 290, 684} &&
        pane(3) == Bounds{902, 8, 290, 684});
  auto hover = [&](Id source, Point to, double now) {
    const auto from = pane(source);
    e.PointerDown({from.x + 10, from.y + 15}, 1, 1, now);
    e.PointerMove(to, now + 10);
    return std::pair{e.Project(now + 10).drop, e.gesture().drop};
  };
  // The 40 DIP title band of pane 2 stacks pane 1's window onto it.
  auto [shown, held] = hover(1, {749, 30}, 1000);
  CHECK(shown.valid && shown.card == 2 && shown.zone == DropZone::kStack &&
        shown.highlight == Bounds{604, 8, 290, 40});
  // Within the hysteresis just below the band the target holds, up to 6 DIP
  // under its bottom edge at 48; from there the top zone splits.
  e.PointerMove({749, 53}, 1020);
  CHECK(e.Project(1020).drop.zone == DropZone::kStack);
  e.PointerMove({749, 54}, 1030);
  CHECK(e.Project(1030).drop.zone == DropZone::kTop);
  e.PointerMove({749, 30}, 1040);
  e.PointerUp({749, 30}, 1, 1050);
  // A single-window source leaves the tree on a title-band drop.
  CHECK(!FindCard(e.layout(), 1) && !FindLeaf(*e.layout().tree, 1));
  CHECK(FindCard(e.layout(), 2)->windows == std::vector<Id>({102, 103, 101}));
  CHECK(e.layout().active == 2 && ValidateLayout(e.layout(), policy).empty());
  e.Perform(Action::kUndo, 1100);
  CHECK(restored());
  // A stacked source stays and reveals its next member.
  hover(2, {1047, 30}, 1200);
  e.PointerUp({1047, 30}, 1, 1210);
  CHECK(FindCard(e.layout(), 2)->windows == std::vector<Id>({102}));
  CHECK(FindCard(e.layout(), 3)->windows == std::vector<Id>({104, 103}));
  CHECK(e.layout().tree == start.tree);
  e.Perform(Action::kUndo, 1300);
  CHECK(restored());
  // The gutter and the inset beside the band belong to it, on the right of a
  // pane as on its left.
  std::tie(shown, held) = hover(1, {896, 30}, 1320);
  CHECK(shown.valid && shown.card == 2 && shown.zone == DropZone::kStack);
  e.Cancel(1330);
  std::tie(shown, held) = hover(1, {1196, 30}, 1340);
  CHECK(shown.valid && shown.card == 3 && shown.zone == DropZone::kStack);
  e.Cancel(1350);
  // Stack-onto still refuses a different context. A center swap can move
  // two intact stacks across contexts without mixing their members.
  e.SetStackContexts({{101, "a"}, {102, "b"}, {103, "b"}, {104, "a"}}, 1400);
  std::tie(shown, held) = hover(1, {749, 30}, 1400);
  CHECK(shown.zone == DropZone::kTop && shown.card == 2);
  e.Cancel(1410);
  std::tie(shown, held) = hover(2, {1047, 350}, 1500);
  CHECK(shown.valid && shown.card == 3 && shown.zone == DropZone::kCenter);
  e.PointerUp({1047, 350}, 1, 1510);
  CHECK(FindCard(e.layout(), 2)->windows == std::vector<Id>({104}) &&
        FindCard(e.layout(), 3)->windows == std::vector<Id>({102, 103}));
  e.Perform(Action::kUndo, 1530);
  CHECK(restored());
  // A mixed or unnamed source stack cannot swap even when its top matches.
  e.SetStackContexts({{101, "a"}, {102, "a"}, {103, "b"}, {104, "b"}}, 1550);
  std::tie(shown, held) = hover(2, {1047, 350}, 1560);
  CHECK(held.card == 3 && held.zone == DropZone::kCenter && !held.valid);
  CHECK(shown.card == 0 && shown.zone == DropZone::kNone);
  e.Cancel(1570);
  e.SetStackContexts({{101, "a"}, {102, "b"}, {103, "b"}, {104, "a"}}, 1600);
  std::tie(shown, held) = hover(1, {1047, 350}, 1610);
  CHECK(shown.valid && shown.zone == DropZone::kCenter);
  e.Cancel(1620);
  // Two single-window panes may swap across contexts: each stack still has
  // one, so the swap is offered and commits.
  e.SetStackContexts({{101, "normal"}, {102, "normal"}, {103, "normal"}, {104, "private"}}, 1700);
  std::tie(shown, held) = hover(1, {1047, 350}, 1700);
  CHECK(shown.valid && shown.card == 3 && shown.zone == DropZone::kCenter);
  e.PointerUp({1047, 350}, 1, 1710);
  CHECK(FindCard(e.layout(), 1)->windows == std::vector<Id>({104}) &&
        FindCard(e.layout(), 3)->windows == std::vector<Id>({101}));
  e.Perform(Action::kUndo, 1800);
  CHECK(restored());
  // An infeasible split is not shown either.
  CanvasEngine tight(l, policy);
  // A whole-stack move removes its original leaf. A short host can still
  // reject a top split when the resulting two rows cannot meet their minimum.
  tight.SetViewport({0, 0, 600, 200}, 0);
  const auto shown_tight = tight.Project(0).cards;
  const auto right = std::find_if(shown_tight.begin(), shown_tight.end(),
                                  [](const auto& c) { return c.card == 3; })->bounds;
  const auto stacked = std::find_if(shown_tight.begin(), shown_tight.end(),
                                    [](const auto& c) { return c.card == 2; })->bounds;
  tight.PointerDown({stacked.x + 10, stacked.y + 15}, 1, 1, 1000);
  tight.PointerMove({right.x + right.width / 2, right.y + 50}, 1010);
  CHECK(tight.gesture().drop.card == 3 && tight.gesture().drop.zone == DropZone::kTop &&
        !tight.gesture().drop.valid);
  CHECK(tight.Project(1010).drop.card == 0);
  // Pure rules.
  auto direct = l;
  CHECK(!StackTop(direct, 1, 1, host, policy));
  CHECK(!StackTop(direct, 1, 2, host, policy, {{101, "a"}, {102, "b"}, {103, "b"}}));
  CHECK(StackTop(direct, 1, 2, host, policy) && direct.cards.size() == 2);
  CHECK(SwapKeepsContexts({}, l.cards[1], l.cards[2]));
  CHECK(!SwapKeepsContexts({{103, "b"}, {102, "b"}}, l.cards[1], l.cards[2]));
  CHECK(SwapKeepsContexts({{101, "normal"}, {104, "private"}}, l.cards[0], l.cards[2]));
}
void MultitaskCenterDragSwapsWholeStacks() {
  Policy policy;
  policy.reduced_motion = true;
  const Bounds viewport{0, 0, 1200, 700};
  Layout layout;
  layout.mode = Mode::kMultitask;
  layout.active = 1;
  layout.cards = {{1, {0, 60, 640, 830}, {101, 102}},
                  {2, {700, 60, 640, 830}, {201, 202, 203}}};
  layout.tree = Tile{10, 0, Axis::kAcross, .5,
                     {{11, 1, Axis::kAcross, .5, {}},
                      {12, 2, Axis::kAcross, .5, {}}}};
  auto run_drag = [&](CanvasEngine& engine, Id from_id, Id to_id, double now) {
    const auto shown = engine.Project(now).cards;
    const auto source = std::find_if(shown.begin(), shown.end(),
        [&](const auto& card) { return card.card == from_id; });
    const auto target = std::find_if(shown.begin(), shown.end(),
        [&](const auto& card) { return card.card == to_id; });
    CHECK(source != shown.end() && target != shown.end());
    if (source == shown.end() || target == shown.end()) return;
    const Point from{source->bounds.x + 12, source->bounds.y + 15};
    const Point to{target->bounds.x + target->bounds.width / 2,
                   target->bounds.y + target->bounds.height / 2};
    engine.PointerDown(from, 1, 1, now);
    engine.PointerMove(to, now + 20);
    CHECK(engine.Project(now + 20).drop.valid);
    CHECK(engine.Project(now + 20).drop.zone == DropZone::kCenter);
    engine.PointerUp(to, 1, now + 40);
  };
  CanvasEngine engine(layout, policy);
  engine.SetViewport(viewport, 0);
  run_drag(engine, 1, 2, 1000);
  CHECK(FindCard(engine.layout(), 1)->windows == layout.cards[1].windows);
  CHECK(FindCard(engine.layout(), 2)->windows == layout.cards[0].windows);
  CHECK(engine.layout().tree == layout.tree);
  CHECK(FindCard(engine.layout(), 1)->bounds == layout.cards[0].bounds);
  CHECK(FindCard(engine.layout(), 2)->bounds == layout.cards[1].bounds);
  CHECK(ValidateLayout(engine.layout(), policy).empty());
  engine.Perform(Action::kUndo, 1200);
  CHECK(engine.layout().cards == layout.cards);
  engine.Perform(Action::kRedo, 1400);
  CHECK(FindCard(engine.layout(), 1)->windows == layout.cards[1].windows);
  engine.Perform(Action::kMap, 1600);
  CHECK(engine.layout().cards[0].windows == layout.cards[1].windows);
  CHECK(engine.layout().cards[1].windows == layout.cards[0].windows);

  // A whole stack can also swap with a singleton, in either drag direction.
  // The upper Map slot was a singleton: its new stack reserve must clear the
  // lower slot, which previously held the stack.
  layout.cards[0] = {1, {0, 100, 640, 830}, {101}};
  layout.cards[1] = {2, {0, 950, 640, 830}, {201, 202}};
  CanvasEngine singleton(layout, policy);
  singleton.SetViewport(viewport, 0);
  run_drag(singleton, 1, 2, 2000);
  CHECK(FindCard(singleton.layout(), 1)->windows == layout.cards[1].windows);
  CHECK(FindCard(singleton.layout(), 2)->windows == layout.cards[0].windows);
  CHECK(!Intersects(MapCardFootprint(singleton.layout(),
                                    *FindCard(singleton.layout(), 1)),
                    MapCardFootprint(singleton.layout(),
                                     *FindCard(singleton.layout(), 2)),
                    policy.map_gap));
  run_drag(singleton, 1, 2, 2300);
  CHECK(FindCard(singleton.layout(), 1)->windows == layout.cards[0].windows);
  CHECK(FindCard(singleton.layout(), 2)->windows == layout.cards[1].windows);
  CHECK(singleton.layout().tree == layout.tree);
  CHECK(ValidateLayout(singleton.layout(), policy).empty());
}
void MultitaskEdgeDragMovesWholeStack() {
  Policy policy;
  policy.reduced_motion = true;
  const Bounds viewport{0, 0, 1500, 900};
  Layout start;
  start.mode = Mode::kMultitask;
  start.active = 1;
  start.next_id = 20;
  start.cards = {{1, {0, 60, 640, 830}, {101, 102, 103}},
                 {2, {710, 60, 640, 830}, {201, 202}},
                 {3, {710, 980, 640, 830}, {301}}};
  start.tree = Tile{10, 0, Axis::kAcross, .45,
                    {{11, 1, Axis::kAcross, .5, {}},
                     {12, 0, Axis::kDown, .5,
                      {{13, 2, Axis::kAcross, .5, {}},
                       {14, 3, Axis::kAcross, .5, {}}}}}};
  for (const auto zone : {DropZone::kLeft, DropZone::kRight,
                          DropZone::kTop, DropZone::kBottom}) {
    CanvasEngine engine(start, policy);
    engine.SetViewport(viewport, 0);
    const auto shown = engine.Project(1000).cards;
    const auto source = std::find_if(shown.begin(), shown.end(),
        [](const auto& card) { return card.card == 1; });
    const auto target = std::find_if(shown.begin(), shown.end(),
        [](const auto& card) { return card.card == 2; });
    CHECK(source != shown.end() && target != shown.end());
    if (source == shown.end() || target == shown.end()) continue;
    const auto r = target->bounds;
    Point to;
    if (zone == DropZone::kLeft) to = {r.x + 7, r.y + r.height / 2};
    if (zone == DropZone::kRight) to = {r.right() - 7, r.y + r.height / 2};
    if (zone == DropZone::kTop)
      to = {r.x + r.width / 2, target->hits.title.bottom() + 12};
    if (zone == DropZone::kBottom)
      to = {r.x + r.width / 2, r.bottom() - 7};
    const auto title = source->hits.title;
    engine.PointerDown({title.x + 10, title.y + 10}, 1, 1, 1000);
    engine.PointerMove(to, 1020);
    const auto drop = engine.Project(1020).drop;
    CHECK(drop.valid && drop.card == 2 && drop.zone == zone);
    engine.PointerUp(to, 1, 1040);
    const auto& after = engine.layout();
    CHECK(after.cards.size() == start.cards.size());
    CHECK(FindCard(after, 1) && FindCard(after, 1)->windows == start.cards[0].windows);
    CHECK(FindCard(after, 2) && FindCard(after, 2)->windows == start.cards[1].windows);
    CHECK(FindCard(after, 3) && FindCard(after, 3)->windows == start.cards[2].windows);
    CHECK(after.tree && FindLeaf(*after.tree, 1) &&
          FindLeaf(*after.tree, 1)->id == 11);
    CHECK(Windows(after) == Windows(start));
    CHECK(ValidateLayout(after, policy).empty());
    const auto placed = PlaceTree(*after.tree, viewport, policy);
    CHECK(placed.feasible && placed.panes.size() == start.cards.size());
    engine.Perform(Action::kUndo, 1200);
    CHECK(engine.layout().cards == start.cards);
    CHECK(engine.layout().tree == start.tree);
    engine.Perform(Action::kRedo, 1400);
    CHECK(FindCard(engine.layout(), 1)->windows == start.cards[0].windows);
    engine.Perform(Action::kMap, 1600);
    CHECK(FindCard(engine.layout(), 1)->windows == start.cards[0].windows);
    CHECK(ValidateLayout(engine.layout(), policy).empty());
  }
}

// Stacking onto a pane is one transaction that leaves a consistent stack: one
// undo step, every presented copy keeping the edges its membership calls for
// through the motion, and no spread outliving the move. Eligibility holds at
// every entry point: a window the adapter has not named matches nothing once
// any is named, contexts that arrive mid-drag reach the target at once, and
// only a pointer on the canvas names one.
void MultitaskStackOntoIsOneConsistentTransaction() {
  Policy policy;  // motion on, as in the lab
  const Bounds host{0, 0, 1200, 700};
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {101}},
             {2, {710, 60, 640, 830}, {102, 103, 104}},
             {3, {1420, 60, 640, 830}, {105, 106}}};
  l.active = 1;
  l.mode = Mode::kMultitask;
  l.next_id = 20;
  l.tree = Tile{10, 0, Axis::kAcross, .5,
                {{11, 1, Axis::kAcross, .5, {}},
                 {12, 0, Axis::kAcross, .5,
                  {{13, 2, Axis::kAcross, .5, {}}, {14, 3, Axis::kAcross, .5, {}}}}}};
  CanvasEngine e(l, policy);
  e.SetViewport(host, 0);
  const auto start = e.layout();
  // Undo restores the scene; the press that began a drag selected its card.
  auto restored = [&] {
    return e.layout().cards == start.cards && e.layout().tree == start.tree;
  };
  auto card = [&](Id id, double now) {
    const auto shown = e.Project(now).cards;
    return *std::find_if(shown.begin(), shown.end(),
                         [&](const auto& c) { return c.card == id; });
  };
  auto center = [](Bounds r) { return Point{r.x + r.width / 2, r.y + r.height / 2}; };
  auto press = [&](Id source, double now) {
    const auto title = card(source, now).hits.title;
    e.PointerDown({title.x + 10, title.y + 10}, 1, 1, now);
  };
  auto band_of = [&](Id target, double now) { return center(card(target, now).hits.title); };

  // A single-window source onto a stack, then a stacked source onto a single
  // window: the edges of every presented copy are exact from the first frame
  // to the last, and one undo, redo and undo walk the whole transaction.
  press(1, 1000);
  e.PointerMove(band_of(2, 1000), 1010);
  e.PointerUp(band_of(2, 1000), 1, 1020);
  CHECK(!FindCard(e.layout(), 1) &&
        FindCard(e.layout(), 2)->windows == std::vector<Id>({102, 103, 104, 101}));
  CheckStackEdgesThrough(e, 1020, "stack onto, one onto three");
  e.Perform(Action::kUndo, 2000);
  CHECK(restored());
  CheckStackEdgesThrough(e, 2000, "stack onto undone");
  e.Perform(Action::kRedo, 3000);
  CHECK(!FindCard(e.layout(), 1) && FindCard(e.layout(), 2)->windows.size() == 4);
  e.Perform(Action::kUndo, 4000);
  CHECK(restored());
  press(3, 5000);
  e.PointerMove(band_of(1, 5000), 5010);
  e.PointerUp(band_of(1, 5000), 1, 5020);
  CHECK(FindCard(e.layout(), 3)->windows == std::vector<Id>({105}) &&
        FindCard(e.layout(), 1)->windows == std::vector<Id>({101, 106}));
  CheckStackEdgesThrough(e, 5020, "stack onto, two onto one");
  e.Perform(Action::kUndo, 6000);
  CHECK(restored());

  // A spread opened on the dragged stack mid-drag does not survive the move:
  // it would keep showing a member that has gone.
  press(2, 7000);
  e.PointerMove(band_of(1, 7000), 7010);
  e.Perform(Action::kStackSpread, 7015);
  CHECK(e.stack_spread_open());
  CHECK(e.Project(7015).drop.zone == DropZone::kStack);
  e.PointerUp(band_of(1, 7000), 1, 7020);
  CHECK(FindCard(e.layout(), 1)->windows == std::vector<Id>({101, 104}) &&
        FindCard(e.layout(), 2)->windows == std::vector<Id>({102, 103}));
  // The dragged stack's remaining members spring back, and nothing is left of
  // the spread once they have.
  const auto closing = e.Project(7040).stack_spread;
  CHECK(!e.stack_spread_open() && closing && closing->gathering);
  CHECK(!e.Project(7240).stack_spread);
  e.Perform(Action::kUndo, 8000);
  CHECK(restored() && !e.stack_spread_open());
  // Any committed drop changes the dragged stack's members, so it gathers a
  // spread opened mid-drag: an edge split and a centre swap as well, leaving
  // nothing dimmed.
  const Point drops[] = {{14, 350}, center(card(3, 8100).bounds)};
  for (int i = 0; i < 2; ++i) {
    const double t = 8100 + 400 * i;
    press(2, t);
    e.PointerMove(drops[i], t + 10);
    e.Perform(Action::kStackSpread, t + 15);
    CHECK(e.stack_spread_open());
    e.PointerUp(drops[i], 1, t + 20);
    if (i == 1) {
      CHECK(FindCard(e.layout(), 2)->windows == start.cards[2].windows);
      CHECK(FindCard(e.layout(), 3)->windows == start.cards[1].windows);
    }
    const auto after = e.Project(t + 40);
    CHECK(!e.stack_spread_open() && (!after.stack_spread || after.stack_spread->gathering));
    CHECK(std::none_of(after.cards.begin(), after.cards.end(),
                       [](const auto& c) { return c.dimmed; }));
    CHECK(!e.Project(t + 240).stack_spread);
    e.Perform(Action::kUndo, t + 100);
    CHECK(restored() && !e.stack_spread_open());
  }

  // A window the adapter did not name matches nothing once any is named: the
  // band splits and the centre does not swap, whether the unnamed window is
  // the one dragged, the target's, or a hidden member of either stack.
  const StackContexts named = {{101, "a"}, {102, "a"}, {103, "a"}, {105, "a"}, {106, "a"}};
  e.SetStackContexts(named, 9000);  // 104 is unnamed
  press(1, 9000);
  e.PointerMove(band_of(2, 9000), 9010);
  CHECK(e.Project(9010).drop.zone == DropZone::kTop);
  e.PointerMove(center(card(2, 9000).bounds), 9020);
  CHECK(e.gesture().drop.zone == DropZone::kCenter && !e.gesture().drop.valid &&
        e.Project(9020).drop.card == 0);
  e.PointerMove(band_of(3, 9000), 9030);
  CHECK(e.Project(9030).drop.zone == DropZone::kStack && e.Project(9030).drop.valid);
  e.Cancel(9040);
  press(2, 9100);  // its top, 104, is unnamed
  e.PointerMove(band_of(1, 9100), 9110);
  CHECK(e.Project(9110).drop.zone == DropZone::kTop);
  e.Cancel(9120);
  CHECK(restored());
  auto direct = l;
  CHECK(!StackTop(direct, 1, 2, host, policy, named) && direct.cards == l.cards);
  CHECK(!SwapStacks(direct, 1, 2, named) && direct.cards == l.cards);
  CHECK(StackTop(direct, 1, 3, host, policy, named) && direct.cards.size() == 2);

  // Contexts arriving with a drag in flight reach its target at once.
  e.SetStackContexts({}, 10000);
  press(1, 10000);
  e.PointerMove(band_of(3, 10000), 10010);
  CHECK(e.Project(10010).drop.zone == DropZone::kStack);
  e.SetStackContexts({{101, "a"}, {105, "b"}, {106, "b"}}, 10010);
  CHECK(e.Project(10010).drop.zone == DropZone::kTop);
  e.SetStackContexts({{101, "b"}, {105, "b"}, {106, "b"}}, 10010);
  CHECK(e.Project(10010).drop.zone == DropZone::kStack);
  // The release decides with the contexts at that moment.
  e.SetStackContexts({{101, "a"}, {105, "b"}, {106, "b"}}, 10010);
  e.PointerUp(band_of(3, 10000), 1, 10020);
  CHECK(FindCard(e.layout(), 3)->windows == std::vector<Id>({105, 106}));
  e.Perform(Action::kUndo, 11000);
  CHECK(restored());
  e.SetStackContexts({}, 11000);

  // Only a pointer on the canvas names a target, even where a roomier gutter
  // than inset lets a pane's reach extend past it.
  Policy flush = policy;
  flush.pane_inset = 0;
  CanvasEngine edge(l, flush);
  edge.SetViewport(host, 0);
  const auto at_edge = edge.Project(1000).cards;
  const auto top_pane = std::find_if(at_edge.begin(), at_edge.end(),
                                     [](const auto& c) { return c.card == 2; })->hits.title;
  const auto source_pane = std::find_if(at_edge.begin(), at_edge.end(),
                                        [](const auto& c) { return c.card == 1; })->bounds;
  edge.PointerDown({source_pane.x + 10, source_pane.y + 10}, 1, 1, 1000);
  edge.PointerMove({top_pane.x + top_pane.width / 2, top_pane.y - 4}, 1010);
  CHECK(edge.gesture().drop.card == 2 && edge.gesture().drop.zone != DropZone::kStack);
  edge.PointerMove({top_pane.x + top_pane.width / 2, top_pane.y + 4}, 1020);
  CHECK(edge.gesture().drop.zone == DropZone::kStack && edge.gesture().drop.valid);
  edge.Cancel(1030);
  // Map docks of either card are released with the edit.
  auto docked = l;
  docked.map_docks = {{50, 1, 2, Axis::kAcross, 2}};
  CHECK(StackTop(docked, 1, 2, host, policy) && docked.map_docks.empty() &&
        ValidateLayout(docked, policy).empty());
}

// A retained page keeps its working viewport, fitted inside the saved Map
// slot. Linked groups keep their existing Map presentation rules.
void CheckPagesKeepTheirShapeInMap(const MotionFrame& shown, const CanvasEngine& engine) {
  CHECK(engine.layout().mode == Mode::kMap);
  CHECK(ValidateLayout(engine.layout(), engine.policy()).empty());
  const auto map = engine.DestinationFrame(0);
  int pages = 0;
  for (const auto& page : shown.samples) {
    if (page.role != MotionRole::kPane || FindMapDock(engine.layout(), page.card)) continue;
    const auto sample = std::ranges::find(map.samples, page.window, &MotionSample::window);
    CHECK(sample != map.samples.end());
    if (sample == map.samples.end()) continue;
    ++pages;
    CHECK(sample->fit_content);
    CHECK(sample->content_extent == page.content_extent);
  }
  CHECK(pages > 0);
}
// Recorded native journey: a divider authored two rows of three panes. The
// returning pages' preferred shapes exceed the row footprint; overlap repair
// must not put the middle pane to the left of the first pane.
void MultitaskReturnPreservesTheAuthoredRows() {
  auto layout = ExampleScene("two-row-desk");
  const std::array<Bounds, 6> authored{{
      {0, 60, 735, 931}, {805, 60, 608, 931}, {1483, 60, 605, 931},
      {0, 1151, 636, 729}, {706, 1151, 656, 729},
      {1432, 1151, 656, 729}}};
  for (std::size_t i = 0; i < authored.size(); ++i)
    layout.cards[i].bounds = authored[i];
  const auto leaf = [](Id id, Id card) {
    return Tile{id, card, Axis::kAcross, .5, {}};
  };
  layout.tree = Tile{
      105, 0, Axis::kDown, .5513513513513514,
      {{106, 0, Axis::kAcross, .3726053639846743,
        {leaf(107, 1), {108, 0, Axis::kAcross, .5, {leaf(109, 2), leaf(110, 3)}}}},
       {111, 0, Axis::kAcross, .3276699029126214,
        {leaf(112, 4), {113, 0, Axis::kAcross, .5, {leaf(114, 5), leaf(115, 6)}}}}}};
  layout.next_id = 116;
  layout.mode = Mode::kMultitask;
  Policy policy;
  policy.reduced_motion = true;
  CanvasEngine engine(layout, policy);
  engine.SetViewport({18, 92, 984, 764}, 0);
  const auto check_fitted_pages = [&](const MotionFrame& working, double now) {
    const auto map = engine.DestinationFrame(now);
    std::size_t pages = 0;
    for (const auto& page : working.samples) {
      if (page.role != MotionRole::kPane) continue;
      const auto sample = std::find_if(map.samples.begin(), map.samples.end(),
          [&](const MotionSample& item) { return item.window == page.window; });
      CHECK(sample != map.samples.end());
      if (sample == map.samples.end()) continue;
      ++pages;
      CHECK(sample->fit_content);
      CHECK(sample->content_extent == page.content_extent);
      const auto slot = MotionContentBounds(sample->bounds, Mode::kMap, policy);
      const auto fitted = MotionSampleContentBounds(*sample, Mode::kMap, policy);
      constexpr double epsilon = 1e-6;
      CHECK(fitted.x >= slot.x - epsilon && fitted.y >= slot.y - epsilon);
      CHECK(fitted.right() <= slot.right() + epsilon &&
            fitted.bottom() <= slot.bottom() + epsilon);
      CHECK(Near(fitted.width, slot.width) || Near(fitted.height, slot.height));
      CHECK(Near(fitted.width / page.content_extent.width,
                 fitted.height / page.content_extent.height));
    }
    CHECK(pages == authored.size());
  };
  const auto before = engine.layout();
  const auto first_working = engine.DestinationFrame(1900);
  engine.Perform(Action::kMap, 2000);
  check_fitted_pages(first_working, 2000);
  CHECK(engine.layout().mode == Mode::kMap);
  CHECK(engine.layout().tree == before.tree);
  CHECK(Windows(engine.layout()) == Windows(before));
  CHECK(engine.layout().cards == before.cards);
  CHECK(ValidateLayout(engine.layout(), engine.policy()).empty());

  // The user then returns to Multitask, resizes the host and swaps the first
  // two pages. A swap changes membership, not the slots edited by the divider.
  engine.Perform(Action::kMap, 3000);
  engine.SetViewport({18, 92, 1244, 864}, 3100);
  const auto tiled = engine.Project(3200).cards;
  CHECK(tiled.size() == 6);
  if (tiled.size() != 6) return;
  const auto& first = tiled[0];
  const auto& second = tiled[1];
  const Point from{first.bounds.x + 12, first.bounds.y + 15};
  const Point to{second.bounds.x + second.bounds.width / 2,
                 second.bounds.y + second.bounds.height / 2};
  engine.PointerDown(from, 1, 1, 3200);
  engine.PointerMove(to, 3230);
  engine.PointerUp(to, 1, 3260);
  const auto swapped = engine.layout();
  CHECK(Top(*FindCard(swapped, first.card)) == second.window);
  CHECK(Top(*FindCard(swapped, second.card)) == first.window);
  const auto swapped_working = engine.DestinationFrame(3600);
  engine.Perform(Action::kMap, 3700);
  check_fitted_pages(swapped_working, 3700);
  CHECK(engine.layout().mode == Mode::kMap);
  CHECK(engine.layout().tree == swapped.tree);
  CHECK(engine.layout().cards == swapped.cards);
  CHECK(ValidateLayout(engine.layout(), engine.policy()).empty());
}

void RepackingAfterSwapAndSplitKeepsMapCardsUsable() {
  // Captured Map geometry from a three-pane Lab selection: two cards sit
  // above the third. After a whole-stack swap and divider edit, the lower pane is
  // dropped beneath the upper-right pane. The new tall-left tree must not
  // turn the left card into a nearly band-height Map window.
  const Bounds viewport{18, 92, 984, 764};
  Policy policy;
  Layout layout;
  layout.mode = Mode::kMultitask;
  layout.active = 5;
  layout.next_id = 186;
  layout.cards = {
      {5, {-6325.98, 287.38, 1376.50, 1320.98}, {1002, 10001}},
      {163, {-4929.48, 104.34, 1465.78, 1326.91}, {10004}},
      {1, {-5358.45, 1684.36, 1573.18, 1036.53}, {1000}}};
  layout.tree = Tile{
      180, 0, Axis::kDown, .6,
      {{181, 0, Axis::kAcross, .5,
        {{182, 5, Axis::kAcross, .5, {}},
         {183, 163, Axis::kAcross, .5, {}}}},
       {184, 1, Axis::kAcross, .5, {}}}};
  // Drive the center drop through PointerUp, then resize and return to Map.
  // It must not convert a membership-only swap into a Map size edit.
  auto pointer_policy = policy;
  pointer_policy.reduced_motion = true;
  CanvasEngine pointer(layout, pointer_policy);
  pointer.SetViewport(viewport, 0);
  const auto displayed = pointer.Project(1000).cards;
  const auto source = std::find_if(displayed.begin(), displayed.end(),
      [](const auto& card) { return card.card == 5; });
  const auto target = std::find_if(displayed.begin(), displayed.end(),
      [](const auto& card) { return card.card == 163; });
  CHECK(source != displayed.end() && target != displayed.end());
  if (source != displayed.end() && target != displayed.end()) {
    const Point from{source->bounds.x + 12, source->bounds.y + 15};
    const Point to{target->bounds.x + target->bounds.width / 2,
                   target->bounds.y + target->bounds.height / 2};
    pointer.PointerDown(from, 1, 1, 1000);
    pointer.PointerMove(to, 1030);
    pointer.PointerUp(to, 1, 1060);
    CHECK(Top(*FindCard(pointer.layout(), 5)) == 10004);
    CHECK(FindCard(pointer.layout(), 5)->bounds ==
          FindCard(layout, 5)->bounds);
    const auto dividers = pointer.Project(2000).dividers;
    CHECK(!dividers.empty());
    if (!dividers.empty()) {
      CHECK(pointer.MoveDividerByKeyboard(dividers.front().node, 24, 2100));
      const auto resized = pointer.layout();
      pointer.Perform(Action::kMap, 2300);
      CHECK(pointer.layout().mode == Mode::kMap);
      CHECK(pointer.layout().cards == resized.cards);
      CHECK(FindCard(pointer.layout(), 5)->bounds.width <=
            1.6 * FindCard(layout, 5)->bounds.width);
    }
  }
  CHECK(SwapStacks(layout, 5, 163));
  const auto before_divider = layout;
  layout.tree->ratio = .55;
  layout.cards = MapAfterMultitaskEdit(layout, before_divider.cards, viewport,
                                       policy, {}, &*before_divider.tree);
  const auto before_drop = layout;
  CHECK(Top(*FindCard(before_drop, 5)) == 10004);
  CHECK(FindCard(before_drop, 5)->bounds.width <=
        1.6 * FindCard(before_divider, 5)->bounds.width);
  CHECK(SplitTop(layout, 1, 163, DropZone::kBottom, viewport, policy));
  layout.cards = MapAfterMultitaskEdit(layout, before_drop.cards, viewport,
                                       policy, {}, &*before_drop.tree);
  CHECK(ValidateLayout(layout, policy).empty());
  CHECK(Windows(layout) == Windows(before_drop));
  // A tall-left branch beside two stacked panes cannot preserve equal Map
  // edges with every card at or below the height ceiling. It keeps the
  // committed Multitask edit and the valid saved Map slots instead.
  const auto ceiling = MapMaxCardHeight(policy);
  for (const auto& card : layout.cards)
    CHECK(card.bounds.height <= ceiling + 1e-5);
  const auto left = FindCard(layout, 5)->bounds;
  CHECK(left.width <= 1.6 * FindCard(before_drop, 5)->bounds.width);
  CHECK(left.height <= 1.5 * FindCard(before_drop, 5)->bounds.height);
  const auto right_top = FindCard(layout, 163)->bounds;
  const auto right_bottom = FindCard(layout, 1)->bounds;
  CHECK(right_top.bottom() + policy.map_gap <= right_bottom.y + 1e-5);
  for (const auto& card : layout.cards)
    for (const auto& other : layout.cards)
      if (card.id != other.id)
        CHECK(!Intersects(card.bounds, other.bounds));
  // The top subdivision has the same infeasible shared-height shape. It must
  // still place the source above the target when returning to Map.
  auto top_split = before_drop;
  CHECK(SplitTop(top_split, 1, 163, DropZone::kTop, viewport, policy));
  top_split.cards = MapAfterMultitaskEdit(top_split, before_drop.cards,
                                         viewport, policy, {},
                                         &*before_drop.tree);
  CHECK(ValidateLayout(top_split, policy).empty());
  CHECK(Windows(top_split) == Windows(before_drop));
  for (const auto& card : top_split.cards)
    CHECK(card.bounds.height <= ceiling + 1e-5);
  CHECK(FindCard(top_split, 1)->bounds.bottom() + policy.map_gap <=
        FindCard(top_split, 163)->bounds.y + 1e-5);
  const auto repeated = MapFromTiles(layout, layout.cards, viewport, policy,
                                     {}, &*layout.tree);
  CHECK(repeated && *repeated == layout.cards);
  CanvasEngine engine(layout, policy);
  engine.SetViewport(viewport, 0);
  const auto authored = engine.layout();
  engine.Perform(Action::kMap, 1000);
  CHECK(engine.layout().mode == Mode::kMap);
  CHECK(engine.layout().cards == authored.cards);
  for (const auto& card : engine.layout().cards)
    CHECK(card.bounds.height <= MapMaxCardHeight(policy) + 1e-5);
}

void MultitaskResizeCannotLeaveOversizedMapCards() {
  Policy policy;
  policy.reduced_motion = true;
  const Bounds host{0, 0, 1000, 700};
  const Bounds map = AllocateCanvasViewport(host, Mode::kMap).bounds;
  const double ceiling = kBandHeight *
      policy.map_max_canvas_height_fraction / (1 - 2 * kMapCanvasMargin);
  Layout before;
  before.mode = Mode::kMultitask;
  before.active = 1;
  before.cards = {{1, {100, 100, 1200, 900}, {101}},
                  {2, {100, 1020, 1200, 900}, {102}}};
  before.tree = Tile{10, 0, Axis::kDown, .5,
                     {{11, 1, Axis::kAcross, .5, {}},
                      {12, 2, Axis::kAcross, .5, {}}}};
  auto changed = before;
  changed.tree->ratio = .8;  // A tall upper Multitask pane.
  const auto projected = MapFromTiles(changed, before.cards, host, policy,
                                      map, &*before.tree);
  CHECK(projected.has_value());
  if (!projected) return;
  CheckMirrored(changed, host, *projected, &before, Axis::kDown);
  for (const auto& card : *projected)
    CHECK(card.bounds.height <= ceiling + 1e-5);
  changed.cards = *projected;
  const auto repeated = MapFromTiles(changed, changed.cards, host, policy,
                                     map, &*changed.tree);
  CHECK(repeated && *repeated == changed.cards);
  CanvasEngine engine(changed, policy);
  engine.SetViewport(host, 0);
  engine.Perform(Action::kMap, 1000);
  CHECK(engine.layout().mode == Mode::kMap);
  for (const auto& card : engine.layout().cards)
    CHECK(card.bounds.height <= ceiling + 1e-5);
  // A saved layout from before the cap can also contain an oversized card.
  auto legacy = before;
  FindCard(legacy, 1)->bounds.height = 1400;
  FindCard(legacy, 2)->bounds.y = 1520;
  CanvasEngine reopened(legacy, policy);
  reopened.SetViewport(host, 0);
  reopened.Perform(Action::kMap, 1000);
  CHECK(FindCard(reopened.layout(), 1)->bounds.height <= ceiling + 1e-5);
  CHECK(FindCard(reopened.layout(), 2)->bounds.height <= ceiling + 1e-5);
}

void MapProjectionClampsAndPacksDividerColumns() {
  Policy policy;
  const Bounds viewport{0, 0, 1000, 700};
  Layout layout;
  layout.cards = {{1, {100, 200, 500, 600}, {101}},
                  {2, {620, 200, 500, 600}, {102}},
                  {3, {100, 820, 1020, 200}, {103}},
                  {4, {1250, 200, 500, 600}, {104}}};
  layout.active = 1;
  layout.mode = Mode::kMultitask;
  layout.tree = Tile{10, 0, Axis::kDown, .72,
                     {{11, 0, Axis::kAcross, .22,
                       {{12, 1, Axis::kAcross, .5, {}},
                        {13, 2, Axis::kAcross, .5, {}}}},
                      {14, 3, Axis::kAcross, .5, {}}}};
  const auto before = layout;
  const auto projected = MapFromTiles(layout, before.cards, viewport, policy);
  CHECK(projected.has_value());
  if (!projected) return;
  CHECK(layout == before);
  CheckMirrored(layout, viewport, *projected);
  auto mapped = layout;
  mapped.cards = *projected;
  const auto a = FindCard(mapped, 1)->bounds;
  const auto b = FindCard(mapped, 2)->bounds;
  const auto c = FindCard(mapped, 3)->bounds;
  const auto peer = FindCard(mapped, 4)->bounds;
  CHECK(Near(a.x, 100) && Near(a.y, 200));
  CHECK(Near(b.x - a.right(), 20));
  CHECK(Near(c.y - a.bottom(), 20));
  CHECK(Near(c.width, a.width + 20 + b.width));
  CHECK(a.width < 1000 && c.width < 2000);
  CHECK(peer.x >= c.right() + policy.map_gap - 1e-5);
  layout.cards = *projected;
  for (int i = 0; i < 5; ++i) {
    const auto repeated = MapFromTiles(layout, layout.cards, viewport, policy,
                                       {}, &*layout.tree);
    CHECK(repeated && *repeated == layout.cards);
  }
  CHECK(!MapFromTiles(layout, layout.cards, {0, 0, 300, 100}, policy,
                      {}, &*layout.tree));
}
void MultitaskMapEdits() {
  const Bounds viewport{18, 92, 1244, 864};
  Policy p;
  auto layout = ExampleScene("two-row-desk");
  layout.cards.push_back({7, {10000, 80, 640, 830}, {1006}});
  const Tile a{100, 3, Axis::kAcross, .5, {}},
             b{101, 1, Axis::kAcross, .5, {}},
             c{102, 4, Axis::kAcross, .5, {}},
             d{103, 2, Axis::kAcross, .5, {}};
  layout.tree = Tile{
      106,
      0,
      Axis::kAcross,
      .4,
      {{104, 0, Axis::kDown, .25, {a, b}}, {105, 0, Axis::kDown, .6, {c, d}}}};
  layout.mode = Mode::kMultitask;
  const auto original = layout;
  auto map = MapFromTiles(layout, layout.cards, viewport, p);
  CHECK(map.has_value());
  if (!map) return;
  CHECK(layout == original);  // Projection never mutates its inputs.
  CheckMirrored(layout, viewport, *map);
  layout.cards = *map;
  CHECK(FindCard(layout, 5)->bounds != FindCard(original, 5)->bounds);
  CHECK(FindCard(layout, 7)->bounds == FindCard(original, 7)->bounds);
  for (int i = 0; i < 30; ++i) {
    map = MapFromTiles(layout, layout.cards, viewport, p, {}, &*layout.tree);
    CHECK(map.has_value());
    if (!map) return;
    for (std::size_t j = 0; j < map->size(); ++j) {
      const auto x = (*map)[j].bounds, y = layout.cards[j].bounds;
      CHECK(Near(x.x, y.x) && Near(x.y, y.y) && Near(x.width, y.width) &&
            Near(x.height, y.height));
    }
    layout.cards = *map;
  }
  for (auto zone :
       {DropZone::kLeft, DropZone::kRight, DropZone::kTop, DropZone::kBottom}) {
    auto split = ExampleScene("parent-with-children");
    Id next = 100;
    split.tree = BuildTiles(split.cards, viewport, p, &next);
    split.next_id = next;
    split.mode = Mode::kMultitask;
    const auto before = split;
    CHECK(SplitTop(split, 1, 2, zone, viewport, p));
    auto result = MapFromTiles(split, before.cards, viewport, p);
    const bool vertical = zone == DropZone::kTop || zone == DropZone::kBottom;
    CHECK(result.has_value() || vertical);
    if (result) {
      CheckMirrored(split, viewport, *result);
    } else {
      // A third stacked row can require a page taller than the Map cap.
      split.cards = MapAfterMultitaskEdit(split, before.cards, viewport, p);
      CHECK(ValidateLayout(split, p).empty());
      CHECK(Windows(split) == Windows(before));
    }
  }
  CanvasEngine e(ExampleScene("two-row-desk"));
  e.SetViewport(viewport, 0);
  e.Perform(Action::kTileAll, 1000);
  const auto before = e.layout();
  const auto divider = e.Project(2000).dividers.front();
  Point start{divider.hit.x + divider.hit.width *
                                  (divider.axis == Axis::kAcross ? .5 : .75),
              divider.hit.y + divider.hit.height *
                                  (divider.axis == Axis::kAcross ? .75 : .5)};
  Point end{start.x + (divider.axis == Axis::kAcross ? 60 : 0),
            start.y + (divider.axis == Axis::kDown ? 60 : 0)};
  e.PointerDown(start, 1, 1, 2000);
  e.PointerMove(end, 2010);
  CHECK(e.layout().cards ==
        before.cards);  // A preview is not an authored edit.
  e.Cancel();
  CHECK(e.layout() == before);
  const auto moving = e.Project(2100).dividers.front();
  start = {moving.hit.x + moving.hit.width * (moving.axis == Axis::kAcross ? .5 : .75),
           moving.hit.y + moving.hit.height * (moving.axis == Axis::kAcross ? .75 : .5)};
  end = {start.x + (moving.axis == Axis::kAcross ? 60 : 0),
         start.y + (moving.axis == Axis::kDown ? 60 : 0)};
  e.PointerDown(start, 1, 1, 2100);
  e.PointerUp(end, 1, 2120);
  const auto after = e.layout();
  CHECK(after.cards != before.cards);
  CheckMirrored(after, viewport, after.cards, &before, moving.axis);
  e.Perform(Action::kUndo, 2300);
  CHECK(e.layout() == before);
  e.Perform(Action::kRedo, 2400);
  CHECK(e.layout() == after);
  // Map keeps each tile's page shape, and later the focused page's.
  auto shown = StaticMotionFrame(e.layout(), e.viewport(), e.policy(), 2500);
  e.Perform(Action::kMap, 2500);
  CheckPagesKeepTheirShapeInMap(shown, e);
  CHECK(Windows(e.layout()) == Windows(after));
  e.Perform(Action::kMap, 2800);
  e.Perform(Action::kFocus, 3100);
  shown = StaticMotionFrame(e.layout(), e.viewport(), e.policy(), 3400);
  e.Perform(Action::kMap, 3400);
  CheckPagesKeepTheirShapeInMap(shown, e);
  CHECK(Windows(e.layout()) == Windows(after));
  auto invalid = original;
  invalid.tree.reset();
  CHECK(!MapFromTiles(invalid, original.cards, viewport, p));
  CHECK(!MapFromTiles(original, original.cards, {0, 0, 0, 800}, p));
  for (int n = 1; n <= 24; ++n) {
    Layout generated;
    for (int i = 0; i < n; ++i)
      generated.cards.push_back({static_cast<Id>(i + 1),
                                 {i * 600.0, 2200, 500, 700},
                                 {static_cast<Id>(1000 + i)}});
    generated.active = 1;
    generated.tree =
        BuildTiles(generated.cards, {0, 0, 1920, 1080}, p, &generated.next_id);
    generated.mode = Mode::kMultitask;
    auto projected =
        MapFromTiles(generated, generated.cards, {0, 0, 1920, 1080}, p);
    // The last four balanced grids require more than the fixed band once
    // every card keeps the page aspect and its minimum chrome height.
    CHECK(projected.has_value() == (n <= 20));
    if (projected) CheckMirrored(generated, {0, 0, 1920, 1080}, *projected);
  }
}
void MapDocking() {
  Policy p{.linking_enabled = true};
  p.reduced_motion = true;
  const Bounds viewport{0, 0, 1500, 1000};
  for (auto zone :
       {DropZone::kLeft, DropZone::kRight, DropZone::kTop, DropZone::kBottom}) {
    auto l = ExampleScene("two-row-desk");
    const auto original = l;
    CHECK(!JoinMapDock(l, 1, {}, p));
    CHECK(l == original);
    CHECK(JoinMapDock(l, 1, {2, zone, {}, true}, p));
    CHECK(l.map_docks.size() == 1);
    CHECK(ValidateLayout(l, p).empty());
    CHECK(Windows(l) == Windows(original));
    const auto joined = l;
    auto expanded = l;
    CHECK(JoinMapDock(expanded, 3, {2, zone, {}, true}, p));
    CHECK(ValidateLayout(expanded, p).empty());
    CHECK(l == joined);
    const auto dock = l.map_docks.front();
    auto r = MapDockBounds(l, dock);
    r.width += 200;
    r.height += 200;
    CHECK(ResizeMapDock(l, dock.id, r, p));
    l.cards = RepairMapGroups(l, 2, p.map_gap);
    CHECK(ValidateLayout(l, p).empty());
    const auto outer = MapDockBounds(l, dock);
    CHECK(
        ResizeMapDockDivider(l, dock.id, {outer.x - 1000, outer.y - 1000}, p));
    CHECK(ValidateLayout(l, p).empty());
    CHECK(MapDockBounds(l, dock) == outer);
    CHECK(Near(
        dock.axis == Axis::kAcross ? FindCard(l, dock.first)->bounds.width
                                   : FindCard(l, dock.first)->bounds.height,
        dock.axis == Axis::kAcross ? p.map_min_width : p.map_min_height));
    auto bad = l;
    bad.map_docks.push_back(dock);
    CHECK(!ValidateLayout(bad, p).empty());
    bad = l;
    FindCard(bad, dock.second)->bounds.x += 1;
    CHECK(!ValidateLayout(bad, p).empty());
  }
  auto l = ExampleScene("two-row-desk");
  CanvasEngine e(l, p);
  e.SetViewport(viewport, 0);
  const auto a = e.Project(0).cards.front();
  const Point start{a.bounds.x + 12, a.bounds.y + 15};
  const Point end{start.x + (710 - 640) * MapScale(e.viewport()), start.y};
  e.PointerDown(start, 1, 1, 1000);
  e.PointerMove(end, 1100);
  CHECK(e.gesture().dock_hold.contact.valid);
  CHECK(!e.gesture().dock_hold.armed);
  e.Tick(1101);
  CHECK(e.Project(1351).dock_progress == .5);
  e.Tick(1600);
  CHECK(e.layout().map_docks.empty());
  e.Cancel();
  CHECK(e.layout() == l);
  e.PointerDown(start, 1, 1, 2000);
  e.PointerMove(end, 2100);
  e.PointerMove({end.x + 4, end.y}, 2490);  // Jitter beyond slop restarts hold.
  e.Tick(2491);
  CHECK(e.layout().map_docks.empty());
  e.Tick(2991);
  CHECK(e.layout().map_docks.size() == 1);
  CHECK(ValidateLayout(e.layout(), p).empty());
  const auto joined = e.layout();
  e.PointerUp(end, 1, 3000);
  CHECK(e.layout() == joined);
  CanvasEngine early(l, p);
  early.SetViewport(viewport, 0);
  early.PointerDown(start, 1, 1, 1000);
  early.PointerMove(end, 1100);
  early.PointerUp(end, 1, 1599);
  early.Tick(2000);
  CHECK(early.layout().map_docks.empty());
  CHECK(ValidateLayout(early.layout(), p).empty());
  auto boundary = l;
  FindCard(boundary, 2)->bounds = {0, 590, 640, 600};
  CHECK(!FindMapDockTarget(boundary, 1, {0, 0, 640, 600}).valid);
  for (int i = 0; i < 100; ++i) {
    auto generated = l;
    CHECK(JoinMapDock(generated, 1, {2, DropZone::kLeft, {}, true}, p));
    CHECK(JoinMapDock(generated, 4, {5, DropZone::kLeft, {}, true}, p));
    auto frame = MapDockBounds(generated, generated.map_docks.front());
    frame.x += i * 31;
    frame.y += i * 20;
    frame.width += i * 17;
    frame.height += i * 14;
    CHECK(ResizeMapDock(generated, generated.map_docks.front().id, frame, p));
    generated.cards = RepairMapGroups(generated, 2, p.map_gap);
    CHECK(ValidateLayout(generated, p).empty());
    CHECK(RepairMapGroups(generated, 2, p.map_gap) == generated.cards);
  }
  for (Id member : {Id{1}, Id{2}}) {
    const auto r = ProjectMap(FindCard(e.layout(), member)->bounds, e.viewport(),
                              e.layout().camera_x, e.layout().camera_y);
    const Point title{r.x + 12, r.y + 15};
    const auto before = e.layout();
    e.PointerDown(title, 1, 1, 3100);
    e.PointerUp({title.x + 30, title.y + 30}, 1, 3120);
    CHECK(ValidateLayout(e.layout(), p).empty());
    const double dx =
        FindCard(e.layout(), 1)->bounds.x - FindCard(before, 1)->bounds.x;
    CHECK(Near(
        dx, FindCard(e.layout(), 2)->bounds.x - FindCard(before, 2)->bounds.x));
    CHECK(dx > 0);
  }
  auto view = e.Project(3200);
  CHECK(ZeroBandAtLine(view.dividers.front()));
  const auto seam = view.dividers.front().hit;
  Point middle{seam.x + seam.width / 2, seam.y + seam.height * .75};
  const auto before = e.layout();
  e.PointerDown(middle, 1, 1, 3200);
  CHECK(e.gesture().kind == GestureKind::kDockDivider);
  e.PointerUp({middle.x + 20, middle.y}, 1, 3220);
  CHECK(FindCard(e.layout(), 1)->bounds.width >
        FindCard(before, 1)->bounds.width);
  CHECK(MapDockBounds(e.layout(), e.layout().map_docks.front()) ==
        MapDockBounds(before, before.map_docks.front()));
  CHECK(ValidateLayout(e.layout(), p).empty());
  e.Perform(Action::kUnlink, 3300);
  CHECK(e.layout().map_docks.empty());
  CHECK(ValidateLayout(e.layout(), p).empty());
  e.Perform(Action::kUndo, 3400);
  CHECK(e.layout().map_docks.size() == 1);
  e.Perform(Action::kRedo, 3500);
  CHECK(e.layout().map_docks.empty());
  e.Perform(Action::kUndo, 3600);
  const auto docked = e.layout();
  e.Perform(Action::kTileAll, 3700);
  const auto tiled_pages = StaticMotionFrame(e.layout(), e.viewport(), e.policy(), 3800);
  e.Perform(Action::kMap, 3800);
  // The linked group returns with its own Map geometry; any other window
  // keeps the shape of the page Multitask showed.
  CHECK(e.layout().map_docks == docked.map_docks);
  for (Id member : MapDockMembers(docked, docked.map_docks.front())) {
    const auto returned = FindCard(e.layout(), member)->bounds;
    const auto linked = FindCard(docked, member)->bounds;
    CHECK(Near(returned.width, linked.width) && Near(returned.height, linked.height));
  }
  if (std::ranges::any_of(docked.cards, [&](const Card& c) { return !FindMapDock(docked, c.id); }))
    CheckPagesKeepTheirShapeInMap(tiled_pages, e);
  e.ClosedWindow(1000, true, 3900);
  CHECK(e.layout().map_docks.empty());
  CHECK(ValidateLayout(e.layout(), p).empty());
}
void SpacingAndVerticalMargin() {
  auto l = ExampleScene("two-row-desk");
  const auto spacing = MapSpacing(l.cards, 20);
  CHECK(Near(spacing.width, 70) && Near(spacing.height, 160));
  l.cards[0].bounds.y += 25;
  l.cards[1].bounds.y += 70;
  Policy p;
  p.reduced_motion = true;
  CanvasEngine e(l, p);
  const Bounds viewport{0, 0, 1500, 1000};
  e.SetViewport(viewport, 0);
  e.Perform(Action::kTileAll, 1000);
  const auto before = e.layout();
  const auto panes = e.Project(1000).cards;
  const auto a = panes[0], b = panes[1];
  e.PointerDown({a.bounds.x + 12, a.bounds.y + 15}, 1, 1, 1100);
  e.PointerUp(
      {b.bounds.x + b.bounds.width / 2, b.bounds.y + b.bounds.height / 2}, 1,
      1200);
  CHECK(e.layout().cards != before.cards);
  for (const auto& c : before.cards)
    CHECK(FindCard(e.layout(), c.id)->bounds == c.bounds);
  CHECK(Top(*FindCard(e.layout(), a.card)) == b.window);
  const auto tiled_pages = StaticMotionFrame(e.layout(), e.viewport(), e.policy(), 1300);
  e.Perform(Action::kMap, 1300);
  CheckPagesKeepTheirShapeInMap(tiled_pages, e);
  const auto map_cards = e.layout().cards;
  e.Wheel(0, 1000, 1400);
  CHECK(e.layout().camera_y < 0 && e.layout().camera_y > -kMapVerticalMargin);
  e.Wheel(0, -1000, 1500);
  CHECK(Near(e.layout().camera_y, 0));
  CHECK(e.layout().cards == map_cards);
  const auto r =
      ProjectMap({12, 40, 100, 100}, e.viewport(), 8, e.layout().camera_y);
  const auto world = ToWorld({r.x, r.y}, e.viewport(), 8, e.layout().camera_y);
  CHECK(Near(world.x, 12) && Near(world.y, 40));
  CHECK(ValidateLayout(e.layout(), p).empty());
  l.camera_y = kMapVerticalMargin + 1;
  CHECK(!ValidateLayout(l, p).empty());
}
void ContactAndLinkedFocus() {
  Policy p{.linking_enabled = true};
  p.reduced_motion = true;
  const Bounds viewport{0, 0, 1600, 1000};
  for (auto zone :
       {DropZone::kLeft, DropZone::kRight, DropZone::kTop, DropZone::kBottom}) {
    Layout l;
    const bool across = zone == DropZone::kLeft || zone == DropZone::kRight;
    const bool before = zone == DropZone::kLeft || zone == DropZone::kTop;
    const Bounds target{1000, 1000, 640, 830};
    Bounds source = across ? Bounds{before ? 280.0 : 1720.0, 1829, 640, 830}
                           : Bounds{1639, before ? 90.0 : 1910.0, 640, 830};
    l.cards = {{1, source, {1000}},
               {2, target, {1001}},
               {3, {3500, 0, 640, 830}, {1002}}};
    l.active = 1;
    // A gap does not count as contact, even when it is under one screen pixel.
    auto near = source;
    if (across)
      near.x = before ? target.x - near.width - .1 : target.right() + .1;
    else
      near.y = before ? target.y - near.height - .1 : target.bottom() + .1;
    CHECK(!FindMapDockTarget(l, 1, near).valid);
    CanvasEngine e(l, p);
    e.SetViewport(viewport, 0);
    const auto r = ProjectMap(source, e.viewport(), l.camera_x);
    Point start{r.x + 12, r.y + 15};
    const double delta = (before ? 200 : -200) * MapScale(e.viewport());
    Point end{start.x + (across ? delta : 0), start.y + (across ? 0 : delta)};
    e.PointerDown(start, 1, 1, 1000);
    e.PointerMove(
        end,
        1100);  // Press well into the neighbor, with 1 DIP of side overlap.
    CHECK(e.gesture().dock_hold.contact.zone == zone);
    CHECK(e.gesture().dock_hold.contact.valid);
    const auto a = FindCard(e.layout(), 1)->bounds,
               b = FindCard(e.layout(), 2)->bounds;
    CHECK(across ? Near(before ? a.right() : a.x, before ? b.x : b.right())
                 : Near(before ? a.bottom() : a.y, before ? b.y : b.bottom()));
    CHECK(ValidateLayout(e.layout(), p).empty());
    // Any actual window movement restarts the hold, even with a nearly still
    // pointer.
    Point jitter{end.x + (across ? (before ? .5 : -.5) : 0),
                 end.y + (across ? 0 : (before ? .5 : -.5))};
    e.PointerMove(jitter, 1500);
    e.Tick(1501);
    e.Tick(2000);
    CHECK(e.layout().map_docks.empty());
    e.PointerUp(jitter, 1,
                2001);  // Exact deadline also commits between display ticks.
    CHECK(e.layout().map_docks.size() == 1);
    CHECK(ValidateLayout(e.layout(), p).empty());
    if (e.layout().map_docks.empty()) continue;
    const auto dock = e.layout().map_docks.front();
    e.Perform(Action::kFocus, 2300);
    auto focused = e.Project(2400);
    CHECK(focused.cards.size() == 2);
    CHECK(focused.unlink_controls.size() == 1);
    CHECK(focused.dividers.size() == 1);
    Cover(PlaceMapDock(e.layout(), dock, viewport, p), viewport);
    CHECK(e.surface_policy().surfaces().at(1000).mode ==
          SurfaceMode::kResumePending);
    CHECK(e.surface_policy().surfaces().at(1001).mode ==
          SurfaceMode::kResumePending);
    CHECK(e.surface_policy().surfaces().at(1002).mode == SurfaceMode::kHidden);
    CHECK(ZeroBandAtLine(focused.dividers.front()));
    const auto seam = focused.dividers.front().line;
    const auto control = focused.unlink_controls.front().bounds;
    CHECK(Near(control.x + control.width / 2, seam.x + seam.width / 2));
    CHECK(Near(control.y + control.height / 2, seam.y + seam.height / 2));
    Point grip{seam.x + seam.width * .75, seam.y + seam.height * .75};
    e.PointerDown(grip, 1, 1, 2500);
    CHECK(e.gesture().kind == GestureKind::kDockDivider);
    e.PointerUp({grip.x + (across ? 10 : 0), grip.y + (across ? 0 : 10)}, 1,
                2520);
    CHECK(ValidateLayout(e.layout(), p).empty());
    CHECK(e.Project(2600).cards.size() == 2);
    focused = e.Project(2600);
    const auto button = focused.unlink_controls.front().bounds;
    e.PointerDown({button.x + button.width / 2, button.y + button.height / 2},
                  1, 1, 2700);
    CHECK(e.layout().map_docks.empty());
    CHECK(e.layout().active == 1);
    CHECK(e.Project(2800).cards.size() == 1);
    CHECK(e.surface_policy().surfaces().at(1001).mode == SurfaceMode::kHidden);
    e.Perform(Action::kUndo, 2900);
    CHECK(e.Project(3000).cards.size() == 2);
    e.ClosedWindow(1000, true, 3100);
    CHECK(e.layout().active == 2 && e.layout().map_docks.empty());
  }
}
void Handoffs() {
  auto l = ExampleScene("two-row-desk");
  SurfacePolicy surfaces;
  surfaces.Reconcile(l);
  auto s = surfaces.surfaces().at(1000);
  CHECK(s.mode == SurfaceMode::kRetainPending);
  CHECK(surfaces.Ready(1000, s.generation, s.document, true));
  CHECK(surfaces.surfaces().at(1000).mode == SurfaceMode::kFrozen);
  surfaces.Reconcile(l);
  CHECK(surfaces.surfaces().at(1000).generation == s.generation);
  l.mode = Mode::kFocus;
  surfaces.Reconcile(l);
  auto resumed = surfaces.surfaces().at(1000);
  CHECK(resumed.mode == SurfaceMode::kResumePending);
  CHECK(!surfaces.Ready(1000, s.generation, s.document, true));
  CHECK(surfaces.Ready(1000, resumed.generation, resumed.document, true));
  CHECK(surfaces.surfaces().at(1000).mode == SurfaceMode::kLive);
  CHECK(surfaces.surfaces().at(1001).mode == SurfaceMode::kHidden);
  l.mode = Mode::kMap;
  surfaces.Reconcile(l);
  auto capture = surfaces.surfaces().at(1000);
  CHECK(capture.generation > resumed.generation);
  CHECK(surfaces.Ready(1000, capture.generation, capture.document, false));
  // A Map page without a sample renders once, unseen, rather than staying on
  // the unavailable notice, once Map settles. Only that render's failure is final.
  CHECK(!surfaces.surfaces().at(1000).sample_render);
  CHECK(!surfaces.SampleUnavailable(1000));
  surfaces.MapSettled({1000, 1001});
  const auto render = surfaces.surfaces().at(1000);
  CHECK(render.mode == SurfaceMode::kResumePending && render.sample_render);
  CHECK(!surfaces.SampleUnavailable(1000));
  CHECK(surfaces.Ready(1000, render.generation, render.document, false));
  CHECK(surfaces.surfaces().at(1000).mode == SurfaceMode::kUnavailable);
  CHECK(surfaces.SampleUnavailable(1000));
  surfaces.Reconcile(l);
  CHECK(surfaces.surfaces().at(1000).mode == SurfaceMode::kUnavailable);
  surfaces.DocumentChanged(1000);
  CHECK(!surfaces.Ready(1000, capture.generation, capture.document, true));
}
void TargetedSurfaceRecovery() {
  CanvasEngine scene(ExampleScene("two-row-desk"));
  scene.Perform(Action::kTileAll, 1000);
  auto layout = scene.layout();
  CHECK(layout.mode == Mode::kMultitask && layout.tree);
  SurfacePolicy surfaces;
  surfaces.Reconcile(layout);
  const auto fail = [&](Id window) {
    const auto pending = surfaces.surfaces().at(window);
    CHECK(surfaces.Ready(window, pending.generation, pending.document, false));
  };
  fail(1000);
  fail(1001);
  const auto failed = surfaces.surfaces().at(1000);
  const auto peer = surfaces.surfaces().at(1001);
  surfaces.DocumentChanged(1000);
  surfaces.Reconcile(layout, false);
  const auto invalidated = surfaces.surfaces().at(1000);
  CHECK(invalidated.mode == SurfaceMode::kUnavailable);
  CHECK(surfaces.RetryUnavailableWindow(layout, 1000));
  const auto retried = surfaces.surfaces().at(1000);
  CHECK(retried.mode == SurfaceMode::kResumePending);
  CHECK(retried.generation > failed.generation);
  CHECK(retried.generation > invalidated.generation);
  CHECK(retried.document == failed.document + 1);
  CHECK(!retried.has_preview);
  CHECK(surfaces.surfaces().at(1001) == peer);
  CHECK(!surfaces.RetryUnavailableWindow(layout, 1000));
  CHECK(surfaces.surfaces().at(1000) == retried);
  CHECK(!surfaces.Ready(1000, failed.generation, failed.document, true));
  CHECK(!surfaces.Ready(1000, invalidated.generation, retried.document, true));
  CHECK(!surfaces.Ready(1000, retried.generation, failed.document, true));
  CHECK(surfaces.Ready(1000, retried.generation, retried.document, true));
  CHECK(surfaces.surfaces().at(1000).mode == SurfaceMode::kLive);
  CHECK(surfaces.surfaces().at(1001) == peer);
  CHECK(!surfaces.RetryUnavailableWindow(layout, 1000));

  // A failed retry gets one new attempt only when explicitly requested. Normal
  // presentation reconciliation never spins on this or another failed owner.
  CHECK(surfaces.RetryUnavailableWindow(layout, 1001));
  fail(1001);
  const auto rejected = surfaces.surfaces().at(1001);
  for (int tick = 0; tick < 100; ++tick) surfaces.Reconcile(layout, false);
  CHECK(surfaces.surfaces().at(1001) == rejected);
  const auto before_unknown = surfaces.surfaces();
  CHECK(!surfaces.RetryUnavailableWindow(layout, 999999));
  CHECK(surfaces.surfaces() == before_unknown);

  // Recovery does not authorize a live page in Map, a covered stack member,
  // an untiled card or a card outside the focused destination.
  layout.mode = Mode::kMap;
  CHECK(!surfaces.RetryUnavailableWindow(layout, 1001));
  CHECK(surfaces.surfaces().at(1001) == rejected);
  layout.mode = Mode::kFocus;
  layout.active = layout.cards.front().id;
  CHECK(!surfaces.RetryUnavailableWindow(layout, 1001));
  CHECK(surfaces.surfaces().at(1001) == rejected);
  layout.active = layout.cards[1].id;
  layout.cards[1].windows.push_back(9000);
  CHECK(!surfaces.RetryUnavailableWindow(layout, 1001));
  CHECK(surfaces.surfaces().at(1001) == rejected);
  layout.cards[1].windows.pop_back();
  CHECK(surfaces.RetryUnavailableWindow(layout, 1001));
  fail(1001);
  const auto not_tiled = surfaces.surfaces().at(1001);
  layout.mode = Mode::kMultitask;
  layout.tree.reset();
  CHECK(!surfaces.RetryUnavailableWindow(layout, 1001));
  CHECK(surfaces.surfaces().at(1001) == not_tiled);
}
void PresentationTimingKeepsTheOriginalDeadline() {
  constexpr std::int64_t start = 1'000'000;
  constexpr std::int64_t wait = 2'000'000;
  const auto timing = [&](std::int64_t presented, std::int64_t delivered) {
    return SurfacePresentationTiming{start, start + presented,
                                     start + delivered, wait};
  };
  // The native failure presented at 1998.98ms, but delivered its successful
  // feedback at 2033.7ms. Callback latency must not redefine presentation time.
  CHECK(timing(1'998'980, 2'033'700).IsOnTime());
  CHECK(timing(0, 0).IsOnTime());
  CHECK(timing(wait - 1, wait).IsOnTime());
  CHECK(timing(wait, wait).IsOnTime());
  CHECK(timing(wait, wait + 100'000).IsOnTime());
  CHECK(!timing(wait + 1, wait + 1).IsOnTime());
  CHECK(!timing(-1, 0).IsOnTime());
  // Mac's validated next-display feedback can arrive before that display time.
  CHECK(timing(127'820, 113'948).IsOnTime());
  CHECK(timing(128'502, 117'971).IsOnTime());
  CHECK(timing(wait, wait - 1).IsOnTime());
  CHECK(!timing(wait + 1, wait - 1).IsOnTime());
  CHECK(!timing(100, -1).IsOnTime());
  CHECK(!SurfacePresentationTiming{0, 1, 1, wait}.IsOnTime());
  CHECK(!SurfacePresentationTiming{start, 0, start, wait}.IsOnTime());
  CHECK(!SurfacePresentationTiming{start, start, 0, wait}.IsOnTime());
  CHECK(!SurfacePresentationTiming{start, start, start, 0}.IsOnTime());
  CHECK(!SurfacePresentationTiming{start, start, start, -1}.IsOnTime());
  constexpr auto maximum = std::numeric_limits<std::int64_t>::max();
  CHECK(!SurfacePresentationTiming{maximum - 1, maximum, maximum, 2}.IsOnTime());
  CHECK(!SurfacePresentationTiming{1, maximum, maximum, maximum}.IsOnTime());
  CHECK(SurfacePresentationTiming{1, maximum, maximum, maximum - 1}.IsOnTime());
  CHECK(!SurfacePresentationTiming{-1, 1, 1, maximum}.IsOnTime());
  CHECK(CanRequestSurfacePresentation(start, start, wait));
  CHECK(CanRequestSurfacePresentation(start, start + 1'978'800, wait));
  CHECK(CanRequestSurfacePresentation(start, start + wait - 1, wait));
  // An acknowledgement at/after expiry may not initiate another frame request.
  CHECK(!CanRequestSurfacePresentation(start, start + wait, wait));
  CHECK(!CanRequestSurfacePresentation(start, start + 2'033'700, wait));
  CHECK(!CanRequestSurfacePresentation(start, start - 1, wait));
  CHECK(!CanRequestSurfacePresentation(0, start, wait));
  CHECK(!CanRequestSurfacePresentation(start, start, 0));
  CHECK(!CanRequestSurfacePresentation(maximum - 1, maximum, 2));
}
void PresentationRequestKeepsItsOriginalIdentity() {
  const SurfacePresentationRequest current{9, 9, 2, 1392, 912};
  CHECK(current.Matches(current));
  // The observed preceding ticket had the same generation/document but a
  // half-width destination. Neither that ticket nor a same-ticket resize wins.
  CHECK(!SurfacePresentationRequest{7, 9, 2, 696, 912}.Matches(current));
  CHECK(!SurfacePresentationRequest{7, 9, 2, 1392, 912}.Matches(current));
  CHECK(!SurfacePresentationRequest{9, 9, 2, 696, 912}.Matches(current));
  CHECK(!SurfacePresentationRequest{9, 9, 2, 1392, 900}.Matches(current));
  CHECK(!SurfacePresentationRequest{9, 10, 2, 1392, 912}.Matches(current));
  CHECK(!SurfacePresentationRequest{9, 9, 3, 1392, 912}.Matches(current));
  CHECK(!SurfacePresentationRequest{0, 9, 2, 1392, 912}.Matches(current));
  CHECK(!SurfacePresentationRequest{9, 0, 2, 1392, 912}.Matches(current));
  CHECK(!SurfacePresentationRequest{9, 9, 0, 1392, 912}.Matches(current));
  CHECK(!SurfacePresentationRequest{9, 9, 2, 0, 912}.Matches(current));
  CHECK(!SurfacePresentationRequest{9, 9, 2, -1, 912}.Matches(current));
  // A window that follows its card's size takes its own ticket at any size,
  // and still nothing else.
  CHECK(SurfacePresentationRequest{9, 9, 2, 696, 912}.Matches(current, true));
  CHECK(SurfacePresentationRequest{9, 9, 2, 1392, 900}.Matches(current, true));
  CHECK(!SurfacePresentationRequest{7, 9, 2, 1392, 912}.Matches(current, true));
  CHECK(!SurfacePresentationRequest{9, 10, 2, 1392, 912}.Matches(current, true));
  CHECK(!SurfacePresentationRequest{9, 9, 3, 1392, 912}.Matches(current, true));
  CHECK(!SurfacePresentationRequest{0, 9, 2, 1392, 912}.Matches(current, true));
  CHECK(!SurfacePresentationRequest{9, 9, 2, 0, 912}.Matches(current, true));
  CHECK(!SurfacePresentationRequest{9, 9, 2, 1392, 912}.Matches(
      {9, 9, 2, 0, 912}, true));
  CHECK(NativeScenePresentationMatches({5, 7}, {5, 7}));
  CHECK(!NativeScenePresentationMatches({5, 7}, {6, 7}));
  CHECK(!NativeScenePresentationMatches({5, 7}, {5, 8}));
}
void ExpiredResumeAcceptsOnlyItsOnTimeLivePresentation() {
  auto layout = ExampleScene("two-row-desk");
  layout.mode = Mode::kFocus;
  layout.active = layout.cards.front().id;
  const Id window = Top(layout.cards.front());
  const SurfacePresentationTiming on_time{1'000'000, 2'998'980, 3'033'700, 2'000'000};
  const auto pending_policy = [&] {
    SurfacePolicy policy;
    policy.Reconcile(layout);
    return policy;
  };
  auto policy = pending_policy();
  const auto pending = policy.surfaces().at(window);
  CHECK(pending.mode == SurfaceMode::kResumePending);
  CHECK(policy.CanReceivePresentation(layout, window, pending.generation, pending.document));
  CHECK(policy.Expire(window, pending.generation, pending.document));
  CHECK(!policy.Expire(window, pending.generation, pending.document));
  CHECK(policy.surfaces().at(window).mode == SurfaceMode::kUnavailable);
  CHECK(!policy.Ready(window, pending.generation, pending.document, true));
  for (int tick = 0; tick < 100; ++tick) policy.Reconcile(layout, false);
  CHECK(policy.surfaces().at(window).generation == pending.generation);
  CHECK(policy.CanReceivePresentation(layout, window, pending.generation, pending.document));
  CHECK(policy.Presented(layout, window, pending.generation, pending.document, on_time));
  CHECK(policy.surfaces().at(window).mode == SurfaceMode::kLive);
  CHECK(!policy.Presented(layout, window, pending.generation, pending.document, on_time));

  // Callback delivery can be delayed even before the adapter processes expiry.
  policy = pending_policy();
  CHECK(policy.Presented(layout, window, pending.generation, pending.document, on_time));
  policy = pending_policy();
  auto boundary = on_time;
  boundary.presented_us = boundary.started_us + boundary.wait_us;
  CHECK(policy.Presented(layout, window, pending.generation, pending.document, boundary));
  policy = pending_policy();
  CHECK(policy.Expire(window, pending.generation, pending.document));
  CHECK(policy.Presented(layout, window, pending.generation, pending.document, boundary));
  policy = pending_policy();
  CHECK(policy.Expire(window, pending.generation, pending.document));
  boundary.presented_us++;
  const auto unavailable = policy.surfaces().at(window);
  CHECK(!policy.Presented(layout, window, pending.generation, pending.document, boundary));
  CHECK(policy.surfaces().at(window) == unavailable);
  CHECK(!policy.Presented(layout, window, pending.generation + 1, pending.document, on_time));
  CHECK(!policy.Presented(layout, window, pending.generation, pending.document + 1, on_time));
  CHECK(!policy.Presented(layout, 0, pending.generation, pending.document, on_time));

  // Explicit failure remains terminal, including negative evidence after expiry.
  CHECK(!policy.Ready(window, pending.generation, pending.document, false));
  CHECK(!policy.CanReceivePresentation(layout, window, pending.generation, pending.document));
  CHECK(!policy.Presented(layout, window, pending.generation, pending.document, on_time));
  policy = pending_policy();
  CHECK(policy.Ready(window, pending.generation, pending.document, false));
  CHECK(!policy.Presented(layout, window, pending.generation, pending.document, on_time));

  const auto expired_policy = [&] {
    auto expired = pending_policy();
    CHECK(expired.Expire(window, pending.generation, pending.document));
    return expired;
  };
  // Map is a separate fence: the expired live receipt is never accepted there.
  // Map renders the page once for a sample under a new generation instead.
  policy = expired_policy();
  auto map = layout;
  map.mode = Mode::kMap;
  CHECK(!policy.Presented(map, window, pending.generation, pending.document, on_time));
  policy.Reconcile(map, false);
  policy.MapSettled({window});
  CHECK(policy.surfaces().at(window).generation != pending.generation);
  CHECK(policy.surfaces().at(window).document == pending.document);
  CHECK(policy.surfaces().at(window).sample_render);
  CHECK(!policy.Presented(map, window, pending.generation, pending.document, on_time));
  CHECK(!policy.Presented(layout, window, pending.generation, pending.document, on_time));
  auto covered = layout;
  covered.cards.front().windows.push_back(999'000);
  policy = expired_policy();
  CHECK(!policy.Presented(covered, window, pending.generation, pending.document, on_time));
  policy.Reconcile(covered, false);
  CHECK(!policy.Presented(layout, window, pending.generation, pending.document, on_time));
  auto other_focus = layout;
  other_focus.active = other_focus.cards[1].id;
  policy = expired_policy();
  CHECK(!policy.Presented(other_focus, window, pending.generation, pending.document, on_time));
  auto untiled = layout;
  untiled.mode = Mode::kMultitask;
  untiled.tree.reset();
  CHECK(!policy.Presented(untiled, window, pending.generation, pending.document, on_time));

  policy = expired_policy();
  policy.DocumentChanged(window);
  CHECK(!policy.Presented(layout, window, pending.generation, pending.document, on_time));
  policy = expired_policy();
  policy.PreviewEvicted(window);
  CHECK(!policy.Presented(layout, window, pending.generation, pending.document, on_time));
  policy = expired_policy();
  policy.Reset(layout);
  CHECK(!policy.Presented(layout, window, pending.generation, pending.document, on_time));
  policy = expired_policy();
  CHECK(policy.RetryUnavailableWindow(layout, window));
  CHECK(!policy.Presented(layout, window, pending.generation, pending.document, on_time));
  policy = expired_policy();
  policy.Reconcile(layout);  // Explicit new generation, not ordinary reconciliation.
  CHECK(!policy.Presented(layout, window, pending.generation, pending.document, on_time));
  policy = expired_policy();
  auto closed = layout;
  closed.cards.erase(closed.cards.begin());
  closed.active = closed.cards.front().id;
  policy.Reconcile(closed, false);
  CHECK(!policy.Presented(layout, window, pending.generation, pending.document, on_time));

  // A retain timeout has no successful live-frame completion to recover.
  SurfacePolicy retaining;
  retaining.Reconcile(map);
  const auto retained = retaining.surfaces().at(window);
  CHECK(retaining.Expire(window, retained.generation, retained.document));
  CHECK(!retaining.Presented(layout, window, retained.generation, retained.document, on_time));
}
// Settles every capture/resume handoff successfully, as a native adapter would.
void SettleSurfaces(SurfacePolicy& surfaces) {
  for (int round = 0; round < 4; ++round) {
    const auto current = surfaces.surfaces();
    for (const auto& [window, surface] : current)
      if (surface.mode == SurfaceMode::kRetainPending ||
          surface.mode == SurfaceMode::kResumePending)
        surfaces.Ready(window, surface.generation, surface.document, true);
  }
}
// A navigating Focus or Multitask page keeps presenting its live surface while
// the next document loads. Nothing hands it back to a sample-less preview.
void LivePagesKeepPresentingAcrossNavigation() {
  for (const auto mode : {Mode::kFocus, Mode::kMultitask}) {
    CanvasEngine scene(ExampleScene("two-row-desk"));
    if (mode == Mode::kMultitask) scene.Perform(Action::kTileAll, 1000);
    auto layout = scene.layout();
    layout.mode = mode;
    layout.active = layout.cards.front().id;
    const Id window = Top(layout.cards.front());
    SurfacePolicy surfaces;
    surfaces.Reconcile(layout);
    SettleSurfaces(surfaces);
    const auto live = surfaces.surfaces().at(window);
    CHECK(live.mode == SurfaceMode::kLive);
    surfaces.DocumentChanged(window);
    const auto navigated = surfaces.surfaces().at(window);
    CHECK(navigated.mode == SurfaceMode::kLive);
    CHECK(navigated.document == live.document + 1);
    CHECK(!navigated.has_preview);
    surfaces.Reconcile(layout);
    CHECK(surfaces.surfaces().at(window) == navigated);
  }
}
// Map renders only the window being resized live. Every other window keeps
// its retained sample, and the resized one is recaptured at its new size.
Policy MapResizePolicy() {
  Policy policy;
  policy.reduced_motion = true;
  policy.resize_target = 56;
  policy.resize_outset = 14;
  policy.resize_inside = 10;
  return policy;
}
void MapResizeRendersOnlyTheResizedWindowLive() {
  const auto policy = MapResizePolicy();
  const Bounds viewport{20, 80, 1400, 952};
  Layout source;
  source.cards = {{1, {-340, 220, 1400, 900}, {10}},
                   {2, {1200, 200, 1000, 900}, {12}}};
  source.active = 1;
  CanvasEngine engine(source, policy);
  engine.SetViewport(viewport, 0);
  auto& surfaces = engine.surface_policy();
  SettleSurfaces(surfaces);
  CHECK(surfaces.surfaces().at(10).mode == SurfaceMode::kFrozen);
  CHECK(surfaces.surfaces().at(12).mode == SurfaceMode::kFrozen);
  const auto pane = engine.Project(1000).cards.front();
  CHECK(pane.window == 10);
  const Point corner{pane.bounds.right() + 5, pane.bounds.bottom() - 20};
  engine.PointerDown(corner, 1, 1, 1000);
  CHECK(engine.gesture().kind == GestureKind::kMapResize);
  // The press alone changes nothing: the page goes live at its first new size.
  CHECK(surfaces.interaction() == 0);
  CHECK(!surfaces.FollowsCardSize(10));
  CHECK(surfaces.surfaces().at(10).mode == SurfaceMode::kFrozen);
  const double scale = MapScale(viewport);
  const Point end{corner.x + 120 * scale, corner.y + 70 * scale};
  engine.PointerMove({corner.x + 60 * scale, corner.y + 35 * scale}, 1005);
  CHECK(surfaces.interaction() == 10);
  const auto resume = surfaces.surfaces().at(10);
  CHECK(resume.mode == SurfaceMode::kResumePending);
  CHECK(surfaces.surfaces().at(12).mode == SurfaceMode::kFrozen);
  // Every move changes the size its page is asked for. The page shows at
  // whichever of them it reaches first, then follows its card live.
  CHECK(surfaces.FollowsCardSize(10));
  CHECK(!surfaces.FollowsCardSize(12));
  engine.PointerMove({corner.x + 90 * scale, corner.y + 50 * scale}, 1007);
  CHECK(surfaces.surfaces().at(10).generation == resume.generation);
  CHECK(surfaces.FollowsCardSize(10));
  CHECK(surfaces.CanReceivePresentation(engine.layout(), 10, resume.generation,
                                        resume.document));
  CHECK(surfaces.Ready(10, resume.generation, resume.document, true));
  CHECK(surfaces.surfaces().at(10).mode == SurfaceMode::kLive);
  engine.PointerMove(end, 1010);
  CHECK(surfaces.surfaces().at(10).mode == SurfaceMode::kLive);
  CHECK(surfaces.surfaces().at(12).mode == SurfaceMode::kFrozen);
  CHECK(surfaces.FollowsCardSize(10));
  engine.PointerUp(end, 1, 1020);
  CHECK(engine.gesture().kind == GestureKind::kIdle);
  // At rest its sample stands for one size again.
  CHECK(!surfaces.FollowsCardSize(10));
  const auto capture = surfaces.surfaces().at(10);
  CHECK(capture.mode == SurfaceMode::kRetainPending);
  CHECK(surfaces.surfaces().at(12).mode == SurfaceMode::kFrozen);
  CHECK(surfaces.Ready(10, capture.generation, capture.document, true));
  CHECK(surfaces.surfaces().at(10).mode == SurfaceMode::kFrozen);
  CHECK(surfaces.surfaces().at(10).has_preview);
  // Cancelling a resize also returns the window to its retained sample.
  const auto resized = engine.Project(1100).cards.front();
  CHECK(resized.window == 10 && resized.bounds.width > pane.bounds.width);
  const Point again{resized.bounds.right() - 5, resized.bounds.bottom() - 20};
  engine.PointerDown(again, 1, 1, 1100);
  CHECK(engine.gesture().kind == GestureKind::kMapResize);
  engine.PointerMove({again.x + 60 * scale, again.y + 35 * scale}, 1105);
  CHECK(surfaces.interaction() == 10);
  CHECK(surfaces.surfaces().at(10).mode == SurfaceMode::kResumePending);
  CHECK(surfaces.FollowsCardSize(10));
  engine.Cancel(1110);
  CHECK(!surfaces.FollowsCardSize(10));
  CHECK(surfaces.surfaces().at(10).mode == SurfaceMode::kFrozen);
  CHECK(surfaces.surfaces().at(12).mode == SurfaceMode::kFrozen);
}
// Drives an engine's Map to rest: every handoff succeeds and each settled
// frame starts the queued sample captures. Returns how many renders started.
int SettleMap(CanvasEngine& engine, double& now) {
  auto& surfaces = engine.surface_policy();
  std::set<std::pair<Id, Id>> renders;  // Each render's window and generation.
  for (int round = 0; round < 8; ++round) {
    now += 1000;
    engine.Tick(now);
    engine.UpdateMapSurfaces(now);
    for (int step = 0; step < 4; ++step) {
      const auto current = surfaces.surfaces();
      for (const auto& [window, surface] : current) {
        if (surface.mode != SurfaceMode::kRetainPending &&
            surface.mode != SurfaceMode::kResumePending)
          continue;
        if (surface.sample_render && surface.mode == SurfaceMode::kResumePending)
          renders.insert({window, surface.generation});
        surfaces.Ready(window, surface.generation, surface.document, true);
      }
    }
  }
  return int(renders.size());
}
Layout TwoMapWindows() {
  Layout source;
  source.cards = {{1, {-340, 220, 1400, 900}, {10}}, {2, {1200, 200, 1000, 900}, {12}}};
  source.active = 1;
  return source;
}
// Tapping a Map window's resize corner, or nudging it less than a drag, never
// changes its size: its page stays dormant and the sample is not captured again.
void TappingTheResizeCornerKeepsTheSample() {
  const auto policy = MapResizePolicy();
  CanvasEngine engine(TwoMapWindows(), policy);
  engine.SetViewport({20, 80, 1400, 952}, 0);
  auto& surfaces = engine.surface_policy();
  double now = 0;
  SettleMap(engine, now);
  const auto before = surfaces.surfaces();
  CHECK(before.at(10).mode == SurfaceMode::kFrozen && before.at(10).has_preview);
  const auto pane = engine.Project(now).cards.front();
  CHECK(pane.window == 10);
  const Point corner{pane.bounds.right() + 5, pane.bounds.bottom() - 20};
  for (const double nudge : {0.0, policy.drag_threshold / 2}) {
    engine.PointerDown(corner, 1, 1, now + 10);
    CHECK(engine.gesture().kind == GestureKind::kMapResize);
    engine.PointerMove({corner.x + nudge, corner.y + nudge}, now + 20);
    CHECK(surfaces.interaction() == 0);
    engine.PointerUp({corner.x + nudge, corner.y + nudge}, 1, now + 30);
    CHECK(engine.gesture().kind == GestureKind::kIdle);
    CHECK(surfaces.surfaces() == before);
    CHECK(SettleMap(engine, now) == 0);
    CHECK(surfaces.surfaces() == before);
  }
}
// Any change to a card's Map size, from any path, leaves its sample stale.
// One capture at the new size follows once Map settles.
void NonInteractiveResizeCapturesOnceAtTheNewSize() {
  auto policy = MapResizePolicy();
  policy.reduced_motion = false;
  CanvasEngine engine(TwoMapWindows(), policy);
  engine.SetViewport({20, 80, 1400, 952}, 0);
  auto& surfaces = engine.surface_policy();
  double now = 0;
  SettleMap(engine, now);
  const auto before = surfaces.surfaces();
  CHECK(before.at(10).mode == SurfaceMode::kFrozen);
  CHECK(Near(before.at(10).sampled.width, 1400) && Near(before.at(10).sampled.height, 900));
  // An unchanged size schedules nothing, including a move and a pan.
  auto moved = engine.layout();
  moved.cards[0].bounds.x -= 200;
  moved.camera_x += 50;
  CHECK(engine.ObserveLayout(moved, now + 10, MotionReason::kSettle));
  CHECK(SettleMap(engine, now) == 0);
  CHECK(surfaces.surfaces().at(10).sampled == before.at(10).sampled);
  // A programmatic resize: the sample goes stale, but nothing captures until
  // Map settles, and then only the resized window, once, at the new size.
  auto resized = engine.layout();
  resized.cards[0].bounds.width += 120;
  resized.cards[0].bounds.height += 40;
  CHECK(engine.ObserveLayout(resized, now + 10, MotionReason::kSettle));
  CHECK(!surfaces.surfaces().at(10).sample_render);
  CHECK(surfaces.surfaces().at(10).has_preview);
  CHECK(SettleMap(engine, now) == 1);
  const auto fresh = surfaces.surfaces().at(10);
  CHECK(fresh.mode == SurfaceMode::kFrozen && !fresh.sample_render);
  CHECK(Near(fresh.sampled.width, 1520) && Near(fresh.sampled.height, 940));
  CHECK(surfaces.surfaces().at(12).sampled == before.at(12).sampled);
  CHECK(SettleMap(engine, now) == 0);
}
// Repeated resizes before Map settles capture once, at the final size.
void RepeatedResizesBeforeSettlingCaptureOnce() {
  auto policy = MapResizePolicy();
  policy.reduced_motion = false;
  auto source = TwoMapWindows();
  source.cards[0].bounds.width = 1300;  // Leave room below the 1.5 Map resize cap.
  CanvasEngine engine(source, policy);
  engine.SetViewport({20, 80, 1400, 952}, 0);
  auto& surfaces = engine.surface_policy();
  double now = 0;
  SettleMap(engine, now);
  for (int step = 0; step < 3; ++step) {
    CHECK(engine.ResizeWindowByKeyboard(10, {20, 10}, now + 10 + step * 20));
    engine.UpdateMapSurfaces(now + 15 + step * 20);  // Still in motion.
    CHECK(!surfaces.surfaces().at(10).sample_render);
  }
  const auto card_size = [&] {
    const auto bounds = FindCard(engine.layout(), 1)->bounds;
    return Bounds{0, 0, bounds.width, bounds.height};
  };
  CHECK(SettleMap(engine, now) == 1);
  const auto fresh = surfaces.surfaces().at(10);
  CHECK(fresh.mode == SurfaceMode::kFrozen && fresh.sampled == card_size());
  CHECK(card_size().width > 1300 && card_size().height > 900);
  // A resize while a capture is waiting restarts it at the newer size.
  CHECK(engine.ResizeWindowByKeyboard(10, {20, 0}, now + 10));
  now += 1000;
  engine.Tick(now);
  engine.UpdateMapSurfaces(now);
  const auto first = surfaces.surfaces().at(10);
  CHECK(first.sample_render && first.mode == SurfaceMode::kResumePending);
  CHECK(engine.ResizeWindowByKeyboard(10, {20, 0}, now + 10));
  CHECK(!surfaces.surfaces().at(10).sample_render);
  CHECK(SettleMap(engine, now) == 1);
  CHECK(surfaces.surfaces().at(10).sampled == card_size());
  CHECK(card_size().width > fresh.sampled.width);
}
// A Focus visit cannot replace an explicitly resized Map slot.
void AuthoredMapResizeSurvivesFocusRoundTrip() {
  auto policy = MapResizePolicy();
  CanvasEngine engine(TwoMapWindows(), policy);
  engine.SetViewport({20, 80, 1400, 952}, 0);
  const auto initial = FindCard(engine.layout(), 1)->bounds;
  CHECK(engine.ResizeWindowByKeyboard(10, {36, 18}, 1000));
  const auto authored = engine.layout().cards;
  CHECK(FindCard(engine.layout(), 1)->bounds != initial);

  engine.Perform(Action::kFocus, 2000);
  CHECK(engine.layout().mode == Mode::kFocus);
  const auto focused =
      StaticMotionFrame(engine.layout(), engine.viewport(), engine.policy(), 2500);
  engine.Perform(Action::kMap, 3000);
  CHECK(engine.layout().mode == Mode::kMap);
  CHECK(engine.layout().cards == authored);
  CheckPagesKeepTheirShapeInMap(focused, engine);
}
// A Map page's uniformly scaled content covers its card's whole content slot.
void CheckPageFillsItsMapSlot(const MotionSample& sample, const Policy& policy) {
  const auto slot = MotionContentBounds(sample.bounds, Mode::kMap, policy);
  const auto fitted = MotionSampleContentBounds(sample, Mode::kMap, policy);
  CHECK(sample.fit_content);
  CHECK(Near(fitted.x, slot.x) && Near(fitted.y, slot.y));
  CHECK(Near(fitted.width, slot.width) && Near(fitted.height, slot.height));
  CHECK(Near(fitted.width / sample.content_extent.width,
             fitted.height / sample.content_extent.height));
}
// Recorded on a 2560x1440 HoloDesk OS display (November 11, 2026): a page
// Focus laid out at 2560x1400 returned to its 1.32-wide Map slot with 61 px
// transparent bands above and below it. The page keeps the width it laid out
// at, so its text does not re-wrap, and takes the authored slot's shape, so it
// fills the card. The authored Map geometry is unchanged.
void ReturningPagesFillTheirAuthoredMapSlots() {
  auto policy = MapResizePolicy();
  policy.map_card_inset = 3;
  policy.live_map = true;
  Layout map;
  map.cards = {{1, {0, 600, 1316, 1060}, {10}}, {2, {1400, 600, 1469, 1040}, {12}}};
  map.active = 1;
  CanvasEngine engine(map, policy);
  engine.SetViewport({0, 40, 2560, 1400}, 0);
  const auto authored = engine.layout().cards;
  engine.Perform(Action::kFocus, 1000);
  CHECK(engine.layout().mode == Mode::kFocus);
  const auto focused =
      StaticMotionFrame(engine.layout(), engine.viewport(), engine.policy(), 1500);
  engine.Perform(Action::kMap, 2000);
  CHECK(engine.layout().mode == Mode::kMap);
  CHECK(engine.layout().cards == authored);
  const auto shown = engine.DestinationFrame(2000);
  int pages = 0;
  for (const auto& page : focused.samples) {
    if (page.role != MotionRole::kPane) continue;
    const auto sample = std::ranges::find(shown.samples, page.window, &MotionSample::window);
    CHECK(sample != shown.samples.end());
    if (sample == shown.samples.end()) continue;
    ++pages;
    // Wider than its slot: the page grows taller rather than narrower.
    CHECK(page.content_extent.width / page.content_extent.height >
          sample->content_extent.width / sample->content_extent.height + .1);
    CHECK(Near(sample->content_extent.width, page.content_extent.width));
    CheckPageFillsItsMapSlot(*sample, policy);
  }
  CHECK(pages == 1);
  // At rest both the returned page and the fresh page that stayed in Map
  // fill their drawn content slots.
  for (const auto& sample : engine.Present(5000).samples) {
    if (sample.role != MotionRole::kPane) continue;
    CheckPageFillsItsMapSlot(sample, policy);
  }
}
// Native chrome's row thresholds are 180 and 294 DIP. These metrics match
// the adapter; layout remains independent of the native toolkit and fonts.
Policy FreshLiveMapPolicy() {
  Policy policy;
  policy.live_map = true;
  policy.window_chrome = WindowChromeMetrics{40,12,8,12,-4,20,24,2,6,18,92};
  return policy;
}
void FreshLiveMapPageFillsAcrossTitleRows() {
  const auto policy = FreshLiveMapPolicy();
  const Bounds viewport{0, 0, 1400, 720};
  const double scale = MapScale(viewport);
  const double inset = 2 * policy.map_card_inset + policy.map_gap * scale / 2;
  Layout map;
  map.cards = {{1, {100, 100, (166 + 2 * inset) / scale,
                             (220 + 2 * inset) / scale}, {101}}};
  const auto logical = ProjectMap(map.cards.front().bounds, viewport, 0, 0);
  const auto sample = StaticMotionFrame(map, viewport, policy, 0).samples.front();
  CHECK(Near(sample.bounds.width, 166) && Near(sample.bounds.height, 220));
  CHECK(Near(MotionTitleHeight(logical, Mode::kMap, policy), 76));
  CHECK(Near(MotionTitleHeight(sample.bounds, Mode::kMap, policy), 106));
  CHECK(Near(sample.content_extent.width, map.cards.front().bounds.width));
  CheckPageFillsItsMapSlot(sample, policy);
}
void FreshLiveMapPagesFillAcrossWidthsAndScales() {
  const auto policy = FreshLiveMapPolicy();
  int cases = 0;
  for (double scale : {.12, .15, .18, .22, .25, .30, .35}) {
    const Bounds viewport{0, 0, 1600, scale * kBandHeight};
    for (double shown_width : {80., 166., 179.9, 180., 180.1, 220.,
                               293.9, 294., 294.1, 320., 500.}) {
      for (double height : {600., 960., 1800., 2800.}) {
        const double inset = 2 * policy.map_card_inset + policy.map_gap * scale / 2;
        Layout map;
        map.cards = {{1, {100, 0, (shown_width + 2 * inset) / scale, height}, {101}}};
        const auto sample = StaticMotionFrame(map, viewport, policy, 0).samples.front();
        const auto slot = MotionContentBounds(sample.bounds, Mode::kMap, policy);
        if (slot.height <= 0) continue;  // A card all title has no page area.
        CheckPageFillsItsMapSlot(sample, policy);
        CHECK(sample.content_extent.width <= map.cards.front().bounds.width + 1e-5);
        const auto logical = MotionContentBounds(
            ProjectMap(map.cards.front().bounds, viewport, 0, 0), Mode::kMap, policy);
        CHECK(std::max(sample.content_extent.width, sample.content_extent.height) <=
              std::max(map.cards.front().bounds.width, logical.height / scale) + 1e-5);
        ++cases;
      }
    }
  }
  CHECK(cases > 250);
}
void FreshRetainedMapPagesKeepTheirUniformFit() {
  auto policy = FreshLiveMapPolicy();
  policy.live_map = false;
  Layout map;
  map.cards = {{1, {100, 100, 740, 960}, {101}}};
  const Bounds viewport{0, 0, 1600, .25 * kBandHeight};
  const auto sample = StaticMotionFrame(map, viewport, policy, 0).samples.front();
  CHECK(sample.content_policy == ContentExtentPolicy::kRetain);
  CHECK(sample.content_extent == Bounds{0, 0, 740, 656});
  const auto slot = MotionContentBounds(sample.bounds, Mode::kMap, policy);
  const auto fitted = MotionSampleContentBounds(sample, Mode::kMap, policy);
  CHECK(Near(fitted.width / 740, fitted.height / 656));
  CHECK(fitted.width < slot.width);  // Captured aspect still leaves side bands.
  CHECK(Near(fitted.height, slot.height));
}
// A page taller than its slot keeps its width as well. A slot far taller than
// the page is wide never grows the page past its own longer side.
void ReturningMapPagesStayWithinTheirLongerSide() {
  const Bounds wide_slot{0, 0, 600, 300};
  const auto shorter = MapPageExtent(800, 900, wide_slot);
  CHECK(Near(shorter.width, 800) && Near(shorter.height, 400));
  const Bounds tall_slot{0, 0, 200, 800};
  const auto capped = MapPageExtent(1600, 900, tall_slot);
  CHECK(Near(capped.height, 1600) && Near(capped.width, 400));
  // An empty slot (a card all title) keeps the page as it was laid out.
  const auto kept = MapPageExtent(800, 900, {0, 0, 600, 0});
  CHECK(Near(kept.width, 800) && Near(kept.height, 900));
}
// A Focus capture fits the saved Map slot without another page layout.
// A second round trip keeps the same authored geometry.
void ModeTransitionsCaptureOnlyChangedMapSizes() {
  auto policy = MapResizePolicy();
  policy.reduced_motion = false;
  CanvasEngine engine(TwoMapWindows(), policy);
  engine.SetViewport({20, 80, 1400, 952}, 0);
  auto& surfaces = engine.surface_policy();
  double now = 0;
  CHECK(SettleMap(engine, now) == 0);  // Admitted pages stand for their cards.
  const auto other = FindCard(engine.layout(), 2)->bounds;
  for (int trip = 0; trip < 2; ++trip) {
    engine.Perform(Action::kFocus, now + 10);
    SettleMap(engine, now);
    CHECK(surfaces.surfaces().at(10).mode == SurfaceMode::kLive);
    const auto focused_pages =
        StaticMotionFrame(engine.layout(), engine.viewport(), engine.policy(), now);
    const auto page = focused_pages.samples.front().content_extent;
    engine.Perform(Action::kMap, now + 10);
    CheckPagesKeepTheirShapeInMap(focused_pages, engine);
    const auto capture = surfaces.surfaces().at(10);
    CHECK(capture.mode == SurfaceMode::kRetainPending && !capture.sample_render);
    // The controller reports the viewport its capture shows: the Focus page's.
    CHECK(surfaces.Ready(10, capture.generation, capture.document, true,
                         {0, 0, std::ceil(page.width), std::ceil(page.height)}));
    CHECK(SettleMap(engine, now) == 0);
    const auto card = FindCard(engine.layout(), 1)->bounds;
    CHECK(surfaces.surfaces().at(10).sampled == Bounds{0, 0, card.width, card.height});
    CHECK(Near(FindCard(engine.layout(), 2)->bounds.width, other.width) &&
          Near(FindCard(engine.layout(), 2)->bounds.height, other.height));
    CHECK(Near(surfaces.surfaces().at(12).sampled.width, 1000));
  }
}
// A capture reports the page viewport it shows. A page laid out for Focus
// fits the Map window it returns to and needs nothing; one captured at another
// size (it never laid out for Focus) renders once at the window's Map size.
void FocusShapedCapturesRenderOnceInMap() {
  auto policy = MapResizePolicy();
  policy.reduced_motion = false;
  for (const bool laid_out_for_focus : {true, false}) {
    CanvasEngine engine(TwoMapWindows(), policy);
    engine.SetViewport({20, 80, 1700, 952}, 0);
    auto& surfaces = engine.surface_policy();
    double now = 0;
    SettleMap(engine, now);
    const auto authored = engine.layout().cards;
    const auto map_extent = StaticMotionFrame(engine.layout(), engine.viewport(),
                                              engine.policy(), now).samples.front();
    CHECK(map_extent.window == 10);
    engine.Perform(Action::kFocus, now + 10);
    SettleMap(engine, now);
    const auto focus_extent = StaticMotionFrame(engine.layout(), engine.viewport(),
                                                engine.policy(), now).samples.front();
    CHECK(focus_extent.window == 10 &&
          !Near(focus_extent.content_extent.width, map_extent.content_extent.width));
    engine.Perform(Action::kMap, now + 10);
    const auto capture = surfaces.surfaces().at(10);
    CHECK(capture.mode == SurfaceMode::kRetainPending);
    const auto shown = laid_out_for_focus ? focus_extent.content_extent
                                          : map_extent.content_extent;
    CHECK(surfaces.Ready(10, capture.generation, capture.document, true,
                         {0, 0, std::ceil(shown.width), std::ceil(shown.height)}));
    CHECK(surfaces.surfaces().at(10).has_preview);
    CHECK(SettleMap(engine, now) == (laid_out_for_focus ? 0 : 1));
    const auto card = FindCard(engine.layout(), 1)->bounds;
    CHECK(engine.layout().cards == authored);
    CHECK(surfaces.surfaces().at(10).sampled == Bounds{0, 0, card.width, card.height});
  }
}
// A page that finished loading after its sample renders once more, keeping
// its partial sample on screen. A preview that lost its image renders again.
// Neither ever shows the unavailable notice.
void LoadedOrLostSamplesRenderAgain() {
  Layout map;
  map.cards = {{1, {0, 100, 640, 830}, {100}}, {2, {700, 100, 640, 830}, {101}}};
  map.active = 1;
  SurfacePolicy surfaces;
  surfaces.Reconcile(map);
  SettleSurfaces(surfaces);
  const std::set<Id> both{100, 101};
  surfaces.MapSettled(both);
  const auto rendering = [&] {
    std::vector<Id> result;
    for (const auto& [window, surface] : surfaces.surfaces())
      if (surface.sample_render) result.push_back(window);
    return result;
  };
  CHECK(rendering().empty());
  surfaces.RefreshSample(100);
  CHECK(surfaces.surfaces().at(100).has_preview);
  CHECK(rendering() == std::vector<Id>({100}));
  SettleSurfaces(surfaces);
  CHECK(surfaces.surfaces().at(100).mode == SurfaceMode::kFrozen);
  CHECK(Near(surfaces.surfaces().at(100).sampled.width, 640));
  surfaces.MapSettled(both);
  CHECK(rendering().empty());
  surfaces.SampleLost(101);
  const auto lost = surfaces.surfaces().at(101);
  CHECK(!lost.has_preview && !lost.sample_failed);
  CHECK(rendering() == std::vector<Id>({101}));
  CHECK(!surfaces.SampleUnavailable(101));
  SettleSurfaces(surfaces);
  CHECK(surfaces.surfaces().at(101).mode == SurfaceMode::kFrozen);
  CHECK(surfaces.surfaces().at(101).has_preview);
}
// A Map page renders at its window's own world size, scaled by the zoom, so a
// live or freshly rendered page matches its window without stretching.
void MapPanesCarryTheirWorldContentExtent() {
  const auto policy = MapResizePolicy();
  const Bounds viewport{20, 80, 1400, 952};
  Layout map;
  map.cards = {{1, {-340, 220, 1400, 900}, {10}}, {2, {1200, 200, 1000, 900}, {12}}};
  map.active = 1;
  const auto frame = StaticMotionFrame(map, viewport, policy, 0);
  CHECK(frame.samples.size() == 2);
  for (const auto& sample : frame.samples) {
    const auto* card = FindCard(map, sample.card);
    const auto content = MotionSampleContentBounds(sample, Mode::kMap, policy);
    CHECK(sample.content_policy == ContentExtentPolicy::kRetain);
    CHECK(card && Near(sample.content_extent.width, card->bounds.width));
    CHECK(card && sample.content_extent.height < card->bounds.height);
    CHECK(sample.fit_content);
    CHECK(Near(content.width / sample.content_extent.width,
               content.height / sample.content_extent.height));
  }
}
// A Map resize without a live gesture (keyboard, agent or undo) leaves a stale
// sample. It stays on screen, unstretched, until one unseen render replaces it.
void StaleMapSampleRendersOnceAtTheNewSize() {
  const auto policy = MapResizePolicy();
  Layout source;
  source.cards = {{1, {-340, 220, 1400, 900}, {10}}, {2, {1200, 200, 1000, 900}, {12}}};
  source.active = 1;
  CanvasEngine engine(source, policy);
  engine.SetViewport({20, 80, 1400, 952}, 0);
  auto& surfaces = engine.surface_policy();
  double now = 0;
  SettleMap(engine, now);
  const auto before = surfaces.surfaces().at(10);
  CHECK(before.mode == SurfaceMode::kFrozen);
  CHECK(Near(before.sampled.width, 1400) && Near(before.sampled.height, 900));
  CHECK(engine.ResizeWindowByKeyboard(10, {20, 40}, now + 10));
  CHECK(!surfaces.surfaces().at(10).sample_render);  // Waits for Map to settle.
  engine.UpdateMapSurfaces(now + 10);
  const auto render = surfaces.surfaces().at(10);
  CHECK(render.mode == SurfaceMode::kResumePending && render.sample_render);
  // The stale sample stays shown, at its own size, until the capture lands.
  CHECK(render.has_preview);
  CHECK(Near(render.sampled.width, 1400) && Near(render.sampled.height, 900));
  CHECK(surfaces.surfaces().at(12).mode == SurfaceMode::kFrozen);
  CHECK(surfaces.CanReceivePresentation(engine.layout(), 10, render.generation,
                                        render.document));
  const SurfacePresentationTiming on_time{1'000'000, 1'100'000, 1'110'000, 2'000'000};
  CHECK(surfaces.Presented(engine.layout(), 10, render.generation, render.document, on_time));
  const auto capture = surfaces.surfaces().at(10);
  CHECK(capture.mode == SurfaceMode::kRetainPending && capture.sample_render);
  CHECK(capture.generation > render.generation);
  CHECK(!surfaces.Presented(engine.layout(), 10, render.generation, render.document, on_time));
  CHECK(surfaces.Ready(10, capture.generation, capture.document, true));
  const auto fresh = surfaces.surfaces().at(10);
  CHECK(fresh.mode == SurfaceMode::kFrozen && fresh.has_preview && !fresh.sample_render);
  CHECK(Near(fresh.sampled.width, 940 * kMapResizeMaxAspect) &&
        Near(fresh.sampled.height, 940));
  for (int tick = 0; tick < 10; ++tick) surfaces.Reconcile(engine.layout());
  CHECK(surfaces.surfaces().at(10) == fresh);
}
// A Map page with no sample renders once, unseen, instead of showing the
// unavailable notice. Renders are bounded; only a failed render is final.
void MissingMapSamplesRenderOnceWithBoundedConcurrency() {
  Layout map;
  for (Id index = 0; index < 5; ++index)
    map.cards.push_back({index + 1, {double(index) * 700, 100, 640, 830}, {100 + index}});
  map.active = 1;
  SurfacePolicy surfaces;
  surfaces.Reconcile(map);
  for (Id window = 100; window < 105; ++window) {
    const auto pending = surfaces.surfaces().at(window);
    CHECK(pending.mode == SurfaceMode::kRetainPending);
    CHECK(surfaces.Ready(window, pending.generation, pending.document, false));
  }
  const auto rendering = [&] {
    std::vector<Id> result;
    for (const auto& [window, surface] : surfaces.surfaces())
      if (surface.sample_render) result.push_back(window);
    return result;
  };
  const std::set<Id> all{100, 101, 102, 103, 104};
  CHECK(rendering().empty());
  surfaces.MapSettled(all);
  CHECK(rendering() == std::vector<Id>({100, 101}));
  for (Id window = 102; window < 105; ++window) {
    CHECK(surfaces.surfaces().at(window).mode == SurfaceMode::kUnavailable);
    CHECK(!surfaces.SampleUnavailable(window));  // Queued: no notice yet.
  }
  const auto finish = [&](Id window, bool captured) {
    auto surface = surfaces.surfaces().at(window);
    if (captured) {
      CHECK(surfaces.Ready(window, surface.generation, surface.document, true));
      surface = surfaces.surfaces().at(window);
      CHECK(surface.mode == SurfaceMode::kRetainPending);
    }
    CHECK(surfaces.Ready(window, surface.generation, surface.document, captured));
  };
  finish(100, true);
  CHECK(surfaces.surfaces().at(100).mode == SurfaceMode::kFrozen);
  CHECK(rendering() == std::vector<Id>({101, 102}));
  finish(101, false);
  CHECK(surfaces.SampleUnavailable(101));
  CHECK(rendering() == std::vector<Id>({102, 103}));
  const auto expiring = surfaces.surfaces().at(102);
  CHECK(surfaces.Expire(102, expiring.generation, expiring.document));
  CHECK(surfaces.SampleUnavailable(102));
  CHECK(rendering() == std::vector<Id>({103, 104}));
  finish(103, true);
  finish(104, true);
  CHECK(rendering().empty());
  for (int tick = 0; tick < 20; ++tick) surfaces.Reconcile(map, tick % 2);
  surfaces.MapSettled(all);
  CHECK(rendering().empty());
  CHECK(surfaces.SampleUnavailable(101) && surfaces.SampleUnavailable(102));
  // A new document gets its own render, even in a page that failed before.
  surfaces.DocumentChanged(101);
  CHECK(rendering() == std::vector<Id>({101}));
  CHECK(!surfaces.SampleUnavailable(101));
  finish(101, true);
  // Eviction is the budget's choice: Map explains it instead of re-rendering.
  surfaces.PreviewEvicted(100);
  surfaces.Reconcile(map);
  surfaces.MapSettled(all);
  CHECK(rendering().empty() && surfaces.SampleUnavailable(100));
  // Outside Map no page renders for a sample, and queued renders are dropped.
  surfaces.DocumentChanged(103);
  CHECK(rendering() == std::vector<Id>({103}));
  auto focus = map;
  focus.mode = Mode::kFocus;
  focus.active = 4;
  surfaces.Reconcile(focus);
  CHECK(rendering().empty());
  CHECK(surfaces.surfaces().at(103).mode == SurfaceMode::kResumePending);
  CHECK(surfaces.surfaces().at(100).mode == SurfaceMode::kHidden);
}
// An off-screen Map page has no frame to capture: its render waits, and a
// render that leaves the screen before its frame arrives waits again.
void SampleRendersFollowTheScreen() {
  Layout map;
  for (Id index = 0; index < 4; ++index)
    map.cards.push_back({index + 1, {double(index) * 700, 100, 640, 830}, {100 + index}});
  map.active = 1;
  SurfacePolicy surfaces;
  surfaces.Reconcile(map);
  for (Id window = 100; window < 104; ++window) {
    const auto pending = surfaces.surfaces().at(window);
    CHECK(surfaces.Ready(window, pending.generation, pending.document, false));
  }
  const auto rendering = [&] {
    std::vector<Id> result;
    for (const auto& [window, surface] : surfaces.surfaces())
      if (surface.sample_render) result.push_back(window);
    return result;
  };
  CHECK(rendering().empty());  // Nothing captures before Map settles.
  surfaces.MapSettled({102, 103});
  CHECK(rendering() == std::vector<Id>({102, 103}));
  CHECK(!surfaces.SampleUnavailable(100) && !surfaces.SampleUnavailable(101));
  // Panning: 103 leaves before its frame, 100 arrives and takes the slot.
  surfaces.MapSettled({100, 102});
  CHECK(rendering() == std::vector<Id>({100, 102}));
  const auto waiting = surfaces.surfaces().at(103);
  CHECK(waiting.mode == SurfaceMode::kUnavailable && !waiting.sample_failed);
  // A presented render is captured even if its window then leaves the screen.
  const auto shown = surfaces.surfaces().at(102);
  CHECK(surfaces.Ready(102, shown.generation, shown.document, true));
  surfaces.MapSettled({100});
  const auto capture = surfaces.surfaces().at(102);
  CHECK(capture.mode == SurfaceMode::kRetainPending && capture.sample_render);
  CHECK(surfaces.Ready(102, capture.generation, capture.document, true));
  CHECK(surfaces.surfaces().at(102).mode == SurfaceMode::kFrozen);
  CHECK(rendering() == std::vector<Id>({100}));
  surfaces.MapSettled({100, 101, 103});
  CHECK(rendering() == std::vector<Id>({100, 101}));
  surfaces.Reconcile(map);
  CHECK(rendering() == std::vector<Id>({100, 101}));
}
// The unavailable notice belongs to a settled Map only. Focus, Multitask and
// every intermediate frame of a mode transition show the page surface.
void UnavailableNoticeIsMapOnlyAndSettled() {
  Policy policy;
  policy.wait_for_surfaces = true;
  Layout source;
  source.cards = {{1, {0, 100, 640, 830}, {10}}, {2, {700, 100, 640, 830}, {12}}};
  source.active = 1;
  CanvasEngine engine(source, policy);
  engine.SetViewport({0, 0, 1400, 952}, 0);
  auto& surfaces = engine.surface_policy();
  const auto fail = [&](Id window, double now) {
    for (int step = 0; step < 2; ++step) {
      engine.UpdateMapSurfaces(now);
      const auto surface = surfaces.surfaces().at(window);
      surfaces.Ready(window, surface.generation, surface.document, false);
    }
  };
  fail(10, 100);
  CHECK(surfaces.SampleUnavailable(10));
  const auto other = surfaces.surfaces().at(12);
  surfaces.Ready(12, other.generation, other.document, true);
  CHECK(engine.ExplainsMissingPreview(10, 100));
  CHECK(!engine.ExplainsMissingPreview(12, 100));
  engine.Perform(Action::kFocus, 1000);
  CHECK(engine.layout().mode == Mode::kFocus);
  for (double now : {1000.0, 1100.0, 5000.0})
    CHECK(!engine.ExplainsMissingPreview(10, now));
  const auto resume = surfaces.surfaces().at(10);
  CHECK(resume.mode == SurfaceMode::kResumePending);
  surfaces.Ready(10, resume.generation, resume.document, false);
  engine.Tick(5500);
  engine.Tick(6000);
  CHECK(!engine.ExplainsMissingPreview(10, 6000));
  // It failed in Map and again in Focus: returning to Map does not retry.
  engine.Perform(Action::kMap, 7000);
  CHECK(engine.layout().mode == Mode::kMap);
  engine.UpdateMapSurfaces(7000);  // Mid-transition: nothing starts.
  CHECK(surfaces.SampleUnavailable(10));
  const double end = engine.motion_plan().start_ms + engine.motion_plan().duration_ms;
  CHECK(end > 7000);
  CHECK(!engine.ExplainsMissingPreview(10, 7000));  // Transition frames.
  CHECK(!engine.ExplainsMissingPreview(10, end - 1));
  CHECK(engine.ExplainsMissingPreview(10, end + 1));
  // A page that presents live can render for its Map sample again.
  SettleSurfaces(surfaces);
  engine.Tick(8000);
  engine.Tick(8500);
  engine.Perform(Action::kFocus, 9000);
  const auto retry = surfaces.surfaces().at(10);
  CHECK(retry.mode == SurfaceMode::kResumePending);
  CHECK(surfaces.Ready(10, retry.generation, retry.document, true));
  engine.Perform(Action::kMap, 10000);
  const auto capture = surfaces.surfaces().at(10);
  CHECK(capture.mode == SurfaceMode::kRetainPending);
  CHECK(surfaces.Ready(10, capture.generation, capture.document, false));
  engine.Tick(20000);
  engine.UpdateMapSurfaces(20000);
  CHECK(surfaces.surfaces().at(10).sample_render);
  CHECK(!engine.ExplainsMissingPreview(10, 20000));
}
// Retained samples are painted proportionally: never stretched on one axis.
void RetainedSamplesKeepTheirAspect() {
  CHECK(RetainedSampleBounds({10, 20, 400, 300}, 800, 600) == Bounds{10, 20, 400, 300});
  CHECK(RetainedSampleBounds({10, 20, 400, 500}, 800, 600) == Bounds{10, 20, 400, 300});
  CHECK(RetainedSampleBounds({10, 20, 400, 100}, 800, 600) == Bounds{10, 20, 400, 300});
  // A sample of a smaller window keeps its own page width on screen.
  CHECK(RetainedSampleBounds({10, 20, 500, 400}, 800, 600, 400) ==
        Bounds{10, 20, 400, 300});
  const auto inf = std::numeric_limits<double>::infinity();
  CHECK(RetainedSampleBounds({10, 20, 400, 300}, 0, 600) == Bounds{});
  CHECK(RetainedSampleBounds({10, 20, 400, 300}, 800, inf) == Bounds{});
  CHECK(RetainedSampleBounds({10, 20, 0, 300}, 800, 600) == Bounds{});
  CHECK(RetainedSampleBounds({10, 20, 400, 300}, 800, 600, inf) ==
        Bounds{10, 20, 400, 300});
}
// A sample keeps the page's own raster: device pixels of its document
// viewport, fitted uniformly to the capture bound. Map later shows it at a
// fraction of that size, so it is never scaled up into a fuzzy preview.
void RetainedSamplesKeepThePageRaster() {
  const SamplePixels bound{1024, 1024};
  CHECK(RetainedSampleCaptureSize(400, 300, 2, bound) == SamplePixels{800, 600});
  CHECK(RetainedSampleCaptureSize(400, 300, 1, bound) == SamplePixels{400, 300});
  // Alex's resized Map window: a 1036 x 700 DIP page on a 2x display.
  const auto resized = RetainedSampleCaptureSize(1036, 700, 2, bound);
  CHECK(resized == SamplePixels{1024, 691});
  // Map shows its content at about .37 zoom: 767 device pixels wide.
  CHECK(resized.width >= 1036 * .37 * 2);
  CHECK(RetainedSampleCaptureSize(3000, 200, 2, bound) == SamplePixels{1024, 68});
  const auto inf = std::numeric_limits<double>::infinity();
  CHECK(RetainedSampleCaptureSize(0, 300, 2, bound) == SamplePixels{});
  CHECK(RetainedSampleCaptureSize(400, inf, 2, bound) == SamplePixels{});
  CHECK(RetainedSampleCaptureSize(400, 300, 0, bound) == SamplePixels{});
  CHECK(RetainedSampleCaptureSize(400, 300, 2, {}) == SamplePixels{});
}
// Map shows a retained sample at its window's content size. The capture keeps
// that many device pixels (within the page's own raster), so Map never scales
// it up. Alex's case: a 2486 x 1534 window on a 5K (2x) display at .46 zoom.
void MapSamplesMatchTheirDisplaySize() {
  const double zoom = .46;
  const Bounds content{0, 0, 2486 * zoom, 1447 * zoom};
  const auto shown = RetainedSampleBound(Mode::kMap, content, 2);
  CHECK(shown == SamplePixels{2288, 1332});
  const auto capture = RetainedSampleCaptureSize(2486, 1447, 2, shown);
  CHECK(capture.width >= shown.width - 1 && capture.width <= shown.width);
  CHECK(capture.height >= shown.height - 1 && capture.height <= shown.height);
  // Never more than the page's own raster.
  CHECK(RetainedSampleCaptureSize(400, 300, 2,
        RetainedSampleBound(Mode::kMap, {0, 0, 1000, 750}, 2)) == SamplePixels{800, 600});
  CHECK(RetainedSampleBound(Mode::kMap, {0, 0, 5000, 3000}, 2) ==
        (SamplePixels{kMaximumSampleAxis, kMaximumSampleAxis}));
  // Focus and Multitask samples only carry motion; they keep a small bound.
  CHECK(RetainedSampleBound(Mode::kFocus, {0, 0, 2560, 1350}, 2) == SamplePixels{1024, 1024});
  CHECK(RetainedSampleBound(Mode::kMultitask, {0, 0, 1280, 1350}, 2) == SamplePixels{1024, 1024});
  const auto inf = std::numeric_limits<double>::infinity();
  CHECK(RetainedSampleBound(Mode::kMap, {0, 0, 0, 300}, 2) == SamplePixels{});
  CHECK(RetainedSampleBound(Mode::kMap, {0, 0, 300, inf}, 2) == SamplePixels{});
  CHECK(RetainedSampleBound(Mode::kMap, {0, 0, 300, 300}, 0) == SamplePixels{});
}
// A Map sample is captured at exactly the device pixels of the rectangle it
// is shown in, and drawn into it one-to-one. One pixel of difference resamples
// the whole image with drifting phase, which blurs text. Alex's window on a
// 2x display, across the Map heights its host can have.
void MapSamplesDrawOneToOne() {
  const Bounds card{0, 0, 2485.775223829202, 1533.9639828684578};
  const Policy policy;
  for (double hud = 0; hud <= 120; hud += 4) {
    const Bounds viewport{0, hud, 1505, 1248 - hud};
    Layout map;
    map.cards = {{1, card, {10}}};
    map.active = 1;
    const auto sample = StaticMotionFrame(map, viewport, policy, 0).samples.front();
    // The preview occupies its content rectangle with edges rounded to DIP.
    const auto content = MotionSampleContentBounds(sample, Mode::kMap, policy);
    const double left = std::round(content.x), top = std::round(content.y);
    const Bounds view{0, 0, std::round(content.right()) - left,
                      std::round(content.bottom()) - top};
    const auto bound = RetainedSampleBound(Mode::kMap, view, 2);
    CHECK(bound.width == 2 * view.width && bound.height == 2 * view.height);
    const auto capture = RetainedSampleCaptureSize(
        sample.content_extent.width, sample.content_extent.height, 2, bound);
    CHECK(capture == bound);
    const double page_width = card.width * MapScale(viewport);
    CHECK(RetainedSampleBounds(view, capture.width, capture.height, page_width, 2) == view);
  }
  // A sample of a differently shaped page (from Focus) stays proportional.
  CHECK(RetainedSampleCaptureSize(2560, 1350, 2, {2136, 1238}) == SamplePixels{2136, 1126});
  CHECK(RetainedSampleBounds({0, 0, 1068, 619}, 2136, 1126, 0, 2) == Bounds{0, 0, 1068, 563});
  // Within one DIP of its target width it is drawn at its own pixels, never
  // resampled by a fraction of a pixel (which blurs text).
  CHECK(RetainedSampleBounds({0, 0, 1068, 619}, 2135, 1126, 1067.7, 2) ==
        (Bounds{0, 0, 1067.5, 563}));
  // Cases from Alex's session log: the height limits the fit and the width
  // lost 3-4 pixels to rounding, so the sample was resampled. It fills.
  CHECK(RetainedSampleCaptureSize(2617, 1576, 2, {1962, 1180}) == SamplePixels{1962, 1180});
  CHECK(RetainedSampleCaptureSize(2297, 1371, 2, {1722, 1026}) == SamplePixels{1722, 1026});
  // A fresh capture matching its view draws 1:1 even before the recorded page
  // width catches up (the log showed 1626 px scaled to 827.6 DIP).
  CHECK(RetainedSampleBounds({0, 0, 813, 482}, 1626, 964, 827.599, 2) ==
        (Bounds{0, 0, 813, 482}));
  // A real size difference (a stale sample) is still scaled proportionally.
  CHECK(RetainedSampleBounds({0, 0, 1068, 619}, 1600, 840, 1067.7, 2) ==
        (Bounds{0, 0, 1067.7, 840 * 1067.7 / 1600}));
}
void CompletedSampleWaitsForMapInputToSettleBeforeStartingTheNext() {
  Layout map;
  map.cards = {{1, {0, 100, 640, 830}, {10}},
               {2, {700, 100, 640, 830}, {12}},
               {3, {1400, 100, 640, 830}, {14}}};
  map.active = 1;
  CanvasEngine engine(map);
  engine.SetViewport({0, 0, 2400, 1000}, 0);
  auto& surfaces = engine.surface_policy();
  for (const auto& [window, surface] : surfaces.surfaces())
    CHECK(surfaces.Ready(window, surface.generation, surface.document, false));
  engine.UpdateMapSurfaces(500);
  CHECK(surfaces.surfaces().at(10).sample_render);
  CHECK(surfaces.surfaces().at(12).sample_render);
  CHECK(!surfaces.surfaces().at(14).sample_render);
  const Point blank{2300, 20};
  CHECK(engine.PointerDown(blank, 2, 1, 1000));
  CHECK(engine.gesture().kind == GestureKind::kMapPan);
  engine.UpdateMapSurfaces(1001);
  // The already requested frame and capture may complete while the pointer
  // is held. Completion must preserve the queue's paused state.
  auto first = surfaces.surfaces().at(10);
  CHECK(surfaces.Ready(10, first.generation, first.document, true));
  first = surfaces.surfaces().at(10);
  CHECK(surfaces.Ready(10, first.generation, first.document, true));
  CHECK(surfaces.surfaces().at(10).mode == SurfaceMode::kFrozen);
  CHECK(!surfaces.surfaces().at(14).sample_render);
  engine.PointerUp(blank, 1, 1100);
  engine.UpdateMapSurfaces(2000);
  CHECK(surfaces.surfaces().at(14).sample_render);
}
// A sample render may wait for its page to load. Motion never waits for it.
void SampleRendersDoNotHoldMotion() {
  Policy policy;
  policy.wait_for_surfaces = true;
  Layout source;
  source.cards = {{1, {0, 100, 640, 830}, {10}}, {2, {700, 100, 640, 830}, {12}}};
  source.active = 1;
  CanvasEngine engine(source, policy);
  engine.SetViewport({0, 0, 1400, 952}, 0);
  auto& surfaces = engine.surface_policy();
  const auto retain = surfaces.surfaces().at(10);
  surfaces.Ready(10, retain.generation, retain.document, false);
  const auto other = surfaces.surfaces().at(12);
  surfaces.Ready(12, other.generation, other.document, true);
  engine.UpdateMapSurfaces(500);
  CHECK(surfaces.surfaces().at(10).sample_render);
  CHECK(engine.ResizeWindowByKeyboard(12, {40, 0}, 1000));
  CHECK(engine.motion_plan().duration_ms > 0);
  CHECK(surfaces.surfaces().at(10).sample_render);
  CHECK(!engine.motion_plan().waiting);
  CHECK(engine.Present(1001).animating);
}
void PushAndRestingHold() {
  std::vector<Card> cards{{40, {0, 100, 400, 700}, {1040}},
                          {5, {420, 100, 400, 700}, {1005}},
                          {3, {840, 100, 400, 700}, {1003}}};
  auto moved = PushMap(cards, 40, {200, 100, 400, 700});
  Layout l;
  l.cards = moved;
  l.active = 40;
  CHECK(ValidateLayout(l, Policy{}).empty());
  CHECK(Near(FindCard(l, 40)->bounds.x, 200));
  CHECK(Near(FindCard(l, 5)->bounds.x, 600));
  CHECK(Near(FindCard(l, 3)->bounds.x, 1020));
  const auto reversed = PushMap(moved, 40, {0, 100, 400, 700});
  CHECK(reversed[1].bounds == moved[1].bounds &&
        reversed[2].bounds == moved[2].bounds);
  DockHold hold;
  const Drop contact{5, DropZone::kLeft, {}, true};
  hold = ObserveDockHold(hold, contact, {50, 50}, {0, 0}, {200, 100, 400, 700},
                         {600, 100, 400, 700}, 1000);
  CHECK(!hold.armed);
  hold = ObserveDockHold(hold, contact, {50, 50}, {0, 0}, {200, 100, 400, 700},
                         {600, 100, 400, 700}, 1010);
  CHECK(hold.armed && DockHoldProgress(hold, 1509, 500) < 1);
  hold = ObserveDockHold(hold, contact, {50, 50}, {0, 0}, {201, 100, 400, 700},
                         {601, 100, 400, 700}, 1400);
  CHECK(!hold.armed && DockHoldProgress(hold, 2000, 500) == 0);
  hold = ObserveDockHold(hold, contact, {50, 50}, {0, 0}, {201, 100, 400, 700},
                         {601, 100, 400, 700}, 1410);
  CHECK(hold.armed && DockHoldProgress(hold, 1910, 500) == 1);
  hold = ObserveDockHold(hold, contact, {50.1, 50}, {0, 0},
                         {201, 100, 400, 700}, {601, 100, 400, 700}, 1920);
  CHECK(!hold.armed);
  std::mt19937 random(684);
  for (int n = 0; n < 80; ++n) {
    auto scene = ExampleScene("two-row-desk");
    const Id id = scene.cards[random() % scene.cards.size()].id;
    auto desired = FindCard(scene, id)->bounds;
    desired.x += static_cast<int>(random() % 2600) - 1300;
    desired.y += static_cast<int>(random() % 2200) - 1100;
    const auto expected = ClampMap(desired);
    scene.cards = PushMap(scene.cards, id, desired);
    CHECK(ValidateLayout(scene, Policy{}).empty());
    CHECK(FindCard(scene, id)->bounds == expected);
  }
}
void FloatingMoveNudgesOnRelease() {
  // A drop moves each overlapped neighbour out its nearest side, keeping the
  // gutter, and the cascade follows that side. Untouched cards stay put.
  const Policy policy;
  std::vector<Card> row{{1, {0, 60, 640, 830}, {1000}},
                        {2, {710, 60, 640, 830}, {1001}},
                        {3, {1420, 60, 640, 830}, {1002}},
                        {4, {0, 1050, 640, 830}, {1003}}};
  auto dropped = DropMap(row, 1, {250, 60, 640, 830}, policy);
  CHECK(dropped[0].bounds == Bounds{250, 60, 640, 830});
  CHECK(Near(dropped[1].bounds.x, 910) && Near(dropped[1].bounds.y, 60));
  CHECK(dropped[1].bounds.width == 640);
  CHECK(Near(dropped[2].bounds.x, 1570));
  CHECK(dropped[3].bounds == row[3].bounds);
  // A vertical overlap that needs more than 15% of the height nudges down.
  dropped = DropMap(row, 1, {0, 400, 640, 830}, policy);
  CHECK(dropped[3].bounds == Bounds{0, 1250, 640, 830});
  CHECK(dropped[1].bounds == row[1].bounds && dropped[2].bounds == row[2].bounds);
  // Where the band blocks the nearest side, the nudge routes across instead.
  dropped = DropMap(row, 4, {710, 700, 640, 830}, policy);
  CHECK(Near(dropped[1].bounds.y, 60) && Near(dropped[1].bounds.x, 1370));
  CHECK(dropped[1].bounds.height == 830);
  for (std::size_t i = 0; i < dropped.size(); ++i)
    for (std::size_t j = i + 1; j < dropped.size(); ++j)
      CHECK(!Intersects(dropped[i].bounds, dropped[j].bounds, 20));
  // Clearing by trimming at most 15% of a dimension, no more than the move
  // would displace, shrinks the facing edge instead and pushes nothing on.
  dropped = DropMap(row, 1, {110, 60, 640, 830}, policy);
  CHECK(dropped[1].bounds == Bounds{770, 60, 580, 830});
  CHECK(dropped[2].bounds == row[2].bounds);
  // When the band blocks a vertical move, a 13% trim beats a sideways shove.
  dropped = DropMap(row, 4, {710, 800, 640, 830}, policy);
  CHECK(dropped[1].bounds == Bounds{710, 60, 640, 720});
  CHECK(dropped[2].bounds == row[2].bounds);
  // A trim may not take a window below its Map minimum.
  std::vector<Card> narrow{{1, {0, 60, 640, 830}, {1000}},
                           {2, {710, 60, 400, 830}, {1001}}};
  dropped = DropMap(narrow, 1, {110, 60, 640, 830}, policy);
  CHECK(dropped[1].bounds == Bounds{770, 60, 400, 830});
  // A minimum-width window moves 29 sideways (8%) rather than giving up 12%
  // of its height.
  std::vector<Card> minimum{{1, {0, 60, 640, 830}, {1000}},
                            {2, {710, 60, 360, 830}, {1001}}};
  dropped = DropMap(minimum, 1, {79, 810, 640, 830}, policy);
  CHECK(dropped[1].bounds == Bounds{739, 60, 360, 830});
  // Beyond the limit a window moves even though the trim would match the move.
  dropped = DropMap(row, 1, {200, 60, 640, 830}, policy);  // 150 of 640
  CHECK(dropped[1].bounds == Bounds{860, 60, 640, 830});
  auto strict = policy;
  strict.map_drop_shrink_limit = .05;
  dropped = DropMap(row, 1, {110, 60, 640, 830}, strict);
  CHECK(dropped[1].bounds == Bounds{770, 60, 640, 830});

  CanvasEngine e(ExampleScene("two-row-desk"));
  e.SetViewport({0, 0, 1200, 800}, 0);
  const auto original = e.layout();
  const double scale = MapScale(e.viewport());
  const auto card = e.Project(1000).cards.front();
  CHECK(card.card == 1);
  const Point start{card.bounds.x + 12, card.bounds.y + 15};
  const Point end{start.x + 250 * scale, start.y};
  e.PointerDown(start, 1, 1, 1000);
  e.PointerMove(end, 1010);
  // The committed layout holds still and legal while the card floats over its
  // neighbour, painting and hit testing above it.
  CHECK(e.layout() == original && e.gesture().floating);
  CHECK(ValidateLayout(e.layout(), e.policy()).empty());
  const auto floating = *e.gesture().floating;
  CHECK(Near(floating.x, 250) && Near(floating.y, 60));
  const auto held = e.Present(1010);
  CHECK(held.samples.back().card == 1);
  const auto neighbour = std::find_if(held.samples.begin(), held.samples.end(),
                                      [](auto& s) { return s.card == 2; });
  CHECK(neighbour != held.samples.end() &&
        Intersects(held.samples.back().bounds, neighbour->bounds));
  e.PointerUp(end, 1, 1020);
  CHECK(ValidateLayout(e.layout(), e.policy()).empty());
  CHECK(FindCard(e.layout(), 1)->bounds == floating);
  CHECK(Near(FindCard(e.layout(), 2)->bounds.x, 910));
  CHECK(FindCard(e.layout(), 4)->bounds == FindCard(original, 4)->bounds);
  // Neighbours slide out from under the dropped card, which stays on top.
  CHECK(e.animating(1030) && e.motion_plan().tracks.back().to.card == 1);
  e.Perform(Action::kUndo, 2000);
  CHECK(e.layout().cards == original.cards);
}
void NativePlacementDropsTheMapCard() {
  // An explicit placement puts the window's card where it was asked, as a
  // drop would, raised to the Map minimum; neighbours make room.
  CanvasEngine e(ExampleScene("two-row-desk"));
  e.SetViewport({0, 0, 1200, 800}, 0);
  const auto original = e.layout();
  const Id window = Top(*FindCard(original, 1));
  CHECK(e.PlaceMapWindow(window, {250, 60, 640, 830}, 1000));
  CHECK(FindCard(e.layout(), 1)->bounds == Bounds{250, 60, 640, 830});
  CHECK(Near(FindCard(e.layout(), 2)->bounds.x, 910));
  CHECK(ValidateLayout(e.layout(), e.policy()).empty());
  CHECK(e.animating(1010) && e.motion_plan().overlapping_start &&
        e.motion_plan().tracks.back().to.card == 1);
  e.Perform(Action::kUndo, 2000);
  CHECK(e.layout().cards == original.cards);
  CHECK(e.PlaceMapWindow(window, {-700, 350, 200, 300}, 3000));
  CHECK(FindCard(e.layout(), 1)->bounds ==
        (Bounds{-700, 350, e.policy().map_min_width, e.policy().map_min_height}));
  CHECK(!e.PlaceMapWindow(window, {0, std::numeric_limits<double>::quiet_NaN(), 640, 830}, 4000));
  CHECK(!e.PlaceMapWindow(9999, {0, 60, 640, 830}, 4000));
  // Focus keeps Map geometry too: the placement holds the mode and applies,
  // even while the Focus transition is still running.
  CHECK(e.PerformForWindow(window, Action::kFocus, 5000));
  CHECK(e.layout().mode == Mode::kFocus && e.animating(5010));
  CHECK(e.PlaceMapWindow(window, {0, 60, 700, 830}, 5010));
  CHECK(e.layout().mode == Mode::kFocus && e.layout().active == 1);
  CHECK(FindCard(e.layout(), 1)->bounds == Bounds{0, 60, 700, 830});
  CHECK(ValidateLayout(e.layout(), e.policy()).empty());
}
// Every presented frame keeps each card between its track's endpoints, moving
// one way only, so nothing jumps around a card it starts out overlapping.
void CheckStraightPaths(const CanvasEngine& e, double start) {
  const auto& plan = e.motion_plan();
  CHECK(plan.duration_ms > 0);
  for (const auto& track : plan.tracks) {
    const auto from = track.from.bounds, to = track.to.bounds;
    auto previous = from;
    for (double now = start; now <= start + plan.duration_ms; now += 4) {
      const auto frame = e.Present(now);
      const auto s = std::find_if(frame.samples.begin(), frame.samples.end(),
                                  [&](auto& s) { return s.card == track.to.card; });
      CHECK(s != frame.samples.end());
      if (s == frame.samples.end()) continue;
      const auto p = s->bounds;
      for (auto edge : {&Bounds::x, &Bounds::y, &Bounds::width, &Bounds::height}) {
        CHECK(p.*edge >= std::min(from.*edge, to.*edge) - 1e-6 &&
              p.*edge <= std::max(from.*edge, to.*edge) + 1e-6);
        CHECK((p.*edge - previous.*edge) * (to.*edge - from.*edge) >= -1e-6);
      }
      previous = p;
    }
  }
}
void FloatingSettleKeepsStraightPaths() {
  // A 250 drop moves the neighbour, a 110 drop trims it; Escape glides back.
  for (const auto& [drop, distance] :
       {std::pair{true, 250.0}, {false, 250.0}, {true, 110.0}}) {
    CanvasEngine e(ExampleScene("two-row-desk"));
    e.SetViewport({0, 0, 1200, 800}, 0);
    const double scale = MapScale(e.viewport());
    const auto card = e.Project(1000).cards.front();
    const Point start{card.bounds.x + 12, card.bounds.y + 15};
    const Point end{start.x + distance * scale, start.y};
    e.PointerDown(start, 1, 1, 1000);
    e.PointerMove(end, 1010);
    if (drop)
      e.PointerUp(end, 1, 1020);
    else
      e.Cancel(1020);
    if (drop && distance == 110)
      CHECK(FindCard(e.layout(), 2)->bounds == Bounds{770, 60, 580, 830});
    CheckStraightPaths(e, 1020);
    // Overlapping frames cannot be grabbed; the settled frame can.
    CHECK(e.Present(1020).edit_ready == (drop && distance == 110));
    CHECK(!e.animating(1020 + e.motion_plan().duration_ms));
  }
}
// The Map merge keeps the target in place and moves no neighbour that the
// stack's new edges leave clear, refuses linked cards, and springs the dropped
// window onto the stack above the covered top, which fades out beneath it.
// Undo separates the windows again; off the title bar the drop nudges.
void MapMergeMovesNoNeighbourAndSlidesOntoTheStack() {
  const Policy policy;
  Layout layout;
  layout.cards = {{1, {0, 60, 640, 830}, {1000, 1005}},
                  {2, {710, 60, 640, 830}, {1001}},
                  {3, {1420, 60, 640, 830}, {1002}}};
  layout.tree = Tile{10, 0, Axis::kAcross, .5, {Tile{11, 1}, Tile{12, 2}}};
  layout.active = 1;
  layout.next_id = 20;
  CHECK(ValidateLayout(layout, policy).empty());
  auto joined = layout;
  CHECK(!MergeStacks(joined, 1, 1, {}, policy) && !MergeStacks(joined, 9, 2, {}, policy));
  CHECK(joined == layout);
  CHECK(MergeStacks(joined, 1, 2, {}, policy));
  // The whole dropped stack goes on top, in order; the target keeps its place
  // and nothing else moves.
  CHECK(!FindCard(joined, 1));
  CHECK(FindCard(joined, 2)->windows == (std::vector<Id>{1001, 1000, 1005}));
  CHECK(FindCard(joined, 2)->bounds == layout.cards[1].bounds);
  CHECK(FindCard(joined, 3)->bounds == layout.cards[2].bounds);
  CHECK(joined.active == 2 && joined.tree && !FindLeaf(*joined.tree, 1) &&
        FindLeaf(*joined.tree, 2));
  CHECK(ValidateLayout(joined, policy).empty());
  // Linked cards never join a stack this way, as source or target.
  Layout linked;
  linked.cards = {{1, {0, 60, 640, 830}, {1000}},
                  {2, {640, 60, 640, 830}, {1001}},
                  {3, {1350, 60, 640, 830}, {1002}}};
  linked.map_docks = {{50, 1, 2, Axis::kAcross, 2}};
  linked.active = 3;
  linked.next_id = 60;
  CHECK(ValidateLayout(linked, policy, false).empty());
  auto refused = linked;
  CHECK(!MergeStacks(refused, 3, 2, {}, policy) && !MergeStacks(refused, 1, 3, {}, policy));
  CHECK(refused == linked);

  CanvasEngine e(ExampleScene("two-row-desk"));
  e.SetViewport({0, 0, 1200, 800}, 0);
  const auto original = e.layout();
  const auto shown = e.Project(1000).cards;
  const auto pane = [&](Id id) {
    return *std::find_if(shown.begin(), shown.end(),
                         [&](const auto& c) { return c.card == id; });
  };
  const Id dropped = Top(*FindCard(original, 1));
  const auto target_windows = FindCard(original, 2)->windows;
  const auto title = pane(2).hits.title;
  const Point start{pane(1).hits.title.x + 12, pane(1).hits.title.y + 15};
  const Point end{title.x + title.width / 2, title.y + title.height / 2};
  e.PointerDown(start, 1, 1, 1000);
  e.PointerMove(end, 1010);
  CHECK(e.layout() == original && e.gesture().floating);
  // The drag highlights the title bar of the stack it will join.
  const auto preview = e.Project(1010);
  CHECK(preview.drop.card == 2 && preview.drop.valid &&
        preview.drop.zone == DropZone::kStack && preview.drop.highlight == title);
  // It is the stack-onto target, never a centre swap: the target's next
  // layered edge is reported, fading in over motion_fast_ms.
  CHECK(preview.drop_edge == PlaceStackCue(pane(2).bounds, target_windows.size() + 1,
                                           Mode::kMap, e.viewport(), policy)
                                 .edge_bounds[0]);
  CHECK(preview.drop_edge.width > 0 && preview.drop_reveal == 0);
  CHECK(e.Project(1010 + policy.motion_fast_ms).drop_reveal == 1);
  const auto held_frame = e.Present(1010).samples;
  const auto held = std::find_if(held_frame.begin(), held_frame.end(),
                                 [&](const auto& s) { return s.window == dropped; });
  CHECK(held != held_frame.end() && held->card == 1);
  e.PointerUp(end, 1, 1020);
  CHECK(ValidateLayout(e.layout(), e.policy()).empty());
  CHECK(!FindCard(e.layout(), 1) && e.layout().active == 2);
  auto stacked = target_windows;
  stacked.push_back(dropped);
  CHECK(FindCard(e.layout(), 2)->windows == stacked);
  // The row below sits clear of the new edges, so nothing is nudged.
  for (const auto& c : e.layout().cards)
    CHECK(c.bounds == FindCard(original, c.id)->bounds);
  // The dropped window slides from where it was released onto the stack,
  // above the covered top, which fades out beneath it.
  const auto& plan = e.motion_plan();
  CHECK(e.animating(1030) && plan.reason == MotionReason::kStack);
  CHECK(!plan.tracks.empty() && plan.tracks.back().to.window == dropped &&
        plan.tracks.back().to.card == 2);
  const auto slide = plan.tracks.back();
  if (held != held_frame.end())
    CHECK(Near(slide.from.bounds.x, held->bounds.x) &&
          Near(slide.from.bounds.y, held->bounds.y) &&
          Near(slide.from.bounds.width, held->bounds.width) &&
          slide.from.opacity == 1);
  CHECK(std::count_if(plan.tracks.begin(), plan.tracks.end(), [&](auto& t) {
          return t.from.window == dropped;
        }) == 1);
  CHECK(std::any_of(plan.tracks.begin(), plan.tracks.end(), [&](auto& t) {
    return t.from.window == target_windows.back() &&
           t.to.role == MotionRole::kOutgoing;
  }));
  for (double now = 1020; now <= 1020 + plan.duration_ms; now += 4) {
    const auto frame = e.Present(now).samples;
    CHECK(std::count_if(frame.begin(), frame.end(),
                        [&](const auto& s) { return s.window == dropped; }) == 1);
    const auto covered = std::find_if(frame.begin(), frame.end(), [&](const auto& s) {
      return s.window == target_windows.back();
    });
    if (covered != frame.end())
      CHECK(frame.back().window == dropped &&
            covered->role == MotionRole::kOutgoing);
  }
  const auto landed = e.Present(1020 + plan.duration_ms).samples;
  CHECK(std::any_of(landed.begin(), landed.end(), [&](const auto& s) {
    return s.window == dropped && s.card == 2 && s.bounds == slide.to.bounds;
  }));
  e.Perform(Action::kUndo, 2000);
  CHECK(e.layout().cards == original.cards);
  // Just below the title bar, the same drop nudges as before.
  CanvasEngine low(ExampleScene("two-row-desk"));
  low.SetViewport({0, 0, 1200, 800}, 0);
  const Point lower{end.x, title.bottom() + 2};
  low.PointerDown(start, 1, 1, 1000);
  low.PointerMove(lower, 1010);
  CHECK(!low.Project(1010).drop.card);
  low.PointerUp(lower, 1, 1020);
  CHECK(FindCard(low.layout(), 1) && FindCard(low.layout(), 2)->windows == target_windows);
}
void ElasticNavigation() {
  double previous = 0, step = INFINITY;
  for (int raw = 20; raw < 10000; raw += 20) {
    const double y = ResistMapCameraY(raw);
    CHECK(y > previous && y < kMapVerticalMargin);
    CHECK(y - previous <= step + 1e-7);
    CHECK(Near(ResistMapCameraY(-raw), -y));
    CHECK(Near(UnresistedMapCameraY(y), raw));
    step = y - previous;
    previous = y;
  }
  previous = 120;
  for (int t = 0; t <= 700; t += 10) {
    const double y = SampleMapCameraReturn(120, t);
    CHECK(y >= 0 && y <= previous);
    previous = y;
  }
  CHECK(previous == 0);
  CanvasEngine e(ExampleScene("two-row-desk"));
  const auto cards = e.layout().cards;
  e.Wheel(0, -1, 1000);
  const auto peak = e.layout().camera_y;
  CHECK(peak > 0 && peak < kMapVerticalMargin);
  e.Tick(1119);
  CHECK(Near(e.layout().camera_y, peak));
  e.Tick(1120);
  e.Tick(1400);
  CHECK(e.layout().camera_y > 0 && e.layout().camera_y < peak);
  e.Tick(1820);
  CHECK(e.layout().camera_y == 0 && !e.animating(1820));
  CHECK(e.layout().cards == cards);
}
void NestedGroups() {
  Policy p{.linking_enabled = true};
  p.reduced_motion = true;
  const Bounds viewport{18, 92, 1244, 864};
  auto l = ExampleScene("two-row-desk");
  CHECK(JoinMapDock(l, 1, {2, DropZone::kLeft, {}, true}, p));
  const Id inner = l.map_docks.back().id;
  CHECK(JoinMapDock(l, 3, {4, DropZone::kTop, {}, true}, p));
  CHECK(JoinMapDock(l, 3, {1, DropZone::kRight, {}, true}, p));
  CHECK(JoinMapDock(l, 5, {1, DropZone::kTop, {}, true}, p));
  CHECK(JoinMapDock(l, 6, {1, DropZone::kLeft, {}, true}, p));
  CHECK(l.map_docks.size() == 5);
  CHECK(ValidateLayout(l, p).empty());
  const auto* root = FindMapDock(l, 1);
  CHECK(root && MapDockMembers(l, *root).size() == 6);
  CHECK(Near(FindCard(l, 6)->bounds.height, MapDockBounds(l, *root).height));
  CanvasEngine e(l, p);
  e.SetViewport(viewport, 0);
  e.Perform(Action::kTileAll, 1000);
  auto view = e.Project(1100);
  CHECK(view.cards.size() == 6 && view.unlink_controls.size() == 5);
  CHECK(view.link_controls.empty());
  const auto before = e.layout();
  const auto divider =
      std::find_if(view.dividers.begin(), view.dividers.end(),
                   [&](const auto& d) { return d.node == inner; });
  CHECK(divider != view.dividers.end());
  if (divider != view.dividers.end()) {
    const auto r = divider->hit;
    Point start{r.x + r.width / 2, r.y + r.height * .75};
    e.PointerDown(start, 1, 1, 1200);
    CHECK(e.gesture().kind == GestureKind::kDivider);
    e.PointerUp({start.x + 20, start.y}, 1, 1220);
    CHECK(e.layout().map_docks == before.map_docks);
    CHECK(e.Project(1300).unlink_controls.size() == 5);
    CHECK(ValidateLayout(e.layout(), p).empty());
  }
  e.Perform(Action::kFocus, 1400);
  CHECK(e.Project(1500).cards.size() == 6);
  e.Perform(Action::kUnlink, 1600);
  CHECK(ValidateLayout(e.layout(), p).empty());
  CHECK(!FindMapDock(e.layout(), e.layout().active));
  e.Perform(Action::kUndo, 1700);
  CHECK(e.Project(1800).cards.size() == 6);
  e.ClosedWindow(1000, true, 1900);
  CHECK(ValidateLayout(e.layout(), p).empty());
  CHECK(e.Project(2000).cards.size() == 5);
  CanvasEngine buttons(ExampleScene("two-row-desk"), p);
  buttons.SetViewport(viewport, 0);
  buttons.Perform(Action::kTileAll, 1000);
  const auto control = buttons.Project(1100).link_controls.front();
  buttons.PointerDown({control.bounds.x + 36, control.bounds.y + 14}, 1, 1,
                      1200);
  CHECK(buttons.layout().map_docks.size() == 1);
  CHECK(buttons.Project(1300).unlink_controls.size() == 1);
  CHECK(ValidateLayout(buttons.layout(), p).empty());
  for (auto side :
       {DropZone::kLeft, DropZone::kRight, DropZone::kTop, DropZone::kBottom}) {
    auto joined = ExampleScene("two-row-desk");
    CHECK(JoinMapDock(joined, 1, {2, DropZone::kLeft, {}, true}, p));
    CHECK(JoinMapDock(joined, 3, {4, DropZone::kLeft, {}, true}, p));
    CHECK(JoinMapDock(joined, 3, {1, side, {}, true}, p));
    CHECK(ValidateLayout(joined, p).empty());
    const auto* group = FindMapDock(joined, 1);
    CHECK(group && MapDockMembers(joined, *group).size() == 4);
    CHECK(JoinMapDock(joined, 5, {2, side, {}, true}, p));
    CHECK(ValidateLayout(joined, p).empty());
    group = FindMapDock(joined, 1);
    CHECK(group && MapDockMembers(joined, *group).size() == 5);
    const auto r = MapDockBounds(joined, *group);
    CHECK(side == DropZone::kLeft || side == DropZone::kRight
              ? Near(FindCard(joined, 5)->bounds.height, r.height)
              : Near(FindCard(joined, 5)->bounds.width, r.width));
  }
  auto cut = l;
  CHECK(UnlinkMapDock(cut, inner, p));
  CHECK(!FindMapDock(cut, 1));
  CHECK(FindMapDock(cut, 2) &&
        MapDockMembers(cut, *FindMapDock(cut, 2)).size() == 5);
  CHECK(ValidateLayout(cut, p).empty());
}
void LifecycleAndGeneratedSequences() {
  auto l = ExampleScene("two-row-desk");
  SurfacePolicy surfaces;
  surfaces.Reconcile(l);
  auto pending = surfaces.surfaces().at(1000);
  CHECK(surfaces.Ready(1000, pending.generation, pending.document, true));
  surfaces.PreviewEvicted(1000);
  CHECK(surfaces.surfaces().at(1000).mode == SurfaceMode::kUnavailable);
  surfaces.Reconcile(l);
  CHECK(surfaces.surfaces().at(1000).mode == SurfaceMode::kUnavailable);
  surfaces.Reset(l);
  auto restored = surfaces.surfaces().at(1000);
  CHECK(restored.generation > pending.generation);
  CHECK(!surfaces.Ready(1000, pending.generation, pending.document, true));
  CHECK(surfaces.Ready(1000, restored.generation, restored.document, true));
  auto original = ExampleScene("legacy-overlaps").cards;
  auto first = RepairMap(original, 1, original[0].bounds);
  std::reverse(original.begin(), original.end());
  auto reverse = RepairMap(original, 1, first[0].bounds);
  for (const auto& a : first) {
    auto b = std::find_if(reverse.begin(), reverse.end(),
                          [&](const auto& c) { return c.id == a.id; });
    CHECK(b != reverse.end() && b->bounds == a.bounds);
  }
  CanvasEngine engine(ExampleScene("parent-with-children"));
  std::mt19937 random(7823);
  for (int i = 0; i < 1000; ++i) {
    const double now = 1000 + i * 300;
    switch (random() % 8) {
      case 0:
        engine.Perform(Action::kMap, now);
        break;
      case 1:
        engine.Perform(Action::kTileAll, now);
        break;
      case 2:
        engine.Perform(Action::kFocus, now);
        break;
      case 3:
        engine.Perform(Action::kNextStack, now);
        break;
      case 4:
        engine.AdmitWindow(100000 + i, engine.active_window(), random() % 2,
                           now);
        break;
      case 5:
        engine.ClosedWindow(engine.active_window(), random() % 3, now);
        break;
      case 6:
        engine.Perform(Action::kUndo, now);
        break;
      default:
        engine.Perform(Action::kRedo, now);
        break;
    }
    CHECK(ValidateLayout(engine.layout(), engine.policy()).empty());
  }
}
void CornerResizePreservesAnchorsAndCanvasInput() {
  const Bounds initial{-340, 220, 1400, 900};
  const Minimum minimum{600, 600};
  std::mt19937 random(4109);
  for (int index = 0; index < 500; ++index) {
    const Point delta{double(int(random() % 8000) - 4000),
                       double(int(random() % 8000) - 4000)};
    const auto left = ResizeMapBounds(initial, delta, true, minimum);
    const auto right = ResizeMapBounds(initial, {-delta.x, delta.y}, false, minimum);
    CHECK(left.y == initial.y && right.x == initial.x && right.y == initial.y);
    CHECK(Near(left.right(), initial.right()));
    CHECK(left.width == right.width && left.height == right.height);
    CHECK(left.width >= minimum.width && left.height >= minimum.height);
    CHECK(left.bottom() <= kBandHeight);
  }
  Policy policy;
  policy.reduced_motion = true;
  policy.resize_target = 56;
  policy.resize_outset = 14;
  policy.resize_inside = 10;
  const Bounds viewport{20, 80, 1400, 952};
  // A compact header may use several rows. Its controls stay above both
  // native resize targets when an already authored window is projected small.
  for (double width : {77.0, 100.0, 150.0, 180.0, 400.0}) {
    const auto hits = MotionHitRegions({10, 20, width, 129}, Mode::kMap, policy);
    CHECK(hits.resize.y >= hits.title.bottom());
    CHECK(hits.resize_left.y >= hits.title.bottom());
    for (const auto control : {hits.close, hits.focus, hits.child, hits.stack}) {
      CHECK(!Intersects(control, hits.resize));
      CHECK(!Intersects(control, hits.resize_left));
    }
  }
  Layout source;
  source.cards = {{1, initial, {10, 11}},
                   {2, {1200, 200, 1000, 900}, {12}}};
  source.active = 1;
  CanvasEngine engine(source, policy);
  engine.SetViewport(viewport, 0);
  const auto pane = engine.Project(1000).cards.front();
  const auto left = Point{pane.bounds.x - 5, pane.bounds.bottom() - 20};
  const auto right = Point{pane.bounds.right() + 5, pane.bounds.bottom() - 20};
  CHECK(MapResizeCornerAt(pane.hits, left, policy) == ResizeCorner::kBottomLeft);
  CHECK(MapResizeCornerAt(pane.hits, right, policy) == ResizeCorner::kBottomRight);
  CHECK(MapResizeCornerAt(pane.hits,
      {pane.bounds.x + 20, pane.bounds.bottom() - 20}, policy) == ResizeCorner::kNone);
  CHECK(MapResizeCornerAt(pane.hits,
      {pane.bounds.right() - 20, pane.bounds.bottom() - 20}, policy) == ResizeCorner::kNone);
  CHECK(MapResizeCornerAt(pane.hits,
      {pane.bounds.x + 30, pane.bounds.bottom() + 5}, policy) == ResizeCorner::kBottomLeft);
  CHECK(MapResizeCornerAt(pane.hits,
      {pane.bounds.x - 15, pane.bounds.bottom() - 20}, policy) == ResizeCorner::kNone);
  // Exhaustively compare target membership to the native handle's documented
  // outside/inside bands. Content and panning between corners stay reachable.
  for (int x = -16; x <= int(pane.bounds.width) + 16; ++x)
    for (int y = -45; y <= 16; ++y) {
      const Point point{pane.bounds.x + x, pane.bounds.bottom() + y};
      const bool vertical = y >= -42 && y < 14;
      const bool in_left = x >= -14 && x < 42;
      const bool in_right = x >= pane.bounds.width - 42 && x < pane.bounds.width + 14;
      const bool in_band = y >= -10 || x < 10 || x >= pane.bounds.width - 10;
      const bool expected = vertical && (in_left || in_right) && in_band;
      CHECK((MapResizeCornerAt(pane.hits, point, policy) != ResizeCorner::kNone) == expected);
    }
  const auto original = engine.layout();
  const double scale = MapScale(engine.viewport());
  engine.PointerDown(left, 1, 1, 1000);
  CHECK(engine.gesture().kind == GestureKind::kMapResize);
  CHECK(engine.gesture().resize_from_left);
  const Point end{left.x - 120 * scale, left.y + 70 * scale};
  engine.PointerMove(end, 1010);
  CHECK(Near(FindCard(engine.layout(), 1)->bounds.right(), initial.right()));
  CHECK(Near(FindCard(engine.layout(), 1)->bounds.width,
             std::min(initial.width + 120,
                      (initial.height + 70) * kMapResizeMaxAspect)));
  engine.PointerUp(end, 1, 1020);
  CHECK(ValidateLayout(engine.layout(), policy).empty());
  engine.Perform(Action::kUndo, 1030);
  CHECK(engine.layout().cards == original.cards);
  engine.PointerDown(right, 1, 2, 1100);
  CHECK(engine.gesture().kind == GestureKind::kMapResize);
  CHECK(!engine.gesture().resize_from_left);
  CHECK(engine.layout().mode == Mode::kMap);
  engine.PointerMove({right.x + 80 * scale, right.y}, 1110);
  CHECK(Near(FindCard(engine.layout(), 1)->bounds.x, initial.x));
  engine.Cancel(1120);
  CHECK(engine.layout().cards == original.cards);
  const auto invalid = std::numeric_limits<double>::infinity();
  CHECK(!ResizeMapWindow(original, 999, {20, 0}, false, viewport, policy));
  CHECK(!ResizeMapWindow(original, 1, {invalid, 0}, false, viewport, policy));
  CHECK(!engine.ResizeWindowByKeyboard(10, {20, 0}, 1200));
  CHECK(!engine.ResizeWindowByKeyboard(11, {invalid, 0}, 1200));
  CHECK(engine.layout().cards == original.cards);
  CHECK(engine.ResizeWindowByKeyboard(11, {20, 40}, 1200));
  CHECK(Near(FindCard(engine.layout(), 1)->bounds.width,
             std::min(initial.width + 20,
                      (initial.height + 40) * kMapResizeMaxAspect)));
  CHECK(Near(FindCard(engine.layout(), 1)->bounds.height, initial.height + 40));
  engine.Perform(Action::kUndo, 1300);
  CHECK(engine.layout().cards == original.cards);
  const Point gap{pane.bounds.x + pane.bounds.width / 2,
                  pane.stack_cue.footprint.bottom() + 1};
  // The gap is empty canvas: a primary press there selects.
  engine.PointerDown(gap, 1, 1, 1400);
  CHECK(engine.gesture().kind == GestureKind::kSelection);
  engine.Cancel(1410);
  engine.Perform(Action::kFocus, 1500);
  CHECK(!engine.ResizeWindowByKeyboard(11, {20, 40}, 1600));
  // Retained opt-in linked fixtures keep their far edge fixed at minimum size.
  policy.linking_enabled = true;
  auto linked = source;
  CHECK(JoinMapDock(linked, 1, {2, DropZone::kRight, {}, true}, policy));
  const auto* dock = FindMapDock(linked, 1);
  CHECK(dock);
  if (dock) {
    const auto before = MapDockBounds(linked, *dock);
    for (double delta_x : {-400.0, 100000.0}) {
      const auto resized = ResizeMapWindow(linked, 1, {delta_x, 0}, true, viewport, policy);
      CHECK(resized && ValidateLayout(*resized, policy).empty());
      if (resized) CHECK(Near(MapDockBounds(*resized, *dock).right(), before.right()));
    }
  }
}
void CompactControls() {
  CanvasEngine e(ExampleScene("two-row-desk"));
  e.SetViewport({18, 92, 728, 624}, 0);
  auto verify = [&](double now) {
    for (const auto& c : e.Project(now).cards) {
      const std::vector<Bounds> buttons{c.hits.close, c.hits.focus,
                                        c.hits.child, c.hits.stack,
                                        c.hits.resize};
      CHECK(c.hits.title.height > 40);
      for (std::size_t i = 0; i < buttons.size(); ++i) {
        const auto b = buttons[i];
        CHECK(b.x >= c.bounds.x && b.y >= c.bounds.y &&
              b.right() <= c.bounds.right() && b.bottom() <= c.bounds.bottom());
        for (std::size_t j = i + 1; j < buttons.size(); ++j)
          CHECK(!Intersects(b, buttons[j]));
      }
    }
  };
  verify(1000);
  // Shrink a card on a tall display, then shrink the host. Its authored
  // dimensions must still leave usable, disjoint controls in a host whose Map
  // band, inside its 5% margins, is 624 DIP tall (see Policy::map_min_height).
  e.SetViewport({18, 92, 1600, 1600}, 2000);
  const auto grip = e.Project(3000).cards.front().hits.resize;
  Point start{grip.x + grip.width / 2, grip.y + grip.height / 2};
  e.PointerDown(start, 1, 1, 3000);
  e.PointerMove({start.x - 2000, start.y - 2000}, 3100);
  e.PointerUp({start.x - 2000, start.y - 2000}, 1, 3200);
  e.SetViewport({18, 92, 604, 624 / (1 - 2 * kMapCanvasMargin)}, 4000);
  verify(5000);
  const auto* compact = FindCard(e.layout(), 1);
  CHECK(compact && MapCardInset(compact->bounds, e.viewport(), e.policy()) <=
                       MapCardInset({0, 0, 1000, 830}, e.viewport(), e.policy()));
  CHECK(FindCard(e.layout(), 1)->bounds.width >= e.policy().map_min_width);
  CHECK(FindCard(e.layout(), 1)->bounds.height >= e.policy().map_min_height);
}
void Inputs() {
  CommandTap tap;
  CHECK(!tap.Key(true, true, false));
  CHECK(tap.Key(true, false, false));
  CHECK(!tap.Key(true, true, false));
  tap.Key(false, true, false);
  CHECK(!tap.Key(true, false, false));
  tap.Key(true, true, false);
  tap.OtherInput();
  CHECK(!tap.Key(true, false, false));
  tap.Key(true, true, false);
  tap.Cancel();
  CHECK(!tap.Key(true, false, false));
  CanvasEngine e(ExampleScene("two-row-desk"));
  e.SetViewport({0, 0, 1200, 800}, 0);
  const auto original = e.layout();
  auto card = e.Project(1000).cards.front();
  Point start{card.bounds.x + 12, card.bounds.y + 15};
  e.PointerDown(start, 1, 1, 1000);
  e.PointerMove({start.x + 180, start.y + 80}, 1010);
  CHECK(e.layout() == original && e.gesture().floating);
  CHECK(ValidateLayout(e.layout(), e.policy()).empty());
  e.Cancel();
  CHECK(!e.gesture().floating);
  CHECK(e.layout() == original);
  e.PointerDown({0, 0}, 1, 1, 1100);
  e.PointerMove({1000, 700}, 1110);
  CHECK(!e.gesture().selection.empty());
  e.PointerUp({1000, 700}, 1, 1120);
  CHECK(e.layout().mode == Mode::kMultitask);
  Cover(PlaceTree(*e.layout().tree, e.viewport(), e.policy()), e.viewport());
  e.Perform(Action::kMap, 2000);
  CHECK(e.layout().mode == Mode::kMap);
  e.Perform(Action::kMap, 2300);
  CHECK(e.layout().mode == Mode::kMultitask);
  e.Perform(Action::kFocus, 3000);
  CHECK(e.layout().mode == Mode::kFocus);
  e.Perform(Action::kReturn, 3300);
  CHECK(e.layout().mode == Mode::kMultitask);
  const auto before = Windows(e.layout());
  e.AdmitWindow(3000, e.active_window(), false, 4000);
  CHECK(e.active_window() == 3000);
  e.ClosedWindow(3000, false, 4100);
  CHECK(e.active_window() == 3000);
  e.ClosedWindow(3000, true, 4200);
  CHECK(Windows(e.layout()) == before);
  e.Perform(Action::kUndo, 4500);
  CHECK(!Windows(e.layout()).contains(3000));
  const auto dimensions = e.layout().cards[0].bounds;
  e.SetViewport({0, 0, 1000, 700}, 4600);
  CHECK(e.layout().cards[0].bounds == dimensions);
}
// Map pointer buttons (approved for laptop trackpads, November 11, 2026; mouse
// drags added December 10, 2026): a primary drag on empty canvas draws the
// selection rectangle, or pans for a mouse (SetPrimaryDragPans), and keeps
// every card behavior; a middle drag pans from anywhere; a secondary drag draws
// the rectangle from the bare ground or a live window's body, on any device,
// and a secondary press anywhere else claims nothing.
void MapPointerButtons() {
  const Bounds viewport{0, 0, 1200, 800};
  const auto map = [&] {
    CanvasEngine e(ExampleScene("two-row-desk"));
    e.SetViewport(viewport, 0);
    return e;
  };
  const Point empty{600, 780};
  {
    auto e = map();
    const auto before = e.layout();
    CHECK(e.PointerDown(empty, 1, 1, 1000));
    CHECK(e.gesture().kind == GestureKind::kSelection);
    e.PointerMove({60, 120}, 1010);
    CHECK(e.Project(1010).selection_box.has_value());
    CHECK(!e.gesture().selection.empty());
    CHECK(e.layout().camera_x == before.camera_x);
    e.Cancel(1020);
    CHECK(e.layout() == before);
  }
  {  // A primary press on a card keeps the card's own behavior.
    auto e = map();
    const auto pane = e.Project(0).cards.front();
    const Point title{pane.hits.title.x + 20, pane.hits.title.y + pane.hits.title.height / 2};
    CHECK(e.PointerDown(title, 1, 1, 1000));
    CHECK(e.gesture().kind == GestureKind::kMapMove);
    e.Cancel(1010);
  }
  for (const bool on_card : {false, true}) {
    // A secondary drag on the ground draws the rectangle; on a window that
    // isn't live it claims nothing, and dragging it draws no rectangle.
    auto e = map();
    const auto before = e.layout();
    const auto content = e.Project(0).cards.front().hits.content;
    const Point at = on_card ? Point{content.x + 20, content.y + 20} : empty;
    if (on_card) {
      CHECK(!e.PointerDown(at, 3, 1, 1000));
      CHECK(e.gesture().kind == GestureKind::kIdle);
      e.PointerMove({at.x - 300, at.y - 200}, 1010);
      CHECK(!e.Project(1010).selection_box.has_value());
      e.PointerUp({at.x - 300, at.y - 200}, 3, 1020);
    } else {
      CHECK(e.PointerDown(at, 3, 1, 1000));
      CHECK(e.gesture().kind == GestureKind::kSelection);
      e.PointerMove({at.x - 300, at.y - 200}, 1010);
      CHECK(e.Project(1010).selection_box.has_value());
      e.Cancel(1020);
    }
    CHECK(e.layout() == before && e.layout().mode == Mode::kMap);
  }
  for (const bool on_card : {false, true}) {
    // A middle drag pans, over a window too, and moves no window.
    auto e = map();
    const auto before = e.layout();
    const auto title = e.Project(0).cards.front().hits.title;
    const Point at = on_card ? Point{title.x + 20, title.y + title.height / 2} : empty;
    CHECK(e.PointerDown(at, 2, 1, 1000));
    CHECK(e.gesture().kind == GestureKind::kMapPan);
    e.PointerMove({at.x + 80, at.y}, 1010);
    CHECK(Near(e.layout().camera_x,
               before.camera_x - 80 / MapScale(e.viewport())));
    e.PointerUp({at.x + 80, at.y}, 2, 1020);
    CHECK(e.layout().cards == before.cards && e.layout().mode == Mode::kMap);
  }
  {  // Outside Map neither a middle nor a secondary press is the canvas's.
    auto e = map();
    e.Perform(Action::kFocus, 1000);
    for (double now = 1000; now < 2000; now += 16) e.Tick(now);
    const auto before = e.layout();
    CHECK(!e.PointerDown(empty, 2, 1, 2000));
    CHECK(!e.PointerDown(empty, 3, 1, 2010));
    CHECK(e.gesture().kind == GestureKind::kIdle && e.layout() == before);
  }
}
void PanAndRectangleSelection() {
  CanvasEngine pan(ExampleScene("two-row-desk"));
  const Bounds viewport{0, 0, 1200, 800};
  pan.SetViewport(viewport, 0);
  const auto original = pan.layout();
  const Point background{600, 780};
  // A middle drag pans; a primary drag on the same empty canvas selects.
  pan.PointerDown(background, 2, 1, 1000);
  pan.PointerMove({680, 740}, 1010);
  CHECK(pan.gesture().kind == GestureKind::kMapPan);
  CHECK(
      Near(pan.layout().camera_x, original.camera_x - 80 / MapScale(pan.viewport())));
  CHECK(pan.layout().cards == original.cards);
  pan.Cancel();
  CHECK(pan.layout() == original);
  pan.PointerDown(background, 2, 1, 1100);
  pan.PointerUp({680, 740}, 2, 1120);
  const auto committed = pan.layout();
  pan.Perform(Action::kUndo, 1200);
  CHECK(pan.layout() ==
        committed);  // Camera travel is navigation, not an edit.
  pan.PointerDown(background, 2, 1, 1300);
  pan.PointerMove({720, 740}, 1310);
  pan.Deactivate();
  CHECK(pan.layout() == committed);
  const auto content = pan.Project(2000).cards.front().hits.content;
  Point inside{content.x + 10, content.y + 10};
  pan.PointerDown(inside, 1, 1, 2000);
  pan.PointerUp({inside.x + 100, inside.y}, 1, 2010);
  CHECK(pan.layout() == committed);  // Page input must not pan the canvas.
  for (bool reverse_x : {false, true}) {
    for (bool reverse_y : {false, true}) {
      CanvasEngine e(original);
      e.SetViewport(viewport, 0);
      // Every corner is empty canvas, where a primary drag starts a pick:
      // left of the first card, in the gap before the third, above the band's
      // cards and in the gap before the second row.
      const auto box =
          ProjectMap({-30, 20, 1415, 940}, e.viewport(), original.camera_x);
      Point first{reverse_x ? box.right() : box.x,
                  reverse_y ? box.bottom() : box.y};
      Point last{reverse_x ? box.x : box.right(),
                 reverse_y ? box.y : box.bottom()};
      e.PointerDown(first, 1, 1, 1000);
      e.PointerMove(last, 1010);
      CHECK(e.gesture().selection == std::vector<Id>({1, 2}));
      const auto shown = e.Project(1010).selection_box;
      CHECK(shown.has_value());
      CHECK(Near(shown->x, box.x) && Near(shown->y, box.y) &&
            Near(shown->width, box.width) && Near(shown->height, box.height));
      e.PointerUp(last, 1, 1020);
      CHECK(e.layout().mode == Mode::kMultitask);
      const auto panes =
          PlaceTree(*e.layout().tree, viewport, e.policy()).panes;
      CHECK(panes.size() == 2);
      CHECK(panes[0].card == 1 && panes[1].card == 2);
      CHECK(e.layout().cards == original.cards);
    }
  }
  CanvasEngine empty(original);
  empty.SetViewport(viewport, 0);
  empty.PointerDown({1, 1}, 1, 1, 1000);
  empty.PointerUp({1000, 1}, 1, 1010);
  CHECK(empty.layout().mode == Mode::kMap);
}
// Approved November 3, 2026: a stack spreads into a vertical cascade at its
// card's on-screen top-left instead of a member column.
void StackSpreadGeometry() {
  Policy policy;
  CHECK(policy.spread_step == 72 && policy.spread_min_step == 40 &&
        policy.spread_margin == 24 && policy.spread_wheel_step == 64);
  const Bounds viewport{18, 92, 1200, 800};
  const Card stack{1, {0, 60, 640, 830}, {1000, 2001, 2002}};
  // Oldest first, 72 DIP apart, the top member last at full card height.
  const auto spread = ProjectStackSpread(stack, {200, 300, 300, 200}, viewport,
                                         0, policy, 2001);
  CHECK(spread.card == 1 && spread.step == 72 && spread.max_scroll == 0);
  CHECK(spread.bounds == Bounds{200, 300, 300, 344});
  CHECK(spread.track == Bounds{} && spread.members.size() == 3);
  if (spread.members.size() == 3) {
    const auto& oldest = spread.members[0];
    CHECK(oldest.window == 1000 && !oldest.active && !oldest.highlighted);
    CHECK(oldest.frame == Bounds{200, 300, 300, 200});
    CHECK(oldest.bounds == Bounds{200, 300, 300, 72});
    CHECK(oldest.title == Bounds{200, 300, 300, 40});
    CHECK(oldest.preview == Bounds{200, 340, 300, 32});
    CHECK(spread.members[1].highlighted && spread.members[1].frame.y == 372);
    const auto& top = spread.members[2];
    CHECK(top.window == 2002 && top.active);
    CHECK(top.bounds == Bounds{200, 444, 300, 200});
    CHECK(top.preview == Bounds{200, 484, 300, 160});
  }
  // Near the bottom it moves up only as far as the 24 DIP margin requires,
  // and horizontally it stays inside the viewport.
  CHECK(ProjectStackSpread(stack, {200, 700, 300, 200}, viewport, 0, policy)
            .bounds.y == 92 + 800 - 24 - 344);
  CHECK(ProjectStackSpread(stack, {1100, 300, 300, 200}, viewport, 0, policy)
            .bounds.x == 918);
  CHECK(ProjectStackSpread({2, {}, {1001}}, {200, 300, 300, 200}, viewport, 0,
                           policy).members.empty());
  // A long stack compresses toward the 40 DIP title bar, then scrolls.
  auto long_card = stack;
  for (Id w = 3000; w < 3020; ++w) long_card.windows.push_back(w);
  for (double offset : {-100.0, 0.0, 500.0, 1e9}) {
    const auto cascade =
        ProjectStackSpread(long_card, {200, 300, 300, 200}, viewport, offset, policy);
    CHECK(cascade.step == 40 && cascade.max_scroll == 22 * 40 + 200 - 752);
    CHECK(cascade.bounds == Bounds{200, 116, 300, 752});
    CHECK(cascade.scroll >= 0 && cascade.scroll <= cascade.max_scroll);
    CHECK(cascade.thumb.y >= cascade.track.y &&
          cascade.thumb.bottom() <= cascade.track.bottom() + 1e-6);
    for (const auto& member : cascade.members)
      CHECK(member.bounds.y >= cascade.bounds.y &&
            member.bounds.bottom() <= cascade.bounds.bottom() + 1e-6 &&
            member.bounds.height > 0);
  }
  const auto scrolled =
      ProjectStackSpread(long_card, {200, 300, 300, 200}, viewport, 1e9, policy);
  CHECK(scrolled.members.back().window == Top(long_card) &&
        scrolled.members.back().active);
  const auto opened =
      ProjectStackSpread(long_card, {200, 300, 300, 200}, viewport, 0, policy);
  CHECK(RevealSpreadMember(long_card, opened, Top(long_card)) == 22 * 40 + 72 - 752);
  CHECK(RevealSpreadMember(long_card, scrolled, 1000) == 0);
  CHECK(RevealSpreadMember(long_card, opened, 1000) == 0);
  // A full-height Focus card always scrolls, its oldest title in view first.
  const auto focus = ProjectStackSpread(stack, viewport, viewport, 0, policy);
  CHECK(focus.step == 40 && focus.max_scroll == 2 * 40 + 800 - 752 &&
        focus.members.front().frame.y == 116);
  // A step compressed to fit exactly leaves nothing to scroll, whatever the
  // rounding of the division: no track, and the whole cascade in view.
  Card twelve{1, {}, {}};
  for (Id w = 100; w < 112; ++w) twelve.windows.push_back(w);
  const auto exact =
      ProjectStackSpread(twelve, {100, 100, 300, 150}, {0, 0, 1200, 910}, 0, policy);
  CHECK(exact.step > 40 && exact.step < 72 && exact.max_scroll == 0 &&
        exact.track == Bounds{} && exact.thumb == Bounds{} &&
        exact.bounds.height == 862 && exact.members.size() == 12);
  bool clean = true;
  for (std::size_t members = 3; members <= 30; ++members) {
    Card sweep{1, {}, {}};
    for (std::size_t w = 0; w < members; ++w) sweep.windows.push_back(100 + w);
    for (int height = 400; height <= 1400; height += 3)
      for (int card_height = 150; card_height <= 600; card_height += 7) {
        const auto cascade =
            ProjectStackSpread(sweep, {100, 100, 300, double(card_height)},
                               {0, 0, 1200, double(height)}, 0, policy);
        // The scroll is a real distance or nothing, and a track means one.
        clean &= (cascade.max_scroll == 0 || cascade.max_scroll > 1e-3) &&
                 (cascade.max_scroll > 0) == (cascade.track.width > 0);
      }
  }
  CHECK(clean);
}
// A cascade compressed to fit its room exactly can leave the bound it is moved
// within a rounding below the margin that bounds it from above: the margin
// wins, the same on every compiler. (A clamp with its bounds the wrong way
// round is undefined, and standard libraries resolve it differently.)
void ACascadeThatJustFitsStaysAtTheTopMargin() {
  Policy policy;
  const Bounds viewport{0, 92, 1200, 960.3886341017334};
  const Card stack{1, {}, {1000, 2001, 2002, 2003, 2004}};
  const double height = 642.9887237172926, margin = viewport.y + policy.spread_margin;
  const double room = viewport.height - 2 * policy.spread_margin;
  // The bound is below the margin by rounding, at this height.
  const double step = (room - height) / 4, shown = std::min(4 * step + height, room);
  CHECK(margin + room - shown < margin && 4 * step + height - room <= 1e-6);
  for (double y : {100.0, 116.0, 200.0, 400.0}) {
    const auto spread = ProjectStackSpread(stack, {50, y, 300, height}, viewport, 0, policy);
    CHECK(spread.max_scroll == 0 && spread.members.size() == 5);
    CHECK(spread.bounds.y == margin && spread.members.front().frame.y == margin);
  }
}
void StackSpreadAndDetach() {
  Policy policy;
  policy.reduced_motion = true;
  const Bounds viewport{18, 92, 1200, 800};
  auto initial = ExampleScene("parent-with-children");
  initial.cards.resize(2);
  const auto ids = Windows(initial);
  for (Id member : initial.cards.front().windows) {
    auto layout = initial;
    const auto before = layout;
    auto drop = PreviewStackDrop(layout, 1, member, {800, 650}, viewport, policy);
    CHECK(drop.valid);
    CHECK(layout == before);  // Preview cannot promote or remove a tab.
    CHECK(DetachStackWindow(layout, 1, member, drop, viewport, policy));
    CHECK(layout.cards.size() == before.cards.size() + 1);
    CHECK(Windows(layout) == ids);
    CHECK(Top(*FindCard(layout, layout.active)) == member);
    CHECK(FindCard(layout, layout.active)->bounds.width == before.cards[0].bounds.width);
    CHECK(ValidateLayout(layout, policy).empty());
    auto expected = before.cards.front().windows;
    std::erase(expected, member);
    CHECK(FindCard(layout, 1)->windows == expected);
  }
  for (Mode mode : {Mode::kFocus, Mode::kMultitask})
    for (Id member : initial.cards.front().windows)
      for (Id target : {Id{1}, Id{2}})
        for (auto zone : {DropZone::kLeft, DropZone::kRight, DropZone::kTop,
                          DropZone::kBottom}) {
          if (mode == Mode::kFocus && target == 2) continue;
          auto layout = initial;
          layout.mode = mode;
          layout.tree = BuildWorkspaceTiles(layout, {1, 2}, viewport, policy,
                                               &layout.next_id);
          const auto target_bounds = mode == Mode::kFocus
                                         ? viewport
                                         : PlaceTree(*layout.tree, viewport, policy).panes[target - 1].bounds;
          Point point{target_bounds.x + target_bounds.width / 2,
                        target_bounds.y + target_bounds.height / 2};
          if (zone == DropZone::kLeft) point.x = target_bounds.x + 1;
          if (zone == DropZone::kRight) point.x = target_bounds.right() - 1;
          if (zone == DropZone::kTop)
            point.y = target_bounds.y +
                      (mode == Mode::kMultitask && target != 1
                           ? policy.pane_inset + policy.title_height + 1 : 1);
          if (zone == DropZone::kBottom) point.y = target_bounds.bottom() - 1;
          const auto before = layout;
          const auto drop = PreviewStackDrop(layout, 1, member, point, viewport, policy);
          CHECK(drop.valid && drop.card == target && drop.zone == zone);
          CHECK(layout == before);
          CHECK(DetachStackWindow(layout, 1, member, drop, viewport, policy));
          CHECK(layout.mode == Mode::kMultitask);
          CHECK(Windows(layout) == ids);
          CHECK(Top(*FindCard(layout, layout.active)) == member);
          CHECK(ValidateLayout(layout, policy).empty());
          Cover(PlaceTree(*layout.tree, viewport, policy), viewport);
        }
  auto rejected = initial;
  rejected.mode = Mode::kFocus;
  const auto before_rejected = rejected;
  const Bounds tiny{0, 0, 300, 160};
  auto drop = PreviewStackDrop(rejected, 1, 2001, {1, 80}, tiny, policy);
  CHECK(!drop.valid);
  CHECK(!DetachStackWindow(rejected, 1, 2001, drop, tiny, policy));
  CHECK(rejected == before_rejected);
  CHECK(!PreviewStackDrop(initial, 2, 1001, {800, 650}, viewport, policy).valid);
  CHECK(!PreviewStackDrop(initial, 1, 9999, {800, 650}, viewport, policy).valid);

  CanvasEngine engine(initial, policy);
  engine.SetViewport(viewport, 0);
  const auto surfaces = engine.surface_policy().surfaces();
  engine.Perform(Action::kStackSpread, 900);
  CHECK(engine.stack_spread_open());
  auto shown = engine.Project(900);
  CHECK(shown.stack_spread && shown.stack_spread->card == initial.active &&
        shown.stack_spread->members.size() == 3);
  // Spreading uses retained frames only; every other window dims.
  CHECK(engine.surface_policy().surfaces() == surfaces);
  for (const auto& card : shown.cards)
    CHECK(card.dimmed == (card.card != 1) &&
          (card.card != 1 || card.stack_cue.edges == 0));
  engine.Perform(Action::kStackSpread, 901);
  CHECK(!engine.stack_spread_open() && engine.layout() == initial);
  shown = engine.Project(901);
  CHECK(std::none_of(shown.cards.begin(), shown.cards.end(),
                     [](const auto& c) { return c.dimmed; }));
  auto click = [&](Point p, double now) {
    engine.PointerDown(p, 1, 1, now);
    engine.PointerUp(p, 1, now + 1);
  };
  auto center = [](Bounds r) { return Point{r.x + r.width / 2, r.y + r.height / 2}; };
  auto open = [&](double now) {
    click(center(engine.Project(now).cards.front().hits.stack), now);
    return *engine.Project(now).stack_spread;
  };
  // Clicking a member promotes it and gathers the spread.
  auto spread = open(1000);
  const auto member = spread.members.front();
  engine.PointerDown(center(member.bounds), 1, 1, 1010);
  CHECK(engine.layout() == initial);
  engine.PointerUp(center(member.bounds), 1, 1011);
  CHECK(engine.active_window() == member.window);
  CHECK(!engine.stack_spread_open());
  engine.Perform(Action::kUndo, 1020);
  CHECK(engine.layout() == initial);
  // Past the 5 DIP threshold the member detaches: the spread gathers and the
  // drop targets apply. Escape restores everything.
  spread = open(1100);
  const auto start = center(spread.members.front().bounds);
  engine.PointerDown(start, 1, 1, 1110);
  engine.PointerMove({start.x + 4, start.y}, 1115);
  CHECK(engine.stack_spread_open());
  engine.PointerMove({start.x + 6, start.y}, 1116);
  CHECK(!engine.stack_spread_open());
  engine.PointerMove({800, 700}, 1120);
  CHECK(engine.layout() == initial);
  CHECK(engine.Project(1120).ghost_window == spread.members.front().window);
  engine.Cancel();
  CHECK(engine.layout() == initial && !engine.stack_spread_open());
  spread = open(1200);
  engine.PointerDown(center(spread.members.front().bounds), 1, 1, 1210);
  engine.PointerUp({800, 700}, 1, 1220);
  CHECK(engine.layout().cards.size() == 3);
  CHECK(Windows(engine.layout()) == ids);
  engine.Perform(Action::kUndo, 1230);
  // Accepted IDs stay reserved after undo, as with all structural edits.
  initial.next_id = engine.layout().next_id;
  CHECK(engine.layout() == initial);
  // An outside click gathers; the wheel scrolls only the spread.
  open(1300);
  click({viewport.right() - 4, viewport.bottom() - 4}, 1310);
  CHECK(!engine.stack_spread_open());
  open(1400);
  const double camera = engine.layout().camera_x;
  engine.Wheel(10, 10, 1401);
  CHECK(engine.layout().camera_x == camera);
  CHECK(engine.Project(1401).stack_spread->scroll == 0);
  engine.Deactivate();
  CHECK(!engine.stack_spread_open() && engine.layout() == initial);

  // Keyboard: Space spreads the active card with its top highlighted, Up and
  // Down move the highlight, Return promotes and Escape gathers.
  CHECK(!engine.StackSpreadKey(SpreadKey::kNext, 2000));
  CHECK(engine.StackSpreadKey(SpreadKey::kToggle, 2000));
  auto highlighted = [&](double now) {
    const auto view = engine.Project(now);
    if (view.stack_spread)
      for (const auto& m : view.stack_spread->members)
        if (m.highlighted) return m.window;
    return Id{0};
  };
  CHECK(highlighted(2000) == 2002);
  CHECK(engine.StackSpreadKey(SpreadKey::kNext, 2010) && highlighted(2010) == 2002);
  CHECK(engine.StackSpreadKey(SpreadKey::kPrevious, 2020) && highlighted(2020) == 2001);
  CHECK(engine.StackSpreadKey(SpreadKey::kPrevious, 2030) && highlighted(2030) == 1000);
  CHECK(engine.StackSpreadKey(SpreadKey::kPrevious, 2040) && highlighted(2040) == 1000);
  CHECK(engine.StackSpreadKey(SpreadKey::kPromote, 2050));
  CHECK(!engine.stack_spread_open() && engine.active_window() == 1000);
  CHECK(FindCard(engine.layout(), 1)->windows == std::vector<Id>({2001, 2002, 1000}));
  engine.Perform(Action::kUndo, 2060);
  CHECK(engine.layout() == initial);
  CHECK(engine.StackSpreadKey(SpreadKey::kToggle, 2100) && engine.stack_spread_open());
  CHECK(engine.StackSpreadKey(SpreadKey::kGather, 2110) && !engine.stack_spread_open());
  CHECK(!engine.StackSpreadKey(SpreadKey::kGather, 2120));
  CHECK(engine.StackSpreadKey(SpreadKey::kToggle, 2130));
  CHECK(engine.StackSpreadKey(SpreadKey::kPromote, 2140));
  CHECK(!engine.stack_spread_open() && engine.layout() == initial);
  engine.PerformForWindow(Top(*FindCard(initial, 2)), Action::kFocus, 2200);
  CHECK(!engine.StackSpreadKey(SpreadKey::kToggle, 2300));
}
void StackSpreadScrollsAndKeepsItsHighlightInView() {
  // A Focus card is full height, so its spread always compresses and scrolls.
  Policy policy;
  policy.reduced_motion = true;
  const Bounds viewport{18, 92, 1200, 800};
  auto layout = ExampleScene("parent-with-children");
  layout.cards.resize(1);
  for (Id w = 3000; w < 3020; ++w) layout.cards[0].windows.push_back(w);
  layout.mode = Mode::kFocus;
  CanvasEngine engine(layout, policy);
  engine.SetViewport(viewport, 0);
  auto highlighted = [&](double now) {
    std::optional<SpreadMember> found;
    const auto view = engine.Project(now);
    for (const auto& m : view.stack_spread->members)
      if (m.highlighted) found = m;
    return found;
  };
  CHECK(engine.StackSpreadKey(SpreadKey::kToggle, 100));
  auto spread = *engine.Project(100).stack_spread;
  CHECK(spread.scroll > 0 && spread.max_scroll > 2 * 64);
  // Opening reveals the current top's title and page strip, including its count.
  CHECK(spread.count.width > 0);
  CHECK(highlighted(100) && highlighted(100)->active);
  CHECK(engine.StackSpreadKey(SpreadKey::kPrevious, 110));
  CHECK(highlighted(110) && highlighted(110)->window == 3018 &&
        highlighted(110)->bounds.height == spread.step);
  for (int press = 0; press < 30; ++press) {
    CHECK(engine.StackSpreadKey(SpreadKey::kPrevious, 120 + press));
    const auto at = highlighted(120 + press);
    CHECK(at && at->bounds.height == spread.step);
  }
  CHECK(engine.Project(200).stack_spread->scroll == 0);
  CHECK(highlighted(200) && highlighted(200)->window == 1000);
  CHECK(engine.StackSpreadKey(SpreadKey::kNext, 210));
  CHECK(highlighted(210) && highlighted(210)->window == 2001);
  // The wheel moves one policy step a notch and stops at both ends.
  engine.Wheel(0, -1, 300);
  CHECK(engine.Project(300).stack_spread->scroll == policy.spread_wheel_step);
  engine.Wheel(0, 1000, 310);
  CHECK(engine.Project(310).stack_spread->scroll == 0);
  CHECK(engine.Project(310).stack_spread->count == Bounds{});
  engine.Wheel(0, -1000, 320);
  CHECK(engine.Project(320).stack_spread->scroll == spread.max_scroll);
  // At the end the top member's bar has scrolled out above the cascade.
  CHECK(engine.Project(320).stack_spread->count == Bounds{});
  // A press on the scroll track jumps there; the track wins over the member
  // beneath it.
  spread = *engine.Project(330).stack_spread;
  const Point mid{spread.track.x + 1, spread.track.y + spread.track.height / 2};
  engine.PointerDown(mid, 1, 1, 330);
  CHECK(engine.gesture().kind == GestureKind::kStackScroll);
  CHECK(Near(engine.Project(330).stack_spread->scroll, spread.max_scroll / 2));
  // Halfway, the top member's bar is in view and carries the count, where the
  // card's own stack control sits on a bar of that height.
  {
    const auto halfway = engine.Project(330);
    const auto& top = halfway.stack_spread->members.back();
    const auto& card = halfway.cards.front();
    CHECK(top.active && halfway.stack_spread->count.width > 0);
    CHECK(Near(halfway.stack_spread->count.x - top.frame.x,
               card.hits.stack.x - card.bounds.x) &&
          Near(halfway.stack_spread->count.y - top.frame.y,
               card.hits.stack.y - card.bounds.y));
  }
  engine.PointerUp(mid, 1, 331);
  CHECK(engine.stack_spread_open());
  // Keys belong to the spread only while no pointer gesture is in progress.
  const auto member = engine.Project(340).stack_spread->members.front();
  engine.PointerDown({member.bounds.x + 10, member.bounds.y + 10}, 1, 1, 340);
  CHECK(engine.gesture().kind == GestureKind::kStackDrag);
  CHECK(!engine.StackSpreadKey(SpreadKey::kNext, 341));
  engine.Cancel();
  CHECK(!engine.stack_spread_open());
}
Point CenterOf(Bounds r) { return {r.x + r.width / 2, r.y + r.height / 2}; }
void ASpreadThatFitsHasNoTrackToSwallowPresses() {
  // Map cards whose cascade compresses to fit exactly: the step division
  // rounds, which once left a scroll of 1e-13, a track, and a 12 DIP press
  // zone over every member's right edge.
  Policy policy;
  policy.reduced_motion = true;
  struct Case { int members, host_height; };
  for (const auto [members, host_height] :
       {Case{7, 719}, Case{8, 789}, Case{8, 791}, Case{8, 802}, Case{8, 851}}) {
    auto layout = ExampleScene("parent-with-children");
    layout.cards.resize(1);
    layout.cards[0].windows.clear();
    for (int w = 0; w < members; ++w) layout.cards[0].windows.push_back(5000 + w);
    CanvasEngine engine(layout, policy);
    engine.SetViewport({18, 92, 1200, double(host_height)}, 0);
    CHECK(engine.StackSpreadKey(SpreadKey::kToggle, 10));
    const auto spread = *engine.Project(10).stack_spread;
    CHECK(spread.step >= policy.spread_min_step && spread.step <= policy.spread_step);
    CHECK(spread.max_scroll == 0 && spread.track.width == 0);
    CHECK(spread.members.size() == std::size_t(members));
    // A press at a member's right edge is that member's, not the track's.
    for (const auto& member : spread.members) {
      if (member.active) continue;
      const Point edge{member.bounds.right() - 3, member.bounds.y + 10};
      engine.PointerDown(edge, 1, 1, 20);
      CHECK(engine.gesture().kind == GestureKind::kStackDrag &&
            engine.gesture().window == member.window);
      engine.PointerUp(edge, 1, 21);
      CHECK(Top(*FindCard(engine.layout(), 1)) == member.window);
      CHECK(!engine.stack_spread_open());
      engine.Perform(Action::kUndo, 30);
      CHECK(engine.StackSpreadKey(SpreadKey::kToggle, 40));
      break;
    }
  }
}
void ASpreadOpenedDuringMotionKeepsOneCleanAnchor() {
  // While a child is admitted the card is presented twice: the incoming top
  // and the outgoing one fading out. The spread anchors on the live copy and
  // no copy of its card keeps an edge cue.
  Policy policy;  // motion on, as in the lab
  const Bounds viewport{18, 92, 1200, 800};
  auto layout = ExampleScene("parent-with-children");
  CanvasEngine engine(layout, policy);
  engine.SetViewport(viewport, 0);
  engine.AdmitWindow(90000, engine.active_window(), false, 10);
  engine.Perform(Action::kStackSpread, 60);
  CHECK(engine.stack_spread_open() && engine.animating(60));
  const auto view = engine.Project(60);
  CHECK(view.stack_spread.has_value());
  if (!view.stack_spread) return;
  const Id spread_card = view.stack_spread->card;
  int copies = 0, retiring = 0;
  for (const auto& c : view.cards) {
    if (c.card != spread_card) continue;
    ++copies;
    retiring += c.retiring;
    CHECK(c.stack_cue.edges == 0 && c.stack_cue.footprint == c.bounds);
  }
  CHECK(copies >= 2 && retiring >= 1);
  const auto live = std::find_if(view.cards.begin(), view.cards.end(),
                                 [&](const auto& c) {
                                   return c.card == spread_card && !c.retiring;
                                 });
  CHECK(live != view.cards.end());
  if (live == view.cards.end()) return;
  const auto* card = FindCard(engine.layout(), spread_card);
  CHECK(view.stack_spread->bounds ==
        ProjectStackSpread(*card, live->bounds, engine.viewport(), 0, policy,
                           Top(*card)).bounds);
  // The windows around it dim, retiring copies of other cards included.
  for (const auto& c : view.cards) CHECK(c.dimmed == (c.card != spread_card));
}
void ASpreadFollowsAMembershipChange() {
  // Closing windows under an open spread: its scroll lands inside the new
  // range at once, and a highlight on a closed window moves to the top.
  Policy policy;
  policy.reduced_motion = true;
  const Bounds viewport{18, 92, 1200, 800};
  auto layout = ExampleScene("parent-with-children");
  layout.cards.resize(1);
  for (Id w = 3000; w < 3020; ++w) layout.cards[0].windows.push_back(w);
  layout.mode = Mode::kFocus;
  CanvasEngine engine(layout, policy);
  engine.SetViewport(viewport, 0);
  CHECK(engine.StackSpreadKey(SpreadKey::kToggle, 10));
  engine.Wheel(0, -1000, 20);
  CHECK(engine.Project(20).stack_spread->scroll == 928);
  auto incoming = engine.layout();
  incoming.cards[0].windows.resize(3);
  CHECK(engine.ObserveMembership(incoming, 30));
  CHECK(engine.stack_spread_open());
  const auto after = *engine.Project(30).stack_spread;
  CHECK(after.max_scroll == 2 * 40 + 800 - 752 && after.scroll == after.max_scroll);
  // The highlight was on a window that closed; it is on the new top.
  Id lit = 0;
  for (const auto& m : after.members)
    if (m.highlighted) lit = m.window;
  CHECK(lit == 2002);
  // The stored scroll moved, not only the displayed one: one notch up is one
  // notch from the new end.
  engine.Wheel(0, 1, 40);
  CHECK(engine.Project(40).stack_spread->scroll == after.max_scroll - 64);
  // Up goes to the member below the new top.
  CHECK(engine.StackSpreadKey(SpreadKey::kPrevious, 50));
  const auto shown = engine.Project(50);
  Id highlighted = 0;
  for (const auto& m : shown.stack_spread->members)
    if (m.highlighted) highlighted = m.window;
  CHECK(highlighted == 2001);
  // A stack left with one window has nothing to spread.
  incoming = engine.layout();
  incoming.cards[0].windows.resize(1);
  CHECK(engine.ObserveMembership(incoming, 60));
  CHECK(!engine.stack_spread_open() && !engine.Project(60).stack_spread);
}
void SpaceOnAnOffscreenCardDoesNothing() {
  // The toggle key is used only if the spread opened or gathered.
  Policy policy;
  policy.reduced_motion = true;
  auto layout = ExampleScene("parent-with-children");
  CanvasEngine engine(layout, policy);
  engine.SetViewport({18, 92, 1200, 800}, 0);
  for (int i = 0; i < 40; ++i) engine.Wheel(-10, 0, 100 + i);
  engine.Tick(2000);
  const auto view = engine.Project(2000);
  CHECK(std::none_of(view.cards.begin(), view.cards.end(),
                     [](const auto& c) { return c.card == 1; }));
  CHECK(engine.layout().active == 1 && FindCard(engine.layout(), 1)->windows.size() > 1);
  CHECK(!engine.StackSpreadKey(SpreadKey::kToggle, 2001));
  CHECK(!engine.stack_spread_open());
}
void StackSpreadInAMultitaskPane() {
  Policy policy;
  policy.reduced_motion = true;
  const Bounds viewport{18, 92, 1200, 800};
  auto layout = ExampleScene("parent-with-children");
  CanvasEngine engine(layout, policy);
  engine.SetViewport(viewport, 0);
  engine.Perform(Action::kTileAll, 10);
  CHECK(engine.layout().mode == Mode::kMultitask);
  const auto tiled = engine.layout();
  CHECK(engine.PerformForWindow(Top(*FindCard(tiled, 1)), Action::kStackSpread, 20));
  auto view = engine.Project(20);
  const auto pane = *std::find_if(view.cards.begin(), view.cards.end(),
                                  [](const auto& c) { return c.card == 1; });
  CHECK(view.stack_spread && view.stack_spread->card == 1);
  if (!view.stack_spread) return;
  const auto spread = *view.stack_spread;
  // The pane's cascade fits, so it does not scroll; it is anchored at the
  // pane's left, 24 DIP below the viewport's top as the margin requires (the
  // pane's own inset is 8), every member at the pane's size.
  CHECK(spread.members.size() == 3 && spread.max_scroll == 0 && spread.step == 72);
  CHECK(spread.bounds.x == pane.bounds.x && spread.bounds.y == viewport.y + 24);
  for (const auto& m : spread.members)
    CHECK(m.frame.width == pane.bounds.width && m.frame.height == pane.bounds.height);
  // Panes outside it dim; its own pane shows no edges.
  for (const auto& c : view.cards) CHECK(c.dimmed == (c.card != 1));
  CHECK(pane.stack_cue.edges == 0);
  // Escape gathers, and a press on the oldest member's bar promotes it with
  // the tree untouched.
  engine.Cancel(30);
  CHECK(!engine.stack_spread_open() && engine.layout() == tiled);
  CHECK(engine.StackSpreadKey(SpreadKey::kToggle, 40));
  const auto oldest = engine.Project(40).stack_spread->members.front();
  const Point bar = CenterOf(oldest.title);
  engine.PointerDown(bar, 1, 1, 50);
  engine.PointerUp(bar, 1, 51);
  CHECK(!engine.stack_spread_open());
  CHECK(Top(*FindCard(engine.layout(), 1)) == oldest.window);
  CHECK(engine.layout().mode == Mode::kMultitask && engine.layout().tree == tiled.tree);
  view = engine.Project(51);
  CHECK(std::none_of(view.cards.begin(), view.cards.end(),
                     [](const auto& c) { return c.dimmed; }));
}
void StackControlTogglesItsSpread() {
  // Native title-bar stack buttons reach the engine through PerformForWindow.
  // Its cancellation of other input must not reopen the spread a second
  // press gathers; every other press still gathers it.
  Policy policy;
  policy.reduced_motion = true;
  const Bounds viewport{18, 92, 1200, 800};
  auto initial = ExampleScene("parent-with-children");
  initial.cards.resize(3);
  initial.cards[1].windows = {1001, 2003};
  // The middle pane's exposed lower sheet sits in the outer inset, clear of
  // both vertical dividers. Its click opens the stack without moving a split.
  const auto tiled = StackTilingMiddlePane();
  CanvasEngine multitask(tiled, policy);
  multitask.SetViewport(viewport, 0);
  const auto shown = multitask.Project(20);
  const auto middle = std::ranges::find(shown.cards, Id{2}, &PresentedCard::card);
  CHECK(middle != shown.cards.end());
  if (middle != shown.cards.end()) {
    CHECK(middle->stack_cue.edges == 1);
    const auto sheet = CenterOf(middle->stack_cue.edge_bounds.front());
    CHECK(!middle->bounds.contains(sheet));
    CHECK(std::ranges::none_of(shown.dividers, [sheet](const Divider& divider) {
      return divider.hit.contains(sheet);
    }));
    CHECK(multitask.PointerDown(sheet, 1, 1, 30));
    multitask.PointerUp(sheet, 1, 31);
    const auto spread = multitask.Project(31).stack_spread;
    CHECK(spread && spread->card == 2);
    CHECK(multitask.layout().tree == tiled.tree);
  }
  const Id stacked = Top(*FindCard(initial, 1)), other = Top(*FindCard(initial, 2)),
           single = Top(*FindCard(initial, 3));
  for (Mode mode : {Mode::kMap, Mode::kFocus}) {
    auto layout = initial;
    layout.mode = mode;
    CanvasEngine engine(layout, policy);
    engine.SetViewport(viewport, 0);
    const auto start = engine.layout();
    CHECK(engine.PerformForWindow(stacked, Action::kStackSpread, 1000));
    CHECK(engine.stack_spread_open());
    CHECK(engine.Project(1000).stack_spread->card == 1);
    CHECK(engine.PerformForWindow(stacked, Action::kStackSpread, 1010));
    CHECK(!engine.stack_spread_open());
    CHECK(!engine.Project(1010).stack_spread);
    CHECK(engine.layout() == start);
    CHECK(engine.PerformForWindow(stacked, Action::kStackSpread, 1020));
    CHECK(engine.stack_spread_open());
    // The window's other native controls still gather it.
    CHECK(engine.PerformForWindow(stacked, Action::kFocus, 1030));
    CHECK(!engine.stack_spread_open());
  }
  CanvasEngine engine(initial, policy);
  engine.SetViewport(viewport, 0);
  auto center = [](Bounds r) { return Point{r.x + r.width / 2, r.y + r.height / 2}; };
  auto pane = [&](Id card, double now) {
    const auto shown = engine.Project(now).cards;
    return *std::find_if(shown.begin(), shown.end(),
                         [&](const auto& c) { return c.card == card; });
  };
  // Another stack's control moves the spread; a single window has none.
  CHECK(engine.PerformForWindow(stacked, Action::kStackSpread, 2000));
  CHECK(engine.PerformForWindow(other, Action::kStackSpread, 2010));
  CHECK(engine.stack_spread_open());
  CHECK(engine.Project(2010).stack_spread->card == 2);
  CHECK(engine.PerformForWindow(single, Action::kStackSpread, 2015));
  CHECK(!engine.stack_spread_open());
  // A press on a window or the Map background gathers it.
  CHECK(engine.PerformForWindow(stacked, Action::kStackSpread, 2018));
  const Point body = center(pane(3, 2020).bounds);
  engine.PointerDown(body, 1, 1, 2020);
  engine.PointerUp(body, 1, 2021);
  CHECK(!engine.stack_spread_open());
  CHECK(engine.PerformForWindow(stacked, Action::kStackSpread, 2030));
  engine.PointerDown({viewport.right() - 4, viewport.bottom() - 4}, 1, 1, 2040);
  engine.PointerUp({viewport.right() - 4, viewport.bottom() - 4}, 1, 2041);
  CHECK(!engine.stack_spread_open());
  const auto collapsed = pane(1, 2050);
  CHECK(collapsed.stack_cue.edges == 2);
  const Point sheet = center(collapsed.stack_cue.edge_bounds.back());
  CHECK(!collapsed.bounds.contains(sheet));
  CHECK(engine.PointerDown(sheet, 1, 1, 2050));
  engine.PointerUp(sheet, 1, 2051);
  const auto from_sheet = engine.Project(2051).stack_spread;
  CHECK(from_sheet && from_sheet->card == 1);
  engine.Cancel(2052);
  // The engine-drawn stack target spreads the stack. Its count then sits on
  // the top member's title bar, as in the design system's Stack, and a press
  // there gathers the stack with nothing reordered.
  const auto start = engine.layout();
  const Point control = center(pane(1, 2100).hits.stack);
  engine.PointerDown(control, 1, 1, 2100);
  engine.PointerUp(control, 1, 2101);
  CHECK(engine.stack_spread_open());
  const auto spread = *engine.Project(2101).stack_spread;
  CHECK(!spread.members.empty() && spread.members.back().active);
  if (spread.members.empty()) return;
  const auto bar = spread.members.back().title;
  // This Map card is compact, its controls on a second row; the count sits
  // centered on the cascade's one-row bar.
  CHECK(Near(spread.count.y, bar.y + 6));
  CHECK(spread.count.width > 0 && spread.count.height > 0 &&
        spread.count.x >= bar.x && spread.count.right() <= bar.right() &&
        spread.count.y >= bar.y && spread.count.bottom() <= bar.bottom());
  const Point count = center(spread.count);
  engine.PointerDown(count, 1, 1, 2110);
  engine.PointerUp(count, 1, 2111);
  CHECK(!engine.stack_spread_open());
  CHECK(!engine.Project(2111).stack_spread);
  CHECK(engine.layout() == start);
  // The card's own control spot is covered by the cascade's oldest member: a
  // press there promotes that member, as on the design system's Stack.
  engine.PointerDown(control, 1, 1, 2120);
  engine.PointerUp(control, 1, 2121);
  CHECK(engine.stack_spread_open());
  const auto oldest = engine.Project(2121).stack_spread->members.front();
  CHECK(oldest.bounds.contains(control));
  engine.PointerDown(control, 1, 1, 2130);
  engine.PointerUp(control, 1, 2131);
  CHECK(!engine.stack_spread_open());
  CHECK(Top(*FindCard(engine.layout(), 1)) == oldest.window);
  CHECK(engine.layout() != start);
  engine.Perform(Action::kUndo, 2140);
  CHECK(engine.layout() == start);
}
void MapSamplingWaitsForFittedPageVisibility() {
  const Bounds host{0, 0, 1400, 952};
  const auto viewport = AllocateCanvasViewport(host, Mode::kMap).bounds;
  for (bool live_map : {false, true}) {
    Policy policy;
    policy.live_map = live_map;
    policy.reduced_motion = true;
    Layout layout;
    layout.cards = {{1, {0, 350, 640, 830}, {1000}}};
    layout.active = 1;
    const auto sample = StaticMotionFrame(layout, viewport, policy, 0).samples.front();
    const auto content = MotionSampleContentBounds(sample, Mode::kMap, policy);
    if (live_map)
      CheckPageFillsItsMapSlot(sample, policy);
    else
      CHECK(content.x > sample.bounds.x + 4);
    layout.cards.front().bounds.x +=
        (viewport.right() - 4 - sample.bounds.x) / MapScale(viewport);
    CanvasEngine engine(layout, policy);
    engine.SetViewport(host, 0);
    auto& surfaces = engine.surface_policy();
    if (!live_map) {
      const auto surface = surfaces.surfaces().at(1000);
      surfaces.Ready(1000, surface.generation, surface.document, false);
    }
    const auto clipped = engine.Present(100);
    CHECK(clipped.samples.size() == 1);
    CHECK(Intersects(clipped.samples.front().bounds, viewport));
    // Ordinary live content enters with the slot's side; retained content
    // still waits until its uniformly fitted captured pixels enter.
    CHECK(Intersects(MotionSampleContentBounds(
        clipped.samples.front(), Mode::kMap, policy), viewport) == live_map);
    engine.UpdateMapSurfaces(100);
    if (live_map)
      CHECK(surfaces.surfaces().at(1000).mode == SurfaceMode::kLive);
    else
      CHECK(!surfaces.surfaces().at(1000).sample_render);
    engine.Wheel(-1, 0, 200);
    engine.Tick(2000);
    engine.UpdateMapSurfaces(2000);
    CHECK(Intersects(MotionSampleContentBounds(
        engine.Present(2000).samples.front(), Mode::kMap, policy), viewport));
    if (live_map)
      CHECK(surfaces.surfaces().at(1000).mode == SurfaceMode::kLive);
    else
      CHECK(surfaces.surfaces().at(1000).sample_render);
  }
}
void LiveMapRendersVisibleWindowsAndOpensOnRelease() {
  Layout map;
  map.cards = {{1, {100, 200, 560, 600}, {100, 101}},
               {2, {800, 200, 560, 600}, {102}},
               {3, {6000, 200, 560, 600}, {103}}};
  map.active = 1;
  Policy policy;
  policy.live_map = true;
  policy.wait_for_surfaces = true;
  CanvasEngine engine(map, policy);
  engine.SetViewport({0, 0, 1400, 956}, 0);
  const auto mode = [&](Id id) { return engine.surface_policy().surfaces().at(id).mode; };
  engine.UpdateMapSurfaces(100);
  CHECK(mode(101) == SurfaceMode::kLive && mode(102) == SurfaceMode::kLive);
  CHECK(mode(100) == SurfaceMode::kHidden && mode(103) == SurfaceMode::kHidden);

  const auto before_pan = engine.Project(100).cards.front();
  engine.Wheel(-1, 0, 200);
  engine.UpdateMapSurfaces(200);
  const auto after_pan = engine.Project(200).cards.front();
  CHECK(before_pan.window == after_pan.window);
  CHECK(before_pan.bounds.x != after_pan.bounds.x);
  CHECK(before_pan.content_extent == after_pan.content_extent);
  CHECK(mode(101) == SurfaceMode::kLive && mode(102) == SurfaceMode::kLive);

  auto shown = engine.Project(400);
  const auto pane = std::ranges::find(shown.cards, 102, &PresentedCard::window);
  CHECK(pane != shown.cards.end());
  if (pane == shown.cards.end()) return;
  const Point body{pane->hits.content.x + pane->hits.content.width / 2,
                   pane->hits.content.y + pane->hits.content.height / 2};
  CHECK(engine.PointerDown(body, 1, 1, 400));
  CHECK(engine.gesture().kind == GestureKind::kMapOpen);
  engine.PointerUp({body.x + 40, body.y}, 1, 410);
  CHECK(engine.layout().mode == Mode::kMap && engine.active_window() == 101);

  CHECK(engine.PointerDown(body, 1, 1, 420));
  CHECK(engine.layout().mode == Mode::kMap);
  engine.PointerUp(body, 1, 421);
  CHECK(engine.layout().mode == Mode::kFocus && engine.active_window() == 102);
  const auto focusing = engine.Present(430);
  CHECK(focusing.animating && !focusing.waiting);
  for (const auto& sample : focusing.samples)
    CHECK(!sample.frozen);
  CHECK(mode(102) == SurfaceMode::kLive);

  engine.Perform(Action::kMap, 1000);
  engine.UpdateMapSurfaces(1010);
  const auto entering = engine.Present(1010);
  CHECK(entering.animating && !entering.waiting);
  for (const auto& sample : entering.samples)
    CHECK(!sample.frozen);

  engine.Tick(1900);
  const double delta = (engine.layout().camera_x - 6000) *
      MapScale(engine.viewport()) / 60;
  engine.Wheel(delta, 0, 2000);
  engine.UpdateMapSurfaces(2000);
  CHECK(mode(103) == SurfaceMode::kLive);
  CHECK(mode(101) == SurfaceMode::kHidden && mode(102) == SurfaceMode::kHidden);
}

void MapPressesKeepTheirDoubleClick() {
  // Toolkits keep a double-click only for the handler that claimed its first
  // press: Views' RootView clears EF_IS_DOUBLE_CLICK otherwise. A first press
  // on the already active window changes nothing, but it must still be
  // claimed, or the second press arrives as a single click and Map never
  // enters Focus.
  const Bounds host{0, 0, 1400, 956}, hud{24, 24, 160, 36};
  Layout initial;
  initial.cards = {{1, {0, 0, 900, 830}, {101}},
                   {2, {1200, 0, 900, 830}, {102}}};
  initial.active = 1;
  auto engine_for = [&] {
    CanvasEngine engine(initial);
    engine.SetViewport(host, 0, hud);
    return engine;
  };
  auto body_of = [](const PresentedCard& pane) {
    return Point{pane.bounds.x + pane.bounds.width / 2,
                 pane.bounds.y + pane.bounds.height * .6};
  };
  auto first = [](const CanvasEngine& engine, double now) {
    const auto shown = engine.Project(now).cards;
    return *std::find_if(shown.begin(), shown.end(),
                         [](const auto& c) { return c.card == 1; });
  };
  auto engine = engine_for();
  const auto pane = first(engine, 1000);
  CHECK(pane.window == 101 && pane.active);
  const auto body = body_of(pane);
  CHECK(!pane.hits.title.contains(body));
  const auto before = engine.layout();
  CHECK(engine.PointerDown(body, 1, 1, 1000));
  CHECK(engine.gesture().kind == GestureKind::kIdle && engine.layout() == before);
  engine.PointerUp(body, 1, 1001);
  CHECK(engine.PointerDown(body, 1, 2, 1100));
  engine.PointerUp(body, 1, 1101);
  CHECK(engine.layout().mode == Mode::kFocus && engine.active_window() == 101);

  // Presses that land elsewhere on the canvas are claimed by their gestures;
  // the Map HUD and a secondary press outside Map belong to other handlers.
  auto map = engine_for();
  CHECK(!map.PointerDown({25, 30}, 1, 1, 1000));
  CHECK(map.PointerDown({host.right() - 10, 8}, 1, 1, 1010));
  CHECK(map.gesture().kind == GestureKind::kSelection);
  map.Cancel(1020);
  // The window reaches the band's top under the HUD; press the part of its
  // title bar the HUD leaves uncovered.
  CHECK(pane.bounds.y < hud.bottom() && pane.hits.title.bottom() > hud.bottom() + 2);
  CHECK(map.PointerDown({pane.bounds.x + 10, hud.bottom() + 2}, 1, 1, 1030));
  CHECK(map.gesture().kind == GestureKind::kMapMove);
  map.Cancel(1040);
  map.Perform(Action::kFocus, 1050);
  CHECK(!map.PointerDown(body_of(first(map, 2000)), 3, 1, 2000));

  // Entering Map from Focus is not editable: a window ignores its press, but
  // still claims it, so the double-click focuses once the window has settled.
  auto moving = engine_for();
  moving.Perform(Action::kFocus, 1000);
  moving.Perform(Action::kMap, 2000);
  const auto entering = moving.Present(2010);
  CHECK(entering.animating && !entering.edit_ready);
  const auto settled = body_of(first(moving, 3000));
  const auto unchanged = moving.layout();
  CHECK(moving.PointerDown(settled, 1, 1, 2010));
  CHECK(moving.gesture().kind == GestureKind::kIdle && moving.layout() == unchanged);
  moving.PointerUp(settled, 1, 2011);
  CHECK(moving.PointerDown(settled, 1, 2, 3000));
  CHECK(moving.layout().mode == Mode::kFocus && moving.active_window() == 101);
}
void Malformed() {
  auto l = ExampleScene("two-row-desk");
  CHECK(ValidateLayout(l, Policy{}).empty());
  l.cards[1].windows = l.cards[0].windows;
  CHECK(!ValidateLayout(l, Policy{}).empty());
  l = ExampleScene("two-row-desk");
  l.cards[0].bounds.height = 3000;
  CHECK(!ValidateLayout(l, Policy{}).empty());
  CHECK(SampleScalar({0,100,0},0,220).value == 0);
  CHECK(SampleScalar({0,100,0},220,220).value == 100);
  CHECK(Near(SampleScalar({0,100,0},110,220).value,50));
}
// Map's band fills the canvas between kMapCanvasMargin strips, whatever the
// HUD. Even at the elastic limits no window leaves the canvas.
void MapCanvasMargins() {
  CHECK(kBandHeight == 3.5 * kReferencePageHeight);
  for (const auto host : {Bounds{0, 0, 1400, 956}, Bounds{18, 92, 640, 624},
                          Bounds{-200, -40, 380, 400}}) {
    const auto area = AllocateCanvasViewport(host, Mode::kMap);
    const double margin = kMapCanvasMargin * host.height;
    CHECK(area.feasible);
    CHECK(area.bounds ==
          Bounds{host.x, host.y + margin, host.width, host.height - 2 * margin});
    const auto band = ProjectMap({0, 0, 1, kBandHeight}, area.bounds, 0);
    CHECK(Near(band.y, host.y + margin) &&
          Near(band.bottom(), host.bottom() - margin));
    for (double pan : {-kMapVerticalMargin, kMapVerticalMargin}) {
      const auto moved = ProjectMap({0, 0, 1, kBandHeight}, area.bounds, 0, pan);
      CHECK(moved.y > host.y && moved.bottom() < host.bottom());
      const auto world = ToWorld({moved.x, moved.y}, area.bounds, 0, pan);
      CHECK(Near(world.x, 0) && Near(world.y, 0));
    }
    for (auto mode : {Mode::kFocus, Mode::kMultitask})
      CHECK(AllocateCanvasViewport(host, mode).bounds == host);
  }
  const double bad = std::numeric_limits<double>::quiet_NaN();
  CHECK(!AllocateCanvasViewport({0, 0, bad, 100}, Mode::kMap).feasible);
  CHECK(!AllocateCanvasViewport({0, 0, 100, 0}, Mode::kMap).feasible);
}
void MapHUDFloatsAboveWindows() {
  const Bounds host{0, 0, 1400, 956}, hud{24, 24, 160, 36};
  const auto map = AllocateCanvasViewport(host, Mode::kMap).bounds;
  Layout initial;
  initial.cards = {{1, {0, 0, 900, 830}, {101}},
                   {2, {1200, 0, 900, 830}, {102}}};
  initial.active = 1;
  CanvasEngine engine(initial);
  engine.SetViewport(host, 0, hud);
  CHECK(engine.viewport() == map && engine.viewport_feasible());
  engine.PointerDown({25, 30}, 1, 1, 1000);
  CHECK(engine.gesture().kind == GestureKind::kIdle);
  engine.PointerDown({host.right() - 10, 8}, 1, 1, 1001);
  CHECK(engine.gesture().kind == GestureKind::kSelection);
  engine.Cancel(1002);
  engine.PointerDown({host.right() - 10, 8}, 2, 1, 1003);
  CHECK(engine.gesture().kind == GestureKind::kMapPan);
  engine.Cancel(1004);
  // A secondary press on the ground draws the selection rectangle too.
  CHECK(engine.PointerDown({host.right() - 10, 8}, 3, 1, 1005));
  CHECK(engine.gesture().kind == GestureKind::kSelection);
  engine.Cancel(1006);
  // A window at the band's top reaches the canvas margin, under the HUD.
  // Presses on the HUD never reach it; the rest of its title bar still does.
  const auto pane = engine.Project(1100).cards.front();
  CHECK(Near(pane.bounds.y, host.y + kMapCanvasMargin * host.height +
                            MapCardInset(initial.cards.front().bounds, map,
                                         engine.policy())));
  CHECK(pane.bounds.y < hud.bottom() && pane.hits.title.bottom() > hud.bottom());
  const Point covered{pane.bounds.x + 10,
                      std::max(pane.bounds.y + 2, hud.bottom() - 4)};
  CHECK(pane.bounds.contains(covered) && hud.contains(covered));
  engine.PointerDown(covered, 1, 1, 1100);
  CHECK(engine.gesture().kind == GestureKind::kIdle);
  engine.PointerDown({covered.x, hud.bottom() + 2}, 1, 1, 1101);
  CHECK(engine.gesture().kind == GestureKind::kMapMove);
  CHECK(engine.gesture().card == pane.card);
  engine.Cancel(1110);
  const auto unchanged_metrics = [&](double now) {
    const auto before = engine.Present(now);
    const auto generation = engine.motion_plan().generation;
    const auto start = engine.motion_plan().start_ms;
    engine.SetViewport(host, now, hud);
    CHECK(engine.motion_plan().generation == generation);
    CHECK(engine.motion_plan().start_ms == start);
    CHECK(DiffMotionFrames(before, engine.Present(now)).empty());
  };
  engine.Perform(Action::kFocus, 2000);
  CHECK(engine.viewport() == host && engine.Present(2001).animating);
  unchanged_metrics(2001);
  CHECK(engine.Project(3000).cards.front().bounds == host);
  const auto focused_pages =
      StaticMotionFrame(engine.layout(), engine.viewport(), engine.policy(), 4000);
  engine.Perform(Action::kMap, 4000);
  CHECK(engine.viewport() == map && engine.Present(4001).animating);
  unchanged_metrics(4001);
  // The window returns in its Focus page's shape, still clear of the HUD.
  CheckPagesKeepTheirShapeInMap(focused_pages, engine);
  CHECK(engine.Project(5000).cards.front().bounds.y >= map.y - 1e-6);
  engine.Perform(Action::kTileAll, 6000);
  CHECK(engine.layout().mode == Mode::kMultitask && engine.viewport() == host);
  unchanged_metrics(6001);
  Cover(PlaceTree(*engine.layout().tree, engine.viewport(), engine.policy()), host);
  engine.Perform(Action::kMap, 8000);
  CHECK(engine.viewport() == map);
  const auto last = engine.Project(9000).cards.back().bounds;
  const Point end{last.right() + 1, last.bottom() + 1};
  engine.PointerDown({map.x + 1, map.y + 1}, 1, 1, 9000);
  engine.PointerMove(end, 9010);
  CHECK(engine.gesture().selection == std::vector<Id>({1, 2}));
  CHECK(engine.gesture().selection_tree.has_value());
  const Bounds mini{map.right() - 240, map.bottom() - 170, 220, 140};
  Cover({engine.Project(9010).selection_preview, {}, true}, mini);
  engine.PointerUp(end, 1, 9020);
  CHECK(engine.layout().mode == Mode::kMultitask && engine.viewport() == host);
  Cover(PlaceTree(*engine.layout().tree, engine.viewport(), engine.policy()), host);
  engine.Perform(Action::kMap, 10000);
  CHECK(engine.Present(10001).animating);
  const Bounds resized{0, 0, 1200, 800}, wrapped{24, 24, 160, 80};
  // A HUD change alone neither moves the band nor cancels motion.
  const auto generation = engine.motion_plan().generation;
  engine.SetViewport(host, 10005, wrapped);
  CHECK(engine.viewport() == map && engine.motion_plan().generation == generation);
  engine.SetViewport(resized, 10010, wrapped);
  CHECK(engine.viewport() == AllocateCanvasViewport(resized, Mode::kMap).bounds);
  CHECK(engine.motion_plan().generation == 0);
  CHECK(engine.gesture().kind == GestureKind::kIdle);
  CHECK(!engine.Present(10011).animating);
  const auto before = engine.viewport();
  engine.SetViewport({0, 0, INFINITY, 800}, 10020, wrapped);
  CHECK(engine.viewport() == before);
  for (double pixels : {0., 1., 2.}) {
    CanvasEngine interrupted(initial);
    interrupted.SetViewport(host, 0, hud);
    interrupted.Perform(Action::kFocus, 1000);
    const auto sampled = interrupted.Present(1070);
    CHECK(sampled.animating && sampled.progress > 0 && sampled.progress < 1);
    CHECK(interrupted.ObservePresentation(sampled, pixels));
    const auto physical = pixels ? *QuantizeMotionBounds(sampled, pixels) : sampled;
    for (const auto [action, now] :
         {std::pair{Action::kMap, 1100.}, {Action::kFocus, 1140.},
          {Action::kMap, 1500.}}) {
      interrupted.Perform(action, now);
      const auto replacement = interrupted.Present(now);
      for (const auto& sample : physical.samples) {
        const auto same = std::find_if(replacement.samples.begin(), replacement.samples.end(),
            [&](const auto& row) { return row.card == sample.card && row.window == sample.window; });
        CHECK(same != replacement.samples.end());
        if (same != replacement.samples.end()) {
          CHECK(Near(same->bounds.x, sample.bounds.x) && Near(same->bounds.y, sample.bounds.y));
          CHECK(Near(same->bounds.width, sample.bounds.width) &&
                Near(same->bounds.height, sample.bounds.height));
          CHECK(Near(same->opacity, sample.opacity));
        }
      }
      const auto interrupted_generation = interrupted.motion_plan().generation;
      interrupted.SetViewport(host, now, hud);
      CHECK(interrupted.motion_plan().generation == interrupted_generation);
      CHECK(interrupted.viewport() == (action == Action::kMap ? map : host));
    }
  }
}
void MapViewportTileControls() {
  const Bounds host{0, 0, 1000, 720}, hud{24, 24, 160, 500};
  const auto map = AllocateCanvasViewport(host, Mode::kMap).bounds;
  Layout tiled;
  tiled.cards = {{1, {0, 0, 600, 600}, {101, 103}},
                 {2, {0, 800, 600, 600}, {102}}};
  tiled.active = 1;
  tiled.mode = Mode::kMultitask;
  tiled.tree = Tile{100, 0, Axis::kDown, .5,
      {{101, 1, Axis::kAcross, .5, {}}, {102, 2, Axis::kAcross, .5, {}}}};
  tiled.next_id = 103;
  Policy policy;
  const auto legacy = MapFromTiles(tiled, tiled.cards, host, policy);
  CHECK(legacy == MapFromTiles(tiled, tiled.cards, host, policy, host));
  const auto projected = MapFromTiles(tiled, tiled.cards, host, policy, map);
  CHECK(projected.has_value());
  const auto usable_controls = [&](const std::vector<Card>& cards) {
    for (const auto& card : cards) {
      const auto screen = ProjectMap(card.bounds, map, 0);
      CHECK(screen.height + 1e-5 >= MapTitleHeight(screen.width - 1e-6, policy) +
                                       policy.resize_target);
    }
  };
  if (projected) {
    CheckMirrored(tiled, host, *projected);
    usable_controls(*projected);
  }
  const auto drop = PreviewStackDrop(tiled, 1, 103, {999, 540}, host, policy, map);
  CHECK(drop.valid && drop.zone == DropZone::kRight && drop.card == 2);
  auto detached = tiled;
  CHECK(DetachStackWindow(detached, 1, 103, drop, host, policy, map));
  CHECK(detached.cards.size() == 3);
  usable_controls(detached.cards);
  CanvasEngine engine(tiled);
  engine.SetViewport(host, 0, hud);
  const auto divider = engine.Project(1000).dividers.front();
  const Point start{divider.hit.x + divider.hit.width / 2,
                    divider.hit.y + divider.hit.height / 2};
  const Point end{start.x, start.y + 30};
  engine.PointerDown(start, 1, 1, 1000);
  engine.PointerUp(end, 1, 1020);
  CHECK(engine.layout().cards != tiled.cards);
  CheckMirrored(engine.layout(), host, engine.layout().cards, &tiled,
                 Axis::kDown);
  usable_controls(engine.layout().cards);
  const auto tiled_pages =
      StaticMotionFrame(engine.layout(), engine.viewport(), engine.policy(), 2000);
  engine.Perform(Action::kMap, 2000);
  CHECK(engine.viewport() == map);
  CheckPagesKeepTheirShapeInMap(tiled_pages, engine);
  usable_controls(engine.layout().cards);
}
}  // namespace
void LinkingIsParkedByDefault() {
  const Bounds viewport{0, 0, 1600, 1000};
  auto initial = ExampleScene("two-row-desk");
  initial.cards.resize(2);
  Policy disabled;
  CHECK(!disabled.linking_enabled);
  disabled.reduced_motion = true;
  auto enabled = disabled;
  enabled.linking_enabled = true;
  for (bool allow_linking : {false, true}) {
    CanvasEngine engine(initial, allow_linking ? enabled : disabled);
    engine.SetViewport(viewport, 0);
    const auto pane = engine.Project(0).cards.front();
    const Point start{pane.bounds.x + 12, pane.bounds.y + 15};
    const Point end{start.x + 70 * MapScale(viewport), start.y};
    engine.PointerDown(start, 1, 1, 1000);
    engine.PointerMove(end, 1100);
    engine.Tick(1101);
    engine.Tick(1602);
    CHECK(engine.layout().map_docks.size() == (allow_linking ? 1u : 0u));
    if (!allow_linking) {
      CHECK(!engine.gesture().dock_hold.armed);
      CHECK(!engine.Project(1602).dock_preview);
    }
  }
  auto linked = initial;
  CHECK(JoinMapDock(linked, 1, {2, DropZone::kRight, {}, true}, enabled));
  const auto windows = Windows(linked);
  CanvasEngine ordinary(linked);
  ordinary.SetViewport(viewport, 0);
  CHECK(ordinary.layout().map_docks.empty());
  CHECK(Windows(ordinary.layout()) == windows);
  ordinary.Perform(Action::kTileAll, 1000);
  CHECK(ordinary.Project(2000).link_controls.empty());
  CHECK(ordinary.Project(2000).unlink_controls.empty());
  CHECK(ordinary.RevealWindow(Top(linked.cards.front()), 2000));
  ordinary.Perform(Action::kFocus, 2300);
  CHECK(ordinary.Project(3000).cards.size() == 1);
  CHECK(ordinary.Project(3000).dividers.empty());
  CHECK(ordinary.ObserveLayout(linked, 3500, MotionReason::kUndo));
  CHECK(ordinary.layout().map_docks.empty());
  CHECK(ordinary.ObserveMembership(linked, 4000));
  CHECK(ordinary.layout().map_docks.empty());
  CHECK(ordinary.Replace(linked, 4500));
  CHECK(ordinary.layout().map_docks.empty());
  CHECK(Windows(ordinary.layout()) == windows);
}
void MapGapsCloseToTheCap() {
  const double cap = 500;
  // A and B 20 apart (under the cap, kept); C 7000 past B.
  std::vector<Card> cards = {{1, {0, 100, 1000, 800}, {11}},
                             {2, {1020, 100, 980, 800}, {12}},
                             {3, {9000, 1200, 1000, 800}, {13}}};
  auto out = CompactMapGaps(cards, cap, 500);  // anchored on A
  CHECK(out[0].bounds == cards[0].bounds);
  CHECK(out[1].bounds == cards[1].bounds);
  CHECK(Near(out[2].bounds.x, 2000 + cap));
  CHECK(out[2].bounds.y == cards[2].bounds.y);
  // A compacted Map recompacts to an identical layout.
  CHECK(CompactMapGaps(out, cap, 500) == out);
  // Anchored on C: C stays, A and B close in toward it together.
  out = CompactMapGaps(cards, cap, 9500);
  CHECK(out[2].bounds == cards[2].bounds);
  CHECK(Near(out[1].bounds.right(), 9000 - cap));
  CHECK(Near(out[1].bounds.x - out[0].bounds.right(), 20));
  CHECK(CompactMapGaps(out, cap, 9500) == out);
  // No anchor (-inf): the leftmost run stays.
  out = CompactMapGaps(cards, cap, -std::numeric_limits<double>::infinity());
  CHECK(out[0].bounds == cards[0].bounds);
  CHECK(Near(out[2].bounds.x, 2000 + cap));
  CHECK(CompactMapGaps(out, cap, -std::numeric_limits<double>::infinity()) == out);
  // A card in another row spanning the stretch bridges it: nothing moves.
  auto bridged = cards;
  bridged.push_back({4, {1500, 2000, 8000, 600}, {14}});
  out = CompactMapGaps(bridged, cap, 500);
  for (std::size_t i = 0; i < bridged.size(); ++i) CHECK(out[i].bounds == bridged[i].bounds);
  // Compacting never crowds cards that were clear.
  CHECK(!MapCardsCrowded(CompactMapGaps(cards, cap, 500), 20));
  // A stretch a hair over the cap is within tolerance and stays.
  std::vector<Card> hair = {{1, {0, 100, 1000, 800}, {11}},
                            {2, {1000 + cap + 1e-9, 100, 1000, 800}, {12}}};
  out = CompactMapGaps(hair, cap, 500);
  for (std::size_t i = 0; i < hair.size(); ++i) CHECK(out[i].bounds == hair[i].bounds);
  // Mid-anchor: stretches either side close toward the anchored run, each
  // by its own excess, so the shifts accumulate outward.
  std::vector<Card> four = {{1, {0, 100, 1000, 800}, {11}},
                            {2, {3000, 1200, 1000, 800}, {12}},
                            {3, {6000, 100, 1000, 800}, {13}},
                            {4, {9000, 1200, 1000, 800}, {14}}};
  out = CompactMapGaps(four, cap, 3500);
  CHECK(out[1].bounds == four[1].bounds);
  CHECK(Near(out[0].bounds.x, 3000 - cap - 1000));
  CHECK(Near(out[2].bounds.x, 3000 + 1000 + cap));
  CHECK(Near(out[3].bounds.x, 3000 + 2 * (1000 + cap)));
  for (std::size_t i = 0; i < four.size(); ++i) CHECK(out[i].bounds.y == four[i].bounds.y);
  CHECK(CompactMapGaps(out, cap, 3500) == out);
}

int main() {
  LinkingIsParkedByDefault();
  Geometry();
  MapCardsKeepAVisibleGapWithoutChangingWorldLayout();
  MapDragPushesWithoutOverlap();
  MapGapsCloseToTheCap();
  MapCanvasMargins();
  MapHUDFloatsAboveWindows();
  MapViewportTileControls();
  Collision();
  Tiles();
  MultitaskGuttersAndDividerBands();
  MultitaskGutterEdgeCases();
  MapPackingCannotBlockMultitaskDividers();
  DividerDetentsReleaseGridAndKeyboard();
  NestedVerticalDividerUsesItsOwnSplit();
  DoubleClickNeedsAnUnmovedFirstClickOnTheSameDivider();
  KeyStepsDuringASettleAddUp();
  SnapBoundariesDoNotDependOnFusedArithmetic();
  DetentsRespectSubtreeMinimums();
  DividerFocusEndsWithItsDivider();
  StackEdgesAndFootprints();
  MapMergeIntoAStack();
  MultitaskStackOntoHotspots();
  MultitaskCenterDragSwapsWholeStacks();
  MultitaskEdgeDragMovesWholeStack();
  MultitaskStackOntoIsOneConsistentTransaction();
  MapMergeNeedsThePointerOnTheCanvas();
  StackEdgesHoldThroughTopChangingTransitions();
  MapMergeLeavesAConsistentStack();
  OnlyFeasibleTargetsArePresented();
  StackFootprintsCoverTrimsDocksAndPushes();
  StackReserveFollowsTheCardNotItsPosition();
  TiledWindowAcceptanceRequiresExactLeafSet();
  ExplicitWindowTilingPreservesStacksAndStableIdentities();
  ExplicitWindowTilingUsesExistingSpatialPartition();
  ExplicitWindowTilingRejectsWithoutAllocatingOrChangingLayout();
  StackTilesChooseAUsableArrangement();
  StackTilingChangesOnlyItsOwnLeaf();
  StackTilingFillsTheShortGridRowInWindowOrder();
  StackTilingRetriesAGridWhenTheLineCannotSnap();
  StackTilingKeepsItsMultitaskPlanWhenMapCannotPack();
  StackTilingKeepsUncappedRowsShallow();
  StackTileOffersFollowThePaneAndTheCommandUndoesOnce();
  BlockedStackTileLeavesTheOpenSpreadAndHistoryIntact();
  ShortPaneTopSplitStartsBelowItsTitleBar();
  HairlineIntentAndMotionKeepThePageAndTabStable();
  HairlineHitsKeepTheBarThatWasActuallyDrawn();
  PullingAStackMemberKeepsTheTargetAcrossTheGutter();
  AcceptedMembershipRefreshesTheStackTileOffer();
  ExplicitWindowTilingEngineFailureHistoryAndInterruption();
  SpatialTiling();
  SpanningTiling();
  Edits();
  MapProjectionClampsAndPacksDividerColumns();
  MultitaskResizeCannotLeaveOversizedMapCards();
  MultitaskMapEdits();
  MultitaskReturnPreservesTheAuthoredRows();
  RepackingAfterSwapAndSplitKeepsMapCardsUsable();
  MapDocking();
  SpacingAndVerticalMargin();
  ContactAndLinkedFocus();
  PushAndRestingHold();
  FloatingMoveNudgesOnRelease();
  FloatingSettleKeepsStraightPaths();
  MapMergeMovesNoNeighbourAndSlidesOntoTheStack();
  NativePlacementDropsTheMapCard();
  ElasticNavigation();
  NestedGroups();
  Handoffs();
  TargetedSurfaceRecovery();
  PresentationTimingKeepsTheOriginalDeadline();
  PresentationRequestKeepsItsOriginalIdentity();
  ExpiredResumeAcceptsOnlyItsOnTimeLivePresentation();
  LivePagesKeepPresentingAcrossNavigation();
  MapResizeRendersOnlyTheResizedWindowLive();
  TappingTheResizeCornerKeepsTheSample();
  MapPanesCarryTheirWorldContentExtent();
  NonInteractiveResizeCapturesOnceAtTheNewSize();
  RepeatedResizesBeforeSettlingCaptureOnce();
  AuthoredMapResizeSurvivesFocusRoundTrip();
  ReturningPagesFillTheirAuthoredMapSlots();
  FreshLiveMapPageFillsAcrossTitleRows();
  FreshLiveMapPagesFillAcrossWidthsAndScales();
  FreshRetainedMapPagesKeepTheirUniformFit();
  ReturningMapPagesStayWithinTheirLongerSide();
  ModeTransitionsCaptureOnlyChangedMapSizes();
  FocusShapedCapturesRenderOnceInMap();
  LoadedOrLostSamplesRenderAgain();
  StaleMapSampleRendersOnceAtTheNewSize();
  MissingMapSamplesRenderOnceWithBoundedConcurrency();
  SampleRendersFollowTheScreen();
  UnavailableNoticeIsMapOnlyAndSettled();
  RetainedSamplesKeepTheirAspect();
  RetainedSamplesKeepThePageRaster();
  MapSamplesMatchTheirDisplaySize();
  MapSamplesDrawOneToOne();
  CompletedSampleWaitsForMapInputToSettleBeforeStartingTheNext();
  SampleRendersDoNotHoldMotion();
  LifecycleAndGeneratedSequences();
  CornerResizePreservesAnchorsAndCanvasInput();
  CompactControls();
  Inputs();
  PanAndRectangleSelection();
  MapPointerButtons();
  StackSpreadGeometry();
  ACascadeThatJustFitsStaysAtTheTopMargin();
  StackSpreadAndDetach();
  StackSpreadScrollsAndKeepsItsHighlightInView();
  ASpreadThatFitsHasNoTrackToSwallowPresses();
  ASpreadOpenedDuringMotionKeepsOneCleanAnchor();
  ASpreadFollowsAMembershipChange();
  SpaceOnAnOffscreenCardDoesNothing();
  StackSpreadInAMultitaskPane();
  StackControlTogglesItsSpread();
  LiveMapRendersVisibleWindowsAndOpensOnRelease();
  MapSamplingWaitsForFittedPageVisibility();
  MapPressesKeepTheirDoubleClick();
  Malformed();
  std::cout << checks << " checks, " << failures << " failures\n";
  return failures ? 1 : 0;
}
