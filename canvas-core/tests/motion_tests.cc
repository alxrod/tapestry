#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <vector>
#include "canvas_core/canvas_engine.h"
#include "canvas_core/workspace_layout.h"
#include "scene_fixture.h"
using namespace holodesk::canvas;
namespace {
int checks=0,failures=0;
#define CHECK(...) do {++checks;if (!(__VA_ARGS__)) {++failures;std::cerr<<__LINE__<<" "<<#__VA_ARGS__<<"\n";}} while(false)
bool Near(double a,double b,double tolerance=1e-4) {return std::abs(a-b)<tolerance;}
const MotionSample* Pane(const MotionFrame& frame,Id card) {
  for (const auto& s:frame.samples) if(s.card==card && s.role==MotionRole::kPane) return &s;
  return nullptr;
}
// Panes and the frame's gutter bands tile the working area inside its inset.
void Cover(const MotionFrame& frame,Bounds viewport,TileSpacing spacing={}) {
  viewport=InsetBounds(viewport,spacing);
  std::set<Id> main;
  for (const auto& s:frame.samples) if(s.role==MotionRole::kPane) main.insert(s.card);
  std::vector<Bounds> rectangles;
  double area=0;
  for (const auto& s:frame.samples) {
    if (s.role==MotionRole::kDrag || (s.role==MotionRole::kOutgoing && main.contains(s.card))) continue;
    const auto r=s.bounds;
    CHECK(r.width>=0 && r.height>=0);
    area+=r.width*r.height;
    if (r.width<=0 || r.height<=0) continue;
    CHECK(r.x>=viewport.x-1e-6 && r.y>=viewport.y-1e-6);
    CHECK(r.right()<=viewport.right()+1e-6 && r.bottom()<=viewport.bottom()+1e-6);
    for (auto other:rectangles) CHECK(!Intersects(r,other));
    rectangles.push_back(r);
  }
  for (const auto& divider:frame.dividers) area+=divider.gutter.width*divider.gutter.height;
  if (!Near(area,viewport.width*viewport.height,.01))
    std::cerr<<"area="<<area<<" target="<<viewport.width*viewport.height<<" time="<<frame.time_ms<<" progress="<<frame.progress<<"\n";
  CHECK(Near(area,viewport.width*viewport.height,.01));
}
Layout Working(Bounds viewport,Policy policy) {
  auto l=ExampleScene("parent-with-children");l.cards.resize(2);
  l.tree=BuildWorkspaceTiles(l,{1,2},viewport,policy,&l.next_id);
  l.mode=Mode::kMultitask;return l;
}
void Curves() {
  for (auto curve:{MotionCurve::kHermite,MotionCurve::kSpring,MotionCurve::kSettlingSpring,
                   MotionCurve::kEase}) {
    auto a=SampleScalar({10,100,35,true},0,700,curve);
    CHECK(a.value==10 && a.velocity==35);
    auto b=SampleScalar({10,100,35,true},700,700,curve);
    CHECK(b.value==100 && b.velocity==0);
    auto c=SampleScalar({10,100,35,true},170,700,curve);
    auto d=SampleScalar({c.value,-40,c.velocity,true},0,700,curve);
    CHECK(Near(c.value,d.value) && Near(c.velocity,d.velocity));
    for(double t=1;t<690;t+=7) {
      auto before=SampleScalar({10,100,35,true},t-.001,700,curve);
      auto after=SampleScalar({10,100,35,true},t+.001,700,curve);
      auto sample=SampleScalar({10,100,35,true},t,700,curve);
      CHECK(Near((after.value-before.value)*500000,sample.velocity,.001));
    }
  }
}
void Partitions() {
  const Policy policy;
  for (const Bounds viewport: {Bounds{0,0,1200,800},Bounds{.5,2.5,1001,751}})
    for (const auto zone:{DropZone::kLeft,DropZone::kRight,DropZone::kTop,DropZone::kBottom}) {
      const auto before=Working(viewport,policy);
      auto after=before;
      CHECK(SplitTop(after,1,2,zone,viewport,policy));
      const auto start=StaticMotionFrame(before,viewport,policy,1000);
      auto plan=BuildMotionPlan(before,start,after,viewport,policy,MotionReason::kSplit,1,1000);
      CHECK(plan.constraint==MotionConstraint::kPartition && !plan.native_independent);
      plan.pixel_scale=2;
      for (double step:{1000.0/60,1000.0/120,53.0})
        for (double elapsed=0;elapsed<240;elapsed+=step) {
          const auto frame=SampleMotionPlan(plan,1000+elapsed);
          Cover(frame,viewport,MultitaskSpacing(policy));
          CHECK(ValidatePresentedFrame(plan,frame));
          for (const auto& s:frame.samples) {
            if (s.role!=MotionRole::kPane) continue;
            const auto track=std::find_if(plan.tracks.begin(),plan.tracks.end(),[&](auto& t){return t.to.card==s.card && t.to.role==MotionRole::kPane;});
            CHECK(track!=plan.tracks.end() && s.content_extent==track->to.content_extent);
          }
        }
      const auto final=SampleMotionPlan(plan,1220);
      const auto destination=StaticMotionFrame(after,viewport,policy,1220);
      for (const auto& s:final.samples) {
        auto target=Pane(destination,s.card);CHECK(target);
        if (target) {
          // Device-pixel rounding stays bounded and shared, including half-DIP origins.
          CHECK(std::abs(s.bounds.x-target->bounds.x)<=1);
          CHECK(std::abs(s.bounds.width-target->bounds.width)<=1);
        }
      }
      auto closed=after;
      const Id removed=closed.active;
      closed.tree=RemoveLeaf(*closed.tree,removed);
      std::erase_if(closed.cards,[&](auto& c){return c.id==removed;});closed.active=1;
      const auto close_plan=BuildMotionPlan(after,StaticMotionFrame(after,viewport,policy,2000),closed,viewport,policy,MotionReason::kClose,2,2000);
      CHECK(close_plan.constraint==MotionConstraint::kPartition);
      for(double elapsed=0;elapsed<=220;elapsed+=4) Cover(SampleMotionPlan(close_plan,2000+elapsed),viewport,MultitaskSpacing(policy));
    }
}
void MapMotion() {
  const Bounds viewport{18,92,1200,800};Policy policy{.linking_enabled = true};
  auto source=ExampleScene("two-row-desk");source.cards.resize(3);
  auto target=source;
  CHECK(JoinMapDock(target,2,{1,DropZone::kRight,{},true},policy));
  const auto frame=StaticMotionFrame(source,viewport,policy,1000);
  auto plan=BuildMotionPlan(source,frame,target,viewport,policy,MotionReason::kSnap,1,1000);
  CHECK(plan.constraint==MotionConstraint::kMap && !plan.native_independent);
  for(double elapsed=0;elapsed<=220;elapsed+=2) {
    const auto sample=SampleMotionPlan(plan,1000+elapsed);
    CHECK(ValidatePresentedFrame(plan,sample));
    std::vector<Bounds> boxes;
    for (const auto& pane:sample.samples) {
      if (pane.role!=MotionRole::kPane) continue;
      for(auto other:boxes) CHECK(!Intersects(pane.bounds,other));
      boxes.push_back(pane.bounds);
    }
  }
  auto moved=source;moved.cards[0].bounds.x-=500;
  plan=BuildMotionPlan(source,frame,moved,viewport,policy,MotionReason::kUndo,2,1000);
  auto halfway=SampleMotionPlan(plan,1090);
  auto reverse=BuildMotionPlan(moved,halfway,source,viewport,policy,MotionReason::kUndo,3,1090);
  auto restarted=SampleMotionPlan(reverse,1090);
  CHECK(Near(Pane(halfway,1)->bounds.x,Pane(restarted,1)->bounds.x));
  CHECK(Near(Pane(halfway,1)->velocity.x,Pane(restarted,1)->velocity.x,3));
}
void VisualMapSpacingShapesLivePagesAndPreservesRetainedExtents() {
  Layout layout;
  layout.cards = {{1, {0, 60, 640, 830}, {1000}},
                  {2, {1600, 60, 1400, 900}, {1001}}};
  layout.active = 1;
  const auto authored = layout;
  for (bool live_map : {false, true}) {
    for (double height : {624.0, 952.0}) {
      const Bounds viewport{18, 92, 1400, height};
      Policy unspaced;
      unspaced.live_map = live_map;
      unspaced.map_gap = 0;
      unspaced.map_card_inset = 0;
      unspaced.window_chrome =
          WindowChromeMetrics{40, 12, 8, 12, -4, 20, 24, 2, 6, 18, 92};
      const auto baseline = StaticMotionFrame(layout, viewport, unspaced, 0);
      for (double gap : {20.0, 60.0}) {
        auto spaced = unspaced;
        spaced.map_gap = gap;
        spaced.map_card_inset = 3;
        const auto frame = StaticMotionFrame(layout, viewport, spaced, 0);
        for (const auto& sample : frame.samples) {
          const auto* original = Pane(baseline, sample.card);
          const auto* card = FindCard(layout, sample.card);
          CHECK(original && card);
          if (!original || !card) continue;
          // Live pages keep their width and take the drawn slot's aspect;
          // retained captures keep the complete original document extent.
          if (!live_map)
            CHECK(sample.content_extent == original->content_extent);
          CHECK(Near(sample.content_extent.width, card->bounds.width));
          CHECK(sample.bounds.width < original->bounds.width);
          CHECK(sample.bounds == ProjectMapCard(
              card->bounds, viewport, layout.camera_x, layout.camera_y,
              MapCardInset(card->bounds, viewport, spaced)));
          CHECK(sample.fit_content);
          const auto content = MotionSampleContentBounds(sample, Mode::kMap, spaced);
          const auto slot = MotionContentBounds(sample.bounds, Mode::kMap, spaced);
          CHECK(content.x >= slot.x - 1e-6 && content.y >= slot.y - 1e-6);
          if (live_map) {
            CHECK(Near(content.x, slot.x) && Near(content.y, slot.y));
            CHECK(Near(content.width, slot.width) && Near(content.height, slot.height));
          }
          CHECK(content.right() <= slot.right() + 1e-6);
          CHECK(content.bottom() <= slot.bottom() + 1e-6);
          CHECK(Near(content.width / sample.content_extent.width,
                     content.height / sample.content_extent.height));
          CHECK(sample.content_policy == original->content_policy);
        }
      }
    }
  }
  CHECK(layout == authored);
}
void MapSpacingPreservesAStackCountThatFitsAtTheBaselineInset() {
  const Bounds host{0, 0, 1400, 952};
  const auto viewport = AllocateCanvasViewport(host, Mode::kMap).bounds;
  Policy policy;
  policy.reduced_motion = true;
  policy.window_chrome = WindowChromeMetrics{
      40, 12, 8, 12, -4, 20, 24, 2, 6, 18, 92, 30, 7, 24, 18};
  const auto& metrics = *policy.window_chrome;
  for (std::size_t count : {3u, 10u, 100u}) {
    const double controls = metrics.padding_left + metrics.lights_margin_left +
        3 * metrics.light_size + 2 * metrics.gap + metrics.spread_favicon_width +
        StackCountWidth(count, metrics) + metrics.action_gap + metrics.action_size +
        metrics.padding_right;
    const double width = (controls + 2 * policy.map_card_inset + 2) / MapScale(viewport);
    Layout layout;
    layout.cards = {{1, {0, 60, width, 830}, {}}};
    for (std::size_t index = 0; index < count; ++index)
      layout.cards.front().windows.push_back(1000 + index);
    layout.active = 1;
    CanvasEngine engine(layout, policy);
    engine.SetViewport(host, 0);
    const auto pane = engine.Project(1000).cards.front();
    CHECK(pane.bounds.width >= controls);
    CHECK(pane.bounds.width <= width * MapScale(viewport) - 2 * policy.map_card_inset);
    engine.Perform(Action::kStackSpread, 1000);
    const auto spread = engine.Project(2000).stack_spread;
    CHECK(spread && spread->count.width > 0);
    if (spread) {
      CHECK(Near(spread->count.width, StackCountWidth(count, metrics)));
      for (const auto& member : spread->members)
        CHECK(Near(member.frame.width, pane.bounds.width));
    }
    CHECK(engine.layout().cards == layout.cards);
  }
}
void Engine() {
  const Bounds viewport{0,0,1200,800};Policy policy;
  auto initial=ExampleScene("two-row-desk");initial.cards.resize(2);
  CanvasEngine e(initial,policy);e.SetViewport(viewport,0);
  e.Perform(Action::kFocus,1000);
  const auto first=e.Present(1080);
  CHECK(first.animating && !first.edit_ready);
  e.Perform(Action::kMap,1080);
  const auto reverse=e.Present(1080);
  for (const auto& sample:first.samples) {
    const auto same=std::find_if(reverse.samples.begin(),reverse.samples.end(),[&](auto& s){return s.card==sample.card && s.window==sample.window;});
    CHECK(same!=reverse.samples.end());
    if (same!=reverse.samples.end()) {
      CHECK(Near(same->bounds.x,sample.bounds.x) && Near(same->bounds.width,sample.bounds.width));
      CHECK(Near(same->velocity.x,sample.velocity.x) && Near(same->opacity,sample.opacity));
    }
  }
  CHECK(!e.ObservePresentation(first));
  auto observed=e.Present(1130);
  CHECK(e.ObservePresentation(observed));
  auto invalid=observed;invalid.samples.clear();CHECK(!e.ObservePresentation(invalid));
  invalid=observed;invalid.samples[0].bounds.x=std::numeric_limits<double>::quiet_NaN();CHECK(!e.ObservePresentation(invalid));
  const auto generation=e.motion_plan().generation;
  e.Perform(Action::kFocus,1130);
  CHECK(e.motion_plan().generation!=generation);
  CHECK(!e.CompleteMotion(generation,2000));
  const auto destination=e.Present(2000);
  CHECK(e.ObservePresentation(destination));
  CHECK(e.CompleteMotion(destination.generation,2000));
  CHECK(DiffMotionFrames(e.Present(2000),e.Present(2100)).empty());
  e.Perform(Action::kToggleMotion,2200);
  e.Perform(Action::kMap,2201);CHECK(!e.Present(2201).animating);

  policy.wait_for_surfaces=true;
  CanvasEngine barrier(initial,policy);barrier.SetViewport(viewport,0);
  barrier.Perform(Action::kFocus,1000);
  CHECK(barrier.Present(1200).waiting);
  const Id window=barrier.active_window();
  const auto old=barrier.surface_policy().surfaces().at(window);
  barrier.surface_policy().DocumentChanged(window);
  CHECK(!barrier.surface_policy().Ready(window,old.generation,old.document,true));
  const auto fresh=barrier.surface_policy().surfaces().at(window);
  CHECK(barrier.surface_policy().Ready(window,fresh.generation,fresh.document,true));
  barrier.Tick(1300);CHECK(!barrier.Present(1300).waiting && barrier.Present(1300).progress==0);
  CHECK(!barrier.Present(1600).animating);
  barrier.Perform(Action::kMap,1700);barrier.Tick(4000);
  CHECK(!barrier.Present(4000).waiting);CHECK(!barrier.Present(4300).animating);
}
void EndingMotionEarlyResumesTheSameNativePage() {
  Policy policy;
  policy.wait_for_surfaces = true;
  for (const bool deactivate : {false, true}) {
    for (const bool waiting : {false, true}) {
      auto initial = ExampleScene("two-row-desk");
      initial.cards.resize(2);
      initial.mode = Mode::kFocus;
      CanvasEngine engine(initial, policy);
      engine.SetViewport({0, 0, 1600, 1000}, 0);
      const auto source = engine.surface_policy().surfaces().at(1000);
      CHECK(engine.surface_policy().Ready(1000, source.generation, source.document, true));
      engine.Perform(Action::kTileAll, 1000);
      CHECK(engine.Present(1010).waiting);
      const auto retained = engine.surface_policy().surfaces().at(1000);
      CHECK(retained.mode == SurfaceMode::kRetainPending);
      if (!waiting) {
        const auto pending = engine.surface_policy().surfaces();
        for (const auto& [window, surface] : pending)
          if (surface.mode == SurfaceMode::kRetainPending ||
              surface.mode == SurfaceMode::kResumePending)
            CHECK(engine.surface_policy().Ready(window, surface.generation,
                                                surface.document, true));
        engine.Tick(1020);
        CHECK(!engine.Present(1030).waiting);
        CHECK(engine.Present(1030).animating);
      }
      const auto destination = engine.layout();
      if (deactivate)
        engine.Deactivate(1030);
      else
        engine.Perform(Action::kToggleMotion, 1030);
      CHECK(engine.layout() == destination);
      CHECK(!engine.animating(1030));
      const auto resumed = engine.surface_policy().surfaces().at(1000);
      CHECK(resumed.mode == SurfaceMode::kResumePending);
      CHECK(resumed.document == source.document);
      CHECK(resumed.generation != retained.generation);
      CHECK(!engine.surface_policy().Ready(1000, retained.generation, retained.document, true));
      CHECK(engine.surface_policy().Ready(1000, resumed.generation, resumed.document, true));
      CHECK(engine.surface_policy().surfaces().at(1000).mode == SurfaceMode::kLive);
    }
  }
}
void ReplacementBeforeItsFirstPresentationKeepsTheDisplayedOrigin() {
  const Bounds viewport{0,0,1200,800};
  auto initial=ExampleScene("two-row-desk");initial.cards.resize(2);
  for (double scale : {0.0,1.0,2.0}) {
    CanvasEngine engine(initial);engine.SetViewport(viewport,0);
    engine.Perform(Action::kFocus,1000);
    const auto logical=engine.Present(1070);
    const auto physical=scale ? *QuantizeMotionBounds(logical,scale) : logical;
    CHECK(engine.ObservePresentation(logical,scale));
    // The UI can replace a queued animation several times while the display
    // still shows the last receipt. No new generation has presented yet.
    for (auto [action,time] : std::vector<std::pair<Action,double>>{
           {Action::kMap,1140},{Action::kFocus,1180},{Action::kMap,1500}}) {
      engine.Perform(action,time);
      const auto origin=engine.Present(time);
      for (const auto& sample:physical.samples) {
        const auto same=std::find_if(origin.samples.begin(),origin.samples.end(),[&](auto& s){
          return s.card==sample.card && s.window==sample.window;
        });
        CHECK(same!=origin.samples.end());
        if (same==origin.samples.end()) continue;
        CHECK(same->bounds==sample.bounds);
        CHECK(same->velocity==sample.velocity);
        CHECK(Near(same->opacity,sample.opacity));
      }
      CHECK(!engine.ObservePresentation(logical)); // Cannot acknowledge a newer plan.
    }
    const auto latest=engine.Present(1560);
    CHECK(engine.ObservePresentation(latest,scale));
    const auto shown=scale ? *QuantizeMotionBounds(latest,scale) : latest;
    engine.Perform(Action::kFocus,1590);
    const auto replaced=engine.Present(1590);
    CHECK(Pane(replaced,1) && Pane(shown,1));
    CHECK(Pane(replaced,1)->bounds==Pane(shown,1)->bounds);

    CanvasEngine settled(initial);settled.SetViewport(viewport,0);
    settled.Perform(Action::kFocus,1000);
    const auto endpoint=settled.Present(2000);
    CHECK(settled.ObservePresentation(endpoint,scale));
    CHECK(settled.CompleteMotion(endpoint.generation,2000));
    settled.Perform(Action::kMap,2100);
    settled.Perform(Action::kFocus,2120); // Map never reached the display.
    const auto unchanged=settled.Present(2120);
    CHECK(Pane(unchanged,1)->bounds==Pane(endpoint,1)->bounds);
    CHECK(Pane(unchanged,1)->velocity==Bounds{});
  }
  Policy waiting_policy;waiting_policy.wait_for_surfaces=true;
  initial.mode=Mode::kFocus;
  CanvasEngine waiting(initial,waiting_policy);waiting.SetViewport(viewport,0);
  waiting.Perform(Action::kTileAll,1000);
  const auto retained=waiting.Present(1010);
  CHECK(retained.waiting && waiting.ObservePresentation(retained));
  const auto surfaces=waiting.surface_policy().surfaces();
  for (const auto& [window,surface]:surfaces)
    if (surface.mode==SurfaceMode::kRetainPending || surface.mode==SurfaceMode::kResumePending)
      CHECK(waiting.surface_policy().Ready(window,surface.generation,surface.document,true));
  waiting.Tick(1020);
  CHECK(!waiting.Present(1020).waiting);
  waiting.Perform(Action::kMap,1040);
  const auto reversed=waiting.Present(1040);
  CHECK(Pane(reversed,1)->bounds==Pane(retained,1)->bounds);
}
void NavigationAndGrab() {
  const Bounds viewport{0,0,1200,800};Policy policy;
  auto initial=ExampleScene("two-row-desk");initial.cards.resize(2);
  CanvasEngine e(initial,policy);e.SetViewport(viewport,0);
  auto title=e.Project(1000).cards.front().hits.title;
  const Point start{title.x+10,title.y+15};
  e.PointerDown(start,1,1,1000);e.PointerUp({start.x+100,start.y},1,1010);
  e.Perform(Action::kUndo,2000);
  const auto canonical=e.layout();
  const auto before=e.Present(2050);
  const auto* window=Pane(before,1);CHECK(window);
  Point body{window->bounds.x+window->bounds.width/2,window->bounds.bottom()-40};
  e.PointerDown(body,1,1,2050);e.PointerUp(body,1,2051);
  CHECK(e.layout().cards==canonical.cards);
  const auto generation=e.motion_plan().generation;
  e.Wheel(1,1,2060);
  CHECK(e.motion_plan().generation==generation);
  CHECK(e.layout().cards==canonical.cards);
  const auto observed=e.Present(2070);
  CHECK(e.ObservePresentation(observed));
  const auto pose=Pane(observed,1)->bounds;
  e.PointerDown({pose.x+10,pose.y+15},1,1,2070);
  CHECK(e.gesture().kind==GestureKind::kMapMove);
  e.PointerMove({pose.x+50,pose.y+15},2071);
  const auto moved=e.Present(2071);
  CHECK(Near(Pane(moved,1)->bounds.x,pose.x+40));
  for(const auto& sample:moved.samples) CHECK(sample.content_policy==ContentExtentPolicy::kRetain);
  e.Cancel(2072);
  CHECK(e.layout().cards==canonical.cards);
  CHECK(e.motion_plan().reason==MotionReason::kCancel);
  e.Tick(4000);
  e.Wheel(0,2,5000);e.Tick(5200);
  const auto camera=e.camera_motion();CHECK(camera);
  if(camera) {
    for(double elapsed:{0.0,50.0,250.0,700.0})
      CHECK(Near(SampleCameraMotion(*camera,5200+elapsed).value,
                 SampleMapCameraReturn(camera->y.from,elapsed)));
  }
}
void ReceiptOrderCanMaterializeAnOlderCurvePoseAfterCancellation() {
  auto scene=ExampleScene("two-row-desk");scene.cards.resize(2);
  CanvasEngine engine(scene);engine.SetViewport({0,0,1200,800},0);
  engine.Perform(Action::kFocus,1000);
  const auto earlier=engine.Present(1070),later=engine.Present(1120);
  CHECK(engine.ObservePresentationReceipt(earlier,20));
  CHECK(engine.ObservePresentationReceipt(later,21));
  CHECK(!engine.ObservePresentation(earlier)); // Unordered stale samples still fail.
  CHECK(!engine.ObservePresentationReceipt(earlier,20));
  CHECK(!engine.ObservePresentationReceipt(earlier,21));
  CHECK(!engine.ObservePresentationReceipt(earlier,0));
  auto invalid=earlier;invalid.samples.clear();
  CHECK(!engine.ObservePresentationReceipt(invalid,22));
  CHECK(engine.ObservePresentationReceipt(earlier,22)); // A real newer cancellation commit.
  CHECK(!engine.ObservePresentationReceipt(later,21));
  engine.Perform(Action::kMap,1150);
  const auto origin=engine.Present(1150);
  CHECK(Pane(origin,1)->bounds==Pane(earlier,1)->bounds);
  CHECK(Pane(origin,1)->velocity==Pane(earlier,1)->velocity);
  CHECK(!engine.ObservePresentationReceipt(later,23)); // Old generation cannot acknowledge replacement.
  CHECK(engine.ObservePresentationReceipt(engine.Present(1180),23));
}
// Focus panes sit edge to edge, so a Focus dock's partition motion needs room
// for its panes alone, not for Multitask gutters.
void FocusDockPartitionNeedsNoGutters() {
  const Bounds viewport{0,0,370,300};Policy policy{.linking_enabled = true};
  auto source=ExampleScene("two-row-desk");source.cards.resize(3);
  source.mode=Mode::kFocus;source.active=1;
  auto target=source;
  CHECK(JoinMapDock(target,2,{1,DropZone::kRight,{},true},policy));
  CHECK(target.map_docks.size()==1);
  // Two 180 DIP panes fit 370 DIP edge to edge, but not with an 8 DIP gutter
  // and inset.
  CHECK(PlaceTree(Tile{10,0,Axis::kAcross,.5,{{11,1,Axis::kAcross,.5,{}},{12,2,Axis::kAcross,.5,{}}}},
                  viewport,policy).feasible);
  CHECK(!PlaceTree(Tile{10,0,Axis::kAcross,.5,{{11,1,Axis::kAcross,.5,{}},{12,2,Axis::kAcross,.5,{}}}},
                   viewport,policy,1,MultitaskSpacing(policy)).feasible);
  const auto plan=BuildMotionPlan(source,StaticMotionFrame(source,viewport,policy,1000),target,
                                  viewport,policy,MotionReason::kSnap,1,1000);
  CHECK(plan.constraint==MotionConstraint::kPartition && plan.partition);
  CHECK(plan.spacing.gutter==0 && plan.spacing.inset==0);
  for(double elapsed=0;elapsed<=220;elapsed+=11)
    CHECK(ValidatePresentedFrame(plan,SampleMotionPlan(plan,1000+elapsed)));
}
// A divider retargeted mid-flight divides by the extent it measures between
// the two sides, the same gap its ratio subtracts, not by the nominal gutter.
void RetargetedDividerVelocityUsesTheMeasuredGap() {
  const Bounds viewport{0,0,1000,700};Policy policy;
  const auto layout=Working(viewport,policy);
  CHECK(layout.tree && !layout.tree->leaf() && layout.tree->axis==Axis::kAcross);
  if (!layout.tree || layout.tree->leaf() || layout.tree->axis!=Axis::kAcross) return;
  auto presented=StaticMotionFrame(layout,viewport,policy,0);
  const auto find=[&](Id card) {
    return std::find_if(presented.samples.begin(),presented.samples.end(),
                        [&](const auto& s){return s.card==card && s.role==MotionRole::kPane;});
  };
  const auto first=find(layout.tree->children[0].card),second=find(layout.tree->children[1].card);
  CHECK(first!=presented.samples.end() && second!=presented.samples.end());
  if (first==presented.samples.end() || second==presented.samples.end()) return;
  // Three DIP apart: the gutter is partly closed, as when a pane collapses.
  first->bounds={8,8,400,684};second->bounds={411,8,581,684};
  first->velocity={0,0,20,0};second->velocity={20,0,-20,0};
  const auto plan=BuildMotionPlan(layout,presented,layout,viewport,policy,MotionReason::kSettle,1,0);
  CHECK(plan.constraint==MotionConstraint::kPartition && plan.splits.size()==1);
  if (plan.splits.size()!=1) return;
  // (child velocity * length - child extent * parent velocity) / length^2, with
  // length the 984 DIP parent less the 3 DIP gap.
  CHECK(Near(plan.splits.front().ratio.velocity,20.0/981,1e-9));
  CHECK(Near(plan.splits.front().ratio.from,400.0/981,1e-9));
}
void NestedAndRetargetedPartitions() {
  const Bounds viewport{0,0,1600,1000};Policy policy{.linking_enabled = true};
  auto source=ExampleScene("two-row-desk");source.cards.resize(4);
  for(auto [id,zone]:std::vector<std::pair<Id,DropZone>>{{2,DropZone::kRight},{3,DropZone::kRight},{4,DropZone::kBottom}}) {
    auto target=source;
    CHECK(JoinMapDock(target,id,{1,zone,{},true},policy));
    const auto plan=BuildMotionPlan(source,StaticMotionFrame(source,viewport,policy,0),target,viewport,policy,MotionReason::kSnap,id,0);
    for(double time=0;time<=220;time+=11) {
      const auto frame=SampleMotionPlan(plan,time);
      CHECK(ValidatePresentedFrame(plan,frame));
    }
    source=target;
  }
  auto working=Working(viewport,policy);
  CHECK(SplitTop(working,1,2,DropZone::kBottom,viewport,policy));
  auto target=working;
  auto root=target.tree->id;
  // The pointer at (1100, 500) holds the gutter's center line.
  const auto measure=MeasureSplit(*target.tree,root,viewport,policy);
  CHECK(measure);
  if(measure) {
    const double pointer=measure->axis==Axis::kAcross ? 1100 : 500;
    FindTile(*target.tree,root)->ratio=
        std::clamp(pointer-measure->origin-measure->gutter/2,measure->lo,measure->hi)/measure->length;
  }
  auto plan=BuildMotionPlan(working,StaticMotionFrame(working,viewport,policy,0),target,viewport,policy,MotionReason::kSettle,10,0);
  auto middle=SampleMotionPlan(plan,100);
  auto reverse=BuildMotionPlan(target,middle,working,viewport,policy,MotionReason::kUndo,11,100);
  const auto restarted=SampleMotionPlan(reverse,100);
  Cover(restarted,viewport,MultitaskSpacing(policy));
  for(const auto& sample:middle.samples) {
    const auto* next=Pane(restarted,sample.card);CHECK(next);
    if(next) {
      CHECK(std::abs(next->bounds.x-sample.bounds.x)<=1);
      CHECK(std::abs(next->bounds.width-sample.bounds.width)<=1);
    }
  }
}
void WorkspaceHistoryAndAcceptedObservations() {
  auto initial = ExampleScene("two-row-desk");
  initial.cards.resize(2);
  CanvasEngine engine(initial, {}, HistoryOwner::kWorkspace);
  const auto pending = engine.surface_policy().surfaces();
  for (const auto& [window, surface] : pending)
    CHECK(engine.surface_policy().Ready(window, surface.generation, surface.document, true));
  const auto retained = engine.surface_policy().surfaces();
  auto accepted = initial;
  accepted.cards.front().bounds.x = 2100;
  CHECK(engine.ObserveLayout(accepted, 1000, MotionReason::kUndo));
  CHECK(engine.layout() == accepted);
  CHECK(engine.surface_policy().surfaces() == retained);
  const auto generation = engine.motion_plan().generation;
  CHECK(engine.ObserveLayout(accepted, 1050, MotionReason::kUndo));
  CHECK(engine.motion_plan().generation == generation);
  engine.Perform(Action::kTileAll, 2000);
  const auto tiled = engine.layout();
  engine.Perform(Action::kUndo, 2300);
  CHECK(engine.layout() == tiled);
  auto effects = engine.TakeEffects();
  CHECK(effects.size() == 1 && effects.front().kind == EffectKind::kUndo);
  engine.Perform(Action::kRedo, 2301);
  effects = engine.TakeEffects();
  CHECK(effects.size() == 1 && effects.front().kind == EffectKind::kRedo);
  engine.surface_policy().DocumentChanged(1000);
  const auto document = engine.surface_policy().surfaces().at(1000).document;
  CHECK(engine.ObserveLayout(accepted, 2400, MotionReason::kUndo));
  CHECK(engine.surface_policy().surfaces().at(1000).document == document);
  const auto good = engine.layout();
  auto invalid = good;
  invalid.cards.front().windows = invalid.cards.back().windows;
  CHECK(!engine.ObserveLayout(invalid, 2500, MotionReason::kUndo));
  CHECK(engine.layout() == good);
  auto closed = good;
  closed.cards.pop_back();
  CHECK(engine.ObserveLayout(closed, 2600, MotionReason::kClose));
  CHECK(!engine.surface_policy().surfaces().contains(1001));
  CHECK(engine.surface_policy().surfaces().at(1000).document == document);
  CHECK(engine.motion_plan().reason == MotionReason::kClose);
}
void NativeLiveMotionRetainsSourcesAndResumesAtTheEndpoint() {
  auto initial = ExampleScene("two-row-desk");
  initial.cards.resize(2);
  initial.mode = Mode::kFocus;
  Policy policy;
  policy.wait_for_surfaces = true;
  CanvasEngine engine(initial, policy, HistoryOwner::kWorkspace);
  engine.SetViewport({0, 0, 1600, 1000}, 0);
  const auto source = engine.surface_policy().surfaces().at(1000);
  CHECK(engine.surface_policy().Ready(1000, source.generation, source.document, true));
  engine.Perform(Action::kTileAll, 1000);
  const auto retained = engine.surface_policy().surfaces().at(1000);
  CHECK(retained.mode == SurfaceMode::kRetainPending);
  CHECK(retained.document == source.document);
  CHECK(retained.generation != source.generation);
  CHECK(engine.Present(1010).waiting);
  CHECK(!engine.surface_policy().Ready(1000, source.generation, source.document, true));
  const auto pending = engine.surface_policy().surfaces();
  for (const auto& [window, surface] : pending)
    if (surface.mode == SurfaceMode::kRetainPending ||
        surface.mode == SurfaceMode::kResumePending)
      CHECK(engine.surface_policy().Ready(window, surface.generation, surface.document, true));
  engine.Tick(1020);
  CHECK(!engine.Present(1020).waiting);
  CHECK(engine.surface_policy().surfaces().at(1000).mode == SurfaceMode::kFrozen);
  engine.Tick(1300);
  const auto resumed = engine.surface_policy().surfaces().at(1000);
  CHECK(resumed.mode == SurfaceMode::kResumePending);
  CHECK(resumed.document == source.document);
  CHECK(resumed.generation != retained.generation);
  CHECK(!engine.surface_policy().Ready(1000, retained.generation, retained.document, true));
  CHECK(engine.surface_policy().Ready(1000, resumed.generation, resumed.document, true));
  engine.Tick(1400);
  CHECK(engine.surface_policy().surfaces().at(1000).mode == SurfaceMode::kLive);
  CHECK(!engine.PerformForWindow(9999, Action::kClose, 1500));
  CHECK(engine.TakeEffects().empty());
  CHECK(engine.PerformForWindow(1001, Action::kFocus, 1500));
  CHECK(engine.active_window() == 1001);
  CHECK(engine.layout().mode == Mode::kFocus);
  CHECK(engine.surface_policy().surfaces().at(1000).mode == SurfaceMode::kRetainPending);
  CHECK(engine.Present(1510).waiting);
  const auto refused = engine.surface_policy().surfaces().at(1001);
  CHECK(engine.surface_policy().Ready(1001, refused.generation, refused.document, false));
  engine.Tick(4000);
  engine.Tick(4300);
  const auto unavailable = engine.surface_policy().surfaces().at(1001);
  CHECK(unavailable.mode == SurfaceMode::kUnavailable);
  engine.Tick(9000);
  CHECK(engine.surface_policy().surfaces().at(1001) == unavailable);
  engine.Perform(Action::kFocus, 10000);
  CHECK(engine.surface_policy().surfaces().at(1001).mode == SurfaceMode::kResumePending);
}
void FocusingTheOpeningPageKeepsItsLiveSurface() {
  Policy policy;
  policy.wait_for_surfaces = true;
  policy.live_map = true;
  CanvasEngine engine({}, policy, HistoryOwner::kWorkspace);
  engine.SetViewport({0, 0, 1400, 952}, 0);
  constexpr Id page = 1000;
  engine.AdmitWindow(page, 0, false, 100);
  CHECK(engine.layout().mode == Mode::kFocus);
  const auto opening = engine.surface_policy().surfaces().at(page);
  CHECK(opening.mode == SurfaceMode::kResumePending);
  CHECK(engine.surface_policy().Ready(page, opening.generation, opening.document, true));
  engine.surface_policy().DocumentChanged(page);
  engine.Tick(110);
  const auto live = engine.surface_policy().surfaces().at(page);
  CHECK(live.mode == SurfaceMode::kLive);
  const auto shown = engine.Present(145);
  CHECK(shown.animating);
  CHECK(engine.ObservePresentation(shown));
  const auto generation = engine.motion_plan().generation;

  CHECK(engine.PerformForWindow(page, Action::kFocus, 150));
  CHECK(engine.motion_plan().generation == generation);
  CHECK(engine.surface_policy().surfaces().at(page) == live);
  engine.Tick(150 + policy.motion_ms + 1);
  CHECK(engine.surface_policy().surfaces().at(page) == live);
}
void NativeInputUsesTheAppliedFrameDuringAndAfterAClockDeadline() {
  const Bounds viewport{0, 0, 1400, 952};
  const Policy policy;
  for (double input_time : {1100.0, 1400.0}) {
    auto initial = ExampleScene("two-row-desk");
    initial.cards.resize(1);
    initial.cards.front().bounds = {280, 400, 640, 830};
    CanvasEngine engine(initial, policy, HistoryOwner::kWorkspace);
    engine.SetViewport(viewport, 0);
    auto accepted = initial;
    accepted.cards.front().bounds.x += 600;
    CHECK(engine.ObserveLayout(accepted, 1000, MotionReason::kSettle));
    const auto applied = engine.Present(1040);
    CHECK(applied.animating && applied.edit_ready);
    const auto* pane = Pane(applied, initial.cards.front().id);
    CHECK(pane);
    if (!pane) continue;
    const Point grip{pane->bounds.right() - 6, pane->bounds.bottom() - 6};
    const auto predicted = engine.Present(input_time);
    const auto* predicted_pane = Pane(predicted, initial.cards.front().id);
    CHECK(predicted_pane && predicted_pane->bounds.x > pane->bounds.x + policy.resize_target);
    CHECK(engine.ObservePresentation(applied));
    engine.PointerDown(grip, 1, 1, input_time);
    CHECK(engine.gesture().kind == GestureKind::kMapResize);
    engine.PointerMove({grip.x + 30, grip.y + 20}, input_time + 1);
    const auto& resized = engine.layout().cards.front().bounds;
    const double scale = MapScale(engine.viewport());
    const double inset = MapCardInset(initial.cards.front().bounds,
                                      engine.viewport(), policy);
    CHECK(Near(resized.width, (pane->bounds.width + 2 * inset + 30) / scale));
    CHECK(Near(resized.height, (pane->bounds.height + 2 * inset + 20) / scale));
    engine.Cancel(input_time + 2);
    CHECK(engine.layout().cards == accepted.cards);
  }
}
void NativeDividerGrabMaterializesThePresentedPartition() {
  const Bounds viewport{0,0,1400,952};
  // The divider follows the pointer exactly here; detents have their own test.
  Policy policy;
  policy.divider_snap_distance=0;
  for (auto axis : {Axis::kAcross, Axis::kDown})
    for (double input_time : {1100.,1400.}) {
      auto initial=Working(viewport,policy);
      initial.tree->axis=axis;initial.tree->ratio=.25;
      CanvasEngine engine(initial,policy,HistoryOwner::kWorkspace);
      engine.SetViewport(viewport,0);
      auto accepted=initial;accepted.tree->ratio=.75;
      CHECK(engine.ObserveLayout(accepted,1000,MotionReason::kSettle));
      const auto applied=engine.Present(1040);
      CHECK(applied.animating && applied.edit_ready && !applied.dividers.empty());
      if (applied.dividers.empty()) continue;
      const auto divider=applied.dividers.front();
      const Point point{divider.hit.x+divider.hit.width/2,
                        divider.hit.y+divider.hit.height/2};
      CHECK(engine.ObservePresentation(applied));
      engine.PointerDown(point,1,1,input_time);
      CHECK(engine.gesture().kind==GestureKind::kDivider);
      if (engine.gesture().kind!=GestureKind::kDivider) continue;
      const Point moved{point.x+(axis==Axis::kAcross ? 30:0),
                        point.y+(axis==Axis::kDown ? 30:0)};
      engine.PointerMove(moved,input_time+1);
      const auto shown=engine.Project(input_time+1);
      const auto actual=std::find_if(shown.dividers.begin(),shown.dividers.end(),
          [&](const auto& d){return d.node==divider.node;});
      CHECK(actual!=shown.dividers.end());
      if (actual!=shown.dividers.end()) {
        CHECK(Near(actual->line.x,divider.line.x+(axis==Axis::kAcross ? 30:0),1.01));
        CHECK(Near(actual->line.y,divider.line.y+(axis==Axis::kDown ? 30:0),1.01));
      }
      engine.Cancel(input_time+2);
      CHECK(engine.layout().tree==accepted.tree);
    }
}
void AdjacentResizeHandlesCannotStealInputInsideAnotherPane() {
  Policy policy;policy.resize_outset=14;policy.resize_inside=10;policy.resize_target=56;
  for (double gap : {0.,2.,8.}) for (bool reverse : {false,true}) {
    Layout scene;scene.active=2;scene.next_id=100;
    scene.cards={{1,{100,100,740,830},{11}}, {2,{840+gap,100,740,830},{22}}};
    if (reverse) std::reverse(scene.cards.begin(),scene.cards.end());
    CanvasEngine engine(scene,policy);engine.SetViewport({0,0,1400,800},0);
    const auto shown=engine.Project(1000);
    const auto pane=std::find_if(shown.cards.begin(),shown.cards.end(),
                                [](const auto& c){return c.window==11;});
    CHECK(pane!=shown.cards.end());if(pane==shown.cards.end()) continue;
    const Point grip{pane->bounds.right()-6,pane->bounds.bottom()-6};
    engine.PointerDown(grip,1,1,1000);
    CHECK(engine.gesture().kind==GestureKind::kMapResize);
    CHECK(engine.gesture().window==11);
    CHECK(!engine.gesture().resize_from_left);
    if (engine.gesture().window!=11) continue;
    engine.PointerMove({grip.x+20,grip.y+10},1001);
    CHECK(FindCard(engine.layout(),1)->bounds.width>740);
    CHECK(FindCard(engine.layout(),2)->bounds.width==740);
    CHECK(!Intersects(FindCard(engine.layout(),1)->bounds,
                       FindCard(engine.layout(),2)->bounds));
  }
}
void NativeRevealPromotesTheExactOwnerAndPreservesItsWorkingPane() {
  const Bounds viewport{0, 0, 1400, 952};
  const Policy policy;
  for (const Mode mode : {Mode::kMap, Mode::kFocus, Mode::kMultitask}) {
    auto initial = Working(viewport, policy);
    initial.mode = mode;
    const Id parent = initial.cards.front().id;
    const Id other = initial.cards.back().id;
    const Id child = 90001;
    initial.cards.front().windows.insert(initial.cards.front().windows.begin(), child);
    initial.active = other;
    CanvasEngine engine(initial, policy, HistoryOwner::kWorkspace);
    engine.SetViewport(viewport, 0);
    const auto cards = engine.layout().cards;
    const auto tree = engine.layout().tree;
    CHECK(engine.RevealWindow(child, 1000));
    CHECK(engine.layout().active == parent);
    CHECK(Top(*FindCard(engine.layout(), parent)) == child);
    CHECK(engine.layout().mode == (mode == Mode::kMap ? Mode::kFocus : mode));
    CHECK(engine.layout().tree == tree);
    CHECK(engine.layout().cards.size() == cards.size());
    for (const auto& card : cards) {
      const auto* next = FindCard(engine.layout(), card.id);
      CHECK(next && next->bounds == card.bounds);
      auto expected = card.windows;
      auto actual = next ? next->windows : std::vector<Id>{};
      std::sort(expected.begin(), expected.end());
      std::sort(actual.begin(), actual.end());
      CHECK(actual == expected);
    }
    if (mode == Mode::kMultitask) {
      const auto target = StaticMotionFrame(engine.layout(), viewport, policy, 2000);
      Cover(target, viewport, MultitaskSpacing(policy));
      const auto source = StaticMotionFrame(initial, viewport, policy, 0);
      CHECK(Pane(target, parent)->bounds == Pane(source, parent)->bounds);
      CHECK(Pane(target, other)->bounds == Pane(source, other)->bounds);
    }
    const auto accepted = engine.layout();
    CHECK(!engine.RevealWindow(99999, 2000));
    CHECK(engine.layout() == accepted);
    CHECK(engine.TakeEffects().empty());
    CanvasEngine standalone(initial, policy, HistoryOwner::kEngine);
    standalone.SetViewport(viewport, 0);
    CHECK(standalone.RevealWindow(child, 1000));
    const auto revealed = standalone.layout();
    standalone.Perform(Action::kUndo, 2000);
    CHECK(standalone.layout() == revealed);
  }
  auto hidden = Working(viewport, policy);
  hidden.tree = Tile{.id = hidden.cards.front().id, .card = hidden.cards.front().id,
                     .children = {}};
  CanvasEngine outside(hidden, policy, HistoryOwner::kWorkspace);
  outside.SetViewport(viewport, 0);
  CHECK(outside.RevealWindow(Top(hidden.cards.back()), 1000));
  CHECK(outside.layout().mode == Mode::kFocus);
  CHECK(outside.layout().active == hidden.cards.back().id);
}
void WholeStackDropsNeverCaptureTheHiddenMember() {
  const Bounds viewport{0, 0, 1608, 943};
  Policy policy;
  policy.wait_for_surfaces = true;
  for (const bool swap : {false, true}) {
    auto initial = Working(viewport, policy);
    const Id source = initial.cards.back().id;
    const Id target = initial.cards.front().id;
    FindCard(initial, source)->windows.insert(
        FindCard(initial, source)->windows.begin(), 7000);
    CanvasEngine engine(initial, policy);
    engine.SetViewport(viewport, 0);
    const auto pending = engine.surface_policy().surfaces();
    for (const auto& [window, surface] : pending)
      if (surface.mode == SurfaceMode::kResumePending)
        CHECK(engine.surface_policy().Ready(window, surface.generation,
                                            surface.document, true));
    const auto hidden = engine.surface_policy().surfaces().at(7000);
    CHECK(hidden.mode == SurfaceMode::kHidden);
    const auto shown = engine.Project(1000);
    const auto from = std::find_if(shown.cards.begin(), shown.cards.end(),
        [&](const auto& card) { return card.card == source; });
    const auto to = std::find_if(shown.cards.begin(), shown.cards.end(),
        [&](const auto& card) { return card.card == target; });
    CHECK(from != shown.cards.end() && to != shown.cards.end());
    if (from == shown.cards.end() || to == shown.cards.end()) continue;
    const Point press{from->hits.title.x + 10, from->hits.title.y + 15};
    const Point release{to->bounds.x + to->bounds.width / 2,
        swap ? to->hits.content.y + to->hits.content.height / 2 : to->bounds.bottom() - 2};
    CHECK(engine.PointerDown(press, 1, 1, 1000));
    engine.PointerMove(release, 1050);
    CHECK(engine.gesture().drop.valid);
    engine.PointerUp(release, 1, 1100);
    CHECK(engine.motion_plan().reason ==
          (swap ? MotionReason::kSwap : MotionReason::kSplit));
    CHECK(engine.surface_policy().surfaces().at(7000) == hidden);
    CHECK(std::find(engine.motion_plan().required_surfaces.begin(),
                    engine.motion_plan().required_surfaces.end(), 7000) ==
          engine.motion_plan().required_surfaces.end());
    CHECK(std::none_of(engine.motion_plan().tracks.begin(),
                       engine.motion_plan().tracks.end(),
        [](const auto& track) { return track.from.window == 7000; }));
    const auto retained = engine.surface_policy().surfaces();
    for (const auto& [window, surface] : retained)
      if (surface.mode == SurfaceMode::kRetainPending ||
          surface.mode == SurfaceMode::kResumePending) {
        CHECK(window != 7000);
        if (window != 7000)
          CHECK(engine.surface_policy().Ready(window, surface.generation,
                                              surface.document, true));
      }
    engine.Tick(1110);
    CHECK(!engine.Present(1110).waiting);
    engine.Tick(1110 + policy.motion_ms + 1);
    CHECK(!engine.Present(1110 + policy.motion_ms + 1).animating);
  }
}
void UnaffectedPanesStayLiveDuringStackChanges() {
  const Bounds viewport{0, 0, 1400, 952};
  const Policy policy;
  auto source = Working(viewport, policy);
  const auto parent = source.cards.front().id;
  const auto peer = source.cards.back().id;
  source.cards.front().windows.insert(source.cards.front().windows.begin(), 7000);
  auto target = source;
  CHECK(DetachStackWindow(target, parent, 7000,
                         {peer, DropZone::kRight, {}, true}, viewport, policy));
  const auto child = WindowCard(target, 7000)->id;
  const auto plan = BuildMotionPlan(source, StaticMotionFrame(source, viewport, policy, 0),
                                   target, viewport, policy, MotionReason::kSplit, 1, 1000);
  for (double elapsed : {0.0, 55.0, 110.0, 219.0}) {
    const auto frame = SampleMotionPlan(plan, 1000 + elapsed);
    CHECK(frame.animating);
    CHECK(!Pane(frame, parent)->frozen);
    CHECK(Pane(frame, peer)->frozen);
    CHECK(Pane(frame, child)->frozen);
    CHECK(Pane(frame, parent)->bounds == Pane(StaticMotionFrame(source, viewport, policy, 0), parent)->bounds);
    Cover(frame, viewport, MultitaskSpacing(policy));
  }
  for (const auto& pane : SampleMotionPlan(plan, 1220).samples)
    CHECK(!pane.frozen);
}
void RendererGridObservationsPreserveEndpointsAndInterruption() {
  MotionFrame frame;
  MotionSample sample;
  sample.card = 1; sample.window = 1000;
  sample.bounds = {-.25, 3.75, 5.5, 2.5};
  sample.velocity = {1, 2, 3, 4};
  sample.content_extent = {0, 0, 800, 600};
  sample.opacity = .75;
  frame.samples.push_back(sample);
  auto rounded = QuantizeMotionBounds(frame, 1);
  CHECK(rounded && rounded->samples[0].bounds == (Bounds{0, 4, 5, 2}));
  CHECK(frame.samples[0].bounds == sample.bounds);
  CHECK(rounded->samples[0].velocity == sample.velocity);
  CHECK(rounded->samples[0].content_extent == sample.content_extent);
  CHECK(rounded->samples[0].opacity == sample.opacity);
  for (double invalid : {0.0, -1.0, std::numeric_limits<double>::infinity(),
                          std::numeric_limits<double>::quiet_NaN()})
    CHECK(!QuantizeMotionBounds(frame, invalid));
  auto invalid = frame;
  invalid.samples[0].bounds.width = -1;
  CHECK(!QuantizeMotionBounds(invalid, 1));
  invalid = frame; invalid.samples[0].bounds.x = std::numeric_limits<double>::max();
  CHECK(!QuantizeMotionBounds(invalid, 2));

  auto initial = ExampleScene("two-row-desk"); initial.cards.resize(2);
  const auto returning_to_map = [&] {
    CanvasEngine engine(initial);
    engine.SetViewport({0, 0, 1237, 811}, 0);
    engine.Perform(Action::kFocus, 1000);
    const auto focused = engine.Present(2000);
    CHECK(engine.ObservePresentation(focused));
    CHECK(engine.CompleteMotion(focused.generation, 2000));
    engine.Perform(Action::kMap, 2100);
    return engine;
  };
  for (double scale : {.5, 1.0, 1.5, 2.0, 3.0}) {
    auto engine = returning_to_map();
    const auto logical = engine.Present(3000);
    const auto raster = QuantizeMotionBounds(logical, scale);
    CHECK(raster);
    CHECK(!DiffMotionFrames(logical, *raster).empty());
    // A continuous-geometry receipt remains strict. A grid declaration is a
    // renderer execution contract, not a larger endpoint-error tolerance.
    auto strict = engine;
    CHECK(strict.ObservePresentation(*raster));
    CHECK(!strict.CompleteMotion(logical.generation, 3000));
    CHECK(engine.ObservePresentation(logical, scale));
    CHECK(engine.CompleteMotion(logical.generation, 3000));
    CHECK(engine.motion_plan().duration_ms == 0);

    auto interrupted = returning_to_map();
    const auto midway = interrupted.Present(2180);
    const auto shown = QuantizeMotionBounds(midway, scale);
    CHECK(shown && interrupted.ObservePresentation(midway, scale));
    interrupted.Perform(Action::kFocus, 2190);
    const auto restarted = interrupted.Present(2190);
    for (const auto& pose : shown->samples) if (pose.role == MotionRole::kPane) {
      const auto found = std::find_if(restarted.samples.begin(), restarted.samples.end(),
          [&](const auto& value) { return value.card == pose.card && value.window == pose.window; });
      CHECK(found != restarted.samples.end());
      if (found != restarted.samples.end()) {
        CHECK(found->bounds == pose.bounds);
        CHECK(found->velocity == pose.velocity);
      }
    }
  }
  auto wrong = returning_to_map();
  auto endpoint = wrong.Present(3000);
  auto displaced = endpoint; displaced.samples[0].bounds.x += 2;
  CHECK(wrong.ObservePresentation(displaced, 1));
  CHECK(!wrong.CompleteMotion(endpoint.generation, 3000));
  CHECK(wrong.ObservePresentation(endpoint, 1));
  for (double bad_scale : {-1.0, std::numeric_limits<double>::infinity(),
                            std::numeric_limits<double>::quiet_NaN()})
    CHECK(!wrong.ObservePresentation(endpoint, bad_scale));
  CHECK(wrong.CompleteMotion(endpoint.generation, 3000));

  // Quantize shared absolute edges, so neighboring native panes stay flush.
  auto adjacent = frame;
  adjacent.samples[0].bounds = {-.25, 0, 100.5, 80};
  auto right = adjacent.samples[0];
  right.card = 2; right.window = 1001;
  right.bounds.x = adjacent.samples[0].bounds.right();
  adjacent.samples.push_back(right);
  for (double scale : {.5, 1.0, 1.5, 2.0, 3.0}) {
    const auto result = QuantizeMotionBounds(adjacent, scale);
    CHECK(result && Near(result->samples[0].bounds.right(), result->samples[1].bounds.x));
  }
}
void ChromeGeometryPreservesTargetsAcrossMapRowsAndMotion() {
  const Policy policy;
  const auto rectangles = [](const HitRegions& h) {
    return std::vector<Bounds>{h.title, h.content, h.close, h.focus,
                               h.child, h.stack, h.resize};
  };
  for (auto mode : {Mode::kMap, Mode::kFocus, Mode::kMultitask}) {
    auto layout = ExampleScene("parent-with-children");
    layout.mode = mode;
    CanvasEngine engine(layout, policy);
    engine.SetViewport({0, 0, 1400, 952}, 0);
    for (double width : {77.0, 100.0, 133.999, 134.0, 179.999, 180.0, 400.0}) {
      if (mode != Mode::kMap && width < policy.min_width) continue;
      const Bounds pane{-.25, 70.5, width, 129};
      const auto hits = MotionHitRegions(pane, mode, policy);
      CHECK(hits.content.y == hits.title.bottom());
      CHECK(Near(hits.content.bottom(), pane.bottom()));
      CHECK(hits.title.x == pane.x && hits.title.width == pane.width);
      const std::vector<Bounds> controls{hits.close, hits.focus, hits.child, hits.stack};
      for (size_t index = 0; index < controls.size(); ++index) {
        const auto control = controls[index];
        CHECK(control.x >= pane.x && control.right() <= pane.right());
        CHECK(control.y >= hits.title.y && control.bottom() <= hits.title.bottom());
        CHECK(control.height == policy.control_size);
        for (size_t other = 0; other < index; ++other)
          CHECK(!Intersects(control, controls[other]));
      }
      if (mode == Mode::kMap && width < 134) {
        CHECK(hits.focus.y > hits.stack.y);
        CHECK(hits.close.y == hits.focus.y);
      } else {
        CHECK(hits.close.y == hits.stack.y);
        CHECK(hits.stack.right() < hits.child.x);
        CHECK(hits.child.right() < hits.focus.x);
        CHECK(hits.focus.right() < hits.close.x);
      }
      auto moved = pane; moved.x += 123.25; moved.y -= 44.75;
      const auto translated = rectangles(MotionHitRegions(moved, mode, policy));
      const auto original = rectangles(hits);
      for (size_t index = 0; index < original.size(); ++index) {
        CHECK(Near(translated[index].x - original[index].x, 123.25));
        CHECK(Near(translated[index].y - original[index].y, -44.75));
        CHECK(translated[index].width == original[index].width);
        CHECK(translated[index].height == original[index].height);
      }
      MotionFrame frame;
      MotionSample sample;
      sample.card = layout.cards.front().id;
      sample.window = layout.cards.front().windows.back();
      sample.bounds = pane;
      frame.samples.push_back(sample);
      const auto projected = engine.ProjectFrame(frame);
      CHECK(projected.cards.size() == 1);
      if (!projected.cards.empty())
        CHECK(rectangles(projected.cards.front().hits) == original);
    }
  }
  // Native curves can independently sample the same row transitions as input,
  // including inherited velocity and an overshooting spring resize.
  IndependentMotionTrack track;
  track.duration_ms = 220;
  track.curve = MotionCurve::kSpring;
  track.track.from.bounds = {0, 0, 400, 300};
  track.track.from.velocity.width = -100;
  track.track.to.bounds = {10, 10, 77, 129};
  for (double elapsed = 0; elapsed <= 220; elapsed += 2.5) {
    const auto pane = SampleIndependentMotion(track, elapsed).bounds;
    const auto h = MotionHitRegions(pane, Mode::kMap, policy);
    CHECK(h.content == MotionContentBounds(pane, Mode::kMap, policy));
    CHECK(h.title.height == MotionTitleHeight(pane, Mode::kMap, policy));
    CHECK(h.close.height == policy.control_size);
    CHECK(Near(h.resize.right(), pane.right()));
    CHECK(Near(h.resize.bottom(), pane.bottom()));
  }
}
void NativeSceneReceiptsValidateTheActualRendererGrid() {
  auto initial = ExampleScene("two-row-desk");
  initial.cards.resize(1);
  initial.cards.front().bounds = {0, 0, 1000, kBandHeight};
  initial.camera_y = 1.5;
  CanvasEngine engine(initial);
  engine.SetViewport({0, 0, 1237, 811}, 0);
  engine.Perform(Action::kFocus, 1000);
  const auto focused = engine.Present(2000);
  CHECK(engine.ObservePresentation(focused));
  CHECK(engine.CompleteMotion(focused.generation, 2000));
  engine.Perform(Action::kMap, 2100);
  auto logical = engine.Present(3000);
  CHECK(engine.ObservePresentationReceipt(*QuantizeMotionBounds(logical, 1), 1, 1));
  CHECK(engine.CompleteMotion(logical.generation, 3000));
  // A map-constrained, editable pose reaches both edges of a fractional band.
  // Focus/Map transitions themselves can use a crossfade constraint instead.
  auto plan = engine.motion_plan();
  plan.constraint = MotionConstraint::kMap;
  plan.target.camera_y = 1.5;
  logical.camera->position.y = plan.target.camera_y;
  logical.edit_ready = true;
  logical.samples.front().bounds = ProjectMap({0, 0, 1000, kBandHeight},
      plan.viewport, plan.target.camera_x, plan.target.camera_y);
  const auto raster = QuantizeMotionBounds(logical, 1);
  CHECK(raster && !DiffMotionFrames(logical, *raster).empty());
  CHECK(!ValidatePresentedFrame(plan, *raster));
  CHECK(ValidatePresentedFrame(plan, *raster, 1));
  CHECK(!ValidatePresentedFrame(plan, logical, 1));
  auto outside = *raster;
  outside.samples.front().bounds.y -= 1;
  CHECK(!ValidatePresentedFrame(plan, outside, 1));
  outside = *raster;
  outside.samples.front().bounds.height += 1;
  CHECK(!ValidatePresentedFrame(plan, outside, 1));
  for (double grid : {-1., std::numeric_limits<double>::infinity(),
                       std::numeric_limits<double>::quiet_NaN()})
    CHECK(!ValidatePresentedFrame(plan, *raster, grid));
  const Bounds fractional{.25, .25, 1237.2, 811.6};
  Policy policy;
  const auto source = Working(fractional, policy);
  auto target = source;
  target.tree->ratio = .65;
  const auto tiled = BuildMotionPlan(source,
      StaticMotionFrame(source, fractional, policy, 1000), target, fractional,
      policy, MotionReason::kSplit, 94, 1000);
  CHECK(tiled.partition);
  for (double time : {1000., 1053., 1199., 2000.}) {
    const auto frame = QuantizeMotionBounds(SampleMotionPlan(tiled, time), 1);
    CHECK(frame && ValidatePresentedFrame(tiled, *frame, 1));
    auto gap = *frame;
    gap.samples.front().bounds.width -= 1;
    CHECK(!ValidatePresentedFrame(tiled, gap, 1));
    auto overlap = *frame;
    overlap.samples.front().bounds.width += 1;
    CHECK(!ValidatePresentedFrame(tiled, overlap, 1));
  }
}
void NativeWindowGeometryKeepsComponentsAndInputInTheirBands() {
  Policy policy;
  policy.reduced_motion = true;
  // The reference PageWindow metrics are adapter inputs, not core constants.
  policy.window_chrome = WindowChromeMetrics{40, 12, 8, 12, -4, 20, 24, 2, 6, 18, 92};
  policy.resize_target = 56;
  policy.resize_outset = 14;
  policy.resize_inside = 10;
  for (double width : {77.0, 100.0, 121.999, 122.0, 179.999, 180.0,
                       293.999, 294.0, 400.0, 1200.0}) {
    const auto layout = LayoutWindowChrome(width, *policy.window_chrome);
    CHECK(layout.title.width == width);
    CHECK(layout.title.height == (width >= 294 ? 40 : width >= 180 ? 76 : 106));
    std::vector<Bounds> controls{layout.lights, layout.identity};
    for (const auto button : layout.actions) {
      if (button.width == 0) continue;
      CHECK(button.width == 24 && button.height == 24);
      controls.push_back(button);
    }
    CHECK((layout.actions[0].width > 0) == (width >= 122));
    CHECK(layout.lights.width == 60 && layout.lights.height == 20);
    for (size_t index = 0; index < controls.size(); ++index) {
      const auto r = controls[index];
      CHECK(r.x >= 0 && r.right() <= width && r.y >= 0 && r.bottom() <= layout.title.height);
      for (size_t other = 0; other < index; ++other) CHECK(!Intersects(r, controls[other]));
    }
    for (auto mode : {Mode::kMap, Mode::kFocus, Mode::kMultitask}) {
      const Bounds pane{-.25, 70.5, width, 129};
      const auto hits = MotionHitRegions(pane, mode, policy);
      CHECK(MotionTitleHeight(pane, mode, policy) == layout.title.height);
      CHECK(hits.content.y == hits.title.bottom());
      CHECK(Near(hits.content.bottom(), pane.bottom()));
      CHECK(hits.close.x == pane.x + layout.lights.x);
      CHECK(hits.focus.x == hits.close.x + 40);
      CHECK(hits.close.width == 20 && hits.focus.width == 20);
      CHECK(hits.child.width == 0 && hits.child.height == 0);
      for (const auto action : {hits.close, hits.focus, hits.stack, hits.menu,
                                 hits.back, hits.forward}) {
        if (action.width == 0) continue;
        CHECK(action.y >= pane.y && action.bottom() <= hits.title.bottom());
        CHECK(!Intersects(action, hits.resize));
        CHECK(!Intersects(action, hits.resize_left));
      }
    }
  }
  auto scene = ExampleScene("two-row-desk");
  scene.cards.resize(1);
  CanvasEngine engine(scene, policy);
  engine.SetViewport({0, 0, 1400, 952}, 0);
  const auto pane = engine.Project(1000).cards.front();
  // Native commands must never turn into a title drag through the core.
  for (const auto action : {pane.hits.back, pane.hits.forward, pane.hits.menu}) {
    if (action.width == 0) continue;
    const Point point{action.x + action.width / 2, action.y + action.height / 2};
    engine.PointerDown(point, 1, 1, 1000);
    CHECK(engine.gesture().kind == GestureKind::kIdle);
    CHECK(engine.layout().mode == Mode::kMap);
  }

  auto& metrics = *policy.window_chrome;
  metrics.stack_count_fixed_width = 30;
  metrics.stack_count_digit_width = 7;
  metrics.stack_count_height = 24;
  for (double width : {77., 130., 294., 400.}) {
    const Bounds bounds{10, 20, width, 200};
    const auto empty = MotionHitRegions(bounds, Mode::kMap, policy, {}, 1);
    const auto single_digit = MotionHitRegions(bounds, Mode::kMap, policy, {}, 9);
    const auto two_digits = MotionHitRegions(bounds, Mode::kMap, policy, {}, 10);
    CHECK(empty.stack == Bounds{});
    CHECK(empty.title == two_digits.title && empty.content == two_digits.content);
    CHECK(empty.menu == two_digits.menu);
    CHECK(single_digit.stack.width == 37);
    CHECK(two_digits.stack.width == (width == 77 ? 43 : 44));
    CHECK(two_digits.stack.x >= bounds.x && two_digits.stack.right() < empty.menu.x);
    CHECK(!Intersects(two_digits.stack, two_digits.identity));
    for (const auto navigation : {two_digits.back, two_digits.forward})
      CHECK(navigation.width == 0 || two_digits.stack.right() < navigation.x);
  }
}
void IndependentExportsMatchTheReferenceSampler() {
  const Bounds viewport{18, 42, 1400, 952};
  const Policy policy;
  auto source = Working(viewport, policy);
  source.mode = Mode::kMap;
  auto target = source;
  target.mode = Mode::kFocus;
  target.active = source.cards.front().id;
  auto plan = BuildMotionPlan(source, StaticMotionFrame(source, viewport, policy, 1000),
      target, viewport, policy, MotionReason::kMode, 77, 1000);
  CHECK(plan.constraint == MotionConstraint::kIndependent);
  // Exercise inherited, independent axis/opacity velocities, retiring roles,
  // spring curves and the fixed-geometry crossfade path. Exact equality is
  // intentional: both execution paths must call the same trajectory function.
  for (auto curve : {MotionCurve::kHermite, MotionCurve::kSpring,
                     MotionCurve::kSettlingSpring, MotionCurve::kEase})
    for (auto constraint : {MotionConstraint::kIndependent, MotionConstraint::kCrossfade}) {
      plan.curve = curve;
      plan.constraint = constraint;
      for (auto& track : plan.tracks) {
        track.from.velocity = {320, -140, 70, -50};
        track.from.opacity_velocity = .8;
      }
      const auto exported = ExportIndependentMotion(plan);
      CHECK(exported && exported->size() == plan.tracks.size());
      if (!exported) continue;
      for (double elapsed : {-30.0, 0.0, .125, 10.5, 66.6, 110.0, 219.99, 220.0, 310.0}) {
        const auto expected = SampleMotionPlan(plan, plan.start_ms + elapsed);
        for (const auto& sample : expected.samples) {
          const auto track = std::find_if(exported->begin(), exported->end(), [&](const auto& t) {
            return t.track.to.card == sample.card && t.track.to.window == sample.window &&
                   t.track.to.role == sample.role;
          });
          CHECK(track != exported->end());
          if (track == exported->end()) continue;
          // Match the timestamp subtraction that a native curve receives.
          const auto actual = SampleIndependentMotion(*track, expected.time_ms - plan.start_ms);
          CHECK(actual.bounds == sample.bounds);
          CHECK(actual.velocity == sample.velocity);
          CHECK(actual.opacity == sample.opacity);
          CHECK(actual.opacity_velocity == sample.opacity_velocity);
          CHECK(actual.content_extent == sample.content_extent);
          CHECK(actual.frozen == sample.frozen && actual.interactive == sample.interactive);
          CHECK(actual.content_policy == sample.content_policy);
        }
      }
      // The exported value remains usable without its original scene/plan.
      auto copy = *exported;
      const auto before = SampleIndependentMotion(copy.front(), 55);
      copy.front().track.to.bounds.x += 7;
      CHECK(SampleIndependentMotion(exported->front(), 55).bounds == before.bounds);
    }
  auto bad = plan;
  bad.waiting = true; CHECK(!ExportIndependentMotion(bad));
  bad = plan; bad.native_independent = false; CHECK(!ExportIndependentMotion(bad));
  bad = plan; bad.constraint = MotionConstraint::kMap; CHECK(!ExportIndependentMotion(bad));
  bad = plan; bad.constraint = MotionConstraint::kPartition; CHECK(!ExportIndependentMotion(bad));
  bad = plan; bad.duration_ms = 0; CHECK(!ExportIndependentMotion(bad));
  bad = plan; bad.start_ms = std::numeric_limits<double>::infinity();
  CHECK(!ExportIndependentMotion(bad));
  bad = plan; bad.tracks.front().from.velocity.x = std::numeric_limits<double>::quiet_NaN();
  CHECK(!ExportIndependentMotion(bad));
  bad = plan; bad.tracks.push_back(bad.tracks.front()); CHECK(!ExportIndependentMotion(bad));
  for (auto mode : {Mode::kMap, Mode::kFocus, Mode::kMultitask}) {
    auto layout = source; layout.mode = mode;
    CanvasEngine engine(layout, policy); engine.SetViewport(viewport, 0);
    const auto frame = StaticMotionFrame(layout, viewport, policy, 0);
    const auto projected = engine.ProjectFrame(frame);
    for (const auto& pane : projected.cards) {
      const auto* sample = Pane(frame, pane.card);
      CHECK(sample);
      if (sample)
        CHECK(MotionSampleContentBounds(*sample, mode, policy) == pane.hits.content);
    }
  }
}
void StationaryStackPartitionsExportWithoutDecouplingMovingEdges() {
  const Bounds viewport{18,42,1400,952};const Policy policy;
  const auto source=Working(viewport,policy);
  auto target=source;target.cards.front().windows.push_back(99999);
  const auto plan=BuildMotionPlan(source,StaticMotionFrame(source,viewport,policy,1000),
      target,viewport,policy,MotionReason::kStack,81,1000);
  CHECK(plan.constraint==MotionConstraint::kPartition && plan.native_independent);
  const auto tracks=ExportIndependentMotion(plan);CHECK(tracks);
  if (tracks) for (double elapsed:{0.0,.125,17.0,63.5,110.0,219.99,220.0,310.0}) {
    const auto expected=SampleMotionPlan(plan,plan.start_ms+elapsed);
    for (const auto& sample:expected.samples) {
      const auto found=std::find_if(tracks->begin(),tracks->end(),[&](const auto& t){
        return t.track.to.card==sample.card && t.track.to.window==sample.window &&
               t.track.to.role==sample.role;
      });
      CHECK(found!=tracks->end());if (found==tracks->end()) continue;
      CHECK(found->fixed_bounds);
      const auto actual=SampleIndependentMotion(*found,expected.time_ms-plan.start_ms);
      CHECK(actual.bounds==sample.bounds && actual.velocity==sample.velocity);
      CHECK(actual.opacity==sample.opacity && actual.opacity_velocity==sample.opacity_velocity);
      CHECK(actual.frozen==sample.frozen && actual.interactive==sample.interactive);
    }
  }
  auto bad=plan;bad.splits.front().ratio.to+=.01;CHECK(!ExportIndependentMotion(bad));
  bad=plan;bad.splits.front().ratio.velocity=.01;CHECK(!ExportIndependentMotion(bad));
  bad=plan;bad.tracks.front().from.velocity.x=1;CHECK(!ExportIndependentMotion(bad));
  bad=plan;bad.tracks.front().from.bounds.x+=.01;CHECK(!ExportIndependentMotion(bad));
  bad=plan;bad.partition->children.pop_back();CHECK(!ExportIndependentMotion(bad));
  bad=plan;bad.partition->children[1].id=bad.partition->children[0].id;
  CHECK(!ExportIndependentMotion(bad));
}
void FittingAFocusPageAccountsForWrappedMapTitleRows() {
  Layout layout;
  layout.cards = {{1, {0, 0, 640, 830}, {1000}}};
  layout.mode = Mode::kFocus;
  layout.active = 1;
  Policy policy;
  policy.reduced_motion = true;
  CanvasEngine engine(layout, policy);
  engine.SetViewport({0, 0, 180, 200}, 0);
  const auto shown = engine.Present(1000);
  const auto* pane = Pane(shown, 1);
  CHECK(pane);
  if (!pane) return;
  engine.Perform(Action::kMap, 1000);
  const auto& bounds = engine.layout().cards.front().bounds;
  const double scale = MapScale(engine.viewport());
  const double title_height = MapTitleHeight(bounds.width * scale, policy);
  CHECK(engine.layout().mode == Mode::kMap);
  CHECK(title_height == 104);
  CHECK(bounds == layout.cards.front().bounds);
  const auto map = engine.DestinationFrame(1000);
  const auto* returned = Pane(map, 1);
  CHECK(returned);
  if (!returned) return;
  CHECK(returned->fit_content);
  CHECK(returned->content_extent == pane->content_extent);
  CHECK(ValidateLayout(engine.layout(), policy).empty());
}

void FramingKeepsMapAndUsesTheNotificationEase() {
  const Bounds host{40, 20, 1000, 700};
  Layout layout;
  layout.cards = {{1, {0, 60, 640, 830}, {1000}},
                  {2, {710, 60, 640, 830}, {1001, 2001}},
                  {3, {6000, 60, 640, 830}, {1002}}};
  layout.active = 1;
  CanvasEngine engine(layout, Policy{});
  engine.SetViewport(host, 0);
  const double center = engine.viewport().x + engine.viewport().width / 2;
  auto pane_center = [&](Id card, double now) {
    const auto frame = engine.Present(now);
    const auto* pane = Pane(frame, card);
    CHECK(pane);
    return pane ? pane->bounds.x + pane->bounds.width / 2 : -1.0;
  };
  const double initial = pane_center(3, 1000);
  CHECK(initial > engine.viewport().right());
  CHECK(engine.FrameWindow(1002, 1000));
  CHECK(engine.layout().mode == Mode::kMap && engine.active_window() == 1002);
  CHECK(Near(pane_center(3, 1000), initial));
  // For cubic-bezier(.2, 0, 0, 1), 20% of the time is 50% of the travel.
  CHECK(Near(pane_center(3, 1072), (initial + center) / 2));
  CHECK(engine.animating(1359) && pane_center(3, 1359) > center);
  engine.Tick(1360);
  CHECK(!engine.animating(1360) && Near(pane_center(3, 1360), center));

  CHECK(engine.FrameWindow(1001, 2000));
  CHECK(engine.active_window() == 1001 && engine.layout().mode == Mode::kMap);
  CHECK(engine.motion_plan().reason == MotionReason::kStack);
  const auto shown = engine.Present(2080);
  CHECK(shown.camera && shown.camera->velocity.x != 0);
  CHECK(engine.ObservePresentation(shown));
  CHECK(engine.FrameWindow(1000, 2140));
  const auto redirected = engine.Present(2140);
  CHECK(shown.camera && redirected.camera &&
        redirected.camera->position.x == shown.camera->position.x &&
        redirected.camera->velocity.x == shown.camera->velocity.x);
  engine.Tick(2500);
  CHECK(Near(pane_center(1, 2500), center));

  CHECK(engine.FrameWindow(1002, 3000));
  const auto before_wheel = engine.Present(3050);
  CHECK(engine.ObservePresentation(before_wheel));
  engine.Wheel(1, 0, 3100);
  CHECK(Near(engine.layout().camera_x,
             before_wheel.camera->position.x - 60 / MapScale(engine.viewport())));
  CHECK(!engine.Present(3100).camera->active);

  CHECK(engine.FrameWindow(1002, 3300));
  const auto before_press = engine.Present(3360);
  CHECK(engine.ObservePresentation(before_press));
  const Point background{engine.viewport().x + 1, engine.viewport().y + 1};
  CHECK(engine.PointerDown(background, 1, 1, 3400));
  CHECK(Near(engine.layout().camera_x, before_press.camera->position.x));
  CHECK(!engine.Present(3400).camera->active);
  engine.PointerUp(background, 1, 3400);

  CHECK(engine.FrameWindow(1002, 4000));
  const auto lagging = engine.Present(4080);
  CHECK(engine.ObservePresentation(lagging));
  engine.Tick(4360);
  CHECK(!engine.animating(4360) && !engine.Present(4360).camera->active);
  CHECK(engine.layout().camera_x != lagging.camera->position.x);
  const double step = 60 / MapScale(engine.viewport());
  engine.Wheel(1, 0, 4361);
  CHECK(Near(engine.layout().camera_x, lagging.camera->position.x - step));
  engine.Wheel(1, 0, 4362);
  CHECK(Near(engine.layout().camera_x, lagging.camera->position.x - 2 * step));

  CHECK(engine.FrameWindow(1002, 4500));
  CHECK(engine.ObservePresentation(engine.Present(4580)));
  engine.Tick(4860);
  const auto endpoint = engine.Present(4860);
  CHECK(engine.ObservePresentation(endpoint));
  CHECK(engine.CompleteMotion(endpoint.generation, 4860));

  engine.Perform(Action::kToggleMotion, 5000);
  CHECK(engine.FrameWindow(1002, 5100));
  CHECK(Near(pane_center(3, 5100), center) && !engine.animating(5100));
  const auto unchanged = engine.layout();
  CHECK(!engine.FrameWindow(9999, 5200));
  CHECK(!engine.FrameWindow(1002, std::numeric_limits<double>::quiet_NaN()));
  CHECK(engine.layout() == unchanged);
  engine.Perform(Action::kUndo, 5300);
  CHECK(engine.layout() == unchanged);

  engine.Perform(Action::kFocus, 5400);
  CHECK(engine.FrameWindow(2001, 5500));
  CHECK(engine.layout().mode == Mode::kFocus && engine.active_window() == 2001);

  // When a retarget has no compositor receipt of its own, the previous
  // applied pose survives even if the clock reached the new endpoint.
  for (bool moving : {false, true}) {
    CanvasEngine interrupted(layout, Policy{});
    interrupted.SetViewport(host, 0);
    CHECK(interrupted.FrameWindow(1002, 1000));
    const double shown_at = moving ? 1080 : 1360;
    interrupted.Tick(shown_at);
    const auto applied = interrupted.Present(shown_at);
    CHECK(interrupted.ObservePresentation(applied));
    const double retarget_at = shown_at + 40;
    CHECK(interrupted.FrameWindow(1000, retarget_at));
    const double deadline = retarget_at + 360;
    interrupted.Tick(deadline);
    CHECK(!interrupted.animating(deadline));
    CHECK(interrupted.layout().camera_x != applied.camera->position.x);
    interrupted.Wheel(1, 0, deadline + 1);
    CHECK(Near(interrupted.layout().camera_x,
               applied.camera->position.x - 60 / MapScale(interrupted.viewport())));
  }
}
}  // namespace
// Design adoption motion (approved November 3, 2026). The design system's
// bundle.css is the authority for stack, marquee and mode motion: the spring
// is cubic-bezier(0.34, 1.4, 0.64, 1) over --hd-base (220 ms) and the ease is
// cubic-bezier(0.2, 0, 0, 1) over --hd-fast (120 ms). These are the curves of
// the drop target, the ghost and the notifications, so the core samples them
// exactly, not an approximation of their shape.
namespace {
struct CurvePoint { double ms, progress; };
// Eased progress at each time, from an exact solver (bisection in rational
// arithmetic to 120 bits). Chromium 152's own Web Animations evaluation
// (getComputedTiming().progress) agrees with each to within 3e-8, its solver's
// tolerance.
constexpr CurvePoint kSpringAt220[] = {
    {11, 0.19417587686728524}, {22, 0.36532611480900529}, {44, 0.64159999999999995},
    {66, 0.83673145151358141}, {88, 0.96135516908839724}, {110, 1.0283374991421514},
    {132, 1.0520011632539956}, {154, 1.0471934864289687}, {176, 1.0283605443520494},
    {198, 1.008773909067102}, {209, 1.0023880816513309}};
constexpr CurvePoint kEaseAt220[] = {
    {11, 0.028532641782015672}, {22, 0.15625}, {44, 0.5},
    {66, 0.68806684965739762}, {88, 0.80228358146943379}, {110, 0.87783360480976091},
    {132, 0.92907206509581852}, {154, 0.96331848983229185}, {176, 0.98486207994162112},
    {198, 0.99645904051167133}, {209, 0.99914169237693096}};
constexpr CurvePoint kEaseAt120[] = {
    {6, 0.028532641782015672}, {12, 0.15625}, {24, 0.5}, {36, 0.68806684965739762},
    {60, 0.87783360480976091}, {84, 0.96331848983229185}, {108, 0.99645904051167133},
    {114, 0.99914169237693096}};
// CSS's definition, written in its Bernstein form and solved by plain
// bisection: independent of the core's polynomial form and solver.
double ReferenceProgress(double x1,double y1,double x2,double y2,double u) {
  const auto axis=[](double p1,double p2,double s) {
    const double r=1-s;return 3*r*r*s*p1+3*r*s*s*p2+s*s*s;
  };
  double lo=0,hi=1;
  for (int i=0;i<100;++i) {
    const double mid=(lo+hi)/2;
    (axis(x1,x2,mid)<u ? lo : hi)=mid;
  }
  return axis(y1,y2,(lo+hi)/2);
}
double ReferenceSpring(double u) {return ReferenceProgress(.34,1.4,.64,1,u);}
double ReferenceEase(double u) {return ReferenceProgress(.2,0,0,1,u);}
void MotionCurvesMatchTheDesignSystem() {
  // From rest, a move is the design system's progress curve scaled to its
  // distance, at every time and for every duration.
  const auto against=[](MotionCurve curve,double duration,const CurvePoint* points,
                        std::size_t count,double from,double to) {
    for (std::size_t i=0;i<count;++i) {
      const auto sample=SampleScalar({from,to,0},points[i].ms,duration,curve);
      CHECK(std::abs(sample.value-(from+(to-from)*points[i].progress))<1e-9*(1+std::abs(to-from)));
    }
  };
  against(MotionCurve::kSettlingSpring,220,kSpringAt220,std::size(kSpringAt220),0,1);
  against(MotionCurve::kSettlingSpring,220,kSpringAt220,std::size(kSpringAt220),10,110);
  against(MotionCurve::kSettlingSpring,220,kSpringAt220,std::size(kSpringAt220),90,-30);
  against(MotionCurve::kEase,220,kEaseAt220,std::size(kEaseAt220),0,1);
  against(MotionCurve::kEase,120,kEaseAt120,std::size(kEaseAt120),0,1);
  against(MotionCurve::kEase,120,kEaseAt120,std::size(kEaseAt120),1,0);
  // The same curve at a quarter of the time: progress depends on the share of
  // the duration only.
  for (const auto& point:kSpringAt220)
    CHECK(std::abs(SampleScalar({0,1,0},point.ms*120/220,120,MotionCurve::kSettlingSpring).value-
                   point.progress)<1e-9);
  // Every millisecond of both curves against the independent solver.
  double peak=0;
  for (double ms=0;ms<=220;ms+=1) {
    const auto spring=SampleScalar({0,1,0},ms,220,MotionCurve::kSettlingSpring);
    const auto ease=SampleScalar({0,1,0},ms,220,MotionCurve::kEase);
    const double u=ms/220;
    if (ms<220) {
      CHECK(std::abs(spring.value-ReferenceSpring(u))<1e-12);
      CHECK(std::abs(ease.value-ReferenceEase(u))<1e-12);
    }
    peak=std::max(peak,spring.value);
  }
  // The spring overshoots its target by about 5.3% before it settles, which
  // is the "springy" look the design system asks for; the ease never does.
  CHECK(peak>1.052 && peak<1.0529);
  for (double ms=0;ms<=220;ms+=.5) CHECK(SampleScalar({0,1,0},ms,220,MotionCurve::kEase).value<=1);
  // The endpoint is exact, at rest, and a settled curve is within 0.1% of it
  // before the endpoint is installed.
  for (auto curve:{MotionCurve::kSettlingSpring,MotionCurve::kEase}) {
    CHECK(SampleScalar({3,9,0},220,220,curve).value==9);
    CHECK(SampleScalar({3,9,0},220,220,curve).velocity==0);
    CHECK(SampleScalar({3,9,0},1000,220,curve).value==9);
    CHECK(SampleScalar({3,9,0},0,220,curve).value==3);
    CHECK(std::abs(SampleScalar({0,100,0},219.5,220,curve).value-100)<.1);
  }
  // Rest means zero velocity; the first frames then run at the curve's own
  // initial speed (control point y1/x1 times distance per second): the spring
  // leaves at about 4.1x the average, the ease starts from nothing.
  const double spring_start=100*1.4/.34/.22;
  CHECK(Near(SampleScalar({0,100,0},1e-6,220,MotionCurve::kSettlingSpring).velocity,spring_start,.05));
  CHECK(Near(SampleScalar({0,100,0},1e-6,220,MotionCurve::kEase).velocity,0,.01));
  // The reported velocity is the slope of the reported value, rest or not.
  for (auto curve:{MotionCurve::kSettlingSpring,MotionCurve::kEase})
    for (const auto& start:{ScalarMotion{0,0,0,false},ScalarMotion{0,0,0,true},
                            ScalarMotion{0,0,-800,true},ScalarMotion{0,0,300,true},
                            ScalarMotion{0,0,2500,true}})
      for (double ms=2;ms<218;ms+=7.5) {
        const ScalarMotion move{12,-47,start.velocity,start.moving};
        const double h=.0005;
        const auto sample=SampleScalar(move,ms,220,curve);
        const auto a=SampleScalar(move,ms-h,220,curve),b=SampleScalar(move,ms+h,220,curve);
        CHECK(Near((b.value-a.value)/(2*h)*1000,sample.velocity,1e-3*(1+std::abs(sample.velocity))));
      }
  // Interrupted, a move continues from the value and velocity it showed, then
  // still lands exactly on its new target with nothing left.
  for (auto curve:{MotionCurve::kSettlingSpring,MotionCurve::kEase})
    for (double ms:{15.0,60.0,110.0,160.0,205.0}) {
      const auto shown=SampleScalar({0,100,0},ms,220,curve);
      const ScalarMotion turned{shown.value,-40,shown.velocity,true};
      const auto first=SampleScalar(turned,1e-6,220,curve);
      CHECK(Near(first.value,shown.value,1e-3));
      CHECK(Near(first.velocity,shown.velocity,1e-4*(1+std::abs(shown.velocity))));
      CHECK(SampleScalar(turned,220,220,curve).value==-40);
      CHECK(std::abs(SampleScalar(turned,219.9,220,curve).value+40)<.2);
    }
  // The range bounds every point, and from rest it is the curve's own peak.
  const auto rest=ScalarMotionRange({0,100,0},220,MotionCurve::kSettlingSpring);
  CHECK(rest && rest->minimum==0 && Near(rest->maximum,100*1401.4/1331,1e-9));
  const auto eased=ScalarMotionRange({0,100,0},120,MotionCurve::kEase);
  CHECK(eased && eased->minimum==0 && eased->maximum==100);
  for (auto curve:{MotionCurve::kSettlingSpring,MotionCurve::kEase})
    for (const auto& start:{ScalarMotion{0,0,-3000,true},ScalarMotion{0,0,0,false},
                            ScalarMotion{0,0,0,true},ScalarMotion{0,0,900,true},
                            ScalarMotion{0,0,4700,true}}) {
      const ScalarMotion move{20,-60,start.velocity,start.moving};
      const auto range=ScalarMotionRange(move,220,curve);
      CHECK(range);
      if (!range) continue;
      for (double ms=0;ms<=220;ms+=.25) {
        const double value=SampleScalar(move,ms,220,curve).value;
        CHECK(value>=range->minimum-1e-9 && value<=range->maximum+1e-9);
      }
    }
}
// Clang and GCC must sample the same bits: the curves use only correctly
// rounded arithmetic (no libm), and the layout library disables FMA fusion.
void MotionSamplesAreBitIdenticalAcrossCompilers() {
  const auto bits=[](double value) {return std::bit_cast<std::uint64_t>(value);};
  struct Expected {MotionCurve curve;double carried;bool moving;double ms;
                   std::uint64_t value,velocity;};
  const Expected expected[]={
    {MotionCurve::kSettlingSpring,0,false,11,0xc0093e3b73128cc8,0xc085c8570958c4ab},
    {MotionCurve::kSettlingSpring,0,false,66,0xc03e24895c6efd12,0xc072d70be651a2e5},
    {MotionCurve::kSettlingSpring,0,false,132,0xc043978ee9b62090,0xc02a90cde1bdd911},
    {MotionCurve::kSettlingSpring,0,false,198,0xc042af2b251e86e3,0x403e72638e1782c7},
    {MotionCurve::kSettlingSpring,-800,true,66,0xc03e32143fffa304,0xc072b7e6ce395720},
    {MotionCurve::kSettlingSpring,2500,true,154,0xc043797656b53864,0x4037357e3f6be695},
    {MotionCurve::kSettlingSpring,0,true,66,0xc03b26dccb7cccda,0xc079b7ee5ffe1020},
    {MotionCurve::kEase,0,false,22,0xbff9000000000000,0xc0865f45d1745d17},
    {MotionCurve::kEase,300,true,110,0xc03fbd7787ff7be0,0xc05f8b22bb51806b},
    {MotionCurve::kEase,-3000,true,198,0xc0426cf6ed8ae09d,0xc02be417b7e864c3},
  };
  for (const auto& e:expected) {
    const auto sample=SampleScalar({5,-37,e.carried,e.moving},e.ms,220,e.curve);
    CHECK(bits(sample.value)==e.value && bits(sample.velocity)==e.velocity);
    if (bits(sample.value)!=e.value || bits(sample.velocity)!=e.velocity)
      std::cerr<<std::hex<<"  {"<<static_cast<int>(e.curve)<<","<<e.carried<<","<<e.moving<<","<<e.ms<<",0x"
               <<bits(sample.value)<<",0x"<<bits(sample.velocity)<<"}\n"<<std::dec;
  }
}
// An interrupted move continues at the velocity it showed and still settles on
// its new target. The velocity's excursion beyond the curve is bounded: the
// carried term u(1-u)^8 (like a critically damped spring of omega 9.23 /
// duration) peaks at 8^8/9^9 of the carried velocity times duration and is down
// to 30% of that a third of the way in and 5% by mid-move, so the design
// system's curves keep their look when input redirects them.
void InterruptedMotionKeepsItsVelocityAndItsBound() {
  const auto spring=MotionCurve::kSettlingSpring;
  // A nonzero velocity always means moving, so a motion written without the
  // flag cannot silently drop it; the flag adds a still but moving value (a
  // standstill reached mid-move), which starts without the bezier's own
  // initial speed.
  for (auto curve:{MotionCurve::kSettlingSpring,MotionCurve::kEase})
    for (double ms:{1.0,22.0,44.0,110.0,219.0}) {
      const auto bare=SampleScalar({0,8,300},ms,220,curve);
      const auto flagged=SampleScalar({0,8,300,true},ms,220,curve);
      const auto rest=SampleScalar({0,8,0},ms,220,curve);
      CHECK(bare.value==flagged.value && bare.velocity==flagged.velocity);
      if (ms<200) CHECK(bare.value!=rest.value);  // by the end the carried term is gone
    }
  CHECK(Near(SampleScalar({0,8,0,true},1e-6,220,spring).velocity,0,.01));
  CHECK(SampleScalar({0,8,0,true},22,220,spring).value <
        SampleScalar({0,8,0,false},22,220,spring).value);
  // Channels decide it from whether they are moving when retargeted.
  MotionChannel channel;
  RetargetChannel(channel,8,0,220,spring);
  CHECK(!channel.track.moving && channel.track.velocity==0);
  RetargetChannel(channel,0,60,220,spring);
  CHECK(channel.track.moving && channel.track.velocity>0);
  RetargetChannel(channel,8,400,220,spring);
  CHECK(!channel.track.moving && channel.track.velocity==0);
  // A rectangle moves as one: every coordinate and edge shares one shape, even
  // when only some of its velocities are nonzero. Its right edge goes 1160 to
  // 1200, and is the curve of its own motion, not a mix of two shapes.
  for (auto curve:{MotionCurve::kSettlingSpring,MotionCurve::kEase})
    for (double vx:{1e-6,50.0,-900.0}) {
      IndependentMotionTrack track;
      track.generation=1;track.duration_ms=220;track.curve=curve;
      track.track.from.card=track.track.to.card=1;
      track.track.from.window=track.track.to.window=1;
      track.track.from.bounds={1000,100,160,120};
      track.track.from.velocity={vx,0,0,0};
      track.track.to.bounds={600,100,600,400};
      for (double ms=3.7;ms<220;ms+=9.1) {
        const auto pose=SampleIndependentMotion(track,ms);
        const auto right=SampleScalar({1160,1200,vx,true},ms,220,curve);
        const auto bottom=SampleScalar({220,500,0,true},ms,220,curve);
        CHECK(Near(pose.bounds.right(),right.value,1e-9));
        CHECK(Near(pose.velocity.x+pose.velocity.width,right.velocity,1e-6));
        CHECK(Near(pose.bounds.bottom(),bottom.value,1e-9));
        CHECK(Near(pose.velocity.y+pose.velocity.height,bottom.velocity,1e-6));
      }
    }
  // A box on the ease, sent to a nearer target while it moves, never goes
  // past that target. Redirected to 300 at 30 ms, it peaks at exactly 300.
  MotionChannel box;
  RetargetChannel(box,400,0,120,MotionCurve::kEase);
  const auto going=SampleChannel(box,30);
  RetargetChannel(box,300,30,120,MotionCurve::kEase);
  double highest=0;
  for (double t=30;t<=150;t+=.25) highest=std::max(highest,SampleChannel(box,t).value);
  CHECK(going.value<300 && going.velocity>0);
  CHECK(highest<=300+1e-9);
  // A lift reversed 5 ms in, at 0.7 DIP of its 8, climbs a little further on the
  // velocity it had, not most of the way up.
  MotionChannel lift;
  RetargetChannel(lift,8,0,220,spring);
  const auto rising=SampleChannel(lift,5);
  RetargetChannel(lift,0,5,220,spring);
  double climbs=rising.value;
  for (double t=5;t<=225;t+=.25) climbs=std::max(climbs,SampleChannel(lift,t).value);
  CHECK(rising.value>.6 && rising.value<.8);
  CHECK(climbs>rising.value && climbs<2);
  // The same for fades: a dim reversed early dips a little below the opacity it
  // showed, and a reversed fade-out rises a little above it.
  MotionChannel dim;
  RetargetChannel(dim,1,0,0,MotionCurve::kEase);  // starts fully opaque
  RetargetChannel(dim,.55,0,120,MotionCurve::kEase);
  const auto dimming=SampleChannel(dim,10);
  RetargetChannel(dim,1,10,120,MotionCurve::kEase);
  double lowest=dimming.value;
  for (double t=10;t<=130;t+=.25) lowest=std::min(lowest,SampleChannel(dim,t).value);
  const double dip=std::abs(dimming.velocity)*.12*(16777216./387420489.);
  CHECK(dimming.value<1 && dimming.value>.9);
  CHECK(lowest<dimming.value && lowest>=dimming.value-dip-1e-9);
  // However it is interrupted, the range bounds the path. Moving away from the
  // new target, the path goes no higher than the carried term allows: at most
  // 8^8/9^9 (4.3%) of what the velocity adds beyond the curve's own start.
  for (auto curve:{MotionCurve::kSettlingSpring,MotionCurve::kEase})
    for (double at:{5.0,10.0,20.0,30.0,60.0,100.0}) {
      const double duration=curve==MotionCurve::kEase ? 120 : 220;
      MotionChannel c;
      RetargetChannel(c,400,0,duration,curve);
      const auto shown=SampleChannel(c,at);
      RetargetChannel(c,-100,at,duration,curve);
      const auto range=ScalarMotionRange(c.track,c.duration_ms,curve);
      CHECK(range);
      if (!range) continue;
      const double start_slope=curve==MotionCurve::kSettlingSpring ? 1.4/.34 : 0;
      const double carried=(shown.velocity*duration/1000-(-100-shown.value)*start_slope)*
                           (16777216./387420489.);
      CHECK(Near(range->maximum,shown.value+std::max(0.0,carried),1e-9));
      for (double t=at;t<=at+duration;t+=.25) {
        const double value=SampleChannel(c,t).value;
        CHECK(value>=range->minimum-1e-9 && value<=range->maximum+1e-9);
      }
    }
}
// Reduced motion stops a running channel, and input that arrives in the frame a
// channel starts does not change the curve it was given.
void ChannelsStopAndRestartCleanly() {
  const auto spring=MotionCurve::kSettlingSpring;
  // A zero duration jumps, even to the target the channel is already heading
  // for: it arrives and comes to rest at once.
  MotionChannel running;
  RetargetChannel(running,8,0,220,spring);
  CHECK(SampleChannel(running,50).value<8 && ChannelMoving(running,50));
  RetargetChannel(running,8,50,0,spring);
  CHECK(SampleChannel(running,50).value==8 && SampleChannel(running,50).velocity==0 &&
        !ChannelMoving(running,50) && !running.track.moving);
  // A channel already at rest on its target has nothing to do.
  const auto settled=running;
  RetargetChannel(running,8,500,0,spring);
  CHECK(running.start_ms==settled.start_ms && running.duration_ms==settled.duration_ms);
  // Two retargets in the same frame leave the curve of the last one: from
  // rest, the spring launches at its own initial speed.
  MotionChannel fresh,twice;
  RetargetChannel(fresh,8,100,220,spring);
  RetargetChannel(twice,3,100,220,spring);
  RetargetChannel(twice,8,100,220,spring);
  CHECK(!twice.track.moving && twice.track.velocity==0);
  for (double t:{100.0,105.0,122.0,150.0,319.0,320.0}) {
    CHECK(SampleChannel(twice,t).value==SampleChannel(fresh,t).value);
    CHECK(SampleChannel(twice,t).velocity==SampleChannel(fresh,t).velocity);
  }
  CHECK(Near(SampleChannel(twice,105).value,.729,.01));  // not the standstill start's 0.106
  // A moving channel retargeted twice in one frame still carries the velocity
  // it showed, as one retarget would.
  MotionChannel direct,detour;
  RetargetChannel(direct,8,0,220,spring);
  detour=direct;
  RetargetChannel(direct,0,60,220,spring);
  RetargetChannel(detour,3,60,220,spring);
  RetargetChannel(detour,0,60,220,spring);
  CHECK(detour.track.moving && detour.track.velocity==direct.track.velocity);
  for (double t:{60.0,65.0,110.0,200.0,280.0})
    CHECK(SampleChannel(detour,t).value==SampleChannel(direct,t).value);
}
// Stack motion keeps the spring's shape and retargets from what is shown;
// fades run on their own, shorter clock.
void SettlingSpringFitsTheMotionEnvelope() {
  Policy policy;
  CHECK(policy.motion_ms == 220 && policy.motion_fast_ms == 120 &&
        policy.stack_lift == 8 && policy.dim_opacity == .55);
  // From rest it reaches its target inside 220 ms, overshoots by no more than
  // the design system's spring does, and installs the endpoint exactly.
  const ScalarMotion move{0, 100, 0};
  for (double t = 0; t <= 220; t += 5) {
    const auto s = SampleScalar(move, t, 220, MotionCurve::kSettlingSpring);
    CHECK(s.value >= -1e-9 && s.value <= 100 * 1401.4 / 1331 + 1e-9);
  }
  CHECK(SampleScalar(move, 110, 220, MotionCurve::kSettlingSpring).value > 90);
  CHECK(std::abs(SampleScalar(move, 219.9, 220, MotionCurve::kSettlingSpring).value - 100) < .2);
  CHECK(SampleScalar(move, 220, 220, MotionCurve::kSettlingSpring).value == 100);
  // The camera's fixed spring would still be 9% short at 220 ms.
  CHECK(SampleScalar(move, 219.9, 220, MotionCurve::kSpring).value < 92);
  // Retargeting keeps the shown value and velocity, and the range bounds the
  // overshoot that velocity causes.
  MotionChannel lift;
  RetargetChannel(lift, 8, 1000, 220, MotionCurve::kSettlingSpring);
  const auto midway = SampleChannel(lift, 1060);
  CHECK(midway.value > 0 && midway.value < 8 && midway.velocity > 0);
  RetargetChannel(lift, 0, 1060, 220, MotionCurve::kSettlingSpring);
  const auto turned = SampleChannel(lift, 1060);
  CHECK(Near(turned.value, midway.value) && Near(turned.velocity, midway.velocity));
  const auto after = SampleChannel(lift, 1060.001);
  CHECK(Near(after.value, midway.value, 1e-3) &&
        Near(after.velocity, midway.velocity, 1e-3 * midway.velocity));
  const auto range = ScalarMotionRange(lift.track, 220, MotionCurve::kSettlingSpring);
  // It rises further on the velocity it carried, and the spring then overshoots
  // the target by at most 5.3% of the distance it had left.
  CHECK(range && range->maximum > midway.value &&
        range->minimum < 0 && range->minimum > -.0529 * midway.value - 1e-9);
  double highest = 0;
  if (range)
    for (double t = 1060; t <= 1280; t += 2) {
      const double value = SampleChannel(lift, t).value;
      highest = std::max(highest, value);
      CHECK(value >= range->minimum - 1e-9 && value <= range->maximum + 1e-9);
    }
  CHECK(highest > midway.value);  // the carried velocity really did carry it
  CHECK(SampleChannel(lift, 1280).value == 0 && !ChannelMoving(lift, 1280));
  RetargetChannel(lift, 0, 1300, 220, MotionCurve::kSettlingSpring);
  CHECK(lift.start_ms == 1060);  // already heading there: unchanged
  // A channel at rest starts the design system's curve exactly.
  MotionChannel rising;
  RetargetChannel(rising, 8, 2000, 220, MotionCurve::kSettlingSpring);
  for (const auto& point : kSpringAt220)
    CHECK(Near(SampleChannel(rising, 2000 + point.ms).value, 8 * point.progress, 1e-8));
  CHECK(ChannelMoving(rising, 2219.9) && !ChannelMoving(rising, 2220));
  // Reduced motion: a zero duration jumps, opacity included.
  MotionChannel dim;
  RetargetChannel(dim, policy.dim_opacity, 0, 0, MotionCurve::kEase);
  CHECK(SampleChannel(dim, 0).value == policy.dim_opacity && !ChannelMoving(dim, 0));
  // A dim fades in over 120 ms on the ease curve.
  MotionChannel dimming;
  RetargetChannel(dimming, policy.dim_opacity, 500, policy.motion_fast_ms, MotionCurve::kEase);
  CHECK(Near(SampleChannel(dimming, 560).value, policy.dim_opacity * .87783360480976091, 1e-9));
  CHECK(SampleChannel(dimming, 620).value == policy.dim_opacity && !ChannelMoving(dimming, 620));
  // A track's opacity finishes on its own, shorter clock, on the ease curve.
  MotionTrack fading{{}, {}, 120};
  fading.from.opacity = 1;
  fading.to.opacity = 0;
  fading.from.bounds = fading.to.bounds = {0, 0, 100, 100};
  fading.from.card = fading.to.card = fading.from.window = fading.to.window = 1;
  const IndependentMotionTrack exported{1, 0, 220, MotionCurve::kHermite, fading, false, true};
  CHECK(Near(SampleIndependentMotion(exported, 60).opacity, 1 - .87783360480976091, 1e-9));
  CHECK(SampleIndependentMotion(exported, 120).opacity == 0);
  CHECK(Near(SampleIndependentMotion(exported, 60).bounds.width, 100, 1e-9) &&
        Near(SampleIndependentMotion(exported, 60).bounds.x, 0, 1e-9));
  // Its clock never outlasts the plan's: a fade asked to take longer than the
  // move ends with it, on the ease over the move's duration.
  MotionTrack overlong = fading;
  overlong.opacity_ms = 300;
  const IndependentMotionTrack clamped{1, 0, 220, MotionCurve::kHermite, overlong, false, true};
  CHECK(Near(SampleIndependentMotion(clamped, 110).opacity, 1 - .87783360480976091, 1e-9));
  CHECK(SampleIndependentMotion(clamped, 219).opacity < .001);
  // Without its own clock a track fades over the plan's duration as before.
  MotionTrack plain = fading;
  plain.opacity_ms = 0;
  const IndependentMotionTrack slow{1, 0, 220, MotionCurve::kHermite, plain, false, true};
  CHECK(Near(SampleIndependentMotion(slow, 110).opacity, .5, 1e-9));
  // Stack reasons use the settling spring; mode motion keeps the Hermite curve.
  const Bounds viewport{0, 0, 1200, 800};
  const auto working = Working(viewport, policy);
  const auto still = StaticMotionFrame(working, viewport, policy, 0);
  CHECK(BuildMotionPlan(working, still, working, viewport, policy, MotionReason::kStack, 1, 0)
            .curve == MotionCurve::kSettlingSpring);
  CHECK(BuildMotionPlan(working, still, working, viewport, policy, MotionReason::kPullOut, 2, 0)
            .curve == MotionCurve::kSettlingSpring);
  CHECK(BuildMotionPlan(working, still, working, viewport, policy, MotionReason::kMode, 3, 0)
            .curve == MotionCurve::kHermite);
  CHECK(std::string(MotionReasonName(MotionReason::kPullOut)) == "pull-out");
}
// Approved November 3, 2026 (the Stack card): spreading, gathering, promoting
// and the hover lift move on the design system's spring over motion_ms, a
// bezier that passes its target by about 5.3% before it settles, and retarget
// from what is shown, with velocity.
void StackSpreadGatherPromoteAndLiftMotion() {
  Policy policy;
  const Bounds host{0, 0, 1000, 700};
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {1000, 2001, 2002}},
             {2, {710, 60, 640, 830}, {1001}}};
  l.active = 1;
  CanvasEngine e(l, policy);
  e.SetViewport(host, 0);
  const auto card = e.Project(0).cards.front().bounds;
  auto members = [&](double now) {
    const auto view = e.Project(now);
    return view.stack_spread ? view.stack_spread->members : std::vector<SpreadMember>{};
  };
  // The i-th member shown, or an empty one: a failing check reports.
  auto member = [&](double now, std::size_t i) {
    const auto shown = members(now);
    return i < shown.size() ? shown[i] : SpreadMember{};
  };
  auto frame = [&](double now, Id window) {
    for (const auto& m : members(now))
      if (m.window == window) return m.frame;
    return Bounds{};
  };
  auto center = [](Bounds r) { return Point{r.x + r.width / 2, r.y + r.height / 2}; };
  // Rest plus offset is exact at the end of an opening; a gather ends within
  // the spring's tail just before the spread hands back to the card.
  auto same = [](Bounds a, Bounds b, double tolerance = 1e-6) {
    return Near(a.x, b.x, tolerance) && Near(a.y, b.y, tolerance) &&
           Near(a.width, b.width, tolerance) && Near(a.height, b.height, tolerance);
  };
  // From rest a frame is the design system's progress curve scaled to the
  // distance it travels, whatever the time (the reference solver, not the
  // sampler under test).
  auto along = [](Bounds from, Bounds to, double ms) {
    const double p = ReferenceSpring(ms / 220);
    return Bounds{from.x + (to.x - from.x) * p, from.y + (to.y - from.y) * p,
                  from.width + (to.width - from.width) * p,
                  from.height + (to.height - from.height) * p};
  };
  const double times[] = {11, 44, 88, 110, 132, 176, 209};
  auto tucked = [&](std::size_t depth) {
    return TuckedPlace(card, depth, Mode::kMap, e.viewport(), policy);
  };
  // Opening starts every member at its tucked place behind the card: 8 and
  // 16 DIP narrower on each side, 6 and 12 DIP lower...
  e.Perform(Action::kStackSpread, 1000);
  CHECK(e.animating(1000));
  CHECK(same(frame(1000, 2002), card));
  const auto near = frame(1000, 2001), far = frame(1000, 1000);
  CHECK(Near(near.x, card.x + 8) && Near(near.width, card.width - 16) && Near(near.y, card.y + 6));
  CHECK(Near(far.x, card.x + 16) && Near(far.width, card.width - 32) && Near(far.y, card.y + 12));
  CHECK(same(near, tucked(1)) && same(far, tucked(2)));
  // ...and springs to its cascade place, 72 DIP apart at the card's width,
  // along the design system's curve and onto it at the end of motion_ms.
  const auto rest = ProjectStackSpread(*FindCard(e.layout(), 1), card, e.viewport(), 0, policy).members;
  CHECK(rest.size() == 3);
  if (rest.size() != 3) return;
  CHECK(rest[1].frame.y - rest[0].frame.y == 72 && rest[2].frame.y - rest[1].frame.y == 72);
  for (const auto& m : rest) {
    const auto start = frame(1000, m.window);
    for (double ms : times) CHECK(same(frame(1000 + ms, m.window), along(start, m.frame, ms)));
    CHECK(frame(1220, m.window) == m.frame && m.frame.width == card.width);
  }
  // It passes its place by up to 5.3% of the way, and gives no hit area away
  // while it moves: the strips that take input stay where the cascade rests.
  const double travel = rest[2].frame.y - card.y, over = frame(1132, 2002).y - rest[2].frame.y;
  CHECK(travel > 0 && over > .05 * travel && over <= .0529 * travel + 1e-9);
  for (std::size_t i = 0; i < rest.size(); ++i)
    CHECK(member(1050, i).bounds == rest[i].bounds);
  CHECK(!e.animating(1225));
  // Gathering springs each member back from where it is shown, and takes no
  // input while it does.
  e.Perform(Action::kStackSpread, 2000);
  CHECK(e.Project(2000).stack_spread && e.Project(2000).stack_spread->gathering);
  for (const auto& m : rest) CHECK(same(frame(2000, m.window), m.frame));
  for (std::size_t i = 0; i < rest.size(); ++i) {
    const auto to = tucked(rest.size() - 1 - i);
    for (double ms : times)
      CHECK(same(frame(2000 + ms, rest[i].window), along(rest[i].frame, to, ms)));
    CHECK(member(2100, i).bounds == Bounds{});
  }
  const auto mid_gather = e.Project(2100).stack_spread;
  CHECK(e.animating(2100) && mid_gather && !mid_gather->members.empty() &&
        mid_gather->members.back().active);
  CHECK(same(frame(2219.9, 2001), near, .5) && same(frame(2219.9, 1000), far, .5));
  CHECK(!e.Project(2220).stack_spread && !e.animating(2220));
  // Interrupted either way it continues from the shown frame and velocity.
  e.Perform(Action::kStackSpread, 3000);
  const auto a = frame(3079.9, 1000), b = frame(3080, 1000);
  const auto interrupted = members(3080);
  e.Perform(Action::kStackSpread, 3080);
  const auto c = frame(3080.1, 1000);
  const auto turned = e.Project(3080).stack_spread;
  CHECK(interrupted.size() == 3 && turned && turned->gathering);
  for (const auto& m : interrupted) CHECK(same(frame(3080, m.window), m.frame));
  CHECK(std::abs((c.y - b.y) - (b.y - a.y)) <= .1 * std::abs(b.y - a.y));
  CHECK(same(frame(3299.9, 1000), far, .5) && !e.Project(3300).stack_spread);
  // Hovering lifts a member 8 DIP on the spring; moving across members
  // retargets each from its shown lift.
  e.Perform(Action::kStackSpread, 4000);
  const auto strips = members(4300);
  CHECK(strips.size() == 3);
  if (strips.size() != 3) return;
  e.PointerMove(center(strips[0].bounds), 4300);
  CHECK(member(4300, 0).lifted && member(4300, 0).lift == 0 && e.animating(4300));
  for (double ms : times)
    CHECK(Near(member(4300 + ms, 0).lift, 8 * ReferenceSpring(ms / 220), 1e-6) &&
          member(4300 + ms, 1).lift == 0);
  CHECK(member(4520, 0).lift == 8 && member(4520, 0).frame.y == strips[0].frame.y - 8);
  CHECK(member(4520, 0).title.y == strips[0].title.y - 8 &&
        member(4520, 0).preview.y == strips[0].preview.y - 8 &&
        member(4520, 0).bounds == strips[0].bounds);
  CHECK(!e.animating(4520));
  e.PointerMove(center(strips[1].bounds), 4600);
  CHECK(member(4600, 0).lift == 8 && !member(4600, 0).lifted && member(4600, 1).lifted);
  for (double ms : times)
    CHECK(Near(member(4600 + ms, 0).lift, 8 - 8 * ReferenceSpring(ms / 220), 1e-6) &&
          Near(member(4600 + ms, 1).lift, 8 * ReferenceSpring(ms / 220), 1e-6));
  // The lift that settles back dips 5.3% of its way below the slot, as the
  // design system's does.
  CHECK(member(4732, 0).lift < -.4 && member(4732, 0).lift > -.43);
  CHECK(member(4820, 0).lift == 0 && member(4820, 1).lift == 8);
  e.PointerMove({host.right() - 2, host.bottom() - 2}, 4900);
  CHECK(!member(4900, 1).lifted && member(4900, 1).lift == 8 && member(4900, 1).highlighted);
  CHECK(member(5120, 1).lift == 0 && !member(5120, 1).lifted);
  // Up and Down lift the highlighted member too.
  CHECK(e.StackSpreadKey(SpreadKey::kPrevious, 5200));
  CHECK(member(5420, 0).lifted && member(5420, 0).lift == 8);
  // Promoting moves the chosen member to the top slot as the stack gathers,
  // from the place it was lifted to.
  const Id chosen = strips[0].window;
  e.PointerDown(center(strips[0].bounds), 1, 1, 6000);
  e.PointerUp(center(strips[0].bounds), 1, 6000);
  CHECK(Top(*FindCard(e.layout(), 1)) == chosen);
  CHECK(e.Project(6000).stack_spread && e.Project(6000).stack_spread->gathering);
  CHECK(Near(frame(6000, chosen).y, strips[0].frame.y - 8));
  auto lifted_start = strips[0].frame;
  lifted_start.y -= 8;
  for (double ms : times) CHECK(same(frame(6000 + ms, chosen), along(lifted_start, card, ms)));
  CHECK(same(frame(6219.9, chosen), card, .5));
  CHECK(same(frame(6219.9, 2002), tucked(1), .5) && same(frame(6219.9, 2001), tucked(2), .5));
  CHECK(!e.Project(6220).stack_spread && !e.animating(6220));
  // Reduced motion jumps channels that are running, and then to every end
  // state.
  e.Perform(Action::kStackSpread, 6500);
  e.Perform(Action::kStackSpread, 6550);
  CHECK(e.animating(6560) && e.Project(6560).stack_spread);
  e.Perform(Action::kToggleMotion, 6600);
  CHECK(!e.animating(6600) && !e.Project(6600).stack_spread);
  e.Perform(Action::kStackSpread, 7000);
  CHECK(!e.animating(7000) && members(7000).size() == 3);
  if (members(7000).size() == 3) CHECK(member(7000, 1).frame.y - member(7000, 0).frame.y == 72);
  e.PointerMove(center(member(7000, 0).bounds), 7005);
  CHECK(member(7005, 0).lift == 8 && !e.animating(7005));
  e.Perform(Action::kStackSpread, 7010);
  CHECK(!e.Project(7010).stack_spread && !e.animating(7010));
}
// The card keeps its stack control on the top window while the members spring
// back, unpressed until it is pressed: a press reopens the spread, and the
// members carry on from where they are shown.
void GatheringKeepsTheStackControlUnpressedUntilItIsPressed() {
  Policy policy;
  const Bounds host{0, 0, 1000, 700};
  Layout l;
  // Wide enough for the control to share the title bar with the identity, as
  // it does on a card of ordinary size.
  l.cards = {{1, {0, 60, 1500, 830}, {1000, 2001, 2002}},
             {2, {1600, 60, 640, 830}, {1001}}};
  l.active = 1;
  CanvasEngine e(l, policy);
  e.SetViewport(host, 0);
  auto spread = [&](double now) { return e.Project(now).stack_spread; };
  auto center = [](Bounds r) { return Point{r.x + r.width / 2, r.y + r.height / 2}; };
  auto control = [&](double now) {
    for (const auto& card : e.Project(now).cards)
      if (card.card == 1 && !card.retiring) return card.hits.stack;
    return Bounds{};
  };
  auto within = [](Bounds r, Bounds outer) {
    return r.x >= outer.x - 1e-6 && r.y >= outer.y - 1e-6 &&
           r.right() <= outer.right() + 1e-6 && r.bottom() <= outer.bottom() + 1e-6;
  };
  auto same_frame = [](Bounds a, Bounds b) {
    return Near(a.x, b.x) && Near(a.y, b.y) && Near(a.width, b.width) &&
           Near(a.height, b.height);
  };
  // Open and settled, the count is on the top member's bar, pressed.
  e.Perform(Action::kStackSpread, 1000);
  const auto open = spread(1300);
  CHECK(open && open->count.width > 0 && open->count_pressed && open->members.size() == 3);
  if (!open || open->members.size() != 3) return;
  CHECK(within(open->count, open->members.back().title));
  // Gathering, it rides the top member back onto the card, unpressed.
  e.Perform(Action::kStackSpread, 2000);
  const auto layout = e.layout();
  for (double ms : {0.0, 50.0, 100.0, 150.0, 219.0}) {
    const auto gathering = spread(2000 + ms);
    CHECK(gathering && gathering->gathering && gathering->count.width > 0 &&
          !gathering->count_pressed && !gathering->members.empty());
    if (!gathering || gathering->members.empty()) return;
    const auto& top = gathering->members.back();
    CHECK(top.active && within(gathering->count, top.title));
    // The control keeps its place on the member's bar as the member moves.
    CHECK(Near(gathering->count.x - top.frame.x, open->count.x - open->members.back().frame.x) &&
          Near(gathering->count.y - top.frame.y, open->count.y - open->members.back().frame.y));
  }
  const auto halfway = spread(2050);
  CHECK(halfway && halfway->count.y > control(2050).y + 20 && halfway->count.y < open->count.y);
  // It is where the card's own control returns, in the frame the spread ends.
  const auto landing = spread(2219.9);
  CHECK(landing && Near(landing->count.y, control(2219.9).y, .5) &&
        Near(landing->count.x, control(2219.9).x, 1e-6));
  CHECK(!spread(2220));
  // A press on a member where it is drawn, while they spring back, promotes
  // nothing: it belongs to the stack, which spreads again.
  {
    CanvasEngine pressed = e;
    const Point strip = center(open->members.front().bounds);
    const auto springing = spread(2050);
    bool drawn = false;
    if (springing)
      for (const auto& m : springing->members) drawn |= m.frame.contains(strip);
    CHECK(drawn);
    pressed.PointerDown(strip, 1, 1, 2050);
    pressed.PointerUp(strip, 1, 2050);
    CHECK(pressed.gesture().kind == GestureKind::kIdle && pressed.layout() == layout);
    CHECK(pressed.stack_spread_open());
  }
  // A press on the count reopens the spread, as it does on the card, over
  // the members springing back or on the card's own control where it comes to
  // rest. The members carry on from where they are shown, with their velocity,
  // and settle on the cascade.
  const std::vector<Id> windows = {1000, 2001, 2002};
  for (double at : {2050.0, 2219.5}) {
    CanvasEngine again = e;
    auto frame_of = [&](double now, Id window) {
      const auto view = again.Project(now);
      if (view.stack_spread)
        for (const auto& m : view.stack_spread->members)
          if (m.window == window) return m.frame;
      return Bounds{};
    };
    std::vector<Bounds> shown;
    for (Id window : windows) shown.push_back(frame_of(at, window));
    const auto before = frame_of(at - .1, 1000);
    const auto before_press = again.Project(at).stack_spread;
    CHECK(before_press && before_press->count.width > 0 && !before_press->count_pressed);
    if (!before_press) return;
    const Point press = center(before_press->count);
    again.PointerDown(press, 1, 1, at);
    again.PointerUp(press, 1, at);
    // The pointer, over a member now, would lift it; it moves away.
    again.PointerMove({1000 - 2, 700 - 2}, at);
    const auto reopened = again.Project(at).stack_spread;
    CHECK(again.stack_spread_open() && reopened && !reopened->gathering &&
          reopened->count_pressed && reopened->count.width > 0);
    if (!reopened) return;
    for (std::size_t i = 0; i < windows.size(); ++i)
      CHECK(Near(frame_of(at, windows[i]).y, shown[i].y) &&
            Near(frame_of(at, windows[i]).x, shown[i].x) &&
            Near(frame_of(at, windows[i]).width, shown[i].width));
    // Take input again at the cascade's rest.
    for (std::size_t i = 0; i < open->members.size(); ++i)
      CHECK(reopened->members[i].bounds == open->members[i].bounds);
    const double was = shown[0].y - before.y, now_moving = frame_of(at + .1, 1000).y - shown[0].y;
    CHECK(std::abs(now_moving - was) <= .1 * std::abs(was) + 1e-3);
    for (const auto& m : open->members) CHECK(same_frame(frame_of(at + 220, m.window), m.frame));
    CHECK(!again.animating(at + 220));
  }
  const auto resting = spread(2219.5);
  CHECK(resting && control(2219.5).contains(center(resting->count)));
  CHECK(!spread(2220) && !e.animating(2220) && !e.stack_spread_open());
  // Once it has gathered, the card's own control spreads it again.
  const Point control_press = center(control(2300));
  e.PointerDown(control_press, 1, 1, 2300);
  e.PointerUp(control_press, 1, 2300);
  CHECK(e.stack_spread_open());
  // The setting preserves the open spread. Closing it with reduced motion
  // leaves no gather behind.
  e.Perform(Action::kToggleMotion, 3000);
  CHECK(e.stack_spread_open() && spread(3000) && !e.animating(3000));
  e.Perform(Action::kStackSpread, 3100);
  CHECK(!spread(3100) && !e.animating(3100));
}
// A press on a member where it is drawn, while the members gather, belongs to
// the stack, which spreads again, as a press on its sheets does on the card: it
// never reaches a card the member covers. Anywhere else the press goes to what
// is drawn there, as the card hit-tests during its transition.
void APressDuringAGatherBelongsToTheMembersDrawnUnderIt() {
  Policy policy;
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {1000, 2001, 2002, 2003}},
             {4, {0, 960, 640, 830}, {4001}},
             {2, {710, 60, 640, 830}, {1001}}};
  l.active = 1;
  CanvasEngine e(l, policy);
  e.SetViewport({0, 0, 1000, 700}, 0);
  e.Perform(Action::kStackSpread, 1000);
  const auto settled = e.Project(1300).stack_spread;
  CHECK(settled && settled->members.size() == 4);
  if (!settled || settled->members.size() != 4) return;
  const auto before = e.layout();
  auto drawn = [](const CanvasEngine& engine, double now, Point p) {
    const auto view = engine.Project(now).stack_spread;
    if (view)
      for (const auto& m : view->members)
        if (m.frame.contains(p)) return true;
    return false;
  };
  auto over = [](const CanvasEngine& engine, double now, Point p, Id card) {
    for (const auto& shown : engine.Project(now).cards)
      if (shown.card == card && shown.bounds.contains(p)) return true;
    return false;
  };
  // Double-click each member in turn: the first click promotes it, the second
  // lands 30 ms into the gather, while the member is still drawn under it, over
  // the neighbour card for some of them.
  int over_another_card = 0;
  for (const auto& m : settled->members) {
    const Point p{m.bounds.x + m.bounds.width / 2, m.bounds.y + 48};
    over_another_card += over(e, 1300, p, 4);
    CanvasEngine click = e;
    click.PointerDown(p, 1, 1, 1400);
    click.PointerUp(p, 1, 1410);
    CHECK(Top(*FindCard(click.layout(), 1)) == m.window && !click.stack_spread_open());
    CHECK(drawn(click, 1440, p));
    click.PointerDown(p, 1, 2, 1440);
    click.PointerUp(p, 1, 1450);
    CHECK(click.layout().mode == Mode::kMap && click.layout().active == 1);
    CHECK(Top(*FindCard(click.layout(), 1)) == m.window);
    CHECK(*FindCard(click.layout(), 4) == *FindCard(before, 4) &&
          *FindCard(click.layout(), 2) == *FindCard(before, 2));
    CHECK(click.gesture().kind == GestureKind::kIdle && click.stack_spread_open());
  }
  CHECK(over_another_card > 0);
  int neighbours_reached = 0;
  // Some 110 ms into the gather the member has left the point, and the press
  // reaches the neighbour card there, though it is inside where the cascade
  // was and the spread's painted extent: the card is what is drawn.
  for (const auto& m : settled->members) {
    const Point p{m.bounds.x + 10, m.bounds.y + 8};
    if (!over(e, 1300, p, 4)) continue;
    ++neighbours_reached;
    CanvasEngine click = e;
    click.PointerDown(p, 1, 1, 1400);
    click.PointerUp(p, 1, 1410);
    const auto view = click.Project(1520).stack_spread;
    CHECK(view && view->gathering && view->clip.contains(p) && !drawn(click, 1520, p));
    click.PointerDown(p, 1, 1, 1520);
    CHECK(click.gesture().card == 4 && click.layout().active == 4);
    CHECK(!click.stack_spread_open());
    click.PointerUp(p, 1, 1530);
    CHECK(*FindCard(click.layout(), 4) == *FindCard(before, 4));
    // A double-click there is the neighbour's: it enters Focus.
    CanvasEngine twice = e;
    twice.PointerDown(p, 1, 1, 1400);
    twice.PointerUp(p, 1, 1410);
    twice.PointerDown(p, 1, 2, 1520);
    CHECK(twice.layout().mode == Mode::kFocus && twice.layout().active == 4);
  }
  CHECK(neighbours_reached > 0);
  // A press on a member drawn over the title bar of the card beneath it does
  // not start dragging that card.
  CanvasEngine drag = e;
  drag.Perform(Action::kStackSpread, 2000);
  Bounds title;
  for (const auto& card : drag.Project(2030).cards)
    if (card.card == 4) title = card.hits.title;
  const Point grab{title.right() - 20, title.y + title.height / 2};
  const auto gathering = drag.Project(2030).stack_spread;
  CHECK(gathering && gathering->gathering && !gathering->members.empty());
  if (!gathering || gathering->members.empty()) return;
  CHECK(drawn(drag, 2030, grab) && over(drag, 2030, grab, 4));
  drag.PointerDown(grab, 1, 1, 2030);
  drag.PointerMove({grab.x + 60, grab.y + 40}, 2060);
  drag.PointerUp({grab.x + 60, grab.y + 40}, 1, 2080);
  CHECK(*FindCard(drag.layout(), 4) == *FindCard(before, 4));
  CHECK(drag.gesture().kind == GestureKind::kIdle && drag.stack_spread_open());
  // Once the members are back, the card is there to be pressed.
  CanvasEngine later = e;
  later.Perform(Action::kStackSpread, 2000);
  later.PointerDown(grab, 1, 1, 2300);
  later.PointerMove({grab.x + 60, grab.y + 40}, 2330);
  CHECK(later.gesture().kind == GestureKind::kMapMove);
}
// Input methods call one another; only the outermost call retargets, at its
// own time, on the state the whole input left.
void NestedInputsRetargetOnceAtTheOutermostTime() {
  Policy policy;
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {1000, 2001, 2002}}, {2, {710, 60, 640, 830}, {1001}}};
  l.active = 1;
  CanvasEngine e(l, policy);
  e.SetViewport({0, 0, 1000, 700}, 0);
  e.Perform(Action::kStackSpread, 1000);  // the last input to carry a time
  const auto open = e.Project(1300).stack_spread;
  CHECK(open && open->members.size() == 3);
  if (!open || open->members.size() != 3) return;
  // AdmitWindow cancels the spread through Cancel() without a time, which would
  // be the last input's: its gather would be over before it was drawn.
  e.AdmitWindow(9000, e.active_window(), false, 5000);
  const auto gathering = e.Project(5000).stack_spread;
  CHECK(gathering && gathering->gathering && e.animating(5100));
  if (!gathering) return;
  for (const auto& m : open->members) {
    const SpreadMember* shown = nullptr;
    for (const auto& g : gathering->members)
      if (g.window == m.window) shown = &g;
    CHECK(shown && Near(shown->frame.y, m.frame.y) && Near(shown->frame.x, m.frame.x));
  }
  CHECK(e.Project(5219).stack_spread && !e.Project(5220).stack_spread);
}
// What a gather leaves behind when it settles, or when its stack goes away, is
// nothing.
void ASettledGatherLeavesNoChannelsBehind() {
  Policy policy;
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {1000, 2001, 2002}}, {2, {710, 60, 640, 830}, {1001}}};
  l.active = 1;
  CanvasEngine e(l, policy);
  e.SetViewport({0, 0, 1000, 700}, 0);
  CHECK(e.spread_motion_idle_for_testing());
  e.Perform(Action::kStackSpread, 1000);
  CHECK(!e.spread_motion_idle_for_testing());
  e.Tick(1300);
  const auto open = e.Project(1300).stack_spread;
  CHECK(open && !open->members.empty());
  if (!open || open->members.empty()) return;
  e.PointerMove({open->members.front().bounds.x + 10, open->members.front().bounds.y + 10}, 1400);
  e.Tick(1700);
  CHECK(!e.spread_motion_idle_for_testing());  // open: its basis is kept
  e.Perform(Action::kStackSpread, 2000);
  e.Tick(2100);
  CHECK(!e.spread_motion_idle_for_testing() && e.animating(2100));
  e.Tick(2220);
  CHECK(!e.animating(2220) && e.spread_motion_idle_for_testing());
  // Nobody ticked the settled gather, and the next input does not find it:
  // reordering the stack starts nothing of its own.
  e.Perform(Action::kStackSpread, 2600);
  e.Perform(Action::kStackSpread, 2700);
  const Id top_before = Top(*FindCard(e.layout(), 1));
  e.Perform(Action::kNextStack, 3000);
  CHECK(Top(*FindCard(e.layout(), 1)) != top_before);
  CHECK(!e.Project(3000).stack_spread && e.spread_motion_idle_for_testing());
  e.Perform(Action::kStackSpread, 3050);
  const auto reopened = e.Project(3050).stack_spread;
  CHECK(reopened && !reopened->gathering && reopened->members.size() == 3);
  // A stack that shrinks to one window has nothing left to move.
  e.ClosedWindow(2002, true, 3500);
  CHECK(!e.spread_motion_idle_for_testing());
  e.ClosedWindow(2001, true, 3510);
  CHECK(e.spread_motion_idle_for_testing() && !e.Project(3510).stack_spread);
}
// The painted count rides the opening top member across the other members'
// strips; a press lands where the cascade rests, so what it does never depends
// on the spring's phase.
void PressesDuringAnOpeningLandWhereTheCascadeWillRest() {
  Policy policy;
  Layout l;
  l.cards = {{1, {0, 60, 900, 830}, {1000, 2001, 2002, 2003}},
             {2, {980, 60, 640, 830}, {1001}}};
  l.active = 1;
  CanvasEngine e(l, policy);
  e.SetViewport({0, 0, 1280, 800}, 0);
  e.Perform(Action::kStackSpread, 2000);
  const auto rest = e.Project(2300).stack_spread;
  CHECK(rest && rest->members.size() == 4 && rest->count.width > 0);
  if (!rest || rest->members.size() != 4) return;
  CHECK(rest->count_hit == rest->count);
  const auto moving = e.Project(2050).stack_spread;
  CHECK(moving && moving->count_hit == rest->count && moving->count != rest->count);
  // A press at the centre of any member behind the top promotes it, at every
  // millisecond of the opening.
  for (double t = 0; t <= 220; t += 1)
    for (const auto& m : rest->members) {
      if (m.active) continue;
      const Point p{m.bounds.x + m.bounds.width / 2, m.bounds.y + m.bounds.height / 2};
      CanvasEngine click = e;
      click.PointerDown(p, 1, 1, 2000 + t);
      click.PointerUp(p, 1, 2000 + t);
      if (Top(*FindCard(click.layout(), 1)) != m.window) {
        CHECK(false);
        std::cerr << "  (member " << m.window << " at " << t << " ms)\n";
        return;
      }
    }
  // The count itself gathers from where it rests, whatever the member shows.
  CanvasEngine gather = e;
  const Point count{rest->count.x + rest->count.width / 2, rest->count.y + rest->count.height / 2};
  gather.PointerDown(count, 1, 1, 2050);
  gather.PointerUp(count, 1, 2050);
  CHECK(!gather.stack_spread_open() && Top(*FindCard(gather.layout(), 1)) == 2003);
}
// A link or an unlink while the members gather moves their resting place (a
// flush partner leaves no room for edges); they carry on from where they are.
void ALinkChangeDuringAGatherKeepsTheMembersWhereTheyAre() {
  Policy policy{.linking_enabled = true};
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {101, 102, 103}},
             {2, {0, 890, 640, 830}, {104}},
             {3, {1000, 60, 640, 830}, {105}}};
  l.map_docks = {{50, 1, 2, Axis::kDown, 2}};
  l.active = 1;
  l.next_id = 60;
  CanvasEngine e(l, policy);
  e.SetViewport({0, 0, 1000, 700}, 0);
  e.Perform(Action::kStackSpread, 1000);
  e.Perform(Action::kStackSpread, 2000);
  const auto shown = e.Project(2050).stack_spread;
  CHECK(shown && shown->gathering && shown->members.size() == 3);
  if (!shown || shown->members.size() != 3) return;
  e.Perform(Action::kUnlink, 2050);
  CHECK(e.layout().map_docks.empty());
  const auto after = e.Project(2050).stack_spread;
  CHECK(after && after->gathering && after->members.size() == 3);
  if (!after || after->members.size() != 3) return;
  for (std::size_t i = 0; i < 3; ++i)
    CHECK(Near(after->members[i].frame.x, shown->members[i].frame.x) &&
          Near(after->members[i].frame.y, shown->members[i].frame.y) &&
          Near(after->members[i].frame.width, shown->members[i].frame.width));
  // They settle on the edges the unlinked card shows.
  const auto settled = e.Project(2000 + 50 + 219.9).stack_spread;
  CHECK(settled && settled->members.size() == 3);
}
// A channel whose frame of reference moved keeps its velocity across the jump.
void ShiftedChannelsKeepTheirVelocity() {
  const auto spring = MotionCurve::kSettlingSpring;
  MotionChannel moving;
  RetargetChannel(moving, 40, 0, 220, spring);
  const auto shown = SampleChannel(moving, 60);
  RetargetChannel(moving, 0, 60, 220, spring, 25);
  CHECK(Near(SampleChannel(moving, 60).value, shown.value + 25) &&
        Near(SampleChannel(moving, 60).velocity, shown.velocity));
  CHECK(moving.track.moving && moving.track.to == 0 && SampleChannel(moving, 280).value == 0);
  // From rest a shift is the design system's curve scaled to the jump.
  MotionChannel rest;
  RetargetChannel(rest, 0, 100, 220, spring, -30);
  CHECK(SampleChannel(rest, 100).value == -30 && !rest.track.moving && rest.track.velocity == 0);
  for (const auto& point : kSpringAt220)
    CHECK(Near(SampleChannel(rest, 100 + point.ms).value, -30 * (1 - point.progress), 1e-8));
  // A zero duration jumps, shift and all.
  RetargetChannel(rest, 0, 120, 0, spring, 12);
  CHECK(SampleChannel(rest, 120).value == 0 && !ChannelMoving(rest, 120));
}
// Approved November 3, 2026 (the Stack and Marquee cards): dimming and the
// stack-onto preview edge fade over motion_fast_ms on the ease curve, each on a
// channel of its own; a pulled-out member springs from its ghost to its new
// card, or back to its slot as the ghost fades; a merged card springs into its
// target's top slot.
void PullOutStackOntoAndDimmingMotion() {
  Policy policy;
  const Bounds host{0, 0, 1000, 700};
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {1000, 2001, 2002}},
             {2, {710, 60, 640, 830}, {1001}},
             {3, {1420, 60, 640, 830}, {1002}}};
  l.active = 1;
  CanvasEngine e(l, policy);
  e.SetViewport(host, 0);
  // A card as shown; one that is not shown fails its check.
  auto card = [&](Id id, double now) {
    for (const auto& c : e.Project(now).cards)
      if (c.card == id) return c;
    CHECK(false);
    return PresentedCard{};
  };
  auto sample = [&](double now, Id window, MotionRole role = MotionRole::kPane) {
    for (const auto& s : e.Present(now).samples)
      if (s.window == window && s.role == role) return s.bounds;
    return Bounds{};
  };
  auto center = [](Bounds r) { return Point{r.x + r.width / 2, r.y + r.height / 2}; };
  auto same = [](Bounds a, Bounds b, double tolerance) {
    return Near(a.x, b.x, tolerance) && Near(a.y, b.y, tolerance) &&
           Near(a.width, b.width, tolerance) && Near(a.height, b.height, tolerance);
  };
  // The design system's ease between two opacities, whatever the time.
  auto fade = [&](double from, double to, double ms) {
    return from + (to - from) * ReferenceEase(ms / 120);
  };
  const double times[] = {6, 12, 24, 36, 60, 84, 108, 114};
  // Every card outside the spread fades to opacity-dimmed over 120 ms on the
  // ease curve, and back over the same when it gathers, interruptibly.
  e.Perform(Action::kStackSpread, 1000);
  CHECK(card(2, 1000).dimmed && card(2, 1000).dim == 1 && !card(1, 1000).dimmed);
  for (double ms : times)
    CHECK(Near(card(2, 1000 + ms).dim, fade(1, policy.dim_opacity, ms), 1e-9) &&
          Near(card(3, 1000 + ms).dim, card(2, 1000 + ms).dim, 1e-12) &&
          card(1, 1000 + ms).dim == 1);
  CHECK(card(2, 1120).dim == policy.dim_opacity && card(3, 1120).dim == policy.dim_opacity &&
        card(1, 1120).dim == 1 && !e.animating(1230));
  e.Perform(Action::kStackSpread, 2000);
  CHECK(!card(2, 2000).dimmed && card(2, 2000).dim == policy.dim_opacity);
  for (double ms : times)
    CHECK(Near(card(2, 2000 + ms).dim, fade(policy.dim_opacity, 1, ms), 1e-9));
  CHECK(card(2, 2120).dim == 1 && !card(2, 2120).dimmed);
  // Turned around mid-fade, the dim continues from the value and velocity it
  // shows and stays a valid opacity.
  e.Perform(Action::kStackSpread, 3000);
  const double before = card(3, 3059.9).dim, fading = card(3, 3060).dim;
  e.Perform(Action::kStackSpread, 3060);
  const double after = card(3, 3060.1).dim;
  CHECK(Near(card(3, 3060).dim, fading, 1e-12) && !card(3, 3060).dimmed);
  CHECK(std::abs((after - fading) - (fading - before)) <= .1 * std::abs(fading - before));
  CHECK(card(3, 3180).dim == 1);
  for (double ms = 0; ms <= 300; ms += 1)
    CHECK(card(3, 3000 + ms).dim >= 0 && card(3, 3000 + ms).dim <= 1);
  // Pull-out on Map: the ghost is the DragGhost card, directly under the
  // pointer with its title bar there, and follows it.
  e.Perform(Action::kStackSpread, 4000);
  const auto opened = e.Project(4300).stack_spread;
  CHECK(opened && opened->members.size() == 3);
  if (!opened || opened->members.size() != 3) return;
  const auto strips = opened->members;
  const Id pulled = strips[0].window;
  e.PointerDown(center(strips[0].bounds), 1, 1, 4300);
  e.PointerMove({900, 600}, 4310);
  const auto ghost = e.Project(4320).ghost;
  CHECK(ghost && *ghost == Bounds{820, 588, 160, 120} && e.Project(4320).ghost_window == pulled &&
        e.Project(4320).ghost_opacity == policy.ghost_opacity);
  if (!ghost) return;
  // It carries no outline over open canvas, which takes it without a target.
  CHECK(e.Project(4320).ghost_outline == 0 && e.Project(4440).ghost_outline == 0);
  e.PointerMove({880, 560}, 4330);
  CHECK(*e.Project(4330).ghost == Bounds{800, 548, 160, 120} && e.Project(4330).drop.valid);
  e.PointerMove({900, 600}, 4340);
  e.PointerUp({900, 600}, 1, 4340);
  CHECK(e.motion_plan().reason == MotionReason::kPullOut &&
        e.motion_plan().curve == MotionCurve::kSettlingSpring);
  // Map frames stay in the band, so the start is the ghost moved up inside it,
  // and the window carries on from there without a ghost of its own.
  const auto start = sample(4340, pulled);
  const auto* landed_card = WindowCard(e.layout(), pulled);
  CHECK(landed_card);
  CHECK(Near(start.x, ghost->x) && Near(start.width, ghost->width) &&
        landed_card && Near(start.bottom(), e.viewport().bottom() -
            MapCardInset(landed_card->bounds, e.viewport(), policy)));
  CHECK(std::none_of(e.motion_plan().tracks.begin(), e.motion_plan().tracks.end(),
                     [&](const auto& t) { return t.to.role == MotionRole::kDrag; }));
  CHECK(!e.Project(4340).ghost && e.Project(4340).ghost_window == 0);
  const Id added = WindowCard(e.layout(), pulled)->id;
  const auto landed = card(added, 4600).bounds;
  CHECK(added != 1 && sample(4560, pulled) == landed);
  // Its edges travel the design system's spring from the ghost to the card,
  // 80 DIP left of the pointer to the card centred on it.
  for (double ms : times)
    CHECK(Near(sample(4340 + ms, pulled).x,
               ghost->x + (landed.x - ghost->x) * ReferenceSpring(ms / 220), 1e-6) &&
          Near(sample(4340 + ms, pulled).width,
               ghost->width + (landed.width - ghost->width) * ReferenceSpring(ms / 220), 1e-6));
  CHECK(Near(sample(4340 + 0, pulled).x, ghost->x, 1e-6) &&
        Near(landed.x + landed.width / 2, 900, 1e-6));
  // Escape returns a pulled member to its tucked slot on the spring, while the
  // ghost fades over 120 ms on the ease.
  CHECK(e.PerformForWindow(2002, Action::kStackSpread, 5000));
  const auto spread = e.Project(5300).stack_spread;
  CHECK(spread && spread->members.size() == 2);
  if (!spread || spread->members.size() != 2) return;
  const auto rest = spread->members;
  e.PointerDown(center(rest[0].bounds), 1, 1, 5300);
  e.PointerMove({900, 400}, 5310);
  const auto flying = *e.Project(5320).ghost;
  e.Cancel(5320);
  CHECK(e.motion_plan().reason == MotionReason::kPullOut &&
        e.motion_plan().curve == MotionCurve::kSettlingSpring);
  const auto back = std::find_if(e.motion_plan().tracks.begin(), e.motion_plan().tracks.end(),
                                 [&](const auto& t) { return t.to.role == MotionRole::kDrag; });
  CHECK(back != e.motion_plan().tracks.end());
  if (back == e.motion_plan().tracks.end()) return;
  const auto tucked = TuckedPlace(card(1, 5600).bounds, 1, Mode::kMap, e.viewport(), policy);
  CHECK(back->to.opacity == 0 && back->to.bounds == tucked && back->opacity_ms == policy.motion_fast_ms &&
        back->from.opacity == policy.ghost_opacity);
  for (double ms : times) {
    const auto shown = e.Present(5320 + ms);
    const auto ghost_sample = std::find_if(shown.samples.begin(), shown.samples.end(),
                                           [](const auto& s) { return s.role == MotionRole::kDrag; });
    CHECK(ghost_sample != shown.samples.end());
    if (ghost_sample == shown.samples.end()) continue;
    const double progress = ReferenceSpring(ms / 220);
    CHECK(same(ghost_sample->bounds,
               {flying.x + (tucked.x - flying.x) * progress, flying.y + (tucked.y - flying.y) * progress,
                flying.width + (tucked.width - flying.width) * progress,
                flying.height + (tucked.height - flying.height) * progress}, 1e-6));
    CHECK(Near(ghost_sample->opacity, fade(policy.ghost_opacity, 0, ms), 1e-9));
    CHECK(e.Project(5320 + ms).ghost && Near(e.Project(5320 + ms).ghost_opacity, ghost_sample->opacity, 1e-12));
  }
  CHECK(!e.Project(5320 + 220).ghost && !e.animating(5320 + 220));
  // Stack onto, on Map: the target's next edge fades in over 120 ms on the
  // ease while the card hovers its title bar, and on release the card springs
  // from where it floats into the target's top slot.
  const auto title = card(2, 6000).hits.title;
  e.PointerDown({title.x + 10, title.y + 10}, 1, 1, 6000);
  const auto target = card(3, 6000).bounds;
  e.PointerMove(center(card(3, 6000).hits.title), 6010);
  auto view = e.Project(6010);
  CHECK(view.drop.zone == DropZone::kStack && view.drop.card == 3 && view.drop_reveal == 0);
  CHECK(view.drop_edge == PlaceStackCue(target, 2, Mode::kMap, e.viewport(), policy).edge_bounds[0]);
  for (double ms : times)
    CHECK(Near(e.Project(6010 + ms).drop_reveal, fade(0, 1, ms), 1e-9));
  CHECK(e.Project(6130).drop_reveal == 1 && e.Project(6500).drop_edge == view.drop_edge);
  const auto floating = sample(6139, 1001);
  e.PointerUp(center(card(3, 6000).hits.title), 1, 6140);
  CHECK(FindCard(e.layout(), 3)->windows == std::vector<Id>({1002, 1001}));
  CHECK(e.motion_plan().reason == MotionReason::kStack &&
        e.motion_plan().curve == MotionCurve::kSettlingSpring);
  CHECK(same(sample(6140, 1001), floating, 1e-6) && sample(6360, 1001) == card(3, 6400).bounds);
  CHECK(e.Project(6140).drop_reveal == 0 && e.Project(6140).drop_edge == Bounds{});
  for (double ms : times)
    CHECK(Near(sample(6140 + ms, 1001).x,
               floating.x + (card(3, 6400).bounds.x - floating.x) * ReferenceSpring(ms / 220), 1e-6));
  const auto under = std::find_if(e.motion_plan().tracks.begin(), e.motion_plan().tracks.end(),
                                  [](const auto& t) { return t.to.window == 1002; });
  CHECK(under != e.motion_plan().tracks.end() && under->to.role == MotionRole::kOutgoing &&
        under->to.opacity == 0);
  // Reduced motion: every motion and fade jumps to its end, opacity included.
  e.Perform(Action::kToggleMotion, 7000);
  CHECK(e.PerformForWindow(1001, Action::kStackSpread, 7000));
  CHECK(e.stack_spread_open() && card(1, 7000).dim == policy.dim_opacity && !e.animating(7000));
  e.Perform(Action::kStackSpread, 7010);
  CHECK(card(1, 7010).dim == 1 && !e.Project(7010).stack_spread);
  const auto hover = card(added, 7100).hits.title;
  e.PointerDown({hover.x + 10, hover.y + 10}, 1, 1, 7100);
  e.PointerMove(center(card(3, 7100).hits.title), 7110);
  CHECK(e.Project(7110).drop_reveal == 1 && e.Project(7110).drop_opacity == 1);
  e.PointerUp(center(card(3, 7100).hits.title), 1, 7120);
  CHECK(!e.animating(7120) && FindCard(e.layout(), 3)->windows.size() == 3);
}
// Three Multitask panes in a 1200 x 700 host: pane 1 on the left, 2 and 3
// beside it, 588, 290 and 290 DIP wide between 8 DIP gutters and insets.
CanvasEngine ThreePanes(const Policy& policy, std::vector<Id> stack = {102, 103}) {
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {101}},
             {2, {710, 60, 640, 830}, std::move(stack)},
             {3, {1420, 60, 640, 830}, {104}}};
  l.active = 1;
  l.mode = Mode::kMultitask;
  l.next_id = 20;
  l.tree = Tile{10, 0, Axis::kAcross, .5,
                {{11, 1, Axis::kAcross, .5, {}},
                 {12, 0, Axis::kAcross, .5,
                  {{13, 2, Axis::kAcross, .5, {}}, {14, 3, Axis::kAcross, .5, {}}}}}};
  CanvasEngine e(l, policy);
  e.SetViewport({0, 0, 1200, 700}, 0);
  return e;
}
const PresentedCard* ShownCard(const Presentation& view, Id card) {
  for (const auto& c : view.cards)
    if (c.card == card && !c.retiring) return &c;
  return nullptr;
}
// Approved November 3, 2026 (the DragGhost and DropTarget cards): every dragged
// window is the same 160 x 120 ghost at 90% with its title bar under the
// pointer, and it gains the selection outline over a target that takes it over
// 120 ms on the ease curve; the drop target appears over 120 ms and moves
// between targets over 120 ms, on the ease, from where it is shown.
void TheDragGhostAndDropTargetFollowTheCards() {
  Policy policy;
  auto e = ThreePanes(policy);
  const Bounds pane2{604, 8, 290, 684}, pane3{902, 8, 290, 684};
  auto fade = [](double from, double to, double ms) {
    return from + (to - from) * ReferenceEase(ms / 120);
  };
  const double times[] = {6, 12, 24, 36, 60, 84, 108, 114};
  // Pressed on pane 1's title bar and moved over pane 1 itself: a ghost, and
  // no target.
  e.PointerDown({18, 23}, 1, 1, 1000);
  e.PointerMove({300, 200}, 1010);
  auto view = e.Project(1010);
  CHECK(view.ghost && *view.ghost == Bounds{220, 188, 160, 120} && view.ghost_opacity == .9);
  CHECK(view.ghost_window == 101);
  CHECK(view.drop.card == 0 && view.drop.highlight == Bounds{} && view.drop_opacity == 0 &&
        view.ghost_outline == 0);
  // The windows it leaves alone dim; the source and the target do not.
  CHECK(ShownCard(view, 1) && !ShownCard(view, 1)->dimmed && ShownCard(view, 2)->dimmed &&
        ShownCard(view, 3)->dimmed);
  // Over pane 2's centre, a swap target appears: its box fades in where it is,
  // and the ghost's outline fades in with it.
  e.PointerMove({749, 350}, 1100);
  view = e.Project(1100);
  CHECK(view.drop.card == 2 && view.drop.zone == DropZone::kCenter && view.drop.valid &&
        view.drop.highlight == pane2 && view.drop_opacity == 0 && view.ghost_outline == 0);
  CHECK(*view.ghost == Bounds{669, 338, 160, 120});
  CHECK(!ShownCard(view, 2)->dimmed && ShownCard(view, 3)->dimmed);
  for (double ms : times) {
    const auto shown = e.Project(1100 + ms);
    CHECK(shown.drop.highlight == pane2 && Near(shown.drop_opacity, fade(0, 1, ms), 1e-9) &&
          Near(shown.ghost_outline, fade(0, 1, ms), 1e-9) && shown.ghost_opacity == .9);
  }
  CHECK(e.Project(1220).drop_opacity == 1 && e.Project(1220).ghost_outline == 1);
  // Moved on to pane 3, the box slides from pane 2's place to pane 3's over
  // 120 ms on the ease, staying fully visible; the target itself is reported
  // at once.
  e.PointerMove({1047, 350}, 2000);
  view = e.Project(2000);
  CHECK(view.drop.card == 3 && view.drop.zone == DropZone::kCenter && view.drop.valid &&
        view.drop.highlight == pane2 && view.drop_opacity == 1 && view.ghost_outline == 1);
  for (double ms : times) {
    const auto shown = e.Project(2000 + ms);
    const double progress = ReferenceEase(ms / 120);
    CHECK(Near(shown.drop.highlight.x, pane2.x + (pane3.x - pane2.x) * progress, 1e-9) &&
          Near(shown.drop.highlight.width, pane2.width, 1e-9) &&
          Near(shown.drop.highlight.y, pane2.y, 1e-9) && shown.drop_opacity == 1 &&
          shown.drop.card == 3);
  }
  CHECK(e.Project(2120).drop.highlight == pane3 && e.Project(2300).drop.highlight == pane3);
  // Sent back and then turned round mid-slide, the box continues from where it
  // is shown with the velocity it has, and arrives inside 120 ms.
  e.PointerMove({749, 350}, 3000);
  const double a = e.Project(3059.9).drop.highlight.x, b = e.Project(3060).drop.highlight.x;
  e.PointerMove({1047, 350}, 3060);
  const double c = e.Project(3060.1).drop.highlight.x;
  CHECK(Near(e.Project(3060).drop.highlight.x, b, 1e-9) && b > pane2.x && b < pane3.x);
  CHECK(std::abs((c - b) - (b - a)) <= .15 * std::abs(b - a));
  CHECK(e.Project(3180).drop.highlight == pane3 && e.Project(3180).drop.card == 3);
  for (double ms = 0; ms <= 120; ms += 1) {
    const auto x = e.Project(3060 + ms).drop.highlight;
    CHECK(x.x >= pane2.x - 1e-9 && x.x <= pane3.x + 1e-9 && x.width == pane2.width);
  }
  // Over the source, nothing takes the window: the box goes at once, and the
  // outline fades out over 120 ms.
  e.PointerMove({300, 200}, 5000);
  view = e.Project(5000);
  CHECK(view.drop.card == 0 && view.drop.highlight == Bounds{} && view.drop_opacity == 0);
  for (double ms : times)
    CHECK(Near(e.Project(5000 + ms).ghost_outline, fade(1, 0, ms), 1e-9));
  // A target that comes back appears where it is, with a fade of its own and
  // no slide from the last one.
  e.PointerMove({1047, 350}, 6000);
  CHECK(e.Project(6000).drop.highlight == pane3 && e.Project(6000).drop_opacity == 0);
  for (double ms : times) {
    const auto shown = e.Project(6000 + ms);
    CHECK(shown.drop.highlight == pane3 && Near(shown.drop_opacity, fade(0, 1, ms), 1e-9));
  }
  // Escape puts the drag away: nothing remains of the target or the outline.
  e.Cancel(7000);
  view = e.Project(7000);
  CHECK(view.drop.card == 0 && view.drop_opacity == 0 && view.drop.highlight == Bounds{});
  CHECK(view.ghost && view.ghost_window == 101);
  const auto settled = e.Project(7300);
  CHECK(!settled.ghost && settled.ghost_window == 0);
  // A title-band drop detaches just the top, so the source previews its next
  // member. An edge or center drop carries the whole stack and keeps its top.
  auto stack = ThreePanes(policy);
  stack.PointerDown({640, 23}, 1, 1, 1000);
  stack.PointerMove({300, 30}, 1010);
  const auto stacked = stack.Project(1010);
  CHECK(stacked.ghost && stacked.ghost_window == 103);
  CHECK(ShownCard(stacked, 2) && ShownCard(stacked, 2)->window == 102);
  stack.PointerMove({300, 200}, 1020);
  CHECK(ShownCard(stack.Project(1020), 2) &&
        ShownCard(stack.Project(1020), 2)->window == 103);
  // Reduced motion shows the target and the outline at once, and slides
  // nothing.
  Policy still;
  still.reduced_motion = true;
  auto r = ThreePanes(still);
  r.PointerDown({18, 23}, 1, 1, 1000);
  r.PointerMove({749, 350}, 1100);
  CHECK(r.Project(1100).drop_opacity == 1 && r.Project(1100).ghost_outline == 1 &&
        r.Project(1100).drop.highlight == pane2);
  r.PointerMove({1047, 350}, 1200);
  CHECK(r.Project(1200).drop.highlight == pane3 && !r.animating(1200));

  // Retarget from a left split to a right split on the same pane. The seam
  // changes sides, so insetting the raw animated box would jump by 4 DIP.
  auto splits = ThreePanes(policy);
  splits.PointerDown({930, 23}, 1, 1, 1000);
  splits.PointerMove({68, 350}, 1100);
  const auto left = splits.Project(1220);
  CHECK(left.drop.zone == DropZone::kLeft && left.drop.valid &&
        left.drop_target_box == Bounds{12, 12, 290, 676});
  splits.PointerMove({536, 350}, 1300);
  const auto turn = splits.Project(1300);
  CHECK(turn.drop.zone == DropZone::kRight && turn.drop.valid &&
        turn.drop_target_box == left.drop_target_box && turn.drop_opacity == 1);
  const Bounds right_box{302, 12, 290, 676};
  for (double ms : times) {
    const auto shown = splits.Project(1300 + ms);
    CHECK(Near(shown.drop_target_box.x, fade(12, 302, ms), 1e-9) &&
          shown.drop_target_box.width == right_box.width &&
          shown.drop_target_box.height == right_box.height);
  }
  CHECK(splits.Project(1420).drop_target_box == right_box);
  splits.Cancel(1500);
  CHECK(splits.Project(1500).drop_target_box == Bounds{});
}
void MarqueeProposesAndCommitsTheSameWorkingSet() {
  const Bounds host{0, 0, 1200, 800};
  const auto engine = [&](const Policy& policy) {
    Layout map;
    map.mode = Mode::kMap;
    map.cards = {{1, {200, 300, 640, 700}, {101}},
                 {2, {1080, 300, 640, 700}, {102}},
                 {3, {2200, 300, 640, 700}, {103}}};
    map.active = 1;
    map.next_id = 20;
    CanvasEngine result(map, policy);
    result.SetViewport(host, 0);
    return result;
  };
  const Point start{1, 1};
  const auto pick_end = [](const CanvasEngine& canvas, Id card) {
    const auto projected = canvas.Project(0);
    const auto bounds = ShownCard(projected, card)->bounds;
    return Point{bounds.right() + 2, bounds.bottom() + 2};
  };

  Policy policy;
  auto canvas = engine(policy);
  const Point first = pick_end(canvas, 1), both = pick_end(canvas, 2);
  canvas.PointerDown(start, 1, 1, 1000);
  canvas.PointerMove({21, 21}, 1010);
  const auto empty = canvas.Project(1010);
  CHECK(empty.selection_proposal &&
        empty.selection_proposal->outcome == SelectionOutcome::kNone &&
        empty.selection_proposal->count == 0 && empty.selection_preview.empty());

  canvas.PointerMove(first, 1100);
  const auto focus = canvas.Project(1100);
  CHECK(focus.selection_proposal &&
        focus.selection_proposal->outcome == SelectionOutcome::kFocus &&
        focus.selection_proposal->count == 1 && focus.selection_proposal->focus_window == 101 &&
        Near(focus.selection_proposal->aspect, 1.5, 1e-9));
  CHECK(focus.selection_preview.size() == 1);
  const auto full = focus.selection_preview.front().bounds;
  canvas.PointerMove(both, 1200);
  const auto tile = canvas.Project(1200);
  CHECK(tile.selection_proposal &&
        tile.selection_proposal->outcome == SelectionOutcome::kTile &&
        tile.selection_proposal->count == 2 && tile.selection_proposal->focus_window == 0);
  CHECK(tile.selection_preview.size() == 2 && tile.selection_preview.front().bounds == full);
  const auto moving = canvas.Project(1260).selection_preview.front().bounds;
  const auto settled = canvas.Project(1420).selection_preview.front().bounds;
  CHECK(settled.width < moving.width && moving.width < full.width);

  canvas.PointerUp(both, 1, 1440);
  CHECK(canvas.layout().mode == Mode::kMultitask && !canvas.Project(1440).selection_proposal);
  const auto& release = canvas.motion_plan();
  CHECK(release.reason == MotionReason::kSelection &&
        release.curve == MotionCurve::kSettlingSpring);
  CHECK(std::ranges::any_of(release.tracks, [&](const auto& track) {
    return track.to.role == MotionRole::kOutgoing && track.to.window == 103 &&
           track.opacity_ms == policy.motion_fast_ms;
  }));
  canvas.Perform(Action::kMap, 1800);
  CHECK(canvas.motion_plan().curve == MotionCurve::kSettlingSpring);
  CHECK(std::ranges::any_of(canvas.motion_plan().tracks, [&](const auto& track) {
    return track.to.window == 103 && track.from.opacity == 0 &&
           track.opacity_ms == policy.motion_fast_ms;
  }));

  Policy reduced;
  reduced.reduced_motion = true;
  auto still = engine(reduced);
  still.PointerDown(start, 1, 1, 1000);
  still.PointerMove(first, 1100);
  still.PointerMove(both, 1200);
  CHECK(still.Project(1200).selection_preview.front().bounds == settled);
  CHECK(!still.animating(1200));
  still.Cancel(1300);
  CHECK(!still.Project(1300).selection_proposal);

  Policy constrained;
  constrained.min_width = 900;
  constrained.min_height = 450;
  auto blocked = engine(constrained);
  blocked.PointerDown(start, 1, 1, 1000);
  blocked.PointerMove(both, 1200);
  const auto warning = blocked.Project(1200);
  CHECK(warning.selection_proposal &&
        warning.selection_proposal->outcome == SelectionOutcome::kTooMany &&
        warning.selection_proposal->count == 2 && warning.selection_preview.empty());
  blocked.PointerUp(both, 1, 1300);
  CHECK(blocked.layout().mode == Mode::kMap && !blocked.Project(1300).selection_proposal);
}
// Approved November 3, 2026 (the Divider card): after a release, a key or a
// double-click the panes settle into place on the spring curve over 220 ms,
// sampled on the plan's curve and never with either pane under its minimum,
// however far the spring would take the divider past a limit.
void ADividerSettlesOnTheSpringAndKeepsBothPanesAtTheirMinimums() {
  Policy policy;
  const Bounds host{0, 0, 1000, 700};
  CanvasEngine e(Working(host, policy), policy);
  e.SetViewport(host, 0);
  CHECK(e.layout().mode == Mode::kMultitask && e.layout().tree && !e.layout().tree->leaf());
  if (!e.layout().tree || e.layout().tree->leaf()) return;
  const Id node = e.layout().tree->id;
  const Id first = e.layout().tree->children[0].card, second = e.layout().tree->children[1].card;
  auto width = [&](CanvasEngine& engine, Id card, double now) {
    const auto frame = engine.Present(now);
    const auto* shown = Pane(frame, card);
    CHECK(shown);
    return shown ? shown->bounds.width : 0.0;
  };
  // 976 DIP of pane between the insets and the gutter, split evenly.
  CHECK(width(e, first, 0) == 488 && width(e, second, 0) == 488);
  const auto split = MeasureSplit(*e.layout().tree, node, e.viewport(), policy);
  CHECK(split && split->lo == 180 && split->hi == 796);
  if (!split) return;
  // A key held past the limit settles the leading pane on the spring, which
  // would carry it 16 DIP beyond it: the trailing pane stays at 180.
  CHECK(e.MoveDividerByKeyboard(node, 10000, 1000));
  CHECK(e.motion_plan().reason == MotionReason::kSettle &&
        e.motion_plan().curve == MotionCurve::kSettlingSpring &&
        e.motion_plan().constraint == MotionConstraint::kPartition);
  double most = 0;
  for (double ms = 0; ms <= 230; ms += 1) {
    const double lead = width(e, first, 1000 + ms), trail = width(e, second, 1000 + ms);
    CHECK(lead >= 180 && trail >= 180 && Near(lead + trail + 8, 984, 1e-6));
    most = std::max(most, lead);
    // Until the spring would pass the limit, the leading pane is on the
    // design system's curve between its two places (to the nearest pixel).
    const double progress = ReferenceSpring(ms / 220);
    if (ms < 220 && 488 + 308 * progress <= 796)
      CHECK(Near(lead, 488 + 308 * progress, .5 + 1e-9));
  }
  CHECK(488 + 308 * ReferenceSpring(132 / 220.0) > 796 && width(e, first, 1132) == 796);
  CHECK(most == 796 && width(e, first, 1220) == 796 && width(e, second, 1220) == 180);
  // A double-click evens the panes out on the same spring, which carries them
  // a little past even before it settles.
  CHECK(e.PointerDown({808, 300}, 1, 1, 2000));
  e.PointerUp({808, 300}, 1, 2010);
  CHECK(e.PointerDown({808, 300}, 1, 2, 2060));
  CHECK(e.motion_plan().curve == MotionCurve::kSettlingSpring &&
        e.motion_plan().reason == MotionReason::kSettle);
  for (double ms : {11.0, 44.0, 88.0, 132.0, 176.0, 209.0})
    CHECK(Near(width(e, first, 2060 + ms), 796 - 308 * ReferenceSpring(ms / 220), .5 + 1e-9));
  CHECK(width(e, first, 2280) == 488);
  // A dragged divider released off the grid settles on it the same way.
  e.PointerDown({500, 300}, 1, 1, 3000);
  e.PointerMove({560, 300}, 3010);
  e.PointerUp({560, 300}, 1, 3020);
  CHECK(e.motion_plan().reason == MotionReason::kSettle &&
        e.motion_plan().curve == MotionCurve::kSettlingSpring);
}
// A divider settle interrupted keeps moving as it was: the ratio of the plan
// that interrupts it carries the velocity it showed, and a split whose ratio
// holds still while its panes move is moving all the same.
void InterruptedDividersCarryTheirVelocity() {
  const Bounds viewport{0, 0, 1000, 700};
  Policy policy;
  const auto layout = Working(viewport, policy);
  CHECK(layout.tree && !layout.tree->leaf());
  if (!layout.tree || layout.tree->leaf()) return;
  auto presented = StaticMotionFrame(layout, viewport, policy, 0);
  auto find = [&](Id card) {
    return std::find_if(presented.samples.begin(), presented.samples.end(),
                        [&](const auto& s) { return s.card == card && s.role == MotionRole::kPane; });
  };
  const auto first = find(layout.tree->children[0].card), second = find(layout.tree->children[1].card);
  CHECK(first != presented.samples.end() && second != presented.samples.end());
  if (first == presented.samples.end() || second == presented.samples.end()) return;
  auto target = layout;
  target.tree->ratio = .6;
  // At rest the ratio starts from rest.
  auto plan = BuildMotionPlan(layout, presented, target, viewport, policy, MotionReason::kSettle, 1, 0);
  CHECK(plan.splits.size() == 1 && !plan.splits.front().ratio.moving &&
        plan.splits.front().ratio.velocity == 0 && plan.curve == MotionCurve::kSettlingSpring);
  if (plan.splits.size() != 1) return;
  // Moving panes whose ratio is momentarily constant: the leading pane widens
  // at 10 DIP/s while the whole grows at the same share.
  first->bounds = {8, 8, 400, 684};
  second->bounds = {416, 8, 576, 684};
  first->velocity = {0, 0, 10, 0};
  second->velocity = {10, 0, 14.4, 0};
  plan = BuildMotionPlan(layout, presented, target, viewport, policy, MotionReason::kSettle, 2, 0);
  CHECK(plan.splits.size() == 1);
  if (plan.splits.size() != 1) return;
  const auto ratio = plan.splits.front().ratio;
  CHECK(Near(ratio.velocity, 0, 1e-9) && ratio.moving);
  // It leaves as it was going, not at the spring's own initial speed.
  auto restart = ratio;
  restart.moving = false;
  restart.velocity = 0;
  const double distance = ratio.to - ratio.from;
  CHECK(std::abs(SampleScalar(ratio, 1, plan.duration_ms, plan.curve).value - ratio.from) < 2e-3 * distance);
  CHECK(std::abs(SampleScalar(restart, 1, plan.duration_ms, plan.curve).value - ratio.from) > 1e-2 * distance);
  // A settle that another input interrupts carries on from where it is shown,
  // at the speed it had.
  CanvasEngine e(layout, policy);
  e.SetViewport(viewport, 0);
  const Id node = layout.tree->id, lead = layout.tree->children[0].card;
  auto velocity = [&](double now) {
    const auto frame = e.Present(now);
    const auto* shown = Pane(frame, lead);
    return shown ? shown->velocity.width : 0.0;
  };
  CHECK(e.MoveDividerByKeyboard(node, 240, 1000));
  const double shown = velocity(1079.99);
  CHECK(shown > 0);
  e.Perform(Action::kUndo, 1080);
  CHECK(e.motion_plan().reason == MotionReason::kUndo && e.motion_plan().splits.size() == 1);
  if (e.motion_plan().splits.size() != 1) return;
  const auto& undo = e.motion_plan().splits.front().ratio;
  CHECK(undo.moving && Near(undo.velocity * 976, shown, .01 * shown + .5));
  CHECK(Near(velocity(1080.5), shown, .15 * shown + 1));
  const auto frame = e.Present(1300);
  CHECK(Pane(frame, lead) && Pane(frame, lead)->bounds.width == 488);
}
// Split and swap commits move on the spring as stack-onto does, a dropped ghost
// flying to its pane while it fades over 120 ms on the ease; a window stacked
// onto a pane carries the panes' edges with it.
void SplitAndSwapCommitsMoveOnTheSpring() {
  Policy policy;
  const Bounds host{0, 0, 1200, 700};
  const double times[] = {11, 44, 88, 110, 132, 176, 209};
  // The ghost sampled `ms` into the plan: it travels the spring from where it
  // was dropped to its pane and fades over the ease, whatever kind of plan.
  auto flies = [&](CanvasEngine& engine, double start) {
    const auto& plan = engine.motion_plan();
    const auto flight = std::find_if(plan.tracks.begin(), plan.tracks.end(),
                                     [](const auto& t) { return t.to.role == MotionRole::kDrag; });
    CHECK(flight != plan.tracks.end());
    if (flight == plan.tracks.end()) return;
    CHECK(flight->opacity_ms == policy.motion_fast_ms && flight->from.opacity == policy.ghost_opacity &&
          flight->to.opacity == 0 && flight->from.bounds.width == 160 && flight->from.bounds.height == 120);
    for (double ms : times) {
      const auto frame = engine.Present(start + ms);
      const auto shown = std::find_if(frame.samples.begin(), frame.samples.end(),
                                      [](const auto& s) { return s.role == MotionRole::kDrag; });
      CHECK(shown != frame.samples.end());
      if (shown == frame.samples.end()) continue;
      const double progress = ReferenceSpring(ms / 220), from = flight->from.bounds.x,
                   to = flight->to.bounds.x;
      CHECK(Near(shown->bounds.x, from + (to - from) * progress, 1e-6) &&
            Near(shown->bounds.y, flight->from.bounds.y + (flight->to.bounds.y - flight->from.bounds.y) * progress,
                 1e-6));
      CHECK(Near(shown->opacity, policy.ghost_opacity * (1 - ReferenceEase(ms / 120)), 1e-9));
    }
  };
  // A centre swap.
  auto e = ThreePanes(policy);
  e.PointerDown({18, 23}, 1, 1, 1000);
  e.PointerMove({1047, 350}, 1100);
  e.PointerUp({1047, 350}, 1, 1100);
  CHECK(e.motion_plan().reason == MotionReason::kSwap &&
        e.motion_plan().curve == MotionCurve::kSettlingSpring);
  flies(e, 1100);
  // A split of pane 3 by pane 1, along its bottom edge: the panes reflow, so
  // they crossfade where they are and never pass through each other.
  auto s = ThreePanes(policy);
  s.PointerDown({18, 23}, 1, 1, 2000);
  s.PointerMove({1047, 680}, 2100);
  const auto ghost = s.Project(2100).ghost;
  CHECK(ghost && *ghost == Bounds{967, 668, 160, 120} && s.Project(2100).drop.zone == DropZone::kBottom);
  s.PointerUp({1047, 680}, 1, 2100);
  CHECK(s.motion_plan().reason == MotionReason::kSplit &&
        s.motion_plan().curve == MotionCurve::kSettlingSpring &&
        s.motion_plan().constraint == MotionConstraint::kCrossfade);
  flies(s, 2100);
  CHECK(s.Present(2100).samples.size() == 4);
  // Stacked onto a pane, a window leaves its own pane by the shared edges,
  // which spring about their places with every pane covering the working area
  // and keeping its minimum.
  auto t = ThreePanes(policy);
  t.PointerDown({18, 23}, 1, 1, 3000);
  t.PointerMove({749, 30}, 3100);
  CHECK(t.Project(3100).drop.zone == DropZone::kStack && t.Project(3100).drop.card == 2);
  t.PointerUp({749, 30}, 1, 3100);
  const auto& plan = t.motion_plan();
  CHECK(plan.reason == MotionReason::kStack && plan.curve == MotionCurve::kSettlingSpring &&
        plan.constraint == MotionConstraint::kPartition && !plan.splits.empty());
  flies(t, 3100);
  for (double ms = 0; ms <= 230; ms += 2.5) {
    const auto frame = t.Present(3100 + ms);
    Cover(frame, host, MultitaskSpacing(policy));
    CHECK(ValidatePresentedFrame(plan, frame));
    for (const auto& sample : frame.samples)
      if (sample.role == MotionRole::kPane && sample.card != 1)
        CHECK(sample.bounds.width >= 180 - 1e-6 && sample.bounds.height >= 120 - 1e-6);
  }
}
// The Stack card shows a spread's member faces as sheets while tucked and fades
// each face in over 120 ms on the ease as the spread opens; gathering hides
// them at once.
void MemberFacesFadeInAsASpreadOpens() {
  Policy policy;
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {1000, 2001, 2002}}, {2, {710, 60, 640, 830}, {1001}}};
  l.active = 1;
  CanvasEngine e(l, policy);
  e.SetViewport({0, 0, 1000, 700}, 0);
  auto face = [&](double now, std::size_t i) {
    const auto view = e.Project(now).stack_spread;
    CHECK(view && i < view->members.size());
    return view && i < view->members.size() ? view->members[i].face : -1.0;
  };
  const double times[] = {6, 12, 24, 36, 60, 84, 108, 114};
  e.Perform(Action::kStackSpread, 1000);
  CHECK(face(1000, 0) == 0 && face(1000, 1) == 0 && face(1000, 2) == 1);
  for (double ms : times)
    CHECK(Near(face(1000 + ms, 0), ReferenceEase(ms / 120), 1e-9) &&
          Near(face(1000 + ms, 1), ReferenceEase(ms / 120), 1e-9) && face(1000 + ms, 2) == 1);
  CHECK(face(1120, 0) == 1 && face(1120, 1) == 1 && face(1300, 0) == 1);
  // Gathered, the members behind are sheets at once; the top keeps its face.
  e.Perform(Action::kStackSpread, 2000);
  CHECK(face(2000, 0) == 0 && face(2000, 1) == 0 && face(2000, 2) == 1);
  CHECK(face(2060, 0) == 0 && face(2060, 2) == 1);
  // Opened again before the gather has ended, they start from sheets again.
  e.Perform(Action::kStackSpread, 2100);
  CHECK(face(2100, 0) == 0);
  for (double ms : times) CHECK(Near(face(2100 + ms, 1), ReferenceEase(ms / 120), 1e-9));
  // Gathered mid-fade, they go at once, and a new opening starts from nothing.
  e.Perform(Action::kStackSpread, 2300);
  e.Perform(Action::kStackSpread, 2400);
  CHECK(face(2430, 0) > 0 && face(2430, 0) < 1);
  e.Perform(Action::kStackSpread, 2460);
  CHECK(face(2460, 0) == 0 && face(2460, 1) == 0 && face(2460, 2) == 1);
  e.Perform(Action::kStackSpread, 2500);
  CHECK(face(2500, 0) == 0 && face(2530, 0) > 0 && face(2530, 0) < 1);
  // Reduced motion settles an open spread in place, even mid-fade.
  e.Perform(Action::kToggleMotion, 2530);
  CHECK(e.stack_spread_open() && !e.animating(2530));
  CHECK(face(2530, 0) == 1 && face(2530, 1) == 1 && face(2530, 2) == 1);
}
// The cards dim what a gesture leaves alone: the Divider's panes it does not
// move, the DropTarget's panes that are neither the dragged window nor its
// target, and the Marquee's cards outside the pick. Each fades over 120 ms on
// the ease and back when the gesture ends.
void DimmingFollowsTheGestureThatLeavesWindowsAlone() {
  Policy policy;
  auto fade = [](double from, double to, double ms) {
    return from + (to - from) * ReferenceEase(ms / 120);
  };
  const double times[] = {6, 12, 24, 36, 60, 84, 108, 114};
  // The divider between panes 2 and 3 leaves pane 1 alone; the one between
  // pane 1 and the rest moves every pane.
  auto e = ThreePanes(policy);
  auto dim = [&](double now, Id id) {
    const auto view = e.Project(now);
    const auto* shown = ShownCard(view, id);
    CHECK(shown);
    return shown ? shown->dim : -1.0;
  };
  auto dimmed = [&](double now, Id id) {
    const auto view = e.Project(now);
    const auto* shown = ShownCard(view, id);
    return shown && shown->dimmed;
  };
  CHECK(e.PointerDown({898, 300}, 1, 1, 1000));
  CHECK(!dimmed(1000, 1));
  e.PointerMove({910, 300}, 1010);
  CHECK(dimmed(1010, 1) && !dimmed(1010, 2) && !dimmed(1010, 3));
  for (double ms : times)
    CHECK(Near(dim(1010 + ms, 1), fade(1, policy.dim_opacity, ms), 1e-9) &&
          dim(1010 + ms, 2) == 1 && dim(1010 + ms, 3) == 1);
  CHECK(dim(1200, 1) == policy.dim_opacity);
  e.PointerUp({910, 300}, 1, 1300);
  CHECK(!dimmed(1300, 1));
  for (double ms : times) CHECK(Near(dim(1300 + ms, 1), fade(policy.dim_opacity, 1, ms), 1e-9));
  e.Cancel(2000);
  CHECK(e.PointerDown({600, 300}, 1, 1, 3000));
  e.PointerMove({620, 300}, 3010);
  CHECK(!dimmed(3010, 1) && !dimmed(3010, 2) && !dimmed(3010, 3));
  CHECK(dim(3200, 1) == 1 && dim(3200, 2) == 1 && dim(3200, 3) == 1);
  e.Cancel(3300);
  // A title drag dims every window but its own and the target's.
  auto d = ThreePanes(policy);
  auto pane_dim = [&](double now, Id id) {
    const auto view = d.Project(now);
    const auto* shown = ShownCard(view, id);
    CHECK(shown);
    return shown ? shown->dim : -1.0;
  };
  d.PointerDown({18, 23}, 1, 1, 4000);
  d.PointerMove({749, 350}, 4010);
  auto view = d.Project(4010);
  CHECK(!ShownCard(view, 1)->dimmed && !ShownCard(view, 2)->dimmed && ShownCard(view, 3)->dimmed);
  CHECK(pane_dim(4200, 1) == 1 && pane_dim(4200, 2) == 1 && pane_dim(4200, 3) == policy.dim_opacity);
  d.PointerMove({1047, 350}, 4300);
  view = d.Project(4300);
  CHECK(!ShownCard(view, 1)->dimmed && ShownCard(view, 2)->dimmed && !ShownCard(view, 3)->dimmed);
  CHECK(pane_dim(4500, 2) == policy.dim_opacity && pane_dim(4500, 3) == 1);
  d.Cancel(4600);
  CHECK(!ShownCard(d.Project(4600), 2)->dimmed);
  // On Map a pick (a primary drag on empty canvas) leaves every card outside
  // it dim, all of them when it holds none.
  Layout map;
  map.cards = {{1, {0, 60, 640, 830}, {101}}, {2, {710, 60, 640, 830}, {102}},
               {3, {1420, 60, 640, 830}, {103}}};
  map.active = 1;
  CanvasEngine m(map, policy);
  m.SetViewport({0, 0, 1000, 700}, 0);
  auto pick_dim = [&](double now, Id id) {
    const auto view = m.Project(now);
    const auto* shown = ShownCard(view, id);
    CHECK(shown);
    return shown ? shown->dim : -1.0;
  };
  m.PointerDown({5, 330}, 1, 1, 5000);
  m.PointerMove({200, 120}, 5010);
  CHECK(m.gesture().selection == std::vector<Id>({1, 2}));
  CHECK(!ShownCard(m.Project(5010), 1)->dimmed && !ShownCard(m.Project(5010), 2)->dimmed &&
        ShownCard(m.Project(5010), 3)->dimmed);
  for (double ms : times)
    CHECK(Near(pick_dim(5010 + ms, 3), fade(1, policy.dim_opacity, ms), 1e-9) &&
          pick_dim(5010 + ms, 1) == 1);
  m.PointerMove({700, 330}, 5300);
  CHECK(m.gesture().selection.empty() && ShownCard(m.Project(5300), 1)->dimmed &&
        ShownCard(m.Project(5300), 2)->dimmed);
  m.Cancel(5400);
  CHECK(!ShownCard(m.Project(5400), 1)->dimmed);
  CHECK(pick_dim(5400, 1) < 1);
  CHECK(pick_dim(5400 + 120, 1) == 1 && pick_dim(5400 + 120, 3) == 1);
}
// The springing track of a window crossing Map stays out of the per-frame
// repair of its neighbours: a window that overshoots into a neighbour on its
// spring does not push it.
void AWindowSpringingAcrossMapDoesNotPushItsNeighbours() {
  Policy policy;
  const auto viewport = AllocateCanvasViewport({0, 0, 1000, 700}, Mode::kMap).bounds;
  Layout source;
  source.cards = {{1, {0, 60, 640, 830}, {11, 12}}, {2, {1860, 60, 640, 830}, {13}}};
  source.active = 1;
  auto presented = StaticMotionFrame(source, viewport, policy, 0);
  const auto home = Pane(presented, 1)->bounds;
  MotionSample ghost{1, 12, MotionRole::kDrag, {home.x + 60, home.y + 40, 160, 120}, {}, {}, .9};
  ghost.interactive = false;
  ghost.frozen = true;
  ghost.content_policy = ContentExtentPolicy::kRetain;
  presented.samples.push_back(ghost);
  // The window lands 20 DIP from the neighbour, a long way from where it left.
  auto target = source;
  target.cards[0].windows = {11};
  target.cards.push_back({3, {1200, 60, 640, 830}, {12}});
  target.active = 3;
  const auto plan = BuildMotionPlan(source, presented, target, viewport, policy,
                                    MotionReason::kPullOut, 1, 0);
  CHECK(plan.constraint == MotionConstraint::kMap && !plan.overlapping_start &&
        plan.crossing_cards == std::vector<Id>({3}));
  const auto neighbour = StaticMotionFrame(target, viewport, policy, 0);
  const auto resting = Pane(neighbour, 2)->bounds, landed = Pane(neighbour, 3)->bounds;
  CHECK(landed.right() < resting.x);
  bool crossed = false;
  for (double ms = 0; ms <= 230; ms += 1) {
    const auto frame = SampleMotionPlan(plan, ms);
    const auto* beside = Pane(frame, 2);
    const auto* moving = Pane(frame, 3);
    CHECK(beside && moving);
    if (!beside || !moving) continue;
    CHECK(Near(beside->bounds.x, resting.x, 1e-9) && Near(beside->bounds.y, resting.y, 1e-9) &&
          Near(beside->bounds.width, resting.width, 1e-9) &&
          Near(beside->bounds.height, resting.height, 1e-9));
    CHECK(Near(Pane(frame, 1)->bounds.x, home.x, 1e-9) && Near(Pane(frame, 1)->bounds.y, home.y, 1e-9));
    const auto unproject = [&](Bounds bounds) {
      return UnprojectMapCard(bounds, viewport, target.camera_x,
                              target.camera_y, MapCardInset(
                                  FindCard(target, 3)->bounds, viewport, policy));
    };
    if (Intersects(unproject(moving->bounds), unproject(beside->bounds))) {
      crossed = true;
      // The overshoot is no legal layout, so the frame takes no input.
      CHECK(!frame.edit_ready);
    }
  }
  CHECK(crossed);
}
// The next edge of a stack-onto target fades in for each target in turn, and a
// target that the adapter's eligibility values re-offer or withdraw appears or
// goes where the pointer is.
void TheStackOntoEdgeRestartsOnEachTargetAndFollowsEligibility() {
  Policy policy;
  auto e = ThreePanes(policy);
  auto fade = [](double ms) { return ReferenceEase(ms / 120); };
  e.PointerDown({18, 23}, 1, 1, 1000);
  e.PointerMove({749, 30}, 1010);
  CHECK(e.Project(1010).drop.card == 2 && e.Project(1010).drop.zone == DropZone::kStack);
  const auto first = e.Project(1010 + 60).drop_edge;
  CHECK(Near(e.Project(1010 + 60).drop_reveal, fade(60), 1e-9) && first.width > 0);
  CHECK(e.Project(1010 + 120).drop_reveal == 1);
  // Over the next pane's title bar the edge is that pane's, and fades in again.
  e.PointerMove({1047, 30}, 2000);
  const auto view = e.Project(2000);
  CHECK(view.drop.card == 3 && view.drop_reveal == 0 && view.drop_edge != first &&
        view.drop_edge.x >= 902 - 1e-9);
  CHECK(Near(e.Project(2060).drop_reveal, fade(60), 1e-9) && e.Project(2120).drop_reveal == 1);
  // A change of eligibility takes the stacking target away at once, the band
  // becoming part of the top zone, and re-offers it where the pointer last was,
  // its edge fading in again (the change carries no time of its own).
  e.SetStackContexts({{101, "a"}, {102, "a"}, {103, "a"}, {104, "b"}}, 3000);
  CHECK(e.Project(3000).drop.card == 3 && e.Project(3000).drop.zone == DropZone::kTop &&
        e.Project(3000).drop_reveal == 0 && e.Project(3000).drop_edge == Bounds{} &&
        e.Project(3000).drop_opacity == 1);
  e.SetStackContexts({}, 3000);
  CHECK(e.Project(3000).drop.zone == DropZone::kStack && e.Project(3000).drop_reveal == 0);
  CHECK(Near(e.Project(3060).drop_reveal, fade(60), 1e-9) && e.Project(3120).drop_reveal == 1);
}
// A member dropped where nothing takes it springs back to its slot like one
// put back with Escape, and the card of one that is taken lands where its ghost
// was, its title bar under the pointer.
void AnInvalidPullOutSpringsBackAndAValidOneLandsWhereItsGhostWas() {
  Policy policy;
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {1000, 2001, 2002}}, {2, {710, 60, 640, 830}, {1001}}};
  l.active = 1;
  CanvasEngine e(l, policy);
  e.SetViewport({0, 0, 1000, 700}, 0);
  auto center = [](Bounds r) { return Point{r.x + r.width / 2, r.y + r.height / 2}; };
  e.Perform(Action::kStackSpread, 1000);
  const auto strips = e.Project(1300).stack_spread->members;
  CHECK(strips.size() == 3);
  if (strips.size() != 3) return;
  // Above the band nothing takes it.
  e.PointerDown(center(strips[0].bounds), 1, 1, 1300);
  e.PointerMove({500, 10}, 1310);
  CHECK(e.Project(1310).ghost && !e.Project(1310).drop.valid && e.Project(1310).drop.card == 0);
  const auto flying = *e.Project(1310).ghost;
  e.PointerUp({500, 10}, 1, 1320);
  CHECK(FindCard(e.layout(), 1)->windows == std::vector<Id>({1000, 2001, 2002}));
  CHECK(e.motion_plan().reason == MotionReason::kPullOut &&
        e.motion_plan().curve == MotionCurve::kSettlingSpring);
  const auto back = std::find_if(e.motion_plan().tracks.begin(), e.motion_plan().tracks.end(),
                                 [](const auto& t) { return t.to.role == MotionRole::kDrag; });
  CHECK(back != e.motion_plan().tracks.end());
  if (back != e.motion_plan().tracks.end()) {
    const auto card = e.Project(1600).cards.front().bounds;
    CHECK(back->from.bounds == flying && back->to.bounds == TuckedPlace(card, 2, Mode::kMap, e.viewport(), policy) &&
          back->to.opacity == 0);
  }
  // On open canvas it becomes a card at the pointer: its top is the ghost's.
  e.Perform(Action::kStackSpread, 2000);
  const auto again = e.Project(2300).stack_spread->members;
  CHECK(again.size() == 3);
  if (again.size() != 3) return;
  e.PointerDown(center(again[0].bounds), 1, 1, 2300);
  e.PointerMove({600, 300}, 2310);
  const auto ghost = *e.Project(2310).ghost;
  CHECK(ghost == Bounds{520, 288, 160, 120});
  e.PointerUp({600, 300}, 1, 2320);
  const Id added = WindowCard(e.layout(), again[0].window)->id;
  Bounds landed;
  for (const auto& c : e.Project(2600).cards)
    if (c.card == added) landed = c.bounds;
  CHECK(Near(landed.y, ghost.y, 1e-6) && Near(landed.x + landed.width / 2, 600, 1e-6));
}
// Reduced motion turned on mid-fade stops every fade where it is: the drop
// target, the ghost's outline, the dims and the stack-onto edge jump to their
// ends, and nothing is left animating.
void ReducedMotionTurnedOnMidFadeStopsTheDropTargetAndItsGhost() {
  Policy policy;
  auto e = ThreePanes(policy);
  e.PointerDown({18, 23}, 1, 1, 1000);
  e.PointerMove({749, 350}, 1100);
  const auto before = e.Project(1140);
  CHECK(before.drop_opacity > 0 && before.drop_opacity < 1 && before.ghost_outline > 0 &&
        before.ghost_outline < 1 && e.animating(1140));
  e.Perform(Action::kToggleMotion, 1140);
  const auto after = e.Project(1140);
  CHECK(after.drop_opacity == 1 && after.ghost_outline == 1 && !e.animating(1140));
  CHECK(ShownCard(after, 3) && ShownCard(after, 3)->dim == policy.dim_opacity);
  CHECK(e.Project(1141).drop_opacity == 1 && !e.animating(1141));
  // The same on Map, over a title bar that previews one more edge.
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {1000, 2001}}, {2, {710, 60, 640, 830}, {1001}},
             {3, {1420, 60, 640, 830}, {1002}}};
  l.active = 1;
  CanvasEngine m(l, policy);
  m.SetViewport({0, 0, 1000, 700}, 0);
  const auto view = m.Project(100);
  const auto from = ShownCard(view, 2)->hits.title, onto = ShownCard(view, 3)->hits.title;
  m.PointerDown({from.x + 10, from.y + 10}, 1, 1, 2000);
  m.PointerMove({onto.x + onto.width / 2, onto.y + onto.height / 2}, 2010);
  const auto mid = m.Project(2050);
  CHECK(mid.drop_reveal > 0 && mid.drop_reveal < 1 && mid.drop_opacity > 0 && mid.drop_opacity < 1);
  m.Perform(Action::kToggleMotion, 2050);
  CHECK(m.Project(2050).drop_reveal == 1 && m.Project(2050).drop_opacity == 1 && !m.animating(2050));
}
// The crossfades of a spring commit take 120 ms on the ease, as the DropTarget
// card commits "opacity 120ms": the old top leaves and the new one arrives in
// that time while the geometry takes 220 ms; other plans keep their fades.
void CrossfadesOfSpringCommitsTakeOneTwentyMillisecondsOnTheEase() {
  Policy policy;
  auto ease = [](double ms) { return ReferenceEase(std::min(ms, 120.0) / 120); };
  // A Map stack-onto: the old top of the target fades out.
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {1000, 2001}}, {2, {710, 60, 640, 830}, {1001}},
             {3, {1420, 60, 640, 830}, {1002}}};
  l.active = 1;
  CanvasEngine e(l, policy);
  e.SetViewport({0, 0, 1000, 700}, 0);
  const auto view = e.Project(100);
  const auto from = ShownCard(view, 2)->hits.title, onto = ShownCard(view, 3)->hits.title;
  e.PointerDown({from.x + 10, from.y + 10}, 1, 1, 100);
  e.PointerMove({onto.x + onto.width / 2, onto.y + onto.height / 2}, 110);
  e.PointerUp({onto.x + onto.width / 2, onto.y + onto.height / 2}, 1, 200);
  CHECK(e.motion_plan().reason == MotionReason::kStack &&
        e.motion_plan().curve == MotionCurve::kSettlingSpring);
  auto opacity = [&](CanvasEngine& engine, double now, Id window, MotionRole role) {
    for (const auto& sample : engine.Present(now).samples)
      if (sample.window == window && sample.role == role) return sample.opacity;
    return 0.0;  // gone
  };
  for (double ms : {0.0, 30.0, 60.0, 90.0, 120.0, 160.0, 220.0})
    CHECK(Near(opacity(e, 200 + ms, 1002, MotionRole::kOutgoing), 1 - ease(ms), 1e-9));
  // Stacked onto a Multitask pane, the pane's old top fades the same way and
  // the dragged window's ghost is already gone by then.
  auto t = ThreePanes(policy);
  t.PointerDown({18, 23}, 1, 1, 3000);
  t.PointerMove({749, 30}, 3100);
  t.PointerUp({749, 30}, 1, 3100);
  CHECK(t.motion_plan().reason == MotionReason::kStack);
  for (double ms : {0.0, 30.0, 60.0, 90.0, 120.0, 160.0, 220.0}) {
    CHECK(Near(opacity(t, 3100 + ms, 103, MotionRole::kOutgoing), 1 - ease(ms), 1e-9));
    CHECK(Near(opacity(t, 3100 + ms, 101, MotionRole::kPane), ease(ms), 1e-9));
  }
  // A promoted member arrives in 120 ms while the old top leaves.
  Layout stack;
  stack.cards = {{1, {0, 60, 640, 830}, {1000, 2001, 2002}}, {2, {710, 60, 640, 830}, {1001}}};
  stack.active = 1;
  CanvasEngine p(stack, policy);
  p.SetViewport({0, 0, 1000, 700}, 0);
  p.Perform(Action::kNextStack, 500);
  CHECK(p.motion_plan().reason == MotionReason::kStack);
  for (double ms : {0.0, 60.0, 120.0, 220.0}) {
    CHECK(Near(opacity(p, 500 + ms, 2002, MotionRole::kOutgoing), 1 - ease(ms), 1e-9));
    CHECK(Near(opacity(p, 500 + ms, 2001, MotionRole::kPane), ease(ms), 1e-9));
  }
  // Plans on the Hermite curve keep fading over their whole duration.
  Layout open = l;
  CanvasEngine h(open, policy);
  h.SetViewport({0, 0, 1000, 700}, 0);
  h.Perform(Action::kFocus, 800);
  CHECK(h.motion_plan().curve == MotionCurve::kHermite);
  for (const auto& track : h.motion_plan().tracks) CHECK(track.opacity_ms == 0);
}
// A split nested in another keeps both its sides at their minimums while the
// outer split's spring takes room from it: its ratio is held where its sides
// fit in the room it has now, not where they fit in the room it had at either
// end of the motion.
void NestedDividersKeepEveryPaneAtItsMinimumWhileTheOuterOnesSpring() {
  Policy policy;
  const Bounds viewport{0, 0, 1200, 800};
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {2001}}, {2, {710, 60, 640, 830}, {3001}},
             {107, {1420, 60, 640, 830}, {2002}}, {3, {2130, 60, 640, 830}, {1002}},
             {4, {2840, 60, 640, 830}, {1003}}};
  l.active = 1;
  l.mode = Mode::kMultitask;
  l.next_id = 200;
  auto leaf = [](Id id, Id card) { return Tile{id, card, Axis::kAcross, .5, {}}; };
  auto tree = [&](double r101, double r103, double r109) {
    return Tile{100, 0, Axis::kDown, .75,
                {Tile{101, 0, Axis::kAcross, r101,
                      {leaf(102, 1),
                       Tile{103, 0, Axis::kAcross, r103,
                            {leaf(104, 2),
                             Tile{109, 0, Axis::kAcross, r109, {leaf(108, 107), leaf(105, 3)}}}}}},
                 leaf(106, 4)}};
  };
  l.tree = tree(1 / 3.0, .5, .521053);
  auto target = l;
  target.tree = tree(.5, .365517, .5);
  CHECK(ValidateLayout(l, policy).empty() && ValidateLayout(target, policy).empty());
  const auto presented = StaticMotionFrame(l, viewport, policy, 0);
  const auto plan = BuildMotionPlan(l, presented, target, viewport, policy,
                                    MotionReason::kSettle, 1, 0);
  CHECK(plan.curve == MotionCurve::kSettlingSpring && plan.constraint == MotionConstraint::kPartition &&
        plan.splits.size() == 4);
  double least = 1e9;
  for (double ms = 0; ms <= 222; ms += .5) {
    const auto frame = SampleMotionPlan(plan, ms);
    for (const auto& sample : frame.samples)
      if (sample.role == MotionRole::kPane) least = std::min(least, sample.bounds.width);
    CHECK(frame.edit_ready || !frame.animating);
  }
  CHECK(least >= 180 - 1e-6);
  // The same panes, with their settle interrupted on the Hermite curve.
  auto interrupted = presented;
  for (auto& sample : interrupted.samples) sample.velocity = {40, 0, -25, 0};
  const auto turned = BuildMotionPlan(l, interrupted, target, viewport, policy,
                                      MotionReason::kClose, 2, 0);
  CHECK(turned.curve == MotionCurve::kHermite);
  for (double ms = 0; ms <= 222; ms += .5) {
    const auto frame = SampleMotionPlan(turned, ms);
    for (const auto& sample : frame.samples)
      if (sample.role == MotionRole::kPane) CHECK(sample.bounds.width >= 180 - 1e-6 || !frame.animating);
  }
}
// Review of Task 10: the state a drag leaves behind, what a change of
// eligibility does to fades in flight, and the spread that stays open while
// its card is off screen.
void AnOutlineFadingOutDoesNotLeakIntoTheNextDrag() {
  Policy policy;
  auto e = ThreePanes(policy);
  e.PointerDown({18, 23}, 1, 1, 1000);
  e.PointerMove({1047, 350}, 1100);
  CHECK(e.Project(1220).ghost_outline == 1);
  e.PointerUp({1047, 350}, 1, 1300);
  // 30 ms later a new drag begins over its own pane: no target, no outline.
  e.PointerDown({18, 23}, 1, 1, 1330);
  e.PointerMove({300, 200}, 1340);
  CHECK(e.Project(1340).ghost && e.Project(1340).ghost_outline == 0);
  for (double ms = 0; ms <= 200; ms += 5) CHECK(e.Project(1340 + ms).ghost_outline == 0);
  // A target found after that fades it in from nothing.
  e.PointerMove({749, 350}, 1400);
  CHECK(e.Project(1400).ghost_outline == 0 && e.Project(1460).ghost_outline > 0 &&
        e.Project(1460).ghost_outline < 1);
}
void AChangeOfEligibilityMidFadeJumpsNothing() {
  Policy policy;
  auto e = ThreePanes(policy);
  e.PointerDown({18, 23}, 1, 1, 1000);
  e.PointerMove({749, 350}, 1100);
  const auto before = e.Project(1140);
  CHECK(before.ghost_outline > 0 && before.ghost_outline < 1 && before.drop_opacity > 0 &&
        before.drop_opacity < 1);
  // Pane 2 can no longer swap: its hidden member has another context.
  // Its box goes, the outline fades out, and it starts to dim from full.
  e.SetStackContexts({{101, "a"}, {102, "a"}, {103, "b"}, {104, "a"}}, 1140);
  const auto after = e.Project(1140);
  CHECK(after.drop.card == 0 && Near(after.ghost_outline, before.ghost_outline, 1e-12));
  CHECK(ShownCard(after, 2) && ShownCard(after, 2)->dimmed && ShownCard(after, 2)->dim == 1);
  CHECK(Near(e.Project(1200).ghost_outline, before.ghost_outline * (1 - ReferenceEase(60 / 120.0)), .05));
  CHECK(e.Project(1260).ghost_outline == 0 && e.Project(1260).drop.card == 0);
  CHECK(ShownCard(e.Project(1260), 2)->dim == policy.dim_opacity);
}
void ATargetNothingTakesIsDimmedAsTheOthersAre() {
  Policy policy;
  auto e = ThreePanes(policy);
  e.SetStackContexts({{101, "a"}, {102, "a"}, {103, "b"}, {104, "a"}}, 0);
  e.PointerDown({18, 23}, 1, 1, 1000);
  e.PointerMove({749, 350}, 1100);
  // Pane 2 already has mixed contexts: no target is shown, so the pane is
  // one of those the drag leaves alone.
  const auto view = e.Project(1100);
  CHECK(view.drop.card == 0 && ShownCard(view, 2) && ShownCard(view, 2)->dimmed &&
        ShownCard(view, 3)->dimmed && !ShownCard(view, 1)->dimmed);
  e.PointerMove({1047, 350}, 1200);
  CHECK(e.Project(1200).drop.card == 3 && !ShownCard(e.Project(1200), 3)->dimmed &&
        ShownCard(e.Project(1200), 2)->dimmed);
}
void ASpreadOpenedBeyondTheScreenStillSpotlightsItsStack() {
  Policy policy;
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {1000, 2001}}, {2, {3200, 60, 640, 830}, {1001}}};
  l.active = 1;
  CanvasEngine e(l, policy);
  e.SetViewport({0, 0, 1000, 700}, 0);
  // Opened while the canvas is being panned, then panned away from.
  e.PointerDown({700, 400}, 2, 1, 1000);
  e.PointerMove({690, 400}, 1010);
  e.Perform(Action::kStackSpread, 1020);
  CHECK(e.stack_spread_open() && e.Project(1020).stack_spread);
  e.PointerMove({100, 400}, 1100);
  e.PointerUp({100, 400}, 2, 1110);
  const auto view = e.Project(1400);
  CHECK(e.stack_spread_open() && !view.stack_spread && ShownCard(view, 1) == nullptr);
  CHECK(ShownCard(view, 2) && ShownCard(view, 2)->dimmed && ShownCard(view, 2)->dim == policy.dim_opacity);
}
void ACardClosedMidFadeLeavesNoDimBehind() {
  Policy policy;
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {1000, 2001}}, {2, {710, 60, 640, 830}, {1001}},
             {3, {1420, 60, 640, 830}, {1002}}};
  l.active = 1;
  CanvasEngine e(l, policy);
  e.SetViewport({0, 0, 1000, 700}, 0);
  e.Perform(Action::kStackSpread, 1000);
  const auto mid = e.Project(1040);
  CHECK(ShownCard(mid, 2) && ShownCard(mid, 2)->dim < 1 && ShownCard(mid, 2)->dim > policy.dim_opacity);
  e.ClosedWindow(1001, true, 1040);
  // The closing card fades out at the strength of its own opacity, not at the
  // dim it was fading to.
  bool closing = false;
  for (const auto& c : e.Project(1041).cards)
    if (c.card == 2) {
      closing = true;
      CHECK(c.dim == 1);
    }
  CHECK(closing);
}
// A window that comes from somewhere else crosses the crossfade of its plan on
// the spring instead of being held at its destination, and the other panes of
// that plan still are.
void AFollowingWindowIsNotPinnedByACrossfade() {
  Policy policy;
  auto e = ThreePanes(policy);
  const auto source = e.layout();
  auto target = source;
  CHECK(StackTop(target, 1, 2, e.viewport(), policy));
  auto presented = StaticMotionFrame(source, e.viewport(), policy, 0);
  // A frame whose panes are not one gutter apart cannot be a partition plan.
  for (auto& sample : presented.samples)
    if (sample.card == 3) sample.bounds.x += 20;
  MotionSample ghost{1, 101, MotionRole::kDrag, {500, 300, 160, 120}, {}, {}, .9};
  ghost.interactive = false;
  ghost.frozen = true;
  presented.samples.push_back(ghost);
  const auto plan = BuildMotionPlan(source, presented, target, e.viewport(), policy,
                                    MotionReason::kStack, 1, 0);
  CHECK(plan.constraint == MotionConstraint::kCrossfade && plan.crossing_cards == std::vector<Id>({2}));
  const auto resting = StaticMotionFrame(target, e.viewport(), policy, 0);
  const auto landed = Pane(resting, 2)->bounds;
  auto pane = [&](double ms, Id card, Id window) {
    for (const auto& s : SampleMotionPlan(plan, ms).samples)
      if (s.card == card && s.window == window && s.role == MotionRole::kPane) return s.bounds;
    return Bounds{};
  };
  CHECK(pane(0, 2, 101).x == 500 && pane(0, 2, 101).width == 160);
  for (double ms : {11.0, 44.0, 88.0, 132.0, 176.0})
    CHECK(Near(pane(ms, 2, 101).x, 500 + (landed.x - 500) * ReferenceSpring(ms / 220), 1e-6) &&
          Near(pane(ms, 2, 101).width, 160 + (landed.width - 160) * ReferenceSpring(ms / 220), 1e-6));
  // The pane that only changes opacity stays where it will be.
  CHECK(pane(60, 3, 104) == Pane(resting, 3)->bounds);
}
// The drop box of a target that only moves (the camera pans under a Map merge
// target) moves with it, while a slide to a new target is under way.
void ADropBoxMovesWithItsTargetDuringASlide() {
  Policy policy;
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {1000}}, {2, {710, 60, 640, 830}, {1001}},
             {3, {1420, 60, 640, 830}, {1002}}};
  l.active = 1;
  CanvasEngine e(l, policy);
  e.SetViewport({0, 0, 1000, 700}, 0);
  auto title = [&](double now, Id id) { return ShownCard(e.Project(now), id)->hits.title; };
  auto center = [](Bounds r) { return Point{r.x + r.width / 2, r.y + r.height / 2}; };
  const auto from = title(100, 1);
  e.PointerDown({from.x + 10, from.y + 10}, 1, 1, 100);
  e.PointerMove(center(title(100, 2)), 110);
  CHECK(e.Project(110).drop.card == 2);
  // Over the next card's title bar, the box slides from the first to the second.
  e.PointerMove(center(title(100, 3)), 400);
  const auto first = e.Project(400).drop.highlight;
  CHECK(e.Project(400).drop.card == 3 && first == title(100, 2));
  // 30 ms in, the canvas pans under the pointer: the target is the same card
  // with its title bar a little left, and the box moves with it at once.
  const auto before = e.Project(430).drop.highlight;
  const double was = title(430, 3).x;
  e.Wheel(-1, 0, 430);
  e.PointerMove(center(title(430, 3)), 430);
  CHECK(e.Project(430).drop.card == 3);
  const double moved = title(430, 3).x - was;
  CHECK(std::abs(moved) > 1);
  CHECK(Near(e.Project(430).drop.highlight.x, before.x + moved, 1e-6));
  CHECK(e.Project(560).drop.highlight == title(560, 3));
}
// The edge a stack-onto target previews is the next one down: the first for a
// single window, the second from then on, where a bigger stack has no more to
// show.
void TheStackOntoEdgeIsTheNextOneDownForEveryStackSize() {
  Policy policy;
  auto e = ThreePanes(policy);
  // Pane 2 holds two windows: its second edge, in the gutter's 3 and 6 DIP.
  e.PointerDown({18, 23}, 1, 1, 1000);
  e.PointerMove({749, 30}, 1010);
  const auto two = PlaceStackCue({604, 8, 290, 684}, 3, Mode::kMultitask, e.viewport(), policy);
  CHECK(e.Project(1010).drop.card == 2 && two.edges == 2 && e.Project(1010).drop_edge == two.edge_bounds[1]);
  // Pane 3 holds one: its first.
  e.PointerMove({1047, 30}, 1100);
  const auto one = PlaceStackCue({902, 8, 290, 684}, 2, Mode::kMultitask, e.viewport(), policy);
  CHECK(e.Project(1100).drop.card == 3 && one.edges == 1 && e.Project(1100).drop_edge == one.edge_bounds[0]);
  // On Map a stack of three still previews the second edge only.
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {1000, 2001, 2002}}, {2, {710, 60, 640, 830}, {1001}},
             {3, {1420, 60, 640, 830}, {1002, 2003}}};
  l.active = 2;
  CanvasEngine m(l, policy);
  m.SetViewport({0, 0, 1000, 700}, 0);
  const auto view = m.Project(100);
  const auto grab = ShownCard(view, 2)->hits.title, onto = ShownCard(view, 1)->hits.title,
             pair = ShownCard(view, 3)->hits.title;
  m.PointerDown({grab.x + 10, grab.y + 10}, 1, 1, 100);
  m.PointerMove({onto.x + onto.width / 2, onto.y + onto.height / 2}, 110);
  const auto three = PlaceStackCue(ShownCard(view, 1)->bounds, 4, Mode::kMap, m.viewport(), policy);
  CHECK(m.Project(110).drop.card == 1 && three.edges == 2 && m.Project(110).drop_edge == three.edge_bounds[1]);
  m.PointerMove({pair.x + pair.width / 2, pair.y + pair.height / 2}, 400);
  const auto twin = PlaceStackCue(ShownCard(view, 3)->bounds, 3, Mode::kMap, m.viewport(), policy);
  CHECK(m.Project(400).drop.card == 3 && m.Project(400).drop_edge == twin.edge_bounds[1]);
}
// The left or upper pane is squeezed as well as the right or lower one: a key
// held toward it takes the divider to its limit, and the spring that would
// carry it past leaves that pane at its minimum, on either axis.
void ADividerSpringingTowardTheLeadingPaneKeepsItAtItsMinimum() {
  Policy policy;
  const Bounds host{0, 0, 1000, 700};
  struct Case {Axis axis;double minimum;};
  for (const auto& [axis, minimum] : {Case{Axis::kAcross, 180}, Case{Axis::kDown, 120}}) {
    Layout l;
    l.cards = {{1, {0, 60, 640, 830}, {101}}, {2, {710, 60, 640, 830}, {102}}};
    l.active = 1;
    l.mode = Mode::kMultitask;
    l.next_id = 20;
    l.tree = Tile{10, 0, axis, .5, {{11, 1, Axis::kAcross, .5, {}}, {12, 2, Axis::kAcross, .5, {}}}};
    CanvasEngine e(l, policy);
    e.SetViewport(host, 0);
    auto extent = [&](Id card, double now) {
      const auto frame = e.Present(now);
      const auto* shown = Pane(frame, card);
      CHECK(shown);
      return !shown ? 0.0 : axis == Axis::kAcross ? shown->bounds.width : shown->bounds.height;
    };
    const double start = extent(1, 0);
    CHECK(start > 2 * minimum);
    CHECK(e.MoveDividerByKeyboard(10, -10000, 1000));
    CHECK(e.motion_plan().curve == MotionCurve::kSettlingSpring &&
          e.motion_plan().constraint == MotionConstraint::kPartition);
    // The spring alone would take the leading pane well below its minimum.
    CHECK(minimum - (start - minimum) * (1401.4 / 1331 - 1) < minimum - 1);
    double least = 1e9;
    for (double ms = 0; ms <= 230; ms += .5) {
      const double lead = extent(1, 1000 + ms);
      least = std::min(least, lead);
      CHECK(lead >= minimum - 1e-6 && extent(2, 1000 + ms) >= minimum - 1e-6);
    }
    CHECK(Near(least, minimum, 1e-6) && extent(1, 1230) == minimum);
  }
}
// A divider pushed again while it is still moving is a retarget, and the pane it
// is pushed toward was above its minimum, so no side of the split is released
// from the clamp: the spring that would carry the divider past the limit still
// leaves that pane at its minimum, on either axis.
void AnInterruptedDividerStillHoldsThePaneItIsPushedTowardAtItsMinimum() {
  Policy policy;
  const Bounds host{0, 0, 1000, 700};
  struct Case {Axis axis;double minimum;};
  for (const auto& [axis, minimum] : {Case{Axis::kAcross, 180}, Case{Axis::kDown, 120}}) {
    Layout l;
    l.cards = {{1, {0, 60, 640, 830}, {101}}, {2, {710, 60, 640, 830}, {102}}};
    l.active = 1;
    l.mode = Mode::kMultitask;
    l.next_id = 20;
    l.tree = Tile{10, 0, axis, .5, {{11, 1, Axis::kAcross, .5, {}}, {12, 2, Axis::kAcross, .5, {}}}};
    CanvasEngine e(l, policy);
    e.SetViewport(host, 0);
    auto extent = [&](Id card, double now) {
      const auto frame = e.Present(now);
      const auto* shown = Pane(frame, card);
      CHECK(shown);
      return !shown ? 0.0 : axis == Axis::kAcross ? shown->bounds.width : shown->bounds.height;
    };
    CHECK(e.MoveDividerByKeyboard(10, -100, 1000));
    CHECK(extent(1, 1050) > minimum + 100);
    CHECK(e.MoveDividerByKeyboard(10, -10000, 1050));
    CHECK(e.motion_plan().splits.size() == 1);
    if (e.motion_plan().splits.size() != 1) return;
    CHECK(!e.motion_plan().splits.front().leading_below_minimum &&
          !e.motion_plan().splits.front().trailing_below_minimum);
    double least = 1e9;
    for (double ms = 0; ms <= 230; ms += .5) {
      const double lead = extent(1, 1050 + ms);
      least = std::min(least, lead);
      CHECK(lead >= minimum - 1e-6 && extent(2, 1050 + ms) >= minimum - 1e-6);
    }
    CHECK(Near(least, minimum, 1e-6) && extent(1, 1280) == minimum);
  }
}
// However fast a spread or a drag is turned round, no fade leaves the range of
// an opacity.
void FadesStayWithinTheirRangeUnderRapidInput() {
  Policy policy;
  auto e = ThreePanes(policy);
  Layout l;
  l.cards = {{1, {0, 60, 640, 830}, {1000, 2001, 2002}}, {2, {710, 60, 640, 830}, {1001}}};
  l.active = 1;
  CanvasEngine s(l, policy);
  s.SetViewport({0, 0, 1000, 700}, 0);
  double now = 1000;
  for (int turn = 0; turn < 24; ++turn, now += 37) s.Perform(Action::kStackSpread, now);
  for (double t = 1000; t < now + 300; t += 1) {
    const auto view = s.Project(t);
    for (const auto& c : view.cards) CHECK(c.dim >= 0 && c.dim <= 1);
    if (view.stack_spread)
      for (const auto& m : view.stack_spread->members) CHECK(m.face >= 0 && m.face <= 1);
  }
  e.PointerDown({18, 23}, 1, 1, 5000);
  const Point over[] = {{749, 350}, {300, 200}, {1047, 350}, {300, 200}};
  now = 5010;
  for (int turn = 0; turn < 24; ++turn, now += 41) e.PointerMove(over[turn % 4], now);
  for (double t = 5010; t < now + 300; t += 1) {
    const auto view = e.Project(t);
    CHECK(view.drop_opacity >= 0 && view.drop_opacity <= 1 && view.ghost_outline >= 0 &&
          view.ghost_outline <= 1 && view.drop_reveal >= 0 && view.drop_reveal <= 1);
    for (const auto& c : view.cards) CHECK(c.dim >= 0 && c.dim <= 1);
    if (view.drop.valid) CHECK(view.drop.highlight.width > 0 && view.drop.highlight.height > 0);
  }
}
// A pane that collapses (an undo of a split, a close) reaches zero extent a few
// frames before its plan ends, while its gutter has not: the frame check still
// measures that gutter against the pane's edge, so no valid frame is refused.
void ACollapsingPaneKeepsItsEdgeToTheLastFrame() {
  const Bounds host{18, 92, 1244, 864};
  Policy policy;
  CanvasEngine e(ExampleScene("two-row-desk"), policy);
  e.SetViewport(host, 0);
  e.Perform(Action::kTileAll, 100);
  e.Tick(400);
  const Id active = e.layout().active;
  e.AdmitWindow(10000, Top(*FindCard(e.layout(), active)), false, 500);
  e.Tick(800);
  const auto base = e.layout();
  Bounds pane;
  for (const auto& c : e.Project(800).cards)
    if (c.card == active) pane = c.bounds;
  auto split = base;
  const Drop drop{active, DropZone::kBottom,
                  {pane.x, pane.y + pane.height / 2, pane.width, pane.height / 2}, true};
  CHECK(DetachStackWindow(split, active, 1000, drop, e.viewport(), policy,
                          AllocateCanvasViewport(host, Mode::kMap).bounds));
  CanvasEngine f(split, policy);
  f.SetViewport(host, 0);
  f.Tick(500);
  f.ObserveLayout(base, 2000, MotionReason::kUndo);
  CHECK(f.motion_plan().reason == MotionReason::kUndo && f.motion_plan().partition);
  int refused = 0, collapsed = 0;
  for (double t = 2000; t <= 2000 + policy.motion_ms; t += .5) {
    const auto frame = f.Present(t);
    refused += !ValidatePresentedFrame(f.motion_plan(), frame);
    // Frames that are checked with the outgoing pane at no height, so the test
    // cannot pass without reaching the case.
    if (frame.edit_ready)
      for (const auto& s : frame.samples)
        collapsed += s.role == MotionRole::kOutgoing && s.bounds.height == 0;
  }
  CHECK(collapsed > 0 && refused == 0);
}
// Closing a second pane while the first is still collapsing hands the first
// one's room to its neighbours, as the plan's partition does at its start. The
// first pane's fading copy has no slot in that partition, so it must not outlive
// the retarget: no frame of either collapse is refused, and no copy retiring
// from a collapse overlaps a live pane.
void ASecondCloseMidCollapseLeavesNoCopyOverALivePane() {
  const Bounds host{18, 92, 1244, 864};
  Policy policy;
  CanvasEngine e(ExampleScene("two-row-desk"), policy);
  e.SetViewport(host, 0);
  e.Perform(Action::kTileAll, 100);
  e.Tick(400);
  const auto cards = e.layout().cards;
  int partitions = 0, frames = 0, refused = 0, overlapping = 0;
  for (const auto& first : cards)
    for (const auto& second : cards) {
      if (first.id == second.id) continue;
      for (double gap : {0.0, 1.0, 17.0, 60.0, 110.0, 150.0, 190.0, 205.0, 214.0, 219.0}) {
        CanvasEngine c = e;
        c.ClosedWindow(first.windows.back(), true, 1000);
        c.ClosedWindow(second.windows.back(), true, 1000 + gap);
        const auto& plan = c.motion_plan();
        partitions += plan.partition.has_value();
        for (double t = 1000 + gap; t <= plan.start_ms + plan.duration_ms; t += 2) {
          const auto frame = c.Present(t);
          ++frames;
          refused += !ValidatePresentedFrame(plan, frame);
          if (!plan.partition) continue;
          for (const auto& out : frame.samples)
            for (const auto& live : frame.samples)
              overlapping += out.role == MotionRole::kOutgoing && live.role == MotionRole::kPane &&
                             out.card != live.card && Intersects(out.bounds, live.bounds);
        }
      }
    }
  CHECK(partitions > 0 && frames > 0);
  CHECK(refused == 0 && overlapping == 0);
}
// The sweeps retarget at every millisecond of a collapse. A build under a
// sanitizer runs the same code some forty times slower, so it takes every fifth.
#if defined(__SANITIZE_ADDRESS__)
constexpr double kSweepStep = 5;
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
constexpr double kSweepStep = 5;
#else
constexpr double kSweepStep = 1;
#endif
#else
constexpr double kSweepStep = 1;
#endif
// What a retarget did to what was on screen. A retarget is an input that
// replaces a motion in flight: the frame shown just before it is compared with
// the first frame of the plan it starts, at the same instant, and that plan's
// frames are sampled to its end.
struct Retargets {
  // `eligible`: retargets whose frame a split plan can go on from, which is one
  // with every pane at its minimum or above (an edit-ready frame).
  int count = 0, eligible = 0, split_plans = 0, frames = 0, refused = 0, overlapping = 0;
  int jumping = 0, split_jumping = 0, popping = 0, squeezed = 0;
  double jump = 0;  // The largest move of any edge of a shown pane, in DIP.
  double kink = 0;  // The largest miss of a millisecond's travel at the velocity shown.
};
// The sample that shows what `like` showed: the same window of the same card,
// as a pane or, once it is closing, as its copy.
const MotionSample* ShownAs(const MotionFrame& frame, const MotionSample& like) {
  const MotionSample* other = nullptr;
  for (const auto& s : frame.samples)
    if (s.card == like.card && s.window == like.window && s.role != MotionRole::kDrag) {
      if (s.role == like.role) return &s;
      other = &s;
    }
  return other;
}
void MeasureRetarget(Retargets& total, const CanvasEngine& c, const MotionFrame& before,
                     double now) {
  const auto& plan = c.motion_plan();
  ++total.count;
  total.eligible += !before.animating || before.edit_ready;
  total.split_plans += plan.partition.has_value();
  const auto first = c.Present(now);
  double jump = 0;
  bool popped = false;
  for (const auto& was : before.samples) {
    if (was.role == MotionRole::kDrag || was.opacity < .01) continue;
    const auto* now_shown = ShownAs(first, was);
    // A copy that has begun to fade goes on from the opacity it was shown at.
    if (!now_shown || std::abs(now_shown->opacity - was.opacity) > .02) {
      popped = true;
      continue;
    }
    const auto a = now_shown->bounds, b = was.bounds;
    jump = std::max({jump, std::abs(a.x - b.x), std::abs(a.y - b.y),
                     std::abs(a.right() - b.right()), std::abs(a.bottom() - b.bottom())});
  }
  total.jump = std::max(total.jump, jump);
  total.jumping += jump > 1;
  total.split_jumping += jump > 1 && plan.partition.has_value();
  total.popping += popped;
  // A pane goes on at the speed it had: a millisecond on, it is where its
  // velocity said.
  const auto next = c.Present(now + 1);
  double kink = 0;
  for (const auto& was : before.samples) {
    const auto* on = was.role == MotionRole::kDrag || was.opacity < .01 ? nullptr : ShownAs(next, was);
    if (!on) continue;
    const auto v = was.velocity, b = was.bounds, a = on->bounds;
    kink = std::max({kink, std::abs(a.x - b.x - v.x / 1000), std::abs(a.y - b.y - v.y / 1000),
                     std::abs(a.right() - b.right() - (v.x + v.width) / 1000),
                     std::abs(a.bottom() - b.bottom() - (v.y + v.height) / 1000)});
  }
  total.kink = std::max(total.kink, kink);
  const double end = plan.start_ms + plan.duration_ms;
  std::vector<double> times;
  for (double t = now; t < end; t += 44) times.push_back(t);
  for (double t : {end - 10.5, end - 6.5, end - 2.5, end}) times.push_back(t);
  for (double t : times) {
    const auto frame = c.Present(t);
    ++total.frames;
    total.refused += !ValidatePresentedFrame(plan, frame);
    // A pane that was at its minimum or above keeps it, whatever the spring does.
    for (const auto& live : frame.samples) {
      const auto* was = live.role == MotionRole::kPane ? ShownAs(before, live) : nullptr;
      total.squeezed += was && was->role == MotionRole::kPane &&
                        was->bounds.width >= plan.minimum.width &&
                        was->bounds.height >= plan.minimum.height &&
                        (live.bounds.width < plan.minimum.width - 1e-6 ||
                         live.bounds.height < plan.minimum.height - 1e-6);
    }
    if (!plan.partition) continue;
    for (const auto& live : frame.samples)
      for (const auto& copy : frame.samples)
        total.overlapping += live.role == MotionRole::kPane && copy.role == MotionRole::kOutgoing &&
                             copy.card != live.card && Intersects(copy.bounds, live.bounds);
  }
}
CanvasEngine TiledDesk(const Bounds& host, const Policy& policy) {
  CanvasEngine e(ExampleScene("two-row-desk"), policy);
  e.SetViewport(host, 0);
  e.Perform(Action::kTileAll, 100);
  e.Tick(400);
  return e;
}
Layout Without(Layout layout, const Card& card) {
  for (Id window : card.windows) PruneLayoutWindow(layout, window);
  return layout;
}
// Every ordered pair of panes of the desk, the second closed at every
// millisecond of the first's collapse.
Retargets TwoQuickCloses(const Bounds& host) {
  Policy policy;
  const auto desk = TiledDesk(host, policy);
  Retargets total;
  for (const auto& first : desk.layout().cards)
    for (const auto& second : desk.layout().cards) {
      if (first.id == second.id) continue;
      for (double gap = 0; gap < policy.motion_ms; gap += kSweepStep) {
        CanvasEngine c = desk;
        c.ClosedWindow(first.windows.back(), true, 1000);
        const auto before = c.Present(1000 + gap);
        c.ClosedWindow(second.windows.back(), true, 1000 + gap);
        MeasureRetarget(total, c, before, 1000 + gap);
      }
    }
  return total;
}
// A pane of one row closes, and at every millisecond of its collapse the other
// row (a parent window and the two child windows beside it) closes at once.
Retargets AParentClosingItsChildren(const Bounds& host) {
  Policy policy;
  const auto desk = TiledDesk(host, policy);
  const auto& cards = desk.layout().cards;
  const std::vector<std::size_t> top{0, 1, 2}, bottom{3, 4, 5};
  Retargets total;
  for (const auto& rows : {std::pair{top, bottom}, std::pair{bottom, top}})
    for (std::size_t first : rows.second)
      for (double gap = 0; gap < policy.motion_ms; gap += kSweepStep) {
        CanvasEngine c = desk;
        c.ClosedWindow(cards[first].windows.back(), true, 1000);
        const auto before = c.Present(1000 + gap);
        auto layout = c.layout();
        for (std::size_t i : rows.first) layout = Without(layout, cards[i]);
        CHECK(c.ObserveLayout(layout, 1000 + gap, MotionReason::kClose));
        MeasureRetarget(total, c, before, 1000 + gap);
      }
  return total;
}
// A window split out of a stacked pane of the desk's top row, from each of its
// four sides, and the split taken back, and the one taken back in turn at every
// millisecond of the other. `undo_first` starts from the split.
Retargets UndoAndRedo(const Bounds& host, bool undo_first) {
  Policy policy;
  const auto desk = TiledDesk(host, policy);
  Retargets total;
  const auto& cards = desk.layout().cards;
  for (const auto& card : {cards[0], cards[1], cards[2]})
    for (auto zone : {DropZone::kBottom, DropZone::kTop, DropZone::kLeft, DropZone::kRight}) {
      CanvasEngine s = desk;
      s.AdmitWindow(20000 + card.id, card.windows.back(), false, 500);
      s.Tick(800);
      const auto base = s.layout();
      Bounds pane;
      for (const auto& p : s.Project(800).cards)
        if (p.card == card.id) pane = p.bounds;
      Bounds half = pane;
      if (zone == DropZone::kBottom) {half.y += pane.height / 2; half.height /= 2;}
      if (zone == DropZone::kTop) half.height /= 2;
      if (zone == DropZone::kLeft) half.width /= 2;
      if (zone == DropZone::kRight) {half.x += pane.width / 2; half.width /= 2;}
      auto split = base;
      if (!DetachStackWindow(split, card.id, card.windows.back(), {card.id, zone, half, true},
                             s.viewport(), policy, AllocateCanvasViewport(host, Mode::kMap).bounds))
        continue;
      const auto& from = undo_first ? split : base;
      const auto& to = undo_first ? base : split;
      for (double gap = 0; gap < policy.motion_ms; gap += kSweepStep) {
        CanvasEngine c(from, policy);
        c.SetViewport(host, 0);
        c.Tick(500);
        c.ObserveLayout(to, 2000, MotionReason::kUndo);
        const auto before = c.Present(2000 + gap);
        c.ObserveLayout(from, 2000 + gap, MotionReason::kUndo);
        MeasureRetarget(total, c, before, 2000 + gap);
      }
    }
  return total;
}
// A group of four docked cards in Focus, which shows them tiled edge to edge:
// every ordered pair of its members, the second closed at every millisecond of
// the first's collapse when that collapse is a split plan.
Retargets ADockedGroupClosing(const Bounds& host) {
  Policy policy;
  policy.linking_enabled = true;
  Layout l;
  for (int i = 0; i < 4; ++i)
    l.cards.push_back({Id(i + 1), {1000.0 + 640 * i, 1000, 640, 830}, {Id(1000 + i)}});
  l.map_docks = {{100, 1, 2, Axis::kAcross, 0}, {101, 2, 3, Axis::kAcross, 0},
                 {102, 3, 4, Axis::kAcross, 0}};
  l.active = 1;
  l.next_id = 200;
  CanvasEngine focus(l, policy);
  focus.SetViewport(host, 0);
  focus.Perform(Action::kFocus, 100);
  focus.Tick(600);
  CHECK(focus.layout().mode == Mode::kFocus);
  Retargets total;
  for (Id first = 1; first <= 4; ++first)
    for (Id second = 1; second <= 4; ++second) {
      if (first == second) continue;
      for (double gap = 0; gap < policy.motion_ms; gap += kSweepStep) {
        CanvasEngine c = focus;
        c.ClosedWindow(1000 + first - 1, true, 1000);
        if (!c.motion_plan().partition) continue;
        const auto before = c.Present(1000 + gap);
        c.ClosedWindow(1000 + second - 1, true, 1000 + gap);
        MeasureRetarget(total, c, before, 1000 + gap);
      }
    }
  return total;
}
struct RetargetSweeps {
  Retargets two_closes, parent_and_children, undo_then_redo, redo_then_undo;
};
const RetargetSweeps& Sweeps() {
  static const RetargetSweeps sweeps = [] {
    const Bounds host{18, 92, 1244, 864};
    return RetargetSweeps{TwoQuickCloses(host), AParentClosingItsChildren(host),
                          UndoAndRedo(host, true), UndoAndRedo(host, false)};
  }();
  return sweeps;
}
// A row that closes with all of its panes shrinks as it leaves: the splits inside
// it keep the shares they had, so the panes narrow no further than the row's own
// split takes them (they keep their widths while it closes down), whether the row
// closes from rest or while another pane is collapsing.
void ARowClosingWithAllItsPanesKeepsTheirWidths() {
  const Bounds host{18, 92, 1244, 864};
  Policy policy;
  const auto desk = TiledDesk(host, policy);
  const auto& cards = desk.layout().cards;
  for (double gap : {-1.0, 40.0, 110.0, 180.0}) {
    CanvasEngine c = desk;
    double now = 1000;
    if (gap >= 0) {
      c.ClosedWindow(cards[4].windows.back(), true, 1000);
      now += gap;
    }
    auto layout = c.layout();
    for (std::size_t i : {0, 1, 2}) layout = Without(layout, cards[i]);
    CHECK(c.ObserveLayout(layout, now, MotionReason::kClose));
    CHECK(c.motion_plan().partition.has_value());
    const auto first = c.Present(now);
    int checked = 0;
    for (double t = now; t < c.motion_plan().start_ms + c.motion_plan().duration_ms; t += 5) {
      const auto frame = c.Present(t);
      for (std::size_t i : {0, 1, 2}) {
        const auto* at_start = ShownAs(first, {cards[i].id, cards[i].windows.back(), MotionRole::kOutgoing});
        const auto* shown = ShownAs(frame, {cards[i].id, cards[i].windows.back(), MotionRole::kOutgoing});
        CHECK(at_start && shown);
        if (!at_start || !shown || shown->bounds.height < 1) continue;
        ++checked;
        CHECK(Near(shown->bounds.width, at_start->bounds.width, 1));
      }
    }
    CHECK(checked > 100);
  }
}
// A docked group in Focus is tiled by the same partitions, and a second close
// goes on from the first's tiles there too: no retarget that is a split plan
// moves a pane, whatever the plan that follows a crossfade does.
void ADockedGroupInFocusGoesOnFromTheTilesOfItsCollapse() {
  const auto r = ADockedGroupClosing({18, 92, 1244, 864});
  CHECK(r.count * kSweepStep >= 500 && r.split_plans * kSweepStep >= 500);
  CHECK(r.refused == 0 && r.overlapping == 0);
  CHECK(r.split_jumping == 0);
}
// A pane beside a nested pair of panes along `axis`: the outer split (10) holds
// pane 1 and the inner split (12), which holds panes 2 and 3.
Layout APaneBesideAPair(Axis axis) {
  Layout l;
  l.cards = axis == Axis::kAcross
      ? std::vector<Card>{{1, {0, 60, 640, 830}, {101}},
                          {2, {710, 60, 640, 830}, {102}},
                          {3, {1420, 60, 640, 830}, {103}}}
      : std::vector<Card>{{1, {0, 60, 700, 400}, {101}},
                          {2, {0, 480, 700, 400}, {102}},
                          {3, {0, 900, 700, 400}, {103}}};
  l.active = 1;
  l.mode = Mode::kMultitask;
  l.next_id = 30;
  l.tree = Tile{10, 0, axis, .4,
                {{11, 1, Axis::kAcross, .5, {}},
                 Tile{12, 0, axis, .5,
                      {{13, 2, Axis::kAcross, .5, {}}, {14, 3, Axis::kAcross, .5, {}}}}}};
  return l;
}
// A pane resting exactly at its minimum is not under it: when the divider outside
// its split is pushed toward it, no side is released, and the spring that would
// carry the divider past its limit still leaves the pane at its minimum, on
// either axis.
void APaneRestingAtItsMinimumIsHeldWhenAnOuterDividerIsPushed() {
  Policy policy;
  struct Case {Axis axis;double minimum;};
  for (const auto& [axis, minimum] : {Case{Axis::kAcross, 180}, Case{Axis::kDown, 120}}) {
    // This is a motion limit test. Give the vertical case a shorter Map
    // minimum so its second extreme split remains projectable into the band.
    auto case_policy = policy;
    if (axis == Axis::kDown) case_policy.map_min_height = 400;
    CanvasEngine e(APaneBesideAPair(axis), case_policy);
    e.SetViewport({0, 0, 1200, 700}, 0);
    auto extent = [&](Id card, double now) {
      const auto frame = e.Present(now);
      const auto* shown = Pane(frame, card);
      CHECK(shown);
      return !shown ? 0.0 : axis == Axis::kAcross ? shown->bounds.width : shown->bounds.height;
    };
    CHECK(e.MoveDividerByKeyboard(12, -10000, 1000));
    e.Tick(1400);
    CHECK(extent(2, 1400) == minimum);
    CHECK(e.MoveDividerByKeyboard(10, 10000, 1500));
    CHECK(!e.motion_plan().splits.empty());
    for (const auto& split : e.motion_plan().splits)
      CHECK(!split.leading_below_minimum && !split.trailing_below_minimum);
    double least = 1e9;
    for (double now = 1500; now <= 1740; now += .5) least = std::min(least, extent(2, now));
    CHECK(least >= minimum - 1e-6);
  }
}
// A split whose panes all leave takes them with it, whichever of them rests
// exactly at its minimum: the pane goes on shrinking with its split instead of
// being held at the minimum while the split closes, on either axis.
void APaneAtItsMinimumInASplitThatLeavesGoesWithIt() {
  Policy policy;
  struct Case {Axis axis;double minimum;};
  for (const auto& [axis, minimum] : {Case{Axis::kAcross, 180}, Case{Axis::kDown, 120}})
    for (bool trailing : {false, true}) {
      CanvasEngine e(APaneBesideAPair(axis), policy);
      e.SetViewport({0, 0, 1200, 700}, 0);
      const Id resting = trailing ? 3 : 2;
      CHECK(e.MoveDividerByKeyboard(12, trailing ? 10000 : -10000, 1000));
      e.Tick(1400);
      auto extent = [&](double now) {
        const auto frame = e.Present(now);
        for (const auto& s : frame.samples)
          if (s.card == resting) return axis == Axis::kAcross ? s.bounds.width : s.bounds.height;
        return 0.0;
      };
      CHECK(extent(1400) == minimum);
      auto leaving = e.layout();
      leaving = Without(leaving, *FindCard(leaving, 2));
      leaving = Without(leaving, *FindCard(leaving, 3));
      CHECK(e.ObserveLayout(leaving, 1500, MotionReason::kClose));
      CHECK(extent(1520) < minimum - 1);
      double previous = extent(1500);
      for (double now = 1505; now < 1720; now += 5) {
        const double shown = extent(now);
        CHECK(shown <= previous + 1e-6);
        previous = shown;
      }
    }
}
// A retarget moves no edge of a pane by more than a DIP, and the pane goes on at
// the speed it had, to within the whole-pixel rounding of the first millisecond.
// Panes that were not under their minimum when the retarget came stay at or above
// it, though the spring would carry them below.
void RetargetsKeepEveryPaneWhereItWasShownAndMovingAsItWas() {
  const auto& sweeps = Sweeps();
  for (const auto& r : {sweeps.two_closes, sweeps.parent_and_children,
                        sweeps.undo_then_redo, sweeps.redo_then_undo}) {
    CHECK(r.jumping == 0 && r.jump <= 1);
    CHECK(r.kink <= 2);
    CHECK(r.squeezed == 0);
  }
}
// A plan that interrupts a collapse goes on from the tiles the collapse was
// shown on, so the pane that is closing keeps its tile, and fades from the
// opacity it was shown at, and no frame is refused or has a closing pane's copy
// over a live pane. Every retarget that a split plan can go on from does.
void RetargetsGoOnFromTheTilesTheyWereShownOn() {
  const auto& sweeps = Sweeps();
  for (const auto& r : {sweeps.two_closes, sweeps.parent_and_children,
                        sweeps.undo_then_redo, sweeps.redo_then_undo}) {
    CHECK(r.count * kSweepStep >= 1000 && r.eligible * kSweepStep >= 500 && r.frames > r.count);
    CHECK(r.split_plans == r.eligible);
    CHECK(r.refused == 0 && r.overlapping == 0);
    CHECK(r.popping == 0);
  }
}
// A plan that waited for its surfaces and has started but presented nothing is
// interrupted by a third close: it goes on from the frame that was shown, with
// the first pane's copy still on its tile.
void APlanThatWaitedForItsSurfacesKeepsItsTilesWhenInterrupted() {
  const Bounds host{18, 92, 1244, 864};
  Policy policy;
  policy.wait_for_surfaces = true;
  CanvasEngine e(ExampleScene("two-row-desk"), policy);
  e.SetViewport(host, 0);
  auto ready = [&](double now) {
    for (const auto& [window, surface] : e.surface_policy().surfaces())
      if (surface.mode == SurfaceMode::kRetainPending || surface.mode == SurfaceMode::kResumePending)
        e.surface_policy().Ready(window, surface.generation, surface.document, true);
    e.Tick(now);
  };
  e.Perform(Action::kTileAll, 100);
  for (double now = 110; now <= 1000; now += 100) ready(now);
  const auto cards = e.layout().cards;
  e.ClosedWindow(cards[0].windows.back(), true, 2000);
  CHECK(e.ObservePresentation(e.Present(2005)));
  ready(2010);
  CHECK(e.ObservePresentation(e.Present(2100)));
  e.ClosedWindow(cards[1].windows.back(), true, 2100);
  const auto shown = e.Present(2105);
  CHECK(shown.waiting && e.ObservePresentation(shown));
  ready(2110);
  e.ClosedWindow(cards[2].windows.back(), true, 2120);
  const auto first = e.Present(2125);
  CHECK(e.motion_plan().partition.has_value());
  for (const auto& was : shown.samples) {
    const auto* now_shown = ShownAs(first, was);
    CHECK(now_shown);
    if (!now_shown) continue;
    CHECK(Near(now_shown->opacity, was.opacity, .02));
    CHECK(Near(now_shown->bounds.x, was.bounds.x, 1) && Near(now_shown->bounds.width, was.bounds.width, 1));
  }
  const MotionSample* copy = nullptr;
  for (const auto& s : first.samples)
    if (s.card == cards[0].id && s.role == MotionRole::kOutgoing) copy = &s;
  CHECK(copy && copy->opacity > .5);
}
// A close, a split and the split's undo, each before the display has shown a
// frame of the one before: the last plan goes on from the frame that was shown,
// and from the tiles of the plan that was showing it, not the split's.
void AnInterruptionBeforeAnyFrameIsShownGoesOnFromTheFrameThatWas() {
  const Bounds host{18, 92, 1244, 864};
  Policy policy;
  auto desk = TiledDesk(host, policy);
  const auto cards = desk.layout().cards;
  const Id stacked = cards[4].id;
  desk.AdmitWindow(20005, cards[4].windows.back(), false, 500);
  desk.Tick(800);
  desk.ClosedWindow(cards[0].windows.back(), true, 1000);
  const auto shown = desk.Present(1100);
  CHECK(desk.ObservePresentation(shown));
  const auto closed = desk.layout();
  auto split = closed;
  Bounds pane;
  for (const auto& p : desk.Project(1100).cards)
    if (p.card == stacked) pane = p.bounds;
  CHECK(DetachStackWindow(split, stacked, 20005,
                          {stacked, DropZone::kBottom,
                           {pane.x, pane.y + pane.height / 2, pane.width, pane.height / 2}, true},
                          desk.viewport(), policy, AllocateCanvasViewport(host, Mode::kMap).bounds));
  CHECK(desk.ObserveLayout(split, 1105, MotionReason::kUndo));
  CHECK(!desk.motion_plan().partition);  // A split and a collapse make no partition.
  CHECK(desk.ObserveLayout(closed, 1110, MotionReason::kUndo));
  CHECK(desk.motion_plan().partition.has_value());
  const auto first = desk.Present(1110);
  for (const auto& was : shown.samples) {
    const auto* on = ShownAs(first, was);
    CHECK(on);
    if (!on) continue;
    CHECK(Near(on->opacity, was.opacity, .02));
    CHECK(Near(on->bounds.x, was.bounds.x, 1) && Near(on->bounds.right(), was.bounds.right(), 1));
  }
}
// A wheel changes the committed scroll, without teleporting the visible
// cascade or its hit strips. A track drag, in contrast, scrubs immediately.
void StackScrollKeepsTheShownPositionAndTheTrackScrubs() {
  Policy policy;
  Layout layout;
  layout.cards = {{1, {0, 60, 640, 830}, {1000, 2001, 2002, 2003}},
                  {2, {710, 60, 640, 830}, {1001}},
                  {3, {1420, 60, 640, 830}, {1002, 2004}}};
  layout.active = 1;
  layout.mode = Mode::kFocus;
  CanvasEngine engine(layout, policy);
  engine.SetViewport({0, 0, 1000, 700}, 0);
  engine.Perform(Action::kStackSpread, 1000);
  const auto member = [&](double now, Id window) {
    const auto spread = engine.Project(now).stack_spread;
    if (spread)
      for (const auto& entry : spread->members)
        if (entry.window == window) return entry;
    return SpreadMember{};
  };
  const auto before = member(1300, 2001);
  CHECK(before.window == 2001);
  const auto installed_overlay = engine.Project(1300);
  engine.Wheel(0, -1, 1300);
  const auto scrolled = engine.Project(1300).stack_spread;
  CHECK(scrolled && scrolled->scroll == 64);
  CHECK(member(1300, 2001).frame == before.frame);
  CHECK(member(1300, 2001).bounds == before.bounds);
  CanvasEngine clicking = engine;
  const Point on_shown_strip{before.bounds.x + before.bounds.width / 2,
                              before.bounds.y + 2};
  CHECK(clicking.PointerDown(on_shown_strip, 1, 1, 1300));
  CHECK(clicking.gesture().kind == GestureKind::kStackDrag &&
        clicking.gesture().window == 2001);
  CHECK(member(1410, 2001).frame.y != before.frame.y);
  CHECK(Near(member(1520, 2001).frame.y, before.frame.y - 64));
  // A host can still route a press through its installed overlay after the
  // engine's clock has advanced to a different scroll pose.
  CanvasEngine clicking_installed_overlay = engine;
  CHECK(!member(1520, 2001).bounds.contains(on_shown_strip));
  CHECK(clicking_installed_overlay.PointerDown(
      on_shown_strip, 1, 1, 1520, &installed_overlay));
  CHECK(clicking_installed_overlay.gesture().kind == GestureKind::kStackDrag &&
        clicking_installed_overlay.gesture().window == 2001);
  // Reversing the wheel mid-scroll preserves the drawn position and velocity.
  engine.Wheel(0, -1, 1600);
  CHECK(member(1650, 2003).window == 2003);
  const double previous = member(1649.9, 2003).frame.y;
  const double at = member(1650, 2003).frame.y;
  engine.Wheel(0, 1, 1650);
  CHECK(member(1650, 2003).window == 2003);
  CHECK(Near(member(1650, 2003).frame.y, at));
  const double next = member(1650.1, 2003).frame.y;
  CHECK(std::abs((next - at) - (at - previous)) <=
        .1 * std::abs(at - previous) + 1e-6);
  const auto settled = engine.Project(2000).stack_spread;
  CHECK(settled && settled->max_scroll > 0);
  if (!settled) return;
  const auto rail = settled->track;
  const Point middle{rail.x + rail.width / 2, rail.y + rail.height / 2};
  CHECK(engine.PointerDown(middle, 1, 1, 2000));
  const double pressed = engine.Project(2000).stack_spread->scroll;
  const Point dragged{middle.x, rail.bottom() - 1};
  engine.PointerMove(dragged, 2010);
  const auto scrubbed = engine.Project(2010).stack_spread;
  CHECK(scrubbed && scrubbed->scroll > pressed);
  engine.PointerUp(dragged, 1, 2020);
  CHECK(engine.gesture().kind == GestureKind::kIdle);
  CHECK(!engine.animating(2020));

  // Starting another spread cannot discard the sheets still gathering below.
  layout.mode = Mode::kMap;
  CanvasEngine two(layout, policy);
  two.SetViewport({0, 0, 1000, 700}, 0);
  two.Perform(Action::kStackSpread, 3000);
  CHECK(two.Project(3300).stack_spread->card == 1);
  CHECK(two.PerformForWindow(2004, Action::kStackSpread, 3300));
  const auto together = two.Project(3300);
  CHECK(together.stack_spread && together.stack_spread->card == 3);
  for (const auto& card : together.cards)
    if (card.card == 1) CHECK(card.stack_cue.edges == 0);
}

