// Copyright 2026 HoloDesk. All rights reserved.
#include <iostream>
#include <cfenv>
#include <limits>

#include "canvas_core/canvas_engine.h"
#include "canvas_core/map_camera.h"
#include "canvas_core/native_placement.h"
#include "canvas_core/native_window_geometry.h"
#include "canvas_core/map_pointer.h"
#include "canvas_core/workspace_layout.h"

#if defined(HOLODESK_WITH_GTEST)
#include "testing/gtest/include/gtest/gtest.h"
#endif

using namespace holodesk::canvas;
namespace {
#if defined(HOLODESK_WITH_GTEST)
#define CHECK(...) EXPECT_TRUE((__VA_ARGS__))
#define REQUIRE(...) ASSERT_TRUE((__VA_ARGS__))
#else
int checks = 0, failures = 0;
#define CHECK(...) do { ++checks; if (!(__VA_ARGS__)) { ++failures; \
  std::cerr << __func__ << ':' << __LINE__ << " " << #__VA_ARGS__ << '\n'; } } while (false)
#define REQUIRE(...) do { ++checks; if (!(__VA_ARGS__)) { ++failures; \
  std::cerr << __func__ << ':' << __LINE__ << " " << #__VA_ARGS__ << '\n'; return; } } while (false)
#endif
constexpr Bounds kViewport{0, 0, 1280, 800};
const std::array<CanvasLayerSource, 2> kSources{{{7, 30}, {8, 19}}};
NativeCardIntent Intent(std::string name = "native-A",
                        double x = 75.25,
                        int stack = 0,
                        double opacity = 1) {
  return {std::move(name),
          *PlacementFixed(x),
          *PlacementFixed(115.5),
          NativeAnchorMode::kTopLeft,
          128,
          3072,
          {0, 0, 327680, 204800},
          stack,
          *PlacementFixed(opacity),
          NativeSizePolicy::kFollowNative,
          "0",
          "0"};
}
std::vector<NativeCardIntent> Scene(double x = 75.25) {
  return {Intent("native-A", x)};
}
void NativeObservationsAndResizeConstraints() {
  NativeWindowGeometry geometry{true, {256.8, 160.8}, {100, 80}, {600, 400}};
  CHECK(ValidNativeGeometry(geometry));
  CHECK(NativeExtentWithinLimits(geometry, geometry.extent));
  CHECK(NativeResizableAxes(geometry) == NativeResizeAxes{true, true});
  const NativeWindowConstraint constraint{geometry, 2};
  const Bounds before{50, 70, 513.6, 321.6};
  const auto observed = ObservedNativeBody(constraint, {50, 70});
  REQUIRE(observed.has_value());
  CHECK(*observed == before);
  const auto smaller = ClampNativeResize(constraint, before, {50, 70, 10, 20});
  REQUIRE(smaller.has_value());
  CHECK(smaller->requested == NativeExtent{100, 80});
  CHECK(smaller->body_world == Bounds{50, 70, 200, 160});
  const auto larger = ClampNativeResize(constraint, before, {-1000, 70, 2000, 1400}, true);
  REQUIRE(larger.has_value());
  CHECK(larger->requested == NativeExtent{600, 400});
  CHECK(larger->body_world.width == 1200 && larger->body_world.height == 800);
  CHECK(larger->body_world.right() == before.right());
  // The app changes its limits before applying the new size. Keep that valid
  // observation distinct from a legal recovery intent; never relabel it actual.
  geometry.minimum = {320, 200};
  CHECK(ValidNativeGeometry(geometry));
  CHECK(!NativeExtentWithinLimits(geometry, geometry.extent));
  CHECK(!ObservedNativeBody({geometry, 2}, {0, 0}));
  const auto recovery = ClampNativeResize({geometry, 2}, before, before);
  REQUIRE(recovery.has_value());
  CHECK(recovery->requested == NativeExtent{320, 200});
  CHECK(geometry.extent == NativeExtent{256.8, 160.8});
  geometry.minimum = geometry.maximum = {256.8, 160.8};
  CHECK(NativeResizableAxes(geometry) == NativeResizeAxes{});
  const auto fixed = ClampNativeResize({geometry, .5}, before, {0, 0, 2000, 20});
  REQUIRE(fixed.has_value());
  CHECK(fixed->requested == geometry.extent);
  CHECK(fixed->body_world == Bounds{0, 0, 128.4, 80.4});
  geometry.maximum.height = 0;
  CHECK(NativeResizableAxes(geometry) == NativeResizeAxes{false, true});
  geometry.maximum = {};
  geometry.minimum = {};
  const auto unbounded = ClampNativeResize({geometry, 1}, before, {0, 0, 10000, 9000});
  REQUIRE(unbounded.has_value());
  CHECK(unbounded->requested == NativeExtent{10000, 9000}); // No web band/aspect limit.
  CHECK(!ClampNativeResize({geometry, 1}, before, {0, 0, 0, 30}));
  CHECK(!ClampNativeResize({geometry, 0}, before, before));
  CHECK(!ClampNativeResize({geometry, std::numeric_limits<double>::infinity()}, before, before));
  CHECK(ValidNativeGeometry({}));
  CHECK(!NativeExtentWithinLimits({}, {100, 80}));
  CHECK(NativeResizableAxes({}) == NativeResizeAxes{});
  geometry.minimum.width = -0.;
  CHECK(!ValidNativeGeometry(geometry));
  geometry.minimum.width = 5;
  geometry.maximum.width = 4;
  CHECK(!ValidNativeGeometry(geometry));
  geometry = {false, {1, 0}, {}, {}};
  CHECK(!ValidNativeGeometry(geometry));
}
void ExactNativeWireProjection() {
  CHECK(ProjectNativeDimension(1.5, 1) == 2);
  CHECK(ProjectNativeDimension(2.5, 1) == 2);
  CHECK(ProjectNativeDimension(3.5, 1) == 4);
  CHECK(!ProjectNativeDimension(.5, 1));
  CHECK(ProjectNativeDimension(256.8, 320) == 82176);
  CHECK(ProjectNativeDimension(160.8, 320) == 51456);
  constexpr auto maximum = std::numeric_limits<std::int32_t>::max();
  CHECK(ProjectNativeDimension(std::ldexp(1., -11), maximum) == 1048576);
  CHECK(ProjectNativeDimension(std::ldexp(1., -12), maximum) == 524288);
  CHECK(ProjectNativeDimension(std::ldexp(1., -13), maximum) == 262144);
  CHECK(ProjectNativeDimension(maximum, 1) == maximum);
  CHECK(ProjectNativeDimension(maximum + .25, 1) == maximum);
  CHECK(!ProjectNativeDimension(maximum + .5, 1));
  CHECK(!ProjectNativeDimension(std::numeric_limits<double>::denorm_min(), maximum));
  CHECK(!ProjectNativeDimension(std::numeric_limits<double>::max(), 1));
  CHECK(!ProjectNativeDimension(std::numeric_limits<double>::infinity(), 1));
  CHECK(!ProjectNativeDimension(std::numeric_limits<double>::quiet_NaN(), 1));
  CHECK(!ProjectNativeDimension(-1, 1));
  CHECK(!ProjectNativeDimension(1, 0));
  // Independent bounded integer oracle for exact dyadic dimensions: quotient
  // and remainder are small enough for ordinary integer division, including
  // all half ties, without the production binary64 decomposition.
  for (std::uint64_t numerator = 1; numerator < 128; ++numerator)
    for (std::int32_t scale = 1; scale <= 1024; ++scale) {
      const auto product = numerator * static_cast<std::uint32_t>(scale);
      auto expected = product / 512;
      const auto remainder = product % 512;
      if (remainder > 256 || (remainder == 256 && expected % 2)) ++expected;
      const auto actual = ProjectNativeDimension(numerator / 512., scale);
      if (expected) CHECK(actual == static_cast<std::int32_t>(expected));
      else CHECK(!actual);
    }
  const int old_rounding = std::fegetround();
  if (old_rounding != -1) {
    for (int mode : {FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO, FE_TONEAREST}) {
      if (std::fesetround(mode) != 0) continue;
      CHECK(ProjectNativeDimension(1.5, 1) == 2);
      CHECK(ProjectNativeDimension(2.5, 1) == 2);
    }
    CHECK(std::fesetround(old_rounding) == 0);
  }
}
void NativeEpochsBindingsAndIntentLifetime() {
  NativeGeometryState state;
  const NativeWindowConstraint initial{{true, {320, 200}, {100, 80}, {800, 600}}, 2};
  const Bounds body{50, 70, 640, 400};
  CHECK(!state.Track(0));
  CHECK(state.Track(101) && state.Track(101));
  CHECK(state.IsNative(101) && !state.Constraint(101));
  CHECK(!state.Request(101, body, {50, 70, 1000, 800}));
  CHECK(state.Publish({1, 0}, {})); // The foreign identity can resolve later.
  CHECK(state.Bind({1, 0}, 101, initial));
  CHECK(state.Bind({1, 0}, 101, initial)); // Idempotent metadata done.
  CHECK(state.Constraint(101) == initial);
  auto changed = initial; changed.geometry.extent.width = 400;
  CHECK(!state.Bind({1, 0}, 101, changed));
  CHECK(!state.Bind({1, 1}, 101, initial));
  CHECK(!state.Bind({1, 0}, 102, initial));
  const auto resize = state.Request(101, body, {50, 70, 3000, 1500});
  REQUIRE(resize.has_value());
  CHECK(resize->requested == NativeExtent{800, 600});
  auto pending = state.Pending(); REQUIRE(pending.size() == 1);
  const auto first = pending.front();
  CHECK(first.epoch == NativeGeometryEpoch{1, 0} && !first.dispatched);
  CHECK(state.Request(101, body, {50, 70, 3000, 1500}));
  pending = state.Pending(); REQUIRE(pending.size() == 1);
  CHECK(pending.front().sequence == first.sequence);
  CHECK(state.ConsumeIntent(101, first.sequence) && state.Pending().empty());
  CHECK(!state.ConsumeIntent(101, first.sequence));
  CHECK(state.Request(101, body, {50, 70, 3000, 1500}));
  CHECK(state.Pending().empty()); // No resize retry because a timer/frame repeated.
  CHECK(state.Request(101, body, {50, 70, 1000, 800}));
  pending = state.Pending(); REQUIRE(pending.size() == 1);
  CHECK(pending.front().sequence > first.sequence);
  CHECK(!state.ConsumeIntent(101, first.sequence)); // Superseded before dispatch.
  auto bad = initial; bad.logical_to_world = 0;
  CHECK(!state.Publish({1, 1}, {{101, bad}}));
  CHECK(state.epoch() == NativeGeometryEpoch{1, 0});
  CHECK(state.Constraint(101) == initial && state.Pending().size() == 1);
  CHECK(state.Publish({1, 1}, {{101, changed}}));
  CHECK(state.Constraint(101) == changed && state.Pending().empty());
  CHECK(!state.Publish({1, 1}, {{101, initial}}));
  CHECK(!state.Publish({1, 0}, {{101, initial}}));
  CHECK(state.Request(101, body, {50, 70, 900, 600}));
  state.End();
  CHECK(state.IsNative(101) && !state.Constraint(101) && state.Pending().empty());
  CHECK(!state.Publish({1, 2}, {{101, initial}})); // Loss requires a fresh session.
  CHECK(state.Publish({2, 0}, {{101, initial}}));
  CHECK(!state.Bind({1, 1}, 101, initial));
  const auto captured = state.Constraint(101);
  state.Retire(101);
  CHECK(!state.IsNative(101) && !state.Constraint(101));
  CHECK(!state.Bind({2, 0}, 101, initial));
  CHECK(captured == initial); // An owned copy remains stable after retirement.
}
PresentedCard NativePane(Id window, Bounds bounds, bool open = true) {
  PresentedCard card;
  card.card = card.window = window;
  card.bounds = bounds;
  card.stack_size = 1;
  card.hairline.open = open;
  card.hairline.drop = open ? 1 : 0;
  return card;
}
void OneObservedBodyForChromePlacementAndHits() {
  Policy policy;
  policy.hairline_title_bars = true;
  const NativeWindowConstraint constraint{{true, {256.8, 160.8}, {256.8, 160.8}, {256.8, 160.8}}, 2};
  const auto closed = ResolveNativeCard(NativePane(101, {100, 60, 900, 700}, false),
      constraint, Mode::kMultitask, policy, .625, 1.5);
  const auto open = ResolveNativeCard(NativePane(101, {100, 60, 900, 700}),
      constraint, Mode::kMultitask, policy, .625, 1.5);
  REQUIRE(closed && open && open->native_body && closed->native_body);
  CHECK(open->hits.content == closed->hits.content);
  CHECK(open->native_body == closed->native_body);
  CHECK(open->hits.content == Bounds{100, 68, 321, 201});
  CHECK(open->native_body->logical_extent == Bounds{0, 0, 256.8, 160.8});
  CHECK(open->native_body->scale_raw == 480);
  CHECK(open->hairline.bar.bottom() - open->hits.content.y == 32);
  CHECK(open->bounds.height == 209 && open->bounds.width == 321);
  CHECK(!open->native_body->resize_width && !open->native_body->resize_height);
  CHECK(open->hits.resize.width == 0 && open->hits.resize_left.width == 0);
  Presentation scene;
  scene.cards.push_back(*open);
  const auto placement = ProjectNativeCardIntents(
      scene, {{101, "fractional"}}, {}, 0, false, std::nullopt,
      Mode::kMultitask, kViewport, 12, 1.5, 8);
  REQUIRE(placement && placement->size() == 1);
  CHECK(placement->front().scale == 480);
  CHECK(placement->front().anchor_x == 38400);
  CHECK(placement->front().anchor_y == 26112);
  CHECK(placement->front().anchor_mode == NativeAnchorMode::kTopLeft);
  CHECK(!ProjectNativeCardIntents(
      scene, {{101, "fractional"}}, {}, 0, false, std::nullopt,
      Mode::kMultitask, kViewport, 12, 1, 8));
  scene.cards[0].hits.content.width += 1;
  CHECK(!ProjectNativeCardIntents(
      scene, {{101, "fractional"}}, {}, 0, false, std::nullopt,
      Mode::kMultitask, kViewport, 12, 1.5, 8));
  auto one_axis = constraint;
  one_axis.geometry.maximum.height = 0;
  const auto resize = ResolveNativeCard(NativePane(101, {100, 60, 900, 700}),
      one_axis, Mode::kMap, policy, 1, 1);
  REQUIRE(resize && resize->native_body);
  CHECK(!resize->native_body->resize_width && resize->native_body->resize_height);
  CHECK(resize->hits.resize.width > 0);
  const auto fixed_map = ResolveNativeCard(NativePane(101, {100, 60, 900, 700}),
      constraint, Mode::kMap, policy, 1, 1);
  REQUIRE(fixed_map);
  CHECK(fixed_map->hits.resize.width == 0 && fixed_map->hits.resize_left.width == 0);
  CHECK(!ResolveNativeCard(*open, {}, Mode::kMap, policy, 1, 1));
  CHECK(!ResolveNativeCard(*open, constraint, Mode::kMap, policy, 0, 1));
}
void OverlappingNativeHairlinesSharePaintAndInputOcclusion() {
  Policy policy;
  policy.hairline_title_bars = true;
  const NativeWindowConstraint observed{{true, {300, 200}, {}, {}}, 1};
  const auto back = ResolveNativeCard(NativePane(101, {10, 10, 300, 208}), observed,
      Mode::kMultitask, policy, 1, 1);
  const auto front = ResolveNativeCard(NativePane(102, {100, 28, 300, 208}, false), observed,
      Mode::kMultitask, policy, 1, 1);
  REQUIRE(back && front);
  std::vector<PresentedCard> cards{*back, *front};
  // A front native body covers the back bar even while its own chrome is
  // closed, and even if its browser controls cannot currently take input.
  cards[1].interactive = false;
  cards[1].frozen = true;
  REQUIRE(ResolveNativeChromeOverlays(cards, kViewport));
  CHECK(NativeChromeOverlayHit(cards[0], {40, 40}));
  CHECK(!NativeChromeOverlayHit(cards[0], {120, 40}));
  CHECK(!NativeChromeInputHit(cards[0], {120, 40}));
  CHECK(!NativeChromeInputIntersects(cards[0], {120, 40, 1, 1}));
  CHECK(!NativeChromeOverlayHit(cards[1], {180, 40}));
  for (int x = 10; x < 310; ++x)
    for (int y = 10; y < 50; ++y) {
      const Point p{x + .5, y + .5};
      CHECK(NativeChromeOverlayHit(cards[0], p) == !cards[1].bounds.contains(p));
      CHECK(NativeChromeInputHit(cards[0], p) == !cards[1].bounds.contains(p));
    }
  const auto saved_paint = cards[0].native_overlay_clips;
  const auto saved_input = cards[0].native_chrome_input_clips;
  CHECK(!ResolveNativeChromeOverlays(cards, kViewport, 0));
  CHECK(cards[0].native_overlay_clips == saved_paint && cards[0].native_chrome_input_clips == saved_input);
  cards[1].opacity = 0;
  REQUIRE(ResolveNativeChromeOverlays(cards, kViewport));
  CHECK(NativeChromeOverlayHit(cards[0], {120, 40}));
  cards[1].opacity = .5;
  REQUIRE(ResolveNativeChromeOverlays(cards, kViewport));
  CHECK(!NativeChromeOverlayHit(cards[0], {120, 40}));
  // Ordinary web cards in base are equally opaque to a back native bar.
  cards[1].native_body.reset();
  REQUIRE(ResolveNativeChromeOverlays(cards, kViewport));
  CHECK(!NativeChromeOverlayHit(cards[0], {120, 40}));
  std::swap(cards[0], cards[1]);
  REQUIRE(ResolveNativeChromeOverlays(cards, kViewport));
  CHECK(NativeChromeOverlayHit(cards[1], {120, 40}));
  // Closed-strip input also respects occlusion, without making that strip
  // foreground paint. Put a higher body directly over the strip.
  cards = {*front, *back};
  cards[1].bounds = {100, 28, 50, 40};
  REQUIRE(ResolveNativeChromeOverlays(cards, kViewport));
  CHECK(!NativeChromeInputHit(cards[0], {120, 30}));
  auto hit = ChooseMapPointerHit(std::nullopt, cards[0], {120, 30}, policy);
  cards[1].interactive = false;
  hit = ChooseMapPointerHit(hit, cards[1], {120, 30}, policy);
  REQUIRE(hit);
  CHECK(hit->window == cards[1].window); // An inert front body remains the barrier.
}
void NativeEngineFramesRetainObservedGeometry() {
  Layout layout;
  layout.cards = {{1, {80, 120, 500, 400}, {101}}};
  layout.active = 1;
  Policy policy;
  policy.reduced_motion = true;
  policy.hairline_title_bars = true;
  CanvasEngine engine(layout, policy);
  engine.SetViewport(kViewport, 0);
  CHECK(!engine.TrackNativeWindow(999));
  CHECK(engine.TrackNativeWindow(101));
  CHECK(engine.Project(0).cards.empty()); // No guessed native body/hole.
  const NativeWindowConstraint initial{{true, {256.8, 160.8}, {}, {}}, 2};
  CHECK(engine.PublishNativeGeometry({1, 0}, {{101, initial}}, 1.5));
  const auto captured = engine.Present(0);
  const auto old = engine.ProjectFrame(captured);
  REQUIRE(old.cards.size() == 1 && old.cards[0].native_body && captured.native_geometry);
  CHECK(old.cards[0].native_body->logical_extent.width == 256.8);
  CHECK(engine.TrackNativeWindow(101));
  CHECK(engine.BindNativeGeometry({1, 0}, 101, initial));
  CHECK(engine.Present(0).native_geometry == captured.native_geometry);
  auto next = initial; next.geometry.extent = {400, 250};
  CHECK(engine.PublishNativeGeometry({1, 1}, {{101, next}}, 1.5));
  const auto current = engine.Project(1);
  REQUIRE(current.cards.size() == 1 && current.cards[0].native_body);
  CHECK(current.cards[0].native_body->logical_extent.width == 400);
  const auto changes = DiffMotionFrames(captured, engine.Present(1));
  REQUIRE(!changes.empty());
  CHECK(changes.front().properties & kMotionContentExtent);
  const auto replay = engine.ProjectFrame(captured);
  REQUIRE(replay.cards.size() == 1);
  CHECK(replay.cards[0].native_body == old.cards[0].native_body);
  CHECK(!engine.ObservePresentationReceipt(captured, 1));
  CHECK(captured.native_geometry->epoch == NativeGeometryEpoch{1, 0});
  engine.EndNativeGeometry();
  CHECK(engine.Project(2).cards.empty());
  CHECK(engine.native_geometry().IsNative(101)); // Loss cannot resurrect web pixels.
  const auto after_loss = engine.ProjectFrame(captured);
  REQUIRE(after_loss.cards.size() == 1);
  CHECK(after_loss.cards[0].native_body == old.cards[0].native_body);
}
void NativeEngineResizeEntriesUseAppLimits() {
  Layout layout;
  layout.cards = {{1, {80, 120, 500, 400}, {101}}, {2, {2200, 120, 500, 400}, {102}}};
  layout.active = 1;
  Policy policy; policy.reduced_motion = true;
  CanvasEngine engine(layout, policy);
  engine.SetViewport(kViewport, 0);
  REQUIRE(engine.TrackNativeWindow(101));
  NativeWindowConstraint native{{true, {320, 200}, {200, 150}, {600, 400}}, 2};
  REQUIRE(engine.PublishNativeGeometry({1, 0}, {{101, native}}, 1));
  REQUIRE(engine.ResizeWindowByKeyboard(101, {10000, -10000}, 10));
  auto pending = engine.native_geometry().Pending();
  REQUIRE(pending.size() == 1);
  CHECK(pending[0].resize.requested == NativeExtent{600, 150});
  CHECK(FindCard(engine.layout(), 1)->bounds.width == 1200);
  auto shown = engine.Project(10);
  REQUIRE(shown.cards.size() == 2 && shown.cards[0].native_body);
  CHECK(shown.cards[0].native_body->logical_extent == Bounds{0, 0, 320, 200});
  REQUIRE(engine.ConsumeNativeResizeIntent(101, pending[0].sequence));
  engine.Tick(20);
  engine.SetViewport({0, 0, 1400, 850}, 30);
  CHECK(engine.native_geometry().Pending().empty()); // No timer/viewport retry.
  engine.Perform(Action::kUndo, 40);
  CHECK(engine.native_geometry().Pending().empty()); // Undo returns to applied size.
  engine.Perform(Action::kRedo, 50);
  pending = engine.native_geometry().Pending();
  REQUIRE(pending.size() == 1);
  CHECK(pending[0].resize.requested == NativeExtent{600, 150});
  REQUIRE(engine.PlaceMapWindow(101, {200, 120, 20, 10000}, 60));
  pending = engine.native_geometry().Pending();
  REQUIRE(pending.size() == 1);
  CHECK(pending[0].resize.requested == NativeExtent{200, 400});
  REQUIRE(engine.ConsumeNativeResizeIntent(101, pending[0].sequence));
  // An app may apply an alternate. New applied state replaces the preference;
  // unrelated reconciliation cannot force the earlier request back onto it.
  native.geometry.extent = {350, 220};
  REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, native}}, 1));
  engine.SetViewport(kViewport, 70);
  CHECK(engine.native_geometry().Pending().empty());
  CHECK(FindCard(engine.layout(), 1)->bounds.width == 700);
  auto restored = engine.layout();
  FindCard(restored, 1)->bounds.width = 1500;
  FindCard(restored, 1)->bounds.height = 1;
  REQUIRE(engine.ObserveLayout(restored, 80, MotionReason::kUndo));
  pending = engine.native_geometry().Pending();
  REQUIRE(pending.size() == 1);
  CHECK(pending[0].resize.requested == NativeExtent{600, 150});
  native.geometry.minimum = native.geometry.maximum = native.geometry.extent;
  REQUIRE(engine.PublishNativeGeometry({1, 2}, {{101, native}}, 1));
  CHECK(!engine.ResizeWindowByKeyboard(101, {10, 10}, 90));
  shown = engine.Project(90);
  const auto fixed = std::ranges::find(shown.cards, 101, &PresentedCard::window);
  REQUIRE(fixed != shown.cards.end());
  CHECK(fixed->hits.resize.width == 0 && fixed->hits.resize_left.width == 0);
}
void NativeAutomaticGeometryClampsWithoutAssumingAcceptance() {
  Layout layout; layout.cards = {{1, {100, 100, 500, 400}, {101}}}; layout.active = 1;
  Policy policy; policy.reduced_motion = true; policy.hairline_title_bars = true;
  CanvasEngine engine(layout, policy); engine.SetViewport(kViewport, 0);
  REQUIRE(engine.TrackNativeWindow(101));
  NativeWindowConstraint native{{true, {320, 200}, {200, 150}, {600, 400}}, 2};
  REQUIRE(engine.PublishNativeGeometry({1, 0}, {{101, native}}, 1));
  engine.Perform(Action::kFocus, 10);
  auto pending = engine.native_geometry().Pending();
  REQUIRE(pending.size() == 1);
  CHECK(pending[0].resize.requested.width == 600);
  CHECK(NativeExtentWithinLimits(native.geometry, pending[0].resize.requested));
  REQUIRE(engine.ConsumeNativeResizeIntent(101, pending[0].sequence));
  const auto shown = engine.Project(10);
  REQUIRE(shown.cards.size() == 1 && shown.cards[0].native_body);
  CHECK(shown.cards[0].native_body->logical_extent == Bounds{0, 0, 320, 200});
  engine.Tick(20); engine.FocusPane(101, 30);
  CHECK(engine.native_geometry().Pending().empty());
  // A genuine host size change is a new preference, still clamped in native
  // logical units. It does not manufacture an applied native extent.
  engine.SetViewport({0, 0, 700, 500}, 40);
  pending = engine.native_geometry().Pending();
  REQUIRE(pending.size() == 1);
  CHECK(pending[0].resize.requested.width == 350);
  CHECK(NativeExtentWithinLimits(native.geometry, pending[0].resize.requested));
}
void NativePointerClampRebasesAtAppliedState() {
  // Without interactive resize support (interface version 1), native cards do
  // not expose Map corner resize handles (no exact-rectangle fallback drag).
  Layout layout; layout.cards = {{1, {100, 120, 500, 400}, {101}}}; layout.active = 1;
  Policy policy; policy.reduced_motion = true;
  CanvasEngine engine(layout, policy); engine.SetViewport(kViewport, 0);
  REQUIRE(engine.TrackNativeWindow(101));
  NativeWindowConstraint native{{true, {500, 400}, {300, 200}, {700, 600}}, 1};
  REQUIRE(engine.PublishNativeGeometry({1, 0}, {{101, native}}, 1));
  const auto without_support = engine.Project(0);
  REQUIRE(without_support.cards.size() == 1 && without_support.cards[0].native_body);
  CHECK(!without_support.cards[0].native_body->resize_width);
  CHECK(!without_support.cards[0].native_body->resize_height);
  CHECK(without_support.cards[0].hits.resize == Bounds{});
  CHECK(without_support.cards[0].hits.resize_left == Bounds{});
  CHECK(NativeResizeInputClips(without_support.cards[0]).empty());

  engine.SetNativeInteractiveResizeSupported(true);
  const auto with_support = engine.Project(0);
  REQUIRE(with_support.cards.size() == 1 && with_support.cards[0].native_body);
  CHECK(with_support.cards[0].native_body->resize_width);
  CHECK(with_support.cards[0].native_body->resize_height);
  CHECK(with_support.cards[0].hits.resize.width > 0);
}
void NativeBodyDoesNotAcquireWebMinimumBandOrAspect() {
  Layout layout; layout.cards = {{1, {100, 0, 600, 400}, {101}}}; layout.active = 1;
  Policy policy; policy.reduced_motion = true;
  CanvasEngine engine(layout, policy); engine.SetViewport(kViewport, 0);
  REQUIRE(engine.TrackNativeWindow(101));
  NativeWindowConstraint native{{true, {800, 4000}, {}, {}}, 1};
  REQUIRE(engine.PublishNativeGeometry({1, 0}, {{101, native}}, 1));
  REQUIRE(engine.PlaceMapWindow(101, {100, 0, 10, 1}, 10));
  auto pending = engine.native_geometry().Pending();
  REQUIRE(pending.size() == 1);
  CHECK(pending[0].resize.requested == NativeExtent{10, 1});
  REQUIRE(engine.PlaceMapWindow(101, {100, 0, 40000, 6000}, 20));
  pending = engine.native_geometry().Pending();
  REQUIRE(pending.size() == 1);
  CHECK(pending[0].resize.requested == NativeExtent{40000, 6000});
  CHECK(ValidateLayout(engine.layout(), policy).size() > 0);
  CHECK(ValidateLayout(engine.layout(), policy, true, {101}).empty());
  const auto shown = engine.Project(20);
  REQUIRE(shown.cards.size() == 1 && shown.cards[0].native_body);
  CHECK(shown.cards[0].native_body->logical_extent == Bounds{0, 0, 800, 4000});
}
void NativeResizePreparationCannotAuthorizePresentedInput() {
  Layout layout; layout.cards = {{1, {100, 100, 500, 400}, {101}}}; layout.active = 1;
  Policy policy; policy.reduced_motion = true;
  CanvasEngine engine(layout, policy); engine.SetViewport(kViewport, 0);
  REQUIRE(engine.TrackNativeWindow(101));
  NativeWindowConstraint native{{true, {500, 400}, {200, 150}, {800, 600}}, 1};
  REQUIRE(engine.PublishNativeGeometry({1, 0}, {{101, native}}, 1));
  REQUIRE(engine.PlaceMapWindow(101, {100, 100, 900, 700}, 10));
  const auto request = engine.PrepareNativeFrame(10);
  REQUIRE(request && request->resizes.size() == 1 && request->presentation.cards.size() == 1);
  const auto& card = request->presentation.cards[0];
  REQUIRE(card.native_body);
  CHECK(card.native_body->logical_extent == Bounds{0, 0, 500, 400});
  CHECK(card.interactive && request->frame.edit_ready);
  CHECK(request->resizes[0].resize.requested == NativeExtent{800, 600});
  const auto intents = ProjectNativeCardIntents(
      request->presentation, {{101, "app"}}, request->resizes, 0, false,
      std::nullopt, Mode::kMap, kViewport, 12, 1, 16);
  REQUIRE(intents && intents->size() == 1);
  CHECK((*intents)[0].size_policy == NativeSizePolicy::kRequestExtent);
  CHECK((*intents)[0].preferred_width == "800" && (*intents)[0].preferred_height == "600");
  const auto actual = engine.Project(10);
  REQUIRE(actual.cards.size() == 1 && actual.cards[0].native_body);
  CHECK(actual.cards[0].native_body->logical_extent == Bounds{0, 0, 500, 400});
  REQUIRE(engine.ConsumeNativeResizeIntent(101, request->resizes[0].sequence));
  CHECK(!engine.ConsumeNativeResizeIntent(101, request->resizes[0].sequence));
  const auto repeated = engine.PrepareNativeFrame(20);
  REQUIRE(repeated);
  CHECK(repeated->resizes.empty()); // No timer retry after consumed intent.
  const auto observation = engine.native_geometry().Constraint(101);
  REQUIRE(observation);
  CHECK(observation->geometry.extent == NativeExtent{500, 400});
  native.geometry.extent = {650, 450};
  REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, native}}, 1));
  CHECK(!engine.ConsumeNativeResizeIntent(101, request->resizes[0].sequence));
  const auto applied = engine.PrepareNativeFrame(30);
  REQUIRE(applied && applied->resizes.empty() && applied->presentation.cards.size() == 1 &&
          applied->presentation.cards[0].native_body);
  CHECK(applied->presentation.cards[0].native_body->logical_extent == Bounds{0, 0, 650, 450});
  // Programmatic requests outside the viewport hold the intent unsent until the
  // card enters the viewport; no phantom place_card is emitted while omitted.
  REQUIRE(engine.PlaceMapWindow(101, {10000, 100, 700, 500}, 40));
  const auto offscreen = engine.PrepareNativeFrame(40);
  REQUIRE(offscreen && offscreen->presentation.cards.empty() && offscreen->resizes.empty());
  const auto offscreen_intents = ProjectNativeCardIntents(
      offscreen->presentation, {{101, "app"}}, offscreen->resizes, 0, false,
      std::nullopt, Mode::kMap, kViewport, 12, 1, 16);
  REQUIRE(offscreen_intents && offscreen_intents->empty());
  REQUIRE(engine.native_geometry().Pending().size() == 1);
  REQUIRE(engine.FrameWindow(101, 45));
  const auto onscreen = engine.PrepareNativeFrame(45);
  REQUIRE(onscreen && onscreen->presentation.cards.size() == 1 && onscreen->resizes.size() == 1);
  const auto onscreen_intents = ProjectNativeCardIntents(
      onscreen->presentation, {{101, "app"}}, onscreen->resizes, 0, false,
      std::nullopt, Mode::kMap, kViewport, 12, 1, 16);
  REQUIRE(onscreen_intents && onscreen_intents->size() == 1);
  CHECK((*onscreen_intents)[0].size_policy == NativeSizePolicy::kRequestExtent);
  CHECK((*onscreen_intents)[0].preferred_width == "700" &&
        (*onscreen_intents)[0].preferred_height == "500");
  REQUIRE(engine.ConsumeNativeResizeIntent(101, onscreen->resizes[0].sequence));
  REQUIRE(engine.native_geometry().HasResizeIntent(101));
  // Revocation between submission and the app's response retires the intent.
  engine.EndNativeGeometry();
  CHECK(!engine.native_geometry().HasResizeIntent(101));
  CHECK(!engine.WindowInputReady(101));
  CHECK(!engine.ConsumeNativeResizeIntent(101, onscreen->resizes[0].sequence));
  CHECK(!engine.PublishNativeGeometry({1, 2}, {{101, native}}, 1));
  REQUIRE(engine.PublishNativeGeometry({2, 0}, {{101, native}}, 1));
  CHECK(engine.WindowInputReady(101));
  CHECK(engine.native_geometry().Pending().empty());
  CHECK(!engine.ConsumeNativeResizeIntent(101, onscreen->resizes[0].sequence));
}
void NativeLiveLimitsRequestRecoveryWithoutFakeAppliedSize() {
  Layout layout; layout.cards = {{1, {100, 100, 500, 400}, {101}}}; layout.active = 1;
  Policy policy; policy.reduced_motion = true;
  CanvasEngine engine(layout, policy); engine.SetViewport(kViewport, 0);
  REQUIRE(engine.TrackNativeWindow(101));
  NativeWindowConstraint native{{true, {500, 400}, {}, {}}, 1};
  REQUIRE(engine.PublishNativeGeometry({1, 0}, {{101, native}}, 1));
  native.geometry.minimum = native.geometry.maximum = {300, 200};
  REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, native}}, 1));
  CHECK(engine.Project(0).cards.empty()); // An illegal actual size cannot be relabelled.
  const auto recovery = engine.PrepareNativeFrame(0);
  REQUIRE(recovery && recovery->presentation.cards.empty() && recovery->resizes.empty());
  CHECK(engine.native_geometry().Pending().empty());
  const auto recovery_intents = ProjectNativeCardIntents(
      recovery->presentation, {{101, "app"}}, recovery->resizes, 0, false,
      std::nullopt, Mode::kMap, kViewport, 12, 1, 16);
  REQUIRE(recovery_intents && recovery_intents->empty());
  engine.Tick(10); engine.SetViewport({0, 0, 1400, 850}, 20);
  CHECK(engine.native_geometry().Pending().empty());
  REQUIRE(engine.PublishNativeGeometry({1, 2}, {{101, native}}, 1));
  CHECK(engine.native_geometry().Pending().empty()); // Identical tuple is not another retry.
  native.geometry.extent = {300, 200};
  REQUIRE(engine.PublishNativeGeometry({1, 3}, {{101, native}}, 1));
  const auto applied = engine.Project(30);
  REQUIRE(applied.cards.size() == 1 && applied.cards[0].native_body);
  CHECK(applied.cards[0].native_body->logical_extent == Bounds{0, 0, 300, 200});
  const auto* card = FindCard(engine.layout(), 1);
  REQUIRE(card);
  CHECK(card->bounds.width == 300 && card->bounds.height == 200);
}
void NativeDockExtentsReflowWithoutResizingAnotherApp() {
  Layout layout;
  layout.cards = {{1, {100, 100, 500, 600}, {101}},
                  {2, {600, 100, 500, 600}, {102}},
                  {3, {2400, 100, 500, 600}, {103}}};
  layout.map_docks = {{10, 1, 2, Axis::kAcross, 2}};
  layout.active = 1;
  Policy policy; policy.reduced_motion = true; policy.linking_enabled = true;
  CanvasEngine engine(layout, policy); engine.SetViewport(kViewport, 0);
  REQUIRE(engine.TrackNativeWindow(101));
  NativeWindowConstraint native{{true, {600, 700}, {}, {}}, 1};
  REQUIRE(engine.PublishNativeGeometry({1, 0}, {{101, native}}, 1));
  REQUIRE(ValidateLayout(engine.layout(), policy, true, {101}).empty());
  const auto* app = FindCard(engine.layout(), 1);
  const auto* web = FindCard(engine.layout(), 2);
  REQUIRE(app && web);
  CHECK(app->bounds.width == 600 && app->bounds.height == 700);
  CHECK(web->bounds.x == app->bounds.right() && web->bounds.y == app->bounds.y);
  CHECK(web->bounds.height == app->bounds.height);
  CHECK(!engine.NativeWindowNeedsRefit(101) && engine.WindowInputReady(101));

  // Both native leaves keep their actual size. Incompatible cross-axis sizes
  // retain the previous valid dock until unlinking makes a complete fit.
  REQUIRE(engine.TrackNativeWindow(102));
  const NativeWindowConstraint other{{true, {500, 700}, {}, {}}, 1};
  REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, native}, {102, other}}, 1));
  const auto before = engine.layout();
  native.geometry.extent.height = std::nextafter(700., 701.);
  REQUIRE(engine.PublishNativeGeometry({1, 2}, {{101, native}, {102, other}}, 1));
  CHECK(engine.layout() == before); // No tolerance may resize the other app.
  CHECK(engine.NativeWindowNeedsRefit(101));
  native.geometry.extent.height = 800;
  REQUIRE(engine.PublishNativeGeometry({1, 3}, {{101, native}, {102, other}}, 1));
  CHECK(engine.layout() == before);
  CHECK(engine.NativeWindowNeedsRefit(101) && !engine.WindowInputReady(101));
  CHECK(!engine.NativeWindowNeedsRefit(102) && engine.WindowInputReady(102));
  CHECK(ValidateLayout(engine.layout(), policy, true, {101, 102}).empty());
  REQUIRE(engine.ResizeWindowByKeyboard(103, {100, 20}, 10));
  CHECK(engine.NativeWindowNeedsRefit(101)); // Other editing remains usable.
  CHECK(ValidateLayout(engine.layout(), policy, true, {101, 102}).empty());
  auto selected = engine.layout();
  selected.active = 1;
  REQUIRE(engine.ObserveLayout(selected, 15, MotionReason::kSettle));
  engine.Perform(Action::kUnlink, 20);
  CHECK(engine.layout().map_docks.empty());
  CHECK(!engine.NativeWindowNeedsRefit(101) && engine.WindowInputReady(101));
  app = FindCard(engine.layout(), 1);
  REQUIRE(app);
  CHECK(app->bounds.width == 600 && app->bounds.height == 800);
  CHECK(ValidateLayout(engine.layout(), policy, true, {101, 102}).empty());
}
void FractionalNativeDockKeepsExactConvertedExtents() {
  for (Axis axis : {Axis::kAcross, Axis::kDown}) {
    Layout layout;
    layout.cards = {{1, {100, 100, 500, 600}, {101}},
                    {2, axis == Axis::kAcross ? Bounds{600, 100, 500, 600}
                                             : Bounds{100, 700, 500, 600}, {102}}};
    layout.map_docks = {{10, 1, 2, axis, 2}}; layout.active = 1;
    Policy policy; policy.reduced_motion = true; policy.linking_enabled = true;
    CanvasEngine engine(layout, policy); engine.SetViewport(kViewport, 0);
    REQUIRE(engine.TrackNativeWindow(101) && engine.TrackNativeWindow(102));
    const NativeWindowConstraint first{{true, axis == Axis::kAcross ? NativeExtent{321.2, 600}
                                                                 : NativeExtent{600, 321.2}, {}, {}}, .8};
    const NativeWindowConstraint second{{true, axis == Axis::kAcross ? NativeExtent{256.8, 600}
                                                                  : NativeExtent{600, 256.8}, {}, {}}, .8};
    const double e1 = 321.2 * .8, e2 = 256.8 * .8;
    CHECK((e1 + e2) - e2 != e1); // This is the cancellation regression input.
    REQUIRE(engine.PublishNativeGeometry({1, 0}, {{101, first}, {102, second}}, 1));
    CHECK(!engine.NativeWindowNeedsRefit(101) && !engine.NativeWindowNeedsRefit(102));
    const auto* a = FindCard(engine.layout(), 1); const auto* b = FindCard(engine.layout(), 2);
    REQUIRE(a && b);
    if (axis == Axis::kAcross) {
      CHECK(a->bounds.width == e1 && b->bounds.width == e2);
      CHECK(b->bounds.x == a->bounds.x + e1);
    } else {
      CHECK(a->bounds.height == e1 && b->bounds.height == e2);
      CHECK(b->bounds.y == a->bounds.y + e1);
    }
    CHECK(ValidateLayout(engine.layout(), policy, true, {101, 102}).empty());
  }
}
void NativeRefitRetryKeepsHeldResizeAnchor() {
  Layout layout;
  layout.cards = {{1, {100, 100, 500, 600}, {101}}, {2, {600, 100, 500, 600}, {102}},
                  {3, {2200, 100, 500, 400}, {103}}};
  layout.map_docks = {{10, 1, 2, Axis::kAcross, 2}}; layout.active = 3;
  Policy policy; policy.reduced_motion = true; policy.linking_enabled = true;
  CanvasEngine engine(layout, policy); engine.SetViewport(kViewport, 0);
  engine.SetNativeInteractiveResizeSupported(true);
  REQUIRE(engine.TrackNativeWindow(101) && engine.TrackNativeWindow(102) && engine.TrackNativeWindow(103));
  const NativeWindowConstraint a{{true, {500, 700}, {}, {}}, 1};
  const NativeWindowConstraint b{{true, {500, 600}, {}, {}}, 1};
  const NativeWindowConstraint held{{true, {500, 400}, {200, 150}, {900, 800}}, 1};
  REQUIRE(engine.PublishNativeGeometry({1, 0}, {{101, a}, {102, b}, {103, held}}, 1));
  REQUIRE(engine.NativeWindowNeedsRefit(101));
  const auto scene = engine.Project(0);
  const auto card = std::ranges::find(scene.cards, 103, &PresentedCard::window);
  REQUIRE(card != scene.cards.end() && card->native_body);
  const auto grip = card->hits.resize;
  const Point press{grip.x + grip.width / 2, grip.y + grip.height / 2};
  REQUIRE(engine.PointerDown(press, 1, 1, 10));
  REQUIRE(engine.gesture().kind == GestureKind::kMapResize);
  REQUIRE(engine.BeginInteractiveNativeResize(
      103, false, {card->native_body->bounds.x, card->native_body->bounds.y}));
  const auto anchor = engine.gesture().before;
  auto closed = engine.layout();
  PruneLayoutWindow(closed, 102); // Foreign closure through the membership route.
  REQUIRE(engine.ObserveMembership(closed, 40));
  REQUIRE(engine.gesture().kind == GestureKind::kMapResize);
  CHECK(!engine.NativeWindowNeedsRefit(101));
  const auto* peer = FindCard(engine.layout(), 1);
  const auto* held_card = FindCard(engine.layout(), 3);
  const auto* original = FindCard(anchor, 3);
  REQUIRE(peer && held_card && original);
  CHECK(peer->bounds.height == 700);
  CHECK(held_card->bounds == original->bounds);
}
void NativeRefitWaitsForEveryNonResizeGesture() {
  for (const auto kind : {GestureKind::kMapMove, GestureKind::kSelection,
                          GestureKind::kDockDivider, GestureKind::kTileDrag,
                          GestureKind::kDivider, GestureKind::kMapPan}) {
#if defined(HOLODESK_WITH_GTEST)
    SCOPED_TRACE(static_cast<int>(kind));
#endif
    Layout layout;
    layout.cards = {{1, {100, 100, 500, 600}, {101}}, {2, {600, 100, 500, 600}, {102}},
                    {3, {2200, 100, 500, 400}, {103}}, {4, {2700, 100, 500, 400}, {104}}};
    layout.map_docks = {{10, 1, 2, Axis::kAcross, 2}};
    layout.active = 3; layout.next_id = 20;
    Policy policy; policy.reduced_motion = true; policy.linking_enabled = true;
    if (kind == GestureKind::kDockDivider)
      layout.map_docks.push_back({11, 3, 4, Axis::kAcross, 4});
    if (kind == GestureKind::kTileDrag || kind == GestureKind::kDivider) {
      layout.mode = Mode::kMultitask;
      layout.tree = BuildWorkspaceTiles(layout, {3, 4}, kViewport, policy, &layout.next_id);
      REQUIRE(layout.tree);
    }
    CanvasEngine engine(layout, policy); engine.SetViewport(kViewport, 0);
    REQUIRE(engine.TrackNativeWindow(101) && engine.TrackNativeWindow(102));
    const NativeWindowConstraint a{{true, {500, 700}, {}, {}}, 1};
    const NativeWindowConstraint b{{true, {500, 600}, {}, {}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 0}, {{101, a}, {102, b}}, 1));
    REQUIRE(engine.NativeWindowNeedsRefit(101));
    const auto applied_geometry = engine.Present(0).native_geometry;
    const auto shown = engine.Project(0);
    Point press{10, 10};
    if (kind == GestureKind::kMapMove || kind == GestureKind::kTileDrag) {
      const auto card = std::ranges::find(shown.cards, 103, &PresentedCard::window);
      REQUIRE(card != shown.cards.end());
      press = {card->hits.title.x + 10, card->hits.title.y + 10};
    } else if (kind == GestureKind::kDivider || kind == GestureKind::kDockDivider) {
      const auto divider = std::ranges::find_if(shown.dividers, [&](const auto& value) {
        return kind == GestureKind::kDivider || value.node == 11;
      });
      REQUIRE(divider != shown.dividers.end());
      // Stay away from the centered Link control.
      press = {divider->hit.x + divider->hit.width * .2,
               divider->hit.y + divider->hit.height * .2};
    }
    REQUIRE(engine.PointerDown(press, kind == GestureKind::kMapPan ? 2 : 1, 1, 10));
    REQUIRE(engine.gesture().kind == kind);
    if (kind == GestureKind::kMapPan)
      CHECK(engine.Present(10).native_geometry == applied_geometry); // A pan does not invent preferred facts.
    const auto sample_anchor = engine.gesture().before;
    auto closed = engine.layout(); PruneLayoutWindow(closed, 102);
    REQUIRE(engine.ObserveMembership(closed, 20));
    REQUIRE(engine.gesture().kind == kind);
    CHECK(engine.NativeWindowNeedsRefit(101) && !engine.WindowInputReady(101));
    const auto* queued = FindCard(engine.layout(), 1);
    const auto* cancel_peer = FindCard(engine.gesture().committed_before, 1);
    const auto* sample_peer = FindCard(engine.gesture().before, 1);
    const auto* original = FindCard(sample_anchor, 1);
    REQUIRE(queued && cancel_peer && sample_peer && original);
    CHECK(queued->bounds.height == 600 && cancel_peer->bounds == original->bounds &&
          sample_peer->bounds == original->bounds);
    CHECK(engine.native_geometry().Pending().empty());
    const auto pending = engine;
    for (bool commit : {false, true}) {
      auto finished = pending;
      if (commit) finished.PointerUp(press, kind == GestureKind::kMapPan ? 2 : 1, 30);
      else finished.Cancel(30);
      const auto* fitted = FindCard(finished.layout(), 1);
      REQUIRE(fitted);
      CHECK(fitted->bounds.height == 700 && !finished.NativeWindowNeedsRefit(101));
      CHECK(finished.WindowInputReady(101) && finished.native_geometry().Pending().empty());
    }
  }
}
void NativeRefitPreservesHeldResizeUndo() {
  const auto same_web_bounds = [](Bounds a, Bounds b) {
    return std::abs(a.x - b.x) < 1e-7 && std::abs(a.y - b.y) < 1e-7 &&
           std::abs(a.width - b.width) < 1e-7 && std::abs(a.height - b.height) < 1e-7;
  };
  for (bool docked : {false, true}) {
    for (bool sample_after_refit : {false, true}) {
#if defined(HOLODESK_WITH_GTEST)
      SCOPED_TRACE(testing::Message() << "docked=" << docked << " sample_after_refit=" << sample_after_refit);
#endif
      Layout layout;
      layout.cards = {{1, {100, 100, 500, 600}, {101}}, {2, {600, 100, 500, 600}, {102}},
                      {3, {1600, 100, 600, 600}, {103}},
                      {4, {docked ? 2200. : 2240., 100, 600, 600}, {104}},
                      {5, {docked ? 2840. : 2880., 100, 600, 600}, {105}}};
      layout.map_docks = {{10, 1, 2, Axis::kAcross, 2}};
      if (docked) layout.map_docks.push_back({11, 3, 4, Axis::kAcross, 4});
      layout.active = 3; layout.next_id = 20;
      Policy policy; policy.reduced_motion = true; policy.linking_enabled = true;
      CanvasEngine engine(layout, policy); engine.SetViewport(kViewport, 0);
      REQUIRE(engine.TrackNativeWindow(101) && engine.TrackNativeWindow(102));
      const NativeWindowConstraint a{{true, {500, 700}, {}, {}}, 1};
      const NativeWindowConstraint b{{true, {500, 600}, {}, {}}, 1};
      REQUIRE(engine.PublishNativeGeometry({1, 0}, {{101, a}, {102, b}}, 1));
      REQUIRE(engine.NativeWindowNeedsRefit(101));
      const auto original = engine.layout();
      const auto shown = engine.Project(0);
      const auto card = std::ranges::find(shown.cards, 103, &PresentedCard::window);
      REQUIRE(card != shown.cards.end());
      const auto grip = card->hits.resize;
      const Point press{grip.x + grip.width / 2, grip.y + grip.height / 2};
      REQUIRE(engine.PointerDown(press, 1, 1, 10));
      REQUIRE(engine.gesture().kind == GestureKind::kMapResize);
      const Point moved{press.x + 80, press.y + 20};
      engine.PointerMove(moved, 20);
      const auto* edited = FindCard(engine.layout(), 3);
      const auto* start = FindCard(original, 3);
      const auto* neighbour = FindCard(engine.layout(), 4);
      const auto* original_neighbour = FindCard(original, 4);
      REQUIRE(edited && start && neighbour && original_neighbour);
      REQUIRE(edited->bounds != start->bounds && neighbour->bounds != original_neighbour->bounds);
      const auto* pushed = FindCard(engine.layout(), 5);
      const auto* original_pushed = FindCard(original, 5);
      REQUIRE(pushed && original_pushed);
      REQUIRE(pushed->bounds != original_pushed->bounds);
      auto closed = engine.layout(); PruneLayoutWindow(closed, 102);
      REQUIRE(engine.ObserveMembership(closed, 30));
      REQUIRE(engine.gesture().kind == GestureKind::kMapResize && !engine.NativeWindowNeedsRefit(101));
      for (const auto* baseline : {&engine.gesture().before, &engine.gesture().committed_before}) {
        const auto* peer = FindCard(*baseline, 1);
        REQUIRE(peer);
        CHECK(peer->bounds.height == 700);
        for (Id id : {Id{3}, Id{4}, Id{5}}) {
          const auto* anchored = FindCard(*baseline, id);
          const auto* pre_gesture = FindCard(original, id);
          REQUIRE(anchored && pre_gesture);
          CHECK(same_web_bounds(anchored->bounds, pre_gesture->bounds));
        }
      }
      if (sample_after_refit) {
        engine.PointerMove({moved.x + 10, moved.y}, 40);
        const auto* peer = FindCard(engine.layout(), 1);
        REQUIRE(peer);
        CHECK(peer->bounds.height == 700);
        CHECK(engine.native_geometry().Pending().empty());
      }
      engine.Cancel(50);
      for (Id id : {Id{3}, Id{4}, Id{5}}) {
        const auto* restored = FindCard(engine.layout(), id);
        const auto* pre_gesture = FindCard(original, id);
        REQUIRE(restored && pre_gesture);
        CHECK(same_web_bounds(restored->bounds, pre_gesture->bounds));
      }
      const auto* peer = FindCard(engine.layout(), 1);
      REQUIRE(peer);
      CHECK(peer->bounds.height == 700 && engine.native_geometry().Pending().empty());
    }
  }
}
void TouchingPushFinishesBeforeDeferredNativeFit() {
  for (bool docked : {false, true}) {
    for (bool commit : {false, true}) {
#if defined(HOLODESK_WITH_GTEST)
      SCOPED_TRACE(testing::Message() << "docked=" << docked << " commit=" << commit);
#endif
      Layout layout;
      layout.cards = {{1, {100, 100, 500, 600}, {101}},
                      {3, {1600, 100, 600, 600}, {103}},
                      {4, {docked ? 2200. : 2240., 100, 600, 600}, {104}},
                      {5, {docked ? 2840. : 2880., 100, 600, 600}, {105}}};
      if (docked) layout.map_docks = {{11, 3, 4, Axis::kAcross, 4}};
      layout.active = 3; layout.next_id = 20;
      Policy policy; policy.reduced_motion = true; policy.linking_enabled = true;
      CanvasEngine engine(layout, policy); engine.SetViewport(kViewport, 0);
      REQUIRE(engine.TrackNativeWindow(101));
      NativeWindowConstraint native{{true, {500, 600}, {}, {}}, 1};
      REQUIRE(engine.PublishNativeGeometry({1, 0}, {{101, native}}, 1));
      const auto original = engine.layout();
      const auto shown = engine.Project(0);
      const auto card = std::ranges::find(shown.cards, 103, &PresentedCard::window);
      REQUIRE(card != shown.cards.end());
      const Point press{card->hits.title.x + 10, card->hits.title.y + 10};
      REQUIRE(engine.PointerDown(press, 1, 1, 10));
      REQUIRE(engine.gesture().kind == GestureKind::kMapMove);
      const auto anchors = engine.gesture();
      const Point moved{press.x + 80, press.y};
      engine.PointerMove(moved, 20); // Keep the normal zero-gap touching push.
      const auto pushed = engine.layout();
      const auto* active = FindCard(pushed, docked ? 4 : 3);
      const auto* neighbour = FindCard(pushed, docked ? 5 : 4);
      const auto* last = FindCard(pushed, 5);
      const auto* original_last = FindCard(original, 5);
      REQUIRE(active && neighbour && last && original_last);
      REQUIRE(std::abs(active->bounds.right() - neighbour->bounds.x) < 1e-7);
      REQUIRE(last->bounds != original_last->bounds);
      auto expected = engine;
      native.geometry.extent.height = 700;
      REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, native}}, 1));
      CHECK(engine.layout() == pushed);
      CHECK(engine.gesture().before == anchors.before &&
            engine.gesture().committed_before == anchors.committed_before);
      CHECK(!engine.NativeWindowNeedsRefit(101) && engine.WindowInputReady(101));
      CHECK(engine.native_geometry().Pending().empty());
      const auto pending_scene = engine.Project(25);
      const auto peer = std::ranges::find(pending_scene.cards, Id{101}, &PresentedCard::window);
      REQUIRE(peer != pending_scene.cards.end() && peer->native_body);
      // The gesture leaves this peer untouched, so its body already shows the
      // app's applied size even though the authored layout waits for release.
      CHECK(peer->native_body->logical_extent.height == native.geometry.extent.height);
      // The reference deliberately receives the observation only after the
      // normal gesture end. The queued path must have exactly the same order.
      if (commit) {
        expected.PointerUp(moved, 1, 30);
        engine.PointerUp(moved, 1, 30);
      } else {
        expected.Cancel(30);
        engine.Cancel(30);
      }
      REQUIRE(expected.PublishNativeGeometry({1, 1}, {{101, native}}, 1));
      CHECK(engine.layout() == expected.layout());
      if (!commit)
        for (Id id : {Id{3}, Id{4}, Id{5}}) {
          const auto* restored = FindCard(engine.layout(), id);
          const auto* before = FindCard(original, id);
          REQUIRE(restored && before);
          CHECK(restored->bounds == before->bounds); // Exact undo, no half-gutter residue.
        }
      const auto* fitted = FindCard(engine.layout(), 1);
      REQUIRE(fitted);
      CHECK(fitted->bounds.height == 700 && !engine.NativeWindowNeedsRefit(101));
      CHECK(engine.WindowInputReady(101) && engine.native_geometry().Pending().empty());
    }
  }
}
void DockPartnerObservationWaitsForDividerEnd() {
  for (bool commit : {false, true}) {
#if defined(HOLODESK_WITH_GTEST)
    SCOPED_TRACE(commit);
#endif
    Layout layout;
    layout.cards = {{3, {100, 100, 600, 600}, {103}},
                    {4, {700, 100, 600, 600}, {104}},
                    {5, {1800, 100, 500, 600}, {105}}};
    layout.map_docks = {{11, 3, 4, Axis::kAcross, 4}};
    layout.active = 3; layout.next_id = 20;
    Policy policy; policy.reduced_motion = true; policy.linking_enabled = true;
    CanvasEngine engine(layout, policy); engine.SetViewport(kViewport, 0);
    REQUIRE(engine.TrackNativeWindow(104));
    NativeWindowConstraint native{{true, {600, 600}, {600, 600}, {600, 600}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 0}, {{104, native}}, 1));
    const auto shown = engine.Project(0);
    const auto divider = std::ranges::find(shown.dividers, Id{11}, &Divider::node);
    REQUIRE(divider != shown.dividers.end());
    const Point press{divider->hit.x + divider->hit.width / 2,
                      divider->hit.y + divider->hit.height * .7};
    REQUIRE(engine.PointerDown(press, 1, 1, 10));
    REQUIRE(engine.gesture().kind == GestureKind::kDockDivider);
    const auto anchors = engine.gesture();
    Point moved{press.x + 30, press.y};
    engine.PointerMove(moved, 20);
    REQUIRE(engine.layout().cards != anchors.before.cards);
    CHECK(engine.native_geometry().Pending().empty()); // Fixed app never receives the draft size.
    auto expected = engine;
    const auto draft = engine.layout();
    native.geometry.extent = native.geometry.minimum = native.geometry.maximum = {650, 700};
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{104, native}}, 1));
    CHECK(engine.layout() == draft && !engine.NativeWindowNeedsRefit(104));
    CHECK(engine.WindowInputReady(104) && engine.native_geometry().Pending().empty());
    moved.x += 10;
    expected.PointerMove(moved, 25);
    engine.PointerMove(moved, 25);
    CHECK(engine.layout() == expected.layout()); // Same untouched divider replay anchor.
    CHECK(engine.gesture().before == anchors.before &&
          engine.gesture().committed_before == anchors.committed_before);
    CHECK(!engine.NativeWindowNeedsRefit(104) && engine.native_geometry().Pending().empty());
    const auto prepared = engine.PrepareNativeFrame(25);
    REQUIRE(prepared);
    CHECK(prepared->resizes.empty());
    CHECK(std::ranges::any_of(prepared->presentation.cards, [](const auto& pane) {
      return pane.window == 104 && pane.native_body.has_value();
    }));
    if (commit) {
      expected.PointerUp(moved, 1, 30);
      engine.PointerUp(moved, 1, 30);
    } else {
      expected.Cancel(30);
      engine.Cancel(30);
    }
    REQUIRE(expected.PublishNativeGeometry({1, 1}, {{104, native}}, 1));
    CHECK(engine.layout() == expected.layout());
    const auto* fitted = FindCard(engine.layout(), 4);
    REQUIRE(fitted);
    CHECK(fitted->bounds.width == 650 && fitted->bounds.height == 700);
    CHECK(!engine.NativeWindowNeedsRefit(104) && engine.WindowInputReady(104));
    CHECK(engine.native_geometry().Pending().empty());
  }
}
void UnchangedNativeDockPartnerKeepsDividerIntent() {
  for (bool unrelated_changes : {false, true}) {
#if defined(HOLODESK_WITH_GTEST)
    SCOPED_TRACE(unrelated_changes);
#endif
    Layout layout;
    layout.cards = {{3, {100, 100, 600, 600}, {103}},
                    {4, {700, 100, 600, 600}, {104}},
                    {5, {1800, 100, 500, 600}, {105}}};
    layout.map_docks = {{11, 3, 4, Axis::kAcross, 4}};
    layout.active = 3; layout.next_id = 20;
    Policy policy; policy.reduced_motion = true; policy.linking_enabled = true;
    CanvasEngine engine(layout, policy); engine.SetViewport(kViewport, 0);
    REQUIRE(engine.TrackNativeWindow(104) && engine.TrackNativeWindow(105));
    const NativeWindowConstraint partner{{true, {600, 600}, {300, 300}, {900, 900}}, 1};
    NativeWindowConstraint other{{true, {500, 600}, {}, {}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 0}, {{104, partner}, {105, other}}, 1));
    const auto shown = engine.Project(0);
    const auto divider = std::ranges::find(shown.dividers, Id{11}, &Divider::node);
    REQUIRE(divider != shown.dividers.end());
    const Point press{divider->hit.x + divider->hit.width / 2,
                      divider->hit.y + divider->hit.height * .7};
    REQUIRE(engine.PointerDown(press, 1, 1, 10));
    REQUIRE(engine.gesture().kind == GestureKind::kDockDivider);
    const Point moved{press.x + 30 * MapScale(engine.viewport()), press.y};
    engine.PointerMove(moved, 20); // Leading web pane grows; the native preference is 570.
    const auto draft = engine.layout();
    const auto* requested = FindCard(draft, 4);
    REQUIRE(requested);
    CHECK(std::abs(requested->bounds.width - 570) < 1e-7);
    REQUIRE(engine.native_geometry().Pending().size() == 1);
    if (unrelated_changes) other.geometry.extent.height = 700;
    auto dispatched = engine;
    const auto sent = dispatched.PrepareNativeFrame(20);
    REQUIRE(sent && sent->resizes.size() == 1 &&
            dispatched.ConsumeNativeResizeIntent(104, sent->resizes[0].sequence));
    REQUIRE(dispatched.PublishNativeGeometry({1, 1}, {{104, partner}, {105, other}}, 1));
    CHECK(dispatched.native_geometry().Pending().empty()); // Never replay a dispatched request.
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{104, partner}, {105, other}}, 1));
    CHECK(engine.layout() == draft);
    CHECK(!engine.NativeWindowNeedsRefit(104) && engine.WindowInputReady(104));
    CHECK(!engine.NativeWindowNeedsRefit(105) && engine.WindowInputReady(105));
    const auto live = engine.Project(25);
    CHECK(std::ranges::any_of(live.cards, [](const auto& pane) {
      return pane.window == 104 && pane.native_body.has_value();
    }));
    const auto renewed = engine.native_geometry().Pending();
    REQUIRE(renewed.size() == 1);
    CHECK(renewed[0].window == 104 && renewed[0].epoch == NativeGeometryEpoch{1, 1});
    CHECK(std::abs(renewed[0].resize.requested.width - 570) < 1e-7);
    engine.PointerUp(moved, 1, 30);
    const auto* committed = FindCard(engine.layout(), 4);
    const auto* fitted_other = FindCard(engine.layout(), 5);
    REQUIRE(committed && fitted_other);
    CHECK(std::abs(committed->bounds.width - 570) < 1e-7);
    CHECK(fitted_other->bounds.height == (unrelated_changes ? 700 : 600));
    CHECK(!engine.NativeWindowNeedsRefit(104) && !engine.NativeWindowNeedsRefit(105));
    const auto pending = engine.native_geometry().Pending();
    REQUIRE(pending.size() == 1);
    CHECK(pending[0].window == 104 && pending[0].epoch == NativeGeometryEpoch{1, 1});
    CHECK(std::abs(pending[0].resize.requested.width - 570) < 1e-7);
  }
}
void NativePartnerAppliesSampleWhileDividerKeepsMoving() {
  Layout layout;
  layout.cards = {{3, {100, 100, 600, 600}, {103}}, {4, {700, 100, 600, 600}, {104}},
                  {5, {1800, 100, 500, 600}, {105}}};
  layout.map_docks = {{11, 3, 4, Axis::kAcross, 4}};
  layout.active = 3; layout.next_id = 20;
  Policy policy; policy.reduced_motion = true; policy.linking_enabled = true;
  CanvasEngine engine(layout, policy); engine.SetViewport(kViewport, 0);
  REQUIRE(engine.TrackNativeWindow(104) && engine.TrackNativeWindow(105));
  NativeWindowConstraint native{{true, {600, 600}, {300, 300}, {900, 900}}, 1};
  NativeWindowConstraint other{{true, {500, 600}, {}, {}}, 1};
  REQUIRE(engine.PublishNativeGeometry({1, 0}, {{104, native}, {105, other}}, 1));
  const auto shown = engine.Project(0);
  const auto divider = std::ranges::find(shown.dividers, Id{11}, &Divider::node);
  REQUIRE(divider != shown.dividers.end());
  const Point press{divider->hit.x + divider->hit.width / 2,
                    divider->hit.y + divider->hit.height * .7};
  REQUIRE(engine.PointerDown(press, 1, 1, 10));
  REQUIRE(engine.gesture().kind == GestureKind::kDockDivider);
  const Point first{press.x + 10 * MapScale(engine.viewport()), press.y};
  // Cross the normal screen-space drag threshold, then coalesce to the first
  // sent sample (590). Ten world units alone would still be below threshold.
  engine.PointerMove({press.x + 30 * MapScale(engine.viewport()), press.y}, 15);
  engine.PointerMove(first, 20);
  const auto first_frame = engine.PrepareNativeFrame(20);
  REQUIRE(first_frame && first_frame->resizes.size() == 1);
  CHECK(std::abs(first_frame->resizes[0].resize.requested.width - 590) < 1e-7);
  REQUIRE(engine.ConsumeNativeResizeIntent(104, first_frame->resizes[0].sequence));
  native.geometry.extent = first_frame->resizes[0].resize.requested;
  REQUIRE(engine.PublishNativeGeometry({1, 1}, {{104, native}, {105, other}}, 1)); // App applies this sample.
  CHECK(!engine.NativeWindowNeedsRefit(104) && engine.WindowInputReady(104));
  auto unavailable = engine;
  const NativeWindowConstraint missing{{}, 1};
  REQUIRE(unavailable.PublishNativeGeometry({1, 2}, {{104, missing}, {105, other}}, 1));
  CHECK(!unavailable.WindowInputReady(104)); // availability overrides stale gesture geometry.
  const Point final{press.x + 30 * MapScale(engine.viewport()), press.y};
  engine.PointerMove(final, 30);
  const auto draft = engine.Project(30);
  const auto app = std::ranges::find(draft.cards, Id{104}, &PresentedCard::window);
  REQUIRE(app != draft.cards.end() && app->native_body && app->interactive);
  CHECK(std::abs(app->native_body->logical_extent.width - 570) < 1e-7);
  CHECK(engine.native_geometry().Constraint(104) == native); // Draft drawing never authors observations.
  CHECK(!engine.ObservePresentationReceipt(engine.Present(30), 1));
  for (bool scale_change : {false, true}) {
    auto updated = engine;
    auto current = native;
    if (scale_change) current.logical_to_world = .8;
    else { current.geometry.minimum.width = 1000; current.geometry.maximum.width = 1200; }
    REQUIRE(updated.PublishNativeGeometry({1, 2}, {{104, current}, {105, other}}, 1));
    const auto request = updated.PrepareNativeFrame(30);
    REQUIRE(request && request->resizes.size() == 1 && request->frame.native_geometry);
    const auto value = request->frame.native_geometry->observations.find(104);
    REQUIRE(value != request->frame.native_geometry->observations.end());
    CHECK(value->second.logical_to_world == current.logical_to_world);
    CHECK(value->second.geometry.minimum == current.geometry.minimum);
    CHECK(value->second.geometry.maximum == current.geometry.maximum);
    CHECK(NativeExtentWithinLimits(current.geometry, request->resizes[0].resize.requested));
    const auto view = std::ranges::find(request->presentation.cards, Id{104}, &PresentedCard::window);
    REQUIRE(view != request->presentation.cards.end() && view->native_body);
    CHECK(view->native_body->logical_extent.width == request->resizes[0].resize.requested.width);
  }
  auto cancelled = engine;
  cancelled.Cancel(35);
  const auto* restored = FindCard(cancelled.layout(), 4);
  REQUIRE(restored);
  CHECK(restored->bounds.width == native.geometry.extent.width);
  CHECK(cancelled.native_geometry().Pending().empty()); // The abandoned 570 intent is not sent.
  auto sent_before_release = engine;
  const auto final_frame = sent_before_release.PrepareNativeFrame(30);
  REQUIRE(final_frame && final_frame->resizes.size() == 1);
  REQUIRE(sent_before_release.ConsumeNativeResizeIntent(
      104, final_frame->resizes[0].sequence));
  sent_before_release.PointerUp(final, 1, 40);
  const auto* sent_drop = FindCard(sent_before_release.layout(), 4);
  REQUIRE(sent_drop);
  CHECK(std::abs(sent_drop->bounds.width - 570) < 1e-7); // A sent final intent must survive fitting too.
  CHECK(sent_before_release.native_geometry().Pending().empty());
  REQUIRE(sent_before_release.PublishNativeGeometry({1, 2}, {{104, native}, {105, other}}, 1));
  const auto* refused = FindCard(sent_before_release.layout(), 4);
  REQUIRE(refused);
  CHECK(refused->bounds.width == native.geometry.extent.width); // App stays at 590: adopt it on idle publish.
  CHECK(sent_before_release.native_geometry().Pending().empty());
  engine.PointerUp(final, 1, 40);
  const auto pending = engine.native_geometry().Pending();
  REQUIRE(pending.size() == 1);
  CHECK(pending[0].window == 104 && std::abs(pending[0].resize.requested.width - 570) < 1e-7);
  const auto* committed = FindCard(engine.layout(), 4);
  REQUIRE(committed);
  CHECK(std::abs(committed->bounds.width - 570) < 1e-7);
  // An unrelated idle publication before the request frame must
  // preserve both the drop and its new-configuration unsent request.
  other.geometry.extent.height = 700;
  REQUIRE(engine.PublishNativeGeometry({1, 2}, {{104, native}, {105, other}}, 1));
  const auto* kept = FindCard(engine.layout(), 4);
  REQUIRE(kept);
  CHECK(std::abs(kept->bounds.width - 570) < 1e-7);
  const auto request = engine.PrepareNativeFrame(50);
  REQUIRE(request && request->resizes.size() == 1);
  CHECK(request->resizes[0].epoch == NativeGeometryEpoch{1, 2});
  CHECK(std::abs(request->resizes[0].resize.requested.width - 570) < 1e-7);
  REQUIRE(engine.ConsumeNativeResizeIntent(104, request->resizes[0].sequence));
  CHECK(engine.native_geometry().Pending().empty());
}
void IdlePublicationKeepsProjectionRequests() {
  for (auto action : {Action::kFocus, Action::kTileAll}) {
#if defined(HOLODESK_WITH_GTEST)
    SCOPED_TRACE(static_cast<int>(action));
#endif
    Layout layout;
    layout.cards = {{1, {100, 100, 640, 400}, {101}}, {2, {1600, 100, 400, 600}, {102}}};
    layout.active = 1;
    Policy policy; policy.reduced_motion = true;
    CanvasEngine engine(layout, policy); engine.SetViewport(kViewport, 0);
    REQUIRE(engine.TrackNativeWindow(101) && engine.TrackNativeWindow(102));
    const NativeWindowConstraint active{{true, {320, 200}, {200, 150}, {600, 400}}, 2};
    NativeWindowConstraint other{{true, {400, 600}, {400, 600}, {400, 600}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 0}, {{101, active}, {102, other}}, 1));
    engine.Perform(action, 10);
    const auto pending = engine.native_geometry().Pending();
    REQUIRE(pending.size() == 1 && pending[0].window == 101);
    const auto desired = pending[0].resize.requested;
    const auto* before = FindCard(engine.layout(), 1);
    REQUIRE(before);
    const auto bounds = before->bounds;
    other.geometry.extent.height = other.geometry.minimum.height = other.geometry.maximum.height = 650;
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, active}, {102, other}}, 1));
    const auto* after = FindCard(engine.layout(), 1);
    REQUIRE(after);
    CHECK(after->bounds == bounds);
    const auto kept = engine.native_geometry().Pending();
    REQUIRE(kept.size() == 1 && kept[0].window == 101);
    CHECK(kept[0].epoch == NativeGeometryEpoch{1, 1} && kept[0].resize.requested == desired);
    const auto request = engine.PrepareNativeFrame(20);
    REQUIRE(request && request->resizes.size() == 1);
    CHECK(request->resizes[0].resize.requested == desired);
    REQUIRE(engine.ConsumeNativeResizeIntent(101, request->resizes[0].sequence));
    CHECK(engine.native_geometry().Pending().empty());
  }
}
void LateAppliedSampleDoesNotReplaceUnsentDrop() {
  Layout layout;
  layout.cards = {{3, {100, 100, 600, 600}, {103}}, {4, {700, 100, 600, 600}, {104}}};
  layout.map_docks = {{11, 3, 4, Axis::kAcross, 4}}; layout.active = 3; layout.next_id = 20;
  Policy policy; policy.reduced_motion = true; policy.linking_enabled = true;
  CanvasEngine engine(layout, policy); engine.SetViewport(kViewport, 0);
  REQUIRE(engine.TrackNativeWindow(104));
  NativeWindowConstraint native{{true, {600, 600}, {300, 300}, {900, 900}}, 1};
  REQUIRE(engine.PublishNativeGeometry({1, 0}, {{104, native}}, 1));
  const auto shown = engine.Project(0);
  const auto divider = std::ranges::find(shown.dividers, Id{11}, &Divider::node);
  REQUIRE(divider != shown.dividers.end());
  const Point press{divider->hit.x + divider->hit.width / 2,
                    divider->hit.y + divider->hit.height * .7};
  REQUIRE(engine.PointerDown(press, 1, 1, 10));
  REQUIRE(engine.gesture().kind == GestureKind::kDockDivider);
  const Point final{press.x + 30 * MapScale(engine.viewport()), press.y};
  engine.PointerMove(final, 15); // Cross the default threshold before the first sent sample.
  engine.PointerMove({press.x + 10 * MapScale(engine.viewport()), press.y}, 20);
  const auto first = engine.PrepareNativeFrame(20);
  REQUIRE(first && first->resizes.size() == 1);
  CHECK(std::abs(first->resizes[0].resize.requested.width - 590) < 1e-7);
  REQUIRE(engine.ConsumeNativeResizeIntent(104, first->resizes[0].sequence));
  native.geometry.extent = first->resizes[0].resize.requested; // Its observation is delayed.
  engine.PointerMove(final, 30);
  engine.PointerUp(final, 1, 40);
  const auto drop = engine.native_geometry().Pending();
  REQUIRE(drop.size() == 1);
  CHECK(std::abs(drop[0].resize.requested.width - 570) < 1e-7);
  REQUIRE(engine.PublishNativeGeometry({1, 1}, {{104, native}}, 1)); // Late 590 after PointerUp.
  const auto* kept = FindCard(engine.layout(), 4);
  REQUIRE(kept);
  CHECK(std::abs(kept->bounds.width - 570) < 1e-7);
  const auto pending = engine.native_geometry().Pending();
  REQUIRE(pending.size() == 1);
  CHECK(pending[0].window == 104 && pending[0].epoch == NativeGeometryEpoch{1, 1});
  CHECK(std::abs(pending[0].resize.requested.width - 570) < 1e-7);
  const auto request = engine.PrepareNativeFrame(50);
  REQUIRE(request && request->resizes.size() == 1);
  CHECK(std::abs(request->resizes[0].resize.requested.width - 570) < 1e-7);
  REQUIRE(engine.ConsumeNativeResizeIntent(104, request->resizes[0].sequence));
}
void NeighbourObservationRetriesHiddenNativeFit() {
  for (bool bind : {false, true}) {
#if defined(HOLODESK_WITH_GTEST)
    SCOPED_TRACE(bind);
#endif
    Layout layout;
    layout.cards = {{1, {100, 100, 500, 600}, {101}}, {2, {600, 100, 500, 600}, {102}}};
    layout.map_docks = {{10, 1, 2, Axis::kAcross, 2}}; layout.active = 1;
    Policy policy; policy.reduced_motion = true; policy.linking_enabled = true;
    CanvasEngine engine(layout, policy); engine.SetViewport(kViewport, 0);
    REQUIRE(engine.TrackNativeWindow(101) && engine.TrackNativeWindow(102));
    const NativeWindowConstraint first{{true, {500, 700}, {}, {}}, 1};
    NativeWindowConstraint neighbour{{true, {500, 600}, {}, {}}, 1};
    std::map<Id, NativeWindowConstraint> initial{{101, first}};
    if (!bind) initial.emplace(102, neighbour);
    REQUIRE(engine.PublishNativeGeometry({1, 0}, initial, 1));
    REQUIRE(engine.NativeWindowNeedsRefit(101) && !engine.WindowInputReady(101));
    neighbour.geometry.extent.height = 700;
    if (bind) REQUIRE(engine.BindNativeGeometry({1, 0}, 102, neighbour));
    else REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, first}, {102, neighbour}}, 1));
    const auto* a = FindCard(engine.layout(), 1); const auto* b = FindCard(engine.layout(), 2);
    REQUIRE(a && b);
    CHECK(a->bounds.height == 700 && b->bounds.height == 700);
    CHECK(!engine.NativeWindowNeedsRefit(101) && !engine.NativeWindowNeedsRefit(102));
    CHECK(engine.WindowInputReady(101) && engine.WindowInputReady(102));
    CHECK(engine.native_geometry().Pending().empty());
  }
}
void FractionalPanAndUneditedSnapKeepPublishedGeometry() {
  Layout layout; layout.cards = {{1, {100, 100, 500, 600}, {101}}}; layout.active = 1;
  Policy policy; policy.reduced_motion = true;
  CanvasEngine engine(layout, policy); engine.SetViewport(kViewport, 0);
  REQUIRE(engine.TrackNativeWindow(101));
  NativeWindowConstraint native{{true, {321.2, 201.3}, {}, {}}, .8};
  CHECK((native.geometry.extent.width * .8) / .8 != native.geometry.extent.width);
  REQUIRE(engine.PublishNativeGeometry({1, 0}, {{101, native}}, 1));
  const auto applied = engine.Present(0).native_geometry;
  REQUIRE(applied);
  REQUIRE(engine.PointerDown({500, 500}, 2, 1, 10));
  REQUIRE(engine.gesture().kind == GestureKind::kMapPan);
  engine.PointerMove({540, 500}, 20);
  CHECK(engine.Present(20).native_geometry == applied);
  CHECK(engine.native_geometry().Pending().empty());
  native.geometry.extent.width = 321.25; // App snaps independently; this window was not size-edited.
  REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, native}}, 1));
  const auto frame = engine.Present(30);
  REQUIRE(frame.native_geometry);
  const auto observed = frame.native_geometry->observations.find(101);
  REQUIRE(observed != frame.native_geometry->observations.end());
  CHECK(observed->second == native);
  CHECK(engine.Present(31).native_geometry == frame.native_geometry);
  const auto shown = engine.ProjectFrame(frame);
  const auto app = std::ranges::find(shown.cards, Id{101}, &PresentedCard::window);
  REQUIRE(app != shown.cards.end() && app->native_body);
  CHECK(app->native_body->logical_extent.width == 321.25);
  CHECK(engine.WindowInputReady(101));
}
void RequestFrameRetainsOtherPreferredExtents() {
  Layout layout;
  layout.cards = {{1, {100, 100, 500, 600}, {101}}, {2, {1600, 100, 500, 600}, {102}}};
  layout.active = 1;
  Policy policy; policy.reduced_motion = true;
  CanvasEngine engine(layout, policy); engine.SetViewport(kViewport, 0);
  REQUIRE(engine.TrackNativeWindow(101) && engine.TrackNativeWindow(102));
  const NativeWindowConstraint native{{true, {500, 600}, {200, 150}, {2000, 1000}}, 1};
  REQUIRE(engine.PublishNativeGeometry({1, 0}, {{101, native}, {102, native}}, 1));
  engine.Perform(Action::kTileAll, 10);
  const auto shown = engine.Project(10);
  REQUIRE(!shown.dividers.empty());
  const auto divider = shown.dividers.front();
  const Point press{divider.hit.x + divider.hit.width * .2, divider.hit.y + divider.hit.height * .2};
  REQUIRE(engine.PointerDown(press, 1, 1, 20));
  REQUIRE(engine.gesture().kind == GestureKind::kDivider);
  Point moved = press;
  if (divider.axis == Axis::kAcross) moved.x += 40;
  else moved.y += 40;
  engine.PointerMove(moved, 30);
  const auto pending = engine.native_geometry().Pending();
  REQUIRE(pending.size() == 2);
  const Id sent_window = pending[0].window;
  REQUIRE(engine.ConsumeNativeResizeIntent(sent_window, pending[0].sequence));
  const auto draft = engine.Project(30);
  const auto before = std::ranges::find(draft.cards, sent_window, &PresentedCard::window);
  REQUIRE(before != draft.cards.end() && before->native_body);
  const auto requested = engine.PrepareNativeFrame(30);
  REQUIRE(requested && requested->resizes.size() == 1);
  CHECK(requested->resizes[0].window != sent_window);
  const auto after = std::ranges::find(requested->presentation.cards, sent_window, &PresentedCard::window);
  REQUIRE(after != requested->presentation.cards.end() && after->native_body);
  CHECK(after->native_body->logical_extent == before->native_body->logical_extent);
  CHECK(after->native_body->bounds == before->native_body->bounds);
}
void DeferredNativeRefitLifecycleEnds() {
  enum class End { kCloseHeld, kCloseObserved, kEndSession, kDeactivate };
  for (auto end : {End::kCloseHeld, End::kCloseObserved, End::kEndSession, End::kDeactivate}) {
#if defined(HOLODESK_WITH_GTEST)
    SCOPED_TRACE(static_cast<int>(end));
#endif
    Layout layout;
    layout.cards = {{1, {100, 100, 500, 600}, {101}}, {3, {1600, 100, 600, 600}, {103}}};
    layout.active = 3;
    Policy policy; policy.reduced_motion = true; policy.linking_enabled = true;
    CanvasEngine engine(layout, policy); engine.SetViewport(kViewport, 0);
    REQUIRE(engine.TrackNativeWindow(101));
    NativeWindowConstraint native{{true, {500, 600}, {}, {}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 0}, {{101, native}}, 1));
    const auto shown = engine.Project(0);
    const auto card = std::ranges::find(shown.cards, 103, &PresentedCard::window);
    REQUIRE(card != shown.cards.end());
    const Point press{card->hits.title.x + 10, card->hits.title.y + 10};
    REQUIRE(engine.PointerDown(press, 1, 1, 10));
    REQUIRE(engine.gesture().kind == GestureKind::kMapMove);
    native.geometry.extent.height = 700;
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, native}}, 1));
    REQUIRE(!engine.NativeWindowNeedsRefit(101) && engine.WindowInputReady(101));
    if (end == End::kCloseHeld) engine.ClosedWindow(103, true, 20);
    else if (end == End::kCloseObserved) engine.ClosedWindow(101, true, 20);
    else if (end == End::kDeactivate) engine.Deactivate(20);
    else {
      engine.EndNativeGeometry();
      CHECK(!engine.native_geometry().Constraint(101));
      engine.PointerUp(press, 1, 20); // Ending the old gesture cannot revive discarded observations.
    }
    CHECK(engine.gesture().kind == GestureKind::kIdle);
    CHECK(!engine.NativeWindowNeedsRefit(101) && engine.native_geometry().Pending().empty());
    if (end == End::kCloseObserved) {
      CHECK(!WindowCard(engine.layout(), 101) && !engine.native_geometry().IsNative(101));
    } else {
      const auto* app = WindowCard(engine.layout(), 101);
      REQUIRE(app);
      CHECK(app->bounds.height == (end == End::kEndSession ? 600 : 700));
      CHECK(engine.WindowInputReady(101) == (end != End::kEndSession));
    }
    if (end == End::kCloseHeld) CHECK(!WindowCard(engine.layout(), 103));
  }
}
void TickDockJoinFinishesDeferredNativeFit() {
  Layout layout;
  layout.cards = {{1, {100, 100, 500, 600}, {101}},
                  {3, {1600, 100, 600, 600}, {103}}, {4, {2200, 100, 600, 600}, {104}}};
  layout.active = 3; layout.next_id = 20;
  Policy policy; policy.reduced_motion = true; policy.linking_enabled = true; policy.map_gap = 0;
  CanvasEngine engine(layout, policy); engine.SetViewport(kViewport, 0);
  REQUIRE(engine.TrackNativeWindow(101));
  NativeWindowConstraint native{{true, {500, 600}, {}, {}}, 1};
  REQUIRE(engine.PublishNativeGeometry({1, 0}, {{101, native}}, 1));
  const auto shown = engine.Project(0);
  const auto card = std::ranges::find(shown.cards, 103, &PresentedCard::window);
  REQUIRE(card != shown.cards.end());
  REQUIRE(engine.PointerDown({card->hits.title.x + 10, card->hits.title.y + 10}, 1, 1, 10));
  REQUIRE(engine.gesture().kind == GestureKind::kMapMove);
  // These web cards touch in world space. map_gap=0 preserves that contact
  // through construction; the initial title press arms the hold without a move.
  engine.Tick(20);
  REQUIRE(engine.gesture().dock_hold.armed);
  native.geometry.extent.height = 700;
  REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, native}}, 1));
  REQUIRE(!engine.NativeWindowNeedsRefit(101) && engine.WindowInputReady(101));
  engine.Tick(20 + policy.dock_hold_ms);
  CHECK(engine.gesture().kind == GestureKind::kIdle);
  const auto* joined = FindMapDock(engine.layout(), 3);
  REQUIRE(joined);
  CHECK(MapDockMembers(engine.layout(), *joined) == std::vector<Id>({3, 4}));
  const auto* fitted = FindCard(engine.layout(), 1);
  REQUIRE(fitted);
  CHECK(fitted->bounds.height == 700 && !engine.NativeWindowNeedsRefit(101));
  CHECK(engine.WindowInputReady(101) && engine.native_geometry().Pending().empty());
}
void WebOnlyOutgoingPaneKeepsEmptyMapSelection() {
  Layout layout;
  layout.cards = {{1, {100, 100, 500, 400}, {101}}, {2, {1200, 100, 500, 400}, {102}}};
  layout.active = 1;
  CanvasEngine engine(layout); engine.SetViewport(kViewport, 0);
  engine.ClosedWindow(101, true, 1000);
  const auto frame = engine.Present(1010);
  REQUIRE(!frame.native_geometry && frame.animating && frame.edit_ready);
  const auto shown = engine.Project(1010);
  const auto outgoing = std::ranges::find(shown.cards, 101, &PresentedCard::window);
  REQUIRE(outgoing != shown.cards.end() && outgoing->opacity > 0 &&
          !outgoing->interactive && outgoing->retiring);
  const Point point{outgoing->bounds.x + outgoing->bounds.width / 2,
                    outgoing->bounds.y + outgoing->bounds.height / 2};
  REQUIRE(kViewport.contains(point));
  REQUIRE(engine.PointerDown(point, 1, 1, 1010));
  CHECK(engine.gesture().kind == GestureKind::kSelection && !engine.gesture().card);
  engine.PointerMove({point.x + 20, point.y + 20}, 1020);
  CHECK(engine.gesture().kind == GestureKind::kSelection && engine.gesture().moved);
}
void UndrawableNativeExtentPreservesAuthoredBounds() {
  Layout layout;
  layout.cards = {{1, {100, 100, 500, 400}, {101}},
                  {2, {1000, 100, 500, 400}, {102}}};
  layout.active = 1;
  Policy policy; policy.reduced_motion = true;
  CanvasEngine engine(layout, policy);
  engine.SetViewport(kViewport, 0);
  REQUIRE(engine.TrackNativeWindow(101));
  NativeWindowConstraint app{{true, {500, 400}, {}, {}}, 1};
  REQUIRE(engine.PublishNativeGeometry({1, 0}, {{101, app}}, 1));
  const auto original = engine.layout();
  // Finite world coordinates alone cannot show whether a Wayland dimension fits.
  app.geometry.extent.width = 8388608;
  REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, app}}, 1));
  CHECK(engine.layout() == original);
  CHECK(engine.NativeWindowNeedsRefit(101));
  CHECK(!engine.WindowInputReady(101));
  const auto hidden = engine.Project(10);
  CHECK(std::ranges::none_of(hidden.cards, [](const auto& pane) { return pane.window == 101; }));
  CHECK(engine.native_geometry().Pending().empty());
  app.geometry.extent.width = 540;
  REQUIRE(engine.PublishNativeGeometry({1, 2}, {{101, app}}, 1));
  CHECK(!engine.NativeWindowNeedsRefit(101) && engine.WindowInputReady(101));
  REQUIRE(engine.layout().cards.size() == 2);
  CHECK(engine.layout().cards[0].bounds.width == 540);
  CHECK(engine.layout().cards[1].bounds == original.cards[1].bounds);

  const auto recovered = engine.layout();
  // The raw extent also has to fit at the output's quantized scale.
  REQUIRE(engine.PublishNativeGeometry({1, 3}, {{101, app}}, 100000));
  CHECK(engine.layout() == recovered);
  CHECK(!engine.WindowInputReady(101) && engine.NativeWindowNeedsRefit(101));
  REQUIRE(engine.PublishNativeGeometry({1, 4}, {{101, app}}, 1));
  CHECK(engine.WindowInputReady(101) && !engine.NativeWindowNeedsRefit(101));
}
void NativeRepairFailurePreservesLayoutAndRecovers() {
  Layout layout;
  layout.cards = {{1, {100, 100, 500, 400}, {101}},
                  {2, {1000, 100, 500, 400}, {102}},
                  {3, {3000, 100, 500, 600}, {103}}};
  layout.active = 1;
  Policy policy; policy.reduced_motion = true;
  CanvasEngine engine(layout, policy); engine.SetViewport(kViewport, 0);
  REQUIRE(engine.TrackNativeWindow(101) && engine.TrackNativeWindow(102));
  const auto before = engine.layout();
  // Each observation is finite. Their complete horizontal repair would have
  // an infinite edge; partial adoption must never poison the authored layout.
  NativeWindowConstraint huge{{true, {1.2e308, 400}, {}, {}}, 1};
  REQUIRE(engine.PublishNativeGeometry({1, 0}, {{101, huge}, {102, huge}}, 1));
  CHECK(engine.layout() == before);
  CHECK(engine.NativeWindowNeedsRefit(101) && engine.NativeWindowNeedsRefit(102));
  CHECK(!engine.WindowInputReady(101) && !engine.WindowInputReady(102));
  CHECK(ValidateLayout(engine.layout(), policy, true, {101, 102}).empty());
  const auto shown = engine.Project(0);
  CHECK(std::ranges::none_of(shown.cards, [](const auto& card) { return card.native_body.has_value(); }));
  REQUIRE(engine.ResizeWindowByKeyboard(103, {100, 20}, 10));
  const auto* web = FindCard(engine.layout(), 3);
  REQUIRE(web);
  const auto edited_web = web->bounds;
  const auto* before_web = FindCard(before, 3);
  REQUIRE(before_web);
  CHECK(edited_web.width != before_web->bounds.width);
  CHECK(ValidateLayout(engine.layout(), policy, true, {101, 102}).empty());
  huge.geometry.extent = {500, 400};
  REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, huge}, {102, huge}}, 1));
  CHECK(!engine.NativeWindowNeedsRefit(101) && !engine.NativeWindowNeedsRefit(102));
  CHECK(engine.WindowInputReady(101) && engine.WindowInputReady(102));
  web = FindCard(engine.layout(), 3);
  REQUIRE(web);
  CHECK(web->bounds == edited_web);
  CHECK(ValidateLayout(engine.layout(), policy, true, {101, 102}).empty());
}
void EndedNativeGeometryCannotReclaimInstalledInput() {
  Layout layout; layout.cards = {{1, {100, 100, 500, 400}, {101}}}; layout.active = 1;
  Policy policy; policy.reduced_motion = true;
  CanvasEngine engine(layout, policy); engine.SetViewport(kViewport, 0);
  engine.SetNativeInteractiveResizeSupported(true);
  REQUIRE(engine.TrackNativeWindow(101));
  REQUIRE(engine.PublishNativeGeometry({1, 0}, {{101, {{true, {500, 400}, {}, {}}, 1}}}, 1));
  REQUIRE(engine.PlaceMapWindow(101, {124, 100, 500, 400}, 0));
  REQUIRE(engine.ObservePresentationReceipt(engine.Present(0), 1));
  const auto installed = engine.Project(0);
  REQUIRE(installed.cards.size() == 1 && installed.cards[0].native_body);
  const auto grip = installed.cards[0].hits.resize;
  REQUIRE(grip.width > 0 && grip.height > 0);
  const Point press{grip.x + grip.width / 2, grip.y + grip.height / 2};
  REQUIRE(engine.PointerDown(press, 1, 1, 10, &installed));
  REQUIRE(engine.gesture().kind == GestureKind::kMapResize);
  engine.EndNativeGeometry();
  CHECK(!engine.WindowInputReady(101));
  CHECK(engine.gesture().kind == GestureKind::kIdle);
  CHECK(!engine.PointerDown(press, 1, 1, 20, &installed));
  CHECK(!engine.PointerDown(press, 1, 1, 21)); // No installed overlay either.
  CHECK(engine.gesture().kind == GestureKind::kIdle && !engine.gesture().card);
  const auto title = installed.cards[0].hits.title;
  CHECK(!engine.PointerDown({title.x + 1, title.y + 1}, 1, 1, 30, &installed));
  CHECK(!engine.ResizeWindowByKeyboard(101, {100, 100}, 40));
  CHECK(engine.native_geometry().Pending().empty());
  CHECK(engine.Project(40).cards.empty());
}
void StaleNativeFrontNeverLeaksPressToHiddenCard() {
  for (bool native_in_front : {true, false}) {
    Layout layout;
    // Native body height excludes its external header. Its resolved body can
    // overlap the web card below even though the authored map slots are clear.
    const holodesk::canvas::Card web{1, {100, 520, 500, 400}, {101}};
    const holodesk::canvas::Card native_card{2, {100, 100, 500, 400}, {102}};
    layout.cards = native_in_front ? std::vector{web, native_card}
                                   : std::vector{native_card, web};
    layout.active = 2;
    Policy policy; policy.reduced_motion = true;
    CanvasEngine engine(layout, policy); engine.SetViewport(kViewport, 0);
    REQUIRE(engine.TrackNativeWindow(102));
    const NativeWindowConstraint native{{true, {500, 400}, {}, {}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 0}, {{102, native}}, 1));
    REQUIRE(engine.PlaceMapWindow(101, {124, 520, 500, 400}, 0));
    REQUIRE(engine.ObservePresentationReceipt(engine.Present(0), 1));
    const auto shown = engine.Project(0);
    const auto back = std::ranges::find(shown.cards, 101, &PresentedCard::window);
    const auto app = std::ranges::find(shown.cards, 102, &PresentedCard::window);
    REQUIRE(back != shown.cards.end() && app != shown.cards.end() && app->native_body);
    const auto body = app->native_body->bounds;
    REQUIRE(Intersects(back->bounds, body));
    const Point point{(std::max(back->bounds.x, body.x) + std::min(back->bounds.right(), body.right())) / 2,
                      (std::max(back->bounds.y, body.y) + std::min(back->bounds.bottom(), body.bottom())) / 2};
    engine.EndNativeGeometry();
    CHECK(engine.Project(1).cards.size() == 1); // No placeholder paint/placement.
    const bool claimed = engine.PointerDown(point, 1, 1, 2); // No installed overlay.
    CHECK(claimed == !native_in_front);
    if (native_in_front) {
      CHECK(engine.gesture().kind == GestureKind::kIdle && !engine.gesture().card);
      REQUIRE(engine.ObservePresentationReceipt(engine.Present(3), 2));
      // The complete presented frame has only the web card. Both its current
      // hit path and a stale installed overlay must stop retaining the app.
      CHECK(engine.PointerDown(point, 1, 1, 4, &shown));
      CHECK(engine.gesture().card == 1 || engine.layout().active == 1);
    }
  }
}
void GeometryAndBounds() {
  CHECK(PlacementFixed(-8388608.) == std::numeric_limits<std::int32_t>::min());
  CHECK(PlacementFixed(8388607.99609375) == std::numeric_limits<std::int32_t>::max());
  CHECK(!PlacementFixed(8388608.)); CHECK(!PlacementFixed(-8388608.00390625));
  CHECK(!PlacementFixed(std::numeric_limits<double>::infinity()));
  CHECK(!PlacementFixed(std::numeric_limits<double>::quiet_NaN()));
  CHECK(PlacementFixed(1. / 512) == 1 && PlacementFixed(-1. / 512) == -1);
  CHECK(ValidNativeIdentifier(std::string(32, '~')));
  for (const auto& name : {std::string(), std::string(33, 'a'), std::string("a\nb"),
                           std::string("a\0b", 3), std::string("nativé")})
    CHECK(!ValidNativeIdentifier(name));
  const auto p = Scene();
  CHECK(p.size() == 1);
  if (p.empty()) return;
  CHECK(p[0].anchor_x == 19264 && p[0].anchor_y == 29568);
  CHECK(p[0].clip == PlacementRect{0, 0, 327680, 204800});
  CHECK(p[0].scale == 128 && p[0].radius == 3072);
  CHECK(p[0].opacity == 256);
  CHECK(ValidNativeCardIntents(p, 1));
  auto bad = Intent();
  bad.scale = 0;
  CHECK(!ValidNativeCardIntent(bad));
  bad = Intent();
  bad.clip.width = 0;
  CHECK(!ValidNativeCardIntent(bad));
  bad = Intent();
  bad.radius = -1;
  CHECK(!ValidNativeCardIntent(bad));
  bad = Intent();
  bad.preferred_width = "100";
  CHECK(!ValidNativeCardIntent(bad));
  auto b = Intent("native-B", 75.25, 1);
  CHECK(ValidNativeCardIntents(std::array{Intent(), b}, 2));
  CHECK(!ValidNativeCardIntents(std::array{Intent(), b}, 1));
  b.identifier = "native-A";
  CHECK(!ValidNativeCardIntents(std::array{Intent(), b}, 2));
  b = Intent("native-B", 75.25, 0);
  CHECK(!ValidNativeCardIntents(std::array{Intent(), b}, 2));
  CHECK(ValidNativeCardIntents({}, 0));
}
void OpacityPreservesFadesWithoutInvisibleInputTargets() {
  Presentation presentation;
  PresentedCard pane;
  pane.card = 1;
  pane.window = 101;
  pane.hits.content = {75, 115, 400, 240};
  pane.content_extent = {0, 0, 800, 480};
  const std::map<Id, std::string> bindings{{101, "native-A"}};
  pane.opacity = .5;
  presentation.cards = {pane};
  auto scene = ProjectNativeCardIntents(
      presentation, bindings, {}, 0, false, std::nullopt, Mode::kMap, kViewport,
      12, 1, 1);
  CHECK(scene && scene->size() == 1 && scene->front().opacity == 128);
  presentation.cards[0].opacity = 1. / 256;
  scene = ProjectNativeCardIntents(
      presentation, bindings, {}, 0, false, std::nullopt, Mode::kMap, kViewport,
      12, 1, 1);
  CHECK(scene && scene->size() == 1 && scene->front().opacity == 1);
  for (double invisible : {0., 1. / 1024}) {
    presentation.cards[0].opacity = invisible;
    scene = ProjectNativeCardIntents(
        presentation, bindings, {}, 0, false, std::nullopt, Mode::kMap,
        kViewport, 12, 1, 0);
    CHECK(scene && scene->empty()); // Omitted cards use no placement capacity.
  }
  for (double invalid : {-.001, 1.0001, std::numeric_limits<double>::infinity(),
                          std::numeric_limits<double>::quiet_NaN()}) {
    presentation.cards[0].opacity = invalid;
    CHECK(!ProjectNativeCardIntents(
        presentation, bindings, {}, 0, false, std::nullopt, Mode::kMap,
        kViewport, 12, 1, 1));
  }
  presentation.cards[0].opacity = .25;
  scene = ProjectNativeCardIntents(
      presentation, bindings, {}, 0, false, std::nullopt, Mode::kMap, kViewport,
      12, 1, 1);
  CHECK(scene && scene->size() == 1 && scene->front().opacity == 64);
  presentation.cards[0].opacity = 0;
  scene = ProjectNativeCardIntents(
      presentation, bindings, {}, 0, false, std::nullopt, Mode::kMap, kViewport,
      12, 1, 0);
  CHECK(scene && scene->empty());
  CanvasPlacementLedger ledger;
  CHECK(ledger.StartSession(1, 1, 1) && ledger.Configure(0));
  auto raw = Scene(); REQUIRE(!raw.empty()); raw[0].opacity = 0;
  CHECK(!ledger.Begin(raw, kSources)); // No raw invisible input target either.
  raw[0].opacity = 257;
  CHECK(!ledger.Begin(raw, kSources));
  raw[0].opacity = 128;
  const auto tag = ledger.Begin(raw, kSources);
  raw[0].opacity = 256;
  REQUIRE(tag);
  const auto* pending = ledger.Pending(*tag);
  REQUIRE(pending && !pending->placements.empty());
  CHECK(pending->placements[0].opacity == 128);
  if (tag) {
    CHECK(ledger.CaptureLayer(*tag, CanvasLayer::kBase, kSources[0]) == LayerCommitResult::kCapture);
    CHECK(ledger.CaptureLayer(*tag, CanvasLayer::kOverlay, kSources[1]) == LayerCommitResult::kCapture);
    CHECK(ledger.Presented(*tag) && ledger.presented() && !ledger.presented()->placements.empty() && ledger.presented()->placements[0].opacity == 128);
  }
}
void CorePresentationUsesOneCameraAndContentPose() {
  Layout layout;
  layout.cards = {{1, {0, 60, 640, 830}, {101}}, {2, {710, 60, 640, 830}, {102}}};
  layout.active = 1;
  Policy policy; policy.live_map = true; policy.reduced_motion = true;
  CanvasEngine engine(layout, policy);
  engine.SetViewport(kViewport, 1);
  const std::map<Id, std::string> bindings{{101, "native-A"}, {102, "native-B"}};
  for (auto action : {Action::kMap, Action::kFocus, Action::kTileAll}) {
    engine.Perform(action, 10);
    const auto presentation = engine.Project(1000);
    const Mode mode = engine.layout().mode;
    auto placed = ProjectNativeCardIntents(
        presentation, bindings, {}, 0, false, std::nullopt, mode, kViewport, 12,
        1, 16);
    CHECK(placed && !placed->empty());
    if (!placed) continue;
    for (const auto& intent : *placed) {
      const auto card = std::ranges::find_if(presentation.cards, [&](const auto& p) {
        const auto binding = bindings.find(p.window);
        return binding != bindings.end() && binding->second == intent.identifier;
      });
      CHECK(card != presentation.cards.end());
      if (card == presentation.cards.end()) continue;
      const double expected_x =
          mode == Mode::kFocus
              ? card->hits.content.x + card->hits.content.width / 2.0
              : card->hits.content.x;
      const double expected_y =
          mode == Mode::kFocus
              ? card->hits.content.y + card->hits.content.height / 2.0
              : card->hits.content.y;
      CHECK(std::abs(intent.anchor_x / 256. - expected_x) <= 1. / 512);
      CHECK(std::abs(intent.anchor_y / 256. - expected_y) <= 1. / 512);
      CHECK(intent.clip == PlacementRect{0, 0, 327680, 204800});
      const auto top = PlacementFixed(card->bounds.y);
      REQUIRE(top);
      CHECK(intent.anchor_y >= *top);
    }
  }
  Presentation presentation;
  PresentedCard a; a.card = 1; a.window = 101;
  a.hits.content = {200, 100, 320, 200}; a.content_extent = {0, 0, 640, 400};
  presentation.cards = {a};
  presentation.ghost_window = 101; presentation.ghost = Bounds{900, 400, 160, 120};
  auto placed = ProjectNativeCardIntents(
      presentation, bindings, {}, 0, false, std::nullopt, Mode::kMap, kViewport,
      12, 1, 4);
  CHECK(placed && placed->size() == 1 && placed->front().scale == 128);
  CHECK(placed && !placed->empty() && placed->front().anchor_x == 51200); // The ghost is a thumbnail.
  auto retired = a; retired.retiring = true; retired.hits.content.x = 800;
  presentation.cards = {retired, a};
  placed = ProjectNativeCardIntents(
      presentation, bindings, {}, 0, false, std::nullopt, Mode::kMap, kViewport,
      12, 1, 4);
  CHECK(placed && placed->size() == 1 && placed->front().stack == 1);
  StackSpread spread; spread.card = 1; presentation.stack_spread = spread;
  placed = ProjectNativeCardIntents(
      presentation, bindings, {}, 0, false, std::nullopt, Mode::kMap, kViewport,
      12, 1, 4);
  CHECK(placed && placed->empty());
  presentation.stack_spread.reset();
  presentation.cards = {a}; presentation.cards[0].hits.content.x = -1000;
  placed = ProjectNativeCardIntents(
      presentation, bindings, {}, 0, false, std::nullopt, Mode::kMap, kViewport,
      12, 1, 4);
  CHECK(placed && placed->empty());
  presentation.cards[0].hits.content.x = std::numeric_limits<double>::quiet_NaN();
  CHECK(!ProjectNativeCardIntents(
      presentation, bindings, {}, 0, false, std::nullopt, Mode::kMap, kViewport,
      12, 1, 4));
}
void QuantizedScaleKeepsNativeSizeAndConvertsDips() {
  Presentation presentation;
  PresentedCard pane; pane.card = 1; pane.window = 101; pane.opacity = 1;
  pane.content_extent = {0, 0, 8192, 4096};
  const std::map<Id, std::string> windows{{101, "native-A"}};
  for (int step = 100; step <= 4000; ++step) {
    const double scale = step / 1000.;
    pane.hits.content = {25, 30, 8192 * scale, 4096 * scale};
    presentation.cards = {pane};
    auto scene = ProjectNativeCardIntents(
        presentation, windows, {}, 0, false, std::nullopt, Mode::kMap,
        kViewport, 12, 1, 1);
    REQUIRE(scene && scene->size() == 1);
    const auto& placed = scene->front();
    CHECK(placed.scale == PlacementFixed(scale));
    CHECK(ProjectNativeDimension(8192, placed.scale) == 8192 * placed.scale);
    CHECK(ProjectNativeDimension(4096, placed.scale) == 4096 * placed.scale);
  }
  pane.content_extent = {0, 0, 800, 480};
  pane.hits.content = {25, 30, 400, 240}; presentation.cards = {pane};
  for (double conversion : {.5, 1., 2.}) {
    auto scene = ProjectNativeCardIntents(
        presentation, windows, {}, 0, false, std::nullopt, Mode::kMap,
        kViewport, 12, conversion, 1);
    REQUIRE(scene && scene->size() == 1);
    const auto& placed = scene->front();
    CHECK(placed.anchor_x == PlacementFixed(25 * conversion));
    CHECK(placed.anchor_y == PlacementFixed(30 * conversion));
    CHECK(placed.scale == PlacementFixed(0.5 * conversion));
    CHECK(placed.radius == PlacementFixed(12 * conversion));
    CHECK(placed.clip.width == PlacementFixed(kViewport.width * conversion));
  }
  for (double invalid : {0., -1., std::numeric_limits<double>::infinity(),
                          std::numeric_limits<double>::quiet_NaN()})
    CHECK(!ProjectNativeCardIntents(
        presentation, windows, {}, 0, false, std::nullopt, Mode::kMap,
        kViewport, 12, invalid, 1));
}
void ExactLayerCommitsAndTerminalFeedback() {
  CanvasPlacementLedger ledger;
  CHECK(!ledger.Begin(Scene(), kSources));
  CHECK(!ledger.StartSession(1, 0, 16)); CHECK(!ledger.StartSession(1, 3, 0));
  CHECK(ledger.StartSession(1, 3, 16));
  CHECK(!ledger.Begin(Scene(), kSources)); // No configure yet; zero is a valid later serial.
  CHECK(ledger.Configure(0));
  CHECK(!ledger.Configure(0)); // Geometry epochs cannot repeat or wrap.
  const auto a = ledger.Begin(Scene(), kSources);
  CHECK(a && a->frame == 1);
  if (!a) return;
  auto sources = kSources; sources[0].commit++;
  const auto b = ledger.Begin(Scene(300), sources);
  REQUIRE(b); CHECK(b->frame > a->frame);
  CHECK(!ledger.Presented(*a)); // Submission is not presentation.
  CHECK(ledger.CaptureLayer(*a, CanvasLayer::kBase, sources[0]) == LayerCommitResult::kInvalid);
  CHECK(ledger.CaptureLayer(*a, CanvasLayer::kOverlay, kSources[1]) == LayerCommitResult::kCapture);
  CHECK(ledger.CaptureLayer(*a, CanvasLayer::kOverlay, kSources[1]) == LayerCommitResult::kInvalid);
  CHECK(ledger.CaptureLayer(*b, CanvasLayer::kBase, sources[0]) == LayerCommitResult::kCapture);
  CHECK(!ledger.Presented(*a) && !ledger.presented());
  CHECK(ledger.CaptureLayer(*a, CanvasLayer::kBase, kSources[0]) == LayerCommitResult::kCapture);
  CHECK(ledger.Presented(*a)); // A newer partial frame does not replace it.
  CHECK(ledger.presented() && ledger.presented()->placements == Scene());
  CHECK(ledger.CaptureLayer(*b, CanvasLayer::kOverlay, kSources[1]) == LayerCommitResult::kCapture);
  CHECK(ledger.Presented(*b));
  CHECK(ledger.presented() && ledger.presented()->placements == Scene(300));
  CHECK(!ledger.Presented(*a) && !ledger.Presented(*b));
  CHECK(ledger.CaptureLayer(*a, CanvasLayer::kBase, kSources[0]) == LayerCommitResult::kDiscard);
  const auto c = ledger.Begin(Scene(600), kSources);
  REQUIRE(c); CHECK(ledger.Cancel(*c));
  const auto d = ledger.Begin({}, kSources);
  REQUIRE(d); CHECK(d->frame > c->frame && ledger.Discarded(*d));
  CHECK(ledger.presented() && ledger.presented()->tag == *b);
  const auto e = ledger.Begin(Scene(), kSources);
  REQUIRE(e); CHECK(ledger.Configure(1));
  CHECK(!ledger.Pending(*e) && ledger.presented() && ledger.presented()->tag == *b);
  CHECK(ledger.CaptureLayer(*e, CanvasLayer::kBase, kSources[0]) == LayerCommitResult::kDiscard);
  const auto f = ledger.Begin(Scene(700), kSources);
  REQUIRE(f);
  REQUIRE(ledger.Pending(*f));
  CHECK(f->frame > e->frame && ledger.Pending(*f)->configuration == 1);
  CHECK(ledger.StartSession(2, 1, 1)); CHECK(!ledger.presented());
  CHECK(ledger.Configure(0));
  const auto fresh = ledger.Begin(Scene(), kSources);
  REQUIRE(fresh); CHECK(fresh->frame == 1 && fresh->session != a->session);
  CHECK(!ledger.Begin({}, kSources));
  CHECK(!ledger.Discarded(*f));
  CHECK(ledger.CaptureLayer(*f, CanvasLayer::kBase, kSources[0]) == LayerCommitResult::kDiscard);
  CHECK(ledger.Cancel(*fresh));
  auto invalid = Scene(); REQUIRE(!invalid.empty()); invalid[0].scale = 0;
  CHECK(!ledger.Begin(invalid, kSources));
  ledger.EndSession(); CHECK(!ledger.Begin({}, kSources));
}
void CapturedOutputSurvivesConfigureAndLateFeedback() {
  CanvasPlacementLedger ledger;
  CHECK(ledger.StartSession(1, 3, 4) && ledger.Configure(1));
  auto sources = kSources;
  const auto older = ledger.Begin(Scene(100), sources);
  CHECK(older.has_value()); if (!older) return;
  CHECK(ledger.CaptureLayer(*older, CanvasLayer::kBase, sources[0]) == LayerCommitResult::kCapture);
  CHECK(ledger.CaptureLayer(*older, CanvasLayer::kOverlay, sources[1]) == LayerCommitResult::kCapture);
  CHECK(!ledger.Cancel(*older));
  sources[0].commit++; sources[1].commit++;
  const auto partial = ledger.Begin(Scene(150), sources);
  CHECK(partial.has_value()); if (!partial) return;
  CHECK(ledger.CaptureLayer(*partial, CanvasLayer::kBase, sources[0]) == LayerCommitResult::kCapture);
  CHECK(ledger.Configure(2) && ledger.pending() == 1 && ledger.Pending(*older));
  CHECK(ledger.Pending(*older) && ledger.Pending(*older)->configuration == 1 && !ledger.Pending(*partial));
  CHECK(ledger.CaptureLayer(*partial, CanvasLayer::kOverlay, sources[1]) == LayerCommitResult::kDiscard);
  sources[0].commit++; sources[1].commit++;
  const auto newer = ledger.Begin(Scene(200), sources);
  CHECK(newer.has_value()); if (!newer) return;
  CHECK(ledger.Pending(*newer) && ledger.Pending(*newer)->configuration == 2);
  CHECK(ledger.CaptureLayer(*newer, CanvasLayer::kBase, sources[0]) == LayerCommitResult::kCapture);
  CHECK(ledger.CaptureLayer(*newer, CanvasLayer::kOverlay, sources[1]) == LayerCommitResult::kCapture);
  CHECK(ledger.Presented(*newer) && ledger.presented() && ledger.presented()->tag == *newer);
  CHECK(ledger.Presented(*older) && ledger.presented() && ledger.presented()->tag == *newer && ledger.pending() == 0);
  CHECK(!ledger.Presented(*older)); // Every actual feedback remains terminal once.
  const auto discarded = ledger.Begin(Scene(300), sources);
  CHECK(discarded.has_value()); if (!discarded) return;
  CHECK(ledger.CaptureLayer(*discarded, CanvasLayer::kBase, sources[0]) == LayerCommitResult::kCapture);
  CHECK(ledger.CaptureLayer(*discarded, CanvasLayer::kOverlay, sources[1]) == LayerCommitResult::kCapture);
  CHECK(ledger.Configure(3) && ledger.Pending(*discarded));
  CHECK(ledger.Discarded(*discarded) && ledger.pending() == 0 && ledger.presented() && ledger.presented()->tag == *newer);
}
void MapNativeResizeOverlayInputPreservesInteriorAndOtherModes() {
  const auto clips_contain = [](const std::vector<Bounds>& clips, Point point) {
    return std::ranges::any_of(clips, [point](Bounds r) { return r.contains(point); });
  };
  const NativeWindowConstraint resizable{{true, {300, 200}, {120, 100}, {900, 700}}, 1};
  const NativeWindowConstraint fixed{{true, {300, 200}, {300, 200}, {300, 200}}, 1};

  // Exercise both the default Policy (outset=0, inside=24: grips wholly inside
  // card bounds) and the browser Policy (outset=14, inside=10, target=56).
  Policy browser_policy;
  browser_policy.resize_target = 56;
  browser_policy.resize_outset = 14;
  browser_policy.resize_inside = 10;

  for (const Policy& policy : {Policy{}, browser_policy}) {
    const auto resolved = ResolveNativeCard(NativePane(101, {100, 100, 300, 240}, false),
        resizable, Mode::kMap, policy, 1, 1);
    REQUIRE(resolved && resolved->native_body);
    std::vector<PresentedCard> cards{*resolved};
    REQUIRE(ResolveNativeChromeOverlays(cards, kViewport, 4096, policy));
    const auto& card = cards[0];
    CHECK(card.native_overlay_clips.empty());
    const auto resize_clips = NativeResizeInputClips(card);
    REQUIRE(!resize_clips.empty());

    // Disjointness of extracted Map corner resize overlay clips.
    for (std::size_t a = 0; a < resize_clips.size(); ++a) {
      for (std::size_t b = a + 1; b < resize_clips.size(); ++b) {
        CHECK(!Intersects(resize_clips[a], resize_clips[b]));
      }
    }

    const Bounds body = card.native_body->bounds;
    // Both bottom corners inside the native body must be routed to overlay_input.
    CHECK(clips_contain(resize_clips, {body.x + 2, body.bottom() - 2}));
    CHECK(clips_contain(resize_clips, {body.right() - 2, body.bottom() - 2}));
    // Interior and bottom-center must remain free for native app input.
    CHECK(!clips_contain(resize_clips, {body.x + body.width / 2, body.y + body.height / 2}));
    CHECK(!clips_contain(resize_clips, {body.x + body.width / 2, body.bottom() - 2}));
    CHECK(!NativeChromeInputHit(card, {body.x + body.width / 2, body.y + body.height / 2}));
    // Title bar sits above body and must never leak into NativeResizeInputClips.
    CHECK(!clips_contain(resize_clips, {card.hits.title.x + 10, card.hits.title.y + 10}));

    // With outset=14, inside=10, target=56, the 32x32 inner square inside the
    // 56x56 bounding box beyond resize_inside must remain routed to the app.
    if (policy.resize_inside < policy.resize_target - policy.resize_outset) {
      const Point inner_right{body.right() - policy.resize_inside - 5,
                              body.bottom() - policy.resize_inside - 5};
      const Point inner_left{body.x + policy.resize_inside + 5,
                             body.bottom() - policy.resize_inside - 5};
      CHECK(!clips_contain(resize_clips, inner_right));
      CHECK(!clips_contain(resize_clips, inner_left));
      CHECK(!NativeChromeInputHit(card, inner_right));
      CHECK(!NativeChromeInputHit(card, inner_left));
    }

    // Exhaustive agreement between NativeResizeInputClips and MapResizeCornerAt.
    const int min_x = static_cast<int>(std::floor(card.bounds.x - policy.resize_outset)) - 2;
    const int max_x = static_cast<int>(std::ceil(card.bounds.right() + policy.resize_outset)) + 2;
    const int min_y = static_cast<int>(std::floor(card.bounds.y)) - 2;
    const int max_y = static_cast<int>(std::ceil(card.bounds.bottom() + policy.resize_outset)) + 2;
    for (int x = min_x; x < max_x; x += 2) {
      for (int y = min_y; y < max_y; y += 2) {
        const Point p{x + 0.5, y + 0.5};
        const bool expected = MapResizeCornerAt(card.hits, p, policy) != ResizeCorner::kNone;
        CHECK(clips_contain(resize_clips, p) == expected);
      }
    }

    // Engine Map pointer press on an inside-body corner initiates kMapResize.
    Layout layout;
    layout.cards = {{1, {100, 100, 300, 200}, {101}}};
    layout.active = 1;
    Policy engine_policy = policy;
    engine_policy.reduced_motion = true;
    CanvasEngine engine(layout, engine_policy);
    engine.SetViewport(kViewport, 0);
    engine.SetNativeInteractiveResizeSupported(true);
    REQUIRE(engine.TrackNativeWindow(101));
    REQUIRE(engine.PublishNativeGeometry({1, 0}, {{101, resizable}}, 1));
    const auto shown = engine.Project(0);
    REQUIRE(shown.cards.size() == 1 && shown.cards[0].native_body);
    const auto engine_clips = NativeResizeInputClips(shown.cards[0]);
    const Bounds engine_body = shown.cards[0].native_body->bounds;
    const Point inside_corner{engine_body.right() - 2, engine_body.bottom() - 2};
    CHECK(clips_contain(engine_clips, inside_corner));
    REQUIRE(engine.PointerDown(inside_corner, 1, 1, 10));
    CHECK(engine.gesture().kind == GestureKind::kMapResize);

    // Occlusion by a higher card removes the covered corner from resize clips.
    const auto occluder = ResolveNativeCard(
        NativePane(102, {body.right() - 40, body.bottom() - 40, 200, 150}, false),
        resizable, Mode::kMap, policy, 1, 1);
    REQUIRE(occluder);
    std::vector<PresentedCard> stacked{*resolved, *occluder};
    REQUIRE(ResolveNativeChromeOverlays(stacked, kViewport, 4096, policy));
    const auto back_clips = NativeResizeInputClips(stacked[0]);
    CHECK(!clips_contain(back_clips, {body.right() - 2, body.bottom() - 2}));
    CHECK(clips_contain(back_clips, {body.x + 2, body.bottom() - 2}));

    // Non-interactive and retiring cards expose no resize overlay input.
    auto inert = card;
    inert.interactive = false;
    CHECK(NativeResizeInputClips(inert).empty());
    auto retiring = card;
    retiring.retiring = true;
    CHECK(NativeResizeInputClips(retiring).empty());
  }

  // Fixed-size native cards in Map mode expose no resize overlay input.
  const auto fixed_map = ResolveNativeCard(
      NativePane(101, {100, 100, 300, 240}, false), fixed, Mode::kMap, browser_policy, 1, 1);
  REQUIRE(fixed_map);
  std::vector<PresentedCard> fixed_cards{*fixed_map};
  REQUIRE(ResolveNativeChromeOverlays(fixed_cards, kViewport, 4096, browser_policy));
  CHECK(NativeResizeInputClips(fixed_cards[0]).empty());

  // Focus mode keeps native_overlay_clips and NativeResizeInputClips empty while
  // keeping the title bar interactive and the native body interior free.
  const auto focused = ResolveNativeCard(
      NativePane(101, {0, 0, 300, 240}, false), resizable, Mode::kFocus, browser_policy, 1, 1);
  REQUIRE(focused && focused->native_body);
  std::vector<PresentedCard> focus_cards{*focused};
  REQUIRE(ResolveNativeChromeOverlays(focus_cards, kViewport, 4096, browser_policy));
  CHECK(focus_cards[0].native_overlay_clips.empty());
  CHECK(NativeResizeInputClips(focus_cards[0]).empty());
  CHECK(NativeChromeInputHit(focus_cards[0], {20, 10}));
  CHECK(!NativeChromeInputHit(focus_cards[0],
      {focus_cards[0].native_body->bounds.right() - 2,
       focus_cards[0].native_body->bounds.bottom() - 2}));

  // Multitask hairline mode preserves hairline overlay clips and exposes no resize clips.
  Policy hairline_policy = browser_policy;
  hairline_policy.hairline_title_bars = true;
  const auto multitask = ResolveNativeCard(
      NativePane(101, {10, 10, 300, 208}, true), resizable, Mode::kMultitask, hairline_policy, 1, 1);
  REQUIRE(multitask && multitask->native_body);
  std::vector<PresentedCard> multitask_cards{*multitask};
  REQUIRE(ResolveNativeChromeOverlays(multitask_cards, kViewport, 4096, hairline_policy));
  CHECK(!multitask_cards[0].native_overlay_clips.empty());
  CHECK(NativeResizeInputClips(multitask_cards[0]).empty());
  CHECK(NativeChromeOverlayHit(multitask_cards[0], {40, 30}));
  CHECK(!NativeChromeOverlayHit(multitask_cards[0],
      {multitask_cards[0].native_body->bounds.right() - 2,
       multitask_cards[0].native_body->bounds.bottom() - 2}));
}

