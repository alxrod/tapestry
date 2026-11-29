#include <iostream>
#include <limits>
#include <utility>
#include "canvas_core/motion_layer.h"
#include "scene_fixture.h"
using namespace holodesk::canvas;
namespace {
int checks=0,failures=0;
#define CHECK(...) do {++checks;if (!(__VA_ARGS__)) {++failures;std::cerr<<__LINE__<<" "<<#__VA_ARGS__<<"\n";}} while(false)
bool Near(double a,double b,double tolerance=1e-4) {return std::abs(a-b)<tolerance;}
void VisibleActorsCoverNewlyEnteringPanesWithoutBindingOffscreenOwners() {
  const Bounds viewport{100, 100, 1000, 800};
  MotionSample first; first.card=1; first.window=10; first.bounds={120,150,200,300};
  auto far=first; far.card=2; far.window=20; far.bounds.x=20000;
  MotionFrame frame; frame.samples={first,far};
  std::vector<MotionSample> bound{first};
  CHECK(MotionSampleVisible(first,viewport));
  CHECK(!MotionSampleVisible(far,viewport));
  CHECK(CoversVisibleMotionSamples(frame,bound,viewport));
  CHECK(ClassifyMotionActorCoverage(frame,bound,viewport)==MotionActorCoverage::kComplete);
  frame.samples[1].bounds.x=1099;
  CHECK(!CoversVisibleMotionSamples(frame,bound,viewport));
  CHECK(ClassifyMotionActorCoverage(frame,bound,viewport)==MotionActorCoverage::kNeedsBinding);
  bound.push_back(far); // Binding identity survives movement from its old pose.
  CHECK(CoversVisibleMotionSamples(frame,bound,viewport));
  CHECK(ClassifyMotionActorCoverage(frame,bound,viewport)==MotionActorCoverage::kComplete);
  frame.samples[0].bounds.x=-500;
  CHECK(CoversVisibleMotionSamples(frame,bound,viewport));
  bound[1].window=21;
  CHECK(!CoversVisibleMotionSamples(frame,bound,viewport));
  bound[1]=far; bound[1].role=MotionRole::kOutgoing;
  CHECK(!CoversVisibleMotionSamples(frame,bound,viewport));
  bound[1]=far; bound[1].card=3;
  CHECK(!CoversVisibleMotionSamples(frame,bound,viewport));
  bound={first}; frame.samples[1].opacity=0;
  CHECK(CoversVisibleMotionSamples(frame,bound,viewport));
  frame.samples[1].opacity=.001;
  CHECK(!CoversVisibleMotionSamples(frame,bound,viewport));
  frame.samples[1].bounds.x=viewport.right();
  CHECK(CoversVisibleMotionSamples(frame,bound,viewport));
  frame.samples[1].bounds.x=viewport.x-200;
  CHECK(CoversVisibleMotionSamples(frame,bound,viewport));
  frame.samples[1].bounds.x=viewport.x-199.99;
  CHECK(!CoversVisibleMotionSamples(frame,bound,viewport));
  frame.samples[1].bounds={200,200,.009,100};
  CHECK(CoversVisibleMotionSamples(frame,bound,viewport));
  frame.samples[1].bounds.width=.01;
  CHECK(!CoversVisibleMotionSamples(frame,bound,viewport));
  bound={first,first};
  CHECK(!CoversVisibleMotionSamples(frame,bound,viewport));
  CHECK(ClassifyMotionActorCoverage(frame,bound,viewport)==MotionActorCoverage::kInvalid);
  bound={first}; bound[0].window=0;
  CHECK(!CoversVisibleMotionSamples(frame,bound,viewport));
  bound={first};
  for (double invalid : {std::numeric_limits<double>::infinity(),
                         std::numeric_limits<double>::quiet_NaN()}) {
    auto bad=frame; bad.samples[1].bounds.x=invalid;
    CHECK(!CoversVisibleMotionSamples(bad,bound,viewport));
    CHECK(ClassifyMotionActorCoverage(bad,bound,viewport)==MotionActorCoverage::kInvalid);
    CHECK(!MotionSampleVisible(bad.samples[1],viewport));
    bad=frame; bad.samples[1].opacity=invalid;
    CHECK(!CoversVisibleMotionSamples(bad,bound,viewport));
    CHECK(!MotionSampleVisible(bad.samples[1],viewport));
    auto bad_viewport=viewport; bad_viewport.width=invalid;
    CHECK(!CoversVisibleMotionSamples(frame,bound,bad_viewport));
  }
  CHECK(!CoversVisibleMotionSamples(frame,bound,{}));
  CHECK(ClassifyMotionActorCoverage(frame,bound,{})==MotionActorCoverage::kInvalid);
  auto invalid_after_missing=frame;
  invalid_after_missing.samples.push_back(first);
  invalid_after_missing.samples.back().window=0;
  CHECK(ClassifyMotionActorCoverage(invalid_after_missing,bound,viewport)==MotionActorCoverage::kInvalid);
  invalid_after_missing.samples.back()=first;
  CHECK(ClassifyMotionActorCoverage(invalid_after_missing,bound,viewport)==MotionActorCoverage::kInvalid);
  const auto unchanged=frame.samples[1].bounds;
  CHECK(ClassifyMotionActorCoverage(frame,bound,viewport)==MotionActorCoverage::kNeedsBinding);
  CHECK(frame.samples[1].bounds==unchanged && bound.size()==1 && bound.front().window==first.window);
  auto invalid_role=frame;
  invalid_role.samples[1].role=static_cast<MotionRole>(99);
  CHECK(ClassifyMotionActorCoverage(invalid_role,bound,viewport)==MotionActorCoverage::kInvalid);
  auto invalid_bound=bound;
  invalid_bound.front().role=static_cast<MotionRole>(99);
  CHECK(ClassifyMotionActorCoverage(frame,invalid_bound,viewport)==MotionActorCoverage::kInvalid);
}
void ResizeBandFollowsBothCornersThroughMoveResizeAndCollapse() {
  Policy policy;
  policy.window_chrome=WindowChromeMetrics{40,12,8,12,-4,20,24,2,6,18,92};
  const Bounds base{16,24,640,56};
  for (const auto mode : {Mode::kMap, Mode::kFocus, Mode::kMultitask})
    for (double width : {0.,1.,70.,180.,640.,1500.})
      for (double height : {0.,12.,40.,100.,830.}) {
        MotionSample pane;pane.bounds={-35.5,120.25,width,height};pane.opacity=.75;
        const auto hits=MotionHitRegions(pane.bounds,mode,policy);
        const auto band=ResizeHandleBand(hits);
        const auto pose=ProjectMotionLayer(pane,MotionRectangle::kResizeBand,base,mode,policy);
        CHECK(pose && pose->bounds==band);
        if (!pose) continue;
        CHECK(Near(base.x+pose->translation.x,band.x));
        CHECK(Near(base.y+pose->translation.y,band.y));
        CHECK(Near(base.width*pose->scale.x,band.width));
        CHECK(Near(base.height*pose->scale.y,band.height));
        CHECK(pose->opacity==pane.opacity);
        if (hits.resize.height>0) {
          CHECK(band.x<=hits.resize_left.x && band.right()>=hits.resize.right());
          CHECK(band.y==hits.resize.y && band.height==hits.resize.height);
        }
      }
  HitRegions empty;
  CHECK(ResizeHandleBand(empty)==Bounds{});
  empty.resize={10,20,30,40};
  CHECK(ResizeHandleBand(empty)==empty.resize);
  empty.resize_left={-10,10,20,60};
  CHECK(ResizeHandleBand(empty)==Bounds{-10,10,50,60});
}
void ConstrainedSceneProjectsOnePoseIntoEveryNativeChild() {
  Policy policy;
  policy.window_chrome=WindowChromeMetrics{40,12,8,12,-4,20,24,2,6,18,92};
  const Bounds viewport{.5,2.5,1201,801};
  auto before=ExampleScene("mixed-proportions");before.cards.resize(3);
  before.tree=BuildWorkspaceTiles(before,{1,2,3},viewport,policy,&before.next_id);
  CHECK(before.tree && !before.tree->leaf());
  if (!before.tree || before.tree->leaf()) return;
  before.mode=Mode::kMultitask;
  auto after=before;after.tree->ratio=.72;
  const auto plan=BuildMotionPlan(before,StaticMotionFrame(before,viewport,policy,1000),
      after,viewport,policy,MotionReason::kSettle,913,1000);
  CHECK(plan.constraint==MotionConstraint::kPartition);
  CHECK(!ExportIndependentMotion(plan));
  bool differs_from_independent=false;
  for (double elapsed:{0.,.125,7.25,16.75,57.5,100.,173.25,219.,220.,700.}) {
    const auto frame=SampleMotionPlan(plan,plan.start_ms+elapsed);
    CHECK(ValidatePresentedFrame(plan,frame));
    double area=0;
    for (const auto& pane:frame.samples) {
      if (pane.role!=MotionRole::kPane) continue;
      area+=pane.bounds.width*pane.bounds.height;
      const auto hits=MotionHitRegions(pane.bounds,Mode::kMultitask,policy);
      const std::array parts{MotionRectangle::kPane,MotionRectangle::kContent,
          MotionRectangle::kTitle,MotionRectangle::kLights,MotionRectangle::kIdentity,
          MotionRectangle::kBack,MotionRectangle::kForward,MotionRectangle::kStack,
          MotionRectangle::kMenu};
      const std::array wanted{pane.bounds,hits.content,hits.title,hits.lights,
          hits.identity,hits.back,hits.forward,hits.stack,hits.menu};
      const Bounds base{11,17,640,440},ancestor{0,0,640,440};
      for (std::size_t index=0;index<parts.size();++index) {
        const auto child=ProjectMotionLayer(pane,parts[index],base,Mode::kMultitask,
            policy,MotionLayerParent{MotionRectangle::kPane,ancestor});
        CHECK(child);if (!child) continue;
        CHECK(child->bounds==wanted[index]);
        CHECK(Near(pane.bounds.x+(base.x+child->translation.x)*pane.bounds.width/ancestor.width,
                   wanted[index].x,1e-8));
        CHECK(Near(pane.bounds.y+(base.y+child->translation.y)*pane.bounds.height/ancestor.height,
                   wanted[index].y,1e-8));
        CHECK(Near(base.width*child->scale.x*pane.bounds.width/ancestor.width,
                   wanted[index].width,1e-8));
        CHECK(Near(base.height*child->scale.y*pane.bounds.height/ancestor.height,
                   wanted[index].height,1e-8));
        CHECK(child->opacity==1);
      }
      const auto track=std::find_if(plan.tracks.begin(),plan.tracks.end(),
          [&](const auto& t){return t.to.card==pane.card && t.to.role==pane.role;});
      CHECK(track!=plan.tracks.end());
      if (track!=plan.tracks.end()) {
        const auto wrong=SampleIndependentMotion({plan.generation,plan.start_ms,
            plan.duration_ms,plan.curve,*track},elapsed);
        differs_from_independent|=wrong.bounds!=pane.bounds;
      }
      for (const auto& other:frame.samples)
        if (other.role==MotionRole::kPane && other.card!=pane.card)
          CHECK(!Intersects(pane.bounds,other.bounds));
    }
    // Panes and gutter bands tile the working area inside its inset.
    for (const auto& divider:frame.dividers) area+=divider.gutter.width*divider.gutter.height;
    const auto inner=InsetBounds(viewport,MultitaskSpacing(policy));
    CHECK(Near(area,inner.width*inner.height,.01));
  }
  CHECK(differs_from_independent);
  MotionSample invalid;invalid.bounds={0,0,100,100};
  const Bounds base{0,0,100,100};
  for (double opacity:{-1.,2.,std::numeric_limits<double>::quiet_NaN()}) {
    invalid.opacity=opacity;
    CHECK(!ProjectMotionLayer(invalid,MotionRectangle::kPane,base,Mode::kMap,policy));
  }
  invalid.opacity=1;
  CHECK(!ProjectMotionLayer(invalid,static_cast<MotionRectangle>(99),base,Mode::kMap,policy));
}
void PaintSurfaceContainsVisibleOvershootWithoutViewportSizedAllocations() {
  IndependentMotionTrack track;
  track.generation=93;track.duration_ms=400;
  track.track.from.bounds={50,40,300,180};track.track.to.bounds={80,70,180,100};
  const Bounds viewport{0,0,420,280};
  const auto body=MotionPaintSurface(track,viewport);
  CHECK(body && *body==Bounds{50,40,300,180});
  const auto shadow=MotionPaintSurface(track,viewport,{12,18,24,30});
  CHECK(shadow && *shadow==Bounds{38,22,336,228});
  const auto body_buffer=MotionPaintBufferFor(track);
  CHECK(body_buffer && body_buffer->origin.x==0 && body_buffer->origin.y==0 &&
        body_buffer->bounds==Bounds{0,0,300,180});
  const auto shadow_buffer=MotionPaintBufferFor(track,{12.5,18.25,24.75,30.5});
  CHECK(shadow_buffer && shadow_buffer->origin.x==13 && shadow_buffer->origin.y==19 &&
        shadow_buffer->bounds==Bounds{0,0,338,230});
  const auto extent_buffer=MotionPaintBufferForExtent(300,180,{12.5,18.25,24.75,30.5});
  CHECK(extent_buffer && extent_buffer->origin.x==13 && extent_buffer->origin.y==19 &&
        extent_buffer->bounds==shadow_buffer->bounds);
  CHECK(!MotionPaintBufferForExtent(0,180));
  CHECK(!MotionPaintBufferForExtent(300,-1));
  CHECK(!MotionPaintBufferForExtent(300,180,{-1,0,0,0}));
  track.fixed_bounds=true;
  CHECK(MotionPaintSurface(track,viewport)==std::optional<Bounds>({80,70,180,100}));
  const auto fixed_buffer=MotionPaintBufferFor(track);
  CHECK(fixed_buffer && fixed_buffer->bounds==Bounds{0,0,180,100});
  track.fixed_bounds=false;
  const MotionPaintOutsets outsets{12.5,18.25,24.75,30.5};
  for (auto curve:{MotionCurve::kHermite,MotionCurve::kSpring,MotionCurve::kSettlingSpring,MotionCurve::kEase})
    for (double duration:{1.0,10.0,400.0,1500.0})
      for (double velocity:{-3000.0,0.0,4700.0}) {
        track.curve=curve;track.duration_ms=duration;
        track.track.from.bounds={-160.25,97.5,96,170};
        track.track.to.bounds={221.75,-.25,180,140};
        track.track.from.velocity={velocity,-velocity,2*velocity,-2*velocity};
        const auto allocation=MotionPaintSurface(track,viewport,outsets);
        const auto buffer=MotionPaintBufferFor(track,outsets);
        CHECK(allocation);
        CHECK(buffer);
        if (!allocation || !buffer) continue;
        CHECK(allocation->width<=viewport.width && allocation->height<=viewport.height);
        CHECK(allocation->x==std::floor(allocation->x) &&
              allocation->y==std::floor(allocation->y));
        for (int step=0;step<=1000;++step) {
          const auto pose=SampleIndependentMotion(track,duration*step/1000);
          CHECK(buffer->origin.x>=outsets.left && buffer->origin.y>=outsets.top);
          CHECK(buffer->bounds.width>=buffer->origin.x+pose.bounds.width+outsets.right-1e-8 &&
                buffer->bounds.height>=buffer->origin.y+pose.bounds.height+outsets.bottom-1e-8);
          const double l=std::max(viewport.x,pose.bounds.x-outsets.left),
              t=std::max(viewport.y,pose.bounds.y-outsets.top),
              r=std::min(viewport.x+viewport.width,pose.bounds.x+pose.bounds.width+outsets.right),
              b=std::min(viewport.y+viewport.height,pose.bounds.y+pose.bounds.height+outsets.bottom);
          if (r<=l || b<=t) continue;
          CHECK(l>=allocation->x-1e-8 && t>=allocation->y-1e-8);
          CHECK(r<=allocation->x+allocation->width+1e-8 &&
                b<=allocation->y+allocation->height+1e-8);
        }
      }
  // Endpoint unions miss an interrupted move that leaves and returns to the
  // same rectangle. Its visible excursion must still receive paint storage.
  track.curve=MotionCurve::kHermite;track.duration_ms=1000;
  track.track.from.bounds=track.track.to.bounds={100,100,20,20};
  track.track.from.velocity={-2000,0,0,0};
  const auto excursion=MotionPaintSurface(track,viewport);
  CHECK(excursion && excursion->x==0 && excursion->width==120);
  // A short spring ends before its peak; its pre-endpoint limit still matters.
  const auto spring=ScalarMotionRange({0,0,1000},10,MotionCurve::kSpring);
  CHECK(spring && spring->maximum>8 && spring->minimum==0);
  track.track.from.bounds=track.track.to.bounds={-500,100,20,20};
  track.track.from.velocity={};
  CHECK(!MotionPaintSurface(track,viewport));
  const double nan=std::numeric_limits<double>::quiet_NaN(),
      infinity=std::numeric_limits<double>::infinity();
  CHECK(!MotionPaintSurface(track,{0,0,0,100}));
  CHECK(!MotionPaintSurface(track,viewport,{-1,0,0,0}));
  CHECK(!MotionPaintSurface(track,viewport,{0,nan,0,0}));
  CHECK(!MotionPaintBufferFor(track,{-1,0,0,0}));
  CHECK(!MotionPaintBufferFor(track,{0,nan,0,0}));
  CHECK(!MotionPaintSurface(track,{infinity,0,100,100}));
  CHECK(!ScalarMotionRange({0,1,nan},100));
  CHECK(!ScalarMotionRange({0,1,0},-1));
  CHECK(!ScalarMotionRange({0,1,0},100,static_cast<MotionCurve>(99)));
  track.track.to.bounds.x=infinity;
  CHECK(!MotionPaintSurface(track,viewport));
}
// An interrupted rectangle can move some coordinates and hold others still (its
// right edge is x plus width). A track is either moving or at rest as a whole,
// so every coordinate and edge shares one shape and the surface and buffer
// cover them all, including velocities that point away from the target or
// outrun the curve's own start.
void PaintSurfaceCoversTracksThatMoveOnlySomeCoordinates() {
  const Bounds viewport{0,0,4000,3000};
  const Bounds velocities[]={{0,0,0,0},{1e-6,0,0,0},{50,0,0,0},{-900,0,0,0},
                             {3000,0,0,0},{0,0,12000,0},{0,-2000,0,9000},
                             {3000,-2000,12000,9000}};
  for (auto curve:{MotionCurve::kHermite,MotionCurve::kSpring,MotionCurve::kSettlingSpring,
                   MotionCurve::kEase})
    for (const auto& velocity:velocities) {
      IndependentMotionTrack track;
      track.generation=94;track.duration_ms=220;track.curve=curve;
      track.track.from.card=track.track.to.card=1;
      track.track.from.window=track.track.to.window=1;
      track.track.from.bounds={1000,100,160,120};
      track.track.from.velocity=velocity;
      track.track.to.bounds={600,100,600,400};
      const auto surface=MotionPaintSurface(track,viewport);
      const auto buffer=MotionPaintBufferFor(track);
      CHECK(surface && buffer);
      if (!surface || !buffer) continue;
      double right=0,widest=0;
      for (double ms=0;ms<=220;ms+=.5) {
        const auto pose=SampleIndependentMotion(track,ms).bounds;
        right=std::max(right,pose.right());
        widest=std::max(widest,pose.width);
        CHECK(pose.x>=surface->x-1e-6 && pose.right()<=surface->right()+1e-6);
        CHECK(pose.y>=surface->y-1e-6 && pose.bottom()<=surface->bottom()+1e-6);
        CHECK(pose.width<=buffer->bounds.width+1e-6);
        CHECK(pose.height<=buffer->bounds.height+1e-6);
      }
      // The right edge goes from 1160 to 1200. Over the design system's curves
      // it overshoots by at most the spring's 5.3% of those 40 DIP, plus what
      // a small carried velocity adds; it never swings out to 1440.
      if ((curve==MotionCurve::kSettlingSpring || curve==MotionCurve::kEase) &&
          std::abs(velocity.x)<=900 && velocity.y==0 && velocity.width==0 &&
          velocity.height==0) {
        CHECK(right<1204);
        CHECK(surface->right()<1215);
        CHECK(widest<650);
      }
    }
  // The ranges follow the sampler's decision. A coordinate at rest inside a
  // moving track (here a height shrinking beside an x moving at 3000, whose
  // bottom edge has no velocity of its own) is sized by the moving shape, not
  // by a rest curve of its own.
  for (auto curve:{MotionCurve::kSettlingSpring,MotionCurve::kEase}) {
    IndependentMotionTrack track;
    track.generation=95;track.duration_ms=220;track.curve=curve;
    track.track.from.card=track.track.to.card=1;
    track.track.from.window=track.track.to.window=1;
    track.track.from.bounds={1000,100,160,400};
    track.track.from.velocity={3000,0,0,0};
    track.track.to.bounds={600,100,600,120};
    const auto surface=MotionPaintSurface(track,viewport);
    const auto buffer=MotionPaintBufferFor(track);
    const auto height=ScalarMotionRange({400,120,0,true},220,curve);
    const auto bottom=ScalarMotionRange({500,220,0,true},220,curve);
    CHECK(surface && buffer && height && bottom);
    if (!surface || !buffer || !height || !bottom) continue;
    CHECK(buffer->bounds.height==std::ceil(height->maximum));
    CHECK(surface->bottom()==std::ceil(bottom->maximum));
    for (double ms=0;ms<=220;ms+=.5) {
      const auto pose=SampleIndependentMotion(track,ms).bounds;
      CHECK(pose.height<=height->maximum+1e-9 && pose.bottom()<=bottom->maximum+1e-9);
    }
  }
}
void NativeLayerGeometryComposesWithoutScalingControls() {
  Policy policy;
  policy.window_chrome = WindowChromeMetrics{40,12,8,12,-4,20,24,2,6,18,92};
  const auto equal = [](Bounds a, Bounds b) {
    CHECK(Near(a.x,b.x,1e-8) && Near(a.y,b.y,1e-8));
    CHECK(Near(a.width,b.width,1e-8) && Near(a.height,b.height,1e-8));
  };
  const auto compose = [](Bounds base, const MotionLayerSample& layer,
                          Bounds parent, Bounds parent_base) {
    const double sx=parent.width/parent_base.width, sy=parent.height/parent_base.height;
    return Bounds{parent.x+sx*(base.x+layer.translation.x),
                  parent.y+sy*(base.y+layer.translation.y),
                  sx*base.width*layer.scale.x,sy*base.height*layer.scale.y};
  };
  IndependentMotionTrack track;
  track.generation=91;track.start_ms=1000;track.duration_ms=440;track.affected=true;
  track.track.from.card=track.track.to.card=1;
  track.track.from.window=track.track.to.window=2;
  track.track.from.bounds={-380.25,97.5,96,170};
  track.track.to.bounds={21.75,-.25,920,740};
  track.track.from.velocity={-470,190,80,-30};
  track.track.from.opacity=.2;track.track.to.opacity=.9;
  track.track.from.opacity_velocity=.3;
  const Bounds pane_base{33,17,731,583},title_base{0,0,731,76};
  for (auto mode:{Mode::kMap,Mode::kFocus,Mode::kMultitask})
    for (auto curve:{MotionCurve::kHermite,MotionCurve::kSpring,MotionCurve::kSettlingSpring,MotionCurve::kEase})
      for (bool reverse:{false,true}) {
        auto moving=track;moving.curve=curve;
        if (reverse) std::swap(moving.track.from,moving.track.to);
        for (double elapsed:{-10.0,0.0,.125,1.0,17.5,44.0,110.0,219.99,300.0,439.9,440.0,700.0}) {
          const auto expected=SampleIndependentMotion(moving,elapsed);
          const auto hits=MotionHitRegions(expected.bounds,mode,policy);
          for (auto part:{MotionRectangle::kPane,MotionRectangle::kContent}) {
            const auto sample=SampleMotionLayer(moving,elapsed,part,pane_base,mode,policy);
            CHECK(sample);if (!sample) continue;
            const Bounds actual{pane_base.x+sample->translation.x,pane_base.y+sample->translation.y,
                                pane_base.width*sample->scale.x,pane_base.height*sample->scale.y};
            equal(actual,part==MotionRectangle::kPane ? expected.bounds : hits.content);
            CHECK(sample->opacity==expected.opacity);
          }
          const auto title=SampleMotionLayer(moving,elapsed,MotionRectangle::kTitle,
              title_base,mode,policy,MotionLayerParent{MotionRectangle::kPane,pane_base});
          CHECK(title);if (!title) continue;
          equal(compose(title_base,*title,expected.bounds,pane_base),hits.title);
          CHECK(title->opacity==1); // The root's alpha must not be multiplied twice.
          const std::array parts{MotionRectangle::kLights,MotionRectangle::kIdentity,
              MotionRectangle::kBack,MotionRectangle::kForward,MotionRectangle::kStack,MotionRectangle::kMenu};
          const std::array wanted{hits.lights,hits.identity,hits.back,hits.forward,hits.stack,hits.menu};
          for (std::size_t index=0;index<parts.size();++index) {
            // Real child bounds may come from an earlier rendered row. They
            // need not equal either endpoint or share the parent's scale.
            const Bounds base{12+double(index)*85,9,parts[index]==MotionRectangle::kLights ? 60.0 : 24.0,20};
            const auto child=SampleMotionLayer(moving,elapsed,parts[index],base,
                mode,policy,MotionLayerParent{MotionRectangle::kTitle,title_base});
            CHECK(child);if (!child) continue;
            equal(compose(base,*child,hits.title,title_base),wanted[index]);
            CHECK(child->opacity==1);
            if (parts[index]==MotionRectangle::kLights) {
              CHECK(child->bounds.width==60 && child->bounds.height==20);
            } else if (parts[index]!=MotionRectangle::kIdentity && wanted[index].width>0) {
              CHECK(child->bounds.width==24 && child->bounds.height==24);
            }
          }
        }
      }
  auto collapsed=track;collapsed.track.from.bounds={10,20,0,0};
  const auto hidden=SampleMotionLayer(collapsed,0,MotionRectangle::kLights,{0,0,60,20},
      Mode::kMap,policy,MotionLayerParent{MotionRectangle::kPane,pane_base});
  CHECK(hidden && hidden->opacity==0 && hidden->scale.x==0 && hidden->scale.y==0);
  const auto revealed=SampleMotionLayer(collapsed,220,MotionRectangle::kLights,{0,0,60,20},
      Mode::kMap,policy,MotionLayerParent{MotionRectangle::kPane,pane_base});
  CHECK(revealed && revealed->opacity==1 && revealed->scale.x>0 && revealed->scale.y>0);
  const double nan=std::numeric_limits<double>::quiet_NaN();
  const double infinity=std::numeric_limits<double>::infinity();
  for (auto base:{Bounds{0,0,0,20},Bounds{0,0,20,-1},Bounds{nan,0,20,20},Bounds{0,0,infinity,20}})
    CHECK(!SampleMotionLayer(track,110,MotionRectangle::kPane,base,Mode::kMap,policy));
  for (double elapsed:{nan,infinity,-infinity})
    CHECK(!SampleMotionLayer(track,elapsed,MotionRectangle::kPane,pane_base,Mode::kMap,policy));
  CHECK(!SampleMotionLayer(track,110,MotionRectangle::kPane,pane_base,Mode::kMap,policy,
      MotionLayerParent{MotionRectangle::kPane,{0,0,0,20}}));
  CHECK(!SampleMotionLayer(track,110,static_cast<MotionRectangle>(99),pane_base,Mode::kMap,policy));
  CHECK(!SampleMotionLayer(track,110,MotionRectangle::kTitle,pane_base,Mode::kMap,policy,
      MotionLayerParent{static_cast<MotionRectangle>(99),pane_base}));
  auto invalid=track;invalid.track.to.bounds.x=infinity;
  CHECK(!SampleMotionLayer(invalid,440,MotionRectangle::kPane,pane_base,Mode::kMap,policy));
  invalid=track;invalid.track.to.opacity=nan;
  CHECK(!SampleMotionLayer(invalid,440,MotionRectangle::kPane,pane_base,Mode::kMap,policy));
  CHECK(!SampleMotionLayer(track,110,MotionRectangle::kPane,{0,0,1e-308,20},Mode::kMap,policy));
  CHECK(!SampleMotionLayer(track,110,MotionRectangle::kTitle,pane_base,Mode::kMap,policy,
      MotionLayerParent{MotionRectangle::kPane,{0,0,1e-308,20}}));
}
void PaintedIdentityKeepsPixelScaleInsideAnimatedClip() {
  Policy policy;
  policy.window_chrome = WindowChromeMetrics{40,12,8,12,-4,20,24,2,6,18,92};
  IndependentMotionTrack track;
  track.generation=92;track.duration_ms=440;track.affected=true;
  track.track.from.bounds={-380.25,97.5,80,170};
  track.track.to.bounds={21.75,-.25,920,740};
  track.track.from.velocity={-470,190,80,-30};
  track.track.from.opacity=.2;track.track.to.opacity=.9;
  const Bounds pane_base{33,17,731,583},title_base{0,0,731,76},
      clip_base{80,9,410,20};
  const MotionLayerParent parent{MotionRectangle::kIdentity,clip_base};
  for (auto mode:{Mode::kMap,Mode::kFocus,Mode::kMultitask})
    for (auto curve:{MotionCurve::kHermite,MotionCurve::kSpring,MotionCurve::kSettlingSpring,MotionCurve::kEase})
      for (bool reverse:{false,true}) {
        auto moving=track;moving.curve=curve;
        if (reverse) std::swap(moving.track.from,moving.track.to);
        for (double elapsed:{0.0,.125,17.5,110.0,219.99,300.0,439.9,440.0,700.0}) {
          const auto pose=SampleIndependentMotion(moving,elapsed);
          const auto hits=MotionHitRegions(pose.bounds,mode,policy);
          const auto pane=SampleMotionLayer(moving,elapsed,MotionRectangle::kPane,
              pane_base,mode,policy);
          const auto title=SampleMotionLayer(moving,elapsed,MotionRectangle::kTitle,
              title_base,mode,policy,MotionLayerParent{MotionRectangle::kPane,pane_base});
          const auto clip=SampleMotionLayer(moving,elapsed,MotionRectangle::kIdentity,
              clip_base,mode,policy,MotionLayerParent{MotionRectangle::kTitle,title_base});
          CHECK(pane && title && clip);
          if (!pane || !title || !clip) continue;
          // Favicon, text and badge painters can have different fractional
          // origins and natural dimensions. None may stretch with the clip.
          for (auto base:{Bounds{5.25,1.5,137,18},Bounds{-2,-1,16,16},Bounds{180,0,92,20}}) {
            const auto paint=SampleMotionLayer(moving,elapsed,MotionRectangle::kIdentity,
                base,mode,policy,parent,MotionLayerSizing::kPreservePixels);
            CHECK(paint);if (!paint) continue;
            CHECK(paint->opacity==1);
            CHECK(Near(paint->bounds.x,hits.identity.x+base.x));
            CHECK(Near(paint->bounds.y,hits.identity.y+base.y));
            CHECK(paint->bounds.width==base.width && paint->bounds.height==base.height);
            // Compose every real ancestor. A one-pixel glyph displacement
            // must still be one screen DIP in each axis throughout the path.
            const double sx=pane->scale.x*title->scale.x*clip->scale.x;
            const double sy=pane->scale.y*title->scale.y*clip->scale.y;
            CHECK(Near(sx*paint->scale.x,1,1e-8));
            CHECK(Near(sy*paint->scale.y,1,1e-8));
            CHECK(Near(hits.identity.x+sx*(base.x+paint->translation.x),
                       hits.identity.x+base.x,1e-8));
            CHECK(Near(hits.identity.y+sy*(base.y+paint->translation.y),
                       hits.identity.y+base.y,1e-8));
          }
        }
      }
  const Bounds paint_base{5,1,137,18};
  CHECK(!SampleMotionLayer(track,110,MotionRectangle::kIdentity,paint_base,
      Mode::kMap,policy,{},MotionLayerSizing::kPreservePixels));
  CHECK(!SampleMotionLayer(track,110,MotionRectangle::kTitle,paint_base,
      Mode::kMap,policy,parent,MotionLayerSizing::kPreservePixels));
  CHECK(!SampleMotionLayer(track,110,MotionRectangle::kIdentity,paint_base,
      Mode::kMap,policy,parent,static_cast<MotionLayerSizing>(99)));
  auto collapsed=track;collapsed.track.from.bounds={10,20,0,0};
  const auto hidden=SampleMotionLayer(collapsed,0,MotionRectangle::kIdentity,paint_base,
      Mode::kMap,policy,parent,MotionLayerSizing::kPreservePixels);
  CHECK(hidden && hidden->opacity==0 && hidden->scale.x==0 && hidden->scale.y==0);
  const auto revealed=SampleMotionLayer(collapsed,220,MotionRectangle::kIdentity,paint_base,
      Mode::kMap,policy,parent,MotionLayerSizing::kPreservePixels);
  CHECK(revealed && revealed->opacity==1 && revealed->bounds.width==paint_base.width);
}
}  // namespace
int main() {
  VisibleActorsCoverNewlyEnteringPanesWithoutBindingOffscreenOwners();
  ResizeBandFollowsBothCornersThroughMoveResizeAndCollapse();
  ConstrainedSceneProjectsOnePoseIntoEveryNativeChild();
  PaintSurfaceContainsVisibleOvershootWithoutViewportSizedAllocations();
  PaintSurfaceCoversTracksThatMoveOnlySomeCoordinates();
  NativeLayerGeometryComposesWithoutScalingControls();
  PaintedIdentityKeepsPixelScaleInsideAnimatedClip();
  std::cout<<checks<<" layer geometry checks, "<<failures<<" failures\n";
  return failures ? 1 : 0;
}