// The card puts its track outside the cascade and opens with the current top
// window's title and page strip visible, rather than at the oldest member.
void StackTrackAndOpeningUseTheCardGeometry() {
  Policy policy;
  Card card{1, {100, 100, 240, 200}, {}};
  for (Id window = 1; window <= 23; ++window) card.windows.push_back(window);
  const auto geometry = ProjectStackSpread(card, card.bounds,
                                           {0, 0, 1100, 800}, 0, policy);
  CHECK(geometry.max_scroll > 0);
  CHECK(geometry.track.width == 5);
  CHECK(geometry.track.x == geometry.bounds.right() + 8);
  Layout layout;
  layout.cards = {card};
  layout.active = card.id;
  layout.mode = Mode::kFocus;
  CanvasEngine engine(layout, policy);
  engine.SetViewport({0, 0, 1000, 800}, 0);
  engine.Perform(Action::kStackSpread, 1000);
  const auto opened = engine.Project(1300).stack_spread;
  CHECK(opened && opened->scroll > 0);
  bool top_visible = false;
  if (opened)
    for (const auto& member : opened->members)
      top_visible |= member.active && member.bounds.height >= policy.spread_step;
  CHECK(top_visible);
}

void ScrollPresentationHitsAndThumbFollowTheShownValue() {
  Policy policy;
  Card card{1, {100, 100, 240, 200}, {}};
  for (Id id = 1; id <= 23; ++id) card.windows.push_back(id);
  const Bounds viewport{0, 0, 1100, 800};
  const auto shown = ProjectStackSpread(card, card.bounds, viewport, 64,
                                        policy, 0, 32);
  CHECK(shown.scroll == 64 && shown.shown_scroll == 32);
  CHECK(shown.track_hit.contains({shown.track.x - 5, shown.track.y + 1}));
  for (const auto& member : shown.members) {
    CHECK(member.bounds.y >= shown.bounds.y);
    CHECK(member.bounds.bottom() <= shown.bounds.bottom());
    if (member.window == 2) {
      CHECK(member.frame.y == shown.bounds.y + shown.step - 32);
      CHECK(member.bounds.y == member.frame.y);
    }
  }
  const auto pane = ProjectStackSpread(card, card.bounds, viewport, 0,
                                       policy, 0, 0, Mode::kMultitask);
  CHECK(pane.track.x == pane.bounds.right() +
                           (policy.pane_gutter - policy.spread_track_width) / 2);
  for (double scroll : {-20.0, shown.max_scroll + 20}) {
    const auto edge = ProjectStackSpread(card, card.bounds, viewport, 0,
                                         policy, 0, scroll);
    CHECK(edge.thumb.y >= edge.track.y);
    CHECK(edge.thumb.bottom() <= edge.track.bottom() + 1e-6);
  }
  const auto right = ProjectStackSpread(card, {1000, 100, 240, 200}, viewport,
                                         0, policy);
  CHECK(right.track.x >= viewport.x && right.track.right() <= viewport.right());
  CHECK(right.track_hit.x >= viewport.x && right.track_hit.right() <= viewport.right());
}

