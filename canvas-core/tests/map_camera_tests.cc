#include "canvas_core/canvas_engine.h"
#include "canvas_core/map_camera.h"
#include "canvas_core/presentation_ledger.h"
#include "canvas_core/workspace_layout.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>

using namespace holodesk::canvas;
namespace {
int checks=0,failures=0;
#define CHECK(value) do { ++checks; if (!(value)) { ++failures; \
  std::cerr<<__LINE__<<": " #value "\n"; } } while (false)
bool Near(double a,double b) { return std::abs(a-b)<1e-6; }
Layout Scene() {
  Layout scene;scene.cards={{1,{100,100,740,830},{11}}};
  scene.active=1;scene.next_id=20;return scene;
}
void CompositionPreservesWindowCurvesAndPhysicalVelocity() {
  const Bounds viewport{0,0,1237,811};
  Policy policy;
  const auto source=Scene();auto target=source;
  target.cards.front().bounds.width+=300;
  const auto plan=BuildMotionPlan(source,StaticMotionFrame(source,viewport,policy,1000),
      target,viewport,policy,MotionReason::kSettle,1,1000);
  const CameraMotion returning{2,1000,700,.01,{100,0,0},MotionCurve::kSpring};
  const auto sample=[&](double now) {
    return ComposeMapCamera(SampleMotionPlan(plan,now),viewport,
        SampleMapCameraPose({15,100},&returning,-1,now));
  };
  for(double now=1010;now<1700;now+=7) {
    const auto base=SampleMotionPlan(plan,now),combined=sample(now);
    CHECK(combined.camera && ValidMapCameraPose(*combined.camera));
    CHECK(combined.generation==plan.generation);
    CHECK(combined.progress==base.progress);
    CHECK(combined.samples.front().bounds.width==base.samples.front().bounds.width);
    CHECK(combined.samples.front().bounds.height==base.samples.front().bounds.height);
    const auto again=ComposeMapCamera(combined,viewport,*combined.camera);
    CHECK(again.samples.front().bounds==combined.samples.front().bounds);
    CHECK(again.samples.front().velocity==combined.samples.front().velocity);
    const double derivative=(sample(now+.001).samples.front().bounds.y-
                             sample(now-.001).samples.front().bounds.y)*500000;
    CHECK(std::abs(derivative-combined.samples.front().velocity.y)<.001);
    CHECK(combined.animating==(base.animating || combined.camera->active));
    const auto raster=QuantizeMotionBounds(combined,1);
    CHECK(raster && ValidatePresentedFrame(plan,*raster,1));
  }
  CHECK(sample(1300).progress==1 && sample(1300).animating);
  CHECK(!sample(1700).animating);
  const auto quiet=SampleMapCameraPose({0,10},nullptr,2000,2050);
  CHECK(quiet.active && quiet.deadline_ms==2820);
  auto physical=sample(1300);
  PresentationLedger ledger(4);
  ledger.Reset(23);
  CHECK(ledger.RecordNativeLayers(10,physical));
  const auto receipt=ledger.Present({23,10,1400});
  CHECK(receipt && receipt->camera &&
        receipt->camera->position.x==physical.camera->position.x &&
        receipt->camera->position.y==physical.camera->position.y);
  CHECK(receipt && receipt->time_ms==physical.time_ms);
  physical.camera->velocity.x=std::numeric_limits<double>::infinity();
  CHECK(!ledger.RecordNativeLayers(11,physical));
  auto bad=quiet;bad.position.y=kBandHeight;CHECK(!ValidMapCameraPose(bad));
  bad=quiet;bad.velocity.y=std::numeric_limits<double>::infinity();
  CHECK(!ValidMapCameraPose(bad));
}
void DelayedCameraGrabPreservesBothScreenAndAuthoredPosition() {
  for(double pixels:{0.,1.,2.}) for(double wheel:{-2.,2.})
    for(double shown_time:{1350.,1500.}) {
    Policy policy;policy.resize_outset=14;policy.resize_inside=10;policy.resize_target=56;
    CanvasEngine engine(Scene(),policy);engine.SetViewport({0,0,1400,952},0);
    engine.Wheel(0,wheel,1000);engine.Tick(1200);
    CHECK(engine.ResizeWindowByKeyboard(11,{300,0},1210));
    engine.Tick(shown_time);
    const auto logical=engine.Present(shown_time);
    const auto shown=pixels>0 ? *QuantizeMotionBounds(logical,pixels) : logical;
    const auto bounds=shown.samples.front().bounds;
    const double world_y=engine.layout().cards.front().bounds.y;
    CHECK(engine.ObservePresentationReceipt(shown,1,pixels));
    const double input_time=shown_time+40;engine.Tick(input_time);
    engine.PointerDown({bounds.right()-6,bounds.bottom()-6},1,1,input_time);
    CHECK(engine.gesture().kind==GestureKind::kMapResize);
    const auto after=engine.Present(input_time);
    const auto rendered=pixels>0 ? *QuantizeMotionBounds(after,pixels) : after;
    CHECK(Near(rendered.samples.front().bounds.y,bounds.y));
    CHECK(Near(engine.layout().cards.front().bounds.y,world_y));
    CHECK(!engine.camera_motion());
  }
}
void CameraOnlyFramesHaveAnObservableGenerationAndEndpoint() {
  for(bool reduced:{false,true}) {
    Policy policy;policy.reduced_motion=reduced;
    CanvasEngine engine(Scene(),policy);engine.SetViewport({0,0,1237,811},0);
    engine.Wheel(0,1,1000);
    const auto generation=engine.motion_plan().generation;
    CHECK(generation!=0);
    const auto held=engine.Present(1050);
    CHECK(held.progress==1 && held.animating && held.camera && held.camera->active);
    CHECK(engine.ObservePresentationReceipt(*QuantizeMotionBounds(held,1),1,1));
    CHECK(!engine.CompleteMotion(generation,1050));
    engine.AdvanceCamera(1120);
    const auto returning=engine.Present(1300);
    CHECK(returning.generation==generation);
    CHECK(engine.ObservePresentationReceipt(*QuantizeMotionBounds(returning,1),2,1));
    CHECK(returning.animating==!reduced);
    engine.AdvanceCamera(1900);
    const auto end=engine.Present(1900);
    CHECK(!end.animating && end.camera && !end.camera->active);
    CHECK(end.camera->position.y==0);
    CHECK(engine.ObservePresentationReceipt(*QuantizeMotionBounds(end,1),3,1));
    CHECK(engine.CompleteMotion(end.generation,1900));
    CHECK(engine.layout().cards==Scene().cards);
    engine.Wheel(0,1,2000);
    CHECK(engine.ObservePresentationReceipt(*QuantizeMotionBounds(end,1),4,1));
    CHECK(!engine.CompleteMotion(end.generation,2000));
  }
}
void CameraOnlyGripDoesNotAuthorRoundedPageBounds() {
  for(double pixels:{1.,2.}) for(double wheel:{-2.,2.}) {
    auto scene=Scene();scene.cards.push_back({2,{10000,300,640,830},{12}});
    CanvasEngine engine(scene);engine.SetViewport({0,0,1237,811},0);
    engine.Wheel(0,wheel,1000);engine.Tick(1200);
    const auto shown=*QuantizeMotionBounds(engine.Present(1220),pixels);
    CHECK(engine.ObservePresentationReceipt(shown,1,pixels));
    engine.Tick(1260);
    const auto pane=shown.samples.front().bounds;
    engine.PointerDown({pane.right()-3,pane.bottom()-3},1,1,1260);
    CHECK(engine.gesture().kind==GestureKind::kMapResize);
    CHECK(engine.layout().cards==scene.cards);
    const auto after=*QuantizeMotionBounds(engine.Present(1260),pixels);
    for(size_t i=0;i<after.samples.size();++i)
      CHECK(after.samples[i].bounds==shown.samples[i].bounds);
  }
}
void RestorationKeepsAuthoredPixelsAndMaterializesRealMovement() {
  const Bounds viewport{.25,.25,1237.2,811.6};const Point camera{37,50};
  const Bounds authored{100.25,74.125,743.875,831.25};
  for(double pixels:{1.,2.}) {
    MotionFrame frame;MotionSample pane;
    pane.bounds=ProjectMap(authored,viewport,camera.x,camera.y);frame.samples={pane};
    const auto shown=QuantizeMotionBounds(frame,pixels)->samples.front().bounds;
    const auto restored=RestoreMapWorldBounds(authored,shown,viewport,camera,pixels);
    CHECK(restored && *restored==authored);
    auto moved=authored;moved.x+=150;moved.y+=180;moved.width+=50;
    frame.samples.front().bounds=ProjectMap(moved,viewport,camera.x,camera.y);
    const auto actual=QuantizeMotionBounds(frame,pixels)->samples.front().bounds;
    const auto changed=RestoreMapWorldBounds(authored,actual,viewport,camera,pixels);
    CHECK(changed && !Near(changed->y,authored.y));
    if(changed) {
      frame.samples.front().bounds=ProjectMap(*changed,viewport,camera.x,camera.y);
      CHECK(QuantizeMotionBounds(frame,pixels)->samples.front().bounds==actual);
    }
  }
  const double inset = Policy{}.map_card_inset;
  MotionFrame inset_frame;
  MotionSample inset_pane;
  inset_pane.bounds=ProjectMapCard(authored,viewport,camera.x,camera.y,inset);
  inset_frame.samples={inset_pane};
  for(double pixels:{1.,2.}) {
    inset_frame.samples.front().bounds=ProjectMapCard(authored,viewport,
        camera.x,camera.y,inset);
    const auto shown=QuantizeMotionBounds(inset_frame,pixels)->samples.front().bounds;
    const auto restored=RestoreMapWorldBounds(authored,shown,viewport,camera,pixels,inset);
    CHECK(restored && *restored==authored);
    const auto moved=Bounds{authored.x+150,authored.y+180,
                            authored.width+50,authored.height};
    inset_frame.samples.front().bounds=ProjectMapCard(moved,viewport,
        camera.x,camera.y,inset);
    const auto actual=QuantizeMotionBounds(inset_frame,pixels)->samples.front().bounds;
    const auto changed=RestoreMapWorldBounds(authored,actual,viewport,camera,pixels,inset);
    CHECK(changed && !Near(changed->y,authored.y));
    if(changed) {
      inset_frame.samples.front().bounds=ProjectMapCard(*changed,viewport,
          camera.x,camera.y,inset);
      CHECK(QuantizeMotionBounds(inset_frame,pixels)->samples.front().bounds==actual);
    }
  }
  CHECK(!RestoreMapWorldBounds(authored,{0,0,10,10},viewport,camera,-1));
  CHECK(!RestoreMapWorldBounds(authored,{0,0,10,10},{},camera,1));
  CHECK(!RestoreMapWorldBounds(authored,{0,0,10,10},viewport,camera,
      std::numeric_limits<double>::infinity()));
}
// A steady leftward drag: 24 DIPs every 8 ms is 3000 DIPs per second.
MapPanVelocity SteadyPan(double start_ms=0) {
  MapPanVelocity pan;
  for(int i=0;i<=8;++i) pan.Sample({800.-24*i,600},start_ms+8*i);
  return pan;
}
void ReleaseVelocityFollowsOnlyRecentPointerMotion() {
  CHECK(Near(SteadyPan().ReleaseX(64),-3000));
  auto rested=SteadyPan();rested.Sample({608,600},64+kMapPanVelocityWindowMs+1);
  CHECK(rested.ReleaseX(64+kMapPanVelocityWindowMs+1)==0);
  auto paused=SteadyPan();paused.Sample({608,600},84);
  CHECK(paused.ReleaseX(84)<0 && paused.ReleaseX(84)>-3000);
  // Older, faster travel outside the window does not inflate a slow release.
  MapPanVelocity slowing;
  for(int i=0;i<=10;++i) slowing.Sample({1000.-60*i,600},8.*i);
  for(int i=1;i<=10;++i) slowing.Sample({400.-4*i,600},80+8.*i);
  CHECK(Near(slowing.ReleaseX(160),-500));
  // Queued events handled in one burst carry no measurable time span.
  MapPanVelocity burst;
  for(int i=0;i<6;++i) burst.Sample({800.-40*i,600},1000+.2*i);
  CHECK(burst.ReleaseX(1001)==0);
  MapPanVelocity invalid=SteadyPan();
  invalid.Sample({std::numeric_limits<double>::infinity(),600},70);
  invalid.Sample({0,600},std::numeric_limits<double>::quiet_NaN());
  invalid.Sample({0,600},10);
  CHECK(Near(invalid.ReleaseX(64),-3000));
  CHECK(invalid.ReleaseX(std::numeric_limits<double>::infinity())==0);
  CHECK(MapPanVelocity{}.ReleaseX(10)==0);
}
void GlideLeavesAtReleaseVelocityAndLandsAtRest() {
  const Bounds viewport{0,0,1237,811};const double scale=MapScale(viewport);
  const auto glide=PlanMapCameraGlide(10,-3000,viewport,1000);
  CHECK(glide);
  if(!glide) return;
  CHECK(glide->start_ms==1000 && glide->duration_ms==kMapCameraReturnMs);
  CHECK(glide->x.from==10 && Near(glide->x.velocity,3000/scale));
  CHECK(Near(glide->x.to,10+3000/scale*kMapCameraReturnMs/1000/3));
  const auto start=SampleCameraGlide(*glide,1000);
  CHECK(start.value==10 && Near(start.velocity,3000/scale));
  double previous=10,speed=start.velocity;
  for(double now=1007;now<1700;now+=7) {
    const auto sample=SampleCameraGlide(*glide,now);
    CHECK(sample.value>previous && sample.value<glide->x.to);
    CHECK(sample.velocity>0 && sample.velocity<speed);
    previous=sample.value;speed=sample.velocity;
  }
  const auto end=SampleCameraGlide(*glide,1700);
  CHECK(end.value==glide->x.to && end.velocity==0);
  CHECK(SampleCameraGlide(*glide,5000).value==glide->x.to);
  const auto right=PlanMapCameraGlide(10,3000,viewport,1000);
  CHECK(right && Near(right->x.to-10,10-glide->x.to));
  // Speed and therefore travel are bounded, whatever the measured velocity.
  const auto fast=PlanMapCameraGlide(0,-1e9,viewport,0);
  CHECK(fast && Near(fast->x.velocity,kMapGlideMaximumSpeed/scale));
  CHECK(!PlanMapCameraGlide(0,-.9*kMapGlideMinimumSpeed,viewport,0));
  CHECK(!PlanMapCameraGlide(0,0,viewport,0));
  CHECK(!PlanMapCameraGlide(0,std::numeric_limits<double>::quiet_NaN(),viewport,0));
  CHECK(!PlanMapCameraGlide(std::numeric_limits<double>::infinity(),-3000,viewport,0));
  CHECK(!PlanMapCameraGlide(0,-3000,viewport,std::numeric_limits<double>::infinity()));
  CHECK(!PlanMapCameraGlide(0,-3000,{0,0,1237,0},0));
}
void PoseCarriesTheGlideBesideTheVerticalReturn() {
  const Bounds viewport{0,0,1237,811};
  const auto glide=*PlanMapCameraGlide(10,-3000,viewport,1000);
  const CameraMotion returning{2,1000,kMapCameraReturnMs,.01,{100,0,0},MotionCurve::kSpring};
  const auto pose=SampleMapCameraPose({10,100},&returning,-1,1100,&glide);
  CHECK(pose.active && ValidMapCameraPose(pose));
  CHECK(pose.position.x==SampleCameraGlide(glide,1100).value);
  CHECK(pose.velocity.x==SampleCameraGlide(glide,1100).velocity);
  CHECK(pose.position.y==SampleCameraMotion(returning,1100).value);
  CHECK(pose.deadline_ms==1000+kMapCameraReturnMs);
  const auto alone=SampleMapCameraPose({10,0},nullptr,-1,1100,&glide);
  CHECK(alone.active && alone.position.y==0 && alone.velocity.y==0);
  CHECK(alone.deadline_ms==1000+kMapCameraReturnMs);
  const auto landed=SampleMapCameraPose({10,0},nullptr,-1,1700,&glide);
  CHECK(!landed.active && landed.position.x==glide.x.to && landed.velocity.x==0);
}
// Middle-drag the background left at 3000 DIPs/s, rising 2 DIPs per sample.
Point FlickBackground(CanvasEngine& engine,double start_ms) {
  Point p{800,600};
  engine.PointerDown(p,2,1,start_ms);
  for(int i=1;i<=8;++i) {
    p.x-=24;p.y-=2;
    engine.PointerMove(p,start_ms+8*i);
  }
  return p;
}
void PanReleaseGlidesHorizontallyAndLandsAtRest() {
  // Engines draw Map inside the canvas margins; measure at that scale.
  const Bounds viewport{0,0,1237,811};
  const double scale=MapScale(AllocateCanvasViewport(viewport,Mode::kMap).bounds);
  CanvasEngine engine(Scene());engine.SetViewport(viewport,0);
  const auto original=engine.layout();
  const auto p=FlickBackground(engine,1000);
  CHECK(engine.gesture().kind==GestureKind::kMapPan);
  const double released=engine.layout().camera_x;
  CHECK(engine.layout().camera_y>0);
  engine.PointerUp(p,2,1072);
  CHECK(engine.gesture().kind==GestureKind::kIdle);
  CHECK(engine.animating(1072));
  const auto first=engine.Present(1072);
  CHECK(first.camera && first.camera->active && first.camera->position.x==released);
  // The camera leaves at the pointer's speed, opposite the pointer, as it
  // followed the drag. A release just after the last sample keeps most of it.
  CHECK(first.camera->velocity.x>.8*3000/scale && first.camera->velocity.x<=3000/scale);
  CHECK(first.camera->deadline_ms==1072+kMapCameraReturnMs);
  const double landing=released+first.camera->velocity.x*kMapCameraReturnMs/1000/3;
  CHECK(engine.ObservePresentationReceipt(*QuantizeMotionBounds(first,1),1,1));
  CHECK(!engine.CompleteMotion(first.generation,1072));
  double previous=released;
  Id receipt=1;
  for(double now=1088;now<1072+kMapCameraReturnMs;now+=16) {
    engine.Tick(now);
    const auto frame=engine.Present(now);
    CHECK(frame.camera && ValidMapCameraPose(*frame.camera));
    CHECK(frame.camera->position.x>previous && frame.camera->position.x<landing);
    CHECK(std::abs(frame.camera->position.y)<=kMapVerticalMargin);
    CHECK(engine.layout().camera_x==frame.camera->position.x);
    const auto raster=QuantizeMotionBounds(frame,1);
    CHECK(raster && ValidatePresentedFrame(engine.motion_plan(),*raster,1));
    CHECK(raster && engine.ObservePresentationReceipt(*raster,++receipt,1));
    previous=frame.camera->position.x;
  }
  const double end=1072+kMapCameraReturnMs;
  engine.Tick(end);
  CHECK(!engine.animating(end));
  CHECK(Near(engine.layout().camera_x,landing) && engine.layout().camera_y==0);
  const auto rest=engine.Present(end);
  CHECK(rest.camera && !rest.camera->active && rest.camera->velocity.x==0);
  CHECK(engine.ObservePresentationReceipt(*QuantizeMotionBounds(rest,1),++receipt,1));
  CHECK(engine.CompleteMotion(rest.generation,end));
  engine.Tick(end+500);
  CHECK(Near(engine.layout().camera_x,landing));
  // Camera travel is navigation: authored windows and history are untouched.
  CHECK(engine.layout().cards==original.cards);
  const auto landed=engine.layout();
  engine.Perform(Action::kUndo,end+600);
  CHECK(engine.layout()==landed);
}
void HeldReleaseDoesNotGlide() {
  for(double rest:{kMapPanVelocityWindowMs+1,200.}) {
    CanvasEngine engine(Scene());engine.SetViewport({0,0,1237,811},0);
    const auto p=FlickBackground(engine,1000);
    const double held=engine.layout().camera_x;
    engine.PointerUp(p,2,1064+rest);
    CHECK(!engine.Present(1064+rest).camera->active ||
          engine.Present(1064+rest).camera->velocity.x==0);
    for(double now=1080+rest;now<2400;now+=16) engine.Tick(now);
    CHECK(engine.layout().camera_x==held && engine.layout().camera_y==0);
  }
  // A click on the background is not a throw.
  CanvasEngine click(Scene());click.SetViewport({0,0,1237,811},0);
  const double camera=click.layout().camera_x;
  click.PointerDown({800,600},2,1,1000);click.PointerUp({802,600},2,1004);
  click.Tick(2000);
  CHECK(click.layout().camera_x==camera && !click.animating(2000));
}
void ReducedMotionStopsAtRelease() {
  Policy policy;policy.reduced_motion=true;
  CanvasEngine engine(Scene(),policy);engine.SetViewport({0,0,1237,811},0);
  const auto p=FlickBackground(engine,1000);
  const double released=engine.layout().camera_x;
  engine.PointerUp(p,2,1072);
  CHECK(!engine.animating(1072));
  CHECK(engine.layout().camera_x==released && engine.layout().camera_y==0);
}
void EnablingReducedMotionSettlesAnActiveCameraWithoutCancellingInput() {
  const Bounds viewport{0, 0, 1237, 811};
  CanvasEngine reference(Scene()), engine(Scene());
  for (auto* current : {&reference, &engine}) {
    current->SetViewport(viewport, 0);
    current->PointerUp(FlickBackground(*current, 1000), 2, 1072);
    current->Tick(1200);
    CHECK(current->animating(1200));
  }
  reference.Tick(3000);
  engine.SetReducedMotion(true, 1200);
  CHECK(!engine.animating(1200));
  CHECK(engine.layout() == reference.layout());

  const auto point = FlickBackground(engine, 3200);
  CHECK(engine.gesture().kind == GestureKind::kMapPan);
  engine.SetReducedMotion(false, 3270);
  engine.SetReducedMotion(true, 3270);
  CHECK(engine.gesture().kind == GestureKind::kMapPan);
  engine.PointerUp(point, 2, 3272);
  CHECK(!engine.animating(3272));
  CHECK(engine.layout().camera_y == 0);
}
void NewInputStopsTheGlideWhereItIs() {
  // Engines draw Map inside the canvas margins; measure at that scale.
  const Bounds viewport{0,0,1237,811};
  const double scale=MapScale(AllocateCanvasViewport(viewport,Mode::kMap).bounds);
  // The second window enters from the right while the camera glides.
  auto scene=Scene();scene.cards.push_back({2,{3000,100,740,830},{12}});
  const auto gliding=[&] {
    CanvasEngine engine(scene);engine.SetViewport(viewport,0);
    engine.PointerUp(FlickBackground(engine,1000),2,1072);
    engine.Tick(1200);
    return engine;
  };
  {  // A new background press holds the presented camera and starts a pan.
    auto engine=gliding();
    const double shown=engine.Present(1230).camera->position.x;
    CHECK(shown>engine.layout().camera_x);
    engine.PointerDown({600,600},2,1,1230);
    CHECK(engine.gesture().kind==GestureKind::kMapPan);
    CHECK(engine.layout().camera_x==shown);
    engine.PointerUp({600,600},2,1240);
    for(double now=1256;now<2400;now+=16) engine.Tick(now);
    CHECK(engine.layout().camera_x==shown && !engine.animating(2400));
  }
  {  // A press on a window's title stops the camera before moving the window.
    auto engine=gliding();
    const auto shown=engine.Present(1230);
    const auto cards=engine.ProjectFrame(shown).cards;
    const auto pane=std::find_if(cards.begin(),cards.end(),[](auto& c){return c.card==2;});
    CHECK(pane!=cards.end() && pane->bounds.x>0 && pane->bounds.right()<viewport.right());
    if(pane==cards.end()) return;
    const Point title{pane->hits.title.x+10,pane->hits.title.y+10};
    engine.PointerDown(title,1,1,1230);
    CHECK(engine.gesture().kind==GestureKind::kMapMove && engine.gesture().card==2);
    CHECK(engine.layout().camera_x==shown.camera->position.x);
    for(size_t i=0;i<scene.cards.size();++i) {
      const auto a=engine.layout().cards[i].bounds,b=scene.cards[i].bounds;
      CHECK(Near(a.x,b.x) && Near(a.y,b.y) && Near(a.width,b.width) && Near(a.height,b.height));
    }
    engine.PointerUp(title,1,1240);
    for(double now=1256;now<2400;now+=16) engine.Tick(now);
    CHECK(engine.layout().camera_x==shown.camera->position.x);
  }
  {  // Wheel input takes over from the clock's camera and gains no glide.
    auto engine=gliding();
    const double shown=engine.Present(1230).camera->position.x;
    engine.Wheel(1,0,1230);
    const double wheeled=shown-60/std::max(.05,scale);
    CHECK(Near(engine.layout().camera_x,wheeled));
    CHECK(engine.Present(1230).camera->velocity.x==0);
    for(double now=1256;now<2400;now+=16) engine.Tick(now);
    CHECK(Near(engine.layout().camera_x,wheeled) && !engine.animating(2400));
  }
  {  // Leaving Map stops the camera; returning finds it where it stopped.
    auto engine=gliding();
    const double shown=engine.Present(1230).camera->position.x;
    engine.Perform(Action::kFocus,1230);
    CHECK(engine.layout().mode==Mode::kFocus);
    CHECK(Near(engine.layout().camera_x,shown));
    engine.Perform(Action::kMap,1600);
    for(double now=1616;now<2400;now+=16) engine.Tick(now);
    CHECK(Near(engine.layout().camera_x,shown) && !engine.animating(2400));
  }
}
void GlidePresentsExactlyTheWindowsOnScreen() {
  // Map omits a window only while its bounds at the presented camera miss the
  // viewport. Neither a glide nor a press that stops one drops a window that
  // is still on screen, and the browser shows a preview for each one shown.
  const Bounds viewport{0,0,1237,811};
  auto scene=Scene();scene.cards.push_back({2,{4800,100,740,830},{12}});
  const auto presented=[&](const CanvasEngine& engine,double now) {
    const auto frame=engine.Present(now);
    std::vector<Id> windows;
    for(const auto& card:engine.ProjectFrame(frame).cards) windows.push_back(card.window);
    std::sort(windows.begin(),windows.end());
    return windows;
  };
  const auto on_screen=[&](const CanvasEngine& engine,double now) {
    const auto frame=engine.Present(now);
    const Point camera=frame.camera ? frame.camera->position
        : Point{engine.layout().camera_x,engine.layout().camera_y};
    std::vector<Id> windows;
    for(const auto& card:engine.layout().cards)
      if(Intersects(ProjectMap(card.bounds,viewport,camera.x,camera.y),viewport))
        windows.push_back(Top(card));
    return windows;
  };
  const auto gliding=[&] {
    CanvasEngine engine(scene);engine.SetViewport(viewport,0);
    engine.PointerUp(FlickBackground(engine,1000),2,1072);
    return engine;
  };
  {  // The first window leaves during the glide; the second stays shown.
    auto engine=gliding();
    CHECK((presented(engine,1072)==std::vector<Id>{11,12}));
    for(double now=1072;now<=1072+kMapCameraReturnMs;now+=16) {
      engine.Tick(now);
      CHECK(presented(engine,now)==on_screen(engine,now));
    }
    engine.Tick(2400);
    CHECK((presented(engine,2400)==std::vector<Id>{12}));
    CHECK(presented(engine,2400)==on_screen(engine,2400));
  }
  {  // A press stops the glide with the window it has brought on screen.
    auto engine=gliding();
    engine.Tick(1200);
    engine.PointerDown({600,600},2,1,1230);
    CHECK(engine.gesture().kind==GestureKind::kMapPan);
    engine.PointerUp({600,600},2,1240);
    for(double now=1256;now<2400;now+=16) {
      engine.Tick(now);
      CHECK(presented(engine,now)==on_screen(engine,now));
    }
    CHECK((presented(engine,2400)==std::vector<Id>{12}));
  }
}
void WheelStreamsKeepTheirOwnMomentum() {
  // Trackpad momentum arrives as the platform's own decaying wheel deltas.
  // The canvas follows each one and adds no motion when the stream ends.
  CanvasEngine engine(Scene());engine.SetViewport({0,0,1237,811},0);
  double now=1000,dx=2;
  for(;dx>.02;dx*=.85,now+=16) engine.Wheel(dx,0,now);
  const double stopped=engine.layout().camera_x;
  for(double later=now;later<now+1500;later+=16) engine.Tick(later);
  CHECK(engine.layout().camera_x==stopped && !engine.animating(now+1500));
}

// A two-finger trackpad scroll at `speed` pointer-equivalent DIPs per second,
// as a leftward drag would pan: precise deltas every 8 ms, as a 125 Hz
// touchpad reports them. The camera moves right.
double ScrollPrecisely(CanvasEngine& engine,double start_ms,double speed=2400,
                       int samples=8) {
  const double notches=speed*.008/kMapWheelNotchDips;
  double now=start_ms;
  for(int i=0;i<samples;++i,now+=8)
    engine.Wheel(-notches,0,now,WheelSource::kPrecise);
  return now-8;
}
void ScrollInertiaDecaysExponentiallyAndLandsAtRest() {
  const Bounds viewport{0,0,1237,811};
  const double scale=MapScale(viewport);
  CHECK(!PlanMapScrollInertia(0,.9*kMapGlideMinimumSpeed,viewport,0));
  CHECK(!PlanMapScrollInertia(0,std::numeric_limits<double>::quiet_NaN(),viewport,0));
  const auto inertia=PlanMapScrollInertia(10,-2000,viewport,1000);
  CHECK(inertia && inertia->scroll_inertia());
  if(!inertia) return;
  // The camera moves opposite the scroll, as it follows a drag.
  CHECK(inertia->start_ms==1000 && Near(inertia->x.velocity,2000/scale));
  CHECK(inertia->decay_ms==kMapScrollInertiaDecayMs);
  // It stops where the screen speed reaches the stop speed.
  CHECK(Near(inertia->duration_ms,
             kMapScrollInertiaDecayMs*std::log(2000/kMapScrollInertiaStopSpeed)));
  CHECK(Near(inertia->x.to,10+2000/scale*kMapScrollInertiaDecayMs/1000*
                               (1-kMapScrollInertiaStopSpeed/2000)));
  const auto start=SampleCameraGlide(*inertia,1000);
  CHECK(start.value==10 && Near(start.velocity,2000/scale));
  // Each time constant keeps 1/e of the speed; position never passes `to`.
  const auto one=SampleCameraGlide(*inertia,1000+kMapScrollInertiaDecayMs);
  CHECK(std::abs(one.velocity-2000/scale/std::exp(1.0))<1e-9);
  double previous=start.value,speed=start.velocity;
  for(double now=1016;now<1000+inertia->duration_ms;now+=16) {
    const auto sample=SampleCameraGlide(*inertia,now);
    CHECK(sample.value>previous && sample.value<inertia->x.to);
    CHECK(sample.velocity<speed && sample.velocity>0);
    previous=sample.value;speed=sample.velocity;
  }
  const auto end=SampleCameraGlide(*inertia,1000+inertia->duration_ms);
  CHECK(end.value==inertia->x.to && end.velocity==0);
  CHECK(SampleCameraGlide(*inertia,1e6).value==inertia->x.to);
  // A scroll the other way mirrors it; the speed limit is the drag glide's.
  // A host's shorter time constant coasts proportionally less and stops sooner.
  const auto sticky=PlanMapScrollInertia(10,-2000,viewport,1000,150);
  CHECK(sticky && sticky->decay_ms==150);
  if(sticky){
    CHECK(Near(sticky->duration_ms,150*std::log(2000/kMapScrollInertiaStopSpeed)));
    CHECK(Near(sticky->x.to-10,(inertia->x.to-10)*150/kMapScrollInertiaDecayMs));
  }
  CHECK(!PlanMapScrollInertia(10,-2000,viewport,1000,0));
  const auto right=PlanMapScrollInertia(10,2000,viewport,1000);
  CHECK(right && Near(right->x.to-10,10-inertia->x.to));
  const auto fast=PlanMapScrollInertia(0,1e9,viewport,0);
  CHECK(fast && Near(fast->x.velocity,-kMapGlideMaximumSpeed/scale));
}
void PreciseScrollContinuesAfterLiftOff() {
  const Bounds viewport{0,0,1237,811};
  const double scale=MapScale(AllocateCanvasViewport(viewport,Mode::kMap).bounds);
  CanvasEngine engine(Scene());engine.SetViewport(viewport,0);
  const auto original=engine.layout();
  const double last=ScrollPrecisely(engine,1000);
  const double lifted=engine.layout().camera_x;
  CHECK(lifted>original.camera_x);
  CHECK(!engine.animating(last+200));
  CHECK(engine.ScrollLifted(last+8));
  CHECK(engine.animating(last+8));
  const auto first=engine.Present(last+8);
  CHECK(first.camera && first.camera->active && first.camera->position.x==lifted);
  // It leaves at the scroll's own speed: 2400 DIPs per second, measured up to
  // the lift 8 ms after the last delta.
  CHECK(first.camera->velocity.x>.8*2400/scale &&
        first.camera->velocity.x<=2400/scale);
  double previous=lifted;
  double now=last+24;
  for(;engine.animating(now);now+=16) {
    engine.Tick(now);
    CHECK(engine.layout().camera_x>previous || !engine.animating(now));
    previous=engine.layout().camera_x;
    if(now>last+10000) break;
  }
  CHECK(!engine.animating(now));
  engine.Tick(now);
  const double landed=engine.layout().camera_x;
  const auto rest=engine.Present(now);
  CHECK(rest.camera && !rest.camera->active && rest.camera->velocity.x==0 &&
        rest.camera->position.x==landed);
  // About the speed times the time constant: a long, gentle Mac-like coast.
  CHECK(landed>lifted+.8*2400*.95*kMapScrollInertiaDecayMs/1000/scale);
  CHECK(landed<=lifted+2400*kMapScrollInertiaDecayMs/1000/scale);
  CHECK(engine.layout().cards==original.cards);
  // Deterministic: another engine ticked at a different rate lands exactly.
  CanvasEngine other(Scene());other.SetViewport(viewport,0);
  ScrollPrecisely(other,1000);
  other.ScrollLifted(last+8);
  for(double at=last+8;at<now;at+=7) other.Tick(at);
  other.Tick(now);
  CHECK(other.layout().camera_x==landed);
}
void OnlyAMovingPreciseScrollContinues() {
  const Bounds viewport{0,0,1237,811};
  const auto settles=[](CanvasEngine& engine,double from) {
    const double camera=engine.layout().camera_x;
    for(double now=from;now<from+3000;now+=16) engine.Tick(now);
    return engine.layout().camera_x==camera && !engine.animating(from+3000);
  };
  {  // Mouse wheel notches never continue.
    CanvasEngine engine(Scene());engine.SetViewport(viewport,0);
    for(int i=0;i<8;++i) engine.Wheel(-1,0,1000+8*i);
    CHECK(!engine.ScrollLifted(1064));
    CHECK(!engine.animating(1064) && settles(engine,1064));
  }
  {  // A notch after precise deltas ends their measurement.
    CanvasEngine engine(Scene());engine.SetViewport(viewport,0);
    const double last=ScrollPrecisely(engine,1000);
    engine.Wheel(-1,0,last+4);
    engine.ScrollLifted(last+8);
    CHECK(!engine.animating(last+8) && settles(engine,last+8));
  }
  {  // Fingers that rest before lifting stop the scroll where it is.
    CanvasEngine engine(Scene());engine.SetViewport(viewport,0);
    const double last=ScrollPrecisely(engine,1000);
    engine.ScrollLifted(last+kMapPanVelocityWindowMs+1);
    CHECK(settles(engine,last+kMapPanVelocityWindowMs+1));
  }
  {  // So does a slow scroll.
    CanvasEngine engine(Scene());engine.SetViewport(viewport,0);
    const double last=ScrollPrecisely(engine,1000,.5*kMapGlideMinimumSpeed);
    engine.ScrollLifted(last+8);
    CHECK(settles(engine,last+8));
  }
  {  // A vertical scroll springs back; it has no horizontal continuation.
    CanvasEngine engine(Scene());engine.SetViewport(viewport,0);
    for(int i=0;i<8;++i) engine.Wheel(0,-.2,1000+8*i,WheelSource::kPrecise);
    engine.ScrollLifted(1064);
    const double camera=engine.layout().camera_x;
    for(double now=1064;now<3000;now+=16) engine.Tick(now);
    CHECK(engine.layout().camera_x==camera && engine.layout().camera_y==0);
  }
  {  // Without a lift-off (a platform that sends its own momentum), precise
     // deltas add no motion of their own.
    CanvasEngine engine(Scene());engine.SetViewport(viewport,0);
    const double last=ScrollPrecisely(engine,1000);
    CHECK(settles(engine,last+16));
  }
  {  // Reduced motion stops at the lift.
    Policy policy;policy.reduced_motion=true;
    CanvasEngine engine(Scene(),policy);engine.SetViewport(viewport,0);
    const double last=ScrollPrecisely(engine,1000);
    engine.ScrollLifted(last+8);
    CHECK(!engine.animating(last+8));
  }
  {  // Outside Map a scroll is the page's; nothing continues.
    CanvasEngine engine(Scene());engine.SetViewport(viewport,0);
    engine.Perform(Action::kFocus,500);
    for(double now=500;now<990;now+=16) engine.Tick(now);
    const double camera=engine.layout().camera_x;
    ScrollPrecisely(engine,1000);
    engine.ScrollLifted(1064);
    CHECK(engine.layout().camera_x==camera && engine.layout().mode==Mode::kFocus);
    CHECK(settles(engine,1064));
  }
}
void NewInputStopsAScrollContinuationWhereItIs() {
  const Bounds viewport{0,0,1237,811};
  const auto continuing=[&](double& at) {
    CanvasEngine engine(Scene());engine.SetViewport(viewport,0);
    const double last=ScrollPrecisely(engine,1000);
    engine.ScrollLifted(last+8);
    for(at=last+24;at<last+200;at+=16) engine.Tick(at);
    CHECK(engine.animating(at));
    return engine;
  };
  const auto stays=[](CanvasEngine& engine,double from) {
    const double camera=engine.layout().camera_x;
    for(double now=from+16;now<from+3000;now+=16) engine.Tick(now);
    return engine.layout().camera_x==camera;
  };
  double at=0;
  {  // Fingers touching the trackpad again.
    auto engine=continuing(at);
    const double shown=engine.Present(at).camera->position.x;
    CHECK(engine.ScrollHeld(at));
    CHECK(engine.layout().camera_x==shown && stays(engine,at));
    CHECK(!engine.ScrollHeld(at+8));
  }
  {  // A press, which then starts its own gesture.
    auto engine=continuing(at);
    const double shown=engine.Present(at).camera->position.x;
    CHECK(engine.PointerDown({600,600},2,1,at));
    CHECK(engine.gesture().kind==GestureKind::kMapPan);
    CHECK(engine.layout().camera_x==shown);
    engine.PointerUp({600,600},2,at+8);
    CHECK(stays(engine,at+8));
  }
  {  // A press on the Map HUD, which Map otherwise ignores.
    CanvasEngine engine(Scene());
    engine.SetViewport(viewport,0,{0,0,200,60});
    const double last=ScrollPrecisely(engine,1000);
    engine.ScrollLifted(last+8);
    engine.Tick(last+100);
    const double shown=engine.Present(last+100).camera->position.x;
    CHECK(!engine.PointerDown({20,20},1,1,last+100));
    CHECK(engine.layout().camera_x==shown && stays(engine,last+100));
  }
  {  // A key.
    auto engine=continuing(at);
    const double shown=engine.Present(at).camera->position.x;
    engine.Key(false,true,false,false,at);
    CHECK(engine.layout().camera_x==shown && stays(engine,at));
  }
  {  // New wheel input follows on from the presented camera.
    auto engine=continuing(at);
    const double shown=engine.Present(at).camera->position.x;
    engine.Wheel(1,0,at);
    CHECK(Near(engine.layout().camera_x,
               shown-kMapWheelNotchDips/MapScale(engine.viewport())));
    CHECK(stays(engine,at));
  }
  {  // A mode change.
    auto engine=continuing(at);
    engine.Perform(Action::kFocus,at);
    CHECK(engine.layout().mode==Mode::kFocus);
    const double camera=engine.layout().camera_x;
    for(double now=at+16;now<at+3000;now+=16) engine.Tick(now);
    CHECK(engine.layout().camera_x==camera);
  }
  {  // A press between the scroll and the lift: nothing continues.
    CanvasEngine engine(Scene());engine.SetViewport(viewport,0);
    const double last=ScrollPrecisely(engine,1000);
    engine.PointerDown({600,600},2,1,last+2);
    engine.PointerUp({600,600},2,last+4);
    engine.ScrollLifted(last+8);
    CHECK(stays(engine,last+8));
  }
}
}
// One window on a live Map, and where its body, its title bar and the bare
// ground beside it are on screen.
struct MapSpots { Point body, title, ground; };
Policy LiveMapPolicy() { Policy policy; policy.live_map=true; return policy; }
MapSpots LiveMapSpots(CanvasEngine& engine) {
  engine.SetViewport({0,0,1237,811},0);
  engine.UpdateMapSurfaces(100);
  const auto pane=engine.Project(100).cards.front();
  return {{pane.hits.content.x+pane.hits.content.width/2,
           pane.hits.content.y+pane.hits.content.height/2},
          {pane.hits.title.x+20,pane.hits.title.y+pane.hits.title.height/2},
          {pane.bounds.right()+60,pane.bounds.y+60}};
}
// Drags 120 DIPs left and 24 down from `from` in six steps (a marquee needs
// some height to touch a window); returns where it ends.
Point DragLeft(CanvasEngine& engine,Point from,double start_ms) {
  for(int i=1;i<=6;++i) { from.x-=20; from.y+=4; engine.PointerMove(from,start_ms+8*i); }
  return from;
}
// A mouse's primary drag pans the Map, from the bare ground and from a
// window's body, and moves no window.
void MousePrimaryDragPansFromGroundAndBody() {
  for(const bool from_body:{false,true}) {
    CanvasEngine engine(Scene(),LiveMapPolicy());
    const auto spots=LiveMapSpots(engine);
    const auto start=from_body?spots.body:spots.ground;
    const double camera=engine.layout().camera_x;
    const auto cards=engine.layout().cards;
    CHECK(engine.PointerDown(start,1,1,1000));
    engine.SetPrimaryDragPans(true);
    const auto end=DragLeft(engine,start,1000);
    CHECK(engine.gesture().kind==GestureKind::kMapPan);
    // The camera follows the pointer: dragged left, the Map shows what is right.
    CHECK(engine.layout().camera_x>camera);
    engine.PointerUp(end,1,1050);
    CHECK(engine.gesture().kind==GestureKind::kIdle);
    CHECK(engine.layout().mode==Mode::kMap);
    CHECK(engine.layout().cards==cards);
  }
}
// A trackpad's primary drag draws the marquee from both, as before; and the
// device named after the drag has moved changes nothing.
void TrackpadPrimaryDragStillDrawsTheMarquee() {
  for(const bool from_body:{false,true}) {
    CanvasEngine engine(Scene(),LiveMapPolicy());
    const auto spots=LiveMapSpots(engine);
    const auto start=from_body?spots.body:spots.ground;
    const double camera=engine.layout().camera_x;
    CHECK(engine.PointerDown(start,1,1,1000));
    engine.SetPrimaryDragPans(false);
    auto end=DragLeft(engine,start,1000);
    CHECK(engine.gesture().kind==GestureKind::kSelection && engine.gesture().moved);
    engine.SetPrimaryDragPans(true);
    end.x-=20;engine.PointerMove(end,1060);
    CHECK(engine.gesture().kind==GestureKind::kSelection);
    CHECK(engine.layout().camera_x==camera);
    engine.Cancel(1070);
  }
}
// A secondary drag draws the marquee from the bare ground and from a window's
// body, whatever the device; released over the window, it takes it.
void SecondaryDragDrawsTheMarquee() {
  for(const bool from_body:{false,true})
    for(const bool mouse:{false,true}) {
      CanvasEngine engine(Scene(),LiveMapPolicy());
      const auto spots=LiveMapSpots(engine);
      const auto start=from_body?spots.body:spots.ground;
      const double camera=engine.layout().camera_x;
      CHECK(engine.PointerDown(start,3,1,1000));
      engine.SetPrimaryDragPans(mouse);
      const auto end=DragLeft(engine,start,1000);
      CHECK(engine.gesture().kind==GestureKind::kSelection && engine.gesture().moved);
      CHECK(engine.layout().camera_x==camera);
      engine.PointerUp(end,3,1050);
      CHECK(engine.gesture().kind==GestureKind::kIdle);
      CHECK(engine.layout().mode==Mode::kFocus && engine.active_window()==11);
    }
}
// A secondary press anywhere else starts nothing, and a secondary click on a
// window's body opens nothing.
void SecondaryPressElsewhereStartsNothing() {
  CanvasEngine engine(Scene(),LiveMapPolicy());
  const auto spots=LiveMapSpots(engine);
  const auto before=engine.layout();
  CHECK(!engine.PointerDown(spots.title,3,1,1000));
  CHECK(engine.gesture().kind==GestureKind::kIdle);
  engine.PointerMove({spots.title.x-60,spots.title.y},1010);
  CHECK(engine.gesture().kind==GestureKind::kIdle);
  engine.PointerUp({spots.title.x-60,spots.title.y},3,1020);
  CHECK(engine.layout()==before);
  CHECK(engine.PointerDown(spots.body,3,1,1100));
  CHECK(engine.gesture().kind==GestureKind::kMapOpen);
  engine.PointerUp(spots.body,3,1101);
  CHECK(engine.layout().mode==Mode::kMap);
}
// A secondary press that starts nothing leaves an open stack spread open; one
// that starts the selection rectangle gathers it, as a primary press does.
void RefusedSecondaryPressKeepsTheSpread() {
  Policy policy;policy.title_height=30;policy.control_size=0;policy.live_map=true;
  CanvasEngine engine(Layout{},policy);
  engine.SetViewport({0,32,1920,1048},0);
  for(Id window:{201,202,203,204}) {
    Layout draft=engine.layout();
    CHECK(AdmitLayoutWindow(draft,window,0,true,
        NewWindowBounds(draft,engine.viewport(),engine.policy()),engine.policy(),
        AdmissionPlacement::kSeparateCard));
    CHECK(engine.ObserveMembership(draft,window/10.0));
  }
  engine.Deactivate(50);
  const auto title=[](const PresentedCard& card) {
    return Point{card.hits.title.x+card.hits.title.width/2,card.hits.title.y+card.hits.title.height/2};
  };
  // Drag the second card's title onto the first: a stack of two.
  const auto shown=engine.Project(100).cards;
  CHECK(shown.size()==4);
  engine.PointerDown(title(shown[1]),1,1,110);
  engine.PointerMove(title(shown[0]),130);
  engine.PointerUp(title(shown[0]),1,140);
  engine.Deactivate(150);
  Id stacked=0;
  for(const auto& card:engine.layout().cards) if(card.windows.size()==2) stacked=card.id;
  CHECK(stacked!=0);
  const auto open_spread=[&](double now) {
    const auto cards=engine.Project(now).cards;
    const auto stack=std::ranges::find(cards,stacked,&PresentedCard::card);
    engine.PointerDown(title(*stack),1,1,now+10);engine.PointerUp(title(*stack),1,now+20);
    engine.Perform(Action::kStackSpread,now+100);
    CHECK(engine.stack_spread_open());
    const auto later=engine.Project(now+1800).cards;
    return *std::ranges::find_if(later,[&](const auto& c){return c.card!=stacked;});
  };
  const auto other=open_spread(200);
  CHECK(!engine.PointerDown(title(other),3,1,2100));
  CHECK(engine.gesture().kind==GestureKind::kIdle && engine.stack_spread_open());
  engine.PointerUp(title(other),3,2110);
  CHECK(engine.stack_spread_open());
  // The bare ground above the cards' row, inside the Map.
  const Point ground{other.bounds.x+other.bounds.width/2,engine.viewport().y+8};
  CHECK(engine.PointerDown(ground,3,1,2200));
  CHECK(engine.gesture().kind==GestureKind::kSelection && !engine.stack_spread_open());
  engine.Cancel(2210);
}
int main() {
  CompositionPreservesWindowCurvesAndPhysicalVelocity();
  DelayedCameraGrabPreservesBothScreenAndAuthoredPosition();
  CameraOnlyFramesHaveAnObservableGenerationAndEndpoint();
  CameraOnlyGripDoesNotAuthorRoundedPageBounds();
  RestorationKeepsAuthoredPixelsAndMaterializesRealMovement();
  ReleaseVelocityFollowsOnlyRecentPointerMotion();
  GlideLeavesAtReleaseVelocityAndLandsAtRest();
  PoseCarriesTheGlideBesideTheVerticalReturn();
  PanReleaseGlidesHorizontallyAndLandsAtRest();
  HeldReleaseDoesNotGlide();
  ReducedMotionStopsAtRelease();
  EnablingReducedMotionSettlesAnActiveCameraWithoutCancellingInput();
  NewInputStopsTheGlideWhereItIs();
  MousePrimaryDragPansFromGroundAndBody();
  TrackpadPrimaryDragStillDrawsTheMarquee();
  SecondaryDragDrawsTheMarquee();
  SecondaryPressElsewhereStartsNothing();
  RefusedSecondaryPressKeepsTheSpread();
  GlidePresentsExactlyTheWindowsOnScreen();
  WheelStreamsKeepTheirOwnMomentum();
  ScrollInertiaDecaysExponentiallyAndLandsAtRest();
  PreciseScrollContinuesAfterLiftOff();
  OnlyAMovingPreciseScrollContinues();
  NewInputStopsAScrollContinuationWhereItIs();
  std::cout<<checks<<" checks, "<<failures<<" failures\n";
  return failures ? 1 : 0;
}
