// SPDX-License-Identifier: BSD-3-Clause
// Contract tests for Omarchy's Map-only CanvasEngine + native dwindle working-set handoff (R6').

#include "canvas_core/canvas_engine.h"
#include "canvas_core/workspace_layout.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <vector>

namespace {

using namespace holodesk::canvas;

int failures = 0;

void check(bool cond, const char* expr, int line) {
  if (!cond) {
    std::fprintf(stderr, "FAIL line %d: %s\n", line, expr);
    ++failures;
  }
}

#define CHECK(expr) check(static_cast<bool>(expr), #expr, __LINE__)

Policy OmarchyMapPolicy() {
  Policy p;
  p.title_height = 30;
  p.control_size = 0;
  p.live_map = true;
  return p;
}

bool AdmitStandaloneInMap(CanvasEngine& engine, Id window_id, double now) {
  Layout draft = engine.layout();
  if (!AdmitLayoutWindow(draft, window_id, 0, /*background=*/true,
                         NewWindowBounds(draft, engine.viewport(), engine.policy()),
                         engine.policy(), AdmissionPlacement::kSeparateCard)) {
    return false;
  }
  return engine.ObserveMembership(draft, now);
}

void CollectTileLeaves(const Tile& node, const Layout& layout, std::vector<Id>& out) {
  if (node.leaf()) {
    if (const Card* c = FindCard(layout, node.card)) {
      if (const Id top = Top(*c)) out.push_back(top);
    }
    return;
  }
  for (const auto& child : node.children) CollectTileLeaves(child, layout, out);
}

std::vector<Id> ExtractSelectedWorkingSet(const CanvasEngine& engine) {
  const Layout& l = engine.layout();
  std::vector<Id> selected;
  if (l.mode == Mode::kFocus) {
    if (const Id active = engine.active_window()) selected.push_back(active);
  } else if (l.mode == Mode::kMultitask && l.tree) {
    CollectTileLeaves(*l.tree, l, selected);
  }
  return selected;
}

std::map<Id, Bounds> CardBoundsById(const Layout& layout) {
  std::map<Id, Bounds> result;
  for (const auto& c : layout.cards) result[c.id] = c.bounds;
  return result;
}

void TestUniformStandaloneAdmission() {
  CanvasEngine engine(Layout{}, OmarchyMapPolicy());
  engine.SetViewport({0, 32, 1920, 1048}, 0);

  CHECK(AdmitStandaloneInMap(engine, 101, 10));
  CHECK(engine.layout().mode == Mode::kMap);
  CHECK(engine.layout().cards.size() == 1);

  CHECK(AdmitStandaloneInMap(engine, 102, 20));
  CHECK(AdmitStandaloneInMap(engine, 103, 30));
  CHECK(engine.layout().mode == Mode::kMap);
  CHECK(engine.layout().cards.size() == 3);
  CHECK(ValidateLayout(engine.layout(), engine.policy()).empty());
}

void TestDoubleClickAndResetWithoutPhantomMotion() {
  CanvasEngine engine(Layout{}, OmarchyMapPolicy());
  engine.SetViewport({0, 32, 1920, 1048}, 0);
  CHECK(AdmitStandaloneInMap(engine, 101, 10));
  CHECK(AdmitStandaloneInMap(engine, 102, 20));
  CHECK(AdmitStandaloneInMap(engine, 103, 30));
  engine.Deactivate(50);

  const auto bounds_before = CardBoundsById(engine.layout());
  const double cam_before = engine.layout().camera_x;
  const Presentation view = engine.Project(100);
  CHECK(view.cards.size() == 3);

  // Verify Policy::control_size=0 collapses built-in close/focus/child/stack rects.
  const PresentedCard& target = view.cards[1];
  CHECK(target.hits.close.width == 0 && target.hits.close.height == 0);
  CHECK(target.hits.focus.width == 0 && target.hits.focus.height == 0);
  CHECK(target.hits.child.width == 0 && target.hits.child.height == 0);
  CHECK(target.hits.stack.height == 0);

  // Double-click target card titlebar -> transitions to Mode::kFocus with that window active.
  const Point title_mid{target.hits.title.x + target.hits.title.width * 0.5,
                        target.hits.title.y + target.hits.title.height * 0.5};
  CHECK(engine.PointerDown(title_mid, 1, 1, 110));
  engine.PointerUp(title_mid, 1, 120);
  CHECK(engine.PointerDown(title_mid, 1, 2, 150));
  engine.PointerUp(title_mid, 1, 160);
  CHECK(engine.layout().mode == Mode::kFocus);

  const auto working_set = ExtractSelectedWorkingSet(engine);
  CHECK(working_set.size() == 1 && working_set[0] == target.window);

  // Reset engine immediately back to settled Mode::kMap with zero phantom 220 ms motion.
  engine.Perform(Action::kMap, 160);
  engine.Deactivate(160);
  CHECK(engine.layout().mode == Mode::kMap);
  CHECK(!engine.Present(160).animating);
  CHECK(!engine.animating(160));
  CHECK(CardBoundsById(engine.layout()) == bounds_before);
  CHECK(std::abs(engine.layout().camera_x - cam_before) < 1e-6);
}

void TestMarqueeSelectionAndStackTopWorkingSet() {
  CanvasEngine engine(Layout{}, OmarchyMapPolicy());
  engine.SetViewport({0, 32, 1920, 1048}, 0);
  CHECK(AdmitStandaloneInMap(engine, 201, 10));
  CHECK(AdmitStandaloneInMap(engine, 202, 20));
  CHECK(AdmitStandaloneInMap(engine, 203, 30));
  CHECK(AdmitStandaloneInMap(engine, 204, 40));
  engine.Deactivate(50);

  // Merge card holding 202 onto card holding 201 (drag titlebar onto target titlebar).
  const Presentation view0 = engine.Project(100);
  CHECK(view0.cards.size() == 4);
  const PresentedCard& src = view0.cards[1];
  const PresentedCard& dst = view0.cards[0];
  const Point src_title{src.hits.title.x + src.hits.title.width * 0.5,
                        src.hits.title.y + src.hits.title.height * 0.5};
  const Point dst_title{dst.hits.title.x + dst.hits.title.width * 0.5,
                        dst.hits.title.y + dst.hits.title.height * 0.5};
  CHECK(engine.PointerDown(src_title, 1, 1, 110));
  engine.PointerMove(dst_title, 130);
  engine.PointerUp(dst_title, 1, 140);
  engine.Deactivate(150);
  CHECK(engine.layout().cards.size() == 3);
  CHECK(!engine.stack_spread_open());

  // Verify next-stack cycling rotates the stacked card cleanly without opening spread.
  const Card* stacked = nullptr;
  for (const auto& c : engine.layout().cards) {
    if (c.windows.size() == 2) stacked = &c;
  }
  CHECK(stacked != nullptr);
  const Id top_before = Top(*stacked);
  CHECK(engine.PerformForWindow(top_before, Action::kNextStack, 170));
  engine.Deactivate(180);
  const Id top_after = Top(*FindCard(engine.layout(), stacked->id));
  CHECK(top_after != top_before);
  CHECK(!engine.stack_spread_open());

  // Marquee-select the first two cards (one stacked, one standalone).
  const Presentation view1 = engine.Project(200);
  const Bounds a = view1.cards[0].bounds;
  const Bounds b = view1.cards[1].bounds;
  const Point start{std::min(a.x, b.x) - 12, 40};
  const Point end{std::max(a.right(), b.right()) - 10, std::max(a.bottom(), b.bottom()) - 10};
  CHECK(engine.PointerDown(start, 1, 1, 210));
  engine.PointerMove(end, 230);
  engine.PointerUp(end, 1, 240);
  CHECK(engine.layout().mode == Mode::kMultitask);

  // Only the top window of each selected card enters the dwindle working set.
  const auto ws = ExtractSelectedWorkingSet(engine);
  CHECK(ws.size() == 2);
  const std::set<Id> expected{view1.cards[0].window, view1.cards[1].window};
  CHECK(std::set<Id>(ws.begin(), ws.end()) == expected);

  // Reset to settled Map; mode-transition motion stops immediately, and any dim fade settles cleanly.
  engine.Perform(Action::kMap, 240);
  engine.Deactivate(240);
  CHECK(engine.layout().mode == Mode::kMap);
  CHECK(!engine.Present(240).animating);
  CHECK(!engine.animating(240 + engine.policy().motion_fast_ms + 1));

  // Verify Undo stays in Mode::kMap after a Map edit.
  const Presentation view2 = engine.Project(500);
  CHECK(view2.cards.size() >= 2);
  const Bounds orig_b = FindCard(engine.layout(), view2.cards[0].card)->bounds;
  const Point t0{view2.cards[0].hits.title.x + 20, view2.cards[0].hits.title.y + 12};
  CHECK(engine.PointerDown(t0, 1, 1, 510));
  engine.PointerMove({t0.x + 150, t0.y + 40}, 530);
  engine.PointerUp({t0.x + 150, t0.y + 40}, 1, 540);
  engine.Deactivate(550);
  CHECK(FindCard(engine.layout(), view2.cards[0].card)->bounds != orig_b);
  engine.Perform(Action::kUndo, 560);
  engine.Deactivate(560);
  CHECK(engine.layout().mode == Mode::kMap);
  CHECK(FindCard(engine.layout(), view2.cards[0].card)->bounds == orig_b);
}

void TestScrollInertiaBounceResizeAndCancel() {
  CanvasEngine engine(Layout{}, OmarchyMapPolicy());
  engine.SetViewport({0, 32, 1920, 1048}, 0);
  CHECK(AdmitStandaloneInMap(engine, 301, 10));
  CHECK(AdmitStandaloneInMap(engine, 302, 20));
  engine.Deactivate(30);

  // Direct bottom-right corner resize works without TrackNativeWindow or configure hooks.
  const Presentation view = engine.Project(100);
  CHECK(view.cards.size() == 2);
  const PresentedCard& c0 = view.cards[0];
  const double w0 = FindCard(engine.layout(), c0.card)->bounds.width;
  const Point corner{c0.bounds.right() - 4, c0.bounds.bottom() - 4};
  CHECK(engine.PointerDown(corner, 1, 1, 110));
  CHECK(engine.gesture().kind == GestureKind::kMapResize);
  engine.PointerMove({corner.x + 80, corner.y + 40}, 130);
  engine.PointerUp({corner.x + 80, corner.y + 40}, 1, 150);
  engine.Deactivate(160);
  const double w1 = FindCard(engine.layout(), c0.card)->bounds.width;
  CHECK(w1 > w0 + 10.0);

  // Mid-gesture Cancel restores committed layout without closing Map.
  const Presentation view2 = engine.Project(200);
  CHECK(!view2.cards.empty());
  const PresentedCard& c0b = view2.cards[0];
  const Bounds committed = FindCard(engine.layout(), c0b.card)->bounds;
  const Point drag_start{c0b.hits.title.x + 30, c0b.hits.title.y + 15};
  CHECK(engine.PointerDown(drag_start, 1, 1, 210));
  engine.PointerMove({drag_start.x + 120, drag_start.y + 40}, 230);
  CHECK(engine.gesture().kind == GestureKind::kMapMove);
  engine.Cancel(240);
  engine.Deactivate(240);
  CHECK(engine.gesture().kind == GestureKind::kIdle);
  CHECK(engine.layout().mode == Mode::kMap);
  CHECK(FindCard(engine.layout(), c0b.card)->bounds == committed);

  // Precise trackpad scroll + finger lift -> exponential horizontal glide + vertical bounce return.
  const double cam_x0 = engine.layout().camera_x;
  engine.Wheel(-1.5, -1.0, 400, WheelSource::kPrecise);
  engine.Wheel(-1.5, -1.0, 416, WheelSource::kPrecise);
  engine.Wheel(-1.5, -1.0, 432, WheelSource::kPrecise);
  CHECK(engine.ScrollLifted(440));
  CHECK(engine.animating(450));
  engine.Tick(700);
  CHECK(engine.layout().camera_x > cam_x0);
  engine.Tick(3000);
  CHECK(std::abs(engine.layout().camera_y) < 1e-6);
}

}  // namespace

int main() {
  TestUniformStandaloneAdmission();
  TestDoubleClickAndResetWithoutPhantomMotion();
  TestMarqueeSelectionAndStackTopWorkingSet();
  TestScrollInertiaBounceResizeAndCancel();
  if (failures != 0) {
    std::fprintf(stderr, "map_working_set_tests: %d failure(s)\n", failures);
    return 1;
  }
  return 0;
}