void MultipleGathersKeepTheirFramesAndCanBeReopened() {
  Policy policy;
  Layout layout;
  layout.cards = {{1, {0, 60, 640, 830}, {1000, 2001, 2002, 2003}},
                  {2, {710, 60, 640, 830}, {1001, 2005}},
                  {3, {1420, 60, 640, 830}, {1002, 2004}}};
  layout.active = 1;
  layout.mode = Mode::kMap;
  CanvasEngine engine(layout, policy);
  engine.SetViewport({0, 0, 1400, 700}, 0);
  engine.Perform(Action::kStackSpread, 1000);
  const auto first = engine.Project(1300).stack_spread;
  CHECK(first && first->card == 1);
  if (!first) return;
  CHECK(engine.PerformForWindow(2004, Action::kStackSpread, 1300));
  const auto second = engine.Project(1300);
  CHECK(second.gathering_spreads.size() == 1);
  if (second.gathering_spreads.size() != 1) return;
  const auto& gather = second.gathering_spreads.front();
  CHECK(gather.card == 1 && gather.gathering && gather.track_hit == Bounds{});
  for (const auto& member : first->members) {
    const auto at = std::find_if(gather.members.begin(), gather.members.end(),
                                  [&](const auto& value) { return value.window == member.window; });
    CHECK(at != gather.members.end());
    if (at != gather.members.end()) {
      CHECK(Near(at->frame.x, member.frame.x, 1e-6));
      CHECK(Near(at->frame.y, member.frame.y, 1e-6));
      CHECK(Near(at->frame.width, member.frame.width, 1e-6));
      CHECK(Near(at->frame.height, member.frame.height, 1e-6));
    }
  }
  CHECK(engine.PerformForWindow(2005, Action::kStackSpread, 1320));
  const auto third = engine.Project(1320);
  CHECK(third.stack_spread && third.stack_spread->card == 2);
  CHECK(third.gathering_spreads.size() == 2);
  if (third.gathering_spreads.size() != 2) return;
  CHECK(third.gathering_spreads[0].card == 1 && third.gathering_spreads[1].card == 3);
  CHECK(third.gathering_spreads[0].generation < third.gathering_spreads[1].generation);
  // Reopen the older stack by pressing a sheet actually painted under it.
  CanvasEngine reopened = engine;
  const auto& old = third.gathering_spreads[0];
  CHECK(!old.members.empty());
  if (old.members.empty()) return;
  const auto& sheet = old.members.front();
  const Point press{sheet.frame.x + sheet.frame.width / 2, sheet.frame.y + 2};
  CHECK(old.clip.contains(press));
  CHECK(reopened.PointerDown(press, 1, 1, 1320));
  const auto again = reopened.Project(1320).stack_spread;
  CHECK(again && again->card == 1 && !again->gathering);
  bool found = false;
  if (again)
    for (const auto& member : again->members)
      if (member.window == sheet.window) {
        found = true;
        CHECK(Near(member.frame.x, sheet.frame.x));
        CHECK(Near(member.frame.y, sheet.frame.y));
      }
  CHECK(found);
  engine.Tick(1600);
  CHECK(engine.Project(1600).gathering_spreads.empty());
  engine.Perform(Action::kStackSpread, 1700);
  engine.Tick(2000);
  const auto settled = engine.Project(2000);
  CHECK(!settled.stack_spread && settled.gathering_spreads.empty());
  CHECK(engine.spread_motion_idle_for_testing());
}