void NativeResizeAlternateAnswerDoesNotRepropose() {
  Layout layout;
  layout.cards = {{1, {100, 100, 2536, 1380}, {101}}};
  layout.active = 1;
  Policy policy;
  policy.reduced_motion = true;
  CanvasEngine engine(layout, policy);
  engine.SetViewport({0, 0, 2560, 1440}, 0);
  REQUIRE(engine.TrackNativeWindow(101));
  NativeWindowConstraint foot{{true, {2536, 1380}, {}, {}}, 1};
  REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, foot}}, 1));

  // Focus zoom requests 2560x1400 via place_card(request_extent).
  engine.Perform(Action::kFocus, 10);
  const auto focus_frame = engine.PrepareNativeFrame(10);
  REQUIRE(focus_frame && focus_frame->resizes.size() == 1);
  CHECK(focus_frame->resizes[0].resize.requested == NativeExtent{2560, 1400});
  REQUIRE(engine.ConsumeNativeResizeIntent(101, focus_frame->resizes[0].sequence));

  // App answers with cell-aligned alternate 2556x1392.
  foot.geometry.extent = {2556, 1392};
  REQUIRE(engine.PublishNativeGeometry({1, 2}, {{101, foot}}, 1));

  // No repeat 2560x1400 request after alternate answer.
  const auto steady = engine.PrepareNativeFrame(30);
  REQUIRE(steady && steady->resizes.empty());
  CHECK(engine.native_geometry().Pending().empty());
}

