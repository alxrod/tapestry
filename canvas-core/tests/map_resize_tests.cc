#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <random>

#include "canvas_core/canvas_engine.h"
#include "canvas_core/map_push.h"

using namespace holodesk::canvas;
namespace {
int checks = 0, failures = 0;
#define CHECK(...) do { ++checks; if (!(__VA_ARGS__)) { ++failures; \
  std::cerr << __LINE__ << " " << #__VA_ARGS__ << "\n"; } } while (false)

constexpr Bounds kViewport{0, 0, 1592, 952};

void Valid(const Layout& layout) {
  if (const auto error = ValidateLayout(layout, Policy{}); !error.empty())
    std::cerr << "Invalid resize layout: " << error << '\n';
  CHECK(ValidateLayout(layout, Policy{}).empty());
  for (std::size_t i = 0; i < layout.cards.size(); ++i)
    for (std::size_t j = i + 1; j < layout.cards.size(); ++j)
      CHECK(!Intersects(layout.cards[i].bounds, layout.cards[j].bounds, 20));
}

void CornerResizeSettlesInWorldUnits() {
  Policy policy;
  policy.reduced_motion = true;
  Layout before;
  before.cards = {{1, {0, 60, 1000, 900}, {101}},
                  {2, {3000, 60, 1000, 900}, {102}}};
  before.active = 1;
  const Bounds map{0, 35, 1000, 630};
  for (bool from_left : {false, true}) {
    const auto dragged = ResizeMapWindow(before, 1, {from_left ? -37.0 : 37.0, 11},
                                         from_left, map, policy);
    CHECK(dragged.has_value());
    if (!dragged) return;
    CHECK(FindCard(*dragged, 1)->bounds ==
          Bounds{from_left ? -37.0 : 0.0, 60, 1037, 911});
    const auto settled = SettleMapResize(before, *dragged, 1, from_left,
                                         map, policy);
    CHECK(settled.has_value());
    if (!settled) return;
    CHECK(FindCard(*settled, 1)->bounds ==
          Bounds{from_left ? -32.0 : 0.0, 60, 1032, 912});
    CHECK(*FindCard(*settled, 2) == before.cards[1]);
  }
  CHECK(!SettleMapResize(before, before, 1, false, map, policy));
  // A band-derived minimum can fall between grid lines and must win.
  policy.min_width = 172;
  const auto shrunk = ResizeMapWindow(before, 1, {-900, -800}, false, map, policy);
  CHECK(shrunk.has_value());
  if (!shrunk) return;
  const auto floor = SettleMapResize(before, *shrunk, 1, false, map, policy);
  CHECK(floor.has_value());
  if (!floor) return;
  CHECK(FindCard(*floor, 1)->bounds.width == policy.min_width / MapScale(map));
  CHECK(FindCard(*floor, 1)->bounds.height == policy.map_min_height);
  const auto tall = ResizeMapWindow(before, 1, {0, 5000}, false, map, policy);
  CHECK(tall.has_value());
  if (!tall) return;
  const auto bottom = SettleMapResize(before, *tall, 1, false, map, policy);
  CHECK(bottom.has_value());
  if (!bottom) return;
  const double max_height = kBandHeight *
      policy.map_max_canvas_height_fraction / (1 - 2 * kMapCanvasMargin);
  CHECK(std::abs(FindCard(*tall, 1)->bounds.height - max_height) < 1e-6);
  CHECK(FindCard(*bottom, 1)->bounds.height <= max_height + 1e-6);
  CHECK(FindCard(*bottom, 1)->bounds.height >=
        max_height - policy.resize_grid / 2 - 1e-6);
  CHECK(FindCard(*bottom, 1)->bounds.bottom() < kBandHeight);

  CanvasEngine engine(before, policy);
  engine.SetViewport({0, 0, 1000, 700}, 0);
  const auto shown = engine.Project(0).cards;
  const auto card = std::ranges::find(shown, 1, &PresentedCard::card);
  CHECK(card != shown.end());
  if (card == shown.end()) return;
  const auto grip = card->hits.resize;
  const Point press{grip.x + grip.width / 2, grip.y + grip.height / 2};
  const Point release{press.x + 10, press.y + 7};
  CHECK(engine.PointerDown(press, 1, 1, 1000));
  CHECK(engine.gesture().kind == GestureKind::kMapResize);
  engine.PointerMove(release, 1010);
  const auto held = FindCard(engine.layout(), 1)->bounds;
  CHECK(std::fmod(held.width, 24) != 0);
  engine.PointerUp(release, 1, 1020);
  const auto released = FindCard(engine.layout(), 1)->bounds;
  CHECK(released.x == 0 && released.y == 60);
  CHECK(std::fmod(released.width, 24) == 0 && std::fmod(released.height, 24) == 0);
  engine.Perform(Action::kUndo, 1100);
  CHECK(FindCard(engine.layout(), 1)->bounds == before.cards[0].bounds);
}

void ResizePushesTheNearbyRowInsteadOfCrossingIt(bool left) {
  Layout before;
  before.active = 1;
  before.cards = {{1, {343, 655, 1000, 720}, {1}},
                  {2, {1363, 380, 1000, 720}, {2}},
                  {3, {2480, 380, 1000, 720}, {3}},
                  {4, {1320, 1440, 1200, 820}, {4}},
                  {5, {5000, 380, 1000, 720}, {5}}};
  if (left)
    for (auto& card : before.cards) card.bounds.x = -card.bounds.right();
  Valid(before);
  const auto result = ResizeMapWindow(before, 1, {left ? -183.0 : 183.0, 137},
                                      left, kViewport, Policy{});
  CHECK(result.has_value());
  if (!result) return;
  Valid(*result);
  const auto active = FindCard(*result, 1)->bounds;
  CHECK(active == (left ? Bounds{-1526, 655, 1183, 857}
                       : Bounds{343, 655, 1183, 857}));
  CHECK(FindCard(*result, 2)->bounds ==
        (left ? Bounds{-2546, 380, 1000, 720}
              : Bounds{1546, 380, 1000, 720}));
  CHECK(FindCard(*result, 3)->bounds ==
        (left ? Bounds{-3566, 380, 1000, 720}
              : Bounds{2566, 380, 1000, 720}));
  CHECK(FindCard(*result, 4)->bounds.y == 1532);
  CHECK(FindCard(*result, 4)->bounds.x == FindCard(before, 4)->bounds.x);
  CHECK(*FindCard(*result, 5) == *FindCard(before, 5));
  CHECK(ResizeMapWindow(before, 1, {left ? -183.0 : 183.0, 137}, left,
                        kViewport, Policy{}) == result);
  auto reversed = before;
  std::reverse(reversed.cards.begin(), reversed.cards.end());
  const auto reverse_result = ResizeMapWindow(reversed, 1,
      {left ? -183.0 : 183.0, 137}, left, kViewport, Policy{});
  CHECK(reverse_result.has_value());
  if (reverse_result)
    for (const auto& card : result->cards)
      CHECK(*FindCard(*reverse_result, card.id) == card);
}

void ResizePushesAVerticalChain() {
  Layout before;
  before.active = 1;
  before.cards = {{1, {100, 100, 600, 600}, {1}},
                  {2, {100, 720, 600, 600}, {2}},
                  {3, {100, 1340, 600, 600}, {3}}};
  const auto result = ResizeMapWindow(before, 1, {0, 140}, false, kViewport,
                                      Policy{});
  CHECK(result.has_value());
  if (!result) return;
  Valid(*result);
  CHECK(FindCard(*result, 1)->bounds == Bounds{100, 100, 600, 740});
  CHECK(FindCard(*result, 2)->bounds == Bounds{100, 860, 600, 600});
  CHECK(FindCard(*result, 3)->bounds == Bounds{100, 1480, 600, 600});
}

void AVerticalLimitRoutesTheChainHorizontallyWithoutSquashing() {
  Layout before;
  before.active = 1;
  before.cards = {{1, {100, 1000, 600, 600}, {1}},
                  {2, {100, 1620, 600, 600}, {2}},
                  {3, {100, 2240, 600, 600}, {3}}};
  const auto result = ResizeMapWindow(before, 1, {0, 300}, false, kViewport,
                                      Policy{});
  CHECK(result.has_value());
  if (!result) return;
  Valid(*result);
  CHECK(FindCard(*result, 1)->bounds == Bounds{100, 1000, 600, 900});
  CHECK(FindCard(*result, 2)->bounds == Bounds{100, 1920, 600, 600});
  CHECK(FindCard(*result, 3)->bounds == Bounds{720, 2240, 600, 600});
}

void DirectResizeKeepsTheGutterAndCanPushAtTheTopBoundary() {
  const std::vector<Card> before = {{1, {100, 700, 600, 600}, {101}},
                                   {2, {100, 80, 600, 600}, {102}}};
  const Bounds desired{100, 500, 600, 800};
  const auto result = ResizeMapPeers(before, 1, desired);
  CHECK(result[0].bounds == desired);
  CHECK(result[1].bounds == Bounds{720, 80, 600, 600});
  CHECK(result[0].windows == before[0].windows);
  CHECK(result[1].windows == before[1].windows);
  CHECK(!Intersects(result[0].bounds, result[1].bounds, 20));

  const std::vector<Card> row = {{1, {0, 0, 600, 640}, {101}},
                                {2, {620, 0, 600, 640}, {102}}};
  const auto moved = PushMap(row, 1, {20, 0, 1000, 1000});
  CHECK(moved[0].bounds == Bounds{20, 0, 600, 640});
  CHECK(moved[1] == row[1]);  // Dragging still permits contact without linking.
  const auto resized = ResizeMapPeers(row, 1, {20, 0, 1000, 1000});
  CHECK(resized[0].bounds == Bounds{20, 0, 1000, 1000});
  CHECK(resized[1].bounds == Bounds{1040, 0, 600, 640});
}

void MapResizeCeilingsApplyToDragSnapAndKeyboard() {
  Policy policy;
  policy.reduced_motion = true;
  const double ceiling = kBandHeight *
      policy.map_max_canvas_height_fraction / (1 - 2 * kMapCanvasMargin);
  const Bounds host{0, 0, 1592, 952};
  const Bounds viewport = AllocateCanvasViewport(host, Mode::kMap).bounds;
  Layout before;
  before.active = 1;
  before.cards = {{1, {100, 100, 900, 700}, {101}},
                  {2, {5000, 100, 900, 700}, {102}}};
  for (bool from_left : {false, true}) {
    auto resized = ResizeMapWindow(before, 1,
        {from_left ? -10000.0 : 10000.0, 10000}, from_left, viewport, policy);
    CHECK(resized.has_value());
    if (!resized) continue;
    const auto card = FindCard(*resized, 1)->bounds;
    CHECK(std::abs(card.height - ceiling) < 1e-6);
    CHECK(std::abs(card.width - ceiling * kMapResizeMaxAspect) < 1e-6);
    CHECK(card.height * MapScale(viewport) <= host.height * .35 + 1e-6);
    CHECK(from_left ? card.right() == before.cards[0].bounds.right()
                    : card.x == before.cards[0].bounds.x);
    CHECK(*FindCard(*resized, 2) == before.cards[1]);
    auto settled = SettleMapResize(before, *resized, 1, from_left,
                                   viewport, policy);
    CHECK(settled.has_value());
    if (settled) {
      const auto after = FindCard(*settled, 1)->bounds;
      CHECK(after.height <= ceiling + 1e-6);
      CHECK(after.width <= after.height * kMapResizeMaxAspect + 1e-6);
      CHECK(from_left ? after.right() == before.cards[0].bounds.right()
                      : after.x == before.cards[0].bounds.x);
    }
  }
  // Width follows the actual height when a corner is dragged sideways only.
  const auto wide = ResizeMapWindow(before, 1, {10000, 0}, false,
                                    viewport, policy);
  CHECK(wide.has_value());
  if (wide)
    CHECK(FindCard(*wide, 1)->bounds.width ==
          700 * kMapResizeMaxAspect);
  CanvasEngine keyboard(before, policy);
  keyboard.SetViewport(host, 0);
  CHECK(keyboard.ResizeWindowByKeyboard(101, {10000, 10000}, 100));
  const auto card = FindCard(keyboard.layout(), 1)->bounds;
  CHECK(card.height <= ceiling + 1e-6);
  CHECK(card.width <= card.height * kMapResizeMaxAspect + 1e-6);
}

void LinkedMapResizeLimitsMembersRatherThanTheWholeGroup() {
  Policy policy;
  const double ceiling = kBandHeight *
      policy.map_max_canvas_height_fraction / (1 - 2 * kMapCanvasMargin);
  const Bounds viewport = AllocateCanvasViewport(kViewport, Mode::kMap).bounds;
  for (Axis axis : {Axis::kAcross, Axis::kDown}) {
    Layout before;
    before.active = 1;
    before.cards = axis == Axis::kAcross
        ? std::vector<Card>{{1, {100, 100, 700, 700}, {101}},
                            {2, {800, 100, 700, 700}, {102}}}
        : std::vector<Card>{{1, {100, 100, 1000, 700}, {101}},
                            {2, {100, 800, 1000, 700}, {102}}};
    before.map_docks = {{200, 1, 2, axis, 1}};
    CHECK(ValidateLayout(before, policy).empty());
    for (bool from_left : {false, true}) {
      const double right = MapDockBounds(before, before.map_docks[0]).right();
      const auto resized = ResizeMapWindow(before, 1,
          {from_left ? -10000.0 : 10000.0, 10000}, from_left, viewport, policy);
      CHECK(resized.has_value());
      if (!resized) continue;
      CHECK(ValidateLayout(*resized, policy).empty());
      if (from_left)
        CHECK(std::abs(MapDockBounds(*resized,
                      resized->map_docks[0]).right() - right) < 1e-5);
      for (const auto& card : resized->cards) {
        CHECK(card.bounds.height <= ceiling + 1e-5);
        CHECK(card.bounds.width <=
              card.bounds.height * kMapResizeMaxAspect + 1e-5);
      }
      if (axis == Axis::kDown)
        CHECK(MapDockBounds(*resized, resized->map_docks[0]).height > ceiling);
    }
  }
}

void ResizingKeepsSizesIdentitiesAndTheAuthoredAnchor() {
  std::mt19937 random(7391);
  for (int pass = 0; pass < 60; ++pass) {
    Layout before;
    before.active = 1;
    for (Id id = 1; id <= 12; ++id)
      before.cards.push_back({id,
          {static_cast<double>((id - 1) % 4) * 640,
           static_cast<double>((id - 1) / 4) * 680,
           600, 640}, {id + 100}});
    const double dx = random() % 1200, dy = random() % 1400;
    const auto result = ResizeMapWindow(before, 1, {dx, dy}, false, kViewport,
                                        Policy{});
    CHECK(result.has_value());
    if (!result) continue;
    Valid(*result);
    const auto resized = FindCard(*result, 1)->bounds;
    const double max_height = kBandHeight *
        Policy{}.map_max_canvas_height_fraction / (1 - 2 * kMapCanvasMargin);
    CHECK(resized.x == 0 && resized.y == 0);
    CHECK(std::abs(resized.height - std::min(640 + dy, max_height)) < 1e-6);
    CHECK(std::abs(resized.width - std::min(600 + dx,
        resized.height * kMapResizeMaxAspect)) < 1e-6);
    CHECK(result->cards.size() == before.cards.size());
    for (Id id = 2; id <= 12; ++id) {
      const auto* card = FindCard(*result, id);
      CHECK(card && card->bounds.width == 600 && card->bounds.height == 640);
      CHECK(card && card->windows == FindCard(before, id)->windows);
    }
    CHECK(ResizeMapWindow(before, 1, {dx, dy}, false, kViewport, Policy{}) == result);
  }
  Layout empty;
  CHECK(!ResizeMapWindow(empty, 1, {}, false, kViewport, Policy{}));
  Layout one;
  one.active = 1;
  one.cards = {{1, {100, 100, 600, 640}, {101}}};
  CHECK(!ResizeMapWindow(one, 1,
      {std::numeric_limits<double>::quiet_NaN(), 1}, false, kViewport, Policy{}));
}
Layout StaggeredColumns() {
  Layout layout;
  layout.mode = Mode::kMultitask;
  layout.active = 1;
  layout.next_id = 30;
  layout.cards = {{1, {100, 80, 1000, 850}, {101}},
                  {2, {1120, 850, 800, 900}, {102}},
                  {3, {1940, 280, 900, 900}, {103}},
                  {4, {2860, 740, 1200, 940}, {104}},
                  {5, {8000, 150, 700, 800}, {105}}};
  layout.tree = Tile{10, 0, Axis::kAcross, .5,
      {{11, 0, Axis::kAcross, .5,
        {{12, 1, Axis::kAcross, .5, {}}, {13, 2, Axis::kAcross, .5, {}}}},
       {14, 0, Axis::kAcross, .5,
        {{15, 3, Axis::kAcross, .5, {}}, {16, 4, Axis::kAcross, .5, {}}}}}};
  return layout;
}

void DividerResizingPreservesStaggeredMapOffsets() {
  Policy policy;
  policy.reduced_motion = true;
  const auto reference = StaggeredColumns();
  CanvasEngine engine(reference, policy);
  engine.SetViewport(kViewport, 0);
  CHECK(engine.MoveDividerByKeyboard(10, 48, 1000));
  CHECK(engine.layout().cards != reference.cards);
  for (const auto& card : engine.layout().cards) {
    const auto original = FindCard(reference, card.id)->bounds;
    CHECK(card.bounds.y == original.y);
    CHECK(card.bounds.height == original.height);
  }
  CHECK(*FindCard(engine.layout(), 5) == *FindCard(reference, 5));
  Valid(engine.layout());
  const auto accepted = engine.layout().cards;
  engine.Perform(Action::kMap, 1500);
  CHECK(engine.layout().cards == accepted);
  engine.Perform(Action::kReturn, 2000);
  CHECK(engine.MoveDividerByKeyboard(10, -48, 2500));
  CHECK(engine.layout().cards == reference.cards);
}

void StructuralDropsKeepUnchangedBranchesAnchored() {
  const Policy policy;
  for (const auto zone : {DropZone::kBottom, DropZone::kTop,
                          DropZone::kLeft, DropZone::kRight}) {
    auto before = StaggeredColumns();
    FindCard(before, 4)->windows = {104, 204};
    auto edited = before;
    CHECK(SplitStack(edited, 4, 3, zone, kViewport, policy));
    const auto projected = MapFromTiles(edited, before.cards, kViewport,
                                        policy, {}, &*before.tree);
    CHECK(projected.has_value());
    if (!projected) continue;
    edited.cards = *projected;
    if (zone == DropZone::kRight)
      CHECK(edited.cards == before.cards);
    for (Id unaffected : {1, 2, 5}) {
      const auto accepted = FindCard(edited, unaffected)->bounds;
      const auto original = FindCard(before, unaffected)->bounds;
      CHECK(accepted.y == original.y && accepted.width == original.width &&
            accepted.height == original.height);
      if (zone != DropZone::kLeft)
        CHECK(*FindCard(edited, unaffected) == *FindCard(before, unaffected));
    }
    for (Id affected : {3, 4}) {
      const auto original = FindCard(before, affected)->bounds;
      const auto accepted = FindCard(edited, affected)->bounds;
      CHECK(accepted.width == original.width);
      CHECK(accepted.height == original.height);
      CHECK(FindCard(edited, affected)->windows == FindCard(before, affected)->windows);
    }
    Valid(edited);
    CHECK(MapFromTiles(edited, edited.cards, kViewport, policy, {},
                       &*edited.tree) == projected);
    auto reordered = before;
    std::reverse(reordered.cards.begin(), reordered.cards.end());
    auto reordered_edit = reordered;
    CHECK(SplitStack(reordered_edit, 4, 3, zone, kViewport, policy));
    const auto reordered_projection = MapFromTiles(reordered_edit,
        reordered.cards, kViewport, policy, {}, &*reordered.tree);
    CHECK(reordered_projection.has_value());
    if (reordered_projection) {
      reordered_edit.cards = *reordered_projection;
      for (const auto& card : edited.cards)
        CHECK(*FindCard(reordered_edit, card.id) == card);
    }
    const auto leading = FindCard(edited,
        zone == DropZone::kTop || zone == DropZone::kLeft ? 4 : 3)->bounds;
    const auto trailing = FindCard(edited,
        zone == DropZone::kTop || zone == DropZone::kLeft ? 3 : 4)->bounds;
    if (zone == DropZone::kTop || zone == DropZone::kBottom)
      CHECK(leading.bottom() + policy.map_gap <= trailing.y + 1e-6);
    else
      CHECK(leading.right() + policy.map_gap <= trailing.x + 1e-6);
  }
}

void StructuralRepairUsesRealFootprintsAndMovesLinkedPeersTogether() {
  for (const bool linked : {false, true}) {
    Policy policy;
    policy.linking_enabled = linked;
    auto before = StaggeredColumns();
    before.next_id = 100;
    FindCard(before, 4)->bounds = {2860, 740, 1500, 1000};
    FindCard(before, 4)->windows = {104, 204};
    if (linked) {
      before.cards.push_back({6, {3200, 100, 500, 600}, {106}});
      before.cards.push_back({7, {3700, 100, 500, 600}, {107}});
      before.map_docks = {{50, 6, 7, Axis::kAcross, 7}};
    } else {
      before.cards.push_back({6, {3500, 100, 400, 600}, {106}});
    }
    CHECK(ValidateLayout(before, policy).empty());
    auto edited = before;
    CHECK(SplitStack(edited, 4, 3, DropZone::kBottom, kViewport, policy));
    const auto projected = MapFromTiles(edited, before.cards, kViewport,
                                        policy, {}, &*before.tree);
    CHECK(projected.has_value());
    if (!projected) continue;
    edited.cards = *projected;
    CHECK(ValidateLayout(edited, policy).empty());
    for (Id passive : {1, 2, 5})
      CHECK(*FindCard(edited, passive) == *FindCard(before, passive));
    if (!linked) {
      CHECK(*FindCard(edited, 6) == *FindCard(before, 6));
    } else {
      const auto leading = FindCard(edited, 6)->bounds;
      const auto trailing = FindCard(edited, 7)->bounds;
      CHECK(leading.right() == trailing.x && leading.y == trailing.y);
      CHECK(leading.y == 100 && leading.width == 500 && leading.height == 600);
      CHECK(trailing.width == 500 && trailing.height == 600);
      CHECK(leading.x - 3200 == trailing.x - 3700);
      CHECK(leading.x != 3200);
    }
    for (const auto& first : edited.cards)
      for (const auto& second : edited.cards)
        if (first.id < second.id &&
            !(linked && first.id == 6 && second.id == 7))
          CHECK(!Intersects(MapCardFootprint(edited, first),
                            MapCardFootprint(edited, second), policy.map_gap));
  }
  Policy policy;
  policy.linking_enabled = true;
  auto before = StaggeredColumns();
  before.next_id = 100;
  FindCard(before, 2)->bounds = {1100, 80, 800, 850};
  before.map_docks = {{50, 1, 2, Axis::kAcross, 2}};
  CHECK(ValidateLayout(before, policy).empty());
  auto edited = before;
  CHECK(SplitStack(edited, 4, 3, DropZone::kBottom, kViewport, policy));
  const auto projected = MapFromTiles(edited, before.cards, kViewport,
                                      policy, {}, &*before.tree);
  CHECK(projected.has_value());
  if (!projected) return;
  edited.cards = *projected;
  CHECK(ValidateLayout(edited, policy).empty());
  CHECK(edited.map_docks == before.map_docks);
  for (Id passive : {1, 2, 5})
    CHECK(*FindCard(edited, passive) == *FindCard(before, passive));
  CHECK(FindCard(edited, 3)->bounds.bottom() + policy.map_gap <=
        FindCard(edited, 4)->bounds.y + 1e-6);
}

void StackMembershipChangesKeepTheExistingMapGeometry() {
  const Policy policy;
  for (const bool singleton_source : {false, true}) {
    auto before = StaggeredColumns();
    if (!singleton_source) FindCard(before, 4)->windows.push_back(204);
    auto edited = before;
    CHECK(StackTop(edited, 4, 3, kViewport, policy));
    edited.cards = MapAfterMultitaskEdit(edited, before.cards, kViewport,
                                        policy, {}, &*before.tree);
    Valid(edited);
    for (const auto& card : edited.cards)
      CHECK(card.bounds == FindCard(before, card.id)->bounds);
    CHECK(FindCard(edited, 3)->windows.back() ==
          FindCard(before, 4)->windows.back());
    if (singleton_source) CHECK(!FindCard(edited, 4));
    else CHECK(FindCard(edited, 4)->windows == std::vector<Id>{104});
  }
}

void AxisProjectionUsesActualFootprintsAndStableReferences() {
  Policy policy;
  policy.reduced_motion = true;
  for (bool mirrored : {false, true}) {
    auto reference = StaggeredColumns();
    reference.cards[1].windows.push_back(202);
    reference.cards.push_back({6, {1400, 2100, 700, 700}, {106}});
    if (mirrored)
      for (auto& card : reference.cards) card.bounds.x = -card.bounds.right();
    const auto input = reference;
    for (int sample = 0; sample <= 100; ++sample) {
      auto edited = reference;
      edited.tree->ratio = .3 + sample * .004;
      const auto result = MapFromDividerResize(edited, reference, Axis::kAcross,
                                               kViewport, policy);
      CHECK(result.has_value());
      if (!result) continue;
      edited.cards = *result;
      Valid(edited);
      for (const auto& card : edited.cards) {
        const auto original = FindCard(reference, card.id)->bounds;
        CHECK(card.bounds.y == original.y && card.bounds.height == original.height);
        CHECK(card.bounds.width <= card.bounds.height * 1.5 + 1e-6);
        for (const auto& other : edited.cards)
          if (card.id != other.id)
            CHECK(!Intersects(MapCardFootprint(edited, card),
                               MapCardFootprint(edited, other), policy.map_gap));
      }
      CHECK(*FindCard(edited, 5) == *FindCard(reference, 5));
      CHECK(*FindCard(edited, 6) == *FindCard(reference, 6));
      auto reordered_reference = reference;
      auto reordered_edit = edited;
      std::reverse(reordered_reference.cards.begin(), reordered_reference.cards.end());
      std::reverse(reordered_edit.cards.begin(), reordered_edit.cards.end());
      const auto reordered = MapFromDividerResize(reordered_edit,
          reordered_reference, Axis::kAcross, kViewport, policy);
      CHECK(reordered.has_value());
      if (reordered)
        for (const auto& card : *reordered)
          CHECK(card == *FindCard(edited, card.id));
      edited.tree = reference.tree;
      CHECK(MapFromDividerResize(edited, reference, Axis::kAcross, kViewport,
                                 policy) == reference.cards);
    }
    CHECK(reference == input);
  }
  auto sparse = StaggeredColumns();
  for (auto& card : sparse.cards) card.bounds.x *= 3;
  auto edited = sparse;
  edited.tree->ratio = .55;
  const auto result = MapFromDividerResize(edited, sparse, Axis::kAcross,
                                           kViewport, policy);
  CHECK(result.has_value());
  if (result)
    for (const auto& card : *result)
      CHECK(card.bounds.x == FindCard(sparse, card.id)->bounds.x);
}

void RowProjectionSaturatesWithinTheBand() {
  Policy policy;
  policy.reduced_motion = true;
  auto reference = StaggeredColumns();
  reference.cards.pop_back();
  for (std::size_t index = 0; index < reference.cards.size(); ++index)
    reference.cards[index].bounds = {100 + index * 50.0, index * 650.0, 700, 600};
  reference.tree->axis = Axis::kDown;
  for (auto& child : reference.tree->children) child.axis = Axis::kDown;
  auto edited = reference;
  edited.tree->ratio = .8;
  const auto projected = MapFromDividerResize(edited, reference, Axis::kDown,
                                               kViewport, policy);
  CHECK(projected.has_value());
  if (!projected) return;
  CHECK(*projected != reference.cards);
  edited.cards = *projected;
  Valid(edited);
  for (const auto& card : *projected) {
    const auto original = FindCard(reference, card.id)->bounds;
    CHECK(card.bounds.x == original.x && card.bounds.width == original.width);
    CHECK(card.bounds.height <= MapMaxCardHeight(policy) + 1e-6);
    CHECK(card.bounds.height >= card.bounds.width / 1.5 - 1e-6);
  }
  CanvasEngine engine(reference, policy);
  engine.SetViewport(kViewport, 0);
  CHECK(engine.MoveDividerByKeyboard(10, 200, 1000));
  CHECK(engine.layout().tree != reference.tree && engine.notice().empty());
  Valid(engine.layout());
  CHECK(engine.MoveDividerByKeyboard(10, -200, 1500));
  CHECK(engine.layout().cards == reference.cards);
}

void DividerInputStreamsCancelAndHistoryKeepAcceptedGeometry() {
  Policy policy;
  policy.reduced_motion = true;
  const auto original = StaggeredColumns();
  std::optional<Layout> sparse;
  for (int steps : {1, 20}) {
    CanvasEngine engine(original, policy);
    engine.SetViewport(kViewport, 0);
    const auto dividers = engine.Project(1000).dividers;
    const auto divider = std::find_if(dividers.begin(), dividers.end(),
        [](const Divider& item) { return item.node == 10; });
    CHECK(divider != dividers.end());
    if (divider == dividers.end()) return;
    const Point grip{divider->gutter.x + divider->gutter.width / 2,
                      divider->gutter.y + divider->gutter.height / 2};
    CHECK(engine.PointerDown(grip, 1, 1, 1000));
    for (int step = 1; step <= steps; ++step)
      engine.PointerMove({grip.x + 70 * step / steps, grip.y}, 1000 + step);
    engine.PointerUp({grip.x + 70, grip.y}, 1, 1100);
    if (sparse) CHECK(engine.layout() == *sparse);
    else sparse = engine.layout();
    const auto accepted = engine.layout();
    engine.Perform(Action::kUndo, 1500);
    CHECK(engine.layout().cards == original.cards && engine.layout().tree == original.tree);
    engine.Perform(Action::kRedo, 2000);
    CHECK(engine.layout().cards == accepted.cards && engine.layout().tree == accepted.tree);
    CHECK(engine.MoveDividerByKeyboard(10, -24, 2500));
    const auto expected = MapFromDividerResize(engine.layout(), accepted,
        Axis::kAcross, kViewport, policy,
        AllocateCanvasViewport(kViewport, Mode::kMap).bounds);
    CHECK(expected == engine.layout().cards);
    const auto before_resize = engine.layout();
    engine.SetViewport({0, 0, 1600, 1000}, 3000);
    CHECK(engine.layout().cards == before_resize.cards);
    const auto rebased = engine.layout();
    CHECK(engine.MoveDividerByKeyboard(10, 24, 3500));
    CHECK(MapFromDividerResize(engine.layout(), rebased, Axis::kAcross,
        engine.viewport(), policy,
        AllocateCanvasViewport({0, 0, 1600, 1000}, Mode::kMap).bounds) == engine.layout().cards);
    const auto now = engine.Project(4000).dividers.front();
    const Point press{now.gutter.x + now.gutter.width / 2,
                       now.gutter.y + now.gutter.height / 2};
    const auto committed = engine.layout();
    CHECK(engine.PointerDown(press, 1, 1, 4000));
    engine.PointerMove({press.x + 80, press.y}, 4010);
    engine.Cancel(4020);
    CHECK(engine.layout() == committed);
    CanvasEngine restored(committed, policy);
    restored.SetViewport({0, 0, 1600, 1000}, 0);
    CHECK(restored.MoveDividerByKeyboard(10, 24, 1000));
    CHECK(MapFromDividerResize(restored.layout(), committed, Axis::kAcross,
        restored.viewport(), policy,
        AllocateCanvasViewport({0, 0, 1600, 1000}, Mode::kMap).bounds) == restored.layout().cards);
  }
}

void LinkedGroupsResizeOnOneAxisAndKeepTheirOffsets() {
  Policy policy;
  policy.reduced_motion = true;
  policy.linking_enabled = true;
  for (Axis axis : {Axis::kAcross, Axis::kDown}) {
    Layout reference;
    reference.mode = Mode::kMultitask;
    reference.active = 1;
    reference.next_id = 300;
    reference.cards = {{1, {100, 80, 700, 850}, {101}},
                       {2, {800, 80, 700, 850}, {102, 202}},
                       {3, {1520, 600, 900, 800}, {103}}};
    reference.map_docks = {{11, 1, 2, axis, 2}};
    reference.tree = Tile{10, 0, axis, .6,
        {{11, 0, axis, .5,
          {{12, 1, axis, .5, {}}, {13, 2, axis, .5, {}}}},
         {14, 3, axis, .5, {}}}};
    if (axis == Axis::kDown)
      for (auto& card : reference.cards) {
        std::swap(card.bounds.x, card.bounds.y);
        std::swap(card.bounds.width, card.bounds.height);
      }
    CHECK(ValidateLayout(reference, policy, true).empty());
    for (Id divider : {Id{10}, Id{11}}) {
      auto edited = reference;
      FindTile(*edited.tree, divider)->ratio += .08;
      const auto projected = MapFromDividerResize(edited, reference, axis,
                                                   kViewport, policy);
      CHECK(projected.has_value());
      if (!projected) continue;
      edited.cards = *projected;
      CHECK(ValidateLayout(edited, policy, true).empty());
      for (const auto& card : edited.cards) {
        const auto bounds = FindCard(reference, card.id)->bounds;
        if (axis == Axis::kAcross)
          CHECK(card.bounds.y == bounds.y && card.bounds.height == bounds.height);
        else CHECK(card.bounds.x == bounds.x && card.bounds.width == bounds.width);
        CHECK(card.windows == FindCard(reference, card.id)->windows);
      }
      CHECK(!Intersects(MapDockBounds(edited, edited.map_docks[0]),
                         FindCard(edited, 3)->bounds, 20));
    }
  }
}

void ChangingResizeAxisCopiesTheAcceptedReference() {
  Policy policy;
  policy.reduced_motion = true;
  auto layout = StaggeredColumns();
  layout.tree->children[0].axis = Axis::kDown;
  CanvasEngine engine(layout, policy);
  engine.SetViewport(kViewport, 0);
  CHECK(engine.MoveDividerByKeyboard(10, 24, 1000));
  const auto across = engine.layout();
  CHECK(engine.MoveDividerByKeyboard(11, 24, 1500));
  CHECK(MapFromDividerResize(engine.layout(), across, Axis::kDown,
      engine.viewport(), policy,
      AllocateCanvasViewport(kViewport, Mode::kMap).bounds) == engine.layout().cards);
  const auto down = engine.layout();
  CHECK(engine.MoveDividerByKeyboard(10, -24, 2000));
  CHECK(MapFromDividerResize(engine.layout(), down, Axis::kAcross,
      engine.viewport(), policy,
      AllocateCanvasViewport(kViewport, Mode::kMap).bounds) == engine.layout().cards);
}

void AShortHostSaturatesMapResponseWithoutRepacking() {
  Policy policy;
  policy.reduced_motion = true;
  policy.control_size = 48;
  auto reference = StaggeredColumns();
  for (auto& card : reference.cards) {
    card.bounds.width = 500;
    card.bounds.height = 600;
  }
  CanvasEngine engine(reference, policy);
  engine.SetViewport({0, 0, 1000, 500}, 0);
  const auto accepted = engine.layout();
  CHECK(engine.MoveDividerByKeyboard(10, 24, 1000));
  CHECK(engine.layout().tree != accepted.tree && engine.notice().empty());
  for (const auto& card : engine.layout().cards) {
    const auto old = FindCard(accepted, card.id)->bounds;
    CHECK(card.bounds.y == old.y && card.bounds.height == old.height);
  }
  CHECK(engine.layout().cards == accepted.cards);
}
}  // namespace