void PromotionGatherWaitsForItsOwnSurfaceHandoff() {
  Policy policy;
  policy.wait_for_surfaces = true;
  Layout layout;
  layout.cards = {{1, {0, 60, 640, 830}, {1000, 2001}},
                  {2, {710, 60, 640, 830}, {1001, 2002}}};
  layout.active = 1;
  CanvasEngine engine(layout, policy);
  engine.SetViewport({0, 0, 1400, 700}, 0);
  const auto ready = [](CanvasEngine& e, double now) {
    const auto pending = e.surface_policy().surfaces();
    for (const auto& [window, surface] : pending) {
      if (surface.mode == SurfaceMode::kRetainPending ||
          surface.mode == SurfaceMode::kResumePending) {
        CHECK(e.surface_policy().Ready(window, surface.generation,
                                      surface.document, true));
      }
    }
    e.Tick(now);
  };
  engine.Perform(Action::kTileAll, 100);
  ready(engine, 110);
  ready(engine, 500);
  CHECK(engine.layout().mode == Mode::kMultitask);
  CHECK(engine.PerformForWindow(2001, Action::kStackSpread, 1000));
  CHECK(engine.PerformForWindow(2002, Action::kStackSpread, 1300));
  CHECK(engine.StackSpreadKey(SpreadKey::kPrevious, 1320));
  CHECK(engine.StackSpreadKey(SpreadKey::kPromote, 1340));
  CHECK(engine.active_window() == 1001);
  CHECK(engine.Present(1340).waiting);
  CHECK(engine.surface_policy().surfaces().at(1001).mode ==
        SurfaceMode::kResumePending);

  const auto gather = [](const CanvasEngine& e, Id card, double now)
      -> std::optional<StackSpread> {
    const auto shown = e.Project(now);
    if (shown.stack_spread && shown.stack_spread->gathering &&
        shown.stack_spread->card == card)
      return shown.stack_spread;
    for (const auto& spread : shown.gathering_spreads)
      if (spread.card == card) return spread;
    return {};
  };
  const auto first = gather(engine, 2, 1340);
  CHECK(first && first->members.back().window == 1001);
  CHECK(gather(engine, 1, 1340));
  if (!first) return;
  const auto first_frame = first->members.back().frame;
  // The unrelated gather advances while this promotion is still waiting.
  engine.Tick(1780);
  CHECK(engine.Present(1780).waiting);
  CHECK(!gather(engine, 1, 1780));
  const auto held = gather(engine, 2, 1780);
  CHECK(held && held->members.back().frame == first_frame);

  auto reduced = engine;
  reduced.SetReducedMotion(true, 1780);
  CHECK(!gather(reduced, 2, 1780) && !reduced.animating(1780));
  auto timed_out = engine;
  timed_out.Tick(3340);
  CHECK(!timed_out.Present(3340).waiting);
  const auto at_timeout = gather(timed_out, 2, 3340);
  CHECK(at_timeout && at_timeout->members.back().frame == first_frame);

  ready(engine, 1780);
  CHECK(!engine.Present(1780).waiting && engine.Present(1780).progress == 0);
  const auto resumed = gather(engine, 2, 1780);
  CHECK(resumed && resumed->members.back().frame == first_frame);
  const auto moving = gather(engine, 2, 1890);
  CHECK(moving && moving->members.back().frame != first_frame);
  engine.Tick(2000);
  CHECK(!gather(engine, 2, 2000));
}