void FocusExitChromeStaysInteractiveAtObservedBoundsDuringPendingResize() {
  Layout layout;
  layout.cards = {{1, {100, 120, 480, 320}, {101}}};
  layout.active = 1;
  Policy policy;
  policy.reduced_motion = true;
  CanvasEngine engine(layout, policy);
  engine.SetViewport({0, 0, 2560, 1440}, 0);
  REQUIRE(engine.TrackNativeWindow(101));
  NativeWindowConstraint gtk{{true, {480, 320}, {320, 240}, {640, 480}}, 1};
  REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, gtk}}, 1));

  // Enter Focus: prepared pose stays at observed 480x320 with interactive
  // Focus chrome while carrying the 640x480 request_extent intent.
  engine.Perform(Action::kFocus, 10);
  const auto focus_frame = engine.PrepareNativeFrame(10);
  REQUIRE(focus_frame && focus_frame->resizes.size() == 1 &&
          focus_frame->presentation.cards.size() == 1);
  const auto& displayed = focus_frame->presentation.cards[0];
  REQUIRE(displayed.native_body);
  CHECK(displayed.native_body->logical_extent == Bounds{0, 0, 480, 320});
  CHECK(displayed.interactive && focus_frame->frame.edit_ready);
  CHECK(focus_frame->resizes[0].resize.requested == NativeExtent{640, 480});
  const Point observed_title{displayed.hits.title.x + 12,
                             displayed.hits.title.y + 12};
  CHECK(NativeChromeInputHit(displayed, observed_title));
  const Point unapplied_only{displayed.bounds.right() + 40,
                             displayed.hits.title.y + 12};
  CHECK(!NativeChromeInputHit(displayed, unapplied_only));
  REQUIRE(engine.ConsumeNativeResizeIntent(101, focus_frame->resizes[0].sequence));

  // Exiting Focus while resize is still pending emits the Map frame immediately
  // at observed 480x320.
  engine.Perform(Action::kMap, 20);
  CHECK(engine.layout().mode == Mode::kMap);
  const auto map_frame = engine.PrepareNativeFrame(20);
  REQUIRE(map_frame && map_frame->resizes.empty() &&
          map_frame->presentation.cards.size() == 1 &&
          map_frame->presentation.cards[0].native_body);
  CHECK(map_frame->presentation.cards[0].native_body->logical_extent ==
        Bounds{0, 0, 480, 320});
  CHECK(map_frame->presentation.cards[0].interactive);

  // Leaving Focus when Map entry queues a shortened Map-ceiling intent: stale
  // Focus intent is discarded and the VERY FIRST Map frame carries the Map
  // shortening request_extent directly alongside observed 600x1200.
  Layout tall_layout;
  tall_layout.cards = {{1, {100, 100, 600, 1200}, {101}}};
  tall_layout.active = 1;
  CanvasEngine tall_engine(tall_layout, policy);
  tall_engine.SetViewport({0, 0, 2560, 1440}, 0);
  REQUIRE(tall_engine.TrackNativeWindow(101));
  const NativeWindowConstraint tall{{true, {600, 1200}, {200, 200}, {1200, 1400}}, 1};
  REQUIRE(tall_engine.PublishNativeGeometry({1, 1}, {{101, tall}}, 1));
  tall_engine.Perform(Action::kFocus, 10);
  const auto tall_focus = tall_engine.PrepareNativeFrame(10);
  REQUIRE(tall_focus && tall_focus->resizes.size() == 1);
  tall_engine.Perform(Action::kMap, 20);
  CHECK(tall_engine.layout().mode == Mode::kMap);
  const auto exit_map = tall_engine.PrepareNativeFrame(20);
  REQUIRE(exit_map && exit_map->resizes.size() == 1 &&
          exit_map->presentation.cards.size() == 1 &&
          exit_map->presentation.cards[0].native_body);
  CHECK(exit_map->presentation.cards[0].native_body->logical_extent ==
        Bounds{0, 0, 600, 1200});
  CHECK(exit_map->resizes[0].resize.requested.height < 1200);
}

