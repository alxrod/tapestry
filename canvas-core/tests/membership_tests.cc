// Copyright 2026 HoloDesk. All rights reserved.
#include <iostream>
#include <limits>

#include "canvas_core/canvas_engine.h"
#include "canvas_core/workspace_layout.h"
#include "scene_fixture.h"

using namespace holodesk::canvas;
namespace {
int checks = 0, failures = 0;
#define CHECK(...) do { ++checks; if (!(__VA_ARGS__)) { ++failures; \
  std::cerr << __LINE__ << " " << #__VA_ARGS__ << '\n'; } } while (false)
constexpr Bounds kViewport{0, 0, 1600, 1000};
Point Center(Bounds bounds) {
  return {bounds.x + bounds.width / 2, bounds.y + bounds.height / 2};
}
Layout Initial() {
  auto layout = ExampleScene("two-row-desk");
  layout.cards.resize(3);
  return layout;
}
Point Title(const CanvasEngine& engine, Id card, double now) {
  for (const auto& pane : engine.Project(now).cards)
    if (pane.card == card) return {pane.hits.title.x + 10, pane.hits.title.y + 10};
  CHECK(false);
  return {};
}
void Ready(CanvasEngine& engine) {
  const auto pending = engine.surface_policy().surfaces();
  for (const auto& [id, surface] : pending)
    CHECK(engine.surface_policy().Ready(id, surface.generation,
                                        surface.document, true));
}
Layout WithPage(Layout layout, Id card = 200, Id window = 3000) {
  layout.cards.push_back({card, {3000, 60, 640, 830}, {window}});
  layout.next_id = std::max(layout.next_id, card + 1);
  return layout;
}
void LateRepliesDoNotRewindOrRestartTheDrag() {
  const auto initial = Initial();
  CanvasEngine engine(initial, {}, HistoryOwner::kWorkspace);
  engine.SetViewport(kViewport, 0);
  Ready(engine);
  const auto pixels = engine.surface_policy().surfaces();
  const auto start = Title(engine, 1, 10);
  engine.PointerDown(start, 1, 1, 10);
  const Point moved{start.x + 40, start.y + 12};
  engine.PointerMove(moved, 30);
  CHECK(engine.gesture().kind == GestureKind::kMapMove);
  const auto draft = engine.layout();
  const auto gesture = engine.gesture();
  const auto generation = engine.motion_plan().generation;
  CHECK(gesture.floating);
  CHECK(engine.ObserveMembership(initial, 50));
  CHECK(engine.layout() == draft);
  CHECK(engine.gesture().before == gesture.before);
  CHECK(engine.gesture().floating == gesture.floating);
  CHECK(engine.gesture().current.x == moved.x);
  CHECK(engine.motion_plan().generation == generation);
  CHECK(engine.surface_policy().surfaces() == pixels);
  engine.PointerUp(moved, 1, 60);
  CHECK(FindCard(engine.layout(), 1)->bounds == *gesture.floating);
  CHECK(engine.TakeEffects().empty());
}
void AdmissionPreservesThePointerAndCancellationRetainsTheNewOwner() {
  const auto initial = Initial();
  Policy policy;
  policy.wait_for_surfaces = true;
  CanvasEngine engine(initial, policy, HistoryOwner::kWorkspace);
  engine.SetViewport(kViewport, 0);
  Ready(engine);
  const auto pixels = engine.surface_policy().surfaces();
  const auto start = Title(engine, 1, 10);
  engine.PointerDown(start, 1, 1, 10);
  const Point moved{start.x + 40, start.y + 12};
  engine.PointerMove(moved, 30);
  const auto authored = FindCard(engine.layout(), 1)->bounds;
  auto accepted = WithPage(initial);
  // The incoming page overlaps the dragged position. Nudge it, not the anchor.
  accepted.cards.back().bounds = authored;
  accepted.cards = RepairMapGroups(accepted, 200, policy.map_gap);
  CHECK(engine.ObserveMembership(accepted, 50));
  CHECK(engine.gesture().kind == GestureKind::kMapMove);
  CHECK(FindCard(engine.layout(), 1)->bounds == authored);
  CHECK(engine.Present(50).edit_ready && !engine.Present(50).waiting);
  CHECK(ValidateLayout(engine.layout(), policy).empty());
  CHECK(WindowCard(engine.layout(), 3000));
  const Id admitted = WindowCard(engine.layout(), 3000)->id;
  for (const auto& [id, surface] : pixels)
    CHECK(engine.surface_policy().surfaces().at(id) == surface);
  engine.PointerMove({moved.x + 10, moved.y}, 80);
  CHECK(FindCard(engine.layout(), 1)->bounds == authored);
  CHECK(engine.gesture().floating && engine.gesture().floating->x > authored.x);
  engine.Cancel(90);
  CHECK(FindCard(engine.layout(), 1)->bounds == FindCard(initial, 1)->bounds);
  CHECK(WindowCard(engine.layout(), 3000)->id == admitted);
  CHECK(ValidateLayout(engine.layout(), policy).empty());
  CHECK(engine.TakeEffects().empty());
}
void ResizeKeepsItsOriginAndPrunesClosedSiblings() {
  const auto initial = Initial();
  CanvasEngine engine(initial, {}, HistoryOwner::kWorkspace);
  engine.SetViewport(kViewport, 0);
  const auto start = Center(engine.Project(10).cards.front().hits.resize);
  engine.PointerDown(start, 1, 1, 10);
  Point moved{start.x + 30, start.y + 25};
  engine.PointerMove(moved, 30);
  const auto resized = FindCard(engine.layout(), 1)->bounds;
  auto accepted = WithPage(initial);
  PruneLayoutWindow(accepted, 1002);
  CHECK(engine.ObserveMembership(accepted, 50));
  CHECK(engine.gesture().kind == GestureKind::kMapResize);
  CHECK(FindCard(engine.layout(), 1)->bounds == resized);
  CHECK(!WindowCard(engine.layout(), 1002));
  CHECK(!WindowCard(engine.gesture().before, 1002));
  CHECK(!WindowCard(engine.gesture().committed_before, 1002));
  engine.PointerMove({moved.x + 10, moved.y}, 80);
  CHECK(FindCard(engine.layout(), 1)->bounds.width > resized.width);
  engine.PointerUp({moved.x + 10, moved.y}, 1, 90);
  CHECK(WindowCard(engine.layout(), 3000));
  CHECK(!WindowCard(engine.layout(), 1002));
  CHECK(ValidateLayout(engine.layout(), {}).empty());
}
void ClosedDragOwnerDoesNotTurnIntoADragOfTheRevealedPage() {
  auto initial = Initial();
  initial.cards.front().windows = {2000, 1000};
  CanvasEngine engine(initial, {}, HistoryOwner::kWorkspace);
  engine.SetViewport(kViewport, 0);
  engine.Perform(Action::kTileAll, 10);
  const auto accepted = engine.layout();
  const auto start = Title(engine, 1, 1000);
  engine.PointerDown(start, 1, 1, 1000);
  engine.PointerMove({start.x + 30, start.y + 20}, 1020);
  CHECK(engine.gesture().kind == GestureKind::kTileDrag);
  auto closed = accepted;
  PruneLayoutWindow(closed, 1000);
  CHECK(engine.ObserveMembership(closed, 1030));
  CHECK(engine.gesture().kind == GestureKind::kIdle);
  CHECK(!WindowCard(engine.layout(), 1000));
  CHECK(Top(*FindCard(engine.layout(), 1)) == 2000);
  engine.PointerUp({1500, 800}, 1, 1040);
  CHECK(engine.layout() == closed);
  CHECK(engine.TakeEffects().empty());
}
void DividerAndAllocatorSurviveAnOlderMembershipReply() {
  const auto initial = Initial();
  CanvasEngine engine(initial, {}, HistoryOwner::kWorkspace);
  engine.SetViewport(kViewport, 0);
  engine.Perform(Action::kTileAll, 10);
  const auto tiled = engine.layout();
  const auto divider = engine.Project(1000).dividers.front();
  auto start = Center(divider.hit);
  // The shared-edge Link button is centered on the divider itself.
  if (divider.axis == Axis::kAcross) start.y = divider.hit.y + divider.hit.height * .2;
  else start.x = divider.hit.x + divider.hit.width * .2;
  engine.PointerDown(start, 1, 1, 1000);
  Point moved = start;
  if (divider.axis == Axis::kAcross) moved.x += 70;
  else moved.y += 70;
  engine.PointerMove(moved, 1020);
  CHECK(engine.gesture().kind == GestureKind::kDivider);
  if (engine.gesture().kind != GestureKind::kDivider) return;
  const auto ratio = FindTile(*engine.layout().tree, divider.node)->ratio;
  // The older worker has not seen the local tiling allocation yet.
  auto accepted = WithPage(initial, tiled.tree->id);
  CHECK(engine.ObserveMembership(accepted, 1030));
  CHECK(engine.layout().mode == Mode::kMultitask);
  CHECK(engine.gesture().kind == GestureKind::kDivider);
  CHECK(FindTile(*engine.layout().tree, divider.node)->ratio == ratio);
  const Id added = WindowCard(engine.layout(), 3000)->id;
  CHECK(added != tiled.tree->id);
  CHECK(WindowCard(engine.gesture().before, 3000)->id == added);
  CHECK(WindowCard(engine.gesture().committed_before, 3000)->id == added);
  CHECK(!FindTile(*engine.layout().tree, added));
  CHECK(engine.ObserveMembership(accepted, 1040));
  CHECK(WindowCard(engine.layout(), 3000)->id == added);
  engine.Cancel(1050);
  CHECK(engine.layout().tree == tiled.tree);
  CHECK(WindowCard(engine.layout(), 3000)->id == added);
  CHECK(engine.layout().next_id > added);
  CHECK(ValidateLayout(engine.layout(), {}).empty());
}
void SelectionRechecksTheOwnerSetAtTheSamePointer() {
  const auto initial = Initial();
  CanvasEngine engine(initial, {}, HistoryOwner::kWorkspace);
  engine.SetViewport(kViewport, 0);
  engine.PointerDown({5, 5}, 1, 1, 10);
  const Point end{800, 340};
  engine.PointerMove(end, 30);
  CHECK(engine.gesture().selection.size() == 3);
  auto closed = initial;
  PruneLayoutWindow(closed, 1001);
  CHECK(engine.ObserveMembership(closed, 50));
  CHECK(engine.gesture().kind == GestureKind::kSelection);
  CHECK(engine.gesture().selection.size() == 2);
  engine.PointerUp(end, 1, 60);
  CHECK(engine.layout().mode == Mode::kMultitask);
  CHECK(!FindLeaf(*engine.layout().tree, 2));
  CHECK(ValidateLayout(engine.layout(), {}).empty());
}
void LinkedMoveAndHoldUseCurrentMembership() {
  auto initial = Initial();
  CHECK(JoinMapDock(initial, 2, {1, DropZone::kRight, {}, true}, {}));
  CanvasEngine engine(initial, Policy{.linking_enabled = true}, HistoryOwner::kWorkspace);
  engine.SetViewport(kViewport, 0);
  const auto start = Title(engine, 1, 10);
  engine.PointerDown(start, 1, 1, 10);
  const Point moved{start.x + 30, start.y + 10};
  engine.PointerMove(moved, 30);
  const auto group = MapDockBounds(engine.layout(), *FindMapDock(engine.layout(), 1));
  CHECK(engine.ObserveMembership(WithPage(initial), 50));
  CHECK(engine.gesture().kind == GestureKind::kMapMove);
  CHECK(MapDockBounds(engine.layout(), *FindMapDock(engine.layout(), 1)) == group);
  engine.PointerUp(moved, 1, 60);
  CHECK(FindMapDock(engine.layout(), 1));
  CHECK(ValidateLayout(engine.layout(), {}).empty());
}
void RepeatedRepliesKeepDwellButChangedMembershipRestartsIt() {
  auto initial = Initial();
  initial.cards.resize(2);
  initial.cards[1].bounds.x = initial.cards[0].bounds.right();
  Policy policy{.linking_enabled = true};
  policy.map_gap = 0;
  for (bool add_page : {false, true}) {
    CanvasEngine engine(initial, policy, HistoryOwner::kWorkspace);
    engine.SetViewport(kViewport, 0);
    const auto start = Title(engine, 1, 10);
    engine.PointerDown(start, 1, 1, 10);
    engine.Tick(20);
    CHECK(engine.gesture().dock_hold.armed);
    CHECK(engine.ObserveMembership(add_page ? WithPage(initial) : initial, 200));
    engine.Tick(210);
    CHECK(engine.gesture().dock_hold.armed);
    engine.Tick(520);
    CHECK(engine.layout().map_docks.empty() == add_page);
    if (add_page) {
      engine.Tick(710);
      CHECK(engine.layout().map_docks.size() == 1);
    }
    CHECK(engine.gesture().kind == GestureKind::kIdle);
    CHECK(ValidateLayout(engine.layout(), policy).empty());
  }
}
void PanAndStackDraggingKeepTheirOwnIntent() {
  const auto initial = Initial();
  CanvasEngine panning(initial, {}, HistoryOwner::kWorkspace);
  panning.SetViewport(kViewport, 0);
  const Point start{1200, 800};
  panning.PointerDown(start, 2, 1, 10);
  panning.PointerMove({start.x + 50, start.y + 20}, 30);
  CHECK(panning.gesture().kind == GestureKind::kMapPan);
  const double x = panning.layout().camera_x, y = panning.layout().camera_y;
  CHECK(panning.ObserveMembership(WithPage(initial), 40));
  CHECK(panning.layout().camera_x == x && panning.layout().camera_y == y);
  panning.PointerUp({start.x + 50, start.y + 20}, 2, 50);
  panning.Tick(1000);
  CHECK(panning.layout().camera_x == x && panning.layout().camera_y == 0);

  auto stacked = initial;
  stacked.cards.front().windows = {2000, 1000};
  CanvasEngine engine(stacked, {}, HistoryOwner::kWorkspace);
  engine.SetViewport(kViewport, 0);
  engine.Perform(Action::kStackSpread, 10);
  // Pressed once the cascade has settled: while it opens, the stack control
  // that rides the top member down crosses the oldest member's strip.
  const auto spread = engine.Project(250).stack_spread;
  CHECK(spread && !spread->members.empty());
  if (!spread || spread->members.empty()) return;
  const auto member = spread->members.front();
  engine.PointerDown(Center(member.bounds), 1, 1, 260);
  engine.PointerMove({900, 800}, 280);
  CHECK(engine.gesture().kind == GestureKind::kStackDrag);
  CHECK(engine.ObserveMembership(WithPage(stacked), 290));
  CHECK(engine.gesture().kind == GestureKind::kStackDrag);
  CHECK(engine.gesture().window == member.window);
  CHECK(engine.gesture().drop.valid);
  engine.PointerUp({900, 800}, 1, 300);
  CHECK(WindowCard(engine.layout(), member.window)->id != 1);
  CHECK(WindowCard(engine.layout(), 3000));
  CHECK(ValidateLayout(engine.layout(), {}).empty());
}
void IdentityExhaustionDoesNotPartiallyChangeAnInteraction() {
  const auto initial = Initial();
  CanvasEngine engine(initial, {}, HistoryOwner::kWorkspace);
  engine.SetViewport(kViewport, 0);
  engine.Perform(Action::kTileAll, 10);
  const auto draft = engine.layout();
  auto accepted = WithPage(initial, draft.tree->id);
  accepted.next_id = std::numeric_limits<Id>::max();
  const auto pixels = engine.surface_policy().surfaces();
  CHECK(!engine.ObserveMembership(accepted, 1000));
  CHECK(engine.layout() == draft);
  CHECK(engine.surface_policy().surfaces() == pixels);
  CHECK(engine.TakeEffects().empty());
}
void InvalidObservationsAreAtomicAndIdleAdmissionKeepsMotionContinuity() {
  const auto initial = Initial();
  CanvasEngine engine(initial, {}, HistoryOwner::kWorkspace);
  engine.SetViewport(kViewport, 0);
  Ready(engine);
  engine.Perform(Action::kFocus, 10);
  const auto frame = engine.Present(70);
  auto accepted = WithPage(initial);
  auto invalid = accepted;
  invalid.next_id = 0;
  const auto draft = engine.layout();
  const auto pixels = engine.surface_policy().surfaces();
  const auto generation = engine.motion_plan().generation;
  CHECK(!engine.ObserveMembership(invalid, 70));
  CHECK(engine.layout() == draft);
  CHECK(engine.motion_plan().generation == generation);
  CHECK(engine.surface_policy().surfaces() == pixels);
  CHECK(engine.ObserveMembership(accepted, 70));
  const auto restarted = engine.Present(70);
  for (const auto& old : frame.samples) {
    const auto found = std::find_if(restarted.samples.begin(), restarted.samples.end(),
                                    [&](const auto& s) {
                                      return s.window == old.window && s.role == old.role;
                                    });
    CHECK(found != restarted.samples.end());
    if (found != restarted.samples.end()) CHECK(found->bounds == old.bounds);
  }
  CHECK(engine.TakeEffects().empty());
}
}  // namespace
int main() {
  LateRepliesDoNotRewindOrRestartTheDrag();
  AdmissionPreservesThePointerAndCancellationRetainsTheNewOwner();
  ResizeKeepsItsOriginAndPrunesClosedSiblings();
  ClosedDragOwnerDoesNotTurnIntoADragOfTheRevealedPage();
  DividerAndAllocatorSurviveAnOlderMembershipReply();
  SelectionRechecksTheOwnerSetAtTheSamePointer();
  LinkedMoveAndHoldUseCurrentMembership();
  RepeatedRepliesKeepDwellButChangedMembershipRestartsIt();
  PanAndStackDraggingKeepTheirOwnIntent();
  IdentityExhaustionDoesNotPartiallyChangeAnInteraction();
  InvalidObservationsAreAtomicAndIdleAdmissionKeepsMotionContinuity();
  std::cout << checks << " membership checks, " << failures << " failures\n";
  return failures ? 1 : 0;
}