int main() {
  StructuralDropsKeepUnchangedBranchesAnchored();
  StructuralRepairUsesRealFootprintsAndMovesLinkedPeersTogether();
  StackMembershipChangesKeepTheExistingMapGeometry();
  DividerResizingPreservesStaggeredMapOffsets();
  AxisProjectionUsesActualFootprintsAndStableReferences();
  RowProjectionSaturatesWithinTheBand();
  DividerInputStreamsCancelAndHistoryKeepAcceptedGeometry();
  LinkedGroupsResizeOnOneAxisAndKeepTheirOffsets();
  ChangingResizeAxisCopiesTheAcceptedReference();
  AShortHostSaturatesMapResponseWithoutRepacking();
  CornerResizeSettlesInWorldUnits();
  ResizePushesTheNearbyRowInsteadOfCrossingIt(false);
  ResizePushesTheNearbyRowInsteadOfCrossingIt(true);
  ResizePushesAVerticalChain();
  AVerticalLimitRoutesTheChainHorizontallyWithoutSquashing();
  DirectResizeKeepsTheGutterAndCanPushAtTheTopBoundary();
  ResizingKeepsSizesIdentitiesAndTheAuthoredAnchor();
  MapResizeCeilingsApplyToDragSnapAndKeyboard();
  LinkedMapResizeLimitsMembersRatherThanTheWholeGroup();
  std::cout << checks << " map resize checks, " << failures << " failures\n";
  return failures ? 1 : 0;
}