void MaxClampedFocusCardCentersInsideFocusSlot() {
  Policy policy;
  policy.reduced_motion = true;
  const double title = policy.title_height;
  // 1. Solo Focus on 2560x1440 with max-clamped 640x480 GTK app.
  Layout solo;
  solo.cards = {{1, {100, 120, 640, 480}, {101}}};
  solo.active = 1;
  CanvasEngine engine(solo, policy);
  engine.SetViewport({0, 0, 2560, 1440}, 0);
  REQUIRE(engine.TrackNativeWindow(101));
  const NativeWindowConstraint gtk{{true, {640, 480}, {320, 240}, {640, 480}}, 1};
  REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, gtk}}, 1));
  engine.Perform(Action::kFocus, 10);
  const auto scene = engine.Project(10);
  REQUIRE(scene.cards.size() == 1 && scene.cards[0].native_body);
  const auto& card = scene.cards[0];
  const double expected_x = (2560.0 - 640.0) / 2.0;
  const double expected_y = (1440.0 - (480.0 + title)) / 2.0;
  CHECK(card.bounds == Bounds{expected_x, expected_y, 640, 480 + title});
  CHECK(card.native_body->bounds ==
        Bounds{expected_x, expected_y + title, 640, 480});
  CHECK(card.bounds.x > 36 && card.bounds.y > 36);
  CHECK(NativeChromeInputHit(card, {expected_x + 12, expected_y + 12}));
  const auto wire = ProjectNativeCardIntents(
      scene, {{101, "gtk-app"}}, {}, 0, false, std::nullopt, Mode::kFocus,
      {0, 0, 2560, 1440}, 0, 1, 8);
  REQUIRE(wire && wire->size() == 1);
  CHECK((*wire)[0].anchor_mode == NativeAnchorMode::kCenter);
  CHECK((*wire)[0].anchor_x == PlacementFixed(expected_x + 320.0));
  CHECK((*wire)[0].anchor_y == PlacementFixed(expected_y + title + 240.0));
  CHECK((*wire)[0].scale == 256);

  // 2. Focus dock slot: max-clamped card centers inside its own dock slot.
  const Bounds dock_slot{1286, 0, 1274, 1440};
  const auto docked = ResolveNativeCard(
      NativePane(101, dock_slot, false), gtk, Mode::kFocus, policy, 1, 1);
  REQUIRE(docked && docked->native_body);
  const double dock_x = dock_slot.x + (dock_slot.width - 640.0) / 2.0;
  const double dock_y = dock_slot.y + (dock_slot.height - (480.0 + title)) / 2.0;
  CHECK(docked->bounds == Bounds{dock_x, dock_y, 640, 480 + title});
  CHECK(docked->native_body->bounds == Bounds{dock_x, dock_y + title, 640, 480});

  // 3. Full-viewport unbounded app stays flush at (0, 0).
  const NativeWindowConstraint full{{true, {2560, 1440 - title}, {}, {}}, 1};
  const auto flush = ResolveNativeCard(
      NativePane(102, {0, 0, 2560, 1440}, false), full, Mode::kFocus, policy, 1, 1);
  REQUIRE(flush && flush->native_body);
  CHECK(flush->bounds == Bounds{0, 0, 2560, 1440});
  CHECK(flush->native_body->bounds == Bounds{0, title, 2560, 1440 - title});

  // 4. Map mode is unaffected (keeps authored origin, never centered).
  const auto map_card = ResolveNativeCard(
      NativePane(101, {120, 80, 900, 700}, false), gtk, Mode::kMap, policy, 1, 1);
  REQUIRE(map_card && map_card->native_body);
  CHECK(map_card->bounds.x == 120);
  CHECK(map_card->bounds.y == 80);
}

void ShellFocusHandbackPolicy() {
  CanvasShellFocusPolicy policy;
  CHECK(policy.compositor_focus().kind == CompositorFocusKind::kUnknown);
  CHECK(policy.compositor_focus().native_id.empty());
  CHECK(!policy.shell_focus_confirmed());

  // Compositor-originated / non-user-initiated events never request focus in
  // any compositor focus state (Condition 3: zero focus stealing).
  CHECK(policy.Decide(ShellFocusTarget::kShell, false, 1) ==
        ShellFocusAction::kDoNotSend);
  CHECK(policy.Decide(ShellFocusTarget::kShell, true, 0) ==
        ShellFocusAction::kDoNotSend);

  // Compositor reports native card focus: focus_changed(seat, "alpha", 0).
  policy.ObserveFocusChanged("alpha", false);
  CHECK(policy.compositor_focus().kind == CompositorFocusKind::kNative);
  CHECK(policy.compositor_focus().native_id == "alpha");
  CHECK(!policy.shell_focus_confirmed());
  // Compositor events (native card add/remove, focus_changed, configure,
  // presentation, timers) pass user_initiated=false and send zero requests.
  CHECK(policy.Decide(ShellFocusTarget::kShell, false, 1) ==
        ShellFocusAction::kDoNotSend);

  // Exclusions (Condition 4): native card title bar (Map/Focus), controls, and
  // resize handles never send focus(seat, "").
  CHECK(policy.Decide(ShellFocusTarget::kNativeCardChrome, true, 1) ==
        ShellFocusAction::kDoNotSend);
  CHECK(policy.Decide(ShellFocusTarget::kNone, true, 1) ==
        ShellFocusAction::kDoNotSend);

  // Press #1 on Browser shell (omnibar / empty canvas / web card): sends once.
  CHECK(policy.Decide(ShellFocusTarget::kShell, true, 1) ==
        ShellFocusAction::kSendShellFocus);
  // At most ONE request per user press (same user_action_id deduplicated).
  CHECK(policy.Decide(ShellFocusTarget::kShell, true, 1) ==
        ShellFocusAction::kDoNotSend);

  // Condition 2 (liveness, NO sticky pending flag): compositor ignores press #1
  // (no focus_changed arrives). Press #2 MUST ask again.
  CHECK(policy.compositor_focus().kind == CompositorFocusKind::kNative);
  CHECK(policy.Decide(ShellFocusTarget::kShell, true, 2) ==
        ShellFocusAction::kSendShellFocus);
  CHECK(policy.Decide(ShellFocusTarget::kShell, true, 2) ==
        ShellFocusAction::kDoNotSend);

  // Condition 2 (unavailable=1: lock, seat grab, native fullscreen): next press
  // MUST ask again; non-user events and native-chrome presses still send zero.
  policy.ObserveFocusChanged("", true);
  CHECK(policy.compositor_focus().kind == CompositorFocusKind::kUnavailable);
  CHECK(policy.compositor_focus().native_id.empty());
  CHECK(!policy.shell_focus_confirmed());
  CHECK(policy.Decide(ShellFocusTarget::kShell, false, 3) ==
        ShellFocusAction::kDoNotSend);
  CHECK(policy.Decide(ShellFocusTarget::kNativeCardChrome, true, 3) ==
        ShellFocusAction::kDoNotSend);
  CHECK(policy.Decide(ShellFocusTarget::kShell, true, 3) ==
        ShellFocusAction::kSendShellFocus);

  policy.ObserveFocusChanged("alpha", true);
  CHECK(policy.compositor_focus().kind == CompositorFocusKind::kUnavailable);
  CHECK(policy.compositor_focus().native_id.empty());
  CHECK(policy.Decide(ShellFocusTarget::kShell, true, 4) ==
        ShellFocusAction::kSendShellFocus);

  // Condition 2 (confirmed shell: "", unavailable=0): suppressed on subsequent
  // user presses (fixes x3-e-focused-textarea duplicate focus requests).
  policy.ObserveFocusChanged("", false);
  CHECK(policy.compositor_focus().kind == CompositorFocusKind::kShell);
  CHECK(policy.compositor_focus().native_id.empty());
  CHECK(policy.shell_focus_confirmed());
  CHECK(policy.Decide(ShellFocusTarget::kShell, true, 5) ==
        ShellFocusAction::kDoNotSend);
  CHECK(policy.Decide(ShellFocusTarget::kShell, true, 6) ==
        ShellFocusAction::kDoNotSend);

  // Requesting native focus invalidates prior shell confirmation so an
  // immediate Browser press before focus_changed(native) arrives is not dropped.
  policy.NoteNativeFocusRequested();
  CHECK(policy.compositor_focus().kind == CompositorFocusKind::kUnknown);
  CHECK(!policy.shell_focus_confirmed());
  CHECK(policy.Decide(ShellFocusTarget::kShell, true, 7) ==
        ShellFocusAction::kSendShellFocus);
  policy.ObserveFocusChanged("", false);
  CHECK(policy.shell_focus_confirmed());
  CHECK(policy.Decide(ShellFocusTarget::kShell, true, 8) ==
        ShellFocusAction::kDoNotSend);

  // User-initiated Map exit vs programmatic Map entry while native focused.
  policy.ObserveFocusChanged("beta", false);
  CHECK(policy.Decide(ShellFocusTarget::kShell, false, 9) ==
        ShellFocusAction::kDoNotSend);
  CHECK(policy.Decide(ShellFocusTarget::kShell, true, 9) ==
        ShellFocusAction::kSendShellFocus);

  // Closing a focused native window clears the stale native ID to kUnknown
  // without assuming kShell (next user press can still hand back; unrelated
  // closures, empty IDs, kShell, and kUnavailable stay untouched).
  policy.ObserveFocusChanged("alpha", false);
  policy.NoteNativeWindowClosed("beta");
  CHECK(policy.compositor_focus().kind == CompositorFocusKind::kNative);
  CHECK(policy.compositor_focus().native_id == "alpha");
  policy.NoteNativeWindowClosed("");
  CHECK(policy.compositor_focus().kind == CompositorFocusKind::kNative);
  CHECK(policy.compositor_focus().native_id == "alpha");
  policy.NoteNativeWindowClosed("alpha");
  CHECK(policy.compositor_focus().kind == CompositorFocusKind::kUnknown);
  CHECK(policy.compositor_focus().native_id.empty());
  CHECK(!policy.shell_focus_confirmed());
  CHECK(policy.Decide(ShellFocusTarget::kShell, false, 10) ==
        ShellFocusAction::kDoNotSend);
  CHECK(policy.Decide(ShellFocusTarget::kShell, true, 10) ==
        ShellFocusAction::kSendShellFocus);
  policy.ObserveFocusChanged("", false);
  policy.NoteNativeWindowClosed("alpha");
  CHECK(policy.compositor_focus().kind == CompositorFocusKind::kShell);
  CHECK(policy.Decide(ShellFocusTarget::kShell, true, 11) ==
        ShellFocusAction::kDoNotSend);
  policy.ObserveFocusChanged("", true);
  policy.NoteNativeWindowClosed("alpha");
  CHECK(policy.compositor_focus().kind == CompositorFocusKind::kUnavailable);

  // Session reset clears confirmed focus and per-press dedup state.
  policy.ObserveFocusChanged("", false);
  CHECK(policy.shell_focus_confirmed());
  policy.Reset();
  CHECK(policy.compositor_focus().kind == CompositorFocusKind::kUnknown);
  CHECK(!policy.shell_focus_confirmed());
  CHECK(policy.Decide(ShellFocusTarget::kShell, true, 1) ==
        ShellFocusAction::kSendShellFocus);
}

