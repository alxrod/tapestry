// SPDX-License-Identifier: BSD-3-Clause
// Portable unit tests for dot_ground, chrome_layout, working_set, and build_identity.

#include "build_identity.hpp"
#include "chrome_layout.hpp"
#include "dot_ground.hpp"
#include "working_set.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <vector>

namespace {

using namespace holodesk::canvas;
using namespace omarchy::canvas;

int failures = 0;

void check(bool cond, const char* expr, int line) {
  if (!cond) {
    std::fprintf(stderr, "FAIL line %d: %s\n", line, expr);
    ++failures;
  }
}

#define CHECK(expr) check(static_cast<bool>(expr), #expr, __LINE__)

void TestDotGroundWorldLockAndUvSign() {
  const Bounds draw_box{0, 32, 1920, 1048};
  const Bounds map_vp = AllocateCanvasViewport(draw_box, Mode::kMap).bounds;
  const double zoom = MapScale(map_vp);

  // Check grid scale step below 0.5 and 0.25.
  CHECK(canvasGridPitchMultiplier(1.0) == 1);
  CHECK(canvasGridPitchMultiplier(0.49) == 2);
  CHECK(canvasGridPitchMultiplier(0.24) == 4);

  // Check UV bounds never hit Hyprland's (-1, -1) sentinel and shift cleanly with camera pan.
  const auto p0 = computeDotGround(map_vp, draw_box, -80.0, 0.0, 2.0);
  const auto p1 = computeDotGround(map_vp, draw_box, 120.0, 45.0, 2.0);
  CHECK(p0.tile_px == p1.tile_px);
  CHECK(p0.tile_px >= 2);
  CHECK(p0.uv_left > -1.0 && p0.uv_left <= 0.0);
  CHECK(p0.uv_top > -1.0 && p0.uv_top <= 0.0);
  CHECK(p1.uv_left > -1.0 && p1.uv_left <= 0.0);
  CHECK(p1.uv_top > -1.0 && p1.uv_top <= 0.0);

  // Verify a fixed world point (wx, wy) maps to the exact same fractional UV coordinate
  // before and after panning the camera (proving dots stay world-locked and move with scroll!).
  const double wx = 500.0, wy = 900.0;
  auto uvAtWorld = [&](double cam_x, double cam_y, const DotGroundParams& g) {
    const double sx_px = ((map_vp.x - draw_box.x) + (wx - cam_x) * zoom) * 2.0;
    const double sy_px = ((map_vp.y - draw_box.y) + (wy - cam_y) * zoom) * 2.0;
    const double u = g.uv_left + (sx_px / (draw_box.width * 2.0)) * (g.uv_right - g.uv_left);
    const double v = g.uv_top + (sy_px / (draw_box.height * 2.0)) * (g.uv_bottom - g.uv_top);
    return Point{positiveMod(u, 1.0), positiveMod(v, 1.0)};
  };
  const Point uv0 = uvAtWorld(-80.0, 0.0, p0);
  const Point uv1 = uvAtWorld(120.0, 45.0, p1);
  CHECK(std::abs(uv0.x - uv1.x) < 1e-6);
  CHECK(std::abs(uv0.y - uv1.y) < 1e-6);
}

void TestChromeLayoutAndControlHits() {
  PresentedCard card;
  card.bounds = {100, 100, 320, 240};
  card.hits.title = {100, 100, 320, 30};
  card.stack_size = 3;
  card.stack_cue.edges = 2;
  card.stack_cue.edge_bounds[0] = {108, 340, 304, 6};
  card.stack_cue.edge_bounds[1] = {116, 346, 288, 6};

  const auto header = computeCardHeaderLayout(card);
  CHECK(header.close_badge.width > 0 && header.close_badge.right() <= card.hits.title.right());
  CHECK(header.stack_badge.width > 0 && header.stack_badge.right() < header.close_badge.x);
  CHECK(header.title_text.width > 0 && header.title_text.right() <= header.stack_badge.x);

  CHECK(hitCardControl(card, {header.close_badge.x + 5, header.close_badge.y + 5}) ==
        CardControlHit::kClose);
  CHECK(hitCardControl(card, {header.stack_badge.x + 5, header.stack_badge.y + 5}) ==
        CardControlHit::kNextStack);
  CHECK(hitCardControl(card, {150, 342}) == CardControlHit::kNextStack);
  CHECK(hitCardControl(card, {150, 115}) == CardControlHit::kNone);

  // Verify 16 px quantization buckets.
  CHECK(quantizeTextMaxWidthPx(100.0, 2.0) == 192);
  CHECK(quantizeTextMaxWidthPx(103.0, 2.0) == 192);
  CHECK(quantizeTextMaxWidthPx(0.0, 2.0) == 0);

  const auto cues = computeCornerCues(card);
  CHECK(cues[0].width > 0 && cues[1].width > 0);
  CHECK(cues[0].x >= card.bounds.x && cues[1].right() <= card.bounds.right());
}

void TestWorkingSetLifecycle() {
  WorkspaceCanvasManager mgr;
  auto* ws1 = &mgr.ensureState(1, {0, 32, 1920, 1048});
  CHECK(mgr.findState(2) == nullptr);

  CHECK(ws1->admitWindow(1001, /*tiled=*/true, 10));
  CHECK(ws1->admitWindow(1002, /*tiled=*/true, 20));
  CHECK(ws1->admitWindow(1003, /*tiled=*/true, 30));
  CHECK(ws1->activeWindows().size() == 3);
  CHECK(ws1->hiddenWindows().empty());

  // Open Map, double-click card 1002 -> commits working set {1002}, hides {1001, 1003}.
  ws1->setMapOpen(true);
  const auto view = ws1->engine().Project(100);
  CHECK(view.cards.size() == 3);
  const PresentedCard* card_1002 = nullptr;
  for (const auto& c : view.cards) {
    if (c.window == 1002) card_1002 = &c;
  }
  CHECK(card_1002 != nullptr);
  const Point p{card_1002->hits.title.x + 20, card_1002->hits.title.y + 15};
  CHECK(ws1->engine().PointerDown(p, 1, 1, 110));
  ws1->engine().PointerUp(p, 1, 120);
  CHECK(ws1->engine().PointerDown(p, 1, 2, 150));
  ws1->engine().PointerUp(p, 1, 160);

  const auto diff = ws1->consumeMapSelectionIfReady(160);
  CHECK(diff.selection_committed);
  CHECK(!ws1->mapOpen());
  CHECK(diff.selected == std::vector<WindowId>{1002});
  CHECK(std::set<WindowId>(diff.to_hide.begin(), diff.to_hide.end()) ==
        std::set<WindowId>({1001, 1003}));
  CHECK(diff.to_show.empty());
  CHECK(ws1->activeWindows() == std::set<WindowId>({1002}));
  CHECK(ws1->hiddenWindows() == std::set<WindowId>({1001, 1003}));

  // Closing the last tiled window while hidden windows remain triggers auto-open Map.
  const auto rem = ws1->removeWindow(1002, 200);
  CHECK(rem.removed);
  CHECK(rem.should_auto_open_map);

  // Focus landing on a hidden window brings it back into the tiled set.
  CHECK(ws1->markShown(1001));
  CHECK(!ws1->markShown(1001));
  CHECK(ws1->activeWindows() == std::set<WindowId>({1001}));
  CHECK(ws1->hiddenWindows() == std::set<WindowId>({1003}));

  // Workspace renumbering (monitor-workspaces.lua changeID) keeps the canvas state.
  CHECK(mgr.renameWorkspace(1, 11));
  CHECK(mgr.findState(1) == nullptr);
  CHECK(mgr.findState(11) != nullptr);
  CHECK(mgr.workspaceOwningWindow(1003) == std::optional<WorkspaceId>(11));

  // Leaving the canvas layout drops the state and reports the windows that were hidden.
  const auto shown = mgr.eraseWorkspace(11);
  CHECK(shown == std::vector<WindowId>{1003});
  CHECK(mgr.findState(11) == nullptr);
}

void TestElfBuildIdParser() {
  // Construct a minimal synthetic ELF64 LE image with one PT_NOTE containing NT_GNU_BUILD_ID.
  std::vector<uint8_t> elf(256, 0);
  elf[0] = 0x7Fu;
  elf[1] = 'E';
  elf[2] = 'L';
  elf[3] = 'F';
  elf[4] = 2u;  // 64-bit
  elf[5] = 1u;  // little-endian
  // e_phoff = 64
  elf[32] = 64;
  // e_phentsize = 56
  elf[54] = 56;
  // e_phnum = 1
  elf[56] = 1;
  // Program header at offset 64: p_type = PT_NOTE (4), p_offset = 128, p_filesz = 24
  elf[64] = 4;
  elf[64 + 8] = 128;
  elf[64 + 32] = 24;
  // Note at 128: namesz=4, descsz=8, type=3 (NT_GNU_BUILD_ID), name="GNU\0", desc=0123456789abcdef
  elf[128 + 0] = 4;
  elf[128 + 4] = 8;
  elf[128 + 8] = 3;
  std::memcpy(&elf[128 + 12], "GNU\0", 4);
  const uint8_t bid[8] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef};
  std::memcpy(&elf[128 + 16], bid, 8);

  const auto parsed = parseElf64GnuBuildId(elf);
  CHECK(parsed.has_value() && *parsed == "0123456789abcdef");

  // Corrupted magic returns nullopt.
  elf[0] = 0;
  CHECK(!parseElf64GnuBuildId(elf).has_value());
}

}  // namespace

int main() {
  TestDotGroundWorldLockAndUvSign();
  TestChromeLayoutAndControlHits();
  TestWorkingSetLifecycle();
  TestElfBuildIdParser();
  if (failures != 0) {
    std::fprintf(stderr, "plugin_core_tests: %d failure(s)\n", failures);
    return 1;
  }
  return 0;
}
