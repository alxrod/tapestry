#include <iostream>
#include <limits>
#include "canvas_core/map_pointer.h"
#include "canvas_core/motion_plan.h"
using namespace holodesk::canvas;
namespace {
int checks=0,failures=0;
#define CHECK(...) do {++checks;if (!(__VA_ARGS__)) {++failures;std::cerr<<__LINE__<<" "<<#__VA_ARGS__<<"\n";}} while(false)
void MapPointerArbitrationPreservesPaneAndGutterOwnership() {
  Policy policy;policy.resize_outset=14;policy.resize_inside=10;policy.resize_target=56;
  MotionSample left;left.card=1;left.window=11;left.bounds={100,100,220,300};
  MotionSample right;right.card=2;right.window=22;right.bounds={322,100,220,300};
  for (bool reverse : {false,true}) {
    const auto pick=[&](Point point,MotionSample second) {
      std::optional<MapPointerHit> hit;
      for (const auto& sample:reverse ? std::array{second,left}:std::array{left,second})
        hit=ChooseMapPointerHit(hit,sample,point,policy);
      return hit;
    };
    auto hit=pick({314,394},right);
    CHECK(hit && hit->window==11 && hit->corner==ResizeCorner::kBottomRight && hit->inside_pane);
    hit=pick({328,394},right);
    CHECK(hit && hit->window==22 && hit->corner==ResizeCorner::kBottomLeft && hit->inside_pane);
    hit=pick({328,300},right);
    CHECK(hit && hit->window==22 && hit->corner==ResizeCorner::kNone && hit->inside_pane);
    hit=pick({321,394},right);
    CHECK(hit && hit->window==(reverse ? 11:22) && !hit->inside_pane);
    auto below=right;below.bounds={100,402,220,300};
    hit=pick({106,408},below);
    CHECK(hit && hit->window==22 && hit->corner==ResizeCorner::kNone && hit->inside_pane);
    auto outgoing=right;outgoing.role=MotionRole::kOutgoing;
    hit=pick({321,394},outgoing);
    CHECK(hit && hit->window==11);
    auto disabled=right;disabled.interactive=false;
    hit=pick({321,394},disabled);
    CHECK(hit && hit->window==11);
    CHECK(!pick({0,0},right));
    CHECK(!pick({std::numeric_limits<double>::quiet_NaN(),394},right));
  }
}
}  // namespace
int main() {
  MapPointerArbitrationPreservesPaneAndGutterOwnership();
  std::cout<<checks<<" map pointer checks, "<<failures<<" failures\n";
  return failures ? 1:0;
}