void MaterializeMotionPreservesObservedNativeExtentsDuringOpenAnimation() {
  // 1. Resize-corner grab during MotionReason::kOpen: initial volatile bounds
  //    (480x361, as from WaylandAppPanelBounds for a 480x320 app) are superseded
  //    by PublishNativeGeometry(480x320) without stopping the kOpen track.
  //    PointerDown -> MaterializeMotion must keep observed 480x320, not snap
  //    back to stale 480x361.
  {
    Layout initial;
    initial.cards = {{1, {100, 120, 600, 400}, {1}}};
    initial.active = 1;
    initial.next_id = 2;
    Policy policy;
    CanvasEngine engine(initial, policy);
    engine.SetViewport(kViewport, 0);
    engine.SetNativeInteractiveResizeSupported(true);

    Layout with_native = initial;
    with_native.cards.push_back({2, {940, 120, 480, 361}, {101}});
    with_native.next_id = 3;
    REQUIRE(engine.ObserveMembership(with_native, 10));
    REQUIRE(engine.motion_plan().reason == MotionReason::kOpen);
    REQUIRE(engine.Present(135).animating);

    REQUIRE(engine.TrackNativeWindow(101));
    const NativeWindowConstraint native{{true, {480, 320}, {320, 240}, {640, 480}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, native}}, 1));
    const auto* adopted = FindCard(engine.layout(), 2);
    REQUIRE(adopted);
    CHECK(adopted->bounds.width == 480);
    CHECK(adopted->bounds.height == 320);
    REQUIRE(engine.Present(135).animating);

    const auto shown = engine.Project(135);
    const auto shown_native =
        std::ranges::find(shown.cards, Id{101}, &PresentedCard::window);
    REQUIRE(shown_native != shown.cards.end() && shown_native->native_body);
    REQUIRE(shown_native->interactive);
    const auto grip = shown_native->hits.resize;
    const Point press{grip.x + grip.width / 2, grip.y + grip.height / 2};
    REQUIRE(NativeChromeInputHit(*shown_native, press));
    REQUIRE(engine.PointerDown(press, 1, 1, 135));
    CHECK(engine.gesture().kind == GestureKind::kMapResize);
    CHECK(engine.gesture().window == 101);

    const auto* after_down = FindCard(engine.layout(), 2);
    REQUIRE(after_down);
    CHECK(after_down->bounds.width == 480);
    CHECK(after_down->bounds.height == 320);
    const auto* gesture_before = FindCard(engine.gesture().before, 2);
    REQUIRE(gesture_before);
    CHECK(gesture_before->bounds.width == 480);
    CHECK(gesture_before->bounds.height == 320);
    CHECK(engine.native_geometry().Pending().empty());
  }

  // 2. Title-bar grab during MotionReason::kOpen must also keep observed
  //    480x320 without queuing a spurious 480x361 resize configure.
  {
    Layout initial;
    initial.cards = {{1, {100, 120, 600, 400}, {1}}};
    initial.active = 1;
    initial.next_id = 2;
    Policy policy;
    CanvasEngine engine(initial, policy);
    engine.SetViewport(kViewport, 0);

    Layout with_native = initial;
    with_native.cards.push_back({2, {940, 120, 480, 361}, {101}});
    with_native.next_id = 3;
    REQUIRE(engine.ObserveMembership(with_native, 10));
    REQUIRE(engine.TrackNativeWindow(101));
    const NativeWindowConstraint native{{true, {480, 320}, {320, 240}, {640, 480}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, native}}, 1));
    REQUIRE(engine.Present(135).animating);

    const auto shown = engine.Project(135);
    const auto shown_native =
        std::ranges::find(shown.cards, Id{101}, &PresentedCard::window);
    REQUIRE(shown_native != shown.cards.end() && shown_native->native_body);
    const Point title_press{shown_native->hits.title.x + 12,
                            shown_native->hits.title.y + 12};
    REQUIRE(NativeChromeInputHit(*shown_native, title_press));
    REQUIRE(engine.PointerDown(title_press, 1, 1, 135));
    CHECK(engine.gesture().kind == GestureKind::kMapMove);
    const auto* after_down = FindCard(engine.layout(), 2);
    REQUIRE(after_down);
    CHECK(after_down->bounds.width == 480);
    CHECK(after_down->bounds.height == 320);
    CHECK(engine.native_geometry().Pending().empty());
  }

  // 3. Mixed web + native scene in one animating Map frame: grabbing the web
  //    card restores its exact mid-flight (x, y, width, height) while keeping
  //    the native card's observed 480x320 extents intact.
  {
    Layout initial;
    initial.cards = {{1, {100, 120, 600, 400}, {1}}};
    initial.active = 1;
    initial.next_id = 2;
    Policy policy;
    CanvasEngine engine(initial, policy);
    engine.SetViewport(kViewport, 0);

    Layout next;
    next.cards = {{1, {140, 180, 760, 520}, {1}},
                  {2, {1000, 120, 480, 361}, {101}}};
    next.active = 1;
    next.next_id = 3;
    REQUIRE(engine.ObserveLayout(next, 10, MotionReason::kOpen));
    REQUIRE(engine.TrackNativeWindow(101));
    const NativeWindowConstraint native{{true, {480, 320}, {320, 240}, {640, 480}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, native}}, 1));

    const auto mid = engine.Present(120);
    REQUIRE(mid.animating && mid.edit_ready);
    const auto web_sample =
        std::ranges::find(mid.samples, Id{1}, &MotionSample::window);
    REQUIRE(web_sample != mid.samples.end());
    const Bounds web_target = FindCard(engine.layout(), 1)->bounds;
    const auto web_restored = RestoreMapWorldBounds(
        web_target, web_sample->bounds, engine.viewport(),
        {engine.layout().camera_x, engine.layout().camera_y}, 0,
        MapCardInset(web_target, engine.viewport(), policy, 1));
    REQUIRE(web_restored.has_value());
    const Bounds expected_web = ClampMap(*web_restored);
    CHECK(expected_web.x > 100 && expected_web.x < 140);
    CHECK(expected_web.y > 120 && expected_web.y < 180);
    CHECK(expected_web.width > 600 && expected_web.width < 760);
    CHECK(expected_web.height > 400 && expected_web.height < 520);

    const auto shown = engine.Project(120);
    const auto shown_web =
        std::ranges::find(shown.cards, Id{1}, &PresentedCard::window);
    REQUIRE(shown_web != shown.cards.end());
    const Point web_title{shown_web->hits.title.x + 12,
                          shown_web->hits.title.y + 12};
    REQUIRE(engine.PointerDown(web_title, 1, 1, 120));
    CHECK(engine.gesture().kind == GestureKind::kMapMove);
    const auto* web_after = FindCard(engine.layout(), 1);
    const auto* native_after = FindCard(engine.layout(), 2);
    REQUIRE(web_after && native_after);
    CHECK(web_after->bounds == expected_web);
    CHECK(native_after->bounds.width == 480);
    CHECK(native_after->bounds.height == 320);
    CHECK(engine.native_geometry().Pending().empty());
  }
}