void PrimaryGatherOnlyTakesPaintedPresses() {
  Policy policy;
  Layout layout;
  layout.cards = {{1, {0, 60, 640, 830}, {1000, 2001, 2002, 2003}}};
  layout.active = 1;
  layout.mode = Mode::kFocus;
  CanvasEngine engine(layout, policy);
  engine.SetViewport({0, 0, 1000, 700}, 0);
  engine.Perform(Action::kStackSpread, 1000);
  CHECK(engine.StackSpreadKey(SpreadKey::kGather, 1300));
  auto installed = engine.Project(1300);
  CHECK(installed.stack_spread && installed.stack_spread->gathering &&
        installed.gathering_spreads.empty());
  if (!installed.stack_spread || installed.stack_spread->members.empty())
    return;
  auto& spread = *installed.stack_spread;
  const auto& member = spread.members.back();
  const double left = std::max(spread.clip.x, member.frame.x);
  const double right = std::min(spread.clip.right(), member.frame.right());
  const double top = std::max(spread.clip.y, member.frame.y);
  const double bottom = std::min(spread.clip.bottom(), member.frame.bottom());
  CHECK(right - left > 2 && bottom - top > 2);
  const Point press{(left + right) / 2, (top + bottom) / 2};
  CHECK(member.frame.contains(press) && spread.clip.contains(press));
  CanvasEngine painted = engine;
  CHECK(painted.PointerDown(press, 1, 1, 1300, &installed));
  CHECK(painted.stack_spread_open());

  // The host can show a narrower clipped view of the same gathering frame.
  // A press on the hidden part must continue to the ordinary scene.
  spread.clip.width = press.x - spread.clip.x - 1;
  CHECK(spread.clip.width > 0);
  CHECK(member.frame.contains(press) && !spread.clip.contains(press));
  engine.PointerDown(press, 1, 1, 1300, &installed);
  CHECK(!engine.stack_spread_open());
}

