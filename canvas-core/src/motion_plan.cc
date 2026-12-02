#include "canvas_core/motion_plan.h"
#include "canvas_core/map_camera.h"

#include <functional>
#include <limits>
#include <map>
#include <set>
#include <tuple>

namespace holodesk::canvas {
namespace {
constexpr double kSpringOmega = 18;
ScalarSample SampleSpring(ScalarMotion track,double seconds) {
  const double a=track.from-track.to,b=track.velocity+kSpringOmega*a,
      e=std::exp(-kSpringOmega*seconds);
  return {track.to+(a+b*seconds)*e,
          (b-kSpringOmega*(a+b*seconds))*e};
}
// The design system's cubic-bezier(x1, y1, x2, y2) between (0, 0) and (1, 1),
// as CSS defines it: progress at time u is y(s) where x(s) = u. Everything
// below is correctly rounded arithmetic and no libm, so every compiler samples
// the same bits.
struct Bezier {
  double x1, y1, x2, y2;
  // The highest progress the curve reaches. The spring's y'(s) = 0 at s = 7/11,
  // where y = 1401.4 / 1331, an overshoot of 5.3%.
  double peak;
};
constexpr Bezier kSpringBezier{.34, 1.4, .64, 1, 1401.4 / 1331};
constexpr Bezier kEaseBezier{.2, 0, 0, 1, 1};
const Bezier& BezierOf(MotionCurve curve) {
  return curve==MotionCurve::kEase ? kEaseBezier : kSpringBezier;
}
double Axis(double p1,double p2,double s) {
  return s*(3*p1+s*(3*p2-6*p1+s*(1-3*p2+3*p1)));
}
double AxisSlope(double p1,double p2,double s) {
  return 3*p1+s*(6*p2-12*p1+s*(3-9*p2+9*p1));
}
// Both curves have x(s) increasing with a slope well above zero, so twelve
// bisection steps bracket s within 2^-12 and four Newton steps then converge
// to rounding error. The fixed counts keep the result reproducible.
ScalarSample SampleProgress(const Bezier& bezier,double u) {
  double low=0,high=1;
  for (int step=0;step<12;++step) {
    const double mid=(low+high)/2;
    if (Axis(bezier.x1,bezier.x2,mid)<u) low=mid; else high=mid;
  }
  double s=(low+high)/2;
  for (int step=0;step<4;++step)
    s-=(Axis(bezier.x1,bezier.x2,s)-u)/AxisSlope(bezier.x1,bezier.x2,s);
  return {Axis(bezier.y1,bezier.y2,s),
          AxisSlope(bezier.y1,bezier.y2,s)/AxisSlope(bezier.x1,bezier.x2,s)};
}
// A move that starts while its value is moving adds a term that begins at the
// part of that velocity the bezier's own initial speed (y1/x1 times the
// distance per second) does not already supply, then dies away: u(1-u)^8 has
// zero value and slope at both ends, peaks at 8^8/9^9 of its scale at u = 1/9,
// and is at 30% of that peak at u = 1/3 and 5% at u = 1/2. The first frames
// continue at the velocity the value was shown at, and the excursion the
// velocity causes is bounded by that peak. A move from rest adds nothing.
constexpr double kCarryPeak = 16777216. / 387420489.;
// Any nonzero velocity is movement; `moving` adds a standstill reached mid-move.
bool Moving(const ScalarMotion& track) {return track.moving || track.velocity!=0;}
double CarriedVelocity(ScalarMotion track,double seconds,const Bezier& bezier) {
  return Moving(track) ?
      track.velocity-(track.to-track.from)*(bezier.y1/bezier.x1)/seconds : 0;
}
// A bezier solved at one time. A pane's four coordinates and their velocities
// share it, so a track solves once however many scalars it samples.
struct Solved {
  double u;
  ScalarSample progress;
};
Solved Solve(const Bezier& bezier,double elapsed,double duration) {
  const double u=elapsed/duration;
  return {u,SampleProgress(bezier,u)};
}
ScalarSample SampleBezier(ScalarMotion track,const Solved& solved,double duration,
                          const Bezier& bezier) {
  const double u=solved.u, seconds=duration/1000, left=1-u;
  const double left2=left*left, left4=left2*left2;
  const double distance=track.to-track.from,
      carried=CarriedVelocity(track,seconds,bezier);
  return {track.from+distance*solved.progress.value+carried*seconds*u*(left4*left4),
          distance*solved.progress.velocity/seconds+carried*(left4*left2*left)*(1-9*u)};
}
bool IsBezier(MotionCurve curve) {
  return curve==MotionCurve::kSettlingSpring || curve==MotionCurve::kEase;
}
// SampleScalar, optionally with the bezier already solved for this time.
ScalarSample SampleCurve(ScalarMotion track,double elapsed,double duration,
                         MotionCurve curve,const Solved* solved) {
  if (duration<=0 || elapsed>=duration) return {track.to,0};
  if (elapsed<=0) return {track.from,track.velocity};
  const double seconds=elapsed/1000, total=duration/1000;
  if (curve==MotionCurve::kSpring) return SampleSpring(track,seconds);
  if (IsBezier(curve)) {
    const auto& bezier=BezierOf(curve);
    return SampleBezier(track,solved ? *solved : Solve(bezier,elapsed,duration),
                        duration,bezier);
  }
  const double t=seconds/total,t2=t*t,t3=t2*t;
  return {(2*t3-3*t2+1)*track.from+(t3-2*t2+t)*track.velocity*total+(-2*t3+3*t2)*track.to,
          ((6*t2-6*t)*track.from+(3*t2-4*t+1)*track.velocity*total+(-6*t2+6*t)*track.to)/total};
}
bool Key(const MotionSample& a, const MotionSample& b) {
  return a.card == b.card && a.window == b.window && a.role == b.role;
}
const MotionSample* Pane(const MotionFrame& frame, Id card) {
  for (const auto& sample : frame.samples)
    if (sample.card == card && sample.role == MotionRole::kPane) return &sample;
  return nullptr;
}
// The copy of a card that is collapsing, which is how a frame shows it once the
// layout has no pane for it.
const MotionSample* Collapsing(const MotionFrame& frame, Id card) {
  for (const auto& sample : frame.samples)
    if (sample.card == card && sample.role == MotionRole::kOutgoing) return &sample;
  return nullptr;
}
// What a frame shows of a card: its pane, or, while it collapses, its copy.
const MotionSample* Shown(const MotionFrame& frame, Id card) {
  const auto* pane = Pane(frame, card);
  return pane ? pane : Collapsing(frame, card);
}
// Whether a track keeps its destination's bounds for the whole motion: a
// crossfade changes opacity only, except for a ghost, which floats above every
// pane, and a window that follows another place into its card.
bool FixedBounds(const MotionPlan& plan,const MotionTrack& track) {
  return plan.constraint==MotionConstraint::kCrossfade && track.to.role!=MotionRole::kDrag &&
         std::find(plan.crossing_cards.begin(),plan.crossing_cards.end(),track.to.card)==
             plan.crossing_cards.end();
}
bool Finite(Bounds r) {
  return std::isfinite(r.x) && std::isfinite(r.y) && std::isfinite(r.width) &&
         std::isfinite(r.height);
}
bool Near(Bounds a, Bounds b) {
  return std::abs(a.x-b.x) < 1e-6 && std::abs(a.y-b.y) < 1e-6 &&
         std::abs(a.width-b.width) < 1e-6 && std::abs(a.height-b.height) < 1e-6;
}
// Projection and slot shaping can place an exact document size a few
// floating-point steps above an integer. Preserve true fractional sizes.
double RemoveMapHeightRoundoff(double height) {
  const double integer = std::round(height);
  const double tolerance =
      8 * std::numeric_limits<double>::epsilon() * std::max(1.0, height);
  return std::abs(height - integer) <= tolerance ? integer : height;
}
bool PanesOverlap(const MotionFrame& frame) {
  for (std::size_t i=0;i<frame.samples.size();++i)
    for (std::size_t j=i+1;j<frame.samples.size();++j)
      if (frame.samples[i].role==MotionRole::kPane && frame.samples[j].role==MotionRole::kPane &&
          Intersects(frame.samples[i].bounds,frame.samples[j].bounds)) return true;
  return false;
}
struct Mixed {
  Bounds value, velocity;
};
Mixed Mix(Bounds a, Bounds b, Bounds velocity, bool moving, double t, double duration,
          MotionCurve curve) {
  std::optional<Solved> solved;
  if (IsBezier(curve) && duration>0 && t>0 && t<duration)
    solved=Solve(BezierOf(curve),t,duration);
  const auto scalar = [&](double x, double y, double v) {
    return SampleCurve({x,y,v,moving}, t, duration, curve, solved ? &*solved : nullptr);
  };
  const auto x=scalar(a.x,b.x,velocity.x), y=scalar(a.y,b.y,velocity.y),
      width=scalar(a.width,b.width,velocity.width),
      height=scalar(a.height,b.height,velocity.height);
  return {{x.value,y.value,width.value,height.value},
          {x.velocity,y.velocity,width.velocity,height.velocity}};
}
MotionSample SampleTrack(const MotionTrack& track, double elapsed, double duration,
                         MotionCurve curve, bool fixed_bounds, bool affected,
                         bool edit_ready) {
  if (duration <= 0 || elapsed >= duration) return track.to;
  auto sample = track.to;
  const ScalarMotion fade{track.from.opacity, track.to.opacity, track.from.opacity_velocity};
  const auto opacity = track.opacity_ms > 0
      ? SampleScalar(fade, elapsed, std::min(track.opacity_ms, duration), MotionCurve::kEase)
      : SampleScalar(fade, elapsed, duration);
  sample.opacity = std::clamp(opacity.value, 0.0, 1.0);
  sample.opacity_velocity = opacity.velocity;
  // A rectangle is moving or at rest as a whole, so its edges share one shape.
  const auto mixed = Mix(track.from.bounds, track.to.bounds, track.from.velocity,
                         TrackMoving(track), elapsed, duration, curve);
  sample.bounds = fixed_bounds ? track.to.bounds : mixed.value;
  sample.velocity = mixed.velocity;
  sample.bounds.width = std::max(0.0, sample.bounds.width);
  sample.bounds.height = std::max(0.0, sample.bounds.height);
  const bool pane = sample.role == MotionRole::kPane;
  sample.interactive = pane && edit_ready && sample.opacity > .01 &&
      sample.bounds.width >= 1 && sample.bounds.height >= 1;
  sample.frozen = !pane || affected;
  return sample;
}
std::set<Id> Leaves(const Tile& tree) {
  if (tree.leaf()) return {tree.card};
  auto a=Leaves(tree.children[0]), b=Leaves(tree.children[1]);
  a.insert(b.begin(),b.end());
  return a;
}
std::optional<Bounds> GroupBounds(const Tile& tree, const MotionFrame& frame) {
  std::optional<Bounds> result;
  for (Id card : Leaves(tree)) {
    const auto* sample=Shown(frame,card);
    if (!sample) continue;
    const auto r=sample->bounds;
    if (!result) result=r;
    else {
      const double right=std::max(result->right(),r.right());
      const double bottom=std::max(result->bottom(),r.bottom());
      result->x=std::min(result->x,r.x);result->y=std::min(result->y,r.y);
      result->width=right-result->x;result->height=bottom-result->y;
    }
  }
  return result;
}
Bounds GroupVelocity(const Tile& tree,const MotionFrame& frame) {
  const MotionSample *left=nullptr,*right=nullptr,*top=nullptr,*bottom=nullptr;
  for (Id id:Leaves(tree)) {
    const auto* s=Shown(frame,id);if(!s) continue;
    if (!left || s->bounds.x<left->bounds.x) left=s;
    if (!right || s->bounds.right()>right->bounds.right()) right=s;
    if (!top || s->bounds.y<top->bounds.y) top=s;
    if (!bottom || s->bounds.bottom()>bottom->bounds.bottom()) bottom=s;
  }
  if (!left) return {};
  return {left->velocity.x,top->velocity.y,
          right->velocity.x+right->velocity.width-left->velocity.x,
          bottom->velocity.y+bottom->velocity.height-top->velocity.y};
}
// Whether `presented` is the tiles a frame in the middle of a collapse stands on:
// those of the layout now, `kept`, and a tile for each pane that the frame shows
// only by its fading copy, of which there is at least one.
bool TilesOfCollapse(const Tile& presented, const Tile& kept, const MotionFrame& from) {
  const auto shown=Leaves(presented), alive=Leaves(kept);
  if (!std::includes(shown.begin(),shown.end(),alive.begin(),alive.end())) return false;
  bool collapsing=false;
  for (Id card:shown) {
    if (alive.contains(card)) continue;
    if (Pane(from,card) || !Collapsing(from,card)) return false;
    collapsing=true;
  }
  return collapsing;
}
// The minimums a plan holds its panes to, as the policy that tree measures take.
Policy PlanMinimums(const MotionPlan& plan) {
  Policy minimums;
  minimums.min_width=plan.minimum.width;minimums.min_height=plan.minimum.height;
  return minimums;
}
// Expand a source leaf into a collapsed target split, or retain a source split
// until a removed branch has shrunk to zero. No independent pane interpolation.
// `presented` is the tiles `from` was shown on while a plan was in flight.
bool PreparePartition(MotionPlan& plan, const MotionFrame& from,
                        const MotionFrame& to, const Policy& policy,
                        const Tile* presented) {
  auto tree_for=[&](const Layout& layout)->std::optional<Tile> {
    if (layout.mode==Mode::kMultitask) return layout.tree;
    if (layout.mode==Mode::kFocus) {
      Id next=layout.next_id;
      const auto* group=FindMapDock(layout,layout.active);
      const auto ids=group ? MapDockMembers(layout,*group)
                           : std::vector<Id>{layout.active};
      // Focus panes sit edge to edge, so the tree needs room for panes alone.
      Policy edge_to_edge=policy;
      edge_to_edge.pane_gutter=edge_to_edge.pane_inset=0;
      edge_to_edge.pane_bottom_reserve = 0;
      return BuildWorkspaceTiles(layout,ids,plan.viewport,edge_to_edge,&next);
    }
    return {};
  };
  auto a=tree_for(plan.source);
  const auto b=tree_for(plan.target);
  if (!a || !b) return false;
  // Interrupting a collapse goes on from where it is shown: the panes still
  // collapsing keep their tiles, so they and their neighbours move on from the
  // frame, whether the collapse is carried on or turned back.
  if (presented && TilesOfCollapse(*presented,*a,from)) a=*presented;
  auto old_ids=Leaves(*a), new_ids=Leaves(*b);
  const bool adding=std::includes(new_ids.begin(),new_ids.end(),old_ids.begin(),old_ids.end());
  const bool removing=std::includes(old_ids.begin(),old_ids.end(),new_ids.begin(),new_ids.end());
  if (!adding && !removing) return false;
  plan.partition=adding ? *b : *a;
  auto ratio_for=[&](const Tile& node,const MotionFrame& frame,
                     const std::set<Id>& ids)->std::optional<double> {
    const auto left_ids=Leaves(node.children[0]), right_ids=Leaves(node.children[1]);
    bool left=false,right=false;
    for (Id id:left_ids) left |= ids.contains(id);
    for (Id id:right_ids) right |= ids.contains(id);
    if (!left) return 0;
    if (!right) return 1;
    const auto x=GroupBounds(node.children[0],frame);
    const auto y=GroupBounds(node.children[1],frame);
    if (!x || !y) return {};
    const bool across=node.axis==Axis::kAcross;
    // Neighbours abut, or sit one (pixel-rounded) gutter apart.
    const double gap=across ? y->x-x->right() : y->y-x->bottom();
    if (!GapMatchesGutter(gap,plan.spacing.gutter,1e-4)) return {};
    const double len=(across ? y->right()-x->x : y->bottom()-x->y)-gap;
    return len>0 ? std::optional<double>((across ? x->width : x->height)/len) : std::nullopt;
  };
  bool valid=true;
  std::function<void(const Tile&)> visit=[&](const Tile& node) {
    if (node.leaf()) return;
    auto start=ratio_for(node,from,old_ids), end=ratio_for(node,to,new_ids);
    // A split whose panes all leave has nothing in the target to measure a ratio
    // from, so it keeps its shares and they close as a whole.
    const auto leaves=Leaves(node);
    const bool leaving=std::none_of(leaves.begin(),leaves.end(),
                                    [&](Id id){return new_ids.contains(id);});
    if (start && leaving) end=start;
    if (!start || !end) {valid=false;return;}
    double velocity=0;
    bool moving=false;
    // Infer boundary velocity from the presented child; this preserves a
    // running divider's velocity when a second target arrives.
    const auto child=GroupBounds(node.children[0],from);
    const auto parent=GroupBounds(node,from);
    if (child && parent) {
      const auto child_velocity=GroupVelocity(node.children[0],from);
      const auto parent_velocity=GroupVelocity(node,from);
      const bool across=node.axis==Axis::kAcross;
      // The gap ratio_for measures in the same frame; zero while one side is absent.
      const auto trailing=GroupBounds(node.children[1],from);
      const double gap=!trailing ? 0 : across ? trailing->x-child->right()
                                              : trailing->y-child->bottom();
      const double len=(across ? parent->width : parent->height)-gap;
      const double extent=across ? child->width : child->height;
      const double v=across ? child_velocity.width : child_velocity.height;
      const double parent_v=across ? parent_velocity.width : parent_velocity.height;
      // The gutter between the sides closes with a collapsing one, so the length
      // the ratio is a share of shortens by the gap's speed as well.
      const auto trailing_velocity=!trailing ? Bounds{} : GroupVelocity(node.children[1],from);
      const double gap_v=!trailing ? 0 : across
          ? trailing_velocity.x-child_velocity.x-child_velocity.width
          : trailing_velocity.y-child_velocity.y-child_velocity.height;
      if (len>0) velocity=(v*len-extent*(parent_v-gap_v))/(len*len);
      // A ratio that holds still while its panes move is moving all the same
      // (a standstill reached mid-move), and the spring then carries on from
      // that instead of leaving at its own initial speed.
      moving=child_velocity!=Bounds{} || parent_velocity!=Bounds{};
    }
    const auto minimums=PlanMinimums(plan);
    const auto below_minimum=[&](const Tile& side) {
      const auto shown=GroupBounds(side,from);
      const auto least=TreeMinimum(side,minimums,plan.spacing.gutter);
      return shown && (node.axis==Axis::kAcross ? shown->width<least.width-1e-6
                                                : shown->height<least.height-1e-6);
    };
    // Nor is either side held when the whole split leaves: it goes with its panes
    // at whatever speed they had, even when one rests exactly at its minimum.
    plan.splits.push_back({node.id,{*start,*end,velocity,moving},
                           leaving || below_minimum(node.children[0]),
                           leaving || below_minimum(node.children[1])});
    for (const auto& child_node:node.children) visit(child_node);
  };
  visit(*plan.partition);
  if (!valid) {plan.partition.reset();plan.splits.clear();}
  return valid;
}
// A split's ratio `elapsed` into the plan, on its curve. The spring carries it
// past its target, and an outer split may take room from a nested one, so it is
// held where both sides keep their minimums in the room the split has now, not
// in the room it had at either end of the motion. Only a side that appears or
// vanishes reaches 0 or 1, and a side that was shown under its minimum when the
// plan began is not held at it, or its first frame would move it.
double SplitRatio(const MotionPlan& plan,const Tile& node,const SplitMotion& split,
                  Bounds r,double elapsed) {
  const double ratio=std::clamp(
      SampleScalar(split.ratio,elapsed,plan.duration_ms,plan.curve).value,0.0,1.0);
  const bool across=node.axis==Axis::kAcross;
  const double length=(across ? r.width : r.height)-plan.spacing.gutter;
  if (node.children.size()!=2 || length<=0) return ratio;
  const auto minimums=PlanMinimums(plan);
  const auto a=TreeMinimum(node.children[0],minimums,plan.spacing.gutter),
      b=TreeMinimum(node.children[1],minimums,plan.spacing.gutter);
  const double low=(across ? a.width : a.height)/length,
      high=1-(across ? b.width : b.height)/length;
  if (low>high) return ratio;
  const bool leading_free=split.ratio.from<=0 || split.ratio.to<=0 || split.leading_below_minimum,
      trailing_free=split.ratio.from>=1 || split.ratio.to>=1 || split.trailing_below_minimum;
  return std::clamp(ratio,leading_free ? 0 : low,trailing_free ? 1 : high);
}
TileGeometry PlacePartition(const MotionPlan& plan,double elapsed,bool subpixel,
                            std::map<Id,double>* ratios=nullptr) {
  TileGeometry result;
  const double scale=std::max(.01,plan.pixel_scale);
  std::function<void(const Tile&,Bounds)> place=[&](const Tile& node,Bounds r) {
    if (node.leaf()) {result.panes.push_back({node.card,r});return;}
    const auto track=std::find_if(plan.splits.begin(),plan.splits.end(),
                                  [&](const auto& split){return split.node==node.id;});
    const double ratio=track==plan.splits.end() ? node.ratio :
        SplitRatio(plan,node,*track,r,elapsed);
    if (ratios) (*ratios)[node.id]=ratio;
    auto a=r,b=r;
    const bool across=node.axis==Axis::kAcross;
    const double start=across ? r.x : r.y, extent=across ? r.width : r.height;
    // A collapsing child takes its gutter with it: the gutter never exceeds
    // the child's nominal share, so it closes continuously at ratio 0 or 1.
    const double gutter=std::clamp(extent*std::min(ratio,1-ratio),0.0,plan.spacing.gutter);
    const double len=extent-gutter;
    const double edge=ratio<=0 ? start : ratio>=1 ? start+len :
        std::clamp(subpixel ? start+len*ratio :
                     std::round((start+len*ratio)*scale)/scale,start,start+len);
    const double after=gutter<=0 ? edge : std::clamp(subpixel ? edge+gutter :
        std::round((edge+gutter)*scale)/scale,edge,start+extent);
    if (across) {a.width=edge-r.x;b.x=after;b.width=r.right()-after;}
    else {a.height=edge-r.y;b.y=after;b.height=r.bottom()-after;}
    const double center=(edge+after)/2;
    const Bounds line=across ? Bounds{center,r.y,0,r.height} : Bounds{r.x,center,r.width,0};
    const Bounds band=across ? Bounds{edge,r.y,after-edge,r.height}
                             : Bounds{r.x,edge,r.width,after-edge};
    result.dividers.push_back({node.id,node.axis,line,
        DividerHit(node.axis,band,plan.spacing.gutter>0 ? plan.divider_hit_outset : 6),
        band});
    place(node.children[0],a);place(node.children[1],b);
  };
  place(*plan.partition,InsetBounds(plan.viewport,plan.spacing));
  return result;
}
// A stack change can keep every partition edge fixed. Its independent opacity
// tracks need no coupled layout sampling, while a moving divider still does.
bool StationaryPartition(const MotionPlan& plan) {
  if (plan.constraint!=MotionConstraint::kPartition || !plan.partition ||
      plan.tracks.empty() || !Finite(plan.viewport) || plan.viewport.width<=0 ||
      plan.viewport.height<=0 || !std::isfinite(plan.pixel_scale) || plan.pixel_scale<=0)
    return false;
  std::set<Id> nodes;
  std::function<bool(const Tile&,size_t)> valid=[&](const Tile& node,size_t depth) {
    if (depth>64 || nodes.size()>=1024 || !node.id || !nodes.insert(node.id).second)
      return false;
    if (node.leaf()) return node.card!=0;
    if (node.children.size()!=2 || !std::isfinite(node.ratio) ||
        node.ratio<0 || node.ratio>1 ||
        (node.axis!=Axis::kAcross && node.axis!=Axis::kDown)) return false;
    const auto split=std::find_if(plan.splits.begin(),plan.splits.end(),
                                  [&](const auto& s){return s.node==node.id;});
    if (split!=plan.splits.end() &&
        (!std::isfinite(split->ratio.from) || split->ratio.from!=split->ratio.to ||
         split->ratio.from<0 || split->ratio.from>1 || split->ratio.velocity!=0))
      return false;
    return valid(node.children[0],depth+1) && valid(node.children[1],depth+1);
  };
  if (!valid(*plan.partition,0)) return false;
  const auto geometry=PlacePartition(plan,0,false);
  for (const auto& track:plan.tracks) {
    if (!Near(track.from.bounds,track.to.bounds) || track.from.velocity!=Bounds{}) return false;
    const auto pane=std::find_if(geometry.panes.begin(),geometry.panes.end(),
                                [&](const auto& p){return p.card==track.to.card;});
    if (pane==geometry.panes.end() || !Near(pane->bounds,track.to.bounds)) return false;
  }
  return true;
}
MotionFrame Sample(const MotionPlan& plan,double now,bool velocities,bool subpixel=false) {
  MotionFrame result;
  if (plan.target.mode==Mode::kMap)
    result.camera=MapCameraPose{{plan.target.camera_x,plan.target.camera_y},{},false,now};
  result.generation=plan.generation;result.time_ms=now;result.waiting=plan.waiting;
  const double elapsed=plan.waiting ? 0 : std::max(0.0,now-plan.start_ms);
  result.progress=plan.duration_ms>0 ? std::clamp(elapsed/plan.duration_ms,0.0,1.0) : 1;
  result.animating=plan.waiting || result.progress<1;
  if (!result.animating) {
    result.dividers=plan.destination_dividers;
    for (const auto& track:plan.tracks)
      if (track.to.role==MotionRole::kPane) result.samples.push_back(track.to);
    return result;
  }
  result.edit_ready=!result.animating || plan.constraint==MotionConstraint::kMap ||
                     plan.constraint==MotionConstraint::kPartition ||
                     plan.constraint==MotionConstraint::kCrossfade;
  const auto partition=plan.partition ? PlacePartition(plan,elapsed,subpixel) : TileGeometry{};
  result.dividers=partition.dividers;
  for (const auto& track:plan.tracks) {
    if (!result.animating && track.to.role!=MotionRole::kPane) continue;
    auto sample = SampleTrack(track, elapsed, plan.duration_ms, plan.curve,
        FixedBounds(plan, track),
        std::find(plan.affected_cards.begin(), plan.affected_cards.end(), track.to.card) !=
            plan.affected_cards.end(), result.edit_ready);
    if (plan.live_map_surfaces && sample.role != MotionRole::kDrag)
      sample.frozen = false;
    // A ghost floats above the panes and goes its own way.
    if (plan.partition && sample.role != MotionRole::kDrag) {
      const auto placement=std::find_if(partition.panes.begin(),partition.panes.end(),
                                       [&](const auto& p){return p.card==sample.card;});
      if (placement!=partition.panes.end()) sample.bounds=placement->bounds;
    }
    // Partition geometry can collapse a child after the ordinary track sample.
    sample.interactive = sample.role == MotionRole::kPane && result.edit_ready &&
                         sample.opacity > .01 && sample.bounds.width >= 1 &&
                         sample.bounds.height >= 1;
    result.samples.push_back(sample);
  }
  if (plan.constraint==MotionConstraint::kMap && result.animating) {
    auto scene=plan.target;
    // Retain only unchanged link constraints during the join trajectory. New
    // joins become authoritative at its endpoint; old groups stay coherent.
    std::erase_if(scene.map_docks,[&](const auto& dock) {
      return std::find(plan.source.map_docks.begin(),plan.source.map_docks.end(),dock)==plan.source.map_docks.end();
    });
    bool removed=true;
    while (removed) {
      const auto count=scene.map_docks.size();
      std::erase_if(scene.map_docks,[&](const auto& dock) {
        return (!FindCard(scene,dock.first) && !FindMapDockNode(scene,dock.first)) ||
               (!FindCard(scene,dock.second) && !FindMapDockNode(scene,dock.second));
      });
      removed=count!=scene.map_docks.size();
    }
    const auto inset_for = [&](const Card& card) {
      Policy policy;
      policy.map_card_inset = plan.map_card_inset;
      policy.map_gap = plan.map_gap;
      policy.map_compact_control_width = plan.map_compact_control_width;
      policy.map_min_screen_gap = plan.map_min_screen_gap;
      policy.window_chrome = plan.map_window_chrome;
      return MapCardInset(card.bounds, plan.viewport, policy, card.windows.size());
    };
    for (const auto& sample:result.samples) {
      if (sample.role!=MotionRole::kPane) continue;
      auto* card=FindCard(scene,sample.card);if (!card) continue;
      const auto restored = RestoreMapWorldBounds(card->bounds, sample.bounds,
          plan.viewport, {scene.camera_x, scene.camera_y}, 0,
          inset_for(*card));
      if (restored) card->bounds = ClampMap(*restored);
    }
    // Repairing a frame that starts out overlapping would fling neighbours
    // around the overlapping card until their own paths clear it. The same goes
    // for a window crossing others on purpose, whose spring overshoots its
    // place: it stays where it is sampled, out of the repair, and pushes nobody.
    if (!plan.overlapping_start) {
      std::vector<Card> crossing;
      for (Id id:plan.crossing_cards) {
        const auto it=std::find_if(scene.cards.begin(),scene.cards.end(),
                                   [&](const Card& c){return c.id==id;});
        if (it==scene.cards.end() || FindMapDock(scene,id)) continue;
        crossing.push_back(*it);scene.cards.erase(it);
      }
      scene.cards=RepairMapGroups(scene,FindCard(scene,scene.active) ? scene.active : 0,0);
      scene.cards.insert(scene.cards.end(),crossing.begin(),crossing.end());
    }
    for (auto& sample:result.samples)
      if (sample.role==MotionRole::kPane)
        if (const auto* card=FindCard(scene,sample.card))
          sample.bounds=ProjectMapCard(card->bounds,plan.viewport,
              scene.camera_x,scene.camera_y,inset_for(*card));
    auto linked=plan.target;
    linked.cards=scene.cards;
    if (!ValidateLayout(linked,Policy{}).empty()) result.edit_ready=false;
  }
  if (plan.partition && result.animating)
    for (const auto& sample:result.samples)
      if (sample.role==MotionRole::kPane &&
          (sample.bounds.width<plan.minimum.width || sample.bounds.height<plan.minimum.height))
        result.edit_ready=false;
  if (!result.edit_ready)
    for (auto& sample:result.samples) sample.interactive=false;
  if (velocities && result.animating && !plan.native_independent && !plan.waiting && elapsed>.25) {
    const auto before=Sample(plan,now-.25,false,true),after=Sample(plan,now+.25,false,true);
    for (auto& sample:result.samples) {
      const auto a=std::find_if(before.samples.begin(),before.samples.end(),[&](auto& s){return Key(s,sample);});
      const auto b=std::find_if(after.samples.begin(),after.samples.end(),[&](auto& s){return Key(s,sample);});
      if (a!=before.samples.end() && b!=after.samples.end())
        sample.velocity={(b->bounds.x-a->bounds.x)*2000,(b->bounds.y-a->bounds.y)*2000,
                         (b->bounds.width-a->bounds.width)*2000,(b->bounds.height-a->bounds.height)*2000};
    }
  }
  return result;
}
// Multitask panes tile the inset working area with exactly one gutter between
// every split's two sides, each side spanning the split's cross extent. Only a
// collapsing (outgoing) side may close its gutter early.
bool TilesWithGutters(const Tile& tree,const MotionFrame& frame,Bounds inner,
                      double gutter,double scale) {
  scale=std::max(.01,scale);
  const double steps=gutter*scale;
  const double tolerance=std::abs(steps-std::round(steps))<1e-9 ? 1e-4 : 1/scale+1e-4;
  std::set<Id> panes;
  for (const auto& sample:frame.samples)
    if (sample.role==MotionRole::kPane) panes.insert(sample.card);
  std::map<Id,std::pair<Bounds,bool>> shown;
  for (const auto& sample:frame.samples) {
    // A collapsing pane keeps its edge at zero extent, so its sibling's
    // gutter is still measured against it on the plan's last frames.
    const bool collapsing=sample.role==MotionRole::kOutgoing;
    if (sample.role==MotionRole::kDrag ||
        (!collapsing && (sample.bounds.width<=0 || sample.bounds.height<=0)) ||
        (collapsing && panes.contains(sample.card))) continue;
    shown[sample.card]={sample.bounds,collapsing};
  }
  bool valid=true;
  std::function<std::optional<std::pair<Bounds,bool>>(const Tile&)> group=
      [&](const Tile& node)->std::optional<std::pair<Bounds,bool>> {
    if (node.leaf()) {
      const auto it=shown.find(node.card);
      if (it==shown.end()) return {};
      return it->second;
    }
    if (node.children.size()!=2) {valid=false;return {};}
    const auto a=group(node.children[0]),b=group(node.children[1]);
    if (!a || !b) return a ? a : b;
    const auto x=a->first,y=b->first;
    const bool across=node.axis==Axis::kAcross;
    const double gap=across ? y.x-x.right() : y.y-x.bottom();
    const bool collapsing=a->second || b->second;
    const bool spans=across
        ? std::abs(x.y-y.y)<=tolerance && std::abs(x.bottom()-y.bottom())<=tolerance
        : std::abs(x.x-y.x)<=tolerance && std::abs(x.right()-y.right())<=tolerance;
    if (!spans || (collapsing ? gap<-1e-4 || gap>gutter+tolerance
                              : std::abs(gap-gutter)>tolerance)) valid=false;
    const double left=std::min(x.x,y.x),top=std::min(x.y,y.y);
    return std::pair<Bounds,bool>{{left,top,std::max(x.right(),y.right())-left,
                                   std::max(x.bottom(),y.bottom())-top},collapsing};
  };
  const auto all=group(tree);
  return valid && all && std::abs(all->first.x-inner.x)<=tolerance &&
         std::abs(all->first.y-inner.y)<=tolerance &&
         std::abs(all->first.right()-inner.right())<=tolerance &&
         std::abs(all->first.bottom()-inner.bottom())<=tolerance;
}
}  // namespace
bool TrackMoving(const MotionTrack& track) {return track.from.velocity != Bounds{};}
ScalarSample SampleScalar(ScalarMotion track,double elapsed,double duration,MotionCurve curve) {
  return SampleCurve(track,elapsed,duration,curve,nullptr);
}
std::optional<ScalarRange> ScalarMotionRange(ScalarMotion track, double duration,
                                           MotionCurve curve) {
  if (!std::isfinite(track.from) || !std::isfinite(track.to) ||
      !std::isfinite(track.velocity) || !std::isfinite(duration) || duration < 0 ||
      (curve!=MotionCurve::kHermite && curve!=MotionCurve::kSpring &&
       curve!=MotionCurve::kSettlingSpring && curve!=MotionCurve::kEase)) return {};
  if (duration==0) return ScalarRange{track.to,track.to};
  ScalarRange range{std::min(track.from,track.to),std::max(track.from,track.to)};
  const auto include=[&](double value) {
    if (!std::isfinite(value)) return false;
    range.minimum=std::min(range.minimum,value);
    range.maximum=std::max(range.maximum,value);
    return true;
  };
  if (curve==MotionCurve::kHermite) {
    // The Hermite curve's Bezier controls are from, from+v*T/3, to, to.
    // Their convex hull bounds every point, even after an interrupted move.
    if (!include(track.from+track.velocity*(duration/1000)/3)) return {};
  } else if (curve!=MotionCurve::kSpring) {
    // Progress stays within [0, peak] and the carried term u(1-u)^8 within
    // [0, 8^8/9^9], so the sum of their extremes bounds every point, a little
    // beyond what both reach at once.
    const auto& bezier=BezierOf(curve);
    const double seconds=duration/1000, distance=track.to-track.from,
        carried=CarriedVelocity(track,seconds,bezier)*seconds*kCarryPeak;
    if (!std::isfinite(distance) || !std::isfinite(carried)) return {};
    if (!include(track.from+std::min(0.0,distance*bezier.peak)+std::min(0.0,carried)) ||
        !include(track.from+std::max(0.0,distance*bezier.peak)+std::max(0.0,carried)))
      return {};
  } else {
    const double a=track.from-track.to,b=track.velocity+kSpringOmega*a;
    if (!std::isfinite(a) || !std::isfinite(b)) return {};
    // Include the continuous limit before SampleScalar installs the exact
    // endpoint. Short spring durations can end before the stationary point.
    if (!include(SampleSpring(track,duration/1000).value)) return {};
    // A critically damped scalar has at most one interior stationary point.
    const double seconds=b==0 ? -1 : 1/kSpringOmega-a/b;
    if (seconds>0 && seconds<duration/1000 &&
        !include(SampleSpring(track,seconds).value)) return {};
  }
  return range;
}
ScalarSample SampleChannel(const MotionChannel& channel,double now) {
  return SampleScalar(channel.track,std::max(0.0,now-channel.start_ms),
                      channel.duration_ms,channel.curve);
}
bool ChannelMoving(const MotionChannel& channel,double now) {
  return channel.duration_ms>0 && now<channel.start_ms+channel.duration_ms;
}
double SampleOpacity(const MotionChannel& channel,double now) {
  return std::clamp(SampleChannel(channel,now).value,0.0,1.0);
}
void RetargetChannel(MotionChannel& channel,double to,double now,double duration,
                     MotionCurve curve,double shift) {
  duration=std::max(0.0,duration);
  // Already heading there: left alone, unless reduced motion stops it.
  if (shift==0 && channel.track.to==to && (duration>0 || !ChannelMoving(channel,now))) return;
  auto shown=SampleChannel(channel,now);
  shown.value+=shift;
  // In the frame a channel starts it has not moved, so a second retarget keeps
  // the start it was given instead of mistaking the standstill for a stop.
  const bool moving=now>channel.start_ms ? ChannelMoving(channel,now) : channel.track.moving;
  channel={{shown.value,to,duration>0 ? shown.velocity : 0,duration>0 && moving},
           now,duration,curve};
}
ScalarSample SampleCameraMotion(const CameraMotion& plan,double now) {
  auto sample=SampleScalar(plan.y,std::max(0.0,now-plan.start_ms),plan.duration_ms,plan.curve);
  if (std::abs(sample.value-plan.y.to)<plan.settling_epsilon)
    return {plan.y.to,0};
  const double clamped=ClampMapCameraY(sample.value);
  if (clamped!=sample.value) return {clamped,0};
  return sample;
}
MotionFrame StaticMotionFrame(const Layout& layout,Bounds viewport,const Policy& policy,double now) {
  MotionFrame result;result.time_ms=now;
  if (layout.mode==Mode::kMap)
    result.camera=MapCameraPose{{layout.camera_x,layout.camera_y},{},false,now};
  for (const auto& placement:LayoutPlacements(layout,viewport,policy)) {
    const auto* card=FindCard(layout,placement.card);if (!card) continue;
    // Start with the window's logical world extent. Live Map shaping uses
    // the drawn slot below; camera movement only transforms that surface.
    const double scale=MapScale(viewport);
    const auto logical_pane = layout.mode == Mode::kMap
        ? ProjectMap(card->bounds, viewport, layout.camera_x, layout.camera_y)
        : placement.bounds;
    const auto page = MotionContentBounds(logical_pane, layout.mode, policy);
    // The title occupies physical space, but its width does not reduce the
    // document, so take the Map width directly from the world card.
    // Retained samples keep that logical extent. Every fresh live page takes
    // the drawn slot's aspect below, including agent admissions.
    Bounds content=layout.mode==Mode::kMap
        ? (scale>0 ? Bounds{0, 0, card->bounds.width,
                            RemoveMapHeightRoundoff(page.height / scale)}
                   : Bounds{})
        : Bounds{0, 0, page.width, page.height};
    if (layout.mode == Mode::kMap && policy.live_map)
      content = MapPageExtent(content.width, content.height,
          MotionContentBounds(placement.bounds, Mode::kMap, policy));
    result.samples.push_back({card->id,Top(*card),MotionRole::kPane,placement.bounds,{},content});
    result.samples.back().fit_content = layout.mode == Mode::kMap;
    if (layout.mode == Mode::kMap && !policy.live_map)
      result.samples.back().content_policy = ContentExtentPolicy::kRetain;
  }
  if (layout.mode==Mode::kMultitask && layout.tree)
    result.dividers=PlaceTree(*layout.tree,viewport,policy,1,MultitaskSpacing(policy)).dividers;
  else if (layout.mode==Mode::kFocus)
    if (const auto* dock=FindMapDock(layout,layout.active))
      result.dividers=PlaceMapDock(layout,*dock,viewport,policy).dividers;
  return result;
}
MotionPlan BuildMotionPlan(const Layout& source,const MotionFrame& presented,const Layout& target,
                            Bounds viewport,const Policy& policy,MotionReason reason,
                            Id generation,double now,const Tile* presented_tiles,
                            const MotionFrame* destination_frame) {
  MotionPlan plan;
  plan.generation=generation;plan.reason=reason;plan.start_ms=now;
  plan.duration_ms=policy.reduced_motion ? 0 : policy.motion_ms;
  const bool tile = reason == MotionReason::kTile;
  // Stack, pull-out, split, swap and tile motion, and a Multitask settle (a divider
  // released, stepped or double-clicked), move on the design system's spring
  // over its 220 ms. Marquee releases and returns to Map use the same curve.
  const bool return_to_map = reason == MotionReason::kMode &&
      source.mode != Mode::kMap && target.mode == Mode::kMap;
  if (reason==MotionReason::kStack || reason==MotionReason::kPullOut ||
      reason==MotionReason::kSplit || reason==MotionReason::kSwap || tile ||
      reason==MotionReason::kSelection || return_to_map ||
      (reason==MotionReason::kSettle && target.mode==Mode::kMultitask))
    plan.curve=MotionCurve::kSettlingSpring;
  plan.viewport=viewport;plan.source=source;plan.target=target;
  plan.map_card_inset=policy.map_card_inset;
  plan.map_gap=policy.map_gap;
  plan.map_compact_control_width=policy.map_compact_control_width;
  plan.map_min_screen_gap=policy.map_min_screen_gap;
  plan.map_window_chrome=policy.window_chrome;
  plan.live_map_surfaces = policy.live_map &&
      (source.mode == Mode::kMap || target.mode == Mode::kMap);
  plan.minimum={policy.min_width,policy.min_height};
  if (target.mode==Mode::kMultitask) plan.spacing=MultitaskSpacing(policy);
  plan.divider_hit_outset=policy.divider_hit_outset;
  auto from=presented;
  if (source.mode==Mode::kMap && target.mode==Mode::kMap && from.camera)
    from=ComposeMapCamera(std::move(from),viewport,
        MapCameraPose{{target.camera_x,target.camera_y},{},false,now});
  const auto end = destination_frame ? *destination_frame
      : StaticMotionFrame(target, viewport, policy, now);
  plan.destination_dividers=end.dividers;
  if (source.mode==Mode::kMap && target.mode==Mode::kMap &&
      (!from.animating || from.edit_ready)) {
    plan.constraint=MotionConstraint::kMap;plan.native_independent=false;
    plan.overlapping_start=PanesOverlap(from);
  } else if (!tile && source.mode==target.mode && target.mode!=Mode::kMap &&
             (!from.animating || from.edit_ready)) {
    plan.constraint=MotionConstraint::kCrossfade;
    if (PreparePartition(plan,from,end,policy,presented_tiles)) {
      plan.constraint=MotionConstraint::kPartition;plan.native_independent=false;
    }
  }
  // Stack motion moves a window that changes card from where it was shown: a
  // pulled-out ghost to its new card, a merged card into its target. Swaps and
  // partitions keep crossfading, so live panes never pass through each other.
  const bool follow=(reason==MotionReason::kStack || reason==MotionReason::kPullOut) &&
                    !plan.partition;
  // Windows arriving and leaving in a spring commit fade over motion_fast_ms on
  // the ease while their geometry takes motion_ms, as the DropTarget card commits.
  const double fade_ms=policy.motion_fast_ms;
  const double crossfade_ms=plan.curve==MotionCurve::kSettlingSpring ? fade_ms : 0;
  std::set<Id> followed;
  for (const auto& destination:end.samples) {
    const auto matching=std::find_if(from.samples.begin(),from.samples.end(),[&](const auto& s) {
      return s.role!=MotionRole::kDrag && s.card==destination.card && s.window==destination.window;
    });
    if (tile && matching == from.samples.end())
      if (const auto* owner = WindowCard(source, destination.window);
          owner && owner->id != destination.card) {
        // Carry a window's own applied face, including a top still retiring
        // after promotion. Hidden members start at their stack's shown pane.
        const auto applied = std::find_if(from.samples.rbegin(), from.samples.rend(),
            [&](const auto& sample) { return sample.window == destination.window; });
        const auto* shown = applied != from.samples.rend() ? &*applied : Shown(from, owner->id);
        if (shown) {
          auto start = *shown;
          start.card = destination.card;
          start.window = destination.window;
          start.role = MotionRole::kPane;
          start.content_extent = destination.content_extent;
          plan.tracks.push_back({start, destination, 0});
          plan.affected_cards.push_back(destination.card);
          plan.required_surfaces.push_back(destination.window);
          followed.insert(destination.window);
          continue;
        }
      }
    const MotionSample* moved=nullptr;
    if (follow && matching==from.samples.end())
      for (const auto role:{MotionRole::kDrag,MotionRole::kPane})
        for (const auto& s:from.samples)
          if (!moved && s.role==role && s.window==destination.window) moved=&s;
    if (moved) {
      auto start=*moved;
      start.role=MotionRole::kPane;start.card=destination.card;
      start.content_extent=destination.content_extent;
      plan.tracks.push_back({start,destination,fade_ms});
      plan.affected_cards.push_back(destination.card);
      plan.required_surfaces.push_back(destination.window);
      followed.insert(destination.window);
      plan.crossing_cards.push_back(destination.card);
      continue;
    }
    const auto* previous=matching!=from.samples.end() ? &*matching : Pane(from,destination.card);
    auto start=previous ? *previous : destination;
    start.role=MotionRole::kPane;start.window=destination.window;
    if (!previous || matching==from.samples.end()) {
      start.opacity=0;start.opacity_velocity=0;
      if (!previous && plan.constraint==MotionConstraint::kIndependent) {
        start.bounds.x+=start.bounds.width*.04;start.bounds.y+=start.bounds.height*.04;
        start.bounds.width*=.92;start.bounds.height*=.92;
      }
    }
    plan.tracks.push_back({start,destination,crossfade_ms});
    if (!previous || previous->window!=destination.window || !Near(start.bounds,destination.bounds) || start.opacity!=1)
      plan.affected_cards.push_back(destination.card);
    plan.required_surfaces.push_back(destination.window);
  }
  // A copy still retiring from an interrupted collapse keeps its tile when the
  // plan goes on from the tiles it was shown on. Where it cannot, the plan starts
  // with the room that pane left already given to its neighbours, so the copy,
  // which has no tile in the partition, ends where the plan begins. Carried on, it
  // would lie over the panes that took its room.
  std::set<Id> tiles;
  if (plan.partition) tiles=Leaves(*plan.partition);
  for (const auto& previous:from.samples) {
    if (previous.role==MotionRole::kDrag || followed.contains(previous.window)) continue;
    if (plan.partition && previous.role==MotionRole::kOutgoing &&
        !tiles.contains(previous.card)) continue;
    if (std::any_of(end.samples.begin(),end.samples.end(),[&](const auto& s) {
          return s.card==previous.card && s.window==previous.window;
        })) continue;
    auto start=previous;start.role=MotionRole::kOutgoing;start.interactive=false;
    auto finish=start;finish.opacity=0;
    finish.content_policy=ContentExtentPolicy::kRetain;
    if (const auto* destination=Pane(end,previous.card)) finish.bounds=destination->bounds;
    else if (!plan.partition) {
      finish.bounds.x+=finish.bounds.width*.04;finish.bounds.y+=finish.bounds.height*.04;
      finish.bounds.width*=.92;finish.bounds.height*=.92;
    }
    plan.tracks.push_back({start,finish,crossfade_ms});
  }
  // A dragged ghost flies to where its window lands and fades there over
  // motion_fast_ms on the ease; a member that stays in its stack goes back to
  // its tucked slot.
  for (const auto& previous:from.samples) {
    if (previous.role!=MotionRole::kDrag || followed.contains(previous.window)) continue;
    auto finish=previous;finish.opacity=0;finish.velocity={};
    finish.content_policy=ContentExtentPolicy::kRetain;
    const auto destination=std::find_if(end.samples.begin(),end.samples.end(),
                                        [&](auto& s){return s.window==previous.window;});
    if (destination!=end.samples.end()) finish.bounds=destination->bounds;
    else if (const auto* owner=WindowCard(target,previous.window))
      if (const auto* pane=Pane(end,owner->id)) {
        const auto at=std::find(owner->windows.begin(),owner->windows.end(),previous.window);
        finish.bounds=TuckedPlace(pane->bounds,std::size_t(owner->windows.end()-at-1),
                                  target.mode,viewport,policy);
      }
    plan.tracks.push_back({previous,finish,fade_ms});
  }
  if (tile)
    std::stable_partition(plan.tracks.begin(), plan.tracks.end(),
                          [&](const auto& track) { return track.to.card != target.active; });
  if (plan.affected_cards.empty() && plan.tracks.size()==end.samples.size()) plan.duration_ms=0;
  if (StationaryPartition(plan)) plan.native_independent=true;
  return plan;
}
MotionFrame SampleMotionPlan(const MotionPlan& plan,double now) {return Sample(plan,now,true);}
std::map<Id,double> SamplePartitionRatios(const MotionPlan& plan,double elapsed) {
  std::map<Id,double> ratios;
  if (plan.partition) PlacePartition(plan,elapsed,true,&ratios);
  return ratios;
}
std::optional<std::vector<IndependentMotionTrack>> ExportIndependentMotion(
    const MotionPlan& plan) {
  const bool stationary=StationaryPartition(plan);
  if (!plan.native_independent || plan.live_map_surfaces || plan.waiting ||
      !plan.generation ||
      !std::isfinite(plan.start_ms) || !std::isfinite(plan.duration_ms) ||
      plan.duration_ms <= 0 || (!stationary && (plan.partition || !plan.splits.empty())) ||
      (plan.constraint != MotionConstraint::kIndependent &&
       plan.constraint != MotionConstraint::kCrossfade && !stationary) ||
      (plan.curve != MotionCurve::kHermite && plan.curve != MotionCurve::kSpring &&
       plan.curve != MotionCurve::kSettlingSpring && plan.curve != MotionCurve::kEase))
    return {};
  std::set<std::tuple<Id, Id, MotionRole>> keys;
  std::vector<IndependentMotionTrack> result;
  for (const auto& track : plan.tracks) {
    const auto valid = [](const MotionSample& sample) {
      return sample.card && sample.window && Finite(sample.bounds) &&
          Finite(sample.velocity) && Finite(sample.content_extent) &&
          sample.bounds.width >= 0 && sample.bounds.height >= 0 &&
          std::isfinite(sample.opacity) && sample.opacity >= 0 && sample.opacity <= 1 &&
          std::isfinite(sample.opacity_velocity) &&
          (sample.role == MotionRole::kPane || sample.role == MotionRole::kOutgoing ||
           sample.role == MotionRole::kDrag);
    };
    if (!valid(track.from) || !valid(track.to) || !Key(track.from, track.to) ||
        !keys.emplace(track.to.card, track.to.window, track.to.role).second)
      return {};
    result.push_back({plan.generation, plan.start_ms, plan.duration_ms, plan.curve,
        track, FixedBounds(plan, track) || stationary,
        std::find(plan.affected_cards.begin(), plan.affected_cards.end(), track.to.card) !=
            plan.affected_cards.end()});
  }
  return result;
}
MotionSample SampleIndependentMotion(const IndependentMotionTrack& track,
                                     double elapsed) {
  return SampleTrack(track.track, std::max(0.0, elapsed), track.duration_ms,
                      track.curve, track.fixed_bounds, track.affected,
                      track.fixed_bounds);
}
double MotionTitleHeight(Bounds pane, Mode mode, const Policy& policy) {
  return std::min(policy.window_chrome
      ? LayoutWindowChrome(pane.width, *policy.window_chrome).title.height
      : mode == Mode::kMap
      ? MapTitleHeight(pane.width, policy) : policy.title_height, pane.height);
}
std::optional<MotionFrame> QuantizeMotionBounds(const MotionFrame& frame,
                                               double scale) {
  if (!std::isfinite(scale) || scale <= 0) return {};
  auto result = frame;
  for (auto& sample : result.samples) {
    const auto r = sample.bounds;
    if (!Finite(r) || r.width < 0 || r.height < 0) return {};
    const double left = std::round(r.x * scale) / scale;
    const double top = std::round(r.y * scale) / scale;
    const double right = std::round(r.right() * scale) / scale;
    const double bottom = std::round(r.bottom() * scale) / scale;
    sample.bounds = {left, top, right - left, bottom - top};
    if (!Finite(sample.bounds)) return {};
  }
  return result;
}
Bounds MotionContentBounds(Bounds pane, Mode mode, const Policy& policy) {
  const double title = mode == Mode::kMultitask && policy.hairline_title_bars
      ? std::min(policy.hairline_strip, pane.height)
      : MotionTitleHeight(pane, mode, policy);
  return {pane.x, pane.y + title, pane.width, std::max(0.0, pane.height - title)};
}
Bounds MotionSampleContentBounds(const MotionSample& sample, Mode mode,
                                 const Policy& policy) {
  const auto slot = MotionContentBounds(sample.bounds, mode, policy);
  if (!sample.fit_content || sample.content_extent.width <= 0 ||
      sample.content_extent.height <= 0)
    return slot;
  const double scale = std::min(slot.width / sample.content_extent.width,
                                slot.height / sample.content_extent.height);
  const double width = sample.content_extent.width * scale;
  const double height = sample.content_extent.height * scale;
  return {slot.x + (slot.width - width) / 2,
          slot.y + (slot.height - height) / 2, width, height};
}
Bounds MapPageExtent(double width, double height, Bounds slot) {
  if (!std::isfinite(width) || !std::isfinite(height) || width <= 0 ||
      height <= 0 || !std::isfinite(slot.width) || !std::isfinite(slot.height) ||
      slot.width <= 0 || slot.height <= 0)
    return {0, 0, width, height};
  const double longest = std::max(width, height);
  // As with projection / scale, recovering an exact CSS height from a drawn
  // aspect can land a few floating-point steps above its integer. Native
  // document sizing uses ceil, so remove only roundoff, not real fractions.
  const double shaped = RemoveMapHeightRoundoff(width * slot.height / slot.width);
  if (shaped <= longest) return {0, 0, width, shaped};
  return {0, 0, longest * slot.width / slot.height, longest};
}
HairlineBar MotionHairlineBar(Bounds pane, const Policy& policy, bool open,
                             double drop) {
  // Unlike opacity, the opening spring moves past its resting position.
  drop = std::max(0.0, drop);
  const double height = MotionTitleHeight(pane, Mode::kMultitask, policy);
  const Bounds strip{pane.x, pane.y, pane.width,
                     std::min(policy.hairline_strip, pane.height)};
  const Bounds bar{pane.x, pane.y - (1 - drop) * height, pane.width, height};
  Bounds tab{pane.x + policy.hairline_tab_x, pane.y + policy.hairline_tab_top,
             policy.hairline_tab_width, policy.hairline_tab_height};
  // The favicon stays until the moving bar actually covers its tab.
  if (bar.bottom() >= tab.bottom()) tab = {};
  return {true, open, drop, strip, tab, bar};
}
HitRegions MotionHitRegions(Bounds pane, Mode mode, const Policy& policy,
                            const HairlineBar& hairline,
                            std::optional<std::size_t> stack_count) {
  const bool compact = mode == Mode::kMap && pane.width < policy.min_width;
  const bool narrow = compact && pane.width < 134;
  const double size = policy.control_size;
  const double control_y = pane.y + (compact ? 38 : 6);
  HitRegions result;
  result.title = {pane.x, pane.y, pane.width, MotionTitleHeight(pane, mode, policy)};
  result.close = {pane.right() - size - 4, control_y, size, size};
  result.focus = {result.close.x - size - 2, control_y, size, size};
  result.child = {result.focus.x - size - 2, control_y, size, size};
  result.stack = {result.child.x - 38, control_y, 36, size};
  if (narrow) {
    result.stack = {pane.x + 4, control_y, 36, size};
    result.child = {pane.x + 44, control_y, size, size};
    result.focus = {pane.x + 4, control_y + 32, size, size};
    result.close = {pane.x + 36, control_y + 32, size, size};
  }
  if (policy.window_chrome) {
    const auto chrome = LayoutWindowChrome(pane.width, *policy.window_chrome,
                                           stack_count);
    const auto positioned = [&](Bounds r) {
      if (r.width <= 0 || r.height <= 0) return Bounds{};
      r.x += pane.x;
      r.y += pane.y;
      return r;
    };
    result.lights = positioned(chrome.lights);
    result.identity = positioned(chrome.identity);
    const double light = policy.window_chrome->light_size;
    result.close = {result.lights.x, result.lights.y, light, light};
    result.focus = {result.lights.x + 2 * light, result.lights.y, light, light};
    result.back = positioned(chrome.actions[0]);
    result.forward = positioned(chrome.actions[1]);
    result.stack = positioned(chrome.actions[2]);
    result.menu = positioned(chrome.actions[3]);
    result.child = {};
  }
  const double resize_height = std::min(policy.resize_target,
      std::max(0.0, pane.height - result.title.height + policy.resize_outset));
  result.resize = {pane.right() + policy.resize_outset - policy.resize_target,
                   pane.bottom() + policy.resize_outset - resize_height,
                   policy.resize_target, resize_height};
  result.resize_left = {pane.x - policy.resize_outset, result.resize.y,
                        policy.resize_target, resize_height};
  result.content = MotionContentBounds(pane, mode, policy);
  if (hairline.shown) {
    result.title = hairline.strip;
    if (hairline.open)
      result.title.height = std::clamp(hairline.bar.bottom() - pane.y,
                                       result.title.height, pane.height);
    for (auto* control : {&result.close, &result.focus, &result.stack,
                          &result.child, &result.lights, &result.identity,
                          &result.back, &result.forward, &result.menu}) {
      control->y += hairline.bar.y - pane.y;
      // Wait until a control is fully inside the clip before offering it.
      if (!hairline.open || control->y < pane.y ||
          control->bottom() > result.title.bottom()) *control = {};
    }
  }
  return result;
}
ResizeCorner MapResizeCornerAt(const HitRegions& h, Point point,
                               const Policy& policy) {
  const double bottom = h.resize.bottom() - policy.resize_outset;
  const bool bottom_band = point.y >= bottom - policy.resize_inside;
  const bool left = h.resize_left.contains(point) &&
      (bottom_band || point.x < h.title.x + policy.resize_inside);
  const bool right = h.resize.contains(point) &&
      (bottom_band || point.x >= h.title.right() - policy.resize_inside);
  // When a very narrow presented pane makes the two targets meet, use the
  // nearest side. Never allow the right target to steal the left corner.
  if (left && (!right || point.x < h.title.x + h.title.width / 2))
    return ResizeCorner::kBottomLeft;
  return right ? ResizeCorner::kBottomRight : ResizeCorner::kNone;
}
std::vector<Bounds> MapResizeHitRegions(const HitRegions& h,
                                        const Policy& policy) {
  std::vector<Bounds> regions;
  const auto add = [&](Bounds rect) {
    if (rect.width > 0 && rect.height > 0) regions.push_back(rect);
  };
  const double bottom = h.resize.bottom() - policy.resize_outset;
  const double band_top = bottom - policy.resize_inside;
  if (h.resize_left.width > 0 && h.resize_left.height > 0) {
    const double y = std::max(h.resize_left.y, band_top);
    add({h.resize_left.x, y, h.resize_left.width, h.resize_left.bottom() - y});
    const double right =
        std::min(h.resize_left.right(), h.title.x + policy.resize_inside);
    add({h.resize_left.x, h.resize_left.y, right - h.resize_left.x,
         h.resize_left.height});
  }
  if (h.resize.width > 0 && h.resize.height > 0) {
    const double y = std::max(h.resize.y, band_top);
    add({h.resize.x, y, h.resize.width, h.resize.bottom() - y});
    const double x =
        std::max(h.resize.x, h.title.right() - policy.resize_inside);
    add({x, h.resize.y, h.resize.right() - x, h.resize.height});
  }
  return regions;
}
std::vector<MotionChange> DiffMotionFrames(const MotionFrame& before,const MotionFrame& after) {
  std::vector<MotionChange> result;
  for (const auto& sample:after.samples) {
    auto old=std::find_if(before.samples.begin(),before.samples.end(),[&](auto& s){return Key(s,sample);});
    unsigned flags=0;
    if (old==before.samples.end()) flags=kMotionAdded|kMotionBounds|kMotionOpacity|kMotionContentExtent|kMotionInteraction;
    else {
      if (!Near(old->bounds,sample.bounds)) flags|=kMotionBounds;
      if (std::abs(old->opacity-sample.opacity)>1e-7) flags|=kMotionOpacity;
      if (old->content_policy != sample.content_policy ||
          old->fit_content != sample.fit_content ||
          ((sample.fit_content || sample.content_policy != ContentExtentPolicy::kRetain) &&
           !Near(old->content_extent, sample.content_extent)))
        flags|=kMotionContentExtent;
      if (old->interactive!=sample.interactive || old->frozen!=sample.frozen) flags|=kMotionInteraction;
      if (old->hairline != sample.hairline) flags |= kMotionHairline;
      const bool native = (before.native_geometry && before.native_geometry->windows.contains(sample.window)) ||
                          (after.native_geometry && after.native_geometry->windows.contains(sample.window));
      if (native && (before.native_geometry != after.native_geometry ||
                     before.native_projection != after.native_projection))
        flags |= kMotionContentExtent | kMotionInteraction;
    }
    if (flags) result.push_back({sample,flags});
  }
  for (const auto& sample:before.samples)
    if (std::none_of(after.samples.begin(),after.samples.end(),[&](auto& s){return Key(s,sample);}))
      result.push_back({sample,kMotionRemoved});
  return result;
}
bool ValidatePresentedFrame(const MotionPlan& plan,const MotionFrame& frame,
                            double pixels_per_dip) {
  if (frame.camera && (plan.target.mode!=Mode::kMap ||
                       !ValidMapCameraPose(*frame.camera))) return false;
  if (!std::isfinite(pixels_per_dip) || pixels_per_dip < 0) return false;
  const auto snap = [&](double value) {
    return pixels_per_dip > 0 ? std::round(value*pixels_per_dip)/pixels_per_dip : value;
  };
  auto viewport = plan.viewport;
  if (pixels_per_dip > 0) {
    const auto snapped = QuantizeMotionBounds(frame,pixels_per_dip);
    if (!snapped || !DiffMotionFrames(frame,*snapped).empty()) return false;
    viewport = {snap(viewport.x),snap(viewport.y),
        snap(viewport.right())-snap(viewport.x),
        snap(viewport.bottom())-snap(viewport.y)};
    if (!Finite(viewport)) return false;
  }
  if (!plan.generation || frame.generation!=plan.generation || !std::isfinite(frame.time_ms) ||
      !std::isfinite(frame.progress) || frame.progress<0 || frame.progress>1 ||
      frame.samples.size()>plan.tracks.size()) return false;
  std::set<std::tuple<Id,Id,MotionRole>> ids;
  for (const auto& sample:frame.samples) {
    if (!Finite(sample.bounds) || !Finite(sample.velocity) || !Finite(sample.content_extent) ||
        !std::isfinite(sample.opacity_velocity) || !std::isfinite(sample.opacity) ||
        (sample.hairline && (sample.role == MotionRole::kDrag ||
                             !std::isfinite(sample.hairline->drop) ||
                             sample.hairline->drop < 0)) ||
        sample.opacity<0 || sample.opacity>1 || sample.bounds.width<0 || sample.bounds.height<0 ||
        !ids.emplace(sample.card,sample.window,sample.role).second ||
        std::none_of(plan.tracks.begin(),plan.tracks.end(),[&](auto& t){return Key(t.to,sample);})) return false;
  }
  for (const auto& track:plan.tracks)
    if (track.to.role==MotionRole::kPane &&
        std::none_of(frame.samples.begin(),frame.samples.end(),[&](auto& s){return Key(track.to,s);})) return false;
  if (frame.edit_ready && (plan.constraint==MotionConstraint::kMap || plan.partition)) {
    // Multitask panes stay inside the inset working area, leaving gutters.
    const TileSpacing spacing = plan.partition ? plan.spacing : TileSpacing{};
    const double slack=pixels_per_dip>0 && spacing.inset>0 ? 1/pixels_per_dip : 0;
    const Bounds inner=InsetBounds(viewport,spacing);
    std::vector<Bounds> rectangles;
    std::set<Id> pane_ids;
    for (const auto& sample:frame.samples) if (sample.role==MotionRole::kPane) pane_ids.insert(sample.card);
    double area=0;
    for (const auto& sample:frame.samples) {
      if (sample.role==MotionRole::kDrag ||
          (sample.role==MotionRole::kOutgoing && pane_ids.contains(sample.card))) continue;
      if (sample.bounds.width<=0 || sample.bounds.height<=0) continue;
      if (plan.constraint==MotionConstraint::kMap && sample.role!=MotionRole::kPane) continue;
      for (const auto& prior:rectangles) if (Intersects(prior,sample.bounds)) return false;
      rectangles.push_back(sample.bounds);
      area+=sample.bounds.width*sample.bounds.height;
      if (plan.constraint==MotionConstraint::kMap) {
        if (pixels_per_dip > 0) {
          const auto camera=frame.camera ? frame.camera->position :
              Point{plan.target.camera_x,plan.target.camera_y};
          const auto band=ProjectMap({0,0,1,kBandHeight},plan.viewport,camera.x,camera.y);
          if (sample.bounds.y<snap(band.y)-.001 ||
              sample.bounds.bottom()>snap(band.bottom())+.001) return false;
        } else {
          const auto camera=frame.camera ? frame.camera->position :
              Point{plan.target.camera_x,plan.target.camera_y};
          const auto p=ToWorld({sample.bounds.x,sample.bounds.y},plan.viewport,camera.x,camera.y);
          if (p.y<-.001 || p.y+sample.bounds.height/MapScale(plan.viewport)>kBandHeight+.001) return false;
        }
      } else if (sample.bounds.x<inner.x-slack-.001 || sample.bounds.y<inner.y-slack-.001 ||
                  sample.bounds.right()>inner.right()+slack+.001 ||
                  sample.bounds.bottom()>inner.bottom()+slack+.001) return false;
    }
    if (plan.partition && plan.spacing.gutter<=0 &&
        std::abs(area-inner.width*inner.height)>.1) return false;
    if (plan.partition && plan.spacing.gutter>0 &&
        !TilesWithGutters(*plan.partition,frame,inner,plan.spacing.gutter,
                          pixels_per_dip>0 ? pixels_per_dip : plan.pixel_scale))
      return false;
  }
  return true;
}
const char* MotionConstraintName(MotionConstraint kind) {
  switch(kind) {
    case MotionConstraint::kIndependent:return "independent";
    case MotionConstraint::kMap:return "map-constrained";
    case MotionConstraint::kPartition:return "partition";
    case MotionConstraint::kCrossfade:return "partition-crossfade";
  }return "independent";
}
const char* MotionReasonName(MotionReason reason) {
  switch(reason) {
    case MotionReason::kMode:return "mode";case MotionReason::kSnap:return "snap";
    case MotionReason::kUnlink:return "unlink";case MotionReason::kSplit:return "split";
    case MotionReason::kSwap:return "swap";case MotionReason::kStack:return "stack";
    case MotionReason::kOpen:return "open";case MotionReason::kClose:return "close";
    case MotionReason::kUndo:return "undo";case MotionReason::kCancel:return "cancel";
    case MotionReason::kSettle:return "settle";
    case MotionReason::kPullOut:return "pull-out";
    case MotionReason::kTile:return "tile";
    case MotionReason::kSelection:return "selection";
  }return "mode";
}
}  // namespace holodesk::canvas