void MaterializeMotionKeepsWebCardMapWorldRestoreUnchanged() {
  // Standalone web card animating in both position and size: PointerDown
  // materializes the exact ClampMap(*RestoreMapWorldBounds(...)) pose.
  Layout initial;
  initial.cards = {{1, {100, 120, 600, 400}, {1}}};
  initial.active = 1;
  initial.next_id = 2;
  Policy policy;
  CanvasEngine engine(initial, policy);
  engine.SetViewport(kViewport, 0);

  REQUIRE(engine.PlaceMapWindow(1, {420, 260, 920, 620}, 10));
  const auto mid = engine.Present(120);
  REQUIRE(mid.animating && mid.edit_ready);
  const auto mid_sample =
      std::ranges::find(mid.samples, Id{1}, &MotionSample::window);
  REQUIRE(mid_sample != mid.samples.end());
  const Bounds target_bounds = FindCard(engine.layout(), 1)->bounds;
  const auto restored = RestoreMapWorldBounds(
      target_bounds, mid_sample->bounds, engine.viewport(),
      {engine.layout().camera_x, engine.layout().camera_y}, 0,
      MapCardInset(target_bounds, engine.viewport(), policy, 1));
  REQUIRE(restored.has_value());
  const Bounds expected = ClampMap(*restored);
  CHECK(expected.x > 100 && expected.x < 420);
  CHECK(expected.y > 120 && expected.y < 260);
  CHECK(expected.width > 600 && expected.width < 920);
  CHECK(expected.height > 400 && expected.height < 620);

  const auto shown = engine.Project(120);
  const auto shown_web =
      std::ranges::find(shown.cards, Id{1}, &PresentedCard::window);
  REQUIRE(shown_web != shown.cards.end());
  const Point title_press{shown_web->hits.title.x + 12,
                          shown_web->hits.title.y + 12};
  REQUIRE(engine.PointerDown(title_press, 1, 1, 120));
  CHECK(engine.gesture().kind == GestureKind::kMapMove);
  const auto* after_down = FindCard(engine.layout(), 1);
  REQUIRE(after_down);
  CHECK(after_down->bounds == expected);
}
void InteractiveNativeResizeDragHandOverAndReleaseSnap24Px() {
  Policy policy;
  policy.reduced_motion = true;
  policy.resize_outset = 14;
  policy.resize_inside = 10;
  policy.resize_target = 56;
  Layout layout;
  layout.mode = Mode::kMap;
  layout.cards = {
      {1, {100, 120, 480, 320}, {101}},
      {2, {620, 120, 400, 320}, {102}},
  };
  layout.active = 1;
  layout.next_id = 200;
  CanvasEngine engine(layout, policy);
  engine.SetViewport(kViewport, 0);
  engine.SetNativeInteractiveResizeSupported(true);
  REQUIRE(engine.TrackNativeWindow(101));
  const NativeWindowGeometry initial_geom{
      true, {480, 320}, {320, 240}, {640, 480}};
  REQUIRE(engine.PublishNativeGeometry(
      {1, 1}, {{101, {initial_geom, 1.0}}}, 1.0));
  const auto* neighbor_before = FindCard(engine.layout(), 2);
  REQUIRE(neighbor_before);
  const Bounds neighbor_initial = neighbor_before->bounds;
  const double initial_camera_x = engine.layout().camera_x;
  const double initial_camera_y = engine.layout().camera_y;

  const auto shown = engine.Project(10);
  const auto pane =
      std::ranges::find(shown.cards, Id{101}, &PresentedCard::window);
  REQUIRE(pane != shown.cards.end() && pane->native_body.has_value());
  const Bounds body0 = pane->native_body->bounds;
  const Point grip{pane->hits.resize.x + pane->hits.resize.width - 4,
                   pane->hits.resize.y + pane->hits.resize.height - 4};
  REQUIRE(engine.PointerDown(grip, 1, 1, 10));
  REQUIRE(engine.gesture().kind == GestureKind::kMapResize);
  REQUIRE(engine.BeginInteractiveNativeResize(101, false, {body0.x, body0.y}));
  CHECK(engine.HasActiveInteractiveNativeResize());

  // Compositor accepts grab and emits started + rapid geometry events.
  REQUIRE(engine.OnInteractiveNativeResizeStarted(101, {480, 320}, body0));
  // Local PointerMove during active compositor grab must NOT emit exact-rectangle
  // proposals and must NOT move neighbor cards mid-drag.
  engine.PointerMove({grip.x + 80, grip.y + 40}, 20);
  const auto mid_prep = engine.PrepareNativeFrame(20);
  REQUIRE(mid_prep.has_value());
  CHECK(mid_prep->resizes.empty());
  CHECK(FindCard(engine.layout(), 2)->bounds == neighbor_initial);

  // Wheel input mid-drag must be ignored (camera/pan/zoom unchanged).
  engine.Wheel(3.0, -2.0, 25);
  CHECK(engine.layout().camera_x == initial_camera_x);
  CHECK(engine.layout().camera_y == initial_camera_y);

  // Mixed-scene rule (e): a non-topology configure epoch advance mid-drag
  // preserves the active interactive resize and leaves neighbors untouched.
  REQUIRE(engine.PublishNativeGeometry(
      {1, 2}, {{101, {initial_geom, 1.0}}}, 1.0));
  CHECK(engine.HasActiveInteractiveNativeResize());
  CHECK(FindCard(engine.layout(), 2)->bounds == neighbor_initial);

  // Compositor delivers geometry update overlapping neighbor x=620:
  // chrome & floating size label update live, border fades, neighbor stays put!
  const double scale = pane->native_body->scale_raw / 256.0;
  const Bounds body1{body0.x, body0.y, 580 * scale, 390 * scale};
  const Point ptr1{body1.right(), body1.bottom()};
  InteractiveResizeGeometry geo1;
  geo1.sequence = 1;
  geo1.applied = {580, 390};
  geo1.target = {585, 392};
  REQUIRE(engine.OnInteractiveNativeResizeGeometry(101, geo1, body1, ptr1));
  CHECK(FindCard(engine.layout(), 2)->bounds == neighbor_initial);
  const auto mid_shown = engine.Project(30);
  const auto mid_pane =
      std::ranges::find(mid_shown.cards, Id{101}, &PresentedCard::window);
  REQUIRE(mid_pane != mid_shown.cards.end() && mid_pane->native_body);
  CHECK(mid_pane->interactive_native_resizing);
  CHECK(mid_pane->interactive_resize_pointer.has_value());
  CHECK(mid_pane->native_body->logical_extent.width == 580);
  CHECK(mid_pane->native_body->logical_extent.height == 390);
  CHECK(std::abs(mid_pane->native_body->bounds.width - body1.width) < 1e-6);

  // Intent projection mid-drag uses size_policy=kInteractiveDrag.
  const auto intents_mid = ProjectNativeCardIntents(
      mid_shown, {{101, "native-A"}}, {}, 101, false,
      Point{body0.x, body0.y}, Mode::kMap, kViewport, 12, 1.0, 16);
  REQUIRE(intents_mid.has_value() && intents_mid->size() == 1);
  CHECK(intents_mid->front().size_policy == NativeSizePolicy::kInteractiveDrag);
  CHECK(intents_mid->front().anchor_mode == NativeAnchorMode::kTopLeft);
  CHECK(intents_mid->front().preferred_width == "0");
  CHECK(intents_mid->front().preferred_height == "0");

  // Physical release arrives before ended: waits cleanly without jumping.
  engine.PointerUp(ptr1, 1, 40);
  CHECK(engine.HasActiveInteractiveNativeResize());
  CHECK(FindCard(engine.layout(), 2)->bounds == neighbor_initial);

  // Compositor sends ended(released, 581x390): adopts 581x390, moves neighbor
  // on release, restores border, and queues ONE 24 px grid snap (576x384).
  InteractiveResizeEnd end_ev;
  end_ev.reason = InteractiveResizeEndReason::kReleased;
  end_ev.final_extent = {581, 390};
  REQUIRE(engine.OnInteractiveNativeResizeEnded(101, end_ev, 45));
  CHECK(!engine.HasActiveInteractiveNativeResize());
  CHECK(engine.gesture().kind == GestureKind::kIdle);
  const auto* card1_after = FindCard(engine.layout(), 1);
  const auto* card2_after = FindCard(engine.layout(), 2);
  REQUIRE(card1_after && card2_after);
  CHECK(card1_after->bounds.x == 100);
  CHECK(card2_after->bounds.x > neighbor_initial.x);
  const auto pending = engine.native_geometry().Pending();
  REQUIRE(pending.size() == 1);
  CHECK(pending.front().window == 101);
  CHECK(pending.front().resize.requested == NativeExtent{576, 384});
  const auto settled_shown = engine.Project(46);
  const auto settled_pane =
      std::ranges::find(settled_shown.cards, Id{101}, &PresentedCard::window);
  REQUIRE(settled_pane != settled_shown.cards.end());
  CHECK(!settled_pane->interactive_native_resizing);
  const auto intents_snap = ProjectNativeCardIntents(
      settled_shown, {{101, "native-A"}}, pending, 0, false, std::nullopt,
      Mode::kMap, kViewport, 12, 1.0, 16);
  REQUIRE(intents_snap.has_value() && intents_snap->size() == 1);
  CHECK(intents_snap->front().size_policy == NativeSizePolicy::kRequestExtent);
  CHECK(intents_snap->front().preferred_width == "576");
  CHECK(intents_snap->front().preferred_height == "384");
}
void InteractiveNativeResizeFromLeftAndBoundaryClampNoSnap() {
  Policy policy;
  policy.reduced_motion = true;
  policy.resize_outset = 14;
  policy.resize_inside = 10;
  policy.resize_target = 56;
  Layout layout;
  layout.mode = Mode::kMap;
  layout.cards = {{1, {300, 120, 480, 320}, {101}}};
  layout.active = 1;
  layout.next_id = 200;
  CanvasEngine engine(layout, policy);
  engine.SetViewport(kViewport, 0);
  engine.SetNativeInteractiveResizeSupported(true);
  REQUIRE(engine.TrackNativeWindow(101));
  const NativeWindowGeometry geom{true, {480, 320}, {320, 240}, {640, 480}};
  REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, {geom, 1.0}}}, 1.0));
  const double right_anchor = FindCard(engine.layout(), 1)->bounds.right();
  const auto shown = engine.Project(10);
  const auto pane =
      std::ranges::find(shown.cards, Id{101}, &PresentedCard::window);
  REQUIRE(pane != shown.cards.end() && pane->native_body);
  const Bounds body0 = pane->native_body->bounds;
  const Point left_grip{pane->hits.resize_left.x + 4,
                        pane->hits.resize_left.y + pane->hits.resize_left.height - 4};
  REQUIRE(engine.PointerDown(left_grip, 1, 1, 10));
  REQUIRE(engine.gesture().kind == GestureKind::kMapResize);
  REQUIRE(engine.gesture().resize_from_left);
  REQUIRE(engine.BeginInteractiveNativeResize(
      101, true, {body0.right(), body0.y}));
  REQUIRE(engine.OnInteractiveNativeResizeStarted(101, {480, 320}, body0));
  const auto intents_mid = ProjectNativeCardIntents(
      engine.Project(15), {{101, "native-A"}}, {}, 101, true,
      Point{body0.right(), body0.y}, Mode::kMap, kViewport, 12, 1.0, 16);
  REQUIRE(intents_mid.has_value() && intents_mid->size() == 1);
  CHECK(intents_mid->front().anchor_mode == NativeAnchorMode::kTopRight);
  // Release clamped right at minimum 320x240: nearest 24px grid 312x240 clamps
  // back to 320x240 -> NO snap intent emitted, right anchor preserved!
  InteractiveResizeEnd end_ev;
  end_ev.reason = InteractiveResizeEndReason::kReleased;
  end_ev.final_extent = {320, 240};
  REQUIRE(engine.OnInteractiveNativeResizeEnded(101, end_ev, 20));
  CHECK(engine.native_geometry().Pending().empty());
  const auto* card = FindCard(engine.layout(), 1);
  REQUIRE(card);
  CHECK(std::abs(card->bounds.right() - right_anchor) < 1e-6);
  CHECK(card->bounds.width == 320 && card->bounds.height == 240);

  // Arbitrary min/max boundaries (min=300 % 24 = 12 -> 312, max=650 % 24 = 2 -> 648)
  // MUST stay clamped at their boundary rather than snapping off-limit.
  const NativeWindowGeometry tight_geom{true, {480, 320}, {300, 240}, {650, 480}};
  REQUIRE(engine.UpdateNativeWindowGeometry({1, 1}, 101, {tight_geom, 1.0}));
  for (const double clamped_w : {300.0, 650.0}) {
    const auto s = engine.Project(30);
    const auto p = std::ranges::find(s.cards, Id{101}, &PresentedCard::window);
    REQUIRE(p != s.cards.end() && p->native_body);
    const Point grip{p->hits.resize.x + p->hits.resize.width - 4,
                     p->hits.resize.y + p->hits.resize.height - 4};
    REQUIRE(engine.PointerDown(grip, 1, 1, 30));
    REQUIRE(engine.BeginInteractiveNativeResize(
        101, false, {p->native_body->bounds.x, p->native_body->bounds.y}));
    REQUIRE(engine.OnInteractiveNativeResizeStarted(101, {480, 320},
                                                    p->native_body->bounds));
    InteractiveResizeEnd boundary_end;
    boundary_end.reason = InteractiveResizeEndReason::kReleased;
    boundary_end.final_extent = {clamped_w, 360};
    REQUIRE(engine.OnInteractiveNativeResizeEnded(101, boundary_end, 35));
    CHECK(engine.native_geometry().Pending().empty());
    CHECK(FindCard(engine.layout(), 1)->bounds.width == clamped_w);
  }

  // !native_body fallback in ProjectNativeCardIntents must include dip_to_logical
  // in scale (240 / 480 * 1.5 * 256 = 192, not 128).
  Presentation fallback_scene;
  fallback_scene.native_placement_ready = true;
  PresentedCard fallback_card;
  fallback_card.card = 1;
  fallback_card.window = 101;
  fallback_card.opacity = 1.0;
  fallback_card.hits.content = {100, 120, 240, 160};
  fallback_card.content_extent = {0, 0, 480, 320};
  fallback_scene.cards.push_back(fallback_card);
  const auto scaled_intents = ProjectNativeCardIntents(
      fallback_scene, {{101, "native-A"}}, {}, 0, false, std::nullopt,
      Mode::kMap, kViewport, 12, 1.5, 16);
  REQUIRE(scaled_intents.has_value() && scaled_intents->size() == 1);
  CHECK(scaled_intents->front().scale == 192);
}
void InteractiveNativeResizeRevocationsSkipSnapAndRestore() {
  for (const auto reason : {
           InteractiveResizeEndReason::kCancelled,
           InteractiveResizeEndReason::kRefused,
           InteractiveResizeEndReason::kSessionLocked,
           InteractiveResizeEndReason::kSeatGrab,
           InteractiveResizeEndReason::kNativeFullscreen,
           InteractiveResizeEndReason::kWindowClosed,
           InteractiveResizeEndReason::kUnavailable,
           InteractiveResizeEndReason::kLimitsFixed,
           InteractiveResizeEndReason::kSessionEnded,
       }) {
    Policy policy;
    policy.reduced_motion = true;
    policy.resize_outset = 14;
    policy.resize_inside = 10;
    policy.resize_target = 56;
    Layout layout;
    layout.mode = Mode::kMap;
    layout.cards = {{1, {100, 120, 480, 320}, {101}}};
    layout.active = 1;
    layout.next_id = 200;
    CanvasEngine engine(layout, policy);
    engine.SetViewport(kViewport, 0);
    engine.SetNativeInteractiveResizeSupported(true);
    REQUIRE(engine.TrackNativeWindow(101));
    const NativeWindowGeometry geom{true, {480, 320}, {320, 240}, {640, 480}};
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, {geom, 1.0}}}, 1.0));
    const auto shown = engine.Project(10);
    const auto pane =
        std::ranges::find(shown.cards, Id{101}, &PresentedCard::window);
    REQUIRE(pane != shown.cards.end() && pane->native_body);
    const Bounds body0 = pane->native_body->bounds;
    const Point grip{pane->hits.resize.x + pane->hits.resize.width - 4,
                     pane->hits.resize.y + pane->hits.resize.height - 4};
    REQUIRE(engine.PointerDown(grip, 1, 1, 10));
    REQUIRE(engine.BeginInteractiveNativeResize(101, false, {body0.x, body0.y}));
    if (reason != InteractiveResizeEndReason::kRefused)
      REQUIRE(engine.OnInteractiveNativeResizeStarted(101, {480, 320}, body0));
    InteractiveResizeEnd end_ev;
    end_ev.reason = reason;
    // Off-grid 461x330: non-released reasons MUST NOT trigger 24px snap.
    if (reason != InteractiveResizeEndReason::kRefused &&
        reason != InteractiveResizeEndReason::kWindowClosed &&
        reason != InteractiveResizeEndReason::kUnavailable &&
        reason != InteractiveResizeEndReason::kSessionEnded) {
      end_ev.final_extent = {461, 330};
    }
    REQUIRE(engine.OnInteractiveNativeResizeEnded(101, end_ev, 20));
    CHECK(!engine.HasActiveInteractiveNativeResize());
    CHECK(engine.gesture().kind == GestureKind::kIdle);
    CHECK(engine.native_geometry().Pending().empty());
    const auto after = engine.Project(25);
    const auto after_pane =
        std::ranges::find(after.cards, Id{101}, &PresentedCard::window);
    if (after_pane != after.cards.end())
      CHECK(!after_pane->interactive_native_resizing);
  }
}
void AsyncCardGeometryUpdatesWithoutConfigureBumpAndPanZoomTransform() {
  Policy policy;
  policy.reduced_motion = true;
  Layout layout;
  layout.mode = Mode::kMap;
  layout.cards = {{1, {100, 120, 480, 320}, {101}}};
  layout.active = 1;
  layout.next_id = 200;
  CanvasEngine engine(layout, policy);
  engine.SetViewport(kViewport, 0);
  REQUIRE(engine.TrackNativeWindow(101));
  const NativeWindowGeometry geom0{true, {480, 320}, {320, 240}, {640, 480}};
  REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, {geom0, 1.0}}}, 1.0));

  // Asynchronous card_geometry updates extent on the SAME epoch (serial 1)
  // without bumping configure.
  const NativeWindowGeometry geom1{true, {520, 360}, {320, 240}, {640, 480}};
  REQUIRE(engine.UpdateNativeWindowGeometry({1, 1}, 101, {geom1, 1.0}));
  CHECK(engine.native_geometry().epoch() == NativeGeometryEpoch{1, 1});
  const auto* card = FindCard(engine.layout(), 1);
  REQUIRE(card);
  CHECK(card->bounds.width == 520 && card->bounds.height == 360);

  // Decimal formatter/parser round-trip check (including -0.0 signbit guard).
  CHECK(FormatNativeDecimal(0.0) == "0");
  CHECK(FormatNativeDecimal(-0.0).empty());
  CHECK(FormatNativeDecimal(576.0) == "576");
  CHECK(ParseNativeDecimal("576.25") == 576.25);
  CHECK(!ParseNativeDecimal("-0"));
  CHECK(!ParseNativeDecimal("01"));

  // Pan/zoom wheel stays Browser-driven and unchanged outside drag.
  const double cam_x_before = engine.layout().camera_x;
  engine.Wheel(2.0, 0.0, 50);
  CHECK(engine.layout().camera_x != cam_x_before);
}
void FocusZoomEnterExitRequestsExtentWithoutPureDisplayHold() {
  Policy policy;
  policy.reduced_motion = true;
  Layout layout;
  layout.cards = {{1, {100, 120, 480, 320}, {101}}};
  layout.active = 1;
  CanvasEngine engine(layout, policy);
  engine.SetViewport({0, 0, 2560, 1440}, 0);
  REQUIRE(engine.TrackNativeWindow(101));
  const NativeWindowConstraint gtk{{true, {480, 320}, {320, 240}, {640, 480}}, 1};
  REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, gtk}}, 1));

  // Enter Focus: first frame keeps observed extent, interactive chrome, and
  // edit_ready while carrying kRequestExtent + kCenter on place_card.
  engine.Perform(Action::kFocus, 10);
  const auto focus_frame = engine.PrepareNativeFrame(10);
  REQUIRE(focus_frame && focus_frame->resizes.size() == 1 &&
          focus_frame->presentation.cards.size() == 1 &&
          focus_frame->presentation.cards[0].native_body);
  CHECK(focus_frame->frame.edit_ready);
  CHECK(focus_frame->presentation.cards[0].interactive);
  CHECK(focus_frame->presentation.cards[0].native_body->logical_extent ==
        Bounds{0, 0, 480, 320});
  CHECK(focus_frame->resizes[0].resize.requested == NativeExtent{640, 480});
  const auto focus_intents = ProjectNativeCardIntents(
      focus_frame->presentation, {{101, "gtk-app"}}, focus_frame->resizes, 0,
      false, std::nullopt, Mode::kFocus, {0, 0, 2560, 1440}, 0, 1, 16);
  REQUIRE(focus_intents && focus_intents->size() == 1);
  CHECK((*focus_intents)[0].anchor_mode == NativeAnchorMode::kCenter);
  CHECK((*focus_intents)[0].size_policy == NativeSizePolicy::kRequestExtent);
  CHECK((*focus_intents)[0].preferred_width == "640");
  CHECK((*focus_intents)[0].preferred_height == "480");
  REQUIRE(engine.ConsumeNativeResizeIntent(101, focus_frame->resizes[0].sequence));
  CHECK(engine.native_geometry().Pending().empty());
  CHECK(engine.native_geometry().HasResizeIntent(101));
  const auto follow_frame = engine.PrepareNativeFrame(15);
  REQUIRE(follow_frame && follow_frame->resizes.empty());
  const auto follow_intents = ProjectNativeCardIntents(
      follow_frame->presentation, {{101, "gtk-app"}}, follow_frame->resizes, 0,
      false, std::nullopt, Mode::kFocus, {0, 0, 2560, 1440}, 0, 1, 16);
  REQUIRE(follow_intents && follow_intents->size() == 1);
  CHECK((*follow_intents)[0].size_policy == NativeSizePolicy::kFollowNative);

  // Tall card exiting Focus carries shortened Map kRequestExtent on the VERY
  // FIRST Map frame with zero pure-display hold.
  Layout tall_layout;
  tall_layout.cards = {{1, {100, 100, 600, 1200}, {101}}};
  tall_layout.active = 1;
  CanvasEngine tall_engine(tall_layout, policy);
  tall_engine.SetViewport({0, 0, 2560, 1440}, 0);
  REQUIRE(tall_engine.TrackNativeWindow(101));
  const NativeWindowConstraint tall{{true, {600, 1200}, {200, 200}, {1200, 1400}}, 1};
  REQUIRE(tall_engine.PublishNativeGeometry({1, 1}, {{101, tall}}, 1));
  tall_engine.Perform(Action::kFocus, 10);
  const auto tall_focus = tall_engine.PrepareNativeFrame(10);
  REQUIRE(tall_focus && tall_focus->resizes.size() == 1);
  tall_engine.Perform(Action::kMap, 20);
  const auto first_map = tall_engine.PrepareNativeFrame(20);
  REQUIRE(first_map && first_map->resizes.size() == 1 &&
          first_map->presentation.cards.size() == 1 &&
          first_map->presentation.cards[0].native_body);
  CHECK(first_map->frame.edit_ready);
  CHECK(first_map->presentation.cards[0].interactive);
  CHECK(first_map->presentation.cards[0].native_body->logical_extent ==
        Bounds{0, 0, 600, 1200});
  CHECK(first_map->resizes[0].resize.requested.height < 1200);
}
void ReleaseSnapRequestsExtentWithoutProposalQueue() {
  Policy policy;
  policy.reduced_motion = true;
  policy.resize_outset = 14;
  policy.resize_inside = 10;
  policy.resize_target = 56;
  Layout layout;
  layout.cards = {{1, {100, 120, 480, 320}, {101}}};
  layout.active = 1;
  CanvasEngine engine(layout, policy);
  engine.SetViewport(kViewport, 0);
  engine.SetNativeInteractiveResizeSupported(true);
  REQUIRE(engine.TrackNativeWindow(101));
  const NativeWindowGeometry geom{true, {480, 320}, {320, 240}, {640, 480}};
  REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, {geom, 1.0}}}, 1.0));
  const auto shown = engine.Project(10);
  const auto pane = std::ranges::find(shown.cards, Id{101}, &PresentedCard::window);
  REQUIRE(pane != shown.cards.end() && pane->native_body);
  const Point grip{pane->hits.resize.x + pane->hits.resize.width - 4,
                   pane->hits.resize.y + pane->hits.resize.height - 4};
  REQUIRE(engine.PointerDown(grip, 1, 1, 10));
  REQUIRE(engine.BeginInteractiveNativeResize(
      101, false, {pane->native_body->bounds.x, pane->native_body->bounds.y}));
  REQUIRE(engine.OnInteractiveNativeResizeStarted(101, {480, 320},
                                                  pane->native_body->bounds));
  InteractiveResizeEnd end_ev;
  end_ev.reason = InteractiveResizeEndReason::kReleased;
  end_ev.final_extent = {581, 390};
  REQUIRE(engine.OnInteractiveNativeResizeEnded(101, end_ev, 20));
  const auto snap_frame = engine.PrepareNativeFrame(20);
  REQUIRE(snap_frame && snap_frame->resizes.size() == 1 &&
          snap_frame->presentation.cards.size() == 1 &&
          snap_frame->presentation.cards[0].native_body);
  CHECK(snap_frame->frame.edit_ready);
  CHECK(snap_frame->presentation.cards[0].interactive);
  CHECK(snap_frame->presentation.cards[0].native_body->logical_extent ==
        Bounds{0, 0, 581, 390});
  CHECK(snap_frame->resizes[0].resize.requested == NativeExtent{576, 384});
  REQUIRE(engine.ConsumeNativeResizeIntent(101, snap_frame->resizes[0].sequence));
  CHECK(!engine.ConsumeNativeResizeIntent(101, snap_frame->resizes[0].sequence));
  CHECK(engine.native_geometry().Pending().empty());
  CHECK(engine.native_geometry().HasResizeIntent(101));
  const NativeWindowGeometry snapped{true, {576, 384}, {320, 240}, {640, 480}};
  REQUIRE(engine.UpdateNativeWindowGeometry({1, 1}, 101, {snapped, 1.0}));
  CHECK(!engine.native_geometry().HasResizeIntent(101));
}
void DividerResizeEmitsConcurrentRequestsForAllNativePanes() {
  Policy policy;
  policy.reduced_motion = true;
  Layout layout;
  layout.cards = {{1, {100, 100, 500, 600}, {101}},
                  {2, {800, 100, 500, 600}, {102}}};
  layout.active = 1;
  CanvasEngine engine(layout, policy);
  engine.SetViewport(kViewport, 0);
  REQUIRE(engine.TrackNativeWindow(101) && engine.TrackNativeWindow(102));
  const NativeWindowConstraint native{{true, {500, 600}, {200, 150}, {1200, 1000}}, 1};
  REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, native}, {102, native}}, 1));
  engine.Perform(Action::kTileAll, 10);
  const auto shown = engine.Project(10);
  REQUIRE(!shown.dividers.empty());
  REQUIRE(engine.MoveDividerByKeyboard(shown.dividers.front().node, 40, 20));
  const auto divider_frame = engine.PrepareNativeFrame(20);
  REQUIRE(divider_frame && divider_frame->resizes.size() == 2);
  CHECK(divider_frame->frame.edit_ready);
  for (const auto& card : divider_frame->presentation.cards) {
    CHECK(card.interactive);
    REQUIRE(card.native_body.has_value());
    CHECK(card.native_body->logical_extent == Bounds{0, 0, 500, 600});
  }
  const auto intents = ProjectNativeCardIntents(
      divider_frame->presentation, {{101, "app-a"}, {102, "app-b"}},
      divider_frame->resizes, 0, false, std::nullopt, Mode::kMultitask,
      kViewport, 12, 1, 16);
  REQUIRE(intents && intents->size() == 2);
  CHECK((*intents)[0].size_policy == NativeSizePolicy::kRequestExtent);
  CHECK((*intents)[1].size_policy == NativeSizePolicy::kRequestExtent);
}
void RapidSequentialFocusAndDividerRequestsReplaceDispatchedTarget() {
  Policy policy;
  policy.reduced_motion = true;
  Layout layout;
  layout.cards = {{1, {100, 100, 480, 320}, {101}},
                  {2, {800, 100, 480, 320}, {102}}};
  layout.active = 1;
  CanvasEngine engine(layout, policy);
  engine.SetViewport(kViewport, 0);
  REQUIRE(engine.TrackNativeWindow(101) && engine.TrackNativeWindow(102));
  const NativeWindowConstraint native{{true, {480, 320}, {200, 150}, {1200, 900}}, 1};
  REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, native}, {102, native}}, 1));

  engine.Perform(Action::kFocus, 10);
  const auto focus_frame = engine.PrepareNativeFrame(10);
  REQUIRE(focus_frame && focus_frame->resizes.size() == 1);
  const auto focus_target = focus_frame->resizes[0].resize.requested;
  REQUIRE(engine.ConsumeNativeResizeIntent(101, focus_frame->resizes[0].sequence));
  CHECK(engine.native_geometry().Pending().empty());

  // Immediately tile and move divider before any app reply: fresher target
  // replaces the dispatched Focus intent without stalling.
  engine.Perform(Action::kTileAll, 20);
  const auto shown = engine.Project(20);
  REQUIRE(!shown.dividers.empty());
  REQUIRE(engine.MoveDividerByKeyboard(shown.dividers.front().node, 40, 25));
  const auto divider_frame = engine.PrepareNativeFrame(25);
  REQUIRE(divider_frame && divider_frame->resizes.size() == 2);
  const auto first_it = std::ranges::find(
      divider_frame->resizes, Id{101}, &NativeResizeIntent::window);
  REQUIRE(first_it != divider_frame->resizes.end());
  CHECK(first_it->resize.requested != focus_target);
}
void KeyboardResizeRequestsExtentWithoutMutatingObservedPose() {
  Policy policy;
  policy.reduced_motion = true;
  Layout layout;
  layout.cards = {{1, {100, 120, 320, 200}, {101}}};
  layout.active = 1;
  CanvasEngine engine(layout, policy);
  engine.SetViewport(kViewport, 0);
  REQUIRE(engine.TrackNativeWindow(101));
  NativeWindowConstraint native{{true, {320, 200}, {200, 150}, {600, 400}}, 1};
  REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, native}}, 1));

  REQUIRE(engine.ResizeWindowByKeyboard(101, {200, 100}, 10));
  const auto step_first = engine.PrepareNativeFrame(10);
  REQUIRE(step_first && step_first->resizes.size() == 1 &&
          step_first->presentation.cards.size() == 1 &&
          step_first->presentation.cards[0].native_body);
  CHECK(step_first->frame.edit_ready);
  CHECK(step_first->presentation.cards[0].interactive);
  CHECK(step_first->presentation.cards[0].native_body->logical_extent ==
        Bounds{0, 0, 320, 200});
  CHECK(step_first->resizes[0].resize.requested == NativeExtent{520, 300});
  REQUIRE(engine.ConsumeNativeResizeIntent(101, step_first->resizes[0].sequence));

  // Subsequent keyboard resize step replaces dispatched target immediately.
  REQUIRE(engine.ResizeWindowByKeyboard(101, {-100, -40}, 20));
  const auto step_second = engine.PrepareNativeFrame(20);
  REQUIRE(step_second && step_second->resizes.size() == 1);
  CHECK(step_second->resizes[0].resize.requested == NativeExtent{420, 260});
  REQUIRE(engine.ConsumeNativeResizeIntent(101, step_second->resizes[0].sequence));

  // New configure observation + immediate keyboard resize needs zero pure-display hold.
  native.geometry.extent = {420, 260};
  REQUIRE(engine.PublishNativeGeometry({1, 2}, {{101, native}}, 1));
  REQUIRE(engine.ResizeWindowByKeyboard(101, {80, 40}, 30));
  const auto after_publish = engine.PrepareNativeFrame(30);
  REQUIRE(after_publish && after_publish->resizes.size() == 1);
  CHECK(after_publish->resizes[0].resize.requested == NativeExtent{500, 300});
}
void OmittedAndPreviewNativeCardsNeverEmitPlaceCardIntent() {
  Policy policy;
  policy.reduced_motion = true;
  // 1. Out-of-limits card stays omitted with zero pending recovery intent and
  // zero place_card intents until the app commits a legal extent.
  {
    Layout layout;
    layout.cards = {{1, {100, 100, 500, 400}, {101}}};
    layout.active = 1;
    CanvasEngine engine(layout, policy);
    engine.SetViewport(kViewport, 0);
    REQUIRE(engine.TrackNativeWindow(101));
    NativeWindowConstraint native{{true, {500, 400}, {}, {}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, native}}, 1));

    native.geometry.minimum = native.geometry.maximum = {300, 200};
    REQUIRE(engine.UpdateNativeWindowGeometry({1, 1}, 101, native));
    const auto omitted = engine.PrepareNativeFrame(10);
    REQUIRE(omitted);
    CHECK(omitted->presentation.cards.empty());
    CHECK(omitted->resizes.empty());
    CHECK(engine.native_geometry().Pending().empty());
    const auto omitted_intents = ProjectNativeCardIntents(
        omitted->presentation, {{101, "app-a"}}, omitted->resizes, 0, false,
        std::nullopt, Mode::kMap, kViewport, 12, 1, 16);
    REQUIRE(omitted_intents && omitted_intents->empty());

    native.geometry.extent = {300, 200};
    REQUIRE(engine.UpdateNativeWindowGeometry({1, 1}, 101, native));
    const auto* card = FindCard(engine.layout(), 1);
    REQUIRE(card);
    CHECK(card->bounds.width == 300 && card->bounds.height == 200);
    const auto restored = engine.PrepareNativeFrame(20);
    REQUIRE(restored && restored->presentation.cards.size() == 1);
    const auto restored_intents = ProjectNativeCardIntents(
        restored->presentation, {{101, "app-a"}}, restored->resizes, 0, false,
        std::nullopt, Mode::kMap, kViewport, 12, 1, 16);
    REQUIRE(restored_intents && restored_intents->size() == 1);
    CHECK((*restored_intents)[0].identifier == "app-a");
    CHECK((*restored_intents)[0].size_policy == NativeSizePolicy::kFollowNative);
  }
  // 2. Offscreen card keeps its resize intent unsent until panned on-screen.
  {
    Layout layout;
    layout.cards = {{1, {100, 100, 500, 400}, {101}}};
    layout.active = 1;
    CanvasEngine engine(layout, policy);
    engine.SetViewport(kViewport, 0);
    REQUIRE(engine.TrackNativeWindow(101));
    const NativeWindowConstraint native{{true, {500, 400}, {}, {}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, native}}, 1));

    REQUIRE(engine.PlaceMapWindow(101, {10000, 100, 700, 500}, 10));
    const auto offscreen = engine.PrepareNativeFrame(10);
    REQUIRE(offscreen);
    CHECK(offscreen->presentation.cards.empty());
    CHECK(offscreen->resizes.empty());
    CHECK(engine.native_geometry().Pending().size() == 1);
    const auto offscreen_intents = ProjectNativeCardIntents(
        offscreen->presentation, {{101, "app-a"}}, offscreen->resizes, 0, false,
        std::nullopt, Mode::kMap, kViewport, 12, 1, 16);
    REQUIRE(offscreen_intents && offscreen_intents->empty());

    REQUIRE(engine.FrameWindow(101, 20));
    const auto visible = engine.PrepareNativeFrame(20);
    REQUIRE(visible && visible->presentation.cards.size() == 1 &&
            visible->resizes.size() == 1);
    const auto visible_intents = ProjectNativeCardIntents(
        visible->presentation, {{101, "app-a"}}, visible->resizes, 0, false,
        std::nullopt, Mode::kMap, kViewport, 12, 1, 16);
    REQUIRE(visible_intents && visible_intents->size() == 1);
    CHECK((*visible_intents)[0].size_policy == NativeSizePolicy::kRequestExtent);
    CHECK((*visible_intents)[0].preferred_width == "700");
    CHECK((*visible_intents)[0].preferred_height == "500");
  }
  // 3. Stacked native card in an open stack spread (preview_cards) emits zero
  // resizes and zero place_card intents until the spread gathers.
  {
    Layout layout;
    layout.cards = {{1, {100, 100, 500, 400}, {102, 101}}};
    layout.active = 1;
    CanvasEngine engine(layout, policy);
    engine.SetViewport(kViewport, 0);
    REQUIRE(engine.TrackNativeWindow(101));
    const NativeWindowConstraint native{{true, {500, 400}, {}, {}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, native}}, 1));

    REQUIRE(engine.ResizeWindowByKeyboard(101, {100, 60}, 10));
    engine.Perform(Action::kStackSpread, 20);
    REQUIRE(engine.stack_spread_open());
    const auto spread = engine.PrepareNativeFrame(20);
    REQUIRE(spread && spread->presentation.stack_spread.has_value());
    CHECK(spread->resizes.empty());
    const auto spread_intents = ProjectNativeCardIntents(
        spread->presentation, {{101, "app-a"}}, spread->resizes, 0, false,
        std::nullopt, Mode::kMap, kViewport, 12, 1, 16);
    REQUIRE(spread_intents && spread_intents->empty());

    engine.Perform(Action::kStackSpread, 30);
    REQUIRE(!engine.stack_spread_open());
    const auto gathered = engine.PrepareNativeFrame(30);
    REQUIRE(gathered && gathered->resizes.size() == 1);
    const auto gathered_intents = ProjectNativeCardIntents(
        gathered->presentation, {{101, "app-a"}}, gathered->resizes, 0, false,
        std::nullopt, Mode::kMap, kViewport, 12, 1, 16);
    REQUIRE(gathered_intents && gathered_intents->size() == 1);
    CHECK((*gathered_intents)[0].size_policy == NativeSizePolicy::kRequestExtent);
    CHECK((*gathered_intents)[0].preferred_width == "600");
    CHECK((*gathered_intents)[0].preferred_height == "460");
  }
}
void PrepareNativeFrameSkipsUnplaceableIntentsAndNeverFreezesOnNativeRefit() {
  Policy policy;
  policy.reduced_motion = true;
  policy.linking_enabled = true;
  // Way 1: OnInteractiveNativeResizeEnded layout repair failure on kReleased
  // with off-grid final_extent must discard intents, skip snap, and never
  // freeze PrepareNativeFrame for healthy sibling card 102.
  {
    Layout layout;
    layout.cards = {{1, {100, 100, 480, 320}, {101}},
                    {2, {600, 100, 300, 400}, {102}},
                    {3, {600, 500, 300, 400}, {103}}};
    layout.map_docks = {{10, 2, 3, Axis::kDown, 2}};
    layout.active = 1;
    CanvasEngine engine(layout, policy);
    engine.SetViewport(kViewport, 0);
    engine.SetNativeInteractiveResizeSupported(true);
    REQUIRE(engine.TrackNativeWindow(101) && engine.TrackNativeWindow(102));
    const NativeWindowConstraint a{{true, {480, 320}, {200, 150}, {900, 800}}, 1};
    const NativeWindowConstraint b{{true, {300, 400}, {200, 150}, {900, 800}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, a}, {102, b}}, 1));
    const auto scene = engine.Project(10);
    const auto pane = std::ranges::find(scene.cards, Id{101}, &PresentedCard::window);
    REQUIRE(pane != scene.cards.end() && pane->native_body);
    const Point press{pane->hits.resize.x + pane->hits.resize.width / 2,
                      pane->hits.resize.y + pane->hits.resize.height / 2};
    REQUIRE(engine.PointerDown(press, 1, 1, 20));
    REQUIRE(engine.BeginInteractiveNativeResize(
        101, false, {pane->native_body->bounds.x, pane->native_body->bounds.y}));
    // Expanding 101 to 581x390 overlaps docked card 2 (y=100..500) without
    // touching card 3 (y=500..900), failing ValidateRuntimeLayout on repair.
    REQUIRE(engine.OnInteractiveNativeResizeEnded(
        101, {InteractiveResizeEndReason::kReleased, {581, 390}, {}}, 30));
    CHECK(engine.NativeWindowNeedsRefit(101));
    CHECK(engine.native_geometry().Pending().empty());
    const auto frame = engine.PrepareNativeFrame(30);
    CHECK(frame.has_value());
    if (frame) {
      CHECK(std::ranges::any_of(frame->presentation.cards,
                                [](const auto& c) { return c.window == 102; }));
    }
  }
  // Way 2 & Way 3: undrawable + out-of-limits observation puts 101 into
  // native_refit_; PlaceMapWindow and ResizeWindowByKeyboard refuse on 101,
  // and PrepareNativeFrame keeps presenting healthy sibling 102.
  {
    Layout layout;
    layout.cards = {{1, {100, 100, 500, 400}, {101}},
                    {2, {800, 100, 400, 300}, {102}}};
    layout.active = 1;
    CanvasEngine engine(layout, policy);
    engine.SetViewport(kViewport, 0);
    REQUIRE(engine.TrackNativeWindow(101) && engine.TrackNativeWindow(102));
    NativeWindowConstraint a{{true, {500, 400}, {}, {}}, 1};
    NativeWindowConstraint b{{true, {400, 300}, {}, {}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, a}, {102, b}}, 1));
    a.geometry.extent.width = 8388608;
    a.geometry.maximum = {600, 500};
    b.geometry.extent = {420, 300};
    REQUIRE(engine.PublishNativeGeometry({1, 2}, {{101, a}, {102, b}}, 1));
    CHECK(engine.NativeWindowNeedsRefit(101));
    CHECK(engine.native_geometry().Pending().empty());
    const auto frame = engine.PrepareNativeFrame(10);
    CHECK(frame.has_value());
    if (frame) {
      CHECK(std::ranges::any_of(frame->presentation.cards,
                                [](const auto& c) { return c.window == 102; }));
    }
    // Way 3: PlaceMapWindow and ResizeWindowByKeyboard refuse on native_refit_.
    CHECK(!engine.PlaceMapWindow(101, {100, 100, 520, 400}, 20));
    CHECK(!engine.ResizeWindowByKeyboard(101, {40, 20}, 25));
    CHECK(engine.native_geometry().Pending().empty());
    const auto after_refuse = engine.PrepareNativeFrame(25);
    CHECK(after_refuse.has_value());
    if (after_refuse) {
      CHECK(std::ranges::any_of(after_refuse->presentation.cards,
                                [](const auto& c) { return c.window == 102; }));
    }
  }
  // Pending intent + incompatible dock observation puts 101 into native_refit_
  // without stalling PrepareNativeFrame for healthy sibling 102/103.
  {
    Layout layout;
    layout.cards = {{1, {100, 100, 500, 600}, {101}},
                    {2, {600, 100, 500, 600}, {102}},
                    {3, {1300, 100, 400, 300}, {103}}};
    layout.map_docks = {{10, 1, 2, Axis::kAcross, 2}};
    layout.active = 1;
    CanvasEngine engine(layout, policy);
    engine.SetViewport(kViewport, 0);
    REQUIRE(engine.TrackNativeWindow(101) && engine.TrackNativeWindow(102) &&
            engine.TrackNativeWindow(103));
    NativeWindowConstraint a{{true, {500, 600}, {200, 150}, {1200, 1000}}, 1};
    const NativeWindowConstraint b{{true, {500, 600}, {200, 150}, {1200, 1000}}, 1};
    const NativeWindowConstraint c{{true, {400, 300}, {200, 150}, {1200, 1000}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, a}, {102, b}, {103, c}}, 1));
    engine.Perform(Action::kFocus, 10);
    const auto focus_req = engine.PrepareNativeFrame(10);
    REQUIRE(focus_req);
    const auto intent_101 = std::ranges::find(
        focus_req->resizes, Id{101}, &NativeResizeIntent::window);
    REQUIRE(intent_101 != focus_req->resizes.end());
    REQUIRE(engine.ConsumeNativeResizeIntent(101, intent_101->sequence));
    a.geometry.extent.height = 700;
    REQUIRE(engine.UpdateNativeWindowGeometry({1, 1}, 101, a));
    CHECK(engine.NativeWindowNeedsRefit(101));
    engine.Perform(Action::kMap, 20);
    const auto frame = engine.PrepareNativeFrame(20);
    CHECK(frame.has_value());
    if (frame) {
      CHECK(std::ranges::any_of(frame->presentation.cards,
                                [](const auto& card) { return card.window == 102; }));
    }
  }
}
void BeginInteractiveResizeClearsDispatchedIntentAndIgnoredRequestNeverJumpsOnPan() {
  Policy policy;
  policy.reduced_motion = true;
  Layout layout;
  layout.cards = {{1, {100, 100, 360, 240}, {101}},
                  {2, {600, 100, 360, 240}, {102}}};
  layout.active = 1;
  CanvasEngine engine(layout, policy);
  engine.SetViewport(kViewport, 0);
  engine.SetNativeInteractiveResizeSupported(true);
  REQUIRE(engine.TrackNativeWindow(101) && engine.TrackNativeWindow(102));
  const NativeWindowConstraint native{{true, {360, 240}, {200, 150}, {800, 600}}, 1};
  REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, native}, {102, native}}, 1));

  // Queue a keyboard resize intent on 101, consume it (dispatched = true),
  // and keep the observed extent unchanged (app ignored it).
  REQUIRE(engine.ResizeWindowByKeyboard(101, {140, 80}, 10));
  const auto req = engine.PrepareNativeFrame(10);
  REQUIRE(req && req->resizes.size() == 1);
  REQUIRE(engine.ConsumeNativeResizeIntent(101, req->resizes[0].sequence));
  REQUIRE(engine.native_geometry().HasResizeIntent(101));
  REQUIRE(engine.native_geometry().Pending().empty());

  // 1. kMapPan and kMapMove (moving neighbor 102) must keep exact observed
  // 360x240 geometry on 101 instead of jumping to the ignored 500x320 target.
  REQUIRE(engine.PointerDown({500, 500}, 2, 1, 20));
  REQUIRE(engine.gesture().kind == GestureKind::kMapPan);
  engine.PointerMove({540, 500}, 25);
  const auto pan_frame = engine.Present(25);
  REQUIRE(pan_frame.native_geometry);
  CHECK(pan_frame.native_geometry->observations.at(101).geometry.extent ==
        NativeExtent{360, 240});
  engine.PointerUp({540, 500}, 2, 30);
  engine.Cancel(32);

  const auto shown = engine.Project(35);
  const auto neighbor = std::ranges::find(shown.cards, Id{102}, &PresentedCard::window);
  REQUIRE(neighbor != shown.cards.end());
  const Point title_pt{neighbor->hits.title.x + 10, neighbor->hits.title.y + 10};
  REQUIRE(engine.PointerDown(title_pt, 1, 1, 40));
  REQUIRE(engine.gesture().kind == GestureKind::kMapMove);
  engine.PointerMove({title_pt.x + 30, title_pt.y}, 45);
  const auto move_frame = engine.Present(45);
  REQUIRE(move_frame.native_geometry);
  CHECK(move_frame.native_geometry->observations.at(101).geometry.extent ==
        NativeExtent{360, 240});
  engine.PointerUp({title_pt.x + 30, title_pt.y}, 1, 50);

  // 2. Starting an interactive resize on 101 clears the prior dispatched
  // intent even if the interactive drag cancels with unchanged extent.
  const auto before_drag = engine.Project(55);
  const auto pane = std::ranges::find(before_drag.cards, Id{101}, &PresentedCard::window);
  REQUIRE(pane != before_drag.cards.end() && pane->native_body);
  const Point grip{pane->hits.resize.x + pane->hits.resize.width / 2,
                   pane->hits.resize.y + pane->hits.resize.height / 2};
  REQUIRE(engine.PointerDown(grip, 1, 1, 60));
  REQUIRE(engine.BeginInteractiveNativeResize(
      101, false, {pane->native_body->bounds.x, pane->native_body->bounds.y}));
  CHECK(!engine.native_geometry().HasResizeIntent(101));
  REQUIRE(engine.OnInteractiveNativeResizeEnded(
      101, {InteractiveResizeEndReason::kCancelled, {360, 240}, {}}, 65));
  CHECK(!engine.native_geometry().HasResizeIntent(101));
  CHECK(engine.native_geometry().Pending().empty());
}
void RestoreNativeResizeIntentRecoversSupersededAndConfigurationDiscards() {
  Policy policy;
  policy.reduced_motion = true;
  Layout layout;
  layout.cards = {{1, {100, 100, 480, 320}, {101}},
                  {2, {700, 100, 400, 300}, {102}}};
  layout.active = 1;
  CanvasEngine engine(layout, policy);
  engine.SetViewport(kViewport, 0);
  engine.SetNativeInteractiveResizeSupported(true);
  REQUIRE(engine.TrackNativeWindow(101) && engine.TrackNativeWindow(102));
  NativeWindowConstraint a{{true, {480, 320}, {200, 150}, {900, 800}}, 1};
  NativeWindowConstraint b{{true, {400, 300}, {200, 150}, {900, 800}}, 1};
  REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, a}, {102, b}}, 1));

  // 1. Consuming seq1 and restoring seq1 flips dispatched back to false so
  // PrepareNativeFrame re-emits seq1.
  engine.Perform(Action::kFocus, 10);
  const auto focus_first = engine.PrepareNativeFrame(10);
  REQUIRE(focus_first && focus_first->resizes.size() == 1);
  const std::uint64_t seq1 = focus_first->resizes[0].sequence;
  const NativeExtent focus_target = focus_first->resizes[0].resize.requested;
  REQUIRE(engine.ConsumeNativeResizeIntent(101, seq1));
  CHECK(engine.native_geometry().Pending().empty());
  CHECK(engine.RestoreNativeResizeIntent(101, seq1));
  CHECK(!engine.RestoreNativeResizeIntent(101, seq1));
  CHECK(engine.native_geometry().Pending().size() == 1);
  const auto reemitted = engine.PrepareNativeFrame(15);
  REQUIRE(reemitted && reemitted->resizes.size() == 1);
  CHECK(reemitted->resizes[0].sequence == seq1);
  CHECK(reemitted->resizes[0].resize.requested == focus_target);
  REQUIRE(engine.ConsumeNativeResizeIntent(101, seq1));

  // 2. Replacing seq1 with a newer target seq2 prevents stale seq1 from
  // restoring or perturbing seq2.
  engine.Perform(Action::kTileAll, 20);
  const auto tiled = engine.Project(20);
  REQUIRE(!tiled.dividers.empty());
  REQUIRE(engine.MoveDividerByKeyboard(tiled.dividers.front().node, 40, 25));
  const auto divider_frame = engine.PrepareNativeFrame(25);
  REQUIRE(divider_frame);
  const auto seq2_it = std::ranges::find(
      divider_frame->resizes, Id{101}, &NativeResizeIntent::window);
  REQUIRE(seq2_it != divider_frame->resizes.end());
  const std::uint64_t seq2 = seq2_it->sequence;
  CHECK(seq2 > seq1);
  CHECK(!engine.RestoreNativeResizeIntent(101, seq1));
  REQUIRE(engine.ConsumeNativeResizeIntent(101, seq2));
  CHECK(!engine.RestoreNativeResizeIntent(101, seq1));
  CHECK(std::ranges::none_of(engine.native_geometry().Pending(),
                             [](const auto& i) { return i.window == 101; }));

  // 3. Restoring an unsent Map 24 px release snap (581x390 -> 576x384,
  // from_left=true) right before an unrelated window 102 bumps configure(2)
  // preserves the snap intent across PublishNativeGeometry({1, 2}, ...).
  engine.Perform(Action::kMap, 30);
  const auto map_scene = engine.Project(30);
  const auto pane = std::ranges::find(map_scene.cards, Id{101}, &PresentedCard::window);
  REQUIRE(pane != map_scene.cards.end() && pane->native_body);
  const Point left_grip{pane->hits.resize_left.x + pane->hits.resize_left.width / 2,
                        pane->hits.resize_left.y + pane->hits.resize_left.height / 2};
  REQUIRE(engine.PointerDown(left_grip, 1, 1, 35));
  REQUIRE(engine.BeginInteractiveNativeResize(
      101, true, {pane->native_body->bounds.right(), pane->native_body->bounds.y}));
  REQUIRE(engine.OnInteractiveNativeResizeEnded(
      101, {InteractiveResizeEndReason::kReleased, {581, 390}, {}}, 40));
  const auto snap_frame = engine.PrepareNativeFrame(40);
  REQUIRE(snap_frame && snap_frame->resizes.size() == 1);
  CHECK(snap_frame->resizes[0].resize.requested == NativeExtent{576, 384});
  CHECK(snap_frame->resizes[0].from_left);
  REQUIRE(engine.ConsumeNativeResizeIntent(101, snap_frame->resizes[0].sequence));
  REQUIRE(engine.RestoreNativeResizeIntent(101, snap_frame->resizes[0].sequence));

  a.geometry.extent = {581, 390};
  b.geometry.extent = {420, 310};
  REQUIRE(engine.PublishNativeGeometry({1, 2}, {{101, a}, {102, b}}, 1));
  const auto epoch2_pending = engine.native_geometry().Pending();
  REQUIRE(epoch2_pending.size() == 1);
  CHECK(epoch2_pending[0].window == 101);
  CHECK(epoch2_pending[0].epoch == (NativeGeometryEpoch{1, 2}));
  CHECK(epoch2_pending[0].resize.requested == NativeExtent{576, 384});
  CHECK(epoch2_pending[0].from_left);
}
void AlternateAnswerAfterConsumedIntentNeverReRequests() {
  Policy policy;
  policy.reduced_motion = true;
  Layout layout;
  layout.cards = {{1, {100, 100, 2536, 1380}, {101}}};
  layout.active = 1;
  CanvasEngine engine(layout, policy);
  engine.SetViewport({0, 0, 2560, 1440}, 0);
  REQUIRE(engine.TrackNativeWindow(101));
  NativeWindowConstraint foot{{true, {2536, 1380}, {}, {}}, 1};
  REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, foot}}, 1));

  engine.Perform(Action::kFocus, 10);
  const auto focus_frame = engine.PrepareNativeFrame(10);
  REQUIRE(focus_frame && focus_frame->resizes.size() == 1);
  CHECK(focus_frame->resizes[0].resize.requested == NativeExtent{2560, 1400});
  REQUIRE(engine.ConsumeNativeResizeIntent(101, focus_frame->resizes[0].sequence));
  CHECK(engine.native_geometry().HasResizeIntent(101));

  // App replies asynchronously via card_geometry with cell-aligned 2556x1392:
  // clears dispatched intent and never re-requests 2560x1400.
  foot.geometry.extent = {2556, 1392};
  REQUIRE(engine.UpdateNativeWindowGeometry({1, 1}, 101, foot));
  CHECK(!engine.native_geometry().HasResizeIntent(101));
  CHECK(engine.native_geometry().Pending().empty());
  const auto steady = engine.PrepareNativeFrame(20);
  REQUIRE(steady && steady->resizes.empty());
  engine.Tick(30);
  CHECK(engine.native_geometry().Pending().empty());
}
void FirstPlacementSizesOversizedMapNativeAppAndRespectsLimits() {
  const Bounds host{0, 0, 2560, 1440};
  Policy policy;
  policy.reduced_motion = true;
  const double ceiling = MapMaxCardHeight(policy);
  const double expected_w = 2500.0 * (ceiling / 1416.0);
  const double expected_h = ceiling;
  const auto near = [](double a, double b, double eps = 1e-3) {
    return std::abs(a - b) < eps;
  };

  // 1. Primary repro via both BindNativeGeometry (steady session) and
  //    PublishNativeGeometry (epoch bump / session start): 2500x1416 native
  //    window in Map immediately requests 1994.566x1129.722 (floors to
  //    1994x1129 Wayland logical) while keeping observed 2500x1416 in the
  //    rendered frame, preserves intent across SetViewport/Tick, settles on
  //    1994x1129 without redundant Focus round-trip configures, settles on
  //    cell-aligned 1996x1136, and settles on ignored request + epoch bump.
  for (bool use_bind : {true, false}) {
#if defined(HOLODESK_WITH_GTEST)
    SCOPED_TRACE(use_bind ? "BindNativeGeometry" : "PublishNativeGeometry");
#endif
    Layout layout;
    layout.cards = {{1, {100, 100, 2500, 1457}, {101}},
                    {2, {2800, 100, 600, 400}, {202}}};
    layout.active = 1;
    CanvasEngine engine(layout, policy);
    engine.SetViewport(host, 0);
    if (use_bind) {
      REQUIRE(engine.PublishNativeGeometry({1, 1}, {}, 1));
    }
    REQUIRE(engine.TrackNativeWindow(101));
    NativeWindowConstraint foot{{true, {2500, 1416}, {7, 17}, {0, 0}}, 1};
    if (use_bind) {
      REQUIRE(engine.BindNativeGeometry({1, 1}, 101, foot));
    } else {
      REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, foot}}, 1));
    }

    const auto first = engine.PrepareNativeFrame(10);
    REQUIRE(first && first->resizes.size() == 1);
    const auto& req = first->resizes[0];
    CHECK(req.window == 101);
    CHECK(near(req.resize.requested.width, expected_w));
    CHECK(near(req.resize.requested.height, expected_h));
    CHECK(std::floor(req.resize.requested.width) == 1994.0);
    CHECK(std::floor(req.resize.requested.height) == 1129.0);
    const auto shown =
        std::ranges::find(first->presentation.cards, Id{101}, &PresentedCard::window);
    REQUIRE(shown != first->presentation.cards.end() && shown->native_body);
    CHECK(shown->native_body->logical_extent == Bounds{0, 0, 2500, 1416});

    const auto wire = ProjectNativeCardIntents(
        first->presentation, {{101, "foot"}}, first->resizes, 0, false,
        std::nullopt, Mode::kMap, host, 12, 1, 16);
    REQUIRE(wire && wire->size() == 1);
    CHECK((*wire)[0].anchor_mode == NativeAnchorMode::kTopLeft);
    CHECK((*wire)[0].size_policy == NativeSizePolicy::kRequestExtent);
    const auto wire_w = ParseNativeDecimal((*wire)[0].preferred_width);
    const auto wire_h = ParseNativeDecimal((*wire)[0].preferred_height);
    REQUIRE(wire_w && wire_h);
    CHECK(near(*wire_w, expected_w));
    CHECK(near(*wire_h, expected_h));
    CHECK(std::floor(*wire_w) == 1994.0);
    CHECK(std::floor(*wire_h) == 1129.0);

    // Intervening SetViewport / Tick before consumption preserves the pending
    // first-placement intent with the same sequence.
    engine.SetViewport({0, 0, 2400, 1400}, 15);
    engine.SetViewport(host, 16);
    engine.Tick(18);
    const auto after_reconcile = engine.native_geometry().Pending();
    REQUIRE(after_reconcile.size() == 1);
    CHECK(after_reconcile[0].sequence == req.sequence);

    // Epoch bump before consumption preserves the unsent first-placement intent.
    {
      auto epoch_bumped = engine;
      REQUIRE(epoch_bumped.PublishNativeGeometry({1, 2}, {{101, foot}}, 1));
      const auto bumped_pending = epoch_bumped.native_geometry().Pending();
      REQUIRE(bumped_pending.size() == 1);
      CHECK(bumped_pending[0].epoch == NativeGeometryEpoch{1, 2});
      CHECK(near(bumped_pending[0].resize.requested.width, expected_w));
      CHECK(near(bumped_pending[0].resize.requested.height, expected_h));
    }

    // Branch A: app accepts 1994x1129 -> settles, and subsequent Focus round
    // trips emit zero extra Map configure and keep 1994x1129.
    {
      auto accepted = engine;
      REQUIRE(accepted.ConsumeNativeResizeIntent(101, req.sequence));
      auto committed = foot;
      committed.geometry.extent = {1994, 1129};
      REQUIRE(accepted.UpdateNativeWindowGeometry({1, 1}, 101, committed));
      CHECK(accepted.native_geometry().Pending().empty());
      const auto* card = FindCard(accepted.layout(), 1);
      REQUIRE(card);
      CHECK(card->bounds.width == 1994 && card->bounds.height == 1129);

      // Focus round trip on another card -> back to Map: zero extra configure.
      REQUIRE(accepted.PerformForWindow(202, Action::kFocus, 25));
      accepted.Perform(Action::kMap, 30);
      const auto after_other_focus = accepted.PrepareNativeFrame(30);
      REQUIRE(after_other_focus && after_other_focus->resizes.empty());
      const auto other_wire = ProjectNativeCardIntents(
          after_other_focus->presentation, {{101, "foot"}},
          after_other_focus->resizes, 0, false, std::nullopt, Mode::kMap, host,
          12, 1, 16);
      REQUIRE(other_wire && other_wire->size() == 1);
      CHECK((*other_wire)[0].size_policy == NativeSizePolicy::kFollowNative);
      card = FindCard(accepted.layout(), 1);
      REQUIRE(card);
      CHECK(card->bounds.width == 1994 && card->bounds.height == 1129);

      // Focus round trip on the native app itself (exiting before Focus resize
      // lands) -> back to Map: zero redundant re-shorten / extra configure.
      REQUIRE(accepted.PerformForWindow(101, Action::kFocus, 35));
      const auto in_focus = accepted.PrepareNativeFrame(35);
      REQUIRE(in_focus && in_focus->resizes.size() == 1);
      accepted.Perform(Action::kMap, 40);
      const auto after_self_focus = accepted.PrepareNativeFrame(40);
      REQUIRE(after_self_focus && after_self_focus->resizes.empty());
      const auto self_wire = ProjectNativeCardIntents(
          after_self_focus->presentation, {{101, "foot"}},
          after_self_focus->resizes, 0, false, std::nullopt, Mode::kMap, host,
          12, 1, 16);
      REQUIRE(self_wire && self_wire->size() == 1);
      CHECK((*self_wire)[0].size_policy == NativeSizePolicy::kFollowNative);
      card = FindCard(accepted.layout(), 1);
      REQUIRE(card);
      CHECK(card->bounds.width == 1994 && card->bounds.height == 1129);

      // Full Map -> Focus (app commits Focus pane size) -> Map round trip:
      // requests Map ceiling height and settles with zero extra configure.
      REQUIRE(accepted.PerformForWindow(101, Action::kFocus, 45));
      const auto full_focus = accepted.PrepareNativeFrame(45);
      REQUIRE(full_focus && full_focus->resizes.size() == 1);
      const NativeExtent focus_extent = full_focus->resizes[0].resize.requested;
      CHECK(focus_extent.width == 2560.0 && focus_extent.height == 1400.0);
      REQUIRE(accepted.ConsumeNativeResizeIntent(101, full_focus->resizes[0].sequence));
      committed.geometry.extent = focus_extent;
      REQUIRE(accepted.UpdateNativeWindowGeometry({1, 1}, 101, committed));
      CHECK(accepted.native_geometry().Pending().empty());

      accepted.Perform(Action::kMap, 50);
      const auto back_to_map = accepted.PrepareNativeFrame(50);
      REQUIRE(back_to_map && back_to_map->resizes.size() == 1);
      const double expected_w_from_focus =
          focus_extent.width * (ceiling / focus_extent.height);
      CHECK(near(back_to_map->resizes[0].resize.requested.width, expected_w_from_focus));
      CHECK(near(back_to_map->resizes[0].resize.requested.height, ceiling));
      CHECK(std::floor(back_to_map->resizes[0].resize.requested.width) == 2065.0);
      CHECK(std::floor(back_to_map->resizes[0].resize.requested.height) == 1129.0);
      REQUIRE(accepted.ConsumeNativeResizeIntent(101, back_to_map->resizes[0].sequence));
      committed.geometry.extent = {
          std::floor(back_to_map->resizes[0].resize.requested.width),
          std::floor(back_to_map->resizes[0].resize.requested.height)};
      REQUIRE(accepted.UpdateNativeWindowGeometry({1, 1}, 101, committed));
      CHECK(accepted.native_geometry().Pending().empty());
      const auto settled_map = accepted.PrepareNativeFrame(60);
      REQUIRE(settled_map && settled_map->resizes.empty());
      const auto settled_wire = ProjectNativeCardIntents(
          settled_map->presentation, {{101, "foot"}}, settled_map->resizes, 0,
          false, std::nullopt, Mode::kMap, host, 12, 1, 16);
      REQUIRE(settled_wire && settled_wire->size() == 1);
      CHECK((*settled_wire)[0].size_policy == NativeSizePolicy::kFollowNative);
      card = FindCard(accepted.layout(), 1);
      REQUIRE(card);
      CHECK(card->bounds.width == 2065 && card->bounds.height == 1129);
      accepted.Tick(70);
      CHECK(accepted.native_geometry().Pending().empty());
    }

    // Branch B: app answers with cell-aligned 1996x1136 -> settles without retry.
    {
      auto aligned = engine;
      REQUIRE(aligned.ConsumeNativeResizeIntent(101, req.sequence));
      auto cell = foot;
      cell.geometry.extent = {1996, 1136};
      REQUIRE(aligned.UpdateNativeWindowGeometry({1, 1}, 101, cell));
      CHECK(aligned.native_geometry().Pending().empty());
      const auto* card = FindCard(aligned.layout(), 1);
      REQUIRE(card);
      CHECK(card->bounds.width == 1996 && card->bounds.height == 1136);
    }

    // Branch C: app ignores request completely + epoch bump -> re-adopts
    // observed 2500x1416 with zero retry loop.
    {
      auto ignored = engine;
      REQUIRE(ignored.ConsumeNativeResizeIntent(101, req.sequence));
      REQUIRE(ignored.PublishNativeGeometry({1, 2}, {{101, foot}}, 1));
      CHECK(ignored.native_geometry().Pending().empty());
      const auto* card = FindCard(ignored.layout(), 1);
      REQUIRE(card);
      CHECK(card->bounds.width == 2500 && card->bounds.height == 1416);
    }
  }

  // 2. Small / bounded E7 probe (480x320, [320x240..640x480]) stays untouched.
  {
    Layout layout;
    layout.cards = {{1, {100, 120, 480, 320}, {101}}};
    layout.active = 1;
    CanvasEngine engine(layout, policy);
    engine.SetViewport(host, 0);
    REQUIRE(engine.TrackNativeWindow(101));
    const NativeWindowConstraint probe{{true, {480, 320}, {320, 240}, {640, 480}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, probe}}, 1));
    CHECK(engine.native_geometry().Pending().empty());
    const auto frame = engine.PrepareNativeFrame(10);
    REQUIRE(frame && frame->resizes.empty());
    const auto wire = ProjectNativeCardIntents(
        frame->presentation, {{101, "probe"}}, frame->resizes, 0, false,
        std::nullopt, Mode::kMap, host, 12, 1, 16);
    REQUIRE(wire && wire->size() == 1);
    CHECK((*wire)[0].size_policy == NativeSizePolicy::kFollowNative);
  }

  // 3. Fixed-size tall app (800x1400, min == max == 800x1400) stays untouched.
  {
    Layout layout;
    layout.cards = {{1, {100, 100, 800, 1400}, {101}}};
    layout.active = 1;
    CanvasEngine engine(layout, policy);
    engine.SetViewport(host, 0);
    REQUIRE(engine.TrackNativeWindow(101));
    const NativeWindowConstraint fixed{{true, {800, 1400}, {800, 1400}, {800, 1400}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, fixed}}, 1));
    CHECK(engine.native_geometry().Pending().empty());
    const auto* card = FindCard(engine.layout(), 1);
    REQUIRE(card);
    CHECK(card->bounds.width == 800 && card->bounds.height == 1400);
  }

  // 4. Tall app with min_height > ceiling clamps to legal {1994.566, 1200}.
  {
    Layout layout;
    layout.cards = {{1, {100, 100, 2500, 1416}, {101}}};
    layout.active = 1;
    CanvasEngine engine(layout, policy);
    engine.SetViewport(host, 0);
    REQUIRE(engine.TrackNativeWindow(101));
    const NativeWindowConstraint min_tall{{true, {2500, 1416}, {400, 1200}, {0, 0}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, min_tall}}, 1));
    const auto pending = engine.native_geometry().Pending();
    REQUIRE(pending.size() == 1);
    CHECK(near(pending[0].resize.requested.width, expected_w));
    CHECK(pending[0].resize.requested.height == 1200.0);
    const auto* card = FindCard(engine.layout(), 1);
    REQUIRE(card);
    CHECK(near(card->bounds.width, expected_w));
    CHECK(card->bounds.height == 1200.0);
  }

  // 5. Narrow tall app (200x1400) beside neighbor never widens past 200 and
  //    keeps zero overlap.
  {
    Layout layout;
    layout.cards = {{1, {100, 100, 200, 1400}, {101}},
                    {2, {320, 100, 500, 400}, {202}}};
    layout.active = 1;
    CanvasEngine engine(layout, policy);
    engine.SetViewport(host, 0);
    REQUIRE(engine.TrackNativeWindow(101));
    const NativeWindowConstraint narrow{{true, {200, 1400}, {0, 0}, {0, 0}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, narrow}}, 1));
    const auto pending = engine.native_geometry().Pending();
    REQUIRE(pending.size() == 1);
    CHECK(pending[0].resize.requested.width == 200.0);
    CHECK(near(pending[0].resize.requested.height, ceiling));
    CHECK(ValidateLayout(engine.layout(), policy, true, {101}).empty());
  }

  // 6. Second tiled foot (1243x1416) requests 991.698x1129.722 (floors 991x1129).
  {
    Layout layout;
    layout.cards = {{1, {100, 100, 1243, 1416}, {101}}};
    layout.active = 1;
    CanvasEngine engine(layout, policy);
    engine.SetViewport(host, 0);
    REQUIRE(engine.TrackNativeWindow(101));
    const NativeWindowConstraint second{{true, {1243, 1416}, {7, 17}, {0, 0}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, second}}, 1));
    const auto pending = engine.native_geometry().Pending();
    REQUIRE(pending.size() == 1);
    const double expected_w2 = 1243.0 * (ceiling / 1416.0);
    CHECK(near(pending[0].resize.requested.width, expected_w2));
    CHECK(near(pending[0].resize.requested.height, ceiling));
    CHECK(std::floor(pending[0].resize.requested.width) == 991.0);
    CHECK(std::floor(pending[0].resize.requested.height) == 1129.0);
  }

  // 7. User-resized tall card after first placement is preserved, never shrunk.
  {
    Layout layout;
    layout.cards = {{1, {100, 100, 2500, 1416}, {101}}};
    layout.active = 1;
    CanvasEngine engine(layout, policy);
    engine.SetViewport(host, 0);
    REQUIRE(engine.TrackNativeWindow(101));
    NativeWindowConstraint foot{{true, {2500, 1416}, {7, 17}, {0, 0}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, foot}}, 1));
    const auto first = engine.native_geometry().Pending();
    REQUIRE(first.size() == 1);
    REQUIRE(engine.ConsumeNativeResizeIntent(101, first[0].sequence));
    foot.geometry.extent = {1994, 1129};
    REQUIRE(engine.UpdateNativeWindowGeometry({1, 1}, 101, foot));

    REQUIRE(engine.PlaceMapWindow(101, {100, 100, 1600, 1400}, 20));
    const auto user_req = engine.native_geometry().Pending();
    REQUIRE(user_req.size() == 1);
    CHECK(user_req[0].resize.requested == NativeExtent{1600, 1400});
    REQUIRE(engine.ConsumeNativeResizeIntent(101, user_req[0].sequence));
    foot.geometry.extent = {1600, 1400};
    REQUIRE(engine.UpdateNativeWindowGeometry({1, 1}, 101, foot));
    CHECK(engine.native_geometry().Pending().empty());
    const auto* card = FindCard(engine.layout(), 1);
    REQUIRE(card);
    CHECK(card->bounds.width == 1600 && card->bounds.height == 1400);
  }

  // 8. HiDPI logical_to_world = 1 / 1.5 scales world height to ceiling and
  //    converts back to native logical units.
  {
    Layout layout;
    layout.cards = {{1, {100, 100, 1600, 1400}, {101}}};
    layout.active = 1;
    CanvasEngine engine(layout, policy);
    engine.SetViewport(host, 0);
    REQUIRE(engine.TrackNativeWindow(101));
    const double l2w = 1.0 / 1.5;
    const NativeWindowConstraint hidpi{{true, {2500, 2100}, {7, 17}, {0, 0}}, l2w};
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, hidpi}}, 1.5));
    const auto pending = engine.native_geometry().Pending();
    REQUIRE(pending.size() == 1);
    const double world_h = 2100.0 * l2w;
    const double scale = ceiling / world_h;
    CHECK(near(pending[0].resize.requested.width, 2500.0 * scale));
    CHECK(near(pending[0].resize.requested.height, ceiling / l2w));
  }

  // 8b. Unshortened Map cards (1000x800 and 480x320) at non-integer HiDPI
  //     scales (1/1.5 and 1/1.75) emit zero spurious resize requests.
  for (const double scale_factor : {1.5, 1.75}) {
    for (const NativeExtent extent :
         {NativeExtent{1000, 800}, NativeExtent{480, 320}}) {
#if defined(HOLODESK_WITH_GTEST)
      SCOPED_TRACE(testing::Message()
                   << "scale=" << scale_factor << " extent=" << extent.width
                   << "x" << extent.height);
#endif
      Layout layout;
      layout.cards = {{1, {100, 100, 600, 400}, {101}}};
      layout.active = 1;
      CanvasEngine engine(layout, policy);
      engine.SetViewport(host, 0);
      REQUIRE(engine.TrackNativeWindow(101));
      const NativeWindowConstraint unshortened{
          {true, extent, {100, 100}, {0, 0}}, 1.0 / scale_factor};
      REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, unshortened}},
                                           scale_factor));
      CHECK(engine.native_geometry().Pending().empty());
      const auto frame = engine.PrepareNativeFrame(10);
      REQUIRE(frame && frame->resizes.empty());
      const auto wire = ProjectNativeCardIntents(
          frame->presentation, {{101, "hidpi-app"}}, frame->resizes, 0, false,
          std::nullopt, Mode::kMap, host, 12, scale_factor, 16);
      REQUIRE(wire && wire->size() == 1);
      CHECK((*wire)[0].size_policy == NativeSizePolicy::kFollowNative);
    }
  }

  // 9. Out-of-limits initial observation emits zero recovery intent and does
  //    not poison preferences before the first legal observation arrives.
  {
    Layout layout;
    layout.cards = {{1, {100, 100, 2500, 1416}, {101}}};
    layout.active = 1;
    CanvasEngine engine(layout, policy);
    engine.SetViewport(host, 0);
    REQUIRE(engine.TrackNativeWindow(101));
    NativeWindowConstraint invalid{{true, {2500, 1416}, {300, 200}, {800, 600}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, invalid}}, 1));
    CHECK(engine.native_geometry().Pending().empty());
    // First legal oversized observation still gets sized on first placement.
    NativeWindowConstraint legal{{true, {2500, 1416}, {7, 17}, {0, 0}}, 1};
    REQUIRE(engine.UpdateNativeWindowGeometry({1, 1}, 101, legal));
    const auto pending = engine.native_geometry().Pending();
    REQUIRE(pending.size() == 1);
    CHECK(near(pending[0].resize.requested.width, expected_w));
    CHECK(near(pending[0].resize.requested.height, expected_h));
  }

  // 10. Linked dock tall native card (FindMapDock != nullptr) is not shortened.
  {
    Policy linked_policy = policy;
    linked_policy.linking_enabled = true;
    Layout layout;
    layout.cards = {{1, {100, 100, 800, 1416}, {101}},
                    {2, {900, 100, 2500, 1416}, {102}}};
    layout.map_docks = {{10, 1, 2, Axis::kAcross, 2}};
    layout.active = 2;
    layout.next_id = 20;
    CanvasEngine engine(layout, linked_policy);
    engine.SetViewport(host, 0);
    REQUIRE(FindMapDock(engine.layout(), 2) != nullptr);
    REQUIRE(engine.TrackNativeWindow(101) && engine.TrackNativeWindow(102));
    const NativeWindowConstraint left{{true, {800, 1416}, {7, 17}, {0, 0}}, 1};
    const NativeWindowConstraint right{{true, {2500, 1416}, {7, 17}, {0, 0}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, left}, {102, right}}, 1));
    CHECK(engine.native_geometry().Pending().empty());
    const auto* card1 = FindCard(engine.layout(), 1);
    const auto* card2 = FindCard(engine.layout(), 2);
    REQUIRE(card1 && card2);
    CHECK(card1->bounds.width == 800 && card1->bounds.height == 1416);
    CHECK(card2->bounds.width == 2500 && card2->bounds.height == 1416);
    CHECK(ValidateLayout(engine.layout(), linked_policy, true, {101, 102}).empty());
  }
}