void GatheringDuringScrollKeepsVelocityAndReducedMotionJumps() {
  Policy policy;
  Layout layout;
  layout.cards = {{1, {0, 60, 640, 830}, {1000, 2001, 2002, 2003}}};
  layout.active = 1;
  layout.mode = Mode::kFocus;
  CanvasEngine engine(layout, policy);
  engine.SetViewport({0, 0, 1000, 700}, 0);
  engine.Perform(Action::kStackSpread, 1000);
  engine.Wheel(0, -1, 1300);
  const auto top_y = [&](double now) {
    const auto spread = engine.Project(now).stack_spread;
    CHECK(spread.has_value());
    if (spread)
      for (const auto& member : spread->members)
        if (member.active) return member.frame.y;
    CHECK(false);
    return 0.0;
  };
  const double previous = top_y(1349.9), at = top_y(1350);
  engine.Perform(Action::kStackSpread, 1350);
  CHECK(Near(top_y(1350), at));
  CHECK(std::abs((top_y(1350.1) - at) - (at - previous)) <=
        .1 * std::abs(at - previous) + 1e-6);
  policy.reduced_motion = true;
  CanvasEngine reduced(layout, policy);
  reduced.SetViewport({0, 0, 1000, 700}, 0);
  reduced.Perform(Action::kStackSpread, 1000);
  reduced.Wheel(0, -1, 1300);
  const auto jumped = reduced.Project(1300).stack_spread;
  CHECK(jumped && jumped->scroll == 64 && jumped->shown_scroll == 64);
  CHECK(!reduced.animating(1300));
}

}  // namespace
void TilingFansTheStackOutOnAnIndependentSpring() {
  Policy policy;
  auto engine = ThreePanes(policy, {102, 103, 105});
  const Bounds stack{604, 8, 290, 684};
  const auto old_frame = engine.Present(0);
  CHECK(engine.PerformForWindow(105, Action::kTileStack, 1000));
  const auto& plan = engine.motion_plan();
  CHECK(plan.reason == MotionReason::kTile && plan.curve == MotionCurve::kSettlingSpring &&
        plan.constraint == MotionConstraint::kIndependent && !plan.partition &&
        plan.duration_ms == 220);
  CHECK(std::string(MotionReasonName(plan.reason)) == "tile");
  const auto first = engine.Present(1000);
  const auto middle = engine.Present(1110);
  const auto end = engine.Present(1220);
  CHECK(!first.edit_ready && !middle.edit_ready && end.edit_ready);
  CHECK(first.samples.size() == 5 && first.samples.back().window == 105);
  CHECK(middle.samples.size() == 5 && middle.samples.back().window == 105);
  const auto sample = [](const MotionFrame& frame, Id window) {
    return std::ranges::find(frame.samples, window, &MotionSample::window);
  };
  const std::array<std::pair<Id, Bounds>, 3> slots{{
      {105, {604, 8, 290, 223}},
      {103, {604, 239, 290, 223}},
      {102, {604, 470, 290, 222}},
  }};
  for (const auto& [window, slot] : slots) {
    const auto start = sample(first, window);
    const auto moving = sample(middle, window);
    const auto landed = sample(end, window);
    CHECK(start != first.samples.end() && moving != middle.samples.end() &&
          landed != end.samples.end());
    if (start == first.samples.end() || moving == middle.samples.end() ||
        landed == end.samples.end()) continue;
    CHECK(start->bounds == stack && start->opacity == 1 && start->role == MotionRole::kPane);
    CHECK(moving->bounds != stack && moving->bounds != landed->bounds);
    CHECK(landed->bounds == slot);
  }
  for (Id window : {101, 104}) {
    const auto before = sample(old_frame, window);
    const auto moving = sample(middle, window);
    CHECK(before != old_frame.samples.end() && moving != middle.samples.end() &&
          moving->bounds == before->bounds && !moving->frozen);
  }
  const auto native = ExportIndependentMotion(plan);
  CHECK(native && native->size() == 5 && native->back().track.to.window == 105);
  CHECK(engine.ObservePresentation(middle) && engine.ObservePresentation(end));
  CHECK(engine.CompleteMotion(plan.generation, 1220) && !engine.animating(1220));

  policy.reduced_motion = true;
  auto reduced = ThreePanes(policy, {102, 103, 105});
  CHECK(reduced.PerformForWindow(105, Action::kStackSpread, 100));
  reduced.Perform(Action::kTileStack, 200);
  CHECK(!reduced.animating(200) && reduced.Present(200).edit_ready &&
        reduced.layout().cards.size() == 5 && !reduced.Project(200).stack_spread);
}

