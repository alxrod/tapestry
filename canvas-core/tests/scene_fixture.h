#ifndef HOLODESK_CORE_LAYOUT_TESTS_SCENE_FIXTURE_H_
#define HOLODESK_CORE_LAYOUT_TESTS_SCENE_FIXTURE_H_
#include "canvas_core/layout_types.h"
namespace holodesk::canvas {
inline Layout ExampleScene(const std::string& name) {
  Layout l;
  const int count = name == "dense-chain" ? 12 : 6;
  for (int i = 0; i < count; ++i) {
    Bounds b{static_cast<double>((i % 3) * 710),
             static_cast<double>(60 + (i / 3) * 990), 640, 830};
    if (name == "dense-chain")
      b = {static_cast<double>(i * 610), 180, 580, 1500};
    if (name == "legacy-overlaps")
      b = {static_cast<double>((i % 3) * 180),
           static_cast<double>((i / 3) * 600), 640, 830};
    if (name == "mixed-proportions")
      b = {static_cast<double>(i * 700), 80 + (i % 2) * 980.0,
           520 + (i % 3) * 180.0, 700 + (i % 2) * 180.0};
    l.cards.push_back({static_cast<Id>(i + 1), b, {static_cast<Id>(1000 + i)}});
  }
  if (name == "parent-with-children") l.cards[0].windows = {1000, 2001, 2002};
  if (name == "large-coordinate") {
    constexpr double offset = 1e9;
    for (auto& c : l.cards) c.bounds.x += offset;
    l.camera_x += offset;
  }
  l.active = 1;
  return l;
}
}  // namespace holodesk::canvas
#endif