void FirstPlacementInFocusAndBackgroundOpenToMap() {
  const Bounds host{0, 0, 2560, 1440};
  Policy policy;
  policy.reduced_motion = true;
  const double ceiling = MapMaxCardHeight(policy);
  const double expected_w = 2500.0 * (ceiling / 1416.0);
  const auto near = [](double a, double b, double eps = 1e-3) {
    return std::abs(a - b) < eps;
  };

  // 1. Background 2500x1416 native app opened while another card is in Focus,
  //    then exiting to Map emits kRequestExtent 1994.566x1129.722 on the very
  //    first Map frame.
  {
    Layout layout;
    layout.mode = Mode::kFocus;
    layout.cards = {{1, {100, 100, 800, 600}, {1}}};
    layout.active = 1;
    layout.next_id = 10;
    CanvasEngine engine(layout, policy);
    engine.SetViewport(host, 0);
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {}, 1));

    Layout with_bg = engine.layout();
    with_bg.cards.push_back({2, {1000, 100, 2500, 1457}, {101}});
    with_bg.next_id = 11;
    REQUIRE(engine.ObserveMembership(with_bg, 10));
    REQUIRE(engine.TrackNativeWindow(101));
    const NativeWindowConstraint foot{{true, {2500, 1416}, {7, 17}, {0, 0}}, 1};
    REQUIRE(engine.BindNativeGeometry({1, 1}, 101, foot));
    CHECK(engine.native_geometry().Pending().empty());

    engine.Perform(Action::kMap, 20);
    CHECK(engine.layout().mode == Mode::kMap);
    const auto first_map = engine.PrepareNativeFrame(20);
    REQUIRE(first_map && first_map->resizes.size() == 1);
    CHECK(first_map->resizes[0].window == 101);
    CHECK(near(first_map->resizes[0].resize.requested.width, expected_w));
    CHECK(near(first_map->resizes[0].resize.requested.height, ceiling));
    CHECK(std::floor(first_map->resizes[0].resize.requested.width) == 1994.0);
    CHECK(std::floor(first_map->resizes[0].resize.requested.height) == 1129.0);
  }

  // 2. Background 2500x1416 native app opened while two other cards are tiled
  //    in Multitask, then exiting to Map emits kRequestExtent 1994.566x1129.722.
  {
    Layout layout;
    layout.cards = {{1, {100, 100, 800, 600}, {1}},
                    {2, {1000, 100, 800, 600}, {2}}};
    layout.active = 1;
    layout.next_id = 10;
    layout.tree = BuildWorkspaceTiles(layout, {1, 2}, host, policy, &layout.next_id);
    REQUIRE(layout.tree);
    layout.mode = Mode::kMultitask;
    CanvasEngine engine(layout, policy);
    engine.SetViewport(host, 0);
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {}, 1));

    Layout with_bg = engine.layout();
    with_bg.cards.push_back({3, {2000, 100, 2500, 1457}, {101}});
    with_bg.next_id = 20;
    REQUIRE(engine.ObserveMembership(with_bg, 10));
    REQUIRE(engine.TrackNativeWindow(101));
    const NativeWindowConstraint foot{{true, {2500, 1416}, {7, 17}, {0, 0}}, 1};
    REQUIRE(engine.BindNativeGeometry({1, 1}, 101, foot));
    CHECK(engine.native_geometry().Pending().empty());

    engine.Perform(Action::kMap, 20);
    CHECK(engine.layout().mode == Mode::kMap);
    const auto first_map = engine.PrepareNativeFrame(20);
    REQUIRE(first_map && first_map->resizes.size() == 1);
    CHECK(first_map->resizes[0].window == 101);
    CHECK(near(first_map->resizes[0].resize.requested.width, expected_w));
    CHECK(near(first_map->resizes[0].resize.requested.height, ceiling));
  }

  // 3. Direct active Focus open: freshly opened 480x320 ([320x240..640x480])
  //    native app opened directly as the active card in Mode::kFocus emits
  //    kRequestExtent 640x480 on the very first Focus frame.
  {
    Layout layout;
    layout.mode = Mode::kFocus;
    layout.cards = {{1, {100, 120, 480, 320}, {101}}};
    layout.active = 1;
    CanvasEngine engine(layout, policy);
    engine.SetViewport(host, 0);
    REQUIRE(engine.TrackNativeWindow(101));
    const NativeWindowConstraint gtk{{true, {480, 320}, {320, 240}, {640, 480}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, gtk}}, 1));
    const auto focus_frame = engine.PrepareNativeFrame(10);
    REQUIRE(focus_frame && focus_frame->resizes.size() == 1);
    CHECK(focus_frame->resizes[0].resize.requested == NativeExtent{640, 480});
    const auto wire = ProjectNativeCardIntents(
        focus_frame->presentation, {{101, "gtk-app"}}, focus_frame->resizes, 0,
        false, std::nullopt, Mode::kFocus, host, 0, 1, 16);
    REQUIRE(wire && wire->size() == 1);
    CHECK((*wire)[0].anchor_mode == NativeAnchorMode::kCenter);
    CHECK((*wire)[0].size_policy == NativeSizePolicy::kRequestExtent);
    CHECK((*wire)[0].preferred_width == "640");
    CHECK((*wire)[0].preferred_height == "480");
  }

  // 4. Direct active Multitask open: freshly opened native app placed directly
  //    as a leaf in Mode::kMultitask emits kRequestExtent for its pane size.
  {
    Layout layout;
    layout.cards = {{1, {100, 100, 800, 600}, {1}},
                    {2, {1000, 100, 480, 320}, {101}}};
    layout.active = 2;
    layout.next_id = 10;
    layout.tree = BuildWorkspaceTiles(layout, {1, 2}, host, policy, &layout.next_id);
    REQUIRE(layout.tree);
    layout.mode = Mode::kMultitask;
    CanvasEngine engine(layout, policy);
    engine.SetViewport(host, 0);
    REQUIRE(engine.TrackNativeWindow(101));
    const NativeWindowConstraint app{{true, {480, 320}, {320, 240}, {1200, 1200}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, app}}, 1));
    const auto mt_frame = engine.PrepareNativeFrame(10);
    REQUIRE(mt_frame && mt_frame->resizes.size() == 1);
    const auto panes = LayoutPlacements(engine.layout(), engine.viewport(), policy);
    const auto pane = std::ranges::find(panes, Id{2}, &Placement::card);
    REQUIRE(pane != panes.end());
    CHECK(mt_frame->resizes[0].resize.requested.width ==
          std::min(pane->bounds.width, 1200.0));
    CHECK(mt_frame->resizes[0].resize.requested.height ==
          std::min(pane->bounds.height - policy.title_height, 1200.0));
  }

  // 5. MotionReason::kOpen fade-in (reduced_motion = false): opacity == 0 at
  //    t = 10 holds the first-placement intent unsent, then emits kRequestExtent
  //    at the first visible tick (opacity > 0).
  {
    Policy animated_policy;
    animated_policy.reduced_motion = false;
    Layout initial;
    initial.cards = {{1, {100, 100, 600, 400}, {1}}};
    initial.active = 1;
    initial.next_id = 2;
    CanvasEngine engine(initial, animated_policy);
    engine.SetViewport(host, 0);
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {}, 1));

    Layout with_native = initial;
    with_native.cards.push_back({2, {800, 100, 2500, 1457}, {101}});
    with_native.next_id = 3;
    REQUIRE(engine.ObserveMembership(with_native, 10));
    REQUIRE(engine.motion_plan().reason == MotionReason::kOpen);
    REQUIRE(engine.TrackNativeWindow(101));
    const NativeWindowConstraint foot{{true, {2500, 1416}, {7, 17}, {0, 0}}, 1};
    REQUIRE(engine.BindNativeGeometry({1, 1}, 101, foot));

    // At t = 10 (elapsed == 0), card 2 has opacity == 0 so PrepareNativeFrame
    // holds the pending intent unsent.
    CHECK(engine.native_geometry().Pending().size() == 1);
    const auto hidden = engine.PrepareNativeFrame(10);
    REQUIRE(hidden && hidden->resizes.empty());

    // At t = 40 (opacity > 0), the first visible frame emits kRequestExtent.
    const auto visible = engine.PrepareNativeFrame(40);
    REQUIRE(visible && visible->resizes.size() == 1);
    CHECK(visible->resizes[0].window == 101);
    CHECK(near(visible->resizes[0].resize.requested.width, expected_w));
    CHECK(near(visible->resizes[0].resize.requested.height, ceiling));
  }
}

void FirstPlacementDeferralAcrossNonResizeGestures() {
  const Bounds host{0, 0, 2560, 1440};
  const Policy base_policy = [] {
    Policy p;
    p.reduced_motion = true;
    return p;
  }();
  const double ceiling = MapMaxCardHeight(base_policy);
  const double expected_w = 2500.0 * (ceiling / 1416.0);
  const auto near = [](double a, double b, double eps = 1e-3) {
    return std::abs(a - b) < eps;
  };
  const NativeWindowConstraint foot{{true, {2500, 1416}, {7, 17}, {0, 0}}, 1};
  enum class GestureEnd { kPointerUp, kCancel, kDeactivate };

  const auto check_map_ceiling = [&](const CanvasEngine& finished, Id card_id,
                                     Id window_id, double now) {
    const auto pending = finished.native_geometry().Pending();
    CHECK(pending.size() == 1);
    if (pending.size() == 1) {
      CHECK(pending[0].window == window_id);
      CHECK(near(pending[0].resize.requested.width, expected_w));
      CHECK(near(pending[0].resize.requested.height, ceiling));
      CHECK(std::floor(pending[0].resize.requested.width) == 1994.0);
      CHECK(std::floor(pending[0].resize.requested.height) == 1129.0);
    }
    const auto* card = FindCard(finished.layout(), card_id);
    REQUIRE(card);
    CHECK(near(card->bounds.width, expected_w));
    CHECK(near(card->bounds.height, ceiling));
    const auto frame = finished.PrepareNativeFrame(now);
    CHECK(frame && frame->resizes.size() == 1);
    if (frame && frame->resizes.size() == 1) {
      CHECK(frame->resizes[0].window == window_id);
      CHECK(near(frame->resizes[0].resize.requested.width, expected_w));
      CHECK(near(frame->resizes[0].resize.requested.height, ceiling));
      const auto shown = std::ranges::find(
          frame->presentation.cards, window_id, &PresentedCard::window);
      CHECK(shown != frame->presentation.cards.end() && shown->native_body &&
            shown->native_body->logical_extent == Bounds{0, 0, 2500, 1416});
    }
  };

  // 1. All six non-resize gesture kinds (kMapMove, kMapPan, kSelection,
  //    kTileDrag, kDivider, kDockDivider) defer first-placement sizing while
  //    active and settle to the exact target across PointerUp, Cancel, and
  //    Deactivate without polluting native_size_preferences_.
  for (const auto kind :
       {GestureKind::kMapMove, GestureKind::kMapPan, GestureKind::kSelection,
        GestureKind::kTileDrag, GestureKind::kDivider,
        GestureKind::kDockDivider}) {
#if defined(HOLODESK_WITH_GTEST)
    SCOPED_TRACE(static_cast<int>(kind));
#endif
    Policy policy = base_policy;
    policy.linking_enabled = (kind == GestureKind::kDockDivider);
    const bool multitask =
        kind == GestureKind::kTileDrag || kind == GestureKind::kDivider;
    Layout layout;
    Id native_card_id = 2;
    if (kind == GestureKind::kDockDivider) {
      layout.cards = {{1, {100, 100, 500, 400}, {1}},
                      {2, {600, 100, 500, 400}, {2}}};
      layout.map_docks = {{10, 1, 2, Axis::kAcross, 2}};
      native_card_id = 3;
    } else if (multitask) {
      layout.cards = {{1, {100, 100, 600, 400}, {1}},
                      {2, {800, 100, 600, 400}, {2}},
                      {3, {1500, 100, 2500, 1457}, {101}}};
      layout.next_id = 20;
      layout.tree =
          BuildWorkspaceTiles(layout, {1, 2, 3}, host, policy, &layout.next_id);
      REQUIRE(layout.tree);
      layout.mode = Mode::kMultitask;
      native_card_id = 3;
    } else {
      layout.cards = {{1, {100, 100, 600, 400}, {1}}};
    }
    layout.active = 1;
    layout.next_id = std::max<Id>(layout.next_id, 20);

    CanvasEngine engine(layout, policy);
    engine.SetViewport(host, 0);
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {}, 1));
    if (multitask) REQUIRE(engine.TrackNativeWindow(101));

    const auto shown = engine.Project(0);
    Point press{10, 10};
    const int button = kind == GestureKind::kMapPan ? 2 : 1;
    if (kind == GestureKind::kMapMove || kind == GestureKind::kTileDrag) {
      const auto card =
          std::ranges::find(shown.cards, Id{1}, &PresentedCard::card);
      REQUIRE(card != shown.cards.end());
      press = {card->hits.title.x + 10, card->hits.title.y + 10};
    } else if (kind == GestureKind::kDivider ||
               kind == GestureKind::kDockDivider) {
      const auto divider = std::ranges::find_if(
          shown.dividers, [&](const auto& d) {
            return kind == GestureKind::kDivider || d.node == 10;
          });
      REQUIRE(divider != shown.dividers.end());
      press = {divider->hit.x + divider->hit.width * 0.2,
               divider->hit.y + divider->hit.height * 0.2};
    }

    REQUIRE(engine.PointerDown(press, button, 1, 10));
    REQUIRE(engine.gesture().kind == kind);

    if (!multitask) {
      Layout with_native = engine.layout();
      with_native.cards.push_back({native_card_id, {1400, 100, 2500, 1457}, {101}});
      with_native.next_id = std::max<Id>(with_native.next_id, 30);
      REQUIRE(engine.ObserveMembership(with_native, 15));
      REQUIRE(engine.gesture().kind == kind);
      REQUIRE(engine.TrackNativeWindow(101));
    }
    REQUIRE(engine.BindNativeGeometry({1, 1}, 101, foot));
    CHECK(engine.gesture().kind == kind);
    CHECK(engine.native_geometry().Pending().empty());

    if (kind == GestureKind::kDivider || kind == GestureKind::kDockDivider) {
      engine.PointerMove({press.x + 12, press.y}, 18);
      CHECK(engine.gesture().kind == kind);
      CHECK(engine.native_geometry().Pending().empty());
    }

    for (const auto ending :
         {GestureEnd::kPointerUp, GestureEnd::kCancel, GestureEnd::kDeactivate}) {
#if defined(HOLODESK_WITH_GTEST)
      SCOPED_TRACE(static_cast<int>(ending));
#endif
      auto finished = engine;
      if (ending == GestureEnd::kPointerUp)
        finished.PointerUp(press, button, 30);
      else if (ending == GestureEnd::kCancel)
        finished.Cancel(30);
      else
        finished.Deactivate(30);
      CHECK(finished.gesture().kind == GestureKind::kIdle);
      CHECK(ValidateLayout(finished.layout(), policy, true, {101}).empty());

      if (!multitask) {
        check_map_ceiling(finished, native_card_id, 101, 35);
      } else {
        const auto mt_pending = finished.native_geometry().Pending();
        CHECK(mt_pending.size() == 1);
        const auto panes =
            LayoutPlacements(finished.layout(), finished.viewport(), policy);
        const auto pane =
            std::ranges::find(panes, native_card_id, &Placement::card);
        REQUIRE(pane != panes.end());
        const double title = policy.hairline_title_bars
            ? policy.hairline_strip
            : MotionTitleHeight(pane->bounds, Mode::kMultitask, policy);
        if (mt_pending.size() == 1) {
          CHECK(mt_pending[0].window == 101);
          CHECK(near(mt_pending[0].resize.requested.width, pane->bounds.width));
          CHECK(near(mt_pending[0].resize.requested.height,
                     pane->bounds.height - title));
        }
        finished.Perform(Action::kMap, 40);
        CHECK(finished.layout().mode == Mode::kMap);
        CHECK(ValidateLayout(finished.layout(), policy, true, {101}).empty());
        const auto map_pending = finished.native_geometry().Pending();
        CHECK(map_pending.size() == 1);
        if (map_pending.size() == 1) {
          CHECK(map_pending[0].window == 101);
          CHECK(near(map_pending[0].resize.requested.height, ceiling));
          CHECK(std::floor(map_pending[0].resize.requested.height) == 1129.0);
          CHECK(map_pending[0].resize.requested.width < 2500.0);
        }
        const auto* map_card = FindCard(finished.layout(), native_card_id);
        REQUIRE(map_card);
        CHECK(near(map_card->bounds.height, ceiling));
        CHECK(map_card->bounds.width < 2500.0);
      }
    }
  }

  // 2. PublishNativeGeometry during kMapPan ending in Deactivate() also defers
  //    cleanly and requests the exact Map ceiling size.
  {
    Layout layout;
    layout.cards = {{1, {100, 100, 600, 400}, {1}}};
    layout.active = 1;
    layout.next_id = 10;
    CanvasEngine engine(layout, base_policy);
    engine.SetViewport(host, 0);
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {}, 1));
    REQUIRE(engine.PointerDown({10, 10}, 2, 1, 10));
    REQUIRE(engine.gesture().kind == GestureKind::kMapPan);

    Layout with_native = engine.layout();
    with_native.cards.push_back({2, {800, 100, 2500, 1457}, {101}});
    with_native.next_id = 11;
    REQUIRE(engine.ObserveMembership(with_native, 15));
    REQUIRE(engine.TrackNativeWindow(101));
    REQUIRE(engine.PublishNativeGeometry({1, 2}, {{101, foot}}, 1));
    CHECK(engine.native_geometry().Pending().empty());

    engine.Deactivate(30);
    CHECK(engine.gesture().kind == GestureKind::kIdle);
    CHECK(ValidateLayout(engine.layout(), base_policy, true, {101}).empty());
    check_map_ceiling(engine, 2, 101, 35);
  }

  // 3. Background oversized native card arriving during Multitask kTileDrag or
  //    kDivider defers until gesture end and sizes to Map ceiling on Map exit.
  for (const auto kind : {GestureKind::kTileDrag, GestureKind::kDivider}) {
    Layout layout;
    layout.cards = {{1, {100, 100, 600, 400}, {1}},
                    {2, {800, 100, 600, 400}, {2}}};
    layout.active = 1;
    layout.next_id = 20;
    layout.tree =
        BuildWorkspaceTiles(layout, {1, 2}, host, base_policy, &layout.next_id);
    REQUIRE(layout.tree);
    layout.mode = Mode::kMultitask;
    CanvasEngine engine(layout, base_policy);
    engine.SetViewport(host, 0);
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {}, 1));
    const auto shown = engine.Project(0);
    Point press{10, 10};
    if (kind == GestureKind::kTileDrag) {
      const auto card =
          std::ranges::find(shown.cards, Id{1}, &PresentedCard::card);
      REQUIRE(card != shown.cards.end());
      press = {card->hits.title.x + 10, card->hits.title.y + 10};
    } else {
      REQUIRE(!shown.dividers.empty());
      press = {shown.dividers[0].hit.x + shown.dividers[0].hit.width * 0.2,
               shown.dividers[0].hit.y + shown.dividers[0].hit.height * 0.2};
    }
    REQUIRE(engine.PointerDown(press, 1, 1, 10));
    REQUIRE(engine.gesture().kind == kind);

    Layout with_bg = engine.layout();
    with_bg.cards.push_back({3, {1600, 100, 2500, 1457}, {101}});
    with_bg.next_id = std::max<Id>(with_bg.next_id, 30);
    REQUIRE(engine.ObserveMembership(with_bg, 15));
    REQUIRE(engine.TrackNativeWindow(101));
    REQUIRE(engine.BindNativeGeometry({1, 1}, 101, foot));
    CHECK(engine.native_geometry().Pending().empty());

    for (const auto ending :
         {GestureEnd::kPointerUp, GestureEnd::kCancel, GestureEnd::kDeactivate}) {
      auto finished = engine;
      if (ending == GestureEnd::kPointerUp) finished.PointerUp(press, 1, 30);
      else if (ending == GestureEnd::kCancel) finished.Cancel(30);
      else finished.Deactivate(30);
      CHECK(ValidateLayout(finished.layout(), base_policy, true, {101}).empty());
      CHECK(finished.native_geometry().Pending().empty());
      finished.Perform(Action::kMap, 40);
      CHECK(ValidateLayout(finished.layout(), base_policy, true, {101}).empty());
      check_map_ceiling(finished, 3, 101, 45);
    }
  }
}