void TilingAnInterruptedPromotionKeepsEachAppliedSample() {
  auto engine = ThreePanes(Policy{}, {102, 103, 105});
  CHECK(engine.PerformForWindow(105, Action::kStackSpread, 100));
  CHECK(engine.StackSpreadKey(SpreadKey::kPrevious, 400));
  CHECK(engine.StackSpreadKey(SpreadKey::kPromote, 500));
  CHECK(engine.active_window() == 103);
  const auto shown = engine.Present(530);
  CHECK(engine.ObservePresentation(shown, 1.25));
  const auto raster = QuantizeMotionBounds(shown, 1.25);
  CHECK(raster);
  if (!raster) return;
  const auto pane = std::ranges::find(raster->samples, Id{103}, &MotionSample::window);
  const auto outgoing = std::ranges::find(raster->samples, Id{105}, &MotionSample::window);
  CHECK(pane != raster->samples.end() && outgoing != raster->samples.end());
  if (pane == raster->samples.end() || outgoing == raster->samples.end()) return;
  CHECK(pane->card == 2 && pane->role == MotionRole::kPane &&
        pane->opacity_velocity > 0);
  CHECK(outgoing->card == 2 && outgoing->role == MotionRole::kOutgoing &&
        outgoing->opacity > 0 && outgoing->opacity != pane->opacity &&
        outgoing->opacity_velocity < 0);
  CHECK(std::ranges::count(raster->samples, Id{102}, &MotionSample::window) == 0);

  CHECK(engine.PerformForWindow(103, Action::kTileStack, 540));
  const auto first = engine.Present(540);
  CHECK(first.samples.size() == 5 && first.samples.back().window == 103);
  for (Id window : {102, 103, 105}) {
    CHECK(std::ranges::count(first.samples, window, &MotionSample::window) == 1);
    const auto sample = std::ranges::find(first.samples, window, &MotionSample::window);
    const auto& before = window == 105 ? *outgoing : *pane;
    const auto* owner = WindowCard(engine.layout(), window);
    CHECK(sample != first.samples.end() && owner && sample->card == owner->id &&
          sample->role == MotionRole::kPane);
    if (sample == first.samples.end()) continue;
    CHECK(sample->bounds == before.bounds && sample->velocity == before.velocity);
    CHECK(sample->opacity == before.opacity &&
          sample->opacity_velocity == before.opacity_velocity);
  }
}