void FirstPlacementPreservedDuringMapResize() {
  const Bounds host{0, 0, 2560, 1440};
  Policy policy;
  policy.reduced_motion = true;
  const double ceiling = MapMaxCardHeight(policy);
  const double expected_w = 2500.0 * (ceiling / 1416.0);
  const auto near = [](double a, double b, double eps = 1e-3) {
    return std::abs(a - b) < eps;
  };
  const NativeWindowConstraint foot{{true, {2500, 1416}, {7, 17}, {0, 0}}, 1};

  // 1. Oversized native app arriving during an active web-card kMapResize
  //    retains its 1994.566x1129.722 (floor 1994x1129) bounds and pending
  //    intent across an intermediate PointerMove, PointerUp, and Cancel, while
  //    preserving its committed_before anchor (x, y) on Cancel.
  {
    Layout layout;
    layout.cards = {{1, {100, 100, 600, 400}, {1}},
                    {3, {740, 100, 400, 400}, {3}}};
    layout.active = 1;
    layout.next_id = 10;
    CanvasEngine engine(layout, policy);
    engine.SetViewport(host, 0);
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {}, 1));
    const auto original = engine.layout();

    const auto shown = engine.Project(0);
    const auto card1 =
        std::ranges::find(shown.cards, Id{1}, &PresentedCard::card);
    REQUIRE(card1 != shown.cards.end());
    const auto grip = card1->hits.resize;
    const Point press{grip.x + grip.width / 2, grip.y + grip.height / 2};
    REQUIRE(engine.PointerDown(press, 1, 1, 10));
    REQUIRE(engine.gesture().kind == GestureKind::kMapResize);

    // Widen web Card 1 so Card 3 shifts right in layout_ relative to
    // gesture_.committed_before.
    const Point first_move{press.x + 80, press.y + 20};
    engine.PointerMove(first_move, 20);
    const auto* pushed_card3 = FindCard(engine.layout(), 3);
    const auto* orig_card3 = FindCard(original, 3);
    REQUIRE(pushed_card3 && orig_card3 &&
            pushed_card3->bounds.x > orig_card3->bounds.x);

    Layout with_native = original;
    with_native.cards.push_back(
        {2, {orig_card3->bounds.right() + policy.map_gap, 100, 2500, 1457}, {101}});
    with_native.next_id = 11;
    REQUIRE(engine.ObserveMembership(with_native, 25));
    REQUIRE(engine.gesture().kind == GestureKind::kMapResize);
    REQUIRE(engine.TrackNativeWindow(101));
    REQUIRE(engine.BindNativeGeometry({1, 1}, 101, foot));

    const auto* live_mid = FindCard(engine.layout(), 2);
    const auto* committed_mid = FindCard(engine.gesture().committed_before, 2);
    REQUIRE(live_mid && committed_mid);
    const Point anchor_pos{committed_mid->bounds.x, committed_mid->bounds.y};
    CHECK(anchor_pos.x != live_mid->bounds.x);
    CHECK(near(live_mid->bounds.width, expected_w));
    CHECK(near(live_mid->bounds.height, ceiling));
    CHECK(engine.native_geometry().Pending().size() == 1);

    // Intermediate PointerMove must not revert Card 2 to 2500x1416.
    const Point second_move{first_move.x + 20, first_move.y + 10};
    engine.PointerMove(second_move, 30);
    const auto* after_move = FindCard(engine.layout(), 2);
    REQUIRE(after_move);
    CHECK(near(after_move->bounds.width, expected_w));
    CHECK(near(after_move->bounds.height, ceiling));
    CHECK(engine.native_geometry().Pending().size() == 1);

    // Ending A: PointerUp commit preserves Card 2 bounds and pending intent.
    {
      auto committed = engine;
      committed.PointerUp(second_move, 1, 40);
      CHECK(committed.gesture().kind == GestureKind::kIdle);
      CHECK(ValidateLayout(committed.layout(), policy, true, {101}).empty());
      const auto pending = committed.native_geometry().Pending();
      CHECK(pending.size() == 1);
      if (pending.size() == 1) {
        CHECK(pending[0].window == 101);
        CHECK(near(pending[0].resize.requested.width, expected_w));
        CHECK(near(pending[0].resize.requested.height, ceiling));
        CHECK(std::floor(pending[0].resize.requested.width) == 1994.0);
        CHECK(std::floor(pending[0].resize.requested.height) == 1129.0);
      }
      const auto* card2 = FindCard(committed.layout(), 2);
      REQUIRE(card2);
      CHECK(near(card2->bounds.width, expected_w));
      CHECK(near(card2->bounds.height, ceiling));
      const auto frame = committed.PrepareNativeFrame(45);
      CHECK(frame && frame->resizes.size() == 1);
    }

    // Endings B & C: Cancel and Deactivate restore Card 1 & Card 3, preserve
    // Card 2's own committed_before (x, y), keep a valid non-overlapping
    // layout, and keep its 1994.566x1129.722 pending intent.
    for (const bool deactivate : {false, true}) {
      auto cancelled = engine;
      if (deactivate)
        cancelled.Deactivate(40);
      else
        cancelled.Cancel(40);
      CHECK(cancelled.gesture().kind == GestureKind::kIdle);
      CHECK(ValidateLayout(cancelled.layout(), policy, true, {101}).empty());
      const auto* restored1 = FindCard(cancelled.layout(), 1);
      const auto* restored3 = FindCard(cancelled.layout(), 3);
      const auto* orig1 = FindCard(original, 1);
      REQUIRE(restored1 && restored3 && orig1);
      CHECK(restored1->bounds == orig1->bounds);
      CHECK(restored3->bounds == orig_card3->bounds);

      const auto* card2 = FindCard(cancelled.layout(), 2);
      REQUIRE(card2);
      CHECK(card2->bounds.x == anchor_pos.x);
      CHECK(card2->bounds.y == anchor_pos.y);
      CHECK(near(card2->bounds.width, expected_w));
      CHECK(near(card2->bounds.height, ceiling));
      const auto pending = cancelled.native_geometry().Pending();
      CHECK(pending.size() == 1);
      if (pending.size() == 1) {
        CHECK(pending[0].window == 101);
        CHECK(near(pending[0].resize.requested.width, expected_w));
        CHECK(near(pending[0].resize.requested.height, ceiling));
        CHECK(std::floor(pending[0].resize.requested.width) == 1994.0);
        CHECK(std::floor(pending[0].resize.requested.height) == 1129.0);
      }
      const auto frame = cancelled.PrepareNativeFrame(45);
      CHECK(frame && frame->resizes.size() == 1);
    }
  }

  // 2. Oversized native app arriving during an active native-card kMapResize
  //    (compositor interactive resize) retains its 1994.566x1129.722 bounds
  //    and pending intent across intermediate movement, PointerUp + release,
  //    Cancel, and Deactivate (preserving its anchor x, y).
  {
    Layout layout;
    layout.cards = {{1, {100, 100, 600, 400}, {101}}};
    layout.active = 1;
    layout.next_id = 10;
    CanvasEngine engine(layout, policy);
    engine.SetViewport(host, 0);
    engine.SetNativeInteractiveResizeSupported(true);
    REQUIRE(engine.TrackNativeWindow(101));
    const NativeWindowConstraint card1_c{
        {true, {600, 400}, {200, 150}, {1200, 900}}, 1};
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, card1_c}}, 1));

    const auto shown = engine.Project(0);
    const auto card1 =
        std::ranges::find(shown.cards, Id{101}, &PresentedCard::window);
    REQUIRE(card1 != shown.cards.end() && card1->native_body);
    const auto grip = card1->hits.resize;
    const Point press{grip.x + grip.width / 2, grip.y + grip.height / 2};
    REQUIRE(engine.PointerDown(press, 1, 1, 10));
    REQUIRE(engine.gesture().kind == GestureKind::kMapResize);
    REQUIRE(engine.BeginInteractiveNativeResize(
        101, false,
        {card1->native_body->bounds.x, card1->native_body->bounds.y}));
    REQUIRE(engine.OnInteractiveNativeResizeStarted(
        101, {600, 400}, card1->native_body->bounds));

    Layout with_native = engine.layout();
    with_native.cards.push_back({2, {800, 100, 2500, 1457}, {201}});
    with_native.next_id = 11;
    REQUIRE(engine.ObserveMembership(with_native, 15));
    REQUIRE(engine.gesture().kind == GestureKind::kMapResize);
    REQUIRE(engine.TrackNativeWindow(201));
    REQUIRE(engine.BindNativeGeometry({1, 1}, 201, foot));

    const auto* committed_mid = FindCard(engine.gesture().committed_before, 2);
    REQUIRE(committed_mid);
    const Point anchor_pos{committed_mid->bounds.x, committed_mid->bounds.y};

    const Point moved{press.x + 72, press.y + 32};
    REQUIRE(engine.OnInteractiveNativeResizeGeometry(
        101, {1, {672, 432}, {672, 432}, {}},
        {card1->native_body->bounds.x, card1->native_body->bounds.y, 672, 432},
        moved));
    engine.PointerMove(moved, 25);

    const auto find_pending = [](const CanvasEngine& e, Id window)
        -> std::optional<NativeResizeIntent> {
      for (const auto& intent : e.native_geometry().Pending())
        if (intent.window == window) return intent;
      return std::nullopt;
    };

    // Ending A: PointerUp + OnInteractiveNativeResizeEnded release.
    {
      auto committed = engine;
      committed.PointerUp(moved, 1, 35);
      REQUIRE(committed.OnInteractiveNativeResizeEnded(
          101, {InteractiveResizeEndReason::kReleased, {672, 432}, {}}, 40));
      CHECK(ValidateLayout(committed.layout(), policy, true, {101, 201}).empty());
      const auto intent = find_pending(committed, 201);
      CHECK(intent.has_value());
      if (intent) {
        CHECK(near(intent->resize.requested.width, expected_w));
        CHECK(near(intent->resize.requested.height, ceiling));
        CHECK(std::floor(intent->resize.requested.width) == 1994.0);
        CHECK(std::floor(intent->resize.requested.height) == 1129.0);
      }
      const auto* card2 = FindCard(committed.layout(), 2);
      REQUIRE(card2);
      CHECK(near(card2->bounds.width, expected_w));
      CHECK(near(card2->bounds.height, ceiling));
    }

    // Endings B & C: Cancel and Deactivate restore Card 1 to 600x400, preserve
    // a valid layout, and keep Card 2's anchor (x, y), 1994.566x1129.722
    // bounds, and pending first-placement intent.
    for (const bool deactivate : {false, true}) {
      auto cancelled = engine;
      if (deactivate)
        cancelled.Deactivate(35);
      else
        cancelled.Cancel(35);
      CHECK(cancelled.gesture().kind == GestureKind::kIdle);
      CHECK(ValidateLayout(cancelled.layout(), policy, true, {101, 201}).empty());
      const auto* restored1 = FindCard(cancelled.layout(), 1);
      const auto* card2 = FindCard(cancelled.layout(), 2);
      REQUIRE(restored1 && card2);
      CHECK(restored1->bounds.width == 600 && restored1->bounds.height == 400);
      CHECK(card2->bounds.x == anchor_pos.x);
      CHECK(card2->bounds.y == anchor_pos.y);
      CHECK(near(card2->bounds.width, expected_w));
      CHECK(near(card2->bounds.height, ceiling));
      const auto intent = find_pending(cancelled, 201);
      CHECK(intent.has_value());
      if (intent) {
        CHECK(near(intent->resize.requested.width, expected_w));
        CHECK(near(intent->resize.requested.height, ceiling));
        CHECK(std::floor(intent->resize.requested.width) == 1994.0);
        CHECK(std::floor(intent->resize.requested.height) == 1129.0);
      }
    }
  }
}

void FirstPlacementMapResizeNarrowPeerPreservesValidLayout() {
  const Bounds host{0, 0, 2560, 1440};
  Policy policy;
  policy.reduced_motion = true;
  const double ceiling = MapMaxCardHeight(policy);
  const double expected_w = 2500.0 * (ceiling / 1416.0);
  const auto near = [](double a, double b, double eps = 1e-3) {
    return std::abs(a - b) < eps;
  };
  const NativeWindowConstraint card1_c{
      {true, {600, 400}, {200, 150}, {1200, 900}}, 1};
  const NativeWindowConstraint foot{{true, {2500, 1416}, {7, 17}, {0, 0}}, 1};
  const auto find_pending = [](const CanvasEngine& e, Id window)
      -> std::optional<NativeResizeIntent> {
    for (const auto& intent : e.native_geometry().Pending())
      if (intent.window == window) return intent;
    return std::nullopt;
  };

  struct NarrowPeerCase {
    const char* name;
    Bounds card1_bounds;
    Bounds peer_bounds;
    std::optional<Bounds> card3_bounds;
    bool start_out_of_limits;
    NativeExtent expected_cancel_request;
  };

  // Covers all four NP3R repro geometries during native-card kMapResize:
  // 1. Out-of-limits 300x200 (320x241 WaylandAppPanelBounds) beside Card 3,
  //    transitioning to legal 2500x1416 via UpdateNativeWindowGeometry.
  // 2. Narrow 500x400 peer placed beside Card 3.
  // 3. Narrow 320x240 (WaylandAppPanelBounds(0, 0)) peer placed beside Card 3.
  // 4. Narrow 500x400 peer placed to the left of gesture_.card (Card 1).
  const std::array<NarrowPeerCase, 4> cases{{
      {"ool_320x241_beside_card3",
       {100, 100, 600, 400},
       {750, 100, 320, 241},
       Bounds{1200, 100, 400, 400},
       true,
       {400, 400}},
      {"narrow_500x400_beside_card3",
       {100, 100, 600, 400},
       {750, 100, 500, 400},
       Bounds{1400, 100, 400, 400},
       false,
       {500, 400}},
      {"narrow_320x240_beside_card3",
       {100, 100, 600, 400},
       {750, 100, 320, 240},
       Bounds{1400, 100, 400, 400},
       false,
       {320, 240}},
      {"narrow_500x400_left_of_card1",
       {700, 100, 600, 400},
       {100, 100, 500, 400},
       std::nullopt,
       false,
       {500, 400}},
  }};

  for (const auto& tc : cases) {
#if defined(HOLODESK_WITH_GTEST)
    SCOPED_TRACE(tc.name);
#endif
    Layout initial;
    initial.cards.push_back({1, tc.card1_bounds, {101}});
    if (tc.card3_bounds)
      initial.cards.push_back({3, *tc.card3_bounds, {3}});
    initial.active = 1;
    initial.next_id = 10;

    CanvasEngine engine(initial, policy);
    engine.SetViewport(host, 0);
    engine.SetNativeInteractiveResizeSupported(true);
    REQUIRE(engine.TrackNativeWindow(101));
    REQUIRE(engine.PublishNativeGeometry({1, 1}, {{101, card1_c}}, 1));

    const auto shown = engine.Project(0);
    const auto card1 =
        std::ranges::find(shown.cards, Id{101}, &PresentedCard::window);
    REQUIRE(card1 != shown.cards.end() && card1->native_body);
    const auto grip = card1->hits.resize;
    const Point press{grip.x + grip.width / 2, grip.y + grip.height / 2};
    REQUIRE(engine.PointerDown(press, 1, 1, 10));
    REQUIRE(engine.gesture().kind == GestureKind::kMapResize);
    REQUIRE(engine.BeginInteractiveNativeResize(
        101, false,
        {card1->native_body->bounds.x, card1->native_body->bounds.y}));
    REQUIRE(engine.OnInteractiveNativeResizeStarted(
        101, {600, 400}, card1->native_body->bounds));

    Layout with_peer = engine.layout();
    with_peer.cards.push_back({2, tc.peer_bounds, {201}});
    with_peer.next_id = 11;
    REQUIRE(engine.ObserveMembership(with_peer, 15));
    REQUIRE(engine.gesture().kind == GestureKind::kMapResize);
    REQUIRE(engine.TrackNativeWindow(201));

    if (tc.start_out_of_limits) {
      const NativeWindowConstraint ool{
          {true, {300, 200}, {400, 400}, {0, 0}}, 1};
      REQUIRE(engine.BindNativeGeometry({1, 1}, 201, ool));
      CHECK(engine.native_geometry().Pending().empty());
      const NativeWindowConstraint legal{
          {true, {2500, 1416}, {400, 400}, {0, 0}}, 1};
      REQUIRE(engine.UpdateNativeWindowGeometry({1, 1}, 201, legal));
    } else {
      REQUIRE(engine.BindNativeGeometry({1, 1}, 201, foot));
    }

    const auto live_err =
        ValidateLayout(engine.layout(), policy, true, {101, 201});
    if (!live_err.empty()) {
      std::cerr << "  [" << tc.name << "] mid-resize live layout error: "
                << live_err << '\n';
    }
    CHECK(live_err.empty());

    const auto committed_err = ValidateLayout(
        engine.gesture().committed_before, policy, true, {101, 201});
    if (!committed_err.empty()) {
      std::cerr << "  [" << tc.name
                << "] mid-resize committed_before error: " << committed_err
                << '\n';
    }
    CHECK(committed_err.empty());

    const Point moved{press.x + 72, press.y + 32};
    REQUIRE(engine.OnInteractiveNativeResizeGeometry(
        101, {1, {672, 432}, {672, 432}, {}},
        {card1->native_body->bounds.x, card1->native_body->bounds.y, 672, 432},
        moved));
    engine.PointerMove(moved, 25);

    // Ending A: PointerUp + OnInteractiveNativeResizeEnded release keeps a
    // valid layout and retains the shortened 1994.566x1129.722 peer bounds.
    {
      auto released = engine;
      released.PointerUp(moved, 1, 35);
      REQUIRE(released.OnInteractiveNativeResizeEnded(
          101, {InteractiveResizeEndReason::kReleased, {672, 432}, {}}, 40));
      const auto release_err =
          ValidateLayout(released.layout(), policy, true, {101, 201});
      if (!release_err.empty()) {
        std::cerr << "  [" << tc.name
                  << "] release layout error: " << release_err << '\n';
      }
      CHECK(release_err.empty());
      const auto* card2 = FindCard(released.layout(), 2);
      REQUIRE(card2);
      CHECK(near(card2->bounds.width, expected_w));
      CHECK(near(card2->bounds.height, ceiling));
      const auto intent = find_pending(released, 201);
      CHECK(intent.has_value());
      if (intent) {
        CHECK(near(intent->resize.requested.width, expected_w));
        CHECK(near(intent->resize.requested.height, ceiling));
      }
    }

    // Endings B & C: Cancel and Deactivate must never corrupt layout_ with
    // "Map cards overlap.". Under the validated-anchor fallback, Card 1 is
    // restored to its pre-resize bounds, the narrow peer keeps its untouched
    // pre-resize anchor (matching main), and subsequent ObserveMembership
    // succeeds with a valid layout.
    for (const bool deactivate : {false, true}) {
      auto finished = engine;
      if (deactivate)
        finished.Deactivate(35);
      else
        finished.Cancel(35);
      CHECK(finished.gesture().kind == GestureKind::kIdle);

      const auto end_err =
          ValidateLayout(finished.layout(), policy, true, {101, 201});
      if (!end_err.empty()) {
        std::cerr << "  [" << tc.name << "/"
                  << (deactivate ? "Deactivate" : "Cancel")
                  << "] post-end layout error: " << end_err << '\n';
      }
      CHECK(end_err.empty());

      const auto* restored1 = FindCard(finished.layout(), 1);
      const auto* peer = FindCard(finished.layout(), 2);
      REQUIRE(restored1 && peer);
      CHECK(restored1->bounds == tc.card1_bounds);
      CHECK(peer->bounds == tc.peer_bounds);
      if (tc.card3_bounds) {
        const auto* restored3 = FindCard(finished.layout(), 3);
        REQUIRE(restored3);
        CHECK(restored3->bounds == *tc.card3_bounds);
      }

      const auto intent = find_pending(finished, 201);
      CHECK(intent.has_value());
      if (intent) {
        CHECK(intent->resize.requested == tc.expected_cancel_request);
      }

      Layout next_membership = finished.layout();
      next_membership.cards.push_back({4, {3200, 100, 400, 400}, {4}});
      next_membership.next_id = 20;
      const bool observed = finished.ObserveMembership(next_membership, 45);
      if (!observed) {
        std::cerr << "  [" << tc.name << "/"
                  << (deactivate ? "Deactivate" : "Cancel")
                  << "] subsequent ObserveMembership failed: "
                  << finished.notice() << '\n';
      }
      CHECK(observed);
      CHECK(ValidateLayout(finished.layout(), policy, true, {101, 201}).empty());
    }
  }
}
}  // namespace
#if defined(HOLODESK_WITH_GTEST)
TEST(CanvasNativePlacementTest,
     FirstPlacementSizesOversizedMapNativeAppAndRespectsLimits) {
  FirstPlacementSizesOversizedMapNativeAppAndRespectsLimits();
}
TEST(CanvasNativePlacementTest,
     FirstPlacementInFocusAndBackgroundOpenToMap) {
  FirstPlacementInFocusAndBackgroundOpenToMap();
}
TEST(CanvasNativePlacementTest,
     FirstPlacementDeferralAcrossNonResizeGestures) {
  FirstPlacementDeferralAcrossNonResizeGestures();
}
TEST(CanvasNativePlacementTest,
     FirstPlacementPreservedDuringMapResize) {
  FirstPlacementPreservedDuringMapResize();
}
TEST(CanvasNativePlacementTest,
     FirstPlacementMapResizeNarrowPeerPreservesValidLayout) {
  FirstPlacementMapResizeNarrowPeerPreservesValidLayout();
}
TEST(CanvasNativePlacementTest,
     InteractiveNativeResizeDragHandOverAndReleaseSnap24Px) {
  InteractiveNativeResizeDragHandOverAndReleaseSnap24Px();
}
TEST(CanvasNativePlacementTest,
     InteractiveNativeResizeFromLeftAndBoundaryClampNoSnap) {
  InteractiveNativeResizeFromLeftAndBoundaryClampNoSnap();
}
TEST(CanvasNativePlacementTest,
     InteractiveNativeResizeRevocationsSkipSnapAndRestore) {
  InteractiveNativeResizeRevocationsSkipSnapAndRestore();
}
TEST(CanvasNativePlacementTest,
     AsyncCardGeometryUpdatesWithoutConfigureBumpAndPanZoomTransform) {
  AsyncCardGeometryUpdatesWithoutConfigureBumpAndPanZoomTransform();
}
TEST(CanvasNativePlacementTest,
     FocusZoomEnterExitRequestsExtentWithoutPureDisplayHold) {
  FocusZoomEnterExitRequestsExtentWithoutPureDisplayHold();
}
TEST(CanvasNativePlacementTest,
     ReleaseSnapRequestsExtentWithoutProposalQueue) {
  ReleaseSnapRequestsExtentWithoutProposalQueue();
}
TEST(CanvasNativePlacementTest,
     DividerResizeEmitsConcurrentRequestsForAllNativePanes) {
  DividerResizeEmitsConcurrentRequestsForAllNativePanes();
}
TEST(CanvasNativePlacementTest,
     RapidSequentialFocusAndDividerRequestsReplaceDispatchedTarget) {
  RapidSequentialFocusAndDividerRequestsReplaceDispatchedTarget();
}
TEST(CanvasNativePlacementTest,
     KeyboardResizeRequestsExtentWithoutMutatingObservedPose) {
  KeyboardResizeRequestsExtentWithoutMutatingObservedPose();
}
TEST(CanvasNativePlacementTest,
     OmittedAndPreviewNativeCardsNeverEmitPlaceCardIntent) {
  OmittedAndPreviewNativeCardsNeverEmitPlaceCardIntent();
}
TEST(CanvasNativePlacementTest,
     PrepareNativeFrameSkipsUnplaceableIntentsAndNeverFreezesOnNativeRefit) {
  PrepareNativeFrameSkipsUnplaceableIntentsAndNeverFreezesOnNativeRefit();
}
TEST(CanvasNativePlacementTest,
     BeginInteractiveResizeClearsDispatchedIntentAndIgnoredRequestNeverJumpsOnPan) {
  BeginInteractiveResizeClearsDispatchedIntentAndIgnoredRequestNeverJumpsOnPan();
}
TEST(CanvasNativePlacementTest,
     RestoreNativeResizeIntentRecoversSupersededAndConfigurationDiscards) {
  RestoreNativeResizeIntentRecoversSupersededAndConfigurationDiscards();
}
TEST(CanvasNativePlacementTest,
     AlternateAnswerAfterConsumedIntentNeverReRequests) {
  AlternateAnswerAfterConsumedIntentNeverReRequests();
}
TEST(CanvasNativePlacementTest,
     MaterializeMotionPreservesObservedNativeExtentsDuringOpenAnimation) {
  MaterializeMotionPreservesObservedNativeExtentsDuringOpenAnimation();
}
TEST(CanvasNativePlacementTest,
     MaterializeMotionKeepsWebCardMapWorldRestoreUnchanged) {
  MaterializeMotionKeepsWebCardMapWorldRestoreUnchanged();
}
TEST(CanvasNativePlacementTest, ShellFocusHandbackPolicy) {
  ShellFocusHandbackPolicy();
}
TEST(CanvasNativePlacementTest, AlternateAnswerNeverReproposes) {
  NativeResizeAlternateAnswerDoesNotRepropose();
}
TEST(CanvasNativePlacementTest, FocusExitChromeObservedBounds) {
  FocusExitChromeStaysInteractiveAtObservedBoundsDuringPendingResize();
}
TEST(CanvasNativePlacementTest, MaxClampedFocusCardCenters) {
  MaxClampedFocusCardCentersInsideFocusSlot();
}
TEST(CanvasNativePlacementTest, FractionalNativeDock) { FractionalNativeDockKeepsExactConvertedExtents(); }
TEST(CanvasNativePlacementTest, NativeRefitResizeAnchor) { NativeRefitRetryKeepsHeldResizeAnchor(); }
TEST(CanvasNativePlacementTest, DeferredNativeRefitGestures) { NativeRefitWaitsForEveryNonResizeGesture(); }
TEST(CanvasNativePlacementTest, NativeRefitKeepsResizeUndo) { NativeRefitPreservesHeldResizeUndo(); }
TEST(CanvasNativePlacementTest, TouchingPushDeferredNativeFit) { TouchingPushFinishesBeforeDeferredNativeFit(); }
TEST(CanvasNativePlacementTest, DockPartnerDeferredNativeFit) { DockPartnerObservationWaitsForDividerEnd(); }
TEST(CanvasNativePlacementTest, UnchangedNativeDockPartner) { UnchangedNativeDockPartnerKeepsDividerIntent(); }
TEST(CanvasNativePlacementTest, NativePartnerAppliesDividerSample) { NativePartnerAppliesSampleWhileDividerKeepsMoving(); }
TEST(CanvasNativePlacementTest, IdlePublicationKeepsProjection) { IdlePublicationKeepsProjectionRequests(); }
TEST(CanvasNativePlacementTest, LateAppliedSampleKeepsDrop) { LateAppliedSampleDoesNotReplaceUnsentDrop(); }
TEST(CanvasNativePlacementTest, NeighbourRetriesNativeFit) { NeighbourObservationRetriesHiddenNativeFit(); }
TEST(CanvasNativePlacementTest, FractionalPanKeepsObservation) { FractionalPanAndUneditedSnapKeepPublishedGeometry(); }
TEST(CanvasNativePlacementTest, RequestFrameKeepsPreferredExtents) { RequestFrameRetainsOtherPreferredExtents(); }
TEST(CanvasNativePlacementTest, DeferredNativeFitLifecycle) { DeferredNativeRefitLifecycleEnds(); }
TEST(CanvasNativePlacementTest, DeferredNativeFitDockJoin) { TickDockJoinFinishesDeferredNativeFit(); }
TEST(CanvasNativePlacementTest, WebOnlyOutgoingSelection) { WebOnlyOutgoingPaneKeepsEmptyMapSelection(); }
TEST(CanvasNativePlacementTest, NativeDockRefit) { NativeDockExtentsReflowWithoutResizingAnotherApp(); }
TEST(CanvasNativePlacementTest, UndrawableExtent) { UndrawableNativeExtentPreservesAuthoredBounds(); }
TEST(CanvasNativePlacementTest, NativeRepairRecovery) { NativeRepairFailurePreservesLayoutAndRecovers(); }
TEST(CanvasNativePlacementTest, StaleNativeFrontInput) { StaleNativeFrontNeverLeaksPressToHiddenCard(); }
TEST(CanvasNativePlacementTest, EndedNativeInput) { EndedNativeGeometryCannotReclaimInstalledInput(); }
TEST(CanvasNativePlacementTest, GeometryAndBounds) { GeometryAndBounds(); }
TEST(CanvasNativePlacementTest, NativeConstraints) { NativeObservationsAndResizeConstraints(); }
TEST(CanvasNativePlacementTest, ExactNativeProjection) { ExactNativeWireProjection(); }
TEST(CanvasNativePlacementTest, NativeEpochAndIntentLifetime) { NativeEpochsBindingsAndIntentLifetime(); }
TEST(CanvasNativePlacementTest, OneObservedBody) { OneObservedBodyForChromePlacementAndHits(); }
TEST(CanvasNativePlacementTest, OverlappingNativeHairlines) { OverlappingNativeHairlinesSharePaintAndInputOcclusion(); }
TEST(CanvasNativePlacementTest, NativeFrameGeometryLifetime) { NativeEngineFramesRetainObservedGeometry(); }
TEST(CanvasNativePlacementTest, NativeResizeEntries) { NativeEngineResizeEntriesUseAppLimits(); }
TEST(CanvasNativePlacementTest, NativeAutomaticSizePreferences) { NativeAutomaticGeometryClampsWithoutAssumingAcceptance(); }
TEST(CanvasNativePlacementTest, NativeResizeRebase) { NativePointerClampRebasesAtAppliedState(); }
TEST(CanvasNativePlacementTest, NativeSizeIsNotWebPolicy) { NativeBodyDoesNotAcquireWebMinimumBandOrAspect(); }
TEST(CanvasNativePlacementTest, ResizeRequestIsNotPresentation) { NativeResizePreparationCannotAuthorizePresentedInput(); }
TEST(CanvasNativePlacementTest, LiveLimitsRecovery) { NativeLiveLimitsRequestRecoveryWithoutFakeAppliedSize(); }
TEST(CanvasNativePlacementTest, OpacityAndInput) { OpacityPreservesFadesWithoutInvisibleInputTargets(); }
TEST(CanvasNativePlacementTest, CorePresentation) { CorePresentationUsesOneCameraAndContentPose(); }
TEST(CanvasNativePlacementTest, QuantizedNativeSizeAndUnits) { QuantizedScaleKeepsNativeSizeAndConvertsDips(); }
TEST(CanvasNativePlacementTest, ExactLayerCommits) { ExactLayerCommitsAndTerminalFeedback(); }
TEST(CanvasNativePlacementTest, IrrevocableOutput) { CapturedOutputSurvivesConfigureAndLateFeedback(); }
TEST(CanvasNativePlacementTest, MapNativeResizeOverlayInput) {
  MapNativeResizeOverlayInputPreservesInteriorAndOtherModes();
}
#else
int main() {
  FractionalNativeDockKeepsExactConvertedExtents(); NativeRefitRetryKeepsHeldResizeAnchor();
  NativeRefitWaitsForEveryNonResizeGesture(); WebOnlyOutgoingPaneKeepsEmptyMapSelection();
  NativeRefitPreservesHeldResizeUndo();
  TouchingPushFinishesBeforeDeferredNativeFit(); DockPartnerObservationWaitsForDividerEnd();
  UnchangedNativeDockPartnerKeepsDividerIntent(); DeferredNativeRefitLifecycleEnds();
  NativePartnerAppliesSampleWhileDividerKeepsMoving(); IdlePublicationKeepsProjectionRequests();
  LateAppliedSampleDoesNotReplaceUnsentDrop(); NeighbourObservationRetriesHiddenNativeFit();
  FractionalPanAndUneditedSnapKeepPublishedGeometry(); RequestFrameRetainsOtherPreferredExtents();
  TickDockJoinFinishesDeferredNativeFit();
  NativeDockExtentsReflowWithoutResizingAnotherApp();
  UndrawableNativeExtentPreservesAuthoredBounds();
  NativeRepairFailurePreservesLayoutAndRecovers(); EndedNativeGeometryCannotReclaimInstalledInput();
  StaleNativeFrontNeverLeaksPressToHiddenCard();
  NativeObservationsAndResizeConstraints(); ExactNativeWireProjection();
  NativeEpochsBindingsAndIntentLifetime();
  OneObservedBodyForChromePlacementAndHits();
  OverlappingNativeHairlinesSharePaintAndInputOcclusion();
  NativeEngineFramesRetainObservedGeometry();
  NativeEngineResizeEntriesUseAppLimits(); NativeAutomaticGeometryClampsWithoutAssumingAcceptance();
  NativePointerClampRebasesAtAppliedState();
  NativeBodyDoesNotAcquireWebMinimumBandOrAspect();
  NativeResizePreparationCannotAuthorizePresentedInput();
  NativeLiveLimitsRequestRecoveryWithoutFakeAppliedSize();
  GeometryAndBounds(); OpacityPreservesFadesWithoutInvisibleInputTargets();
  CorePresentationUsesOneCameraAndContentPose();
  QuantizedScaleKeepsNativeSizeAndConvertsDips();
  ExactLayerCommitsAndTerminalFeedback();
  CapturedOutputSurvivesConfigureAndLateFeedback();
  MapNativeResizeOverlayInputPreservesInteriorAndOtherModes();
  NativeResizeAlternateAnswerDoesNotRepropose();
  FocusExitChromeStaysInteractiveAtObservedBoundsDuringPendingResize();
  MaxClampedFocusCardCentersInsideFocusSlot();
  ShellFocusHandbackPolicy();
  MaterializeMotionPreservesObservedNativeExtentsDuringOpenAnimation();
  MaterializeMotionKeepsWebCardMapWorldRestoreUnchanged();
  InteractiveNativeResizeDragHandOverAndReleaseSnap24Px();
  InteractiveNativeResizeFromLeftAndBoundaryClampNoSnap();
  InteractiveNativeResizeRevocationsSkipSnapAndRestore();
  AsyncCardGeometryUpdatesWithoutConfigureBumpAndPanZoomTransform();
  FocusZoomEnterExitRequestsExtentWithoutPureDisplayHold();
  ReleaseSnapRequestsExtentWithoutProposalQueue();
  DividerResizeEmitsConcurrentRequestsForAllNativePanes();
  RapidSequentialFocusAndDividerRequestsReplaceDispatchedTarget();
  KeyboardResizeRequestsExtentWithoutMutatingObservedPose();
  OmittedAndPreviewNativeCardsNeverEmitPlaceCardIntent();
  PrepareNativeFrameSkipsUnplaceableIntentsAndNeverFreezesOnNativeRefit();
  BeginInteractiveResizeClearsDispatchedIntentAndIgnoredRequestNeverJumpsOnPan();
  RestoreNativeResizeIntentRecoversSupersededAndConfigurationDiscards();
  AlternateAnswerAfterConsumedIntentNeverReRequests();
  FirstPlacementSizesOversizedMapNativeAppAndRespectsLimits();
  FirstPlacementInFocusAndBackgroundOpenToMap();
  FirstPlacementDeferralAcrossNonResizeGestures();
  FirstPlacementPreservedDuringMapResize();
  FirstPlacementMapResizeNarrowPeerPreservesValidLayout();
  std::cout << checks << " native placement checks, " << failures << " failures\n";
  return failures ? 1 : 0;
}
#endif