int main() {
  VisualMapSpacingShapesLivePagesAndPreservesRetainedExtents();
  MapSpacingPreservesAStackCountThatFitsAtTheBaselineInset();
  WholeStackDropsNeverCaptureTheHiddenMember();
  Curves();Partitions();MapMotion();Engine();NavigationAndGrab();NestedAndRetargetedPartitions();
  EndingMotionEarlyResumesTheSameNativePage();
  ReplacementBeforeItsFirstPresentationKeepsTheDisplayedOrigin();
  ReceiptOrderCanMaterializeAnOlderCurvePoseAfterCancellation();
  WorkspaceHistoryAndAcceptedObservations();
  NativeLiveMotionRetainsSourcesAndResumesAtTheEndpoint();
  FocusingTheOpeningPageKeepsItsLiveSurface();
  NativeInputUsesTheAppliedFrameDuringAndAfterAClockDeadline();
  NativeDividerGrabMaterializesThePresentedPartition();
  AdjacentResizeHandlesCannotStealInputInsideAnotherPane();
  NativeRevealPromotesTheExactOwnerAndPreservesItsWorkingPane();
  UnaffectedPanesStayLiveDuringStackChanges();
  RendererGridObservationsPreserveEndpointsAndInterruption();
  NativeSceneReceiptsValidateTheActualRendererGrid();
  ChromeGeometryPreservesTargetsAcrossMapRowsAndMotion();
  NativeWindowGeometryKeepsComponentsAndInputInTheirBands();
  IndependentExportsMatchTheReferenceSampler();
  StationaryStackPartitionsExportWithoutDecouplingMovingEdges();
  FocusDockPartitionNeedsNoGutters();
  RetargetedDividerVelocityUsesTheMeasuredGap();
  MotionCurvesMatchTheDesignSystem();
  MotionSamplesAreBitIdenticalAcrossCompilers();
  InterruptedMotionKeepsItsVelocityAndItsBound();
  ChannelsStopAndRestartCleanly();
  SettlingSpringFitsTheMotionEnvelope();
  ShiftedChannelsKeepTheirVelocity();
  StackSpreadGatherPromoteAndLiftMotion();
  GatheringKeepsTheStackControlUnpressedUntilItIsPressed();
  APressDuringAGatherBelongsToTheMembersDrawnUnderIt();
  NestedInputsRetargetOnceAtTheOutermostTime();
  ASettledGatherLeavesNoChannelsBehind();
  PressesDuringAnOpeningLandWhereTheCascadeWillRest();
  ALinkChangeDuringAGatherKeepsTheMembersWhereTheyAre();
  PullOutStackOntoAndDimmingMotion();
  TheDragGhostAndDropTargetFollowTheCards();
  MarqueeProposesAndCommitsTheSameWorkingSet();
  ADividerSettlesOnTheSpringAndKeepsBothPanesAtTheirMinimums();
  InterruptedDividersCarryTheirVelocity();
  ADividerSpringingTowardTheLeadingPaneKeepsItAtItsMinimum();
  AnInterruptedDividerStillHoldsThePaneItIsPushedTowardAtItsMinimum();
  SplitAndSwapCommitsMoveOnTheSpring();
  MemberFacesFadeInAsASpreadOpens();
  DimmingFollowsTheGestureThatLeavesWindowsAlone();
  AWindowSpringingAcrossMapDoesNotPushItsNeighbours();
  TheStackOntoEdgeRestartsOnEachTargetAndFollowsEligibility();
  FadesStayWithinTheirRangeUnderRapidInput();
  ACollapsingPaneKeepsItsEdgeToTheLastFrame();
  ASecondCloseMidCollapseLeavesNoCopyOverALivePane();
  RetargetsGoOnFromTheTilesTheyWereShownOn();
  RetargetsKeepEveryPaneWhereItWasShownAndMovingAsItWas();
  ARowClosingWithAllItsPanesKeepsTheirWidths();
  ADockedGroupInFocusGoesOnFromTheTilesOfItsCollapse();
  APaneRestingAtItsMinimumIsHeldWhenAnOuterDividerIsPushed();
  APaneAtItsMinimumInASplitThatLeavesGoesWithIt();
  APlanThatWaitedForItsSurfacesKeepsItsTilesWhenInterrupted();
  AnInterruptionBeforeAnyFrameIsShownGoesOnFromTheFrameThatWas();
  NestedDividersKeepEveryPaneAtItsMinimumWhileTheOuterOnesSpring();
  AnOutlineFadingOutDoesNotLeakIntoTheNextDrag();
  AChangeOfEligibilityMidFadeJumpsNothing();
  ATargetNothingTakesIsDimmedAsTheOthersAre();
  ASpreadOpenedBeyondTheScreenStillSpotlightsItsStack();
  ACardClosedMidFadeLeavesNoDimBehind();
  AFollowingWindowIsNotPinnedByACrossfade();
  ADropBoxMovesWithItsTargetDuringASlide();
  TheStackOntoEdgeIsTheNextOneDownForEveryStackSize();
  AnInvalidPullOutSpringsBackAndAValidOneLandsWhereItsGhostWas();
  ReducedMotionTurnedOnMidFadeStopsTheDropTargetAndItsGhost();
  CrossfadesOfSpringCommitsTakeOneTwentyMillisecondsOnTheEase();
  StackScrollKeepsTheShownPositionAndTheTrackScrubs();
  StackTrackAndOpeningUseTheCardGeometry();
  ScrollPresentationHitsAndThumbFollowTheShownValue();
  MultipleGathersKeepTheirFramesAndCanBeReopened();
  PromotionGatherWaitsForItsOwnSurfaceHandoff();
  PrimaryGatherOnlyTakesPaintedPresses();
  GatheringDuringScrollKeepsVelocityAndReducedMotionJumps();
  TilingFansTheStackOutOnAnIndependentSpring();
  TilingAnInterruptedPromotionKeepsEachAppliedSample();
  FittingAFocusPageAccountsForWrappedMapTitleRows();
  FramingKeepsMapAndUsesTheNotificationEase();
  std::cout<<checks<<" motion checks, "<<failures<<" failures\n";
  return failures ? 1 : 0;
}
