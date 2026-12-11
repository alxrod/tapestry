// SPDX-License-Identifier: MIT
// Portable unit tests for dot_ground, chrome_layout, working_set, build_identity, and agent claims.

#include "agent.hpp"
#include "app_icons.hpp"
#include "app_windows.hpp"
#include "aspect.hpp"
#include "breadcrumb.hpp"
#include "build_identity.hpp"
#include "chrome_layout.hpp"
#include "dot_ground.hpp"
#include "edge_markers.hpp"
#include "floating_policy.hpp"
#include "glasses_look.hpp"
#include "group_chrome.hpp"
#include "focus_reason.hpp"
#include "glasses_time_log.hpp"
#include "group_report.hpp"
#include "group_thumbs.hpp"
#include "hook_status.hpp"
#include "island.hpp"
#include "level_transition.hpp"
#include "json_escape.hpp"
#include "map_gestures.hpp"
#include "map_only_park.hpp"
#include "outline.hpp"
#include "screen_cover_policy.hpp"
#include "title_edit.hpp"
#include "tour_events.hpp"
#include "wallpaper_contrast.hpp"
#include "working_row.hpp"
#include "working_set.hpp"
#include "xreal_edge_fade.hpp"
#include "xreal_policy.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include <unistd.h>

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
  // The glasses' grid: further apart, bigger dots, at the same world lock.
  const DotStyle glasses{DotGroundTokens::kGlassesGridPitchDip, DotGroundTokens::kGlassesDotSolidRadiusDip,
                         DotGroundTokens::kGlassesDotFadeRadiusDip};
  const auto pg = computeDotGround(map_vp, draw_box, -80.0, 0.0, 2.0, glasses);
  CHECK(pg.tile_px > p0.tile_px && pg.dot_solid_px > p0.dot_solid_px && pg.dot_fade_px > p0.dot_fade_px);
  CHECK(pg.dot_fade_px * 2.0 < pg.tile_px);

  // Edge fade on a 3072 x 864 screen, 40% of its height in from the sides and bottom and 10% from
  // the top: clear in the middle, solid at the edges (the top one through the bar), easing in
  // between, and round in the corners.
  const double W = 3072, H = 864, F = 0.40 * H, T = 0.10 * H;
  CHECK(edgeFadeCover(W / 2, H / 2, W, H, F, T) == 0.0);
  CHECK(edgeFadeCover(F + 1, H / 2, W, H, F, T) == 0.0);
  CHECK(edgeFadeCover(W / 2, T + 1, W, H, F, T) == 0.0);
  CHECK(edgeFadeCover(0, H / 2, W, H, F, T) > 1.0 - 1e-9);
  CHECK(edgeFadeCover(W / 2, 0, W, H, F, T) > 1.0 - 1e-9);
  CHECK(edgeFadeCover(W / 2, H, W, H, F, T) > 1.0 - 1e-9);
  // Beside the island (in the 26 px bar) the dots show faintly; just under it, at about half.
  const double in_bar = edgeFadeCover(W / 2, 13, W, H, F, T);
  const double under_bar = edgeFadeCover(W / 2, 40, W, H, F, T);
  CHECK(in_bar > 0.4 && in_bar < 1.0 && under_bar < in_bar && under_bar > 0.1 && under_bar < 0.6);
  // Halfway across the side fade the dots are still three quarters there; most of the fade is
  // near the edge.
  CHECK(std::abs(edgeFadeCover(F / 2, H / 2, W, H, F, T) - 0.25) < 1e-9);
  CHECK(edgeFadeCover(F * 0.1, H / 2, W, H, F, T) > 0.8);
  // A corner, as far in from both edges as halfway across each fade: more covered than one edge
  // alone, but not all, as a round corner half the fade's width would leave it.
  const double edge = edgeFadeCover(F / 2, H / 2, W, H, F, T);
  const double corner = edgeFadeCover(F / 2, H - F / 2, W, H, F, T);
  CHECK(corner > edge && corner < 1.0);
  CHECK(edgeFadeCover(0, 0, W, H, F, T) > 1.0 - 1e-9);
  CHECK(edgeFadeCover(0, 0, W, H, 0, 0) == 0.0);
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
}

void TestAppIcons() {
  namespace ai = omarchy::canvas::app_icons;
  namespace fs = std::filesystem;
  const fs::path root = fs::temp_directory_path() / ("tapestry-app-icons-test-" + std::to_string(::getpid()));
  std::error_code rm_ec;
  fs::remove_all(root, rm_ec);
  const auto write = [&](const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p) << text;
  };
  const fs::path local = root / "local", sys = root / "usr";
  write(sys / "applications/org.gnome.Nautilus.desktop", "[Desktop Entry]\nIcon=org.gnome.Nautilus\n");
  write(sys / "applications/signal-desktop.desktop",
        "[Desktop Entry]\nIcon=signal-desktop\nStartupWMClass=Signal\n[Desktop Action new]\nIcon=other\n");
  // A web app: named for the app, found by its window class.
  write(local / "applications/HEY.desktop",
        "[Desktop Entry]\nIcon=HEY\nStartupWMClass=chrome-app.hey.com__-Default\n");
  write(local / "icons/hicolor/256x256/apps/HEY.png", "png");
  write(sys / "icons/hicolor/48x48/apps/signal-desktop.png", "png");
  write(sys / "icons/hicolor/scalable/apps/org.gnome.Nautilus.svg", "svg");
  // The user's own icon (where Omarchy links its themed ones) wins over the packaged one.
  write(local / "icons/hicolor/scalable/apps/signal-desktop.svg", "svg");
  write(sys / "pixmaps/oldapp.png", "png");
  write(local / "abs/icon.png", "png");
  write(sys / "pixmaps/legacy.png", "png");
  write(sys / "applications/crlf.desktop", "[Desktop Entry]\r\nIcon=crlf\r\n");
  const std::vector<fs::path> dirs{local, sys, root / "missing"};
  const auto entries = ai::readEntries(dirs);

  CHECK(ai::iconName(entries, "org.gnome.Nautilus") == "org.gnome.Nautilus");  // by file name
  CHECK(ai::iconName(entries, "signal") == "signal-desktop");                  // by StartupWMClass
  CHECK(ai::iconName(entries, "chrome-app.hey.com__-Default") == "HEY");
  CHECK(ai::iconName(entries, "ORG.GNOME.NAUTILUS") == "org.gnome.Nautilus");  // ignoring case
  CHECK(ai::iconName(entries, "crlf") == "crlf");                              // CRLF line ends
  CHECK(ai::iconName(entries, "nothing").empty());

  CHECK(ai::iconFile("signal-desktop", dirs) == local / "icons/hicolor/scalable/apps/signal-desktop.svg");
  CHECK(ai::iconFile("HEY", dirs) == local / "icons/hicolor/256x256/apps/HEY.png");
  CHECK(ai::iconFile("org.gnome.Nautilus", dirs) == sys / "icons/hicolor/scalable/apps/org.gnome.Nautilus.svg");
  CHECK(ai::iconFile("oldapp", dirs) == sys / "pixmaps/oldapp.png");
  CHECK(ai::iconFile((local / "abs/icon.png").string(), dirs) == local / "abs/icon.png");
  CHECK(ai::iconFile((local / "abs/gone.png").string(), dirs).empty());
  CHECK(ai::iconFile("legacy.png", dirs) == sys / "pixmaps/legacy.png");  // extension already there
  CHECK(ai::iconFile("missing", dirs).empty());
  CHECK(ai::iconFile("", dirs).empty());

  CHECK(ai::initial("org.gnome.Nautilus") == "N");
  CHECK(ai::initial("firefox") == "F");
  CHECK(ai::initial("").empty());
  fs::remove_all(root, rm_ec);
}

void TestEdgeMarkers() {
  namespace em = omarchy::canvas::edge_markers;
  using holodesk::canvas::MotionRole;
  using holodesk::canvas::MotionSample;
  const holodesk::canvas::Bounds view{0, 50, 1920, 980};
  // The other MotionSample fields stay at their defaults (-Wmissing-field-initializers).
  auto sample = [](holodesk::canvas::Id card, holodesk::canvas::Id window, MotionRole role,
                   holodesk::canvas::Bounds bounds) {
    MotionSample s;
    s.card = card;
    s.window = window;
    s.role = role;
    s.bounds = bounds;
    return s;
  };
  // Drawn samples, in screen DIPs (the camera already applied).
  std::vector<MotionSample> samples = {
      sample(1, 11, MotionRole::kPane, {-500, 300, 300, 200}),      // off to the left
      sample(2, 12, MotionRole::kPane, {100, 300, 300, 200}),       // on screen
      sample(3, 13, MotionRole::kPane, {-100, 600, 300, 200}),      // partly on screen
      sample(4, 14, MotionRole::kPane, {2500, 700, 300, 200}),      // off to the right
      sample(5, 15, MotionRole::kOutgoing, {3000, 300, 300, 200})};  // a closing window's card
  auto markers = em::place(samples, view);
  CHECK(markers.size() == 2);
  for (const auto& m : markers) {
    CHECK(m.more == 0);
    if (m.left) {
      CHECK(m.window == 11 && m.box.x == view.x + em::kInset);
      CHECK(m.box.y + em::kHeight / 2 == 400);
    } else {
      CHECK(m.window == 14 && m.box.right() == view.right() - em::kInset);
      CHECK(m.box.y + em::kHeight / 2 == 800);
    }
  }
  CHECK(em::at(markers, {view.x + em::kInset + 1, 390}) == 11);
  CHECK(em::at(markers, {960, 500}) == 0);

  // Seven off to the right in one row: the five nearest, spread apart inside the view, then "+2"
  // for the rest, whose press frames the nearest of them.
  samples.clear();
  // Farthest first, so the checks below prove nearest-first selection, not input order.
  for (holodesk::canvas::Id i = 7; i-- > 0;)
    samples.push_back(sample(100 + i, 200 + i, MotionRole::kPane, {2000 + 300.0 * i, 400, 300, 200}));
  markers = em::place(samples, view);
  CHECK(markers.size() == 6);
  std::size_t plus = 0;
  for (std::size_t i = 0; i < markers.size(); ++i) {
    const auto& m = markers[i];
    CHECK(!m.left && m.box.y >= view.y - 1e-6 && m.box.bottom() <= view.bottom() + 1e-6);
    for (std::size_t j = i + 1; j < markers.size(); ++j)
      CHECK(!holodesk::canvas::Intersects(m.box, markers[j].box));
    if (m.more) {
      ++plus;
      CHECK(m.more == 2 && m.window == 205);
    } else {
      CHECK(m.window >= 200 && m.window <= 204);
    }
  }
  CHECK(plus == 1);

  // On the glasses: the markers sit along the sides of the safe area, still for the cards off the
  // view's own sides, and spread inside its top and bottom.
  const holodesk::canvas::Bounds glasses_view{0, 30, 3072, 834};
  const auto clear = em::insideInsets(glasses_view, 3072, 864, 146, 68, 146, 68);
  CHECK(clear.x == 146 && clear.y == 68 && clear.right() == 3072 - 146 && clear.bottom() == 864 - 68);
  samples = {sample(1, 11, MotionRole::kPane, {-500, 20, 300, 20}),       // off left, high up
             sample(2, 12, MotionRole::kPane, {50, 400, 60, 60}),         // in the fade, on screen
             sample(3, 13, MotionRole::kPane, {3200, 840, 300, 20})};     // off right, low down
  markers = em::place(samples, glasses_view, clear);
  CHECK(markers.size() == 2);
  for (const auto& m : markers) {
    CHECK(m.box.x >= clear.x && m.box.right() <= clear.right());
    CHECK(m.box.y >= clear.y && m.box.bottom() <= clear.bottom());
    CHECK(m.left ? m.box.x == clear.x + em::kInset : m.box.right() == clear.right() - em::kInset);
  }
  // No safe area (insets 0): the view itself, as before.
  CHECK(em::insideInsets(view, 1920, 1080, 0, 0, 0, 0) == view);
  CHECK(em::place(samples, view, em::insideInsets(view, 1920, 1080, 0, 0, 0, 0)).size() ==
        em::place(samples, view).size());
  // Insets that leave nothing: empty, and place() falls back to the view.
  CHECK(em::insideInsets(view, 1920, 1080, 1000, 0, 1000, 0).width == 0);
}

void TestMapOpensOnWorkingSet() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {2001, 2002, 2003}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  const auto center_of = [&](WindowId w) {
    const auto* card = holodesk::canvas::WindowCard(ws.engine().layout(), w);
    return card ? card->bounds.x + card->bounds.width / 2 : 0.0;
  };
  const auto view = ws.engine().viewport();
  const double half_view = view.width / 2 / holodesk::canvas::MapScale(view);
  const double expected =
      (center_of(2001) + center_of(2002) + center_of(2003)) / 3 - half_view;

  // Scrolled far away in the Map before: opening it again comes back to the working set.
  auto far = ws.engine().layout();
  far.camera_x = expected + 5000;
  CHECK(ws.engine().ObserveLayout(far, 20, holodesk::canvas::MotionReason::kTile));
  ws.engine().AdvanceCamera(10000);
  CHECK(ws.openOnWorkingSet(30));
  ws.engine().AdvanceCamera(20000);
  CHECK(std::abs(ws.engine().layout().camera_x - expected) < 1.0);
  // Already there: nothing to do.
  CHECK(!ws.openOnWorkingSet(40));
}

// The omnibar launching an app that is open in the Map: its window of that app focused last,
// its card centred, then focus mode with only it.
void TestRelaunchBringsTheAppsWindow() {
  using omarchy::canvas::appIdNamed;
  using omarchy::canvas::appIdWords;
  using omarchy::canvas::mostRecentlyFocused;
  CHECK((appIdWords("  spotify\tcom.spotify.Client  ") == std::vector<std::string>{"spotify", "com.spotify.Client"}));
  CHECK(appIdWords("").empty() && appIdWords(" \t ").empty());
  const std::vector<std::string> names{"spotify", "org.omarchy.btop"};
  CHECK(appIdNamed("Spotify", names));
  CHECK(appIdNamed("org.omarchy.btop", names));
  CHECK(!appIdNamed("spotify-launcher", names));
  CHECK(!appIdNamed("", names));
  CHECK(!appIdNamed("", std::vector<std::string>{""}));

  const std::vector<WindowId> candidates{11, 12, 13}, history{12, 40, 13, 41};
  CHECK(mostRecentlyFocused<WindowId>(candidates, history) == std::optional<WindowId>(13));
  CHECK(mostRecentlyFocused<WindowId>(candidates, std::vector<WindowId>{40, 41}) ==
        std::optional<WindowId>(11));
  CHECK(!mostRecentlyFocused<WindowId>(std::vector<WindowId>{}, history).has_value());

  // Scrolled away from the app's card in an open Map: framing it glides the camera until the card
  // is in the middle of the screen, and leaving makes it the whole working set.
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {2001, 2002}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  CHECK(ws.admitWindow(2003, /*tiled=*/false, 20));
  ws.setMapOpen(true);
  auto far = ws.engine().layout();
  far.camera_x += 20000;
  CHECK(ws.engine().ObserveLayout(far, 30, holodesk::canvas::MotionReason::kTile));
  ws.engine().AdvanceCamera(10000);
  CHECK(ws.engine().FrameWindow(2003, 10000));
  CHECK(ws.engine().animating(10001));
  ws.engine().AdvanceCamera(20000);
  const auto view = ws.engine().viewport();
  const auto* card = holodesk::canvas::WindowCard(ws.engine().layout(), 2003);
  CHECK(card != nullptr);
  if (card) {
    const double centre = card->bounds.x + card->bounds.width / 2;
    const double expected = centre - view.width / 2 / holodesk::canvas::MapScale(view);
    CHECK(std::abs(ws.engine().layout().camera_x - expected) < 1.0);
  }
  const auto diff = ws.selectOnly(2003, 20010);
  CHECK(diff.selection_committed && !ws.mapOpen());
  CHECK(ws.activeWindows() == std::set<WindowId>({2003}));
  CHECK(diff.to_show == std::vector<WindowId>{2003});
}

void TestMapOnlyCardsLandBesideTheWorkingSet() {
  using holodesk::canvas::Bounds;
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {2001, 2002}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  const auto card_of = [&](WindowId w) {
    const auto* card = holodesk::canvas::WindowCard(ws.engine().layout(), w);
    return card ? card->bounds : Bounds{};
  };
  const auto view = ws.engine().viewport();
  const double view_w = view.width / holodesk::canvas::MapScale(view);
  const double gap = ws.engine().policy().map_gap;

  // Scrolled far away in the Map before (the camera a new window would be placed by).
  auto far = ws.engine().layout();
  far.camera_x += 20000;
  CHECK(ws.engine().ObserveLayout(far, 20, holodesk::canvas::MotionReason::kTile));
  ws.engine().AdvanceCamera(10000);

  // A window arriving Map-only, at its own card size, lands beside the working set, inside the
  // view the Map opens on, clear of every card, and stays out of the working set.
  CHECK(ws.admitWindow(3001, /*tiled=*/false, 30, std::pair{900.0, 600.0}));
  CHECK(ws.isHiddenWindow(3001) && ws.activeWindows().size() == 2);
  const Bounds a = card_of(2001), b = card_of(2002), m = card_of(3001);
  CHECK(m.width == 900.0 && m.height == 600.0);
  const double open_x = (a.x + a.width / 2 + b.x + b.width / 2) / 2 - view_w / 2;
  CHECK(m.x >= open_x - 1e-6 && m.right() <= open_x + view_w + 1e-6);
  CHECK(!holodesk::canvas::Intersects(m, a, gap - 1e-6) && !holodesk::canvas::Intersects(m, b, gap - 1e-6));
  CHECK(ws.openOnWorkingSet(40));  // opening the Map shows it with the working set
  ws.engine().AdvanceCamera(20000);
  const double cam = ws.engine().layout().camera_x;
  CHECK(m.x >= cam - 1e-6 && m.right() <= cam + view_w + 1e-6);
  // The next one takes the next free spot, clear of the first.
  CHECK(ws.admitWindow(3002, /*tiled=*/false, 50, std::pair{900.0, 600.0}));
  CHECK(!holodesk::canvas::Intersects(card_of(3002), card_of(3001), gap - 1e-6));
}

void TestMapOpensCompacted() {
  using holodesk::canvas::Bounds;
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  CHECK(ws.admitWindow(2001, /*tiled=*/true, 10));
  CHECK(ws.admitWindow(3001, /*tiled=*/false, 20, std::pair{900.0, 600.0}));
  const auto card_of = [&](WindowId w) {
    const auto* card = holodesk::canvas::WindowCard(ws.engine().layout(), w);
    return card ? card->bounds : Bounds{};
  };
  // The Map-only card dragged off many screens to the right.
  auto far = ws.engine().layout();
  for (auto& c : far.cards)
    if (holodesk::canvas::Top(c) == 3001) c.bounds.x += 50000;
  CHECK(ws.engine().ObserveLayout(far, 30, holodesk::canvas::MotionReason::kTile));
  const Bounds working = card_of(2001);
  CHECK(ws.openOnWorkingSet(40));
  CHECK(card_of(2001) == working);  // the working set stays put
  CHECK(std::abs(card_of(3001).x - working.right() - holodesk::canvas::kNewWindowWidth) < 1e-6);
  ws.engine().AdvanceCamera(20000);
  CHECK(!ws.openOnWorkingSet(50));  // compacted and centred: nothing left to do
}

void TestMapOpensCompactedWithoutWorkingSet() {
  using holodesk::canvas::Bounds;
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  CHECK(ws.admitWindow(3001, /*tiled=*/false, 10, std::pair{900.0, 600.0}));
  CHECK(ws.admitWindow(3002, /*tiled=*/false, 20, std::pair{900.0, 600.0}));
  const auto card_of = [&](WindowId w) {
    const auto* card = holodesk::canvas::WindowCard(ws.engine().layout(), w);
    return card ? card->bounds : Bounds{};
  };
  // One card dragged off many screens to the right.
  auto far = ws.engine().layout();
  for (auto& c : far.cards)
    if (holodesk::canvas::Top(c) == 3002) c.bounds.x += 50000;
  CHECK(ws.engine().ObserveLayout(far, 30, holodesk::canvas::MotionReason::kTile));
  const Bounds near_card = card_of(3001);
  ws.openOnWorkingSet(40);
  CHECK(card_of(3001) == near_card);  // the card in the middle of the screen stays put
  CHECK(std::abs(card_of(3002).x - near_card.right() - holodesk::canvas::kNewWindowWidth) < 1e-6);
}

// An agent places its Map-only cards in clusters (`tapestry-agent place`): each goes where it is
// put or to the nearest free spot, never over a card; the Map's tidying on opening leaves placed
// cards and the ground beside them, so clusters stay apart, until the user drags one.
void TestAgentPlacesMapOnlyCards() {
  using holodesk::canvas::Bounds;
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  CHECK(ws.admitWindow(2001, /*tiled=*/true, 10));
  for (WindowId w : {3001, 3002, 3003, 3004})
    CHECK(ws.admitWindow(w, /*tiled=*/false, 20, std::pair{900.0, 600.0}));
  const auto card_of = [&](WindowId w) {
    const auto* card = holodesk::canvas::WindowCard(ws.engine().layout(), w);
    return card ? card->bounds : Bounds{};
  };
  const double gap = ws.engine().policy().map_gap;
  const Bounds working = card_of(2001);

  // Working-set cards and unknown windows aren't placed.
  CHECK(!ws.placeCard(2001, 0, 0, 30));
  CHECK(!ws.placeCard(9999, 0, 0, 30));
  CHECK(!ws.isPlaced(2001));

  // Two clusters far apart: west of the working set and far east of it.
  const double west = working.x - 20000, east = working.right() + 20000;
  auto a = ws.placeCard(3001, west, 100, 40);
  CHECK(a && a->x == west && a->y == 100 && ws.isPlaced(3001));
  // A second card asked for the same spot goes to the nearest free one, clear of the first.
  auto b = ws.placeCard(3002, west, 100, 50);
  CHECK(b && !holodesk::canvas::Intersects(*b, card_of(3001), gap - 1e-6));
  CHECK(std::hypot(b->x - west, b->y - 100) <= 900 + gap + 1e-6);
  auto c = ws.placeCard(3003, east, 1500, 60);
  CHECK(c && c->x == east && c->y == 1500);
  // Below the band's floor: kept inside it.
  auto d = ws.placeCard(3004, east, 1e6, 70);
  CHECK(d && d->bottom() <= holodesk::canvas::kBandHeight + 1e-6);
  CHECK(!holodesk::canvas::Intersects(*d, card_of(3003), gap - 1e-6));
  CHECK(ws.placedBounds(3004) == d);

  // Opening the Map from Working mode closes no ground beside placed cards: everything stays.
  std::map<WindowId, Bounds> before;
  for (WindowId w : {2001, 3001, 3002, 3003, 3004}) before[w] = card_of(w);
  ws.openOnWorkingSet(80);
  ws.engine().AdvanceCamera(20000);
  for (WindowId w : {2001, 3001, 3002, 3003, 3004}) CHECK(card_of(w) == before[w]);
  // Again, after the Map closed and opened.
  ws.setMapOpen(true);
  ws.setMapOpen(false);
  ws.openOnWorkingSet(90);
  for (WindowId w : {2001, 3001, 3002, 3003, 3004}) CHECK(card_of(w) == before[w]);

  // The user drags one of the east cards halfway back: it is no longer placed, so the tidying pulls
  // it in beside the working set, while the placed one keeps its place.
  const auto* card3 = holodesk::canvas::WindowCard(ws.engine().layout(), 3004);
  CHECK(card3 != nullptr);
  if (card3) ws.userMovedCard(card3->id);
  CHECK(!ws.isPlaced(3004) && ws.isPlaced(3003));
  auto far = ws.engine().layout();
  for (auto& card : far.cards)
    if (holodesk::canvas::Top(card) == 3004) card.bounds.x = working.right() + 10000;
  CHECK(ws.engine().ObserveLayout(far, 100, holodesk::canvas::MotionReason::kTile));
  ws.openOnWorkingSet(110);
  CHECK(card_of(3003) == before[3003]);
  CHECK(std::abs(card_of(3004).x - working.right() - holodesk::canvas::kNewWindowWidth) < 1e-6);

  // Card sizes change under placed cards (a size sync, a new card scale) and canvas-core's repair
  // shifts them: reapplying puts each back where the agent asked, or the nearest free spot.
  auto grown = ws.engine().layout();
  for (auto& card : grown.cards) {
    if (holodesk::canvas::Top(card) == 3003) {
      card.bounds.width = 1400;
      card.bounds.x -= 700;  // where a repair might have pushed it
    }
  }
  CHECK(ws.engine().ObserveLayout(grown, 115, holodesk::canvas::MotionReason::kTile));
  CHECK(ws.reapplyPlacements(116));
  CHECK(card_of(3003).x == before[3003].x && card_of(3003).y == before[3003].y && card_of(3003).width == 1400);
  CHECK(!ws.reapplyPlacements(117));  // already there: nothing moves

  // A placed window that closes is forgotten.
  ws.removeWindow(3001, 120);
  CHECK(!ws.isPlaced(3001));
}

// An agent presents a page (the window joins the working set) and stows it again: back to the
// Map, at its placed spot when it had one, else beside the working set.
void TestAgentStowsAPresentedWindow() {
  using holodesk::canvas::Bounds;
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  CHECK(ws.admitWindow(2001, /*tiled=*/true, 10));
  CHECK(ws.admitWindow(3001, /*tiled=*/false, 20, std::pair{900.0, 600.0}));
  CHECK(ws.admitWindow(3002, /*tiled=*/false, 30, std::pair{900.0, 600.0}));
  const auto card_of = [&](WindowId w) {
    const auto* card = holodesk::canvas::WindowCard(ws.engine().layout(), w);
    return card ? card->bounds : Bounds{};
  };
  const double gap = ws.engine().policy().map_gap;
  const auto placed = ws.placeCard(3001, -30000, 500, 40);
  CHECK(placed);

  // Presented: in the working set. Stowing it puts it back where it was placed.
  CHECK(!ws.stowWindow(3001, 50));  // Map-only: nothing to stow
  CHECK(ws.markShown(3001) && ws.activeWindows().contains(3001));
  auto moved = ws.engine().layout();  // the working set's arrangement moved its card meanwhile
  for (auto& c : moved.cards)
    if (holodesk::canvas::Top(c) == 3001) c.bounds.x = card_of(2001).right() + 100;
  CHECK(ws.engine().ObserveLayout(moved, 60, holodesk::canvas::MotionReason::kTile));
  CHECK(ws.stowWindow(3001, 70));
  CHECK(ws.isHiddenWindow(3001) && !ws.activeWindows().contains(3001));
  CHECK(card_of(3001) == *placed && ws.isPlaced(3001));

  // One never placed goes beside the working set, clear of every card.
  CHECK(ws.markShown(3002));
  auto far = ws.engine().layout();
  for (auto& c : far.cards)
    if (holodesk::canvas::Top(c) == 3002) c.bounds.x = 90000;
  CHECK(ws.engine().ObserveLayout(far, 80, holodesk::canvas::MotionReason::kTile));
  CHECK(ws.stowWindow(3002, 90));
  const Bounds back = card_of(3002), working = card_of(2001);
  CHECK(ws.isHiddenWindow(3002) && !ws.isPlaced(3002));
  CHECK(back.x < 90000 && back.x >= working.right());
  CHECK(!holodesk::canvas::Intersects(back, working, gap - 1e-6));
  CHECK(!holodesk::canvas::Intersects(back, card_of(3001), gap - 1e-6));
}

// canvas-core's compaction with pinned cards: the pinned runs stay, the ground beside them stays
// open, and the runs between close up toward the anchor or the pinned run on its side.
void TestCompactMapGapsKeepsPinnedCards() {
  using holodesk::canvas::Card;
  const std::vector<Card> cards = {{1, {0, 0, 100, 100}, {11}},
                                   {2, {1000, 0, 100, 100}, {12}},     // pinned
                                   {3, {3000, 0, 100, 100}, {13}},
                                   {4, {6000, 0, 100, 100}, {14}},
                                   {5, {-5000, 0, 100, 100}, {15}}};
  const auto out = holodesk::canvas::CompactMapGaps(cards, 300, 50, {2});
  const auto x = [&](holodesk::canvas::Id id) {
    for (const auto& c : out)
      if (c.id == id) return c.bounds.x;
    return -1.0;
  };
  CHECK(x(1) == 0);       // the anchor's run
  CHECK(x(2) == 1000);    // pinned: stays, and the ground before it stays open
  CHECK(x(3) == 3000);    // beside the pinned run: the ground between them stays open
  CHECK(x(4) == 3400);    // past it, closes up to card 3
  CHECK(x(5) == -400);    // the other side of the anchor closes as before
  // No pins: as without the argument.
  CHECK(holodesk::canvas::CompactMapGaps(cards, 300, 50, {}) == holodesk::canvas::CompactMapGaps(cards, 300, 50));
}

void TestMapOnlyCardBounds() {
  using holodesk::canvas::Bounds;
  holodesk::canvas::Layout l;
  l.cards = {{1, {0, 0, 1000, 800}, {11}}, {2, {1100, 0, 1000, 800}, {12}}, {3, {2200, 0, 500, 800}, {13}}};
  // The working set is cards 1 and 2; card 3 is a Map-only card right of them, in the way.
  const std::vector<Bounds> working{l.cards[0].bounds, l.cards[1].bounds};
  // A wide view: the nearest free spot to the slot right of card 2, past card 3 or below.
  const auto r = mapOnlyCardBounds(l, working, 6000, 400, 300, 100);
  for (const auto& c : l.cards) CHECK(!holodesk::canvas::Intersects(r, c.bounds, 100 - 1e-6));
  CHECK(r.width == 400 && r.height == 300);
  // A view only as wide as the working set: no room in it, so just right of it, past card 3.
  const auto tight = mapOnlyCardBounds(l, working, 2100, 400, 3000, 100);
  CHECK(tight.x == 2800 && tight.y == 0);
  CHECK(tight.height == holodesk::canvas::kBandHeight);  // never taller than the band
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
  if (!card_1002) return;
  // Where the card sits across the Map, as a share of its width, for focus mode on the glasses.
  const double card_center_x = (card_1002->bounds.x + card_1002->bounds.width / 2) / 1920;
  const Point p{card_1002->hits.title.x + 20, card_1002->hits.title.y + 15};
  CHECK(ws1->engine().PointerDown(p, 1, 1, 110));
  ws1->engine().PointerUp(p, 1, 120);
  CHECK(ws1->engine().PointerDown(p, 1, 2, 150));
  ws1->engine().PointerUp(p, 1, 160);

  const auto diff = ws1->consumeMapSelectionIfReady(160);
  CHECK(diff.selection_committed);
  CHECK(!ws1->mapOpen());
  CHECK(diff.selected == std::vector<WindowId>{1002});
  CHECK(diff.map_center_x && std::abs(*diff.map_center_x - card_center_x) < 0.005);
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

void TestAspectTags() {
  using omarchy::canvas::aspect::fromTag;
  using omarchy::canvas::aspect::fromTags;
  // `aspect:<width>x<height>`, from an app (as set) or a window rule (ending in `*`).
  CHECK(fromTag("aspect:1512x982") && std::abs(*fromTag("aspect:1512x982") - 1512.0 / 982.0) < 1e-9);
  CHECK(fromTag("aspect:16x9*") && std::abs(*fromTag("aspect:16x9*") - 16.0 / 9.0) < 1e-9);
  CHECK(fromTag("aspect:2.39x1") && std::abs(*fromTag("aspect:2.39x1") - 2.39) < 1e-9);
  CHECK(!fromTag("aspect:16:9"));
  CHECK(!fromTag("aspect:0x9"));
  CHECK(!fromTag("aspect:16x"));
  CHECK(!fromTag("aspect:16x9px"));
  CHECK(!fromTag("aspect:100x1"));  // not a screen
  CHECK(!fromTag("ratio:16x9"));
  const std::set<std::string> tags{"chat", "aspect:4x3", "remote*"};
  CHECK(fromTags(tags) && std::abs(*fromTags(tags) - 4.0 / 3.0) < 1e-9);
  CHECK(!fromTags(std::set<std::string>{"chat"}));

  // Hyprland pseudo-tiles to this size: always larger than a tile, of the window's shape.
  const auto wide = omarchy::canvas::aspect::fillSize(1512.0 / 982.0);
  CHECK(std::abs(wide.w / wide.h - 1512.0 / 982.0) < 1e-9 && wide.h > 10000);
  const auto tall = omarchy::canvas::aspect::fillSize(0.5);
  CHECK(std::abs(tall.w / tall.h - 0.5) < 1e-9 && tall.w > 10000);

  // Fullscreen: the largest box of the shape inside the monitor, centered, never wider or taller.
  using omarchy::canvas::aspect::fitInside;
  using omarchy::canvas::aspect::Rect;
  const auto same = [](const Rect& a, const Rect& b) {
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
  };
  // A Mac (1512x982) on a 16:9 monitor: full height, bars left and right.
  CHECK(same(fitInside({0, 0, 1920, 1080}, 1512.0 / 982.0), {129, 0, 1663, 1080}));
  // On a monitor taller than the Mac: full width, bars top and bottom.
  CHECK(same(fitInside({0, 0, 1280, 1024}, 1512.0 / 982.0), {0, 97, 1280, 831}));
  // The same shape fills it exactly; the area's offset carries over (a second monitor).
  CHECK(same(fitInside({1920, 30, 1600, 1000}, 16.0 / 10.0), {1920, 30, 1600, 1000}));
  CHECK(same(fitInside({0, 0, 0, 0}, 1.5), {0, 0, 0, 0}));
}

void TestMapCardsDontStack() {
  WorkspaceCanvasManager mgr;
  auto* ws = &mgr.ensureState(1, {0, 32, 1920, 1048});
  CHECK(ws->admitWindow(3001, true, 10));
  CHECK(ws->admitWindow(3002, true, 20));
  ws->setMapOpen(true);
  const auto view = ws->engine().Project(100);
  const PresentedCard* a = nullptr;
  const PresentedCard* b = nullptr;
  for (const auto& c : view.cards) {
    if (c.window == 3001) a = &c;
    if (c.window == 3002) b = &c;
  }
  CHECK(a && b);
  if (!a || !b) return;
  // Drag one card's title bar onto the other's, which would stack them.
  const Point from{a->hits.title.x + 20, a->hits.title.y + 10};
  const Point onto{b->hits.title.x + 20, b->hits.title.y + 10};
  CHECK(ws->engine().PointerDown(from, 1, 1, 110));
  double t = 120;
  for (int i = 1; i <= 10; ++i, t += 16) {
    ws->engine().PointerMove({from.x + (onto.x - from.x) * i / 10, from.y + (onto.y - from.y) * i / 10}, t);
  }
  ws->engine().PointerUp(onto, 1, t);
  ws->engine().Project(t + 1000);
  const auto& cards = ws->engine().layout().cards;
  CHECK(cards.size() == 2);
  for (const auto& c : cards) CHECK(c.windows.size() == 1);
}

void TestMarqueeKeepsMapArrangement() {
  WorkspaceCanvasManager mgr;
  auto* ws = &mgr.ensureState(1, {0, 32, 1920, 1048});
  CHECK(ws->admitWindow(2001, true, 10));
  CHECK(ws->admitWindow(2002, true, 20));
  CHECK(ws->admitWindow(2003, true, 30));
  ws->setMapOpen(true);
  const auto view = ws->engine().Project(100);
  const PresentedCard* a = nullptr;
  const PresentedCard* b = nullptr;
  for (const auto& c : view.cards) {
    if (c.window == 2001) a = &c;
    if (c.window == 2002) b = &c;
  }
  CHECK(a && b);
  if (!a || !b) return;
  if (b->bounds.x < a->bounds.x) std::swap(a, b);  // a = left card, b = right card
  CHECK(a->bounds.right() <= b->bounds.x);  // new cards are laid out side by side

  // Marquee from empty canvas above-left of the first card to just past the second.
  const Point from{a->bounds.x - 6, a->bounds.y - 6};
  const Point to{b->bounds.right() + 2, b->bounds.bottom() + 6};
  CHECK(ws->engine().PointerDown(from, 1, 1, 110));
  ws->engine().PointerMove({(from.x + to.x) / 2, (from.y + to.y) / 2}, 120);
  ws->engine().PointerMove(to, 130);
  ws->engine().PointerUp(to, 1, 140);

  const double pair_center_x =
      ((a->bounds.x + a->bounds.width / 2) + (b->bounds.x + b->bounds.width / 2)) / 2 / 1920;
  const auto diff = ws->consumeMapSelectionIfReady(150);
  CHECK(diff.selection_committed);
  CHECK(std::set<WindowId>(diff.selected.begin(), diff.selected.end()) ==
        std::set<WindowId>({2001, 2002}));
  CHECK(diff.map_center_x && std::abs(*diff.map_center_x - pair_center_x) < 0.005);
  CHECK(diff.arrangement.has_value());
  if (!diff.arrangement) return;
  const auto& arr = *diff.arrangement;
  CHECK(!arr.leaf());
  CHECK(arr.across);  // side by side in Map -> side by side in dwindle
  CHECK(arr.children.size() == 2);
  if (arr.children.size() != 2) return;
  CHECK(arr.children[0].window == a->window);  // left card first
  CHECK(arr.children[1].window == b->window);
  CHECK(arr.ratio > 0.3 && arr.ratio < 0.7);
}

// SUPER-click picks windows one by one, even ones with other cards between them, and letting go of
// SUPER leaves the Map with exactly those, side by side the way their cards sit.
void TestSuperPickTilesApartCards() {
  WorkspaceCanvasManager mgr;
  auto* ws = &mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {3001, 3002, 3003}) CHECK(ws->admitWindow(w, /*tiled=*/true, 10));
  CHECK(!ws->togglePick(3001));  // only while the Map is open
  ws->setMapOpen(true);
  const auto view = ws->engine().Project(100);
  std::vector<PresentedCard> cards(view.cards.begin(), view.cards.end());
  CHECK(cards.size() == 3);
  if (cards.size() != 3) return;
  std::sort(cards.begin(), cards.end(),
            [](const auto& a, const auto& b) { return a.bounds.x < b.bounds.x; });
  const WindowId left = cards[0].window, middle = cards[1].window, right = cards[2].window;

  CHECK(ws->togglePick(left));
  CHECK(ws->togglePick(middle));
  CHECK(!ws->togglePick(middle));  // a second click takes it back out
  CHECK(!ws->togglePick(9999));    // not a window here
  CHECK(ws->togglePick(right));
  CHECK(ws->pickedWindows() == std::vector<WindowId>({left, right}));
  CHECK(ws->isPicked(left) && !ws->isPicked(middle));

  CHECK(ws->commitPick(110));
  CHECK(!ws->picking());
  const auto diff = ws->consumeMapSelectionIfReady(120);
  CHECK(diff.selection_committed);
  CHECK(!ws->mapOpen());
  CHECK(std::set<WindowId>(diff.selected.begin(), diff.selected.end()) ==
        std::set<WindowId>({left, right}));
  CHECK(diff.to_hide == std::vector<WindowId>({middle}));
  CHECK(ws->activeWindows() == std::set<WindowId>({left, right}));
  CHECK(diff.arrangement.has_value());
  if (diff.arrangement) {
    CHECK(!diff.arrangement->leaf() && diff.arrangement->across);
    if (diff.arrangement->children.size() == 2) {
      CHECK(diff.arrangement->children[0].window == left);
      CHECK(diff.arrangement->children[1].window == right);
    }
  }

  // One window picked: it goes to focus mode on its own.
  ws->setMapOpen(true);
  CHECK(ws->togglePick(middle));
  CHECK(ws->commitPick(200));
  const auto one = ws->consumeMapSelectionIfReady(210);
  CHECK(one.selection_committed);
  CHECK(one.selected == std::vector<WindowId>{middle});
  CHECK(ws->activeWindows() == std::set<WindowId>({middle}));

  // Closing the Map, or a picked window, forgets it; nothing left picked commits nothing.
  ws->setMapOpen(true);
  CHECK(ws->togglePick(left));
  ws->setMapOpen(false);
  CHECK(!ws->picking());
  ws->setMapOpen(true);
  CHECK(ws->togglePick(left));
  CHECK(ws->removeWindow(left, 300).removed);
  CHECK(!ws->picking());
  CHECK(!ws->commitPick(310));
  CHECK(ws->mapOpen());
}

// SUPER+A picks every window in the level viewed (never a group's card, nor a window inside a
// group), dropping a Shift pick under way; letting go of SUPER leaves the Map with all of them.
void TestSelectAllPicksEveryWindow() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {4401, 4402, 4403, 4404, 4405}) CHECK(ws.admitWindow(w, /*tiled=*/w < 4403, 10));
  const GroupId g = ws.createGroup(kTopLevel, {4404, 4405}, 20);
  CHECK(!ws.pickAll());  // only while the Map is open
  CHECK(!ws.picking());
  ws.setMapOpen(true);

  CHECK(ws.togglePick(groupCardId(g), PickPurpose::kGroup));
  CHECK(ws.togglePick(4402));  // a SUPER-click before SUPER+A stays picked, once
  CHECK(ws.pickAll());
  CHECK(ws.picking(PickPurpose::kFocusMode));
  auto picked = ws.pickedWindows();
  std::ranges::sort(picked);
  CHECK(picked == std::vector<WindowId>({4401, 4402, 4403}));
  CHECK(ws.pickAll());  // again: nothing twice
  CHECK(ws.pickedWindows().size() == 3);

  CHECK(ws.commitPick(30));
  const auto diff = ws.consumeMapSelectionIfReady(40);
  CHECK(diff.selection_committed);
  CHECK(!ws.mapOpen());
  CHECK(std::set<WindowId>(diff.selected.begin(), diff.selected.end()) ==
        std::set<WindowId>({4401, 4402, 4403}));
  CHECK(ws.activeWindows() == std::set<WindowId>({4401, 4402, 4403}));

  // A SUPER-click after SUPER+A takes one back out before SUPER is let go.
  ws.setMapOpen(true);
  CHECK(ws.pickAll());
  CHECK(!ws.togglePick(4403));
  CHECK(ws.commitPick(50));
  const auto two = ws.consumeMapSelectionIfReady(60);
  CHECK(std::set<WindowId>(two.selected.begin(), two.selected.end()) == std::set<WindowId>({4401, 4402}));

  // A level holding only groups has no window to pick.
  WorkspaceCanvasManager only_groups;
  auto& og = only_groups.ensureState(2, {0, 32, 1920, 1048});
  for (WindowId w : {4411, 4412}) CHECK(og.admitWindow(w, /*tiled=*/true, 10));
  og.createGroup(kTopLevel, {4411, 4412}, 20);
  og.setMapOpen(true);
  if (og.viewedLevel() != kTopLevel) og.up(30);  // the group took every tiled window: it opens there
  CHECK(og.viewedLevel() == kTopLevel);
  CHECK(!og.pickAll());
}

// SUPER+Q / SUPER+W in the Map close the card under the pointer, title bar included, and
// nothing over the bare ground or with the Map closed.
void TestCloseKeyClosesHoveredCard() {
  WorkspaceCanvasManager mgr;
  auto* ws = &mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {5001, 5002, 5003}) CHECK(ws->admitWindow(w, /*tiled=*/true, 10));
  ws->setMapOpen(true);
  const auto view = ws->engine().Project(100);
  std::vector<PresentedCard> cards(view.cards.begin(), view.cards.end());
  CHECK(cards.size() == 3);
  if (cards.size() != 3) return;
  std::sort(cards.begin(), cards.end(),
            [](const auto& a, const auto& b) { return a.bounds.x < b.bounds.x; });
  const auto& left = cards[0];
  const auto& middle = cards[1];
  const auto centre = [](const Bounds& b) { return Point{b.x + b.width / 2, b.y + b.height / 2}; };

  // Over the bare ground: in the gap just right of the left card, and far off every card.
  const Point gap{left.bounds.right() + 6, left.bounds.y + left.bounds.height / 2};
  CHECK(ws->windowAt(gap, 110) == 0);
  CHECK(!ws->closeWindowAt(gap, 110));
  CHECK(!ws->closeWindowAt({-5000, -5000}, 110));
  CHECK(ws->takeCloseEffects().empty());

  // Over the middle card, not the active one: that window is asked to close, and only it.
  CHECK(ws->windowAt(centre(middle.bounds), 120) == middle.window);
  CHECK(ws->closeWindowAt(centre(middle.bounds), 120));
  CHECK(ws->takeCloseEffects() == std::vector<WindowId>({middle.window}));
  CHECK(ws->mapOpen());

  // Over a card's title bar counts too.
  CHECK(left.hits.title.width > 0 && left.hits.title.height > 0);
  CHECK(ws->closeWindowAt(centre(left.hits.title), 130));
  CHECK(ws->takeCloseEffects() == std::vector<WindowId>({left.window}));

  // With the Map closed, nothing.
  ws->setMapOpen(false);
  CHECK(!ws->closeWindowAt(centre(middle.bounds), 140));
  CHECK(ws->takeCloseEffects().empty());
}

// A marquee drawn with SUPER held adds what it touches to the pick and stays in the Map.
void TestSuperMarqueeAddsToPick() {
  WorkspaceCanvasManager mgr;
  auto* ws = &mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {4001, 4002, 4003}) CHECK(ws->admitWindow(w, /*tiled=*/true, 10));
  ws->setMapOpen(true);
  const auto view = ws->engine().Project(100);
  std::vector<PresentedCard> cards(view.cards.begin(), view.cards.end());
  CHECK(cards.size() == 3);
  if (cards.size() != 3) return;
  std::sort(cards.begin(), cards.end(),
            [](const auto& a, const auto& b) { return a.bounds.x < b.bounds.x; });
  CHECK(ws->togglePick(cards[2].window));
  // Marquee around the first card only.
  const auto& a = cards[0];
  const Point from{a.bounds.x - 6, a.bounds.y - 6};
  const Point to{a.bounds.x + a.bounds.width / 2, a.bounds.bottom() + 6};
  CHECK(ws->engine().PointerDown(from, 1, 1, 110));
  ws->engine().PointerMove(to, 120);
  CHECK(ws->pickMarquee(130));
  CHECK(ws->engine().gesture().kind == GestureKind::kIdle);
  CHECK(ws->pickedWindows() == std::vector<WindowId>({cards[2].window, a.window}));
  CHECK(!ws->consumeMapSelectionIfReady(140).selection_committed);
  CHECK(ws->mapOpen());
}

void TestArrangementFromTile() {
  Layout l;
  l.cards = {{1, {0, 0, 100, 100}, {11}}, {2, {0, 0, 100, 100}, {12}},
             {3, {0, 0, 100, 100}, {13}}, {4, {0, 0, 100, 100}, {}}};
  auto leaf = [](Id card) { return Tile{card, card, Axis::kAcross, .5, {}}; };

  // Stacked pair; a card with no window collapses out of its split.
  Tile stacked{90, 0, Axis::kDown, .3, {leaf(1), Tile{91, 0, Axis::kAcross, .5, {leaf(2), leaf(4)}}}};
  const auto s = WorkingArrangement::fromTile(stacked, l);
  CHECK(s && !s->across && s->children.size() == 2);
  if (s && s->children.size() == 2) {
    CHECK(std::abs(s->ratio - .3) < 1e-9);
    CHECK(s->children[0].window == 11);
    CHECK(s->children[1].leaf() && s->children[1].window == 12);
  }

  // Three-way split folds into nested binary splits, keeping order.
  Tile three{92, 0, Axis::kAcross, .4, {leaf(1), leaf(2), leaf(3)}};
  const auto t = WorkingArrangement::fromTile(three, l);
  CHECK(t && t->across && t->children.size() == 2);
  if (t && t->children.size() == 2) {
    std::vector<WindowId> order;
    t->collectWindows(order);
    CHECK(order == std::vector<WindowId>({11, 12, 13}));
    CHECK(t->firstWindow() == 11);
    CHECK(t->children[1].across && t->children[1].children.size() == 2);
  }

  CHECK(!WorkingArrangement::fromTile(leaf(4), l).has_value());
}

void TestLeavingEmptyMapPicksNearestCard() {
  WorkspaceCanvasManager mgr;
  auto* ws = &mgr.ensureState(1, {0, 32, 1920, 1048});
  CHECK(ws->admitWindow(3001, /*tiled=*/false, 10));
  CHECK(ws->admitWindow(3002, /*tiled=*/false, 20));
  CHECK(ws->admitWindow(3003, /*tiled=*/true, 30));
  const auto c1 = ws->cardCentre(3001), c2 = ws->cardCentre(3002), c3 = ws->cardCentre(3003);
  CHECK(c1 && c2 && c3);
  if (!c1 || !c2 || !c3) return;

  // Closing the only tiled window remembers where its card was.
  ws->removeWindow(3003, 40);
  CHECK(ws->activeWindows().empty());
  CHECK(ws->last_closed_centre.has_value());

  // The nearest hidden card to that spot wins.
  const auto d = [&](Point a) {
    return (a.x - c3->x) * (a.x - c3->x) + (a.y - c3->y) * (a.y - c3->y);
  };
  const WindowId nearest = d(*c1) <= d(*c2) ? 3001 : 3002;
  ws->setMapOpen(true);
  const auto left = ws->escape(45);
  CHECK(left.action == NavAction::kCommitted && left.diff.selected == std::vector<WindowId>{nearest});

  ws->setMapOpen(true);
  const auto diff = ws->selectOnly(nearest, 50);
  CHECK(diff.selection_committed && !ws->mapOpen());
  CHECK(diff.selected == std::vector<WindowId>{nearest});
  CHECK(diff.arrangement && diff.arrangement->leaf() && diff.arrangement->window == nearest);
  CHECK(ws->activeWindows() == std::set<WindowId>({nearest}));
  CHECK(!ws->selectOnly(9999, 60).selection_committed);

  // No hidden windows left: nothing to pick, so the Map stays.
  WorkspaceCanvasManager empty_mgr;
  auto* none = &empty_mgr.ensureState(2, {0, 32, 1920, 1048});
  none->setMapOpen(true);
  CHECK(none->escape(70).action == NavAction::kNone && none->mapOpen());
}

void TestMapTitleStaysOneLine() {
  Policy stock;
  CHECK(MapTitleHeight(150, stock) > stock.title_height);  // canvas-core default: compact bar
  const auto omarchy = omarchyMapPolicy();
  CHECK(MapTitleHeight(150, omarchy) == omarchy.title_height);
  CHECK(MapTitleHeight(60, omarchy) == omarchy.title_height);
}

void TestArrangementFromTileRects() {
  // dwindle: T3 left half, terminal right half.
  auto a = arrangementFromTiles({{1, {12, 38, 612, 750}}, {2, {644, 38, 612, 750}}});
  CHECK(a && !a->leaf() && a->across);
  if (a && a->children.size() == 2) {
    CHECK(a->children[0].window == 1 && a->children[1].window == 2);
    CHECK(a->ratio > .45 && a->ratio < .55);
  }
  // Left half + right half split top/bottom.
  auto b = arrangementFromTiles({{3, {644, 420, 612, 368}}, {1, {12, 38, 612, 750}}, {2, {644, 38, 612, 368}}});
  CHECK(b && b->across && b->children.size() == 2);
  if (b && b->children.size() == 2) {
    CHECK(b->children[0].window == 1);
    CHECK(!b->children[1].across && b->children[1].children.size() == 2);
    CHECK(b->children[1].children[0].window == 2 && b->children[1].children[1].window == 3);
  }
  CHECK(!arrangementFromTiles({}).has_value());
}

void TestMapFollowsTiling() {
  WorkspaceCanvasManager mgr;
  auto* ws = &mgr.ensureState(1, {0, 26, 1280, 774});
  // T3 and Chrome already on the canvas; the terminal opens later (newest card).
  CHECK(ws->admitWindow(1, true, 10));   // T3
  CHECK(ws->admitWindow(2, false, 20));  // Chrome, put away
  CHECK(ws->admitWindow(3, true, 30));   // terminal, tiled right of T3
  auto& engine = ws->engine();
  std::map<Id, NativeWindowConstraint> sizes;
  for (auto [id, w, h] : {std::tuple<Id, double, double>{1, 612, 750}, {2, 1256, 750}, {3, 612, 750}}) {
    CHECK(engine.TrackNativeWindow(id));
    NativeWindowConstraint c;
    c.geometry.available = true;
    c.geometry.extent = {w, h};
    c.logical_to_world = 1.3;
    sizes.emplace(id, c);
  }
  CHECK(engine.PublishNativeGeometry({1, 1}, sizes, 1.0));
  const auto bounds = [&](WindowId w) { return WindowCard(engine.layout(), w)->bounds; };

  // T3 was the working set laid out before; the terminal joined it in dwindle.
  ws->markArranged(*arrangementFromTiles({{1, {12, 38, 1256, 750}}}));
  const std::vector<std::pair<WindowId, Bounds>> tiled = {{1, {12, 38, 612, 750}}, {3, {644, 38, 612, 750}}};
  const auto t3_before = bounds(1);
  CHECK(ws->arrangeMapLikeTiles(tiled, 1.3, 100));
  const auto t3 = bounds(1), chrome = bounds(2), term = bounds(3);
  CHECK(t3.x == t3_before.x && t3.y == t3_before.y);        // the existing card anchors
  CHECK(term.x >= t3.right() && term.x - t3.right() < 200);  // right next to T3
  CHECK(std::abs(term.y - t3.y) < 1);
  CHECK(!Intersects(chrome, t3) && !Intersects(chrome, term));  // Chrome pushed clear
  // Cards keep their windows' shapes.
  CHECK(std::abs(t3.width - 612 * 1.3) < 1 && std::abs(term.height - 750 * 1.3) < 1);
  // Same tiling again: nothing moves.
  CHECK(!ws->arrangeMapLikeTiles(tiled, 1.3, 200));

  // The recorded case: Chrome sits right of T3, where the terminal belongs. Chrome is pushed.
  auto moved = engine.layout();
  const double chrome_x = bounds(1).right() + 26;
  for (auto& c : moved.cards) {
    if (Top(c) == 2) c.bounds.x = chrome_x;
    if (Top(c) == 3) c.bounds.x = chrome_x + bounds(2).width + 2000;
  }
  CHECK(engine.ObserveLayout(moved, 300, MotionReason::kSnap));
  ws->markArranged(*arrangementFromTiles({{1, {12, 38, 1256, 750}}}));
  CHECK(ws->arrangeMapLikeTiles(tiled, 1.3, 400));
  const auto t3b = bounds(1), termb = bounds(3), chromeb = bounds(2);
  CHECK(termb.x >= t3b.right() && termb.x - t3b.right() < 200);
  CHECK(chromeb.x >= termb.right());  // pushed past the terminal
  CHECK(!Intersects(chromeb, t3b) && !Intersects(chromeb, termb));
}

// The plugin publishes each window as fixed at its size (minimum and maximum the size itself),
// so canvas-core never requests a resize it would wait on: a card follows its window whatever
// changed the card in between, and RefitNativeCards brings back one changed since.
void TestMapCardsFollowWindows() {
  const auto same = [](double a, double b) { return std::abs(a - b) < 0.01; };
  WorkspaceCanvasManager mgr;
  auto* ws = &mgr.ensureState(1, {0, 26, 1920, 1054});
  CHECK(ws->admitWindow(1, true, 10));  // T3
  CHECK(ws->admitWindow(2, true, 20));  // Files
  ws->setMapOpen(true);
  auto& engine = ws->engine();
  const auto fixed = [](double w, double h) {
    NativeWindowConstraint c;
    c.geometry.available = true;
    c.geometry.extent = c.geometry.minimum = c.geometry.maximum = {w, h};
    c.logical_to_world = 1.3;
    return c;
  };
  std::map<Id, NativeWindowConstraint> sizes{{1, fixed(901, 750)}, {2, fixed(901, 750)}};
  for (Id id : {Id{1}, Id{2}}) CHECK(engine.TrackNativeWindow(id));
  CHECK(engine.PublishNativeGeometry({1, 1}, sizes, 1.0));
  const auto card = [&](Id w) { return WindowCard(engine.layout(), w)->bounds; };
  CHECK(same(card(1).width, 901 * 1.3) && same(card(1).height, 750 * 1.3));

  // Something other than the window resizes T3's card (a repair, say)...
  auto draft = engine.layout();
  for (auto& c : draft.cards)
    if (Top(c) == 1) c.bounds.width = 1500;
  engine.ObserveLayout(draft, 50, MotionReason::kSnap);
  CHECK(engine.native_geometry().Pending().empty());  // ...and asks the app for nothing.
  // Refitting gives the card its window's size again.
  CHECK(engine.RefitNativeCards());
  CHECK(same(card(1).width, 901 * 1.3));

  // Changed again, then focus mode tiles T3 wider: the Map takes the new size.
  draft = engine.layout();
  for (auto& c : draft.cards)
    if (Top(c) == 1) c.bounds.width = 1500;
  engine.ObserveLayout(draft, 60, MotionReason::kSnap);
  sizes[1] = fixed(1340, 750);
  CHECK(engine.PublishNativeGeometry({1, 2}, sizes, 1.0));
  CHECK(same(card(1).width, 1340 * 1.3));
  sizes[1] = fixed(700, 750);
  CHECK(engine.PublishNativeGeometry({1, 3}, sizes, 1.0));
  CHECK(same(card(1).width, 700 * 1.3));
  CHECK(engine.native_geometry().Pending().empty());
  // A fixed size leaves no corner to resize the card by.
  const auto frame = engine.Project(100);
  for (const auto& pc : frame.cards) CHECK(pc.hits.resize.width == 0 && pc.hits.resize_left.width == 0);
}

// A workspace renumbered (a monitor going: 2 becomes 12) keeps its engine, and the count of the
// sizes published to it goes with it. When the count stayed with the old number, the engine
// refused every later publication as not newer than its last. Windows tracked since then had no
// size, so canvas-core drew no card for them, though each card was still there to click: the Map
// showed only the windows it had sizes for from before.
void TestMapSizesFollowRenumberedWorkspace() {
  const auto presented = [](CanvasEngine& engine, Id window) {
    const auto frame = engine.Project(1000);
    return std::ranges::any_of(frame.cards, [&](const PresentedCard& c) { return c.window == window; });
  };
  using Published = WorkspaceCanvasState::Publication;
  WorkspaceCanvasManager mgr;
  auto* ws = &mgr.ensureState(2, {0, 26, 1280, 774});
  CHECK(ws->admitWindow(1, false, 10));  // T3, put away
  CHECK(ws->admitWindow(2, false, 20));  // Chromium, put away
  ws->setMapOpen(true);
  std::map<WindowId, std::pair<double, double>> sizes{{1, {1256, 750}}, {2, {621, 750}}};
  CHECK(ws->publishNativeSizes(sizes, 1.3) == Published::kPublished);
  CHECK(ws->publishNativeSizes(sizes, 1.3) == Published::kUnchanged);
  sizes[2] = {620, 750};
  CHECK(ws->publishNativeSizes(sizes, 1.3) == Published::kPublished);
  CHECK(ws->publishedSizes().configuration == 2);

  // Another workspace already numbered 12 with sizes of its own, published more often.
  auto* other = &mgr.ensureState(12, {0, 26, 1280, 774});
  CHECK(other->admitWindow(7, true, 10));
  for (double w = 600; w < 605; ++w)
    CHECK(other->publishNativeSizes({{7, {w, 750}}}, 1.3) == Published::kPublished);

  // 2 becomes 12, replacing it: the count is still 2's, with 2's engine.
  CHECK(mgr.renameWorkspace(2, 12));
  ws = mgr.findState(12);
  CHECK(ws && ws->publishedSizes().configuration == 2);

  // A terminal opens there and is tiled: its size is taken, and its card is drawn at it.
  CHECK(ws->admitWindow(3, true, 30));
  sizes[3] = {1256, 750};
  CHECK(ws->publishNativeSizes(sizes, 1.3) == Published::kPublished);
  CHECK(ws->publishedSizes().refusals == 0);
  CHECK(presented(ws->engine(), 3));
  CHECK(std::abs(WindowCard(ws->engine().layout(), 3)->bounds.width - 1256 * 1.3) < 0.01);
  // The windows it had sizes for before still show, at their new sizes.
  CHECK(presented(ws->engine(), 1) && presented(ws->engine(), 2));
  CHECK(std::abs(WindowCard(ws->engine().layout(), 2)->bounds.width - 620 * 1.3) < 0.01);

  // A new state for a number starts the count again with its new engine.
  mgr.eraseWorkspace(12);
  ws = &mgr.ensureState(12, {0, 26, 1280, 774});
  CHECK(ws->publishedSizes().configuration == 0 && ws->publishedSizes().scale == 0);
  CHECK(ws->admitWindow(3, true, 40));
  ws->setMapOpen(true);
  CHECK(ws->publishNativeSizes({{3, {1256, 750}}}, 1.3) == Published::kPublished);
  CHECK(presented(ws->engine(), 3));
}

void TestMapFollowsStackedTiling() {
  WorkspaceCanvasManager mgr;
  auto* ws = &mgr.ensureState(1, {0, 26, 1280, 774});
  CHECK(ws->admitWindow(1, true, 10));
  CHECK(ws->admitWindow(2, true, 20));
  CHECK(ws->admitWindow(3, true, 30));
  auto& engine = ws->engine();
  std::map<Id, NativeWindowConstraint> sizes;
  for (auto [id, w, h] : {std::tuple<Id, double, double>{1, 621, 750}, {2, 621, 368}, {3, 621, 368}}) {
    CHECK(engine.TrackNativeWindow(id));
    NativeWindowConstraint c;
    c.geometry.available = true;
    c.geometry.extent = {w, h};
    c.logical_to_world = 1.3;
    sizes.emplace(id, c);
  }
  CHECK(engine.PublishNativeGeometry({1, 1}, sizes, 1.0));
  // T3 left; Chrome top right; Folio bottom right (dwindle's 14 px gaps).
  CHECK(ws->arrangeMapLikeTiles({{1, {12, 38, 621, 750}}, {2, {647, 38, 621, 368}}, {3, {647, 420, 621, 368}}},
                                1.3, 100));
  const auto b = [&](WindowId w) { return WindowCard(engine.layout(), w)->bounds; };
  CHECK(std::abs(b(2).x - b(3).x) < 1);                 // stacked in one column
  CHECK(b(3).y >= b(2).bottom());                       // Folio under Chrome
  CHECK(b(2).x >= b(1).right() && b(2).x - b(1).right() < 100);
  CHECK(std::abs(b(2).y - b(1).y) < 1);

  // The live case: T3 top left, Folio under it, Chrome full height on the right. Folio must stay
  // in T3's column, clear of T3's card including Folio's title bar.
  WorkspaceCanvasManager mgr2;
  auto* ws2 = &mgr2.ensureState(1, {0, 26, 1280, 774});
  for (Id id : {Id{1}, Id{2}, Id{3}}) CHECK(ws2->admitWindow(id, true, 10.0 * id));
  auto& e2 = ws2->engine();
  std::map<Id, NativeWindowConstraint> s2;
  for (auto [id, w, h] : {std::tuple<Id, double, double>{1, 621, 368}, {2, 621, 750}, {3, 621, 368}}) {
    CHECK(e2.TrackNativeWindow(id));
    NativeWindowConstraint c;
    c.geometry.available = true;
    c.geometry.extent = {w, h};
    c.logical_to_world = 1.3;
    s2.emplace(id, c);
  }
  CHECK(e2.PublishNativeGeometry({1, 1}, s2, 1.0));
  CHECK(ws2->arrangeMapLikeTiles({{1, {12, 38, 621, 368}}, {3, {12, 420, 621, 368}}, {2, {647, 38, 621, 750}}},
                                 1.3, 100));
  CHECK(ws2->engine().layout().cards.size() == 3);
  const auto c = [&](WindowId w) { return WindowCard(e2.layout(), w)->bounds; };
  CHECK(std::abs(c(1).x - c(3).x) < 1);
  CHECK(c(3).y > c(1).bottom());
  CHECK(c(2).x >= c(1).right());
  const auto shown = e2.Project(200);
  for (const auto& a : shown.cards)
    for (const auto& o : shown.cards)
      if (a.card < o.card) CHECK(!Intersects(a.bounds, o.bounds));  // titles included
}

void TestMapFollowsFourTileLayout() {
  // T3 | Krilli on top of Folio on the left; Chrome full height on the right.
  WorkspaceCanvasManager mgr;
  auto* ws = &mgr.ensureState(1, {0, 26, 1280, 774});
  const std::vector<std::pair<WindowId, Bounds>> tiles = {
      {1, {12, 38, 306, 368}}, {4, {330, 38, 303, 368}}, {3, {12, 420, 621, 368}}, {2, {647, 38, 621, 750}}};
  for (const auto& [id, r] : tiles) CHECK(ws->admitWindow(id, true, 10.0 * id));
  auto& e = ws->engine();
  std::map<Id, NativeWindowConstraint> sizes;
  for (const auto& [id, r] : tiles) {
    CHECK(e.TrackNativeWindow(id));
    NativeWindowConstraint c;
    c.geometry.available = true;
    c.geometry.extent = {r.width, r.height};
    c.logical_to_world = 1.3;
    sizes.emplace(id, c);
  }
  CHECK(e.PublishNativeGeometry({1, 1}, sizes, 1.0));
  CHECK(ws->arrangeMapLikeTiles(tiles, 1.3, 100));
  const auto b = [&](WindowId w) { return WindowCard(e.layout(), w)->bounds; };
  CHECK(std::abs(b(3).x - b(1).x) < 1);                   // Folio lines up under T3
  CHECK(std::abs(b(4).y - b(1).y) < 1 && b(4).x > b(1).right());
  CHECK(b(2).x > b(4).right() && b(2).x > b(3).right());  // Chrome right of the left column
  const auto shown = e.Project(200);
  for (const auto& a : shown.cards)
    for (const auto& o : shown.cards)
      if (a.card < o.card) CHECK(!Intersects(a.bounds, o.bounds));
  // The whole working set is on screen.
  const auto view = e.viewport();
  for (const auto& card : e.Project(5000).cards) {
    CHECK(card.bounds.x >= view.x - 1 && card.bounds.right() <= view.right() + 1);
  }
  // Scrolled far away: arranging again brings the working set back into view.
  auto away = e.layout();
  away.camera_x += 20000;
  CHECK(e.ObserveLayout(away, 6000, MotionReason::kSnap));
  CHECK(ws->arrangeMapLikeTiles(tiles, 1.3, 7000, /*force=*/true));
  for (const auto& card : e.Project(20000).cards) {
    CHECK(card.bounds.x >= view.x - 1 && card.bounds.right() <= view.right() + 1);
  }
}

// Closing a window in an open Map takes away its card and nothing else: the other cards stay where
// they are and the Map stays scrolled where the user left it, even with the working set partly off
// screen (where laying it out again would scroll back to it).
void TestMapCloseMovesNothingElse() {
  WorkspaceCanvasManager mgr;
  auto* ws = &mgr.ensureState(1, {0, 26, 1280, 774});
  const std::vector<std::pair<WindowId, Bounds>> tiles = {
      {1, {12, 38, 306, 750}}, {2, {330, 38, 303, 750}}, {3, {647, 38, 621, 750}}};
  for (const auto& [id, r] : tiles) CHECK(ws->admitWindow(id, true, 10.0 * id));
  auto& e = ws->engine();
  std::map<Id, NativeWindowConstraint> sizes;
  for (const auto& [id, r] : tiles) {
    CHECK(e.TrackNativeWindow(id));
    NativeWindowConstraint c;
    c.geometry.available = true;
    c.geometry.extent = {r.width, r.height};
    c.logical_to_world = 1.3;
    sizes.emplace(id, c);
  }
  CHECK(e.PublishNativeGeometry({1, 1}, sizes, 1.0));
  CHECK(ws->arrangeMapLikeTiles(tiles, 1.3, 100));
  ws->setMapOpen(true);
  // Scrolled so the first card is half off the left edge.
  auto scrolled = e.layout();
  scrolled.camera_x = WindowCard(scrolled, 1)->bounds.x + WindowCard(scrolled, 1)->bounds.width / 2;
  CHECK(e.ObserveLayout(scrolled, 200, MotionReason::kSnap));
  const double camera = e.layout().camera_x;
  const Bounds first = WindowCard(e.layout(), 1)->bounds, second = WindowCard(e.layout(), 2)->bounds;

  const std::map<WindowId, std::pair<double, double>> before = {
      {1, {306, 750}}, {2, {303, 750}}, {3, {621, 750}}};
  auto after = before;
  after.erase(3);
  // Window 3 unmapped for a moment but still here: not a window leaving.
  CHECK(!ws->onlyWindowsLeft(before, after));

  CHECK(ws->removeWindow(3, 300).removed);
  CHECK(WindowCard(e.layout(), 3) == nullptr);
  CHECK(e.layout().camera_x == camera);
  CHECK(WindowCard(e.layout(), 1)->bounds == first);
  CHECK(WindowCard(e.layout(), 2)->bounds == second);
  // The sizes the session reads next differ only by the window that left: no other window resized,
  // so nothing needs publishing again or laying out again.
  CHECK(ws->onlyWindowsLeft(before, after));
  CHECK(!ws->onlyWindowsLeft(before, before));
  auto resized = after;
  resized[2] = {303, 600};
  CHECK(!ws->onlyWindowsLeft(before, resized));
  auto arrived = after;
  CHECK(ws->admitWindow(4, false, 400));
  arrived[4] = {400, 300};
  CHECK(!ws->onlyWindowsLeft(before, arrived));
  for (double t : {400.0, 1000.0, 5000.0}) CHECK(e.Project(t).cards.size() == 3);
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

// The One Pro's EDID base blocks, read from real glasses on November 11, 2026 (via HoloDesk's
// xreal.rs fixtures): regular mode (1920x1080 at 90, 60, 120 Hz) and ultrawide (3840x1080 at 60).
constexpr uint8_t kOneProRegular[128] = {
    0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0x36, 0x47, 0x00, 0x41, 0x00, 0x00, 0x00, 0x00,
    0x31, 0x22, 0x01, 0x03, 0x80, 0xe2, 0x8d, 0x78, 0x0e, 0xe2, 0xf5, 0xa7, 0x54, 0x49, 0x99, 0x23,
    0x10, 0x50, 0x54, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x03, 0x57, 0x80, 0x18, 0x71, 0x38, 0x2d, 0x40, 0x58, 0x2c,
    0x45, 0x00, 0x80, 0x38, 0x74, 0x00, 0x00, 0x1e, 0x02, 0x3a, 0x80, 0x18, 0x71, 0x38, 0x2d, 0x40,
    0x58, 0x2c, 0x45, 0x00, 0x80, 0x38, 0x74, 0x00, 0x00, 0x1e, 0x04, 0x74, 0x80, 0x18, 0x71, 0x38,
    0x2d, 0x40, 0x58, 0x2c, 0x45, 0x00, 0x80, 0x38, 0x74, 0x00, 0x00, 0x1e, 0x00, 0x00, 0x00, 0xfc,
    0x00, 0x58, 0x52, 0x45, 0x41, 0x4c, 0x20, 0x4f, 0x6e, 0x65, 0x20, 0x50, 0x72, 0x6f, 0x00, 0x85,
};
constexpr uint8_t kOneProUltrawide[128] = {
    0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0x36, 0x47, 0x00, 0x41, 0x00, 0x00, 0x00, 0x00,
    0x31, 0x22, 0x01, 0x03, 0x80, 0xe2, 0x8d, 0x78, 0x0e, 0xe2, 0xf5, 0xa7, 0x54, 0x49, 0x99, 0x23,
    0x10, 0x50, 0x54, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x04, 0x74, 0x00, 0x30, 0xf2, 0x38, 0x2d, 0x40, 0xb0, 0x58,
    0x45, 0x00, 0x00, 0x38, 0xf4, 0x00, 0x00, 0x1e, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xfc,
    0x00, 0x58, 0x52, 0x45, 0x41, 0x4c, 0x20, 0x4f, 0x6e, 0x65, 0x20, 0x50, 0x72, 0x6f, 0x00, 0x00,
};

std::vector<uint8_t> renamedEdid(const uint8_t (&base)[128], uint16_t product, const char* name) {
  std::vector<uint8_t> bytes(base, base + 128);
  bytes[10] = static_cast<uint8_t>(product & 0xff);
  bytes[11] = static_cast<uint8_t>(product >> 8);
  std::vector<uint8_t> text(name, name + std::strlen(name));
  if (text.size() < 13) text.push_back(0x0a);
  text.resize(13, 0x20);
  std::copy(text.begin(), text.end(), bytes.begin() + 113);
  return bytes;
}

void TestXrealGlassesAreRecognised() {
  using namespace omarchy::canvas::xreal;
  for (const auto* bytes : {kOneProRegular, kOneProUltrawide}) {
    const auto edid = parseEdid(std::span(bytes, 128));
    CHECK(edid && edid->manufacturer == "MRG" && edid->product == 0x4100);
    // The name fills the descriptor: no line feed ends it.
    CHECK(edid && edid->name == "XREAL One Pro");
    CHECK(classify(edid) == Kind::kUltrawideGlasses);
  }
  // The product code is enough without the name, and the name without it.
  CHECK(classify(parseEdid(renamedEdid(kOneProRegular, 0x4100, "Glasses"))) == Kind::kUltrawideGlasses);
  CHECK(classify(parseEdid(renamedEdid(kOneProRegular, 0x41aa, "XREAL One S"))) == Kind::kUltrawideGlasses);
  CHECK(classify(parseEdid(renamedEdid(kOneProRegular, 0x41ab, "XREAL 1S"))) == Kind::kUltrawideGlasses);
  CHECK(classify(parseEdid(renamedEdid(kOneProRegular, 0x0001, "XREAL Air"))) == Kind::kGlasses);
  // Another maker's monitor can't match: the manufacturer is checked first. "DEL": D=4, E=5, L=12.
  std::vector<uint8_t> lookalike(kOneProRegular, kOneProRegular + 128);
  const uint16_t packed = (4 << 10) | (5 << 5) | 12;
  lookalike[8] = static_cast<uint8_t>(packed >> 8);
  lookalike[9] = static_cast<uint8_t>(packed & 0xff);
  CHECK(parseEdid(lookalike)->manufacturer == "DEL");
  CHECK(classify(parseEdid(lookalike)) == Kind::kNone);
  CHECK(classify(std::nullopt) == Kind::kNone);
  CHECK(!parseEdid(std::span(kOneProRegular, 64)));
  CHECK(builtInConnector("eDP-1") && !builtInConnector("DP-3") && !builtInConnector("HDMI-A-1"));
}

// Wear detection is off by default; the tests that park the glasses when they come off the head
// turn it on.
omarchy::canvas::xreal::Settings wearOn() {
  omarchy::canvas::xreal::Settings s;
  s.wear_switch = true;
  return s;
}

void TestXrealConnection() {
  using namespace omarchy::canvas::xreal;
  const Settings on;
  Arrival regular;
  regular.kind = Kind::kUltrawideGlasses;
  regular.panel_enabled = true;
  Arrival wide = regular;
  wide.offers_ultrawide = wide.showing_ultrawide = true;
  wide.panel_enabled = false;

  // Plugged in, regular mode: panel off and the ultrawide switch started.
  Connection c;
  Actions a = c.arrived(regular, on, 0);
  CHECK(a.disable_panel && a.start_ultrawide_switch && !a.apply_ultrawide_scale && !a.begin_hold);
  CHECK(c.connected());

  // The switch re-plugs them with USB still attached: held, not ended by an early tick.
  a = c.removed(true, 1000);
  CHECK(a.begin_hold && c.holding() && c.connected());
  CHECK(!c.tick(true, 1000 + kReplugHoldMs - 1).end_hold);
  // Back with the ultrawide EDID: the hold ends, at 125%, and the panel isn't touched again.
  a = c.arrived(wide, on, 0);
  CHECK(a.end_hold && !a.disable_panel && !a.start_ultrawide_switch && a.apply_ultrawide_scale);
  CHECK(!c.holding());

  // The user turned the panel back on: a later re-plug of the same connection leaves it on.
  wide.panel_enabled = true;
  c.removed(true, 5000);
  a = c.arrived(wide, on, 0);
  CHECK(a.end_hold && !a.disable_panel);

  // Lit by Omarchy's watcher during the re-plug, with its "laptop off" toggle still on: back off.
  wide.panel_off_toggle = true;
  c.removed(true, 5500);
  a = c.arrived(wide, on, 0);
  CHECK(a.end_hold && a.disable_panel);
  wide.panel_off_toggle = false;

  // The one-shot arms the hold before its setter; the hold spans the re-plug that follows.
  a = c.arm(5600);
  CHECK(a.begin_hold && c.holding());
  CHECK(!c.tick(true, 5600 + kArmedHoldMs - 1).end_hold);  // the glasses are still showing
  a = c.removed(true, 6000);
  CHECK(!a.begin_hold && c.holding());
  a = c.arrived(wide, on, 0);
  CHECK(a.end_hold && !c.holding());
  // Armed, but the glasses refused the change: the hold ends on its own, still connected.
  c.arm(7000);
  a = c.tick(true, 7000 + kArmedHoldMs);
  CHECK(a.end_hold && !a.recover_panel && c.connected() && !c.holding());
  // Nothing to arm without glasses.
  Connection none;
  CHECK(!none.arm(0).begin_hold && !none.holding());

  // A saved scale from Omarchy's monitor panel wins; so does a scale already right.
  wide.scale_saved = true;
  CHECK(!Connection::wantsScale(wide, on));
  wide.scale_saved = false;
  wide.scale = 1.25;
  CHECK(!Connection::wantsScale(wide, on));

  // Unplugged: DP and USB go together. No hold, and the next plug is a new connection.
  a = c.removed(false, 16000);
  CHECK(!a.begin_hold && !c.connected() && !c.holding());
  a = c.arrived(regular, on, 0);
  CHECK(a.disable_panel && a.start_ultrawide_switch);

  // USB lingered at the DP removal, then went: the hold ends and Omarchy lights the panel.
  c.removed(true, 17000);
  a = c.tick(false, 17100);
  CHECK(a.end_hold && a.recover_panel && !c.connected());
  // Held too long without the glasses back: the same.
  c.arrived(regular, on, 0);
  c.removed(true, 18000);
  a = c.tick(true, 18000 + kReplugHoldMs);
  CHECK(a.end_hold && a.recover_panel && !c.connected());

  // Settings off: nothing changes. The Air line: panel off, no mode switch.
  Settings off;
  off.panel_off = off.ultrawide = false;
  Connection quiet;
  a = quiet.arrived(regular, off, 0);
  CHECK(!a.disable_panel && !a.start_ultrawide_switch);
  Arrival air = regular;
  air.kind = Kind::kGlasses;
  Connection airs;
  a = airs.arrived(air, on, 0);
  CHECK(a.disable_panel && !a.start_ultrawide_switch);
}

void TestXrealVeil() {
  using namespace omarchy::canvas::xreal;
  const Settings on;
  Arrival regular;
  regular.kind = Kind::kUltrawideGlasses;
  regular.panel_enabled = true;
  Arrival wide = regular;
  wide.offers_ultrawide = wide.showing_ultrawide = true;
  wide.scale = 1.25;  // already at the ultrawide scale

  // Plugged in at regular size: black until they come back in ultrawide.
  Connection c;
  Actions a = c.arrived(regular, on, 1000);
  CHECK(a.veil && a.start_ultrawide_switch && c.veiled());
  CHECK(c.veilDeadline() == std::optional<int64_t>(1000 + kVeilMs));
  // The switch re-plugs them: still black through the gap.
  a = c.removed(true, 4000);
  CHECK(!a.unveil && c.veiled() && !c.settling());
  // Back in ultrawide: black while the scale, the bar and its island settle, shown once they have.
  a = c.arrived(wide, on, 5500);
  CHECK(!a.unveil && c.veiled() && c.settling());
  CHECK(c.veilDeadline() == std::optional<int64_t>(5500 + kVeilSettleMs));
  // A later arrival in the same settling (a config reload) doesn't push the deadline out.
  c.arrived(wide, on, 6000);
  CHECK(c.veilDeadline() == std::optional<int64_t>(5500 + kVeilSettleMs));
  a = c.settled();
  CHECK(a.unveil && !c.veiled() && !c.settling());
  CHECK(!c.settled().unveil);

  // Settled never comes: shown at the settling deadline.
  Connection slow;
  slow.arrived(regular, on, 0);
  slow.arrived(wide, on, 3000);
  CHECK(!slow.veilTick(3000 + kVeilSettleMs - 1).unveil);
  CHECK(slow.veilTick(3000 + kVeilSettleMs).unveil && !slow.veiled() && !slow.settling());
  // Not settling yet (still at regular size): nothing to settle.
  Connection early;
  early.arrived(regular, on, 0);
  CHECK(!early.settled().unveil && early.veiled());

  // The wearer goes back to regular size from their menu later: no veil, that's their choice.
  a = c.arrived(regular, on, 9000);
  CHECK(!a.veil && !c.veiled());

  // The one-shot says no mode change is coming (refused, already done, side by side).
  Connection told;
  told.arrived(regular, on, 0);
  CHECK(told.unveil().unveil && !told.veiled());
  CHECK(!told.unveil().unveil);

  // The switch never answers: shown after kVeilMs anyway.
  Connection stuck;
  stuck.arrived(regular, on, 0);
  CHECK(!stuck.veilTick(kVeilMs - 1).unveil);
  CHECK(stuck.veilTick(kVeilMs).unveil && !stuck.veiled());

  // Unplugged while black: the veil ends with the connection, now or when the hold gives up.
  Connection gone;
  gone.arrived(regular, on, 0);
  CHECK(gone.removed(false, 1000).unveil && !gone.veiled());
  gone.arrived(regular, on, 2000);
  gone.removed(true, 3000);
  a = gone.tick(false, 3100);
  CHECK(a.unveil && !gone.veiled());

  // Already ultrawide, the setting off, or the Air line: never black.
  Connection already;
  CHECK(!already.arrived(wide, on, 0).veil);
  Settings no_veil;
  no_veil.veil = false;
  Connection plain;
  a = plain.arrived(regular, no_veil, 0);
  CHECK(a.start_ultrawide_switch && !a.veil);
  Settings no_switch;
  no_switch.ultrawide = false;
  Connection manual;
  CHECK(!manual.arrived(regular, no_switch, 0).veil);
  Arrival air = regular;
  air.kind = Kind::kGlasses;
  Connection airs;
  CHECK(!airs.arrived(air, on, 0).veil);
}

void TestXrealWear() {
  using namespace omarchy::canvas::xreal;
  // Off unless turned on (tapestry wear on).
  CHECK(!Settings{}.wear_switch);
  const Settings on = wearOn();
  Arrival wide;
  wide.kind = Kind::kUltrawideGlasses;
  wide.offers_ultrawide = wide.showing_ultrawide = true;
  wide.scale = 1.25;

  // Plugged in: the wear watcher starts.
  Connection c;
  Actions a = c.arrived(wide, on, 0);
  CHECK(a.start_wear_watch);
  // Off the head: parked, and the panel black while it takes over. Said twice, once.
  a = c.worn(false, on, 0);
  CHECK(a.park && c.parked() && a.veil && c.veilOnPanel() && c.settling());
  CHECK(c.veilDeadline() == std::optional<int64_t>(kParkVeilMs));
  CHECK(!c.worn(false, on, 0).park);
  // Their output goes: no hold, the connection pauses, nothing for Omarchy to recover, and the
  // panel's veil stays up until the panel has settled.
  a = c.removed(true, 1000);
  CHECK(!a.begin_hold && !a.recover_panel && !c.connected() && !c.holding());
  CHECK(!a.unveil && c.veiled() && c.veilOnPanel());
  CHECK(c.settled().unveil && !c.veiled());
  // Back on: unparked, black until they settle in ultrawide as after a plug, no second watcher.
  a = c.worn(true, on, 4000);
  CHECK(a.unpark && !c.parked() && a.veil && !c.veilOnPanel() && !c.settling());
  wide.panel_enabled = true;
  a = c.arrived(wide, on, 5000);
  CHECK(c.connected() && a.disable_panel && !a.start_ultrawide_switch && a.veil && c.settling());
  CHECK(c.settled().unveil);
  CHECK(!c.worn(true, on, 0).unpark);

  // Back on before the panel settled: the panel's veil gives way to the glasses' own.
  Connection quick;
  quick.arrived(wide, on, 0);
  quick.worn(false, on, 100);
  quick.removed(true, 200);
  quick.worn(true, on, 900);
  CHECK(quick.veiled() && !quick.veilOnPanel());
  // Unplugged while parked: their output rule goes, the panel stays.
  c.worn(false, on, 0);
  c.removed(true, 6000);
  a = c.gone();
  CHECK(a.forget_park && !c.parked());
  CHECK(!c.gone().forget_park);

  // Off the head while not showing (between a mode change's re-plug): nothing.
  Connection between;
  between.arrived(wide, on, 0);
  between.removed(true, 100);
  CHECK(!between.worn(false, on, 0).park);
  // The setting off: still watched (worn time counts only while worn), but never parked.
  Settings off;
  off.wear_switch = false;
  Connection quiet;
  CHECK(quiet.arrived(wide, off, 0).start_wear_watch);
  CHECK(!quiet.worn(false, off, 0).park);
  // The Air line has no motion stream to watch.
  Arrival air = wide;
  air.kind = Kind::kGlasses;
  Connection airs;
  CHECK(!airs.arrived(air, on, 0).start_wear_watch);
}

// The lid closed with the glasses in: the laptop mustn't suspend while they are plugged in, and
// off the head the glasses go dark instead of handing over to a panel no one can see.
void TestXrealLid() {
  using namespace omarchy::canvas::xreal;
  const Settings on = wearOn();
  Arrival wide;
  wide.kind = Kind::kUltrawideGlasses;
  wide.offers_ultrawide = wide.showing_ultrawide = true;
  wide.scale = 1.25;

  // The lid block covers the whole plug, parked included, and ends with the unplug.
  Connection c;
  CHECK(!c.pluggedIn());
  c.arrived(wide, on, 0);
  CHECK(c.pluggedIn());
  c.worn(false, on, 100);
  c.removed(true, 200);  // parked: their output off
  CHECK(!c.connected() && c.pluggedIn());
  c.gone();
  CHECK(!c.pluggedIn());

  // The same lid twice is nothing.
  Connection d;
  d.arrived(wide, on, 0);
  Actions a = d.lid(true, on, 0);
  CHECK(!a.darken && !a.unpark && d.lidClosed());
  CHECK(!d.lid(true, on, 0).darken);
  // Off the head with the lid closed: dark, not parked; said twice, once.
  a = d.worn(false, on, 100);
  CHECK(a.darken && d.dark() && !a.park && !d.parked() && !a.veil && d.connected());
  // The watcher says its word again every few seconds: still dark, never handed to the panel.
  for (int64_t t : {200, 210, 220}) {
    a = d.worn(false, on, t);
    CHECK(!a.darken && !a.park && !a.veil && d.dark() && !d.parked());
  }
  // Back on: shown again.
  a = d.worn(true, on, 300);
  CHECK(a.undarken && !d.dark() && !a.unpark && !a.veil);
  CHECK(!d.worn(true, on, 400).undarken);

  // Lid opened while dark: the panel takes over as it would have with the lid open.
  d.worn(false, on, 500);
  a = d.lid(false, on, 600);
  CHECK(a.undarken && !d.dark() && a.park && d.parked() && a.veil && d.veilOnPanel());
  d.removed(true, 700);  // their output off
  CHECK(d.settled().unveil);
  // Lid closed while the panel stands in: the glasses come back, dark, and the panel goes off.
  a = d.lid(true, on, 800);
  CHECK(a.unpark && a.darken && d.dark() && !d.parked() && !a.veil);
  a = d.arrived(wide, on, 900);
  CHECK(d.connected() && d.dark() && !a.veil);
  // Put back on: shown.
  CHECK(d.worn(true, on, 1000).undarken && !d.dark());

  // Lid closed while the panel was still taking over, under its veil: the veil goes too.
  Connection quick;
  quick.arrived(wide, on, 0);
  quick.worn(false, on, 100);
  CHECK(quick.veiled() && quick.veilOnPanel());
  a = quick.lid(true, on, 200);
  CHECK(a.unpark && a.darken && a.unveil && !quick.veiled() && !quick.veilOnPanel());

  // A mode change's re-plug keeps them dark; an unplug doesn't.
  Connection replug;
  replug.lid(true, on, 0);
  replug.arrived(wide, on, 0);
  replug.worn(false, on, 100);
  CHECK(replug.dark());
  a = replug.removed(/*usb_attached=*/true, 200);
  CHECK(!a.undarken && replug.dark() && replug.holding());
  a = replug.tick(/*usb_attached=*/false, 300);
  CHECK(a.undarken && !replug.dark() && !replug.pluggedIn());
  Connection unplug;
  unplug.lid(true, on, 0);
  unplug.arrived(wide, on, 0);
  unplug.worn(false, on, 100);
  a = unplug.removed(/*usb_attached=*/false, 200);
  CHECK(a.undarken && !unplug.dark() && !unplug.pluggedIn());
  // The wear watcher saying the glasses went also clears it.
  Connection went;
  went.lid(true, on, 0);
  went.arrived(wide, on, 0);
  went.worn(false, on, 100);
  CHECK(went.gone().undarken && !went.dark());

  // Wear detection off: the glasses keep showing with the lid closed, off the head or not.
  Settings off;
  off.wear_switch = false;
  Connection plain;
  plain.lid(true, off, 0);
  plain.arrived(wide, off, 0);
  a = plain.worn(false, off, 100);
  CHECK(!a.darken && !a.park && !plain.dark());
  // Wear detection turned off while dark: the plugin says "worn" to show them again.
  Connection switched;
  switched.lid(true, on, 0);
  switched.arrived(wide, on, 0);
  switched.worn(false, on, 100);
  CHECK(switched.worn(true, off, 200).undarken);
  // Opening the lid with wear detection turned off meanwhile shows them, without a park.
  Connection opened;
  opened.lid(true, on, 0);
  opened.arrived(wide, on, 0);
  opened.worn(false, on, 100);
  a = opened.lid(false, off, 200);
  CHECK(a.undarken && !a.park && !opened.parked());

  // The kernel's lid state.
  CHECK(lidStateClosed("state:      closed\n"));
  CHECK(!lidStateClosed("state:      open\n"));
  CHECK(!lidStateClosed(""));
}

// `tapestry glasses-simulate`: a monitor taken for glasses goes through the plug's own connection,
// and nothing that needs real glasses happens.
void TestXrealSimulation() {
  using namespace omarchy::canvas::xreal;
  Settings on;
  on.wear_switch = true;
  const Settings sim = simulatedSettings(on);
  CHECK(!sim.panel_off && !sim.ultrawide && !sim.share_workspaces && !sim.veil && !sim.wear_switch);
  CHECK(sim.ultrawide_scale == on.ultrawide_scale);

  // The laptop panel itself, lit: taken for glasses, it stays on, and nothing else is started.
  Arrival a;
  a.kind = Kind::kGlasses;
  a.panel_enabled = true;
  Connection c;
  Actions act = c.arrived(a, sim, 0);
  CHECK(!act.disable_panel && !act.start_ultrawide_switch && !act.start_wear_watch && !act.veil &&
        !act.apply_ultrawide_scale && !act.begin_hold);
  CHECK(c.connected() && barStateFor(c.connected(), c.parked()) == BarState::Glasses);
  // A monitor that happens to be 3840x1080 gets no scale rule: it isn't One-family glasses.
  Arrival wide = a;
  wide.offers_ultrawide = wide.showing_ultrawide = true;
  CHECK(!scaleRuleWanted(wide, sim, false) && !Connection::wantsScale(wide, sim));
  // The wear watcher never runs for them, but were one to say "off", nothing parks.
  act = c.worn(false, sim, 100);
  CHECK(!act.park && !act.darken && !c.parked());
  // Off (or the deadline): an unplug with no USB device left, so no hold and no panel recovery.
  act = c.removed(false, 200);
  CHECK(!act.begin_hold && !act.recover_panel && !c.connected() && !c.holding());
  CHECK(barStateFor(c.connected(), c.parked()) == BarState::Laptop);
  // Real glasses after it: a fresh plug, with everything a plug does.
  Arrival real;
  real.kind = Kind::kUltrawideGlasses;
  real.panel_enabled = true;
  act = c.arrived(real, on, 300);
  CHECK(act.disable_panel && act.start_ultrawide_switch && act.start_wear_watch && act.veil);

  // The hyprctl command's arguments.
  using Verb = SimulateRequest::Verb;
  CHECK(parseSimulate("") && parseSimulate("")->verb == Verb::kStatus);
  CHECK(parseSimulate(" status") && parseSimulate(" status")->verb == Verb::kStatus);
  CHECK(parseSimulate(" off") && parseSimulate(" off")->verb == Verb::kOff);
  const auto plain = parseSimulate(" on eDP-1");
  CHECK(plain && plain->verb == Verb::kOn && plain->connector == "eDP-1" && !plain->seconds);
  const auto timed = parseSimulate("on  HDMI-A-1  1800 ");
  CHECK(timed && timed->connector == "HDMI-A-1" && timed->seconds == std::optional<int64_t>(1800));
  CHECK(parseSimulate("on Virtual-1 604800"));
  CHECK(!plain->ultrawide && !timed->ultrawide);
  const auto wide_on = parseSimulate("on HEADLESS-2 ultrawide");
  CHECK(wide_on && wide_on->connector == "HEADLESS-2" && wide_on->ultrawide && !wide_on->seconds);
  const auto wide_timed = parseSimulate("on HEADLESS-2 60 ultrawide");
  CHECK(wide_timed && wide_timed->ultrawide && wide_timed->seconds == std::optional<int64_t>(60));
  for (const char* bad : {"on", "on a;b", "on x 0", "on x 604801", "on x -5", "on x 12abc", "on x 1 2",
                          "off now", "bogus", "on $(id)", "on ultrawide", "on x ultrawide 60",
                          "on x 1 2 ultrawide"}) {
    CHECK(!parseSimulate(bad));
  }

  // Its answer.
  CHECK(simulateStatus(std::nullopt, false, 0) == "none");
  CHECK(simulateStatus(std::nullopt, true, 0) == "connected");
  CHECK(simulateStatus(Simulation{"eDP-1", std::nullopt}, false, 0) == "simulated eDP-1");
  CHECK(simulateStatus(Simulation{"eDP-1", 10'500}, false, 9'000) == "simulated eDP-1 2");
  CHECK(simulateStatus(Simulation{"eDP-1", 10'000}, false, 9'999) == "simulated eDP-1 1");
  CHECK(simulateStatus(Simulation{"eDP-1", 10'000}, false, 12'000) == "simulated eDP-1 0");
  // Off the head: a word after the rest, for simulated and real glasses alike.
  CHECK(simulateStatus(Simulation{"eDP-1", std::nullopt}, false, 0, true) == "simulated eDP-1 unworn");
  CHECK(simulateStatus(Simulation{"eDP-1", 10'500}, false, 9'000, true) == "simulated eDP-1 2 unworn");
  CHECK(simulateStatus(std::nullopt, true, 0, true) == "connected unworn");
  CHECK(simulateStatus(std::nullopt, false, 0, true) == "none");

  // The wear verbs.
  CHECK(parseSimulate("worn") && parseSimulate("worn")->verb == Verb::kWorn);
  CHECK(parseSimulate(" unworn ") && parseSimulate(" unworn ")->verb == Verb::kUnworn);
  for (const char* bad : {"worn now", "unworn Virtual-1", "wear", "on worn x"}) CHECK(!parseSimulate(bad));
}

// `tapestry glasses-simulate unworn|worn`: the wear watcher's own Connection::worn, with wear
// detection on for the simulated glasses whatever `tapestry wear` says.
void TestXrealSimulatedWear() {
  using namespace omarchy::canvas::xreal;
  Settings user;  // wear detection off, as by default
  const Settings wear = simulatedWearSettings(user);
  CHECK(wear.wear_switch && !wear.panel_off && !wear.ultrawide && !wear.share_workspaces && !wear.veil);
  Arrival a;
  a.kind = Kind::kGlasses;
  Connection c;
  c.arrived(a, simulatedSettings(user), 0);

  // Off the head, the lid open: parked, the laptop's bar (parked), no veil (nothing to settle).
  Actions act = c.worn(false, wear, 100);
  CHECK(act.park && !act.veil && !act.darken && c.parked() && c.connected());
  CHECK(barStateFor(c.connected(), c.parked()) == BarState::Parked);
  // Said again: nothing more.
  act = c.worn(false, wear, 200);
  CHECK(!act.park && !act.darken && c.parked());
  // Back on: unparked, no veil, the glasses' bar again.
  act = c.worn(true, wear, 300);
  CHECK(act.unpark && !act.veil && !c.parked() && c.connected());
  CHECK(barStateFor(c.connected(), c.parked()) == BarState::Glasses);
  // On again: nothing.
  act = c.worn(true, wear, 400);
  CHECK(!act.unpark && !act.undarken);

  // The lid closed: dark instead, the glasses' bar kept, the workspaces where they are.
  c.lid(true, wear, 500);
  act = c.worn(false, wear, 600);
  CHECK(act.darken && !act.park && c.dark() && !c.parked());
  CHECK(barStateFor(c.connected(), c.parked()) == BarState::Glasses);
  act = c.worn(true, wear, 700);
  CHECK(act.undarken && !c.dark());
  c.lid(false, wear, 800);

  // `glasses-simulate off` while off the head: an unplug while parked, then the connection ends.
  c.worn(false, wear, 900);
  act = c.gone();
  CHECK(act.forget_park && !c.parked());
  act = c.removed(false, 1000);
  CHECK(!act.begin_hold && !c.connected() && !c.pluggedIn());
  CHECK(barStateFor(c.connected(), c.parked()) == BarState::Laptop);
}

void TestXrealSavedScale() {
  using namespace omarchy::canvas::xreal;
  const std::string settings =
      "1920x1200@60\t0x0\t1.5\t0\tSharp Corporation 0x1548\n"
      "\t\t\t0\tXREAL XREAL One Pro\n"
      "3840x1080@60\tauto\t1\tXREAL XREAL One Pro 2\n";
  CHECK(savedScaleFor(settings, "Sharp Corporation 0x1548"));
  CHECK(!savedScaleFor(settings, "XREAL XREAL One Pro"));    // a line without a scale
  CHECK(savedScaleFor(settings, "XREAL XREAL One Pro 2"));   // saved before rotation was
  CHECK(!savedScaleFor(settings, "Dell U2723QE"));
  const std::string workspaces = "1\teDP-1\tSharp Corporation 0x1548\n2\tDP-3\tXREAL XREAL One Pro\n";
  CHECK(identityFor(workspaces, "DP-3") == std::optional<std::string>("XREAL XREAL One Pro"));
  CHECK(!identityFor(workspaces, "DP-4"));
}

void TestXrealPanelWatch() {
  using namespace omarchy::canvas::xreal;
  // A frame reaches the panel in time: the watch ends there, nothing to wake.
  PanelWatch w;
  CHECK(!w.watching() && !w.deadline());
  w.arm(1000);
  CHECK(w.watching() && w.deadline() == std::optional<int64_t>(1000 + kPanelFrameMs));
  CHECK(w.tick(1000 + kPanelFrameMs - 1) == PanelWatch::Verdict::kWait);
  CHECK(w.presented(1016) == std::optional<int64_t>(16));
  CHECK(!w.watching() && !w.presented(1032));
  CHECK(w.tick(1000 + kPanelFrameMs) == PanelWatch::Verdict::kWait);  // the timer firing after

  // None does (the 2026-12-03 black panel): said once, and the watch ends there. Nothing is
  // woken: turning the panel's DPMS off and on froze the desktop.
  w.arm(5000);
  CHECK(w.tick(5000 + kPanelFrameMs - 1) == PanelWatch::Verdict::kWait);
  CHECK(w.tick(5000 + kPanelFrameMs) == PanelWatch::Verdict::kNoFrame);
  CHECK(!w.watching() && !w.deadline());
  CHECK(w.tick(9000) == PanelWatch::Verdict::kWait);
  CHECK(!w.presented(9016));  // a late frame after the watch ended

  // Cancelled (the panel went off for the glasses).
  w.arm(20000);
  w.cancel();
  CHECK(!w.watching() && w.tick(30000) == PanelWatch::Verdict::kWait);
}

void TestXrealEdgeFade() {
  using namespace omarchy::canvas::xreal;
  // Ultrawide: 3840x1080 pixels. Each side's fade is a narrow band of it.
  const int band = edgeFadePixels(kEdgeFade, 1080);
  CHECK(band >= 128 && band <= 256);
  CHECK(edgeFadePixels(0.0, 1080) == 0);
  CHECK(edgeFadePixels(-1.0, 1080) == 0);
  // Black at the very edge, clear from the band in, half way at its middle.
  CHECK(edgeFadeBlack(0.0, band) == 1.0);
  CHECK(edgeFadeBlack(band, band) == 0.0);
  CHECK(edgeFadeBlack(band * 4.0, band) == 0.0);
  CHECK(std::abs(edgeFadeBlack(band / 2.0, band) - 0.5) < 1e-9);
  // It eases in: barely there just inside the band, and only darker toward the edge.
  CHECK(edgeFadeBlack(band - 1.0, band) < 0.01);
  for (int d = 1; d <= band; ++d) CHECK(edgeFadeBlack(d, band) < edgeFadeBlack(d - 1, band));
  CHECK(edgeFadeBlack(0.0, 0.0) == 0.0);

  // Rounded corners: down the middle of the side it is the same fade; at the top and bottom it
  // curves in, reaching the corner's radius along the edge, and the corner itself is black.
  const double H = 1080;
  const double r = edgeFadePixels(kEdgeFadeCorner, H);
  CHECK(r >= band && r <= H / 2);  // round enough to show through the fade
  for (const double d : {0.5, band / 4.0, band / 2.0, band - 1.0, band + r / 2})
    CHECK(std::abs(edgeFadeBlackAt(d, H / 2, H, band, r) - edgeFadeBlack(d, band)) < 1e-12);
  CHECK(edgeFadeBlackAt(band + r / 2, H / 2, H, band, r) == 0.0);
  CHECK(edgeFadeBlackAt(band + r / 2, 0.5, H, band, r) > 0.0);
  CHECK(edgeFadeBlackAt(band + r / 2, H - 0.5, H, band, r) > 0.0);
  CHECK(edgeFadeBlackAt(band + r, 0.5, H, band, r) == 0.0);
  CHECK(edgeFadeBlackAt(band / 2, 0.5, H, band, r) > edgeFadeBlack(band / 2, band));
  CHECK(edgeFadeBlackAt(0.5, 0.5, H, band, r) > 0.999);
  // Top and bottom alike, and square with no radius.
  CHECK(std::abs(edgeFadeBlackAt(band, 10.5, H, band, r) - edgeFadeBlackAt(band, H - 10.5, H, band, r)) < 1e-12);
  CHECK(edgeFadeBlackAt(band / 2, 0.5, H, band, 0) == edgeFadeBlack(band / 2, band));
}

void TestXrealEdgeFadeScale() {
  using namespace omarchy::canvas::xreal;
  // The fade follows the screen's shape: a fifth of it on standard screens, all of it ultrawide.
  CHECK(edgeFadeAspectScale(1920, 1080) == kEdgeFadeStandard);
  CHECK(edgeFadeAspectScale(1920, 1200) == kEdgeFadeStandard);
  CHECK(edgeFadeAspectScale(1200, 1920) == kEdgeFadeStandard);
  CHECK(edgeFadeAspectScale(3840, 1080) == 1.0);
  CHECK(edgeFadeAspectScale(5120, 1080) == 1.0);
  CHECK(edgeFadeAspectScale(0, 1080) == 0.0 && edgeFadeAspectScale(1920, 0) == 0.0);
  // In between it grows with the aspect ratio: 21:9 gets about half.
  const double wide = edgeFadeAspectScale(3440, 1440);
  CHECK(wide > 0.4 && wide < 0.55);
  double last = 0;
  for (double w = 1920; w <= 3840; w += 64) {
    CHECK(edgeFadeAspectScale(w, 1080) >= last);
    last = edgeFadeAspectScale(w, 1080);
  }
  // Not the scale: the same shape at any resolution fades the same share of its height.
  CHECK(edgeFadeAspectScale(1536, 864) == edgeFadeAspectScale(1920, 1080));
  // In pixels: slight on a standard screen, the full share on an ultrawide one, corners alike.
  const auto standard = edgeFadeShape(kEdgeFade, kEdgeFadeCorner, 1920, 1200);
  CHECK(standard.band == 36 && standard.corner == 36);
  const auto ultrawide = edgeFadeShape(kEdgeFade, kEdgeFadeCorner, 3840, 1080);
  CHECK(ultrawide.band == edgeFadePixels(kEdgeFade, 1080) && ultrawide.corner == edgeFadePixels(kEdgeFadeCorner, 1080));
  CHECK(ultrawide.band == 162);

  // Where the black falls to a given level, the other way round from edgeFadeBlack.
  for (const double black : {0.0, 0.1, 0.25, 0.5, 0.75, 0.9, 1.0})
    CHECK(std::abs(edgeFadeBlack(edgeFadeDepth(black, 100), 100) - black) < 1e-9);
  CHECK(edgeFadeDepth(0.5, 162) == 81.0 && edgeFadeDepth(0.0, 162) == 162.0 && edgeFadeDepth(1.0, 162) == 0.0);
  CHECK(edgeFadeDepth(0.5, 0) == 0.0);
}

// The safe area on a `W` x `H` pixel screen at `scale`, checked against the fade as drawn.
void CheckSafeArea(double W, double H, double scale, omarchy::canvas::xreal::SafeInsets want) {
  using namespace omarchy::canvas::xreal;
  const auto fade = edgeFadeShape(kEdgeFade, kEdgeFadeCorner, W, H);
  const auto safe = safeInsets(fade, scale);
  CHECK(safe == want);
  CHECK(safe.left == safe.right && safe.top == safe.bottom);
  const auto black = [&](double x, double y) { return edgeFadeBlackAt(x, y, H, fade.band, fade.corner); };
  // The sides: where the black falls to half, and the margin.
  CHECK(safe.left * scale >= edgeFadeDepth(kSafeBlack, fade.band) + kSafeMargin * scale);
  // The point of it: the fade is never darker than half inside the insets. Every pixel center
  // along the rectangle's edges (where the fade comes nearest), from the left side (the right
  // mirrors it).
  const double l = safe.left * scale, t = safe.top * scale, b = H - safe.bottom * scale;
  for (double y = t; y <= b; y += 1.0) CHECK(black(l, y) <= kSafeBlack);
  for (double x = l; x <= W / 2; x += 1.0) CHECK(black(x, t) <= kSafeBlack && black(x, b) <= kSafeBlack);
  // Past `reach`, the top and bottom are that clear right up to the edge: no top inset needed there.
  for (double x = safe.reach * scale; x <= W / 2; x += 1.0)
    CHECK(black(x, 0.5) <= kSafeBlack && black(x, H - 0.5) <= kSafeBlack);
  // And they are tight: without the margin, the side is right where the fade is half black...
  CHECK(std::abs(black(l - kSafeMargin * scale, H / 2) - kSafeBlack) < 0.02);
  // ...and nearer than keeping clear of the whole fade would be...
  CHECK(l < fade.band + kSafeMargin * scale);
  // ...and the top inset stops where the corner's darker part starts.
  if (safe.top > 0) CHECK(black(l, t - 3 * scale) > kSafeBlack);
}

void TestXrealSafeArea() {
  using namespace omarchy::canvas::xreal;
  // The numbers the docs give. A standard screen (the 1920x1200 test VM, unscaled): a slight fade,
  // so small side insets and none at the top and bottom.
  CheckSafeArea(1920, 1200, 1.0, {34, 0, 34, 0, 48});
  // One Pro glasses at 1920x1080 (not ultrawide) at 125%.
  CheckSafeArea(1920, 1080, 1.25, {29, 0, 29, 0, 39});
  // One Pro in ultrawide: 3840x1080 pixels at 125%, the full fade.
  const double W = 3840, H = 1080, scale = 1.25;
  CheckSafeArea(W, H, scale, {81, 53, 81, 53, 131});
  const auto fade = edgeFadeShape(kEdgeFade, kEdgeFadeCorner, W, H);
  const auto safe = safeInsets(fade, scale);
  // A stricter level keeps further in: with none of the fade allowed, the whole band and margin.
  CHECK(safeInsets(fade, scale, kSafeMargin, 0.0).left == std::ceil((fade.band + kSafeMargin * scale) / scale));
  CHECK(safeInsets(fade, scale, kSafeMargin, 0.0).left > safe.left);

  // Square corners need no top or bottom inset; a margin past the corner's curve neither.
  CHECK(safeInsets({fade.band, 0}, scale).top == 0.0);
  CHECK(safeInsets(fade, scale, (fade.corner + fade.band) / scale).top == 0.0);
  // No fade, no safe area: off, too narrow a screen, or no scale.
  CHECK(safeInsets(edgeFadeShape(0.0, kEdgeFadeCorner, W, H), scale) == SafeInsets{});
  CHECK(edgeFadeShape(kEdgeFade, kEdgeFadeCorner, 120, H).band == 0);
  CHECK(safeInsets(fade, 0.0) == SafeInsets{});
  CHECK(safeInsets({}, scale) == SafeInsets{});
  // The corner never rounds past half the height, as the fade draws it.
  CHECK(edgeFadeShape(kEdgeFade, 0.9, W, H).corner == 540);

  // What the shell plugins read.
  CHECK(safeAreasJson({}) == "{}");
  CHECK(safeAreasJson({{"DP-3", safe}, {"eDP-1", {}}}) ==
        R"({"DP-3":{"left":81,"top":53,"right":81,"bottom":53,"reach":131},)"
        R"("eDP-1":{"left":0,"top":0,"right":0,"bottom":0,"reach":0}})");
  CHECK(safeAreasJson({{"a\"b", {}}}).starts_with(R"({"a\"b":)"));
}

void TestXrealSharesThePanelsWorkspaces() {
  using namespace omarchy::canvas::xreal;
  const std::string state =
      "0\teDP-1\tSharp Corporation 0x1548\n1\t\tGLI GLKVM 891247\n2\t\tFALLBACK\n3\tDP-3\tNreal XREAL One Pro\n";
  const auto shared = shareBlock(state, "eDP-1", "Sharp Corporation 0x1548", "DP-3", "Nreal XREAL One Pro");
  CHECK(shared == std::optional<std::string>(
                      "0\teDP-1\tSharp Corporation 0x1548\n1\t\tGLI GLKVM 891247\n2\t\tFALLBACK\n0\tDP-3\tNreal XREAL One Pro\n"));
  // Already shared: nothing to write.
  CHECK(!shareBlock(*shared, "eDP-1", "Sharp Corporation 0x1548", "DP-3", "Nreal XREAL One Pro"));
  // The panel disabled has no connector in the file; it's found by identity. The glasses too.
  const std::string off = "0\t\tSharp Corporation 0x1548\n3\t\tNreal XREAL One Pro\n";
  CHECK(shareBlock(off, "eDP-1", "Sharp Corporation 0x1548", "DP-3", "Nreal XREAL One Pro") ==
        std::optional<std::string>("0\t\tSharp Corporation 0x1548\n0\t\tNreal XREAL One Pro\n"));
  // Glasses Omarchy hasn't listed yet are added on the panel's block.
  CHECK(shareBlock("0\teDP-1\tSharp Corporation 0x1548\n", "eDP-1", "Sharp Corporation 0x1548", "DP-3",
                   "Nreal XREAL One Pro") ==
        std::optional<std::string>("0\teDP-1\tSharp Corporation 0x1548\n0\tDP-3\tNreal XREAL One Pro\n"));
  // No panel listed (a desktop): leave the file alone.
  CHECK(!shareBlock("3\tDP-3\tNreal XREAL One Pro\n", "", "", "DP-3", "Nreal XREAL One Pro"));
  CHECK(!shareBlock("", "eDP-1", "Sharp Corporation 0x1548", "DP-3", "Nreal XREAL One Pro"));

  const std::string merged = "32\t2\tSharp Corporation 0x1548\n33\t4\tSharp Corporation 0x1548\nbad line\n0\t1\tX\n";
  const auto entries = parseMerged(merged);
  CHECK(entries.size() == 2 && entries[0].id == 32 && entries[0].origin == 2 &&
        entries[1].identity == "Sharp Corporation 0x1548");
  CHECK(formatMerged({entries[1]}) == "33\t4\tSharp Corporation 0x1548\n");
}

bool near(double a, double b) { return std::abs(a - b) < 0.01; }

// Evenly sized rows for the scrolling and settling tests: 40% of the view alone, 30% each from
// two on.
std::vector<double> rowWidths(size_t n, const row::Settings&, double view_w) {
  return std::vector<double>(n, (n == 1 ? 0.40 : 0.30) * view_w);
}

// `n` columns that size themselves (row::ColumnSize::kAuto).
std::vector<row::ColumnSizing> autoColumns(size_t n) { return std::vector<row::ColumnSizing>(n); }

void TestWorkingRowWidths() {
  const row::Settings s;
  const auto glasses = row::screenWidths(s, true, 3048);
  const auto laptop = row::screenWidths(s, false, 1256);
  CHECK(near(glasses.normal, 1219.2) && near(glasses.full, 1524) && near(glasses.view, 3048));
  CHECK(near(laptop.normal, 628) && near(laptop.full, 1256));
  CHECK(near(glasses.min, 914.4) && near(laptop.min, 628));
  CHECK(row::screenWidths(s, true, 0).view == 0);

  // A window alone is full width; two are the default width; from three on (40% each no longer
  // fit) every window is the minimum, 30%, with no limit.
  CHECK(near(row::columnWidths(autoColumns(1), glasses)[0], 1524));
  CHECK(near(row::totalWidth(row::columnWidths(autoColumns(2), glasses)), 2438.4));
  const auto three = row::columnWidths(autoColumns(3), glasses);
  CHECK(near(three[0], 914.4) && near(row::totalWidth(three), 2743.2));
  CHECK(near(row::totalWidth(row::columnWidths(autoColumns(4), glasses)), 3657.6));
  // A minimum above the default width is held to the default.
  row::Settings wide_min;
  wide_min.min_width = 0.6;
  CHECK(near(row::screenWidths(wide_min, true, 3048).min, 1219.2));
  CHECK(near(row::columnWidths(autoColumns(1), laptop)[0], 1256));
  // Two windows are a 50/50 split of the laptop, three overflow it.
  const auto two = row::columnWidths(autoColumns(2), laptop);
  CHECK(near(two[0], 628) && near(two[1], 628));
  CHECK(near(row::totalWidth(row::columnWidths(autoColumns(3), laptop)), 1884));

  // SUPER+F is full width beside others: half the glasses' view, all of the laptop's.
  std::vector<row::ColumnSizing> full{{.size = row::ColumnSize::kFull}, {}};
  CHECK(near(row::columnWidths(full, glasses)[0], 1524) && near(row::columnWidths(full, glasses)[1], 1219.2));
  CHECK(near(row::columnWidths(full, laptop)[0], 1256) && near(row::columnWidths(full, laptop)[1], 628));
  // Beside a full-width column, two more default ones no longer fit what it leaves: 30% each.
  std::vector<row::ColumnSizing> full_and_two{{.size = row::ColumnSize::kFull}, {}, {}};
  const auto f2 = row::columnWidths(full_and_two, glasses);
  CHECK(near(f2[0], 1524) && near(f2[1], 914.4) && near(f2[2], 914.4));

  // A width set by hand is a multiple of the default, so 60% of the glasses is 75% of the laptop.
  const double scale = row::customScale(0.6 * 3048, glasses);
  CHECK(near(scale, 1.5));
  std::vector<row::ColumnSizing> custom{{.size = row::ColumnSize::kCustom, .scale = scale}, {}};
  CHECK(near(row::columnWidths(custom, glasses)[0], 1828.8));
  CHECK(near(row::columnWidths(custom, laptop)[0], 942));
  // Held between kMinWidth of the view and the view, on whichever screen it is shown.
  CHECK(near(row::customScale(0, glasses) * glasses.normal, row::kMinWidth * 3048));
  std::vector<row::ColumnSizing> wide{{.size = row::ColumnSize::kCustom, .scale = 2.4}, {}};
  CHECK(near(row::columnWidths(wide, glasses)[0], 2926.08));
  CHECK(near(row::columnWidths(wide, laptop)[0], 1256));
  // A column keeping its window's fixed shape has that width, unless sized otherwise.
  std::vector<row::ColumnSizing> shaped{{.shaped = 700.0}};
  CHECK(near(row::columnWidths(shaped, laptop)[0], 700));

  // Centered while it fits, overflowing both sides evenly when it doesn't.
  const double view = 1000;
  const auto one = row::columnLefts(rowWidths(1, s, view), 0, view, 0);
  CHECK(near(one[0], 300));
  const auto four = row::columnLefts(rowWidths(4, s, view), 0, view, 0);
  CHECK(near(four[0], -100) && near(four[3], 800));
}

void TestWorkingRowScrolls() {
  const row::Settings s;
  const double view = 1000;
  // Any row scrolls. One that fits goes from one edge of the view to the other: a 400 px window
  // has 300 px either side.
  const auto w1 = rowWidths(1, s, view);
  CHECK(row::scrollable(w1, view));
  const auto b1 = row::scrollBounds(w1, view);
  CHECK(near(b1.min, -300) && near(b1.max, 300));
  CHECK(near(row::columnLefts(w1, 0, view, b1.min)[0], 600));  // against the right edge
  CHECK(near(row::columnLefts(w1, 0, view, b1.max)[0], 0));    // against the left edge
  // Two make 60%: each edge is farther than a window centered (150).
  const auto b2 = row::scrollBounds(rowWidths(2, s, view), view);
  CHECK(near(b2.min, -200) && near(b2.max, 200));
  // A window as wide as the view has nowhere to go.
  CHECK(!row::scrollable(std::vector<double>{view}, view));
  CHECK(!row::scrollable(std::vector<double>{}, view));

  // A wide row goes far enough to center its leftmost and rightmost column.
  const auto w5 = rowWidths(5, s, view);  // 1500 wide
  const auto b5 = row::scrollBounds(w5, view);
  CHECK(near(b5.min, -600) && near(b5.max, 600));
  const auto at_min = row::columnLefts(w5, 0, view, b5.min);
  CHECK(near(at_min[0] + w5[0] / 2, view / 2));
  const auto at_max = row::columnLefts(w5, 0, view, b5.max);
  CHECK(near(at_max[4] + w5[4] / 2, view / 2));
  CHECK(near(row::clampOffset(5000, w5, view), 600));

  // Settling: the nearest of a window centered or halfway between two (the line between them
  // centered). Five 300 px windows: centered at -600, -300, 0, 300, 600; between at +-450, +-150.
  CHECK(near(row::snapOffset(w5, 140, view), 150));
  CHECK(near(row::snapOffset(w5, 80, view), 150));
  CHECK(near(row::snapOffset(w5, 70, view), 0));
  CHECK(near(row::snapOffset(w5, -1000, view), -600));
  CHECK(near(row::snapOffset(w1, 200, view), 0));     // a lone window: back to the center
  CHECK(near(row::snapOffset(w1, -250, view), 0));
  const auto w2 = rowWidths(2, s, view);
  CHECK(near(row::snapOffset(w2, 50, view), 0));      // halfway: the line between them centered
  CHECK(near(row::snapOffset(w2, 120, view), 150));   // its right window centered
  CHECK(near(row::snapOffset(w2, 190, view), 150));   // never against an edge

  // A short swipe moves on to the next stop that way; a tinier one goes back.
  CHECK(near(row::snapToward(w1, -25, 0, view), 0));      // a lone window has nowhere to go
  CHECK(near(row::snapToward(w5, 30, 0, view), 150));     // halfway to the next window
  CHECK(near(row::snapToward(w5, 15, 0, view), 0));       // under 2%: back
  CHECK(near(row::snapToward(w5, 180, 150, view), 300));  // then that window centered
  CHECK(near(row::snapToward(w5, 520, 0, view), 450));    // far past: the nearest that way
  CHECK(near(row::snapToward(w5, -30, 300, view), 0));    // and back
  CHECK(near(row::snapToward(w5, 640, 600, view), 600));  // already at the end
  CHECK(near(row::snapToward(w2, 25, 0, view), 150));

  // Following focus: the least movement that shows the whole column.
  CHECK(near(row::revealOffset(w5, 2, 0, view), 0));        // already in view
  CHECK(near(row::revealOffset(w5, 4, 0, view), 250));      // right edge to the view's edge
  CHECK(near(row::revealOffset(w5, 0, 0, view), -250));     // left edge to the view's edge
  CHECK(near(row::revealOffset(w5, 4, 600, view), 600));    // already in view
  CHECK(near(row::revealOffset(w1, 0, -300, view), -300));  // a lone window stays where it is
}

void TestWorkingRowOpensWhereTheMapHadIt() {
  const row::Settings s;
  const double view = 1000;
  const std::vector<int> one{1};
  const auto w1 = rowWidths(1, s, view);
  // In the middle of the Map: centered.
  CHECK(near(row::anchoredOffset(w1, one, 0.5, view), 0));
  // Three quarters across: the window's center at 750.
  const double at = row::anchoredOffset(w1, one, 0.75, view);
  CHECK(near(row::columnLefts(w1, 0, view, at)[0] + w1[0] / 2, 750));
  // Near the right edge it stops against the edge instead of hanging off.
  CHECK(near(row::anchoredOffset(w1, one, 0.97, view), -300));
  CHECK(near(row::anchoredOffset(w1, one, -5, view), 300));
  // Two side by side, a quarter across: their average center at 250, inside the view.
  const auto w2 = rowWidths(2, s, view);
  const std::vector<int> pair{1, 1};
  const double left = row::anchoredOffset(w2, pair, 0.25, view);
  const auto lefts = row::columnLefts(w2, 0, view, left);
  CHECK(near(lefts[0], 0));  // 600 px of row centered at 250 would cross the left edge: held at it
  // A column of two weighs twice: the average leans toward it.
  const std::vector<int> stacked{2, 1};
  const double lean = row::anchoredOffset(w2, stacked, 0.5, view);
  const auto l2 = row::columnLefts(w2, 0, view, lean);
  CHECK(near((2 * (l2[0] + w2[0] / 2) + (l2[1] + w2[1] / 2)) / 3, 500));
  // A wide row keeps to its scroll limits.
  const auto w5 = rowWidths(5, s, view);
  CHECK(near(row::anchoredOffset(w5, std::vector<int>(5, 1), 1.0, view), -500));
  CHECK(near(row::anchoredOffset(w5, std::vector<int>(5, 1), 0.0, view), 500));
  CHECK(near(row::anchoredOffset(w5, std::vector<int>(5, 1), std::nan(""), view), 0));
}

// Leaving the Map the row opens on the stop nearest where the Map had the windows, never in
// between: the places a swipe settles on (row::snapStops).
void TestWorkingRowOpensOnAStop() {
  const row::Settings s;
  const double view = 1000;
  // A window alone on the glasses: three quarters across would be 250 off center; it opens centered.
  const auto w1 = rowWidths(1, s, view);
  const std::vector<int> one{1};
  CHECK(near(row::anchoredOffset(w1, one, 0.75, view), -250));
  CHECK(near(row::openingOffset(w1, one, 0.75, view, false), 0));
  CHECK(near(row::openingOffset(w1, one, 0.97, view, false), 0));
  // Two on the glasses: the left window centered, the line between them, or the right one.
  const auto w2 = rowWidths(2, s, view);
  const std::vector<int> pair{1, 1};
  CHECK(near(row::anchoredOffset(w2, pair, 0.42, view), 80));
  CHECK(near(row::openingOffset(w2, pair, 0.42, view, false), 150));
  CHECK(near(row::openingOffset(w2, pair, 0.47, view, false), 0));
  CHECK(near(row::openingOffset(w2, pair, 0.60, view, false), -150));
  // Five on the glasses: the nearest window centered or halfway between two.
  const auto w5 = rowWidths(5, s, view);
  CHECK(near(row::anchoredOffset(w5, std::vector<int>(5, 1), 0.62, view), -120));
  CHECK(near(row::openingOffset(w5, std::vector<int>(5, 1), 0.62, view, false), -150));
  // Three halves on the laptop: windows 1 and 2 side by side, or 2 and 3; nothing in between.
  const std::vector<double> halves(3, 500);
  const std::vector<int> three(3, 1);
  CHECK(near(row::anchoredOffset(halves, three, 0.6, view), -100));
  CHECK(near(row::openingOffset(halves, three, 0.6, view, true), -250));
  CHECK(near(row::openingOffset(halves, three, 0.4, view, true), 250));
}

// SUPER+J in the row, as dwindle's togglesplit: two side by side stack, two stacked go side by side.
void TestRowToggleSplit() {
  using Kind = row::SplitToggle::Kind;
  const auto is = [](row::SplitToggle t, Kind kind, size_t at) { return t.kind == kind && t.at == at; };
  // Alone: with the column to its right.
  CHECK(is(row::toggleSplit(std::vector<int>{1, 1, 1}, 1, 0, 2), Kind::kStack, 2));
  // The last column: with the one to its left.
  CHECK(is(row::toggleSplit(std::vector<int>{1, 1, 1}, 2, 0, 2), Kind::kStack, 1));
  // The right one full: the left one.
  CHECK(is(row::toggleSplit(std::vector<int>{1, 1, 2}, 1, 0, 2), Kind::kStack, 0));
  // Full on both sides, or the only column: nothing.
  CHECK(row::toggleSplit(std::vector<int>{2, 1, 2}, 1, 0, 2).kind == Kind::kNone);
  CHECK(row::toggleSplit(std::vector<int>{1}, 0, 0, 2).kind == Kind::kNone);
  // A taller max_stack lets a third window in.
  CHECK(is(row::toggleSplit(std::vector<int>{1, 2}, 0, 0, 3), Kind::kStack, 1));
  // Stacked: the top window goes left of the rest, the bottom one right of them.
  CHECK(is(row::toggleSplit(std::vector<int>{1, 2}, 1, 0, 2), Kind::kUnstack, 1));
  CHECK(is(row::toggleSplit(std::vector<int>{1, 2}, 1, 1, 2), Kind::kUnstack, 2));
  // Out of range: nothing.
  CHECK(row::toggleSplit(std::vector<int>{1, 1}, 5, 0, 2).kind == Kind::kNone);
}

void TestLoneWindowCenteredOffTheGlasses() {
  const row::Settings s;
  const auto w1 = rowWidths(1, s, 1000);
  const auto w2 = rowWidths(2, s, 1000);
  // A window alone on the laptop stays centered; on the glasses it can sit anywhere.
  CHECK(row::centeredAlone(w1, false));
  CHECK(!row::centeredAlone(w1, true));
  // Two or more scroll as before, on either screen.
  CHECK(!row::centeredAlone(w2, false));
  CHECK(!row::centeredAlone(std::span<const double>{}, false));
}

// The glasses settle on every window centered and halfway between every two; the laptop like a
// filmstrip, windows against its edges, one window on per swipe.
void TestRowSettlesOnWindowsAndBetween() {
  const auto has = [](const std::vector<double>& stops, std::vector<double> want) {
    if (stops.size() != want.size()) return false;
    for (size_t i = 0; i < want.size(); ++i)
      if (!near(stops[i], want[i])) return false;
    return true;
  };
  // Three windows at 30% of the glasses' 3048 px view.
  const std::vector<double> glasses(3, 914.4);
  CHECK(has(row::snapStops(glasses, 3048), {-914.4, -457.2, 0, 457.2, 914.4}));
  // Two windows wider than half the view, on the glasses: each centered, or halfway.
  const std::vector<double> wide{1206, 1206};
  CHECK(has(row::snapStops(wide, 1260), {-603, 0, 603}));

  // The laptop: three halves are windows 1 and 2 side by side, or 2 and 3; never one centered.
  const std::vector<double> halves(3, 630);
  CHECK(has(row::snapStops(halves, 1260, true), {-315, 315}));
  CHECK(near(row::snapToward(halves, -315 + 60, -315, 1260, true), 315));  // one swipe: one window on
  CHECK(near(row::snapToward(halves, 315 - 60, 315, 1260, true), -315));   // and back
  CHECK(has(row::snapStops(std::vector<double>(4, 630), 1260, true), {-630, 0, 630}));
  // A 50/50 split fills the laptop: nothing to swipe to.
  CHECK(row::snapStops(std::vector<double>{628, 628}, 1256, true) == std::vector<double>{0.0});
  // Two wide windows: the first against the left edge, or the second against the right.
  CHECK(has(row::snapStops(wide, 1260, true), {-576, 576}));
  // A window alone on the laptop doesn't scroll: it stays centered.
  CHECK(row::snapStops(std::vector<double>{1256}, 1256, true) == std::vector<double>{0.0});
}

void TestWorkingRowPlacesNewWindows() {
  row::Settings s;
  // Like dwindle: under a window taller than wide, beside one wider than tall.
  CHECK(row::placeNew(s, 920, 820, 1) == row::Placement::kNewColumnRight);
  CHECK(row::placeNew(s, 600, 820, 1) == row::Placement::kBelow);
  // Never more than two in a column.
  CHECK(row::placeNew(s, 600, 400, 2) == row::Placement::kNewColumnRight);
  s.max_stack = 3;
  CHECK(row::placeNew(s, 600, 820, 2) == row::Placement::kBelow);
  s.new_window = row::NewWindow::kColumn;
  CHECK(row::placeNew(s, 600, 820, 1) == row::Placement::kNewColumnRight);
  CHECK(row::parseNewWindow("column") == row::NewWindow::kColumn);
  CHECK(row::parseNewWindow("anything else") == row::NewWindow::kAspect);

  // Config values out of range come back to what the layout can do.
  row::Settings wild;
  wild.width = 7;
  wild.max_stack = 0;
  wild.scroll_fingers = 2;
  wild.full_width = std::nan("");
  wild.laptop_width = 0;
  const auto fixed = row::sanitized(wild);
  CHECK(near(fixed.width, 1.0) && fixed.max_stack == 1 && fixed.scroll_fingers == 3);
  CHECK(near(fixed.full_width, 0.50) && near(fixed.laptop_width, row::kMinWidth));
  CHECK(near(fixed.laptop_full_width, 1.0) && near(fixed.min_width, 0.30) && near(fixed.laptop_min_width, 0.50));

  const auto two = row::stackHeights(2, 0.25, 800);
  CHECK(two.size() == 2 && near(two[0], 200) && near(two[1], 600));
  CHECK(row::stackHeights(1, 0.5, 800).size() == 1);
}

void TestWorkingRowFromTheMap() {
  using row::Tree;
  // A | (B over C) | D: three columns, B and C sharing the middle one.
  const Tree root = Tree::split(
      true, 0.33, Tree::window(0),
      Tree::split(true, 0.5, Tree::split(false, 0.4, Tree::window(1), Tree::window(2)), Tree::window(3)));
  const auto cols = row::columnsFromTree(root, 2);
  CHECK(cols.size() == 3);
  CHECK(cols.size() == 3 && cols[0].windows == std::vector<int>{0});
  CHECK(cols.size() == 3 && cols[1].windows == (std::vector<int>{1, 2}) && near(cols[1].split, 0.4));
  CHECK(cols.size() == 3 && cols[2].windows == std::vector<int>{3});

  // Three stacked: two in a column, the third in the next.
  const Tree three = Tree::split(false, 0.33, Tree::window(0),
                                 Tree::split(false, 0.5, Tree::window(1), Tree::window(2)));
  const auto split = row::columnsFromTree(three, 2);
  CHECK(split.size() == 2 && split[0].windows.size() == 2 && split[1].windows == std::vector<int>{2});

  // And back, for dwindle on the laptop: the same order, shares from the widths.
  const std::vector<double> widths{300, 300, 300};
  const Tree back = row::treeFromColumns(cols, widths);
  const auto again = row::columnsFromTree(back, 2);
  CHECK(again.size() == 3);
  CHECK(again.size() == 3 && again[1].windows == (std::vector<int>{1, 2}));
  CHECK(back.across && near(back.ratio, 1.0 / 3.0));

  // Dwindle's boxes: A left, B over C on the right.
  const auto from_boxes = row::columnsFromBoxes(
      {{0, 0, 0, 500, 800}, {2, 500, 400, 500, 400}, {1, 500, 0, 500, 400}}, 2);
  CHECK(from_boxes.size() == 2);
  CHECK(from_boxes.size() == 2 && from_boxes[1].windows == (std::vector<int>{1, 2}));
  // A third window in the same column goes to the next one.
  const auto crowded = row::columnsFromBoxes(
      {{0, 0, 0, 500, 300}, {1, 0, 300, 500, 300}, {2, 0, 600, 500, 300}}, 2);
  CHECK(crowded.size() == 2);
}

// The per-day glasses time file: durations, adding time, and reading back what was written.
void TestGlassesTimeLog() {
  namespace gt = omarchy::canvas::glasses_time;
  CHECK(gt::formatDuration(0) == "0:00:00");
  CHECK(gt::formatDuration(3 * 3600000 + 12 * 60000 + 5999) == "3:12:05");
  CHECK(gt::formatDuration(30 * 3600000LL) == "30:00:00");
  CHECK(gt::parseDuration("3:12:05") == 11525000);
  CHECK(gt::parseDuration("0:00:00") == 0);
  CHECK(!gt::parseDuration("3:60:00"));
  CHECK(!gt::parseDuration("12:05"));
  CHECK(!gt::parseDuration("a:00:00"));
  CHECK(!gt::parseDuration(""));

  gt::Days days;
  gt::add(days, "2026-11-30", 5000, /*connected=*/true, /*in_use=*/true);
  gt::add(days, "2026-11-30", 5000, true, false);
  gt::add(days, "2026-11-30", 5000, false, false);  // unplugged: not counted
  gt::add(days, "2026-12-01", 60000, true, true);
  CHECK(days.size() == 2);
  CHECK((days["2026-11-30"] == gt::DayTotals{10000, 5000}));
  CHECK((days["2026-12-01"] == gt::DayTotals{60000, 60000}));

  const auto text = gt::format(days);
  CHECK(text.starts_with("# XREAL glasses time per day"));
  CHECK(text.find("date\tconnected\tin_use\n2026-11-30\t0:00:10\t0:00:05\n2026-12-01\t0:01:00\t0:01:00\n") !=
        std::string::npos);
  CHECK(gt::parse(text) == days);
  // Hand edits survive: CRLF endings, junk lines and a day written twice (added together).
  const auto edited = gt::parse("junk\n2026-11-30\t1:00:00\t0:30:00\r\nbad\tline\there\n"
                                "2026-11-30\t0:00:30\t0:00:30\n");
  CHECK(edited.size() == 1);
  CHECK((edited.at("2026-11-30") == gt::DayTotals{3630000, 1830000}));
}

void TestSwipeAxis() {
  namespace row = omarchy::canvas::row;
  using row::SwipeAxis;
  CHECK(row::swipeAxis(3, 2, 5) == SwipeAxis::kUndecided);
  CHECK(row::swipeAxis(12, 1, 5) == SwipeAxis::kSideways);
  CHECK(row::swipeAxis(-12, 3, 5) == SwipeAxis::kSideways);
  // A swipe down that starts askew is not a scroll of the row.
  CHECK(row::swipeAxis(6, 4, 5) == SwipeAxis::kOther);
  CHECK(row::swipeAxis(5, 5, 5) == SwipeAxis::kOther);
  CHECK(row::swipeAxis(1, 9, 5) == SwipeAxis::kOther);
}

void TestRowEverywhereKeepsWidths() {
  namespace row = omarchy::canvas::row;
  row::Settings s;
  CHECK(row::wantedOn(s, true) && row::wantedOn(s, false));
  s.laptop = false;
  CHECK(row::wantedOn(s, true) && !row::wantedOn(s, false));
  s.enabled = false;
  CHECK(!row::wantedOn(s, true) && !row::wantedOn(s, false));

  // Two windows from the glasses keep their sizing, not their pixels: 40% each there, a 50/50
  // split of the laptop.
  const row::Settings d;
  const auto on_glasses = row::columnWidths(autoColumns(2), row::screenWidths(d, true, 3048));
  const auto on_laptop = row::columnWidths(autoColumns(2), row::screenWidths(d, false, 1256));
  CHECK(near(on_glasses[0], 1219.2) && near(on_laptop[0], 628) && near(on_laptop[1], 628));
  // The four widths are settings.
  row::Settings narrow;
  narrow.width = 0.30;
  narrow.laptop_full_width = 0.80;
  CHECK(near(row::columnWidths(autoColumns(2), row::screenWidths(narrow, true, 3000))[0], 900));
  CHECK(near(row::columnWidths(autoColumns(1), row::screenWidths(narrow, false, 1000))[0], 800));
}

void TestIslandReportsAndCut() {
  using omarchy::canvas::island::Edge;
  using omarchy::canvas::island::cutStrip;
  using omarchy::canvas::island::parseReport;

  const auto start = parseReport(" DP-3 start 1310");
  CHECK(start && start->monitor == "DP-3" && start->edge == Edge::kStart && start->x == 1310.0);
  const auto end = parseReport("DP-3 end 1873.5");
  CHECK(end && end->edge == Edge::kEnd && end->x == 1873.5);
  const auto gone = parseReport("DP-3 end none");
  CHECK(gone && gone->edge == Edge::kEnd && !gone->x);
  CHECK(!parseReport(""));
  CHECK(!parseReport("DP-3 start"));
  CHECK(!parseReport("DP-3 middle 10"));
  CHECK(!parseReport("DP-3 start 10px"));
  CHECK(!parseReport("DP-3 start nan"));
  CHECK(!parseReport("DP-3 start 10 extra"));

  // The bar across a 3072-wide screen, 26 tall; the island from 1310 to 1873.
  const holodesk::canvas::Bounds strip{0, 0, 3072, 26};
  const auto cut = cutStrip(strip, 1310, 1873);
  CHECK(cut.has_value());
  if (cut) {
    CHECK((cut->left_ground == holodesk::canvas::Bounds{0, 0, 1310, 26}));
    CHECK((cut->right_ground == holodesk::canvas::Bounds{1873, 0, 1199, 26}));
    // Round ends: a cap as wide as half the bar's height inside each end of the island.
    CHECK((cut->left_cap == holodesk::canvas::Bounds{1310, 0, 13, 26}));
    CHECK((cut->right_cap == holodesk::canvas::Bounds{1860, 0, 13, 26}));
  }
  // Ends past the bar are held to it; an island too narrow to round off leaves the bar alone.
  const auto wide = cutStrip(strip, -40, 4000);
  CHECK(wide && wide->left_ground.width == 0.0 && wide->right_ground.width == 0.0);
  CHECK(!cutStrip(strip, 1000, 1020));
  CHECK(!cutStrip(strip, 1500, 1400));
  CHECK(!cutStrip({0, 0, 3072, 0}, 10, 500));
  // A bar not at the screen's left edge: ends are from the bar's own left.
  const auto offset = cutStrip({100, 838, 2000, 26}, 50, 300);
  CHECK(offset && offset->left_ground.x == 100.0 && offset->left_ground.width == 50.0 &&
        offset->right_ground.x == 400.0 && offset->left_cap.y == 838.0);
}

// Hyprland hooks are optional (off x86_64 none install): what each missing one switches off, the
// state file `tapestry status` reads, and the simulation switch.
void TestHookStatus() {
  using namespace omarchy::canvas::hooks;
  using V = std::vector<std::string_view>;

  // Every hook in: nothing off, no file, no notification.
  HookStatus all;
  for (const auto& spec : kHooks) all.markInstalled(spec.id);
  CHECK(all.allInstalled());
  CHECK(all.disabledFeatures().empty() && all.missingHooks().empty());
  for (const auto& f : kFeatures) CHECK(all.available(f.id));
  CHECK(all.installed("renderWindow") && all.installed(Hook::kRenderLayer));
  CHECK(!all.installed("noSuchHook"));
  CHECK(stateFileContents(all).empty() && loadNotification(all).empty());

  // None in (aarch64): every feature off, in status order.
  HookStatus none;
  none.setReason(failureReason(/*x86_64=*/false, /*simulated=*/false));
  CHECK(none.reason() == Reason::kUnsupportedCpu);
  CHECK(!none.installed("renderWindow") && !none.installed(Hook::kSetPositionGlobal));
  CHECK((none.disabledFeatures() == V{"Map", "glasses island", "aspect lock in fullscreen",
                                      "rounded corners", "monitor hotplug crash guard",
                                      "agent dialogs parented late",
                                      "no floating windows on a tapestry"}));
  CHECK(none.missingHooks().size() == kHookCount);
  CHECK(stateFileContents(none) ==
        "# Written by the tapestry plugin at load: features off because Hyprland function "
        "hooks didn't install.\n"
        "reason=no hooks on this CPU\n"
        "features=Map, glasses island, aspect lock in fullscreen, rounded corners, monitor hotplug "
        "crash guard, agent dialogs parented late, "
        "no floating windows on a tapestry\n"
        "hooks=renderWindow damageSurface damageWindow recheckSolitary invalidateMonitorGeometries "
        "setPositionGlobal renderLayer setNewParent changeFloatingMode commitWindow\n");
  const auto note = loadNotification(none);
  CHECK(note.find("Hyprland can't install function hooks on this CPU") != std::string::npos);
  CHECK(note.find("Map, glasses island") != std::string::npos);

  // The Map needs all four of its hooks; the other features need only their own.
  HookStatus some;
  for (const auto& spec : kHooks) {
    if (spec.id != Hook::kDamageWindow) some.markInstalled(spec.id);
  }
  CHECK(!some.available(Feature::kMap));
  CHECK(some.available(Feature::kRoundedCorners) && some.available(Feature::kGlassesIsland) &&
        some.available(Feature::kAspectLockFullscreen) && some.available(Feature::kHotplugCrashGuard) &&
        some.available(Feature::kAgentLateDialogs) && some.available(Feature::kTiledOnly));
  CHECK((some.disabledFeatures() == V{"Map"}) && (some.missingHooks() == V{"damageWindow"}));
  HookStatus noLayer;
  for (const auto& spec : kHooks) {
    if (spec.id != Hook::kRenderLayer) noLayer.markInstalled(spec.id);
  }
  CHECK((noLayer.disabledFeatures() == V{"glasses island"}));
  HookStatus noRender;
  for (const auto& spec : kHooks) {
    if (spec.id != Hook::kRenderWindow) noRender.markInstalled(spec.id);
  }
  CHECK((noRender.disabledFeatures() == V{"Map", "rounded corners"}));
  HookStatus noParent;
  for (const auto& spec : kHooks) {
    if (spec.id != Hook::kSetNewParent) noParent.markInstalled(spec.id);
  }
  // A tapestry tiles a rule-floated window only when it can float it again once its parent comes.
  CHECK((noParent.disabledFeatures() ==
         V{"agent dialogs parented late", "no floating windows on a tapestry"}) &&
        (noParent.missingHooks() == V{"setNewParent"}));
  HookStatus noToggle;
  for (const auto& spec : kHooks) {
    if (spec.id != Hook::kChangeFloatingMode) noToggle.markInstalled(spec.id);
  }
  CHECK((noToggle.disabledFeatures() == V{"no floating windows on a tapestry"}) &&
        (noToggle.missingHooks() == V{"changeFloatingMode"}));
  HookStatus noCommit;
  for (const auto& spec : kHooks) {
    if (spec.id != Hook::kCommitWindow) noCommit.markInstalled(spec.id);
  }
  CHECK((noCommit.disabledFeatures() == V{"no floating windows on a tapestry"}));

  // reset() forgets an earlier load.
  all.setReason(Reason::kRefused);
  all.reset();
  CHECK(!all.installed(Hook::kRenderWindow) && all.reason() == Reason::kNone);

  // Why: the simulation wins, then the CPU.
  CHECK(failureReason(true, true) == Reason::kSimulated);
  CHECK(failureReason(false, true) == Reason::kSimulated);
  CHECK(failureReason(true, false) == Reason::kRefused);
  CHECK(reasonShort(Reason::kUnsupportedCpu) == "no hooks on this CPU");
  CHECK(reasonShort(Reason::kNone).empty());

  // OMARCHY_CANVAS_SIMULATE_NO_HOOKS: on when set to anything but empty or 0.
  CHECK(!simulateNoHooks(nullptr) && !simulateNoHooks("") && !simulateNoHooks("0"));
  CHECK(simulateNoHooks("1") && simulateNoHooks("yes"));

  // The overloaded setPositionGlobal is picked by its argument list.
  CHECK(kHooks[static_cast<std::size_t>(Hook::kSetPositionGlobal)].args == "Layout::STargetBox const&");
}

// A marquee can start on a Map window's content, and it picks every window it touches as drawn,
// even just the bottom edge of one, which sits below the card's world bounds under its title bar.
void TestMapMarqueeFromContentPicksAnyOverlap() {
  for (int graze_case = 0; graze_case < 2; ++graze_case) {
    WorkspaceCanvasManager mgr;
    const Bounds area{0, 30, 3072, 834};
    auto* ws = &mgr.ensureState(1, area);
    CHECK(ws->admitWindow(1, true, 10));
    CHECK(ws->admitWindow(2, true, 20));
    CHECK(ws->admitWindow(3, false, 30));
    auto& engine = ws->engine();
    engine.SetViewport(area, 40);
    std::map<Id, NativeWindowConstraint> sizes;
    for (auto [id, w, h] : {std::tuple<Id, double, double>{1, 902, 814}, {2, 902, 814}, {3, 1256, 750}}) {
      CHECK(engine.TrackNativeWindow(id));
      NativeWindowConstraint c;
      c.geometry.available = true;
      c.geometry.extent = {w, h};
      c.logical_to_world = 1.3;
      sizes.emplace(id, c);
    }
    CHECK(engine.PublishNativeGeometry({1, 1}, sizes, 1.0));
    ws->setMapOpen(true);
    double now = 3000;
    engine.Tick(now);
    const auto shown = [&](WindowId w) {
      for (const auto& c : engine.Project(now).cards)
        if (c.window == w) return c;
      return holodesk::canvas::PresentedCard{};
    };
    const auto picked = [&] {
      std::set<WindowId> out;
      for (const auto& c : engine.Project(now).cards)
        if (c.selected) out.insert(c.window);
      return out;
    };
    if (graze_case == 0) {
      // Pressed on window 1's content and dragged: a marquee, not an open on release.
      const auto body = shown(1).hits.content;
      CHECK(body.width > 0);
      const Point start{body.x + body.width / 2, body.y + body.height / 2};
      CHECK(engine.PointerDown(start, 1, 1, now));
      engine.PointerMove({start.x + 40, start.y + 30}, now += 16);
      CHECK(engine.Project(now).selection_box.has_value());
      CHECK(picked() == std::set<WindowId>({1}));
      engine.PointerUp({start.x + 40, start.y + 30}, 1, now += 16);
      continue;
    }
    // Grazing a window's bottom edge by 2 px, from the empty canvas below it, picks it.
    for (WindowId w : {1, 2, 3}) {
      const auto c = shown(w);
      CHECK(c.bounds.height > 0);
      const Point below{c.bounds.x + c.bounds.width / 2, c.bounds.bottom() + 8};
      const Point graze{below.x + 60, c.bounds.bottom() - 2};
      CHECK(engine.PointerDown(below, 1, 1, now));
      engine.PointerMove(graze, now += 16);
      CHECK(picked() == std::set<WindowId>({w}));
      engine.Cancel(now += 16);
    }
  }
}

// A dragged Map card floats over the others, which stay put until it is released; then they move
// clear, and every card is 24 px from the next on screen, with the plugin's own policy and native
// windows.
void TestMapDragKeepsTheGap() {
  WorkspaceCanvasManager mgr;
  const Bounds area{0, 30, 3072, 834};
  auto* ws = &mgr.ensureState(1, area);
  CHECK(ws->admitWindow(1, true, 10));
  CHECK(ws->admitWindow(2, true, 20));
  CHECK(ws->admitWindow(3, false, 30));
  auto& engine = ws->engine();
  engine.SetViewport(area, 40);
  std::map<Id, NativeWindowConstraint> sizes;
  for (auto [id, w, h] : {std::tuple<Id, double, double>{1, 902, 814}, {2, 902, 814}, {3, 1256, 750}}) {
    CHECK(engine.TrackNativeWindow(id));
    NativeWindowConstraint c;
    c.geometry.available = true;
    c.geometry.extent = {w, h};
    c.logical_to_world = 1.3;
    sizes.emplace(id, c);
  }
  CHECK(engine.PublishNativeGeometry({1, 1}, sizes, 1.0));
  ws->setMapOpen(true);
  double now = 1000;
  auto shown = [&] {
    engine.Tick(now);
    return engine.Project(now).cards;
  };
  double worst = 1e9;
  auto measure = [&] {
    const auto cards = shown();
    for (size_t i = 0; i < cards.size(); ++i)
      for (size_t j = i + 1; j < cards.size(); ++j) {
        const auto a = cards[i].bounds, b = cards[j].bounds;
        const double gx = std::max(b.x - a.right(), a.x - b.right());
        const double gy = std::max(b.y - a.bottom(), a.y - b.bottom());
        worst = std::min(worst, std::max(gx, gy));
      }
  };
  now += 2000;
  measure();
  CHECK(worst >= 24 - 0.01);
  const auto card = [&](WindowId w) {
    for (const auto& c : shown())
      if (c.window == w) return c;
    return holodesk::canvas::PresentedCard{};
  };
  const auto from = card(2).hits.title, onto = card(1).bounds;
  const Point start{from.x + 20, from.y + from.height / 2};
  const Point end{onto.x + onto.width / 2, onto.y + onto.height / 2};
  const auto world = [&](WindowId w) { return WindowCard(engine.layout(), w)->bounds; };
  const auto under = world(1);
  CHECK(engine.PointerDown(start, 1, 1, now));
  for (int step = 1; step <= 30; ++step) {
    now += 16;
    const double t = step / 30.0;
    engine.PointerMove({start.x + (end.x - start.x) * t, start.y + (end.y - start.y) * t}, now);
  }
  // Held over the other card: it floats there, and the other hasn't moved.
  CHECK(Intersects(card(2).bounds, card(1).bounds));
  CHECK(world(1) == under);
  engine.PointerUp(end, 1, now += 16);
  now += 2000;
  worst = 1e9;
  measure();
  std::printf("map drag: settled %.2f px\n", worst);
  CHECK(worst >= 24 - 0.01);
  CHECK(world(1) != under);  // moved clear on release

  // Down onto another card from above: the title bars count, the gap holds.
  now += 2000;
  const auto top = card(1).hits.title, below = card(3).bounds;
  const Point s2{top.x + 20, top.y + top.height / 2};
  const Point e2{below.x + 40, below.y + below.height / 2};
  CHECK(engine.PointerDown(s2, 1, 1, now));
  for (int step = 1; step <= 30; ++step) {
    now += 16;
    const double t = step / 30.0;
    engine.PointerMove({s2.x + (e2.x - s2.x) * t, s2.y + (e2.y - s2.y) * t}, now);
  }
  engine.PointerUp(e2, 1, now += 16);
  now += 2000;
  worst = 1e9;
  measure();
  std::printf("map drag: dropped down onto another, settled %.2f px\n", worst);
  CHECK(worst >= 24 - 0.01);
}

// Pushed against each other, two cards settle the same 24 px apart whichever way they meet,
// whatever their windows' shapes: the title bar has its own room below each card.
void TestMapPushedGapsAreEven() {
  // B dragged so its top-left lands at `place(A, B)`; returns the gap they settle at.
  auto pushed = [](auto place) {
    WorkspaceCanvasManager mgr;
    const Bounds area{0, 26, 1280, 774};
    auto* ws = &mgr.ensureState(1, area);
    CHECK(ws->admitWindow(1, true, 10));
    CHECK(ws->admitWindow(2, true, 20));
    auto& engine = ws->engine();
    engine.SetViewport(area, 40);
    std::map<Id, NativeWindowConstraint> sizes;
    for (auto [id, w, h] : {std::tuple<Id, double, double>{1, 901, 562}, {2, 621, 750}}) {
      CHECK(engine.TrackNativeWindow(id));
      NativeWindowConstraint c;
      c.geometry.available = true;
      c.geometry.extent = {w, h};
      c.logical_to_world = 1.3;
      sizes.emplace(id, c);
    }
    CHECK(engine.PublishNativeGeometry({1, 1}, sizes, 1.0));
    ws->setMapOpen(true);
    double now = 3000;
    auto card = [&](WindowId w) {
      engine.Tick(now);
      for (const auto& c : engine.Project(now).cards)
        if (c.window == w) return c;
      return holodesk::canvas::PresentedCard{};
    };
    const auto a = card(1).bounds;
    const auto b = card(2);
    const auto t = b.hits.title;
    const Point s{t.x + 20, t.y + t.height / 2};
    const Point corner = place(a, b.bounds);
    const Point e{corner.x + (s.x - b.bounds.x), corner.y + (s.y - b.bounds.y)};
    CHECK(engine.PointerDown(s, 1, 1, now));
    for (int step = 1; step <= 30; ++step) {
      now += 16;
      const double k = step / 30.0;
      engine.PointerMove({s.x + (e.x - s.x) * k, s.y + (e.y - s.y) * k}, now);
    }
    engine.PointerUp(e, 1, now += 16);
    now += 2000;
    const auto a2 = card(1).bounds, b2 = card(2).bounds;
    return std::max(std::max(b2.x - a2.right(), a2.x - b2.right()),
                    std::max(b2.y - a2.bottom(), a2.y - b2.bottom()));
  };
  for (double into : {0.0, 20.0, 60.0}) {
    const double below = pushed([&](Bounds a, Bounds) { return Point{a.x + 20, a.bottom() - into}; });
    const double beside = pushed([&](Bounds a, Bounds) { return Point{a.right() - into, a.y + 10}; });
    std::printf("map push %.0f px in: from below %.2f px, from the side %.2f px\n", into, below, beside);
    CHECK(below >= 24 - 0.01 && below <= 25.5);
    CHECK(beside >= 24 - 0.01 && beside <= 25.5);
  }
}

// The recorded case: dragging the top of two stacked cards down past the other. On release, pushing
// that one down below it (and at the Map's bottom, off to the side) would move it far; it goes above
// the dropped card instead, near where it was, the shorter move.
void TestMapPushFlipsToTheNearSide() {
  WorkspaceCanvasManager mgr;
  const Bounds area{0, 26, 1280, 774};
  auto* ws = &mgr.ensureState(1, area);
  CHECK(ws->admitWindow(1, true, 10));
  CHECK(ws->admitWindow(2, true, 20));
  auto& engine = ws->engine();
  engine.SetViewport(area, 40);
  std::map<Id, NativeWindowConstraint> sizes;
  for (Id id : {Id{1}, Id{2}}) {
    CHECK(engine.TrackNativeWindow(id));
    NativeWindowConstraint c;
    c.geometry.available = true;
    c.geometry.extent = {621, 368};
    c.logical_to_world = 1.3;
    sizes.emplace(id, c);
  }
  CHECK(engine.PublishNativeGeometry({1, 1}, sizes, 1.0));
  // A above B, one Map gap (and title room) apart, in the band's upper half.
  auto stacked = engine.layout();
  for (auto& c : stacked.cards) {
    c.bounds.x = 2000;
    c.bounds.y = Top(c) == 1 ? 400 : 400 + c.bounds.height + MapTitleReserve() + 20;
  }
  CHECK(engine.ObserveLayout(stacked, 100, MotionReason::kSnap));
  ws->setMapOpen(true);
  double now = 3000;
  auto card = [&](WindowId w) {
    engine.Tick(now);
    for (const auto& c : engine.Project(now).cards)
      if (c.window == w) return c;
    return holodesk::canvas::PresentedCard{};
  };
  const auto world = [&](WindowId w) { return WindowCard(engine.layout(), w)->bounds; };
  const auto b_home = world(2);
  // Drag A straight down until its top is past B's middle.
  const auto a = card(1), b = card(2);
  const Point s{a.hits.title.x + 20, a.hits.title.y + a.hits.title.height / 2};
  const double down = (b.bounds.y + b.bounds.height * 0.75) - a.bounds.y;
  CHECK(engine.PointerDown(s, 1, 1, now));
  for (int step = 1; step <= 30; ++step) {
    now += 16;
    engine.PointerMove({s.x, s.y + down * step / 30.0}, now);
  }
  CHECK(world(2) == b_home);  // nothing moves while the drag floats
  engine.PointerUp({s.x, s.y + down}, 1, now += 16);
  now += 2000;
  const auto a_end = world(1), b_end = world(2);
  std::printf("map flip: B from %.0f,%.0f to %.0f,%.0f (A at %.0f)\n", b_home.x, b_home.y, b_end.x,
              b_end.y, a_end.y);
  CHECK(b_end.bottom() <= a_end.y);           // and after the drop
  CHECK(std::abs(b_end.x - b_home.x) < 1);    // not off to the side
  CHECK(std::abs(b_end.y - b_home.y) < b_home.height);  // near home
}

// The bar follows the glasses through plug, park (off the head), unpark and unplug, as the
// connection sees them: parked glasses' output goes, so they count as not connected while parked,
// and still get `bar laptop parked`, not the unplug's `bar laptop`.
void TestBarStateFollowsTheGlasses() {
  using namespace omarchy::canvas::xreal;
  const Settings s = wearOn();
  Arrival a;
  a.kind = Kind::kUltrawideGlasses;
  a.offers_ultrawide = a.showing_ultrawide = true;
  a.scale = 1.25;
  Connection c;
  std::optional<BarState> applied;
  std::vector<std::string> spawned;
  const auto bar = [&] {
    const BarState state = barStateFor(c.connected(), c.parked());
    if (applied == state) return;
    applied = state;
    std::string joined;
    for (const auto& arg : barCommandFor(state)) joined += (joined.empty() ? "" : " ") + arg;
    spawned.push_back(joined);
  };
  int64_t now = 0;
  bar();                                  // no glasses
  c.arrived(a, s, now += 100);            // plugged in
  bar();
  c.worn(false, s, now += 100);           // off the head: parked
  bar();
  c.removed(/*usb_attached=*/true, now += 100);  // their output off
  CHECK(!c.connected() && c.parked());
  bar();
  c.worn(true, s, now += 100);            // back on
  c.arrived(a, s, now += 100);            // their output back
  bar();
  c.worn(false, s, now += 100);           // off again
  c.removed(true, now += 100);
  bar();
  c.gone();                               // unplugged while parked
  bar();
  CHECK((spawned == std::vector<std::string>{
      "tapestry bar laptop", "tapestry bar glasses", "tapestry bar laptop parked",
      "tapestry bar glasses", "tapestry bar laptop parked", "tapestry bar laptop"}));
  CHECK(barStateFor(false, true) == BarState::Parked);
  CHECK(barStateFor(false, false) == BarState::Laptop);
}

// The ultrawide scale as a monitor rule on every config pass: for ultrawide glasses showing
// 3840x1080, unless Omarchy's monitor panel saved a scale for them or they are parked.
void TestGlassesScaleRule() {
  using namespace omarchy::canvas::xreal;
  Settings s;
  Arrival a;
  a.kind = Kind::kUltrawideGlasses;
  a.showing_ultrawide = true;
  a.scale = 1.25;
  CHECK(scaleRuleWanted(a, s, false));
  CHECK(!scaleRuleWanted(a, s, true));    // parked: their output is off
  Arrival regular = a;
  regular.showing_ultrawide = false;      // still in their regular mode
  CHECK(!scaleRuleWanted(regular, s, false));
  Arrival saved = a;
  saved.scale_saved = true;               // the monitor panel's scale wins
  CHECK(!scaleRuleWanted(saved, s, false));
  Arrival other = a;
  other.kind = Kind::kNone;
  CHECK(!scaleRuleWanted(other, s, false));
  Settings unscaled = s;
  unscaled.ultrawide_scale = 0;
  CHECK(!scaleRuleWanted(a, unscaled, false));
}

void TestAgentCommandParsing() {
  using namespace omarchy::canvas::agent;
  using APoint = omarchy::canvas::agent::Point;
  // Addresses as hyprctl prints them, with or without 0x, and with an `address:` prefix.
  CHECK(parseAddress("0x55d0c3a1b2c0") == Address{0x55d0c3a1b2c0});
  CHECK(parseAddress("55d0c3a1b2c0") == Address{0x55d0c3a1b2c0});
  CHECK(parseAddress("address:0x55d0c3a1b2c0") == Address{0x55d0c3a1b2c0});
  CHECK(!parseAddress("0x"));
  CHECK(!parseAddress("0x0"));
  CHECK(!parseAddress("0x55zz"));
  CHECK(!parseAddress("pid:123"));

  // Every verb that claims names its agent: one word, a validAgentName.
  auto c = parseCommand(" claim 0xabc nyc-flights \n");
  CHECK(c && c->verb == Verb::kClaim && c->address == 0xabc && c->agent == "nyc-flights");
  c = parseCommand("claim address:0xabc helper.1_b");
  CHECK(c && c->verb == Verb::kClaim && c->address == 0xabc && c->agent == "helper.1_b");
  c = parseCommand("claim 0xabc " + std::string(kMaxAgentName, 'a'));
  CHECK(c && c->agent.size() == kMaxAgentName);
  CHECK(!parseCommand("claim 0xabc"));  // no name: the usage, never an unnamed claim
  CHECK(!parseCommand("claim 0xabc " + std::string(kMaxAgentName + 1, 'a')));
  CHECK(!parseCommand("claim 0xabc claude code"));
  CHECK(!parseCommand("claim 0xabc -codex"));
  CHECK(!parseCommand("claim 0xabc .hidden"));
  CHECK(!parseCommand("claim 0xabc caf\xc3\xa9"));
  CHECK(!parseCommand("claim 0xabc a/b"));
  CHECK(validAgentName("a") && validAgentName("9-x.y_z") && !validAgentName("") && !validAgentName("_x"));
  c = parseCommand("release 0xabc");
  CHECK(c && c->verb == Verb::kRelease && c->address == 0xabc);
  CHECK(!parseCommand("release 0xabc extra"));
  c = parseCommand("mark 0xabc claude");
  CHECK(c && c->verb == Verb::kMark && c->agent == "claude" && !c->point);
  c = parseCommand("mark 0xabc claude 12.5 -3");
  CHECK(c && c->verb == Verb::kMark && c->agent == "claude" && (c->point == APoint{12.5, -3}));
  CHECK(!parseCommand("mark 0xabc"));
  CHECK(!parseCommand("mark 0xabc 12.5 -3"));  // a point where the name goes: "-3" isn't one
  CHECK(!parseCommand("mark 0xabc claude 12"));
  CHECK(!parseCommand("mark 0xabc claude 12 y"));
  CHECK(!parseCommand("mark 0xabc claude 1 2 3"));
  c = parseCommand("claim-pid 4242 claude");
  CHECK(c && c->verb == Verb::kClaimPid && c->pid == 4242 && c->agent == "claude" && !c->workspace);
  // With the agent's home workspace, where the process's next window goes.
  c = parseCommand("claim-pid 4242 claude 3");
  CHECK(c && c->verb == Verb::kClaimPid && c->pid == 4242 && c->agent == "claude" && c->workspace == 3);
  CHECK(!parseCommand("claim-pid 4242"));
  CHECK(!parseCommand("claim-pid 4242 claude 0"));
  CHECK(!parseCommand("claim-pid 4242 claude -1"));
  CHECK(!parseCommand("claim-pid 4242 claude three"));
  CHECK(!parseCommand("claim-pid 4242 claude 3 4"));
  // `hold` is gone: every claim lapses for being idle (the window an agent opened too).
  CHECK(!parseCommand("hold 0xabc"));
  CHECK(!parseCommand("hold 0xabc claude"));
  // cards and place.
  c = parseCommand("cards 3");
  CHECK(c && c->verb == Verb::kCards && c->workspace == 3);
  CHECK(!parseCommand("cards"));
  CHECK(!parseCommand("cards 0"));
  CHECK(!parseCommand("cards 3 4"));
  c = parseCommand("place 0xabc -1200.5 300");
  CHECK(c && c->verb == Verb::kPlace && c->address == 0xabc && (c->point == APoint{-1200.5, 300}));
  CHECK(!parseCommand("place 0xabc 1"));
  CHECK(!parseCommand("place 0xabc 1 y"));
  CHECK(!parseCommand("place nowindow 1 2"));
  CHECK(!parseCommand("place 0xabc 1 2 3"));
  // present and stow.
  c = parseCommand("present 0xabc");
  CHECK(c && c->verb == Verb::kPresent && c->address == 0xabc && !c->beside && !c->focus);
  c = parseCommand("present 0xabc beside 0xdef focus");
  CHECK(c && c->verb == Verb::kPresent && c->beside == 0xdef && c->focus);
  c = parseCommand("present 0xabc focus beside 0xdef");
  CHECK(c && c->beside == 0xdef && c->focus);
  CHECK(!parseCommand("present 0xabc beside"));
  CHECK(!parseCommand("present 0xabc beside nowhere"));
  CHECK(!parseCommand("present 0xabc focus focus"));
  CHECK(!parseCommand("present 0xabc beside 0x1 beside 0x2"));
  CHECK(!parseCommand("present 0xabc left"));
  c = parseCommand("stow 0xabc");
  CHECK(c && c->verb == Verb::kStow && c->address == 0xabc);
  CHECK(!parseCommand("stow 0xabc 0xdef"));
  // force: the window is the agent's even while the user is in that process (agent open).
  c = parseCommand("claim-pid 4242 claude 3 force");
  CHECK(c && c->verb == Verb::kClaimPid && c->pid == 4242 && c->workspace == 3 && c->force);
  c = parseCommand("claim-pid 4242 claude force");
  CHECK(c && c->pid == 4242 && c->agent == "claude" && !c->workspace && c->force);
  CHECK(!parseCommand("claim-pid 4242 claude 3")->force);
  CHECK(!parseCommand("claim-pid force"));
  CHECK(!parseCommand("claim-pid 4242 claude 3 force force"));
  CHECK(!parseCommand("claim-pid 4242 claude 3 4 force"));
  CHECK(!parseCommand("claim-pid 0"));
  CHECK(!parseCommand("claim-pid -5"));
  CHECK(!parseCommand("claim-pid 12x"));
  CHECK(!parseCommand("claim-pid"));
  // The claiming verbs end with an optional `from ADDR`: the window the agent works from.
  c = parseCommand("claim 0xabc claude from 0xdef");
  CHECK(c && c->verb == Verb::kClaim && c->agent == "claude" && c->origin == 0xdef);
  CHECK(!parseCommand("claim 0xabc claude")->origin);
  c = parseCommand("mark 0xabc claude 1 2 from 0xdef");
  CHECK(c && c->verb == Verb::kMark && (c->point == APoint{1, 2}) && c->origin == 0xdef);
  c = parseCommand("mark 0xabc claude from 0xdef");
  CHECK(c && c->verb == Verb::kMark && !c->point && c->origin == 0xdef);
  c = parseCommand("claim-pid 4242 claude 3 force from 0xdef");
  CHECK(c && c->verb == Verb::kClaimPid && c->workspace == 3 && c->force && c->origin == 0xdef);
  c = parseCommand("claim-pid 4242 claude from 0xdef");
  CHECK(c && !c->workspace && !c->force && c->origin == 0xdef);
  CHECK(!parseCommand("claim 0xabc claude from nowhere"));
  CHECK(!parseCommand("claim 0xabc claude from"));
  CHECK(!parseCommand("claim 0xabc from 0xdef"));  // `from` isn't a name, and no name is left
  CHECK(!parseCommand("release 0xabc from 0xdef"));
  CHECK(!parseCommand(""));
  CHECK(!parseCommand("claim"));
  CHECK(!parseCommand("claim nowindow"));
  CHECK(!parseCommand("steal 0xabc"));
  CHECK(!parseCommand("mark 0xabc nan 1"));
  CHECK(!parseCommand("mark 0xabc 1 inf"));
  CHECK(!parseAddress("0x10000000000000000"));  // 17 hex digits: past 64 bits
  CHECK(!parseCommand("claim 0x10000000000000000"));

  // A name is never cut to fit: one too long, or with a character outside the set, is the usage.
  CHECK(!parseCommand("claim 0xabc " + std::string(63, 'a') + "\xC3\xA9"));
  CHECK(!parseCommand("claim 0xabc " + std::string(62, 'a') + "\xF0\x9F\xA4\x96"));
  CHECK(jsonEscape("a\"b\\c\nd") == "a\\\"b\\\\c d");

  c = parseCommand("user-pid 4242");
  CHECK(c && c->verb == Verb::kUserPid && c->pid == 4242);
  CHECK(!parseCommand("user-pid 0"));
  CHECK(!parseCommand("user-pid 4242 3"));
  CHECK(!parseCommand("user-pid x"));
  c = parseCommand("refocus 0xabc");
  CHECK(c && c->verb == Verb::kRefocus && c->address == 0xabc);
  CHECK(!parseCommand("refocus 0xabc extra"));
}

// The group verbs: every one names the workspace, a list of items is one comma-joined token, and a
// title is the rest of the line, its inner spacing kept.
void TestAgentGroupCommandParsing() {
  using namespace omarchy::canvas::agent;
  using APoint = omarchy::canvas::agent::Point;
  auto c = parseCommand("group-create 2 0xabc,g3,address:0xdef  Reading   list  \n");
  CHECK(c && c->verb == Verb::kGroupCreate && c->workspace == 2);
  CHECK(c && (c->items == std::vector<Item>{{0xabc, 0}, {0, 3}, {0xdef, 0}}));
  CHECK(c && c->title == "Reading   list");
  c = parseCommand("group-create 2 g1 \xC3\xA9t\xC3\xA9");
  CHECK(c && (c->items == std::vector<Item>{{0, 1}}) && c->title == "\xC3\xA9t\xC3\xA9");
  CHECK(!parseCommand("group-create 2 0xabc"));         // no title
  CHECK(!parseCommand("group-create 2 0xabc   "));      // only spaces
  CHECK(!parseCommand("group-create 0 0xabc News"));    // no such workspace number
  CHECK(!parseCommand("group-create two 0xabc News"));
  CHECK(!parseCommand("group-create 2 0xabc,,g1 News"));  // an empty item
  CHECK(!parseCommand("group-create 2 0xabc, News"));
  CHECK(!parseCommand("group-create 2 ,0xabc News"));
  CHECK(!parseCommand("group-create 2 0xabc,nowhere News"));
  CHECK(!parseCommand("group-create 2 g0 News"));       // groups count from 1
  CHECK(!parseCommand("group-create 2 g-1 News"));
  CHECK(!parseCommand("group-create 2 g4294967296 News"));  // past kMaxGroupNumber
  CHECK(parseCommand("group-create 2 g4294967295 News"));

  c = parseCommand("group-move 2 g4 0xabc,g1");
  CHECK(c && c->verb == Verb::kGroupMove && c->workspace == 2 && c->group == 4);
  CHECK(c && (c->items == std::vector<Item>{{0xabc, 0}, {0, 1}}));
  c = parseCommand("group-move 2 top g1");
  CHECK(c && c->verb == Verb::kGroupMove && c->group == 0 && (c->items == std::vector<Item>{{0, 1}}));
  CHECK(!parseCommand("group-move 2 g4"));
  CHECK(!parseCommand("group-move 2 g4 0xabc g1"));  // the items are one token
  CHECK(!parseCommand("group-move 2 0xabc g1"));     // the target is a group or top
  CHECK(!parseCommand("group-move 2 Top g1"));

  c = parseCommand("group-rename 1 g7  Two  spaces ");
  CHECK(c && c->verb == Verb::kGroupRename && c->workspace == 1 && c->group == 7 && c->title == "Two  spaces");
  CHECK(!parseCommand("group-rename 1 g7"));
  CHECK(!parseCommand("group-rename 1 top News"));
  CHECK(!parseCommand("group-rename 1 0xabc News"));

  c = parseCommand("group-close 3 g2");
  CHECK(c && c->verb == Verb::kGroupClose && c->workspace == 3 && c->group == 2);
  CHECK(!parseCommand("group-close 3 g2 now"));
  CHECK(!parseCommand("group-close 3"));
  CHECK(!parseCommand("group-close g2"));

  // place: a group's card by workspace and group; a window's as before.
  c = parseCommand("place 3 g2 -20000 150.5");
  CHECK(c && c->verb == Verb::kPlaceGroup && c->workspace == 3 && c->group == 2 && (c->point == APoint{-20000, 150.5}));
  c = parseCommand("place 0xabc 1 2");
  CHECK(c && c->verb == Verb::kPlace && c->address == 0xabc);
  CHECK(!parseCommand("place 3 0xabc 1 2"));
  CHECK(!parseCommand("place 3 g2 1 y"));
  CHECK(!parseCommand("place 3 g2 nan 1"));
  CHECK(!parseCommand("place 0 g2 1 2"));
  CHECK(kUsage.find("group-create WORKSPACE") != std::string_view::npos);

  // The titles an agent may give: what typing them would keep exactly.
  CHECK(validGroupTitle("News") && validGroupTitle("Two  spaces") && validGroupTitle("\xC3\xA9t\xC3\xA9"));
  std::string sixty_four;
  for (int i = 0; i < 64; ++i) sixty_four += "\xC3\xA9";
  CHECK(validGroupTitle(sixty_four));
  CHECK(!validGroupTitle(sixty_four + "a"));  // 65 code points
  CHECK(!validGroupTitle(""));
  CHECK(!validGroupTitle(" lead") && !validGroupTitle("trail "));
  CHECK(!validGroupTitle("tab\there") && !validGroupTitle("new\nline"));
  CHECK(!validGroupTitle("bad\xFFutf8"));
}

void TestAgentClaims() {
  using namespace omarchy::canvas::agent;
  using APoint = omarchy::canvas::agent::Point;
  ClaimStore s;
  CHECK(!s.nextExpiry());

  // A claim records the agent and the time; claiming again is an action, not a new claim.
  CHECK(s.claim(0xa, "claude", 1000));
  CHECK(!s.claim(0xa, "claude", 5000));
  CHECK(s.find(0xa) && s.find(0xa)->agent == "claude");
  CHECK(s.find(0xa)->claimed_ms == 1000 && s.find(0xa)->last_action_ms == 5000);
  CHECK(s.expire(1000 + kClaimIdleMs).empty());  // the repeat claim restarted the idle time
  CHECK(!s.claim(0xa, "codex", 6000));
  CHECK(s.find(0xa)->agent == "codex");
  CHECK(s.nextExpiry() == 6000 + kClaimIdleMs);

  // Two minutes without an action ends a claim, and only that one.
  CHECK(s.claim(0xb, "claude", 60000));
  CHECK(s.expire(6000 + kClaimIdleMs - 1).empty());
  const auto ended = s.expire(6000 + kClaimIdleMs);
  CHECK(ended.size() == 1 && ended[0] == 0xa);
  CHECK(!s.find(0xa) && s.find(0xb));
  CHECK(s.nextExpiry() == 60000 + kClaimIdleMs);

  // A mark refreshes the idle time and keeps where and when.
  CHECK(!s.mark(0xb, "claude", APoint{10, 20}, 100000));
  CHECK(s.find(0xb)->last_action_ms == 100000);
  CHECK(s.find(0xb)->mark && (s.find(0xb)->mark->point == APoint{10, 20}) && s.find(0xb)->mark->at_ms == 100000);
  CHECK(s.expire(60000 + kClaimIdleMs).empty());
  CHECK(markShowing(*s.find(0xb), 100000 + kMarkFadeMs - 1));
  CHECK(!markShowing(*s.find(0xb), 100000 + kMarkFadeMs));
  CHECK(!s.mark(0xb, "claude", std::nullopt, 101000));
  CHECK(s.find(0xb)->mark && !s.find(0xb)->mark->point && s.find(0xb)->mark->at_ms == 101000);

  // A mark on an unclaimed (or expired) window claims it first, under the marking agent's name: the
  // claim heals, labelled.
  CHECK(s.mark(0xa, "codex", APoint{1, 2}, 200000));
  CHECK(s.find(0xa) && s.find(0xa)->agent == "codex" && s.find(0xa)->claimed_ms == 200000);

  // The last action on each claimed window, for "acted on in the last 8 s".
  CHECK(s.lastActionAt(0xa) == 200000.0 && s.lastActionAt(0xb) == 101000.0);
  CHECK(s.actedWithin(0xa, kMarkFadeMs, 200000 + kMarkFadeMs - 1));
  CHECK(!s.actedWithin(0xa, kMarkFadeMs, 200000 + kMarkFadeMs));
  CHECK(!s.actedWithin(0xb, kMarkFadeMs, 200000));
  CHECK(!s.lastActionAt(0xe) && !s.actedWithin(0xe, kMarkFadeMs, 200000));

  // Release ends a claim at once; releasing again is harmless.
  CHECK(s.release(0xa));
  CHECK(!s.release(0xa));
  CHECK(!s.find(0xa));

  // A pid mark is taken by the first window its process opens, once, with its agent and workspace.
  s.claimPid(4242, "claude", 300000);
  CHECK(!s.takePidMark(1, 300000));
  const auto taken = s.takePidMark(4242, 300000 + kPidMarkMs - 1);
  CHECK(taken && !taken->workspace && taken->agent == "claude");
  CHECK(!s.takePidMark(4242, 300000 + kPidMarkMs - 1));
  s.claimPid(4242, "claude", 300000, 3);
  const auto taken_ws = s.takePidMark(4242, 300000);
  CHECK(taken_ws && taken_ws->workspace == 3);
  // It lapses kPidMarkMs after it was set (marking again starts it over), taken or not.
  s.claimPid(4242, "claude", 300000);
  s.claimPid(4242, "claude", 305000);
  CHECK(!s.takePidMark(4242, 305000 + kPidMarkMs));
  CHECK(s.pidMarks().empty());
  s.claimPid(4242, "claude", 305000);
  const auto later = s.expire(305000 + kPidMarkMs - 1);
  CHECK(later.size() == 1 && later[0] == 0xb);  // idle since 101000
  CHECK(s.pidMarks().size() == 1);
  CHECK(s.expire(305000 + kPidMarkMs).empty() && s.pidMarks().empty());

  // The idle limit is configurable (plugin:tapestry:agent_claim_idle_s), never under a second, and
  // ends every claim alike: a window the agent opened (a claim made as it opened) as much as one it
  // claimed by hand.
  ClaimStore h;
  CHECK(h.idleMs() == kClaimIdleMs);
  h.setIdleMs(30000);
  CHECK(h.idleMs() == 30000);
  h.claim(0xe, "x", 500000, 499000);
  h.markOpened(0xe, 500000);
  h.claim(0xf, "x", 500000);
  CHECK(h.nextExpiry() == 499000 + 30000.0);
  CHECK(h.expire(499000 + 30000 - 1).empty());
  const auto opened_ended = h.expire(499000 + 30000);
  CHECK(opened_ended.size() == 1 && opened_ended[0] == 0xe && !h.find(0xe) && h.find(0xf));
  CHECK(h.expire(500000 + 30000).size() == 1 && h.claims().empty() && !h.nextExpiry());
  h.setIdleMs(0);
  CHECK(h.idleMs() == 1000);

  // The window the agent works from: kept with the claim, replaced by a later one, kept by an
  // action that gives none, dropped when another agent takes the window (the last agent's window
  // isn't the new one's), and forgotten when it closes.
  ClaimStore o;
  o.claim(0x1, "trip", 0, std::nullopt, Address{0x77});
  CHECK(o.find(0x1)->origin == Address{0x77});
  o.mark(0x1, "trip", APoint{1, 1}, 10);
  CHECK(o.find(0x1)->origin == Address{0x77});
  o.mark(0x1, "trip", std::nullopt, 20, Address{0x78});
  CHECK(o.find(0x1)->origin == Address{0x78});
  o.claim(0x1, "other", 30);
  CHECK(o.find(0x1)->agent == "other" && !o.find(0x1)->origin);
  o.claim(0x2, "trip", 40, std::nullopt, Address{0x78});
  o.claim(0x3, "trip", 40, std::nullopt, Address{0x79});
  const auto forgot = o.forgetOrigin(0x78);
  CHECK(forgot.size() == 1 && forgot[0] == 0x2 && !o.find(0x2)->origin && o.find(0x3)->origin == Address{0x79});
  CHECK(o.forgetOrigin(0x78).empty());

  // Plugin exit: every claim ends.
  s.claim(0xc, "x", 400000);
  s.claim(0xd, "y", 400000);
  s.claimPid(7, "x", 400000);
  const auto all = s.releaseAll();
  CHECK(all.size() == 2 && s.claims().empty() && s.pidMarks().empty() && !s.nextExpiry());
}

void TestAgentWindowsOpen() {
  using namespace omarchy::canvas::agent;
  constexpr Address kClaimed = 0xa;   // the agent's window, process 100
  constexpr Address kOther = 0xb;     // another claimed window of process 100
  constexpr Address kPortalParent = 0xc;
  const std::vector<ClaimedWindow> claimed = {{kClaimed, 100}, {kOther, 100}};
  ClaimStore s;
  s.claim(kClaimed, "claude", 1000, std::nullopt, Address{0x55});
  s.claim(kOther, "claude", 1500);
  s.mark(kClaimed, "claude", std::nullopt, 2000);  // kClaimed acted on last

  // The same process opens a window within 8 s of an action: it goes where the window acted on
  // last is, without focus.
  auto d = decideOpen(s, 100, 0, claimed, 0, std::nullopt, 2000 + kOpenFollowsActionMs - 1);
  CHECK(d.belongs_to_agent && d.follow == kClaimed && !d.workspace);
  // It is claimed for the agent holding the window it follows, with the window that agent works from.
  CHECK(d.agent == "claude" && d.origin == Address{0x55});
  // Not 8 s after it.
  d = decideOpen(s, 100, 0, claimed, 0, std::nullopt, 2000 + kOpenFollowsActionMs);
  CHECK(!d.belongs_to_agent && !d.follow);
  // Another process, no parent: not the agent's.
  d = decideOpen(s, 200, 0, claimed, 0, std::nullopt, 2500);
  CHECK(!d.belongs_to_agent);
  // The user is in that process's window (a browser they share with the agent): theirs.
  d = decideOpen(s, 100, 0, claimed, 0, 100, 2500);
  CHECK(!d.belongs_to_agent);
  // Focus elsewhere doesn't matter.
  d = decideOpen(s, 100, 0, claimed, 0, 300, 2500);
  CHECK(d.belongs_to_agent && d.follow == kClaimed);

  // A portal's file chooser: another process, parented to the window acted on (xdg-foreign).
  d = decideOpen(s, 500, kClaimed, claimed, 0, std::nullopt, 2500);
  CHECK(d.belongs_to_agent && d.follow == kClaimed);
  // The parent wins over the process's last-acted window.
  s.claim(kOther, "codex", 2600);
  d = decideOpen(s, 100, kClaimed, claimed, 0, std::nullopt, 2700);
  CHECK(d.belongs_to_agent && d.follow == kClaimed && d.agent == "claude");
  d = decideOpen(s, 100, 0, claimed, 0, std::nullopt, 2700);
  CHECK(d.belongs_to_agent && d.follow == kOther && d.agent == "codex");
  // A parent nobody acted on doesn't count.
  d = decideOpen(s, 500, kPortalParent, claimed, 0, std::nullopt, 2700);
  CHECK(!d.belongs_to_agent);
  // An unknown process matches only by its parent.
  d = decideOpen(s, 0, 0, claimed, 0, 0, 2700);
  CHECK(!d.belongs_to_agent);
  d = decideOpen(s, 0, kOther, claimed, 0, 0, 2700);
  CHECK(d.belongs_to_agent && d.follow == kOther);

  // A process the agent just started: its first window takes the pid mark and goes to the mark's
  // workspace; the next one is the user's.
  s.claimPid(700, "research", 3000, 4, false, Address{0x77});
  d = decideOpen(s, 700, 0, claimed, 0, std::nullopt, 3500);
  CHECK(d.belongs_to_agent && !d.follow && d.workspace == 4 && d.agent == "research");  // the mark's agent
  CHECK(d.origin == Address{0x77});  // and the window it works from
  d = decideOpen(s, 700, 0, claimed, 0, std::nullopt, 3600);
  CHECK(!d.belongs_to_agent);
  // Without a workspace it only opens without focus, where it opens.
  s.claimPid(701, "claude", 3000);
  d = decideOpen(s, 701, 0, claimed, 0, std::nullopt, 3500);
  CHECK(d.belongs_to_agent && !d.follow && !d.workspace);
  // The mark is taken even when the user's focus refuses the window.
  s.claimPid(702, "claude", 3000, 4);
  d = decideOpen(s, 702, 0, claimed, 0, 702, 3500);
  CHECK(!d.belongs_to_agent && s.pidMarks().empty());
  // Forced, it wins over the user's focus in that process (a browser that runs every window from
  // one process, the user reading a page in it): on the mark's workspace, once.
  s.claimPid(704, "claude", 3000, 4, true);
  d = decideOpen(s, 704, 0, claimed, 0xf, 704, 3500);
  CHECK(d.belongs_to_agent && !d.follow && d.workspace == 4 && d.acted_ms == 3000 && s.pidMarks().empty());
  CHECK(d.agent == "claude");
  d = decideOpen(s, 704, 0, claimed, 0xf, 704, 3600);
  CHECK(!d.belongs_to_agent);
  // Unforced, the same open stays the user's (as above), and a forced one lapses like any.
  s.claimPid(704, "claude", 3000, 4);
  d = decideOpen(s, 704, 0, claimed, 0xf, 704, 3500);
  CHECK(!d.belongs_to_agent);
  s.claimPid(704, "claude", 3000, 4, true);
  d = decideOpen(s, 704, 0, claimed, 0xf, 704, 3000 + kPidMarkMs);
  CHECK(!d.belongs_to_agent);
  // A forced mark goes to its workspace even when the process has a window the agent just acted
  // on: agent open asked for a new window at home.
  s.mark(kClaimed, "claude", std::nullopt, 3400);
  s.claimPid(100, "claude", 3400, 4, true);
  d = decideOpen(s, 100, 0, claimed, 0, 100, 3500);
  CHECK(d.belongs_to_agent && !d.follow && d.workspace == 4);
  // A lapsed mark doesn't count.
  s.claimPid(703, "claude", 3000, 4);
  d = decideOpen(s, 703, 0, claimed, 0, std::nullopt, 3000 + kPidMarkMs);
  CHECK(!d.belongs_to_agent);
  // The user in the followed window, or in its process, makes a window from it theirs: a portal
  // file chooser (process 500) the user opens from a claimed window opens normally.
  s.mark(kClaimed, "claude", std::nullopt, 3700);
  d = decideOpen(s, 500, kClaimed, claimed, kClaimed, 100, 3800);
  CHECK(!d.belongs_to_agent);
  d = decideOpen(s, 500, kClaimed, claimed, 0xf, 100, 3800);  // another window of process 100
  CHECK(!d.belongs_to_agent);
  d = decideOpen(s, 500, kClaimed, claimed, 0xf, 300, 3800);  // the user is elsewhere
  CHECK(d.belongs_to_agent && d.follow == kClaimed);

  // An acted-on window of the process comes before its pid mark (the mark is used up anyway).
  s.claimPid(100, "claude", 4000, 9);
  s.mark(kClaimed, "claude", std::nullopt, 4000);
  d = decideOpen(s, 100, 0, claimed, 0, std::nullopt, 4100);
  CHECK(d.belongs_to_agent && d.follow == kClaimed && !d.workspace && s.pidMarks().empty());
  CHECK(d.acted_ms == 4000);  // dated by the action it came from

  // Claiming a window that opened doesn't count as an agent action: the user's own burst of
  // windows from a process the agent shares stops matching 8 s after the agent's last action.
  ClaimStore b;
  constexpr Address kBrowser = 0x10;
  b.claim(kBrowser, "claude", 10000);
  std::vector<ClaimedWindow> shared = {{kBrowser, 900}};
  Address next = 0x20;
  for (double t = 11000; t < 10000 + kOpenFollowsActionMs; t += 1000) {
    const auto o = decideOpen(b, 900, 0, shared, 0, std::nullopt, t);
    CHECK(o.belongs_to_agent && o.acted_ms == 10000);
    b.claim(next, o.agent, t, o.acted_ms);  // as claimOpeningWindow does
    CHECK(b.lastActionAt(next) == 10000.0);
    shared.push_back({next++, 900});
  }
  CHECK(!decideOpen(b, 900, 0, shared, 0, std::nullopt, 10000 + kOpenFollowsActionMs).belongs_to_agent);
  // A real action on one of them restarts it; a dated claim never moves an action back.
  b.claim(0x20, "claude", 19000);
  CHECK(b.lastActionAt(0x20) == 19000.0);
  b.claim(0x20, "claude", 19500, 12000);
  CHECK(b.lastActionAt(0x20) == 19000.0);
  CHECK(decideOpen(b, 900, 0, shared, 0, std::nullopt, 19500).follow == Address{0x20});
  // A pid mark's window is dated by the mark.
  b.claimPid(950, "claude", 20000, 2);
  CHECK(decideOpen(b, 950, 0, shared, 0, std::nullopt, 21000).acted_ms == 20000);
  // A date after now is clamped to now, for a new claim and a repeat one alike.
  b.claim(0x30, "claude", 30000, 31000);
  CHECK(b.lastActionAt(0x30) == 30000.0);
  b.claim(0x30, "claude", 30500, 99000);
  CHECK(b.lastActionAt(0x30) == 30500.0);

  // A process the user also works in (it owns a window nobody claimed): a new window from it is
  // the user's, however recently the agent acted on another of its windows. A browser runs every
  // window from one process, so the user's SUPER+SHIFT+B while the agent clicks would otherwise
  // open claimed and Map-only.
  {
    ClaimStore u;
    constexpr Address kAgentWin = 0x30;
    const std::vector<ClaimedWindow> one = {{kAgentWin, 800}};
    u.claim(kAgentWin, "claude", 1000);
    u.mark(kAgentWin, "claude", std::nullopt, 2000);
    auto o = decideOpen(u, 800, 0, one, 0, 300, 2500, /*process_has_user_window=*/true);
    CHECK(!o.belongs_to_agent && !o.follow);
    // Without a window of the user's, it still follows the agent.
    o = decideOpen(u, 800, 0, one, 0, 300, 2500, false);
    CHECK(o.belongs_to_agent && o.follow == kAgentWin);
    // Its parent still decides: a dialog of the agent's window stays the agent's.
    o = decideOpen(u, 800, kAgentWin, one, 0, 300, 2500, true);
    CHECK(o.belongs_to_agent && o.follow == kAgentWin);
    // An agent's pid mark still decides: agent open asked for this window.
    u.claimPid(800, "claude", 2600, 4, true);
    o = decideOpen(u, 800, 0, one, 0, 800, 2700, true);
    CHECK(o.belongs_to_agent && o.workspace == 4);
    u.claimPid(800, "claude", 2600, 4);
    o = decideOpen(u, 800, 0, one, 0, 300, 2700, true);
    CHECK(o.belongs_to_agent && o.workspace == 4);
  }

  // A user mark (user-pid): the next window from that process is the user's, even while the agent
  // acts on another of its windows and the user has no window of it (a link with only agent
  // windows open); once, within kPidMarkMs.
  {
    ClaimStore u;
    constexpr Address kAgentWin = 0x40;
    const std::vector<ClaimedWindow> one = {{kAgentWin, 900}};
    u.claim(kAgentWin, "claude", 1000);
    u.mark(kAgentWin, "claude", std::nullopt, 2000);
    u.userPid(900, 2100);
    auto o = decideOpen(u, 900, 0, one, 0, 300, 2500, false);
    CHECK(!o.belongs_to_agent && u.userMarks().empty());
    o = decideOpen(u, 900, 0, one, 0, 300, 2600, false);
    CHECK(o.belongs_to_agent && o.follow == kAgentWin);  // used up: the rule as before
    // The parent rule comes first: a dialog of the agent's window stays the agent's, and the user
    // mark waits for the next window.
    u.userPid(900, 2700);
    o = decideOpen(u, 900, kAgentWin, one, 0, 300, 2800, false);
    CHECK(o.belongs_to_agent && o.follow == kAgentWin && u.userMarks().size() == 1);
    o = decideOpen(u, 900, 0, one, 0, 300, 2900, false);
    CHECK(!o.belongs_to_agent && u.userMarks().empty());
    // A user mark and the agent's forced mark kept apart, whichever came last: the first window
    // takes the user mark, the next the agent's.
    u.claimPid(900, "claude", 3000, 4, true);
    u.userPid(900, 3100);
    o = decideOpen(u, 900, 0, one, 0, 300, 3200, false);
    CHECK(!o.belongs_to_agent && u.userMarks().empty() && u.pidMarks().size() == 1);
    o = decideOpen(u, 900, 0, one, 0, 300, 3300, false);
    CHECK(o.belongs_to_agent && o.workspace == 4 && u.pidMarks().empty());
    u.userPid(900, 3400);
    u.claimPid(900, "claude", 3500, 4, true);
    o = decideOpen(u, 900, 0, one, 0, 300, 3600, false);
    CHECK(!o.belongs_to_agent);
    o = decideOpen(u, 900, 0, one, 0, 300, 3700, false);
    CHECK(o.belongs_to_agent && o.workspace == 4);
    // A lapsed user mark is dropped: with the agent acting again, the window follows it.
    u.mark(kAgentWin, "claude", std::nullopt, 4000 + kPidMarkMs - 100);
    u.userPid(900, 4000);
    o = decideOpen(u, 900, 0, one, 0, 300, 4000 + kPidMarkMs, false);
    CHECK(o.belongs_to_agent && o.follow == kAgentWin && u.userMarks().empty());
    // expire() drops lapsed user marks too.
    u.userPid(900, 5000);
    u.expire(5000 + kPidMarkMs);
    CHECK(u.userMarks().empty());
  }

  // A formerly claimed window stays one the agent used once its claim ends (released, or idle too long),
  // so it doesn't count as the user's window of its app: until it closes (Hyprland reuses
  // addresses) or the user focuses it themselves.
  {
    ClaimStore f;
    f.claim(0x50, "claude", 1000);
    CHECK(!f.formerlyClaimed(0x50));
    CHECK(f.release(0x50) && f.formerlyClaimed(0x50) && !f.find(0x50));
    f.userFocused(0x50);
    CHECK(!f.formerlyClaimed(0x50));
    f.claim(0x51, "claude", 1000);
    CHECK(f.expire(1000 + kClaimIdleMs).size() == 1 && f.formerlyClaimed(0x51));
    CHECK(!f.windowClosed(0x51) && !f.formerlyClaimed(0x51));
    // Claimed again, it is the agent's as any claim; closing a claimed window keeps nothing.
    f.claim(0x52, "claude", 1000);
    f.release(0x52);
    f.claim(0x52, "claude", 2000);
    CHECK(f.find(0x52) && !f.formerlyClaimed(0x52));
    CHECK(f.windowClosed(0x52) && !f.find(0x52) && !f.formerlyClaimed(0x52));
    // A window nobody claimed never counts; releaseAll (plugin exit) forgets every one.
    CHECK(!f.release(0x53) && !f.formerlyClaimed(0x53));
    f.claim(0x54, "claude", 1000);
    f.release(0x54);
    f.releaseAll();
    CHECK(!f.formerlyClaimed(0x54));
  }
}

void TestAgentWindowsKeepFocus() {
  using namespace omarchy::canvas::agent;
  ClaimStore s;
  // A window the agent claimed by hand, and one claimed as it opened at 1000.
  s.claim(0xa, "claude", 500);
  s.claim(0xb, "claude", 1000, 900);
  s.markOpened(0xb, 1000);
  CHECK(!s.find(0xa)->opened_ms && s.find(0xb)->opened_ms == 1000.0);
  s.markOpened(0xc, 1000);  // not claimed: nothing to mark
  CHECK(!s.find(0xc));
  const Claim& by_hand = *s.find(0xa);
  const Claim& opened = *s.find(0xb);

  // The user's own choice always focuses it.
  CHECK(!refuseAgentFocus(FocusCause::kUserChoice, opened, 1001));
  CHECK(!refuseAgentFocus(FocusCause::kUserChoice, by_hand, 1001));
  // Hyprland choosing for the user (initial focus, the next window after a close) never does.
  CHECK(refuseAgentFocus(FocusCause::kFallback, opened, 1001));
  CHECK(refuseAgentFocus(FocusCause::kFallback, by_hand, 99000));
  // The pointer or a state change right after it opened (the cursor resting where it maps)
  // doesn't either...
  CHECK(refuseAgentFocus(FocusCause::kPointer, opened, 1000 + kOpenFocusGraceMs - 1));
  CHECK(refuseAgentFocus(FocusCause::kStateChange, opened, 1000 + kOpenFocusGraceMs - 1));
  // ...but after that the user moving onto it or clicking it does, and a window claimed by hand
  // follows the pointer as any window.
  CHECK(!refuseAgentFocus(FocusCause::kPointer, opened, 1000 + kOpenFocusGraceMs));
  CHECK(!refuseAgentFocus(FocusCause::kStateChange, opened, 1000 + kOpenFocusGraceMs));
  CHECK(!refuseAgentFocus(FocusCause::kPointer, by_hand, 1001));
}

// A window that opened not as the agent's is remembered for a moment, so a parent set just after
// the open (folio's file chooser) can still make it the agent's.
void TestRecentOpens() {
  using namespace omarchy::canvas::agent;
  using Opens = RecentOpens<std::weak_ptr<int>>;
  Opens opens;
  // How a window opened: when, and the user's focused window and its process then.
  const auto at = [](double ms, Address focused = 0, std::optional<int> pid = std::nullopt) {
    return Opens::Open{.opened_ms = ms, .focused = focused, .focused_pid = pid};
  };
  auto a = std::make_shared<int>(1);
  auto b = std::make_shared<int>(2);
  CHECK(opens.empty() && !opens.take(a, 0));

  // Taken once, by its own window, with the user's focus as it opened.
  opens.remember(a, at(100, 0xf, 42));
  CHECK(!opens.take(b, 100));
  const auto got = opens.take(a, 100 + kLateParentMs - 1);
  CHECK(got && got->opened_ms == 100 && got->focused == 0xf && got->focused_pid == 42);
  CHECK(!opens.take(a, 100 + kLateParentMs - 1));
  CHECK(opens.empty());

  // A parent that comes later than that (a reparent long after the open) decides nothing, and the
  // entry goes.
  opens.remember(a, at(200));
  CHECK(!opens.take(a, 200 + kLateParentMs));
  CHECK(opens.empty());

  // Nothing focused as it opened stays nothing.
  opens.remember(b, at(300));
  const auto none = opens.take(b, 300);
  CHECK(none && none->focused == 0 && !none->focused_pid);

  // A window mapped again starts over; two windows are independent.
  opens.remember(a, at(400, 0x1));
  opens.remember(b, at(500));
  opens.remember(a, at(1000, 0x2));
  const auto again = opens.take(a, 400 + kLateParentMs + 50);  // timed from the second open
  CHECK(again && again->focused == 0x2);
  CHECK(opens.take(b, 1450));
  CHECK(opens.empty());

  // A window that went away takes its entry with it; lapsed ones go as others come.
  opens.remember(b, at(2000));
  b.reset();
  CHECK(!opens.take(a, 2000));
  CHECK(opens.empty());
  opens.remember(a, at(3000));
  auto c = std::make_shared<int>(3);
  opens.remember(c, at(3000 + kLateParentMs));
  CHECK(!opens.take(a, 3000 + kLateParentMs));
  CHECK(opens.take(c, 3000 + kLateParentMs) && opens.empty());

  // Kept to a few: past kMax the oldest goes first.
  std::vector<std::shared_ptr<int>> many;
  for (std::size_t i = 0; i <= Opens::kMax; ++i) {
    many.push_back(std::make_shared<int>(static_cast<int>(i)));
    opens.remember(many.back(), at(4000));
  }
  CHECK(!opens.take(many.front(), 4000));
  for (std::size_t i = 1; i <= Opens::kMax; ++i) CHECK(opens.take(many[i], 4000));
  CHECK(opens.empty());
}

// Stand-ins for Hyprland's eFocusReason, with its values: bit flags on 0.57 (CLICK_DOWN and
// CLICK_UP carry CLICK's bit), plain numbers on 0.56.
namespace focus_bits {
enum Reason : uint32_t {
  UNKNOWN = 0, FFM = 1 << 0, KEYBIND = 1 << 1, DISPATCH_FOCUSWINDOW = 1 << 2, CLICK = 1 << 4,
  CLICK_DOWN = (1 << 5) | CLICK, CLICK_UP = (1 << 6) | CLICK, DESKTOP_STATE_CHANGE = 1 << 7,
  WORKSPACE_CHANGE = 1 << 11, UNMAP_WINDOW_TILING = 1 << 13, NEW_WINDOW = 1 << 16, GHOSTS = 1 << 17,
};
}
namespace focus_numbers {
enum Reason : uint8_t {
  UNKNOWN = 0, FFM, KEYBIND, DISPATCH_FOCUSWINDOW, DISPATCH_MOVEWINDOWINTOGROUP, CLICK, OTHER,
  DESKTOP_STATE_CHANGE, SWITCH_TO_WINDOW_SOFT, SWITCH_TO_WINDOW_HARD, GROUP_CURRENT_WINDOW_CHANGE,
  WORKSPACE_CHANGE, TOGGLE_SPECIAL_WORKSPACE, UNMAP_WINDOW_TILING, UNMAP_WINDOW_FLOATING,
  UNMAP_GROUPED_WINDOW, NEW_WINDOW, GHOSTS,
};
}

void TestTapestryKeepsWindowsTiled() {
  using omarchy::canvas::FloatFacts;
  using omarchy::canvas::keepsTiled;
  // An app window on a tapestry tiles, however it came to float: a window rule (Omarchy floats
  // its own TUIs by class) or the float toggle.
  constexpr FloatFacts app{.on_tapestry = true};
  CHECK(keepsTiled(app));
  // Off a tapestry, floating is Hyprland's as usual.
  CHECK(!keepsTiled({.on_tapestry = false}));
  // A real dialog keeps floating: one with a parent, a fixed size, an X11 dialog type, modal.
  CHECK(!keepsTiled({.on_tapestry = true, .dialog = true}));
  // A pinned window (a pin rule, picture-in-picture) stays above everything, so floating.
  CHECK(!keepsTiled({.on_tapestry = true, .pinned = true}));
  // Hyprland floats a tiled window while the mouse drags it, then tiles it on release.
  CHECK(!keepsTiled({.on_tapestry = true, .dragged = true}));
}

void TestFocusReasonSets() {
  using omarchy::canvas::focusReasonIn;
  {
    using namespace focus_bits;
    // 0.57: a set matches by bits, so a set naming CLICK takes both halves of a click.
    CHECK(focusReasonIn(CLICK_DOWN, {FFM, CLICK}, true));
    CHECK(focusReasonIn(CLICK_UP, {FFM, CLICK}, true));
    CHECK(focusReasonIn(NEW_WINDOW, {NEW_WINDOW, UNMAP_WINDOW_TILING, GHOSTS}, true));
    CHECK(!focusReasonIn(KEYBIND, {NEW_WINDOW, UNMAP_WINDOW_TILING, GHOSTS}, true));
    CHECK(!focusReasonIn(CLICK, {NEW_WINDOW, UNMAP_WINDOW_TILING, GHOSTS}, true));
    CHECK(!focusReasonIn(UNKNOWN, {FFM, CLICK}, true));
  }
  {
    using namespace focus_numbers;
    // 0.56: numbered, so only equal reasons match. Masking would be wrong here: the fallback
    // reasons OR to 31, which shares bits with KEYBIND (2), DISPATCH_FOCUSWINDOW (3) and CLICK (5).
    constexpr auto fallback_mask = NEW_WINDOW | UNMAP_WINDOW_TILING | UNMAP_WINDOW_FLOATING |
                                   UNMAP_GROUPED_WINDOW | GHOSTS;
    CHECK(fallback_mask == 31 && (KEYBIND & fallback_mask) != 0);
    CHECK(!focusReasonIn(KEYBIND, {NEW_WINDOW, UNMAP_WINDOW_TILING, UNMAP_WINDOW_FLOATING,
                                   UNMAP_GROUPED_WINDOW, GHOSTS}, false));
    CHECK(!focusReasonIn(CLICK, {NEW_WINDOW, UNMAP_WINDOW_TILING, UNMAP_WINDOW_FLOATING,
                                 UNMAP_GROUPED_WINDOW, GHOSTS}, false));
    CHECK(!focusReasonIn(DISPATCH_FOCUSWINDOW, {NEW_WINDOW, UNMAP_WINDOW_TILING, GHOSTS}, false));
    CHECK(focusReasonIn(GHOSTS, {NEW_WINDOW, UNMAP_WINDOW_TILING, UNMAP_WINDOW_FLOATING,
                                 UNMAP_GROUPED_WINDOW, GHOSTS}, false));
    CHECK(focusReasonIn(CLICK, {FFM, CLICK}, false));
    CHECK(!focusReasonIn(OTHER, {FFM, CLICK}, false));
    CHECK(!focusReasonIn(UNKNOWN, {FFM, CLICK}, false));
  }
}

void TestArriveHiddenMarks() {
  using namespace omarchy::canvas::agent;
  ArriveHiddenMarks<std::weak_ptr<int>> marks;
  auto a = std::make_shared<int>(1);
  auto b = std::make_shared<int>(2);
  CHECK(marks.empty() && !marks.take(a, 0));

  // A mark is used once, by its own target.
  marks.mark(a, 100);
  CHECK(!marks.take(b, 100));
  CHECK(marks.take(a, 100 + kArriveHiddenMs - 1));
  CHECK(!marks.take(a, 100 + kArriveHiddenMs - 1));
  CHECK(marks.empty());

  // One the layout never saw lapses, so it can't hide the window later.
  marks.mark(a, 200);
  CHECK(!marks.take(a, 200 + kArriveHiddenMs));
  CHECK(marks.empty());

  // Marking again starts it over; marks on two targets are independent.
  marks.mark(a, 300);
  marks.mark(b, 400);
  marks.mark(a, 900);
  CHECK(marks.take(a, 300 + kArriveHiddenMs + 50));  // timed from the second mark
  CHECK(marks.take(b, 1350));
  CHECK(marks.empty());

  // A target that went away takes its mark with it.
  marks.mark(b, 1000);
  b.reset();
  CHECK(!marks.take(a, 1000));
  CHECK(marks.empty());
}

// A hidden Map-only window is parked where a capture of that one window works (grim -T, hypruse's
// screenshot --window): on its monitor, at a real size. Figures from a 2560x1600 laptop panel at
// scale 1.5 (1706x1066 logical, rounded here to 1707x1067) with the bar on top.
void TestMapOnlyWindowsStayCapturable() {
  using namespace omarchy::canvas::park;
  const Box panel{0, 0, 1707, 1067};
  const Box area{10, 38, 1687, 1019};
  const auto same = [](const std::optional<Box>& b, const Box& want) {
    return b && b->x == want.x && b->y == want.y && b->w == want.w && b->h == want.h;
  };

  // On the panel at a real size: left where it is, so the app isn't moved or resized.
  CHECK(!parkedBox({243, 38, 794, 750}, panel, area, Size{800, 1019}));
  // Partly off the edge still overlaps the panel, which is all a capture needs.
  CHECK(!parkedBox({1500, 38, 1246, 750}, panel, area, std::nullopt));

  // Hidden from a row scrolled sideways: its tile was past the panel's right edge. It moves onto
  // the work area at the size it has, so its pixels and the agent's coordinates stay the same.
  CHECK(same(parkedBox({3797, 38, 1246, 750}, panel, area, Size{800, 1019}), {10, 38, 1246, 750}));
  CHECK(same(parkedBox({-1300, 38, 1246, 750}, panel, area, std::nullopt), {10, 38, 1246, 750}));

  // Arrived Map-only (an agent's new window): no layout placed it, so it has no size. It takes
  // the size a new tile would get, or the whole work area when the layout can't say.
  CHECK(same(parkedBox({0, 0, -10, -10}, panel, area, Size{843, 1019}), {10, 38, 843, 1019}));
  CHECK(same(parkedBox({0, 0, 0, 0}, panel, area, std::nullopt), {10, 38, 1687, 1019}));
  CHECK(same(parkedBox({0, 0, -10, -10}, panel, area, Size{0, 0}), {10, 38, 1687, 1019}));
  // A size with no position on the panel either way (-10x-10 at the panel's corner): still parked.
  CHECK(same(parkedBox({20, 40, -10, -10}, panel, area, Size{843, 1019}), {10, 38, 843, 1019}));

  // A work area on another monitor (or none) can't help a capture on this one: left alone, so
  // every recalculate doesn't move it again.
  const Box glasses_area{1717, 0, 1920, 1080};
  CHECK(!parkedBox({3797, 38, 1246, 750}, panel, glasses_area, std::nullopt));
  CHECK(!parkedBox({0, 0, -10, -10}, panel, Box{10, 38, 0, 0}, Size{843, 1019}));

  // Parking is settled: a parked window is left where it was put.
  const auto parked = parkedBox({3797, 38, 1246, 750}, panel, area, std::nullopt);
  CHECK(parked && !parkedBox(*parked, panel, area, std::nullopt));
}

// An agent's window arriving Map-only gets a size for the agent, from the screen it arrives on:
// the whole work area on the laptop, 40% of it at 16:10 on the glasses. From then on it is parked
// like any hidden window, so the glasses coming or going never resize it. Laptop figures as above;
// the glasses in ultrawide are 3840x1080 at 125% (3072x864 logical), right of the panel.
void TestAgentWindowsArriveAtTheAgentsSize() {
  using namespace omarchy::canvas::park;
  const Box panel{0, 0, 1707, 1067};
  const Box area{10, 38, 1687, 1019};
  const Box glasses{1707, 0, 3072, 864};
  const Box glasses_area{1717, 38, 3052, 816};
  const auto same = [](const std::optional<Box>& b, const Box& want) {
    return b && b->x == want.x && b->y == want.y && b->w == want.w && b->h == want.h;
  };
  const auto landscape = [](Size s) { return std::abs(s.w / s.h - kAgentAspect) < 0.01; };

  // On the laptop: the whole work area, as a window alone there tiles, whatever size it had.
  const Size on_laptop = agentWindowSize(area, false);
  CHECK(on_laptop.w == 1687 && on_laptop.h == 1019);
  CHECK(same(agentArrivalBox(panel, area, on_laptop), {10, 38, 1687, 1019}));
  // Brought from a workspace no monitor shows, tiled there at half the screen: resized all the same.
  CHECK(same(agentArrivalBox(panel, area, agentWindowSize(area, false)), {10, 38, 1687, 1019}));

  // On the glasses: 40% of the work area, 16:10.
  const Size on_glasses = agentWindowSize(glasses_area, true);
  CHECK(on_glasses.w == 1262 && on_glasses.h == 789);
  CHECK(landscape(on_glasses));
  CHECK(std::abs(on_glasses.w * on_glasses.h / (glasses_area.w * glasses_area.h) - kAgentGlassesShare) < 0.005);
  CHECK(same(agentArrivalBox(glasses, glasses_area, on_glasses), {1717, 38, 1262, 789}));
  // Glasses not yet in ultrawide (1920x1080 at 100%) still give a usable, landscape size.
  const Size on_plain = agentWindowSize({1717, 38, 1900, 1032}, true);
  CHECK(on_plain.w == 1120 && on_plain.h == 700);
  // A work area too short for 40% at 16:10: shrunk to fit inside it, keeping the shape.
  const Size squeezed = agentWindowSize({0, 0, 3052, 500}, true);
  CHECK(squeezed.h <= 500 && squeezed.w <= 3052 && squeezed.h >= 499 && std::abs(squeezed.w / squeezed.h - kAgentAspect) < 0.005);
  // Nowhere to put it: none, as parkedBox.
  CHECK(!agentArrivalBox(panel, glasses_area, on_laptop));
  CHECK(!agentArrivalBox(panel, Box{10, 38, 0, 0}, on_laptop));

  // Fixed across the glasses coming and going: the workspace moves screen and the window is parked
  // there at the size it arrived with, never the size a new tile would get on the new screen.
  const auto laptop_window = *agentArrivalBox(panel, area, on_laptop);
  const auto plugged = parkedBox(laptop_window, glasses, glasses_area, Size{1220, 816});
  CHECK(same(plugged, {1717, 38, 1687, 1019}));
  CHECK(!parkedBox(*plugged, glasses, glasses_area, Size{1220, 816}));  // and left there
  CHECK(same(parkedBox(*plugged, panel, area, Size{843, 1019}), {10, 38, 1687, 1019}));
  // Glasses taking the panel's place at the same origin: it overlaps, so it isn't touched at all.
  CHECK(!parkedBox(laptop_window, Box{0, 0, 3072, 864}, Box{10, 38, 3052, 816}, Size{1220, 816}));
  const auto glasses_window = *agentArrivalBox(glasses, glasses_area, on_glasses);
  CHECK(same(parkedBox(glasses_window, panel, area, Size{843, 1019}), {10, 38, 1262, 789}));

  // The glasses coming or going reload Hyprland's config (theme, bar), which lays every hidden
  // window out again from its tile's box: on a VM it lost the 2 px border each side and 32 px at the
  // top (950x1154 at 10,36 became 946x1120 at 12,68). Parked at the agent's size, it goes back to it
  // at the next park; without a kept size, a window there is left alone as before.
  const Size kept{1900, 1154};
  const Box vm{0, 0, 1920, 1200};
  const Box vm_area{10, 36, 1900, 1154};
  CHECK(same(parkedBox({12, 68, 1896, 1120}, vm, vm_area, Size{950, 1154}, kept), {10, 36, 1900, 1154}));
  CHECK(!parkedBox({10, 36, 1900, 1154}, vm, vm_area, Size{950, 1154}, kept));
  CHECK(!parkedBox({12, 68, 1896, 1120}, vm, vm_area, Size{950, 1154}));
  CHECK(settled({10, 36, 1900.3, 1153.7}, vm, kept) && !settled({12, 68, 1896, 1120}, vm, kept));
  // Kept through a move to another screen too, over the size it drifted to.
  CHECK(same(parkedBox({12, 68, 1896, 1120}, glasses, glasses_area, Size{1220, 816}, kept),
             {1717, 38, 1900, 1154}));

  // A user's window is untouched: one the user hides keeps its tile, one opened tiles at the row's
  // or dwindle's usual size (half the laptop, 40% columns on the glasses), as before.
  CHECK(!parkedBox({10, 38, 843, 1019}, panel, area, Size{843, 1019}));
  CHECK(same(parkedBox({0, 0, -10, -10}, panel, area, Size{843, 1019}), {10, 38, 843, 1019}));
  CHECK(row::Settings{}.laptop_width == 0.50 && row::Settings{}.width == 0.40);
}

// The Map's agent cursor: where a window-local mark lands on its card, and its fade.
void TestAgentCursor() {
  using omarchy::canvas::fitWindowInCard;
  using omarchy::canvas::windowPointOnCard;
  namespace agent = omarchy::canvas::agent;
  const auto near = [](double a, double b) { return std::abs(a - b) < 1e-9; };

  // A window the card's shape: one scale, its top-left on the content's.
  const holodesk::canvas::Bounds content{100, 50, 400, 300};
  auto fit = fitWindowInCard(content, 1600, 1200);
  CHECK(near(fit.scale_x, 0.25) && near(fit.scale_y, 0.25));
  auto p = windowPointOnCard(content, fit, {640, 360});
  CHECK(near(p.x, 260) && near(p.y, 140));
  p = windowPointOnCard(content, fit, {0, 0});
  CHECK(near(p.x, 100) && near(p.y, 50));
  // Within 15% of the card's shape it is stretched to fit, each axis on its own.
  fit = fitWindowInCard(content, 1600, 1300);
  CHECK(near(fit.scale_x, 0.25) && near(fit.scale_y, 300.0 / 1300.0));
  p = windowPointOnCard(content, fit, {1600, 1300});  // the far corner is the content's
  CHECK(near(p.x, content.right()) && near(p.y, content.bottom()));
  // Further off it covers the card (the larger scale), cropped right or below.
  fit = fitWindowInCard(content, 800, 1200);
  CHECK(near(fit.scale_x, 0.5) && near(fit.scale_y, 0.5));
  p = windowPointOnCard(content, fit, {400, 1000});
  CHECK(near(p.x, 300) && near(p.y, 550) && !content.contains(p));  // in the cropped part
  // A window with no size yet doesn't divide by zero.
  fit = fitWindowInCard(content, 0, 0);
  CHECK(std::isfinite(fit.scale_x) && std::isfinite(fit.scale_y));

  // The cursor ring as Hyprland draws it: whole device pixels of stroke, its middle at
  // kCursorRadius, at any monitor scale.
  for (const double scale : {1.0, 1.25, 2.0}) {
    const auto ring = agent::cursorRing(scale);
    const double device_stroke = ring.stroke * scale;
    CHECK(near(device_stroke, std::round(agent::kCursorStroke * scale)));
    CHECK(near(ring.inner + ring.stroke / 2.0, agent::kCursorRadius));
    CHECK(ring.inner > 0);
  }
  CHECK(near(agent::cursorRing(1.0).stroke, 2.0) && near(agent::cursorRing(1.0).inner, 4.5));
  CHECK(near(agent::cursorRing(1.25).stroke, 2.4) && near(agent::cursorRing(1.25).inner, 4.3));
  CHECK(near(agent::cursorRing(2.0).stroke, 2.0) && near(agent::cursorRing(2.0).inner, 4.5));

  // The cursor is opaque at the mark and fades out over kMarkFadeMs, without a hard edge.
  agent::ClaimStore s;
  s.mark(0xa, "claude", agent::Point{10, 20}, 1000);
  const auto& c = *s.find(0xa);
  CHECK(near(agent::markCursorAlpha(c, 1000), 1.0));
  const double half = agent::markCursorAlpha(c, 1000 + agent::kMarkFadeMs / 2);
  CHECK(near(half, 0.5));
  CHECK(agent::markCursorAlpha(c, 1000 + agent::kMarkFadeMs * 0.1) > 0.95);
  CHECK(agent::markCursorAlpha(c, 1000 + agent::kMarkFadeMs * 0.9) < 0.05);
  CHECK(agent::markCursorAlpha(c, 1000 + agent::kMarkFadeMs * 0.9) > 0.0);
  CHECK(agent::markCursorAlpha(c, 1000 + agent::kMarkFadeMs) == 0.0);
  CHECK(agent::markCursorAlpha(c, 1000 + 60000) == 0.0);
  // A later mark starts it over; a mark with no point, or a claim with no mark, has no cursor.
  s.mark(0xa, "claude", agent::Point{30, 40}, 9000);
  CHECK(near(agent::markCursorAlpha(*s.find(0xa), 9000), 1.0));
  s.mark(0xa, "claude", std::nullopt, 9500);
  CHECK(agent::markCursorAlpha(*s.find(0xa), 9500) == 0.0);
  s.claim(0xb, "claude", 9500);
  CHECK(agent::markCursorAlpha(*s.find(0xb), 9500) == 0.0);
}

// Every outline from one description (outline.hpp): the Map's selection, an agent's window, the
// tour's highlight. These pin the pixels each drew before they shared it.
void TestOutline() {
  namespace ol = omarchy::canvas::outline;
  using ol::Paint;
  // A Map card: selected full in the active colours, the rest a hairline in the inactive ones;
  // an agent's card as its window shows in focus mode, full, whether selected or not.
  CHECK(ol::forCard(true, nullptr).paint == Paint::kActive && ol::forCard(true, nullptr).full);
  CHECK(ol::forCard(false, nullptr).paint == Paint::kInactive && !ol::forCard(false, nullptr).full);
  // A group's card: a solid frame in its title bar's colour, full width, whatever the bar's alpha;
  // picked, selected or a drop target, a window card's highlight.
  const auto frame = ol::forGroupCard(false, 0x24283B80u);
  CHECK(frame.paint == Paint::kFixed && frame.rgba == 0x24283BFFu && frame.full && !frame.label);
  CHECK(ol::forGroupCard(true, 0x24283BFFu) == ol::forCard(true, nullptr));
  namespace ag = omarchy::canvas::agent;
  ag::ClaimStore claims;
  claims.claim(0x2, "claude", 0);
  const ag::Claim& named = *claims.find(0x2);
  const auto agent_card = ol::forCard(false, &named);
  CHECK(agent_card.paint == Paint::kWindow && agent_card.full && agent_card.fallback == Paint::kInactive);
  CHECK(ol::forCard(true, &named).fallback == Paint::kActive);
  CHECK(!ol::forCard(true, nullptr).label && ol::forCard(true, nullptr).gap == 0.0);

  // A window in focus mode: only an agent's is tapestry's to colour, in its agent's ring. Its window
  // and card carry its name on a tab in its colours, white on the deep shade: every claim has one.
  CHECK(!ol::forWindow(nullptr).has_value());
  const auto named_ring = ol::forWindow(&named);
  CHECK(named_ring && named_ring->paint == Paint::kFixed && named_ring->full);
  CHECK(named_ring->rgba == ag::colourOf(named).ring);
  CHECK(named_ring->label && named_ring->label->style == ol::LabelStyle::kTab);
  CHECK(named_ring->label->text == "claude" && named_ring->label->fill == ag::colourOf(named).tab);
  CHECK(named_ring->label->edge == ag::colourOf(named).ring && named_ring->label->ink == 0xFFFFFFFFu);
  CHECK(ol::forCard(false, &named).label == named_ring->label);

  // The tour's: 4 px out, 3 px wide (2 device px at least), active colours, its label.
  const omarchy::canvas::tour::Rect screen{0, 0, 1920, 1200};
  const auto tour = ol::forTour("Your terminal", screen);
  CHECK(tour.paint == Paint::kActive && near(tour.gap, 4.0) && near(tour.width, 3.0));
  CHECK(tour.label && tour.label->text == "Your terminal" && tour.label->visible == screen);
  CHECK(!ol::forTour("", screen).label.has_value());

  // Strokes, device px, as each was drawn: a full card border round(B * s), a hairline
  // floor(B * s / 2), the tour round(3 * s); never under one device px (two for the tour).
  for (const double scale : {0.5, 1.0, 1.25, 1.5, 2.0, 3.0}) {
    for (const double border : {0.0, 1.0, 2.0, 3.0, 5.0}) {
      CHECK(ol::strokePx(ol::forCard(true, nullptr), border, scale) ==
            std::max(1, static_cast<int>(std::llround(border * scale))));
      CHECK(ol::strokePx(ol::forCard(false, nullptr), border, scale) ==
            std::max(1, static_cast<int>(std::floor(border * scale / 2.0))));
      CHECK(ol::strokePx(tour, border, scale) == std::max(2, static_cast<int>(std::llround(3.0 * scale))));
    }
  }

  // The ring: a card's on its box, its corners the canvas rounding (no more than half a side);
  // the tour's grown by the gap, its corners by the gap too.
  const auto card_ring = ol::ringAround(ol::forCard(true, nullptr), 100, 50, 400, 300, 12);
  CHECK(near(card_ring.x, 100) && near(card_ring.y, 50) && near(card_ring.w, 400) && near(card_ring.h, 300));
  CHECK(near(card_ring.radius, 12));
  CHECK(near(ol::ringAround(ol::forCard(true, nullptr), 0, 0, 16, 10, 12).radius, 5));
  const auto tour_ring = ol::ringAround(tour, 100, 50, 400, 300, 12);
  CHECK(near(tour_ring.x, 96) && near(tour_ring.y, 46) && near(tour_ring.w, 408) && near(tour_ring.h, 308));
  CHECK(near(tour_ring.radius, 16));
  // Square windows (the system's corners): square rings, the tour's too, gap or not.
  CHECK(near(ol::ringAround(ol::forCard(true, nullptr), 100, 50, 400, 300, 0).radius, 0));
  const auto square_tour = ol::ringAround(tour, 100, 50, 400, 300, 0);
  CHECK(near(square_tour.radius, 0) && near(square_tour.x, 96) && near(square_tour.w, 408));
  CHECK(ol::forTour("x", screen).label->style == ol::LabelStyle::kCornerPill);

  // A tab stands on the ring's top edge, starting past the rounded corner, its bottom on the ring,
  // as wide as the name plus the dot and padding.
  const ol::Rect outer{100, 200, 400, 300};
  const auto tab = ol::labelTab(outer, 12, 50);
  CHECK(tab.has_value());
  CHECK(near(tab->box.x, 112) && near(tab->box.y + tab->box.h, 200) && near(tab->box.h, ol::kTabHeight));
  CHECK(near(tab->box.w, 2 * ol::kTabPadX + ol::kTabPip + ol::kTabPipGap + 50));
  CHECK(near(tab->text_x, tab->pip.x + ol::kTabPip + ol::kTabPipGap));
  CHECK(near(tab->pip.y + tab->pip.h / 2, tab->box.y + tab->box.h / 2));  // the dot is centred
  CHECK(near(ol::labelTab(outer, 0, 50)->box.x, 100));                    // square corners: flush
  // A long name is held to the straight top edge (and cut off with an ellipsis there).
  const auto room = ol::tabTextRoom(outer, 12);
  CHECK(room && near(*room, 400 - 24 - 2 * ol::kTabPadX - ol::kTabPip - ol::kTabPipGap));
  const auto wide = ol::labelTab(outer, 12, 5000);
  CHECK(near(wide->box.x + wide->box.w, 100 + 400 - 12) && near(wide->text_max_w, *room));
  // A window too narrow for any of the name gets no tab.
  CHECK(!ol::labelTab({0, 0, 40, 40}, 12, 30).has_value());
  CHECK(!tab->go);
  // With a go-to button: a square as tall as the tab closes it on the right, after the name's
  // padding, and the name has that much less room.
  const auto go_tab = ol::labelTab(outer, 12, 50, true);
  CHECK(go_tab && go_tab->go && near(go_tab->box.w, tab->box.w + ol::kTabGoWidth));
  CHECK(near(go_tab->go->x + go_tab->go->w, go_tab->box.x + go_tab->box.w) && near(go_tab->go->w, ol::kTabGoWidth) &&
        near(go_tab->go->y, go_tab->box.y) && near(go_tab->go->h, ol::kTabHeight));
  CHECK(near(*ol::tabTextRoom(outer, 12, true), *room - ol::kTabGoWidth));
  const auto go_wide = ol::labelTab(outer, 12, 5000, true);
  CHECK(near(go_wide->box.x + go_wide->box.w, 100 + 400 - 12));  // still held to the straight edge
  CHECK(ol::contains(*go_tab->go, go_tab->go->x + 1, go_tab->go->y + 1) &&
        !ol::contains(*go_tab->go, go_tab->go->x - 1, go_tab->go->y + 1));
  // The label carries whether it has the button; forCard and forWindow pass it on.
  namespace ag2 = omarchy::canvas::agent;
  ag2::ClaimStore claims2;
  claims2.claim(0x9, "trip", 0);
  CHECK(!ol::forWindow(claims2.find(0x9))->label->go && ol::forWindow(claims2.find(0x9), true)->label->go);
  CHECK(ol::forCard(false, claims2.find(0x9), true).label->go && !ol::forCard(true, nullptr, true).label);
}

// Each agent its own colour (agent::ClaimStore): its windows share it, agents working at once
// never do (up to the palette's size), and an agent alone gets the same one each time.
void TestAgentColours() {
  namespace ag = omarchy::canvas::agent;
  // Every tab carries white text at 4.5:1 or better.
  const auto lin = [](uint32_t c) {
    const double v = c / 255.0;
    return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
  };
  const auto luminance = [&](uint32_t rgba) {
    return 0.2126 * lin((rgba >> 24) & 0xFF) + 0.7152 * lin((rgba >> 16) & 0xFF) + 0.0722 * lin((rgba >> 8) & 0xFF);
  };
  for (const auto& c : ag::kAgentPalette) CHECK(1.05 / (luminance(c.tab) + 0.05) >= 4.5);

  ag::ClaimStore s;
  s.claim(0x1, "claude", 0);
  s.claim(0x2, "claude", 0);
  s.claim(0x3, "claude", 0);
  s.claim(0x4, "codex", 0);
  s.claim(0x5, "research", 0);
  CHECK(s.find(0x1)->colour == s.find(0x2)->colour && s.find(0x2)->colour == s.find(0x3)->colour);
  CHECK(s.find(0x4)->colour != s.find(0x1)->colour);
  CHECK(s.find(0x5)->colour != s.find(0x1)->colour && s.find(0x5)->colour != s.find(0x4)->colour);
  // A mark by the same agent keeps the agent and its colour.
  const auto before = s.find(0x4)->colour;
  s.mark(0x4, "codex", ag::Point{1, 2}, 10);
  CHECK(s.find(0x4)->agent == "codex" && s.find(0x4)->colour == before);
  // Renamed, a window takes its new agent's colour.
  s.claim(0x3, "codex", 20);
  CHECK(s.find(0x3)->colour == s.find(0x4)->colour);

  // An agent alone gets its name's colour, every time.
  ag::ClaimStore alone;
  alone.claim(0x9, "claude", 0);
  CHECK(alone.find(0x9)->colour == ag::nameHash("claude") % ag::kAgentPalette.size());
  alone.release(0x9);
  alone.claim(0xa, "claude", 50);
  CHECK(alone.find(0xa)->colour == ag::nameHash("claude") % ag::kAgentPalette.size());

  // As many agents as colours: all different. One more shares, and still has a colour.
  ag::ClaimStore many;
  std::set<std::size_t> seen;
  for (std::size_t i = 0; i < ag::kAgentPalette.size(); ++i) {
    many.claim(0x100 + i, "agent-" + std::to_string(i), 0);
    seen.insert(many.find(0x100 + i)->colour);
  }
  CHECK(seen.size() == ag::kAgentPalette.size());
  many.claim(0x200, "one-more", 0);
  CHECK(many.find(0x200)->colour < ag::kAgentPalette.size());
  // When an agent's last window goes, its colour is free for the next.
  const auto freed = many.find(0x100)->colour;
  many.release(0x200);
  many.release(0x100);
  many.claim(0x300, "late", 0);
  CHECK(many.find(0x300)->colour == freed);
}

// A dialog an agent's app opens, drawn on its Map-only window's card.
void TestAgentDialogOnCard() {
  using omarchy::canvas::CardFit;
  using omarchy::canvas::dialogBoxOnCard;
  const auto near = [](double a, double b) { return std::abs(a - b) < 1e-9; };
  const auto inside = [](const holodesk::canvas::Bounds& box, const holodesk::canvas::Bounds& in) {
    return box.width >= 0 && box.height >= 0 && box.x >= in.x - 1e-9 && box.y >= in.y - 1e-9 &&
           box.right() <= in.right() + 1e-9 && box.bottom() <= in.bottom() + 1e-9;
  };

  // At the window's own scale on the card, centred on its content.
  const holodesk::canvas::Bounds content{100, 50, 400, 300};
  auto box = dialogBoxOnCard(content, CardFit{0.25, 0.25}, 800, 600);
  CHECK(near(box.width, 200) && near(box.height, 150));
  CHECK(near(box.x, 200) && near(box.y, 125));

  // Larger than the content less 12 px a side: shrunk uniformly to fit, still centred.
  box = dialogBoxOnCard(content, CardFit{0.25, 0.25}, 2000, 800);
  CHECK(near(box.width, 376) && near(box.height, 150.4));
  CHECK(near(box.x, 112) && near(box.y, 50 + (300 - 150.4) / 2));
  CHECK(near(box.width / box.height, 2000.0 / 800.0));

  // A tiny card keeps a smaller margin, never a negative one.
  const holodesk::canvas::Bounds tiny{0, 0, 40, 24};
  box = dialogBoxOnCard(tiny, CardFit{0.25, 0.25}, 800, 600);
  CHECK(near(box.width, 24) && near(box.height, 18));
  CHECK(near(box.x, 8) && near(box.y, 3));

  // A window stretched to its card (fitWindowInCard): the dialog takes the same stretch.
  box = dialogBoxOnCard(content, CardFit{0.25, 0.3}, 400, 400);
  CHECK(near(box.width, 100) && near(box.height, 120));
  CHECK(near(box.x, 250) && near(box.y, 140));

  // Drawn into its box the way any window is drawn into a card (fitWindowInCard), the dialog gets
  // the window's own fit times one uniform factor (1, or the shrink): its proportions are kept.
  using omarchy::canvas::fitWindowInCard;
  for (const auto& fit : {CardFit{0.25, 0.25}, CardFit{0.25, 0.27}, CardFit{1.3, 1.2}}) {
    for (const auto& [w, h] : {std::pair{800.0, 600.0}, std::pair{2000.0, 800.0}, std::pair{300.0, 2400.0}}) {
      const auto drawn = fitWindowInCard(dialogBoxOnCard(content, fit, w, h), w, h);
      const double k = drawn.scale_x / fit.scale_x;
      CHECK(k > 0 && k <= 1 + 1e-9);
      CHECK(near(drawn.scale_y / fit.scale_y, k));
    }
  }

  // Whatever the sizes, even NaN, the box lies inside the content and is centred on it.
  const double nan = std::nan("");
  for (const auto& in : {content, tiny, holodesk::canvas::Bounds{5, 5, 0, 0},
                         holodesk::canvas::Bounds{0, 0, 3, 1000}}) {
    for (const auto& [w, h] : {std::pair{0.0, 0.0}, std::pair{1.0, 1.0}, std::pair{5000.0, 10.0},
                               std::pair{10.0, 5000.0}, std::pair{-20.0, 300.0},
                               std::pair{nan, 300.0}, std::pair{400.0, nan}}) {
      for (const double s : {0.0, 0.1, 1.0, 3.0, nan}) {
        const auto b = dialogBoxOnCard(in, CardFit{s, s * 1.1}, w, h);
        CHECK(inside(b, in));
        CHECK(near(b.x + b.width / 2, in.x + in.width / 2));
        CHECK(near(b.y + b.height / 2, in.y + in.height / 2));
      }
    }
  }
}

// Whether an agent dialog's window is in view, and where the dialog sits on its tile.
void TestAgentDialogOnTile() {
  using holodesk::canvas::Bounds;
  using omarchy::canvas::centredInArea;
  using omarchy::canvas::kDialogHideBelowShare;
  using omarchy::canvas::kDialogShowFromShare;
  using omarchy::canvas::nextOutOfView;
  using omarchy::canvas::tileShare;
  const auto near = [](double a, double b) { return std::abs(a - b) < 1e-9; };
  const Bounds screen{0, 0, 1280, 800};

  // The share of the smaller of tile and screen: a tile wider than the screen covering it is all
  // in view; one scrolled off the right edge (the live test's x=1282) none of it.
  CHECK(near(*tileShare({-500, 0, 3000, 800}, screen), 1.0));
  CHECK(near(*tileShare({647, 38, 621, 750}, screen), 1.0));
  CHECK(near(*tileShare({1282, 38, 621, 750}, screen), 0.0));
  CHECK(near(*tileShare({1280 - 310.5, 38, 621, 750}, screen), 0.5));
  CHECK(!tileShare({0, 0, 0, 0}, screen).has_value());

  // Hidden below 40%, shown from 60%, as it was in between (a swipe resting near half).
  CHECK(!nextOutOfView(false, std::nullopt) && !nextOutOfView(true, std::nullopt));
  CHECK(nextOutOfView(false, 0.39) && nextOutOfView(true, 0.39));
  CHECK(!nextOutOfView(false, kDialogHideBelowShare) && nextOutOfView(true, kDialogHideBelowShare));
  CHECK(!nextOutOfView(false, 0.5) && nextOutOfView(true, 0.5));
  CHECK(!nextOutOfView(false, kDialogShowFromShare) && !nextOutOfView(true, kDialogShowFromShare));

  // Centred on the tile (the live test: probe tile [647,38] 621x750, chooser 875x600, work area
  // below a 38 px bar), kept inside the work area; one larger than it keeps its top left there.
  const Bounds area{0, 38, 1280, 762};
  auto at = centredInArea({647, 38, 621, 750}, 875, 600, area);
  CHECK(near(at.x, 405) && near(at.y, 113));
  at = centredInArea({100, 100, 400, 400}, 200, 100, area);
  CHECK(near(at.x, 200) && near(at.y, 250));
  at = centredInArea({0, 38, 1280, 762}, 2000, 900, area);
  CHECK(near(at.x, 0) && near(at.y, 38));
}

void TestTourEvents() {
  using namespace omarchy::canvas::tour;
  CHECK(eventData("map-open", 3) == "map-open,3");
  CHECK(eventData("map-close", 2, {"super-pick", "a1", "b2"}) == "map-close,2,super-pick,a1,b2");
  CHECK(address(0x55d0beefULL) == "55d0beef");
  CHECK(leaveName(Leave::kPick) == "pick");
  CHECK(leaveName(Leave::kSuperPick) == "super-pick");
  CHECK(leaveName(Leave::kMarquee) == "marquee");
  CHECK(leaveName(Leave::kDismiss) == "dismiss");
  CHECK(leaveName(Leave::kLaunch) == "launch");
  CHECK(leaveName(Leave::kNotification) == "notification");
  CHECK(cardsJson("eDP-1", false, {}) == R"({"monitor":"eDP-1","map_open":false,"cards":[]})");
  CHECK(cardsJson("eDP-1", true, {{"a1", 10.4, 20, 300, 200, true}, {"b2", 0, 0, 1, 1, false}}) ==
        R"({"monitor":"eDP-1","map_open":true,"cards":[)"
        R"({"address":"a1","x":10,"y":20,"w":300,"h":200,"selected":true},)"
        R"({"address":"b2","x":0,"y":0,"w":1,"h":1,"selected":false}]})");

  // The tour's highlights: the whole set each time, refused whole when any entry is bad.
  auto h = parseHighlights("0xAB12=1; cd=Drag the top ;");
  const Highlight first{"ab12", "1"}, second{"cd", "Drag the top"};
  CHECK(h && h->size() == 2 && (*h)[0] == first && (*h)[1] == second);
  CHECK(parseHighlights("") && parseHighlights("")->empty());
  CHECK(parseHighlights(" clear ") && parseHighlights("clear")->empty());
  CHECK(parseHighlights("ab=") && (*parseHighlights("ab="))[0].label.empty());
  CHECK(!parseHighlights("ab"));
  CHECK(!parseHighlights("xyz=1"));
  CHECK(!parseHighlights("=1"));
  CHECK(!parseHighlights("ab=1;zz=2"));
  CHECK(!parseHighlights("ab=" + std::string(33, 'x')));
  CHECK(!parseHighlights("ab=a\x01b"));
  CHECK(!parseHighlights("1=a;2=a;3=a;4=a;5=a;6=a;7=a;8=a;9=a"));
  CHECK(parseHighlights("1=a;2=a;3=a;4=a;5=a;6=a;7=a;8=a"));
}

void TestTourPillAndArrivals() {
  using namespace omarchy::canvas::tour;
  const Rect screen{0, 0, 1920, 1200};
  // In view: the box's top-left corner, inset.
  auto p = pillPlace({100, 200, 400, 300}, 40, 40, 12, screen);
  CHECK(p && *p == (Rect{112, 212, 40, 40}));
  // A card partly off the left edge keeps its pill on screen, inside what shows of the card.
  p = pillPlace({-373, 348, 645, 413}, 40, 40, 12, screen);
  CHECK(p && p->x == 12 && p->y == 360);
  // Off the top too.
  p = pillPlace({500, -100, 400, 300}, 40, 40, 12, screen);
  CHECK(p && p->x == 512 && p->y == 12);
  // Inside the glasses' safe area, not just the screen.
  p = pillPlace({-50, 300, 400, 300}, 40, 40, 12, {81, 53, 3072 - 162, 864 - 106});
  CHECK(p && p->x == 93 && p->y == 312);
  // A sliver in view: the pill stays at the near edge rather than past the far one.
  p = pillPlace({-390, 300, 400, 300}, 40, 40, 12, screen);
  CHECK(p && p->x == 12);
  // Wholly off screen: no pill.
  CHECK(!pillPlace({-500, 300, 400, 300}, 40, 40, 12, screen));
  CHECK(!pillPlace({100, 1300, 400, 300}, 40, 40, 12, screen));

  Arrivals a;
  CHECK(a.empty() && !a.add("", 0));
  CHECK(a.add("Tapestry practice 1", 0) && a.add("Tapestry practice 2", 0));
  CHECK(!a.take("Tapestry practice 3", 100));
  CHECK(a.take("Tapestry practice 1", 100));
  CHECK(!a.take("Tapestry practice 1", 200));  // one window per request
  CHECK(!a.take("Tapestry practice 2", kArrivalTtlMs + 1));  // lapsed
  CHECK(a.empty());
  for (int i = 0; i < 16; ++i) CHECK(a.add("t", 0));
  CHECK(!a.add("t", 0));
}

void TestRowMinWidths() {
  using omarchy::canvas::row::atLeastMinWidths;
  // The laptop's two-window split (640 each on 1280): the welcome window asks for 832.
  std::vector<double> mins{0, 832};
  auto w = atLeastMinWidths({640, 640}, mins, 1280);
  CHECK(w.size() == 2 && near(w[0], 640) && near(w[1], 832));
  // Never wider than the view.
  mins = {2000};
  w = atLeastMinWidths({1280}, mins, 1280);
  CHECK(near(w[0], 1280));
  // A minimum below the column's width, none, or a missing entry changes nothing.
  mins = {300, -1};
  w = atLeastMinWidths({640, 640, 640}, mins, 1280);
  CHECK(near(w[0], 640) && near(w[1], 640) && near(w[2], 640));
}

void TestRowMaxSizeWatch() {
  omarchy::canvas::row::MaxSizeWatch<int> watch;
  CHECK(!watch.changed(1, 640, 400));   // first sighting: what the row used
  CHECK(!watch.changed(1, 640, 400));   // the same again
  CHECK(watch.changed(1, 640, 720));    // the checklist loaded: taller
  CHECK(!watch.changed(1, 640, 720));
  CHECK(watch.changed(1, 0, 0));        // no maximum any more
  CHECK(!watch.changed(2, 0, 0));       // another window, first sighting
  watch.forget(1);
  CHECK(!watch.changed(1, 640, 400));   // a window gone and back starts afresh
}

void TestRowMaxSize() {
  using omarchy::canvas::row::withinMaxSize;
  // Half the screen at most: centered in a whole-view column.
  auto p = withinMaxSize({0, 40, 1600, 960}, 800, 480);
  CHECK(near(p.x, 400) && near(p.y, 280) && near(p.w, 800) && near(p.h, 480));
  // No limit (0, or infinite), or one larger than the place: unchanged.
  p = withinMaxSize({10, 20, 300, 200}, 0, 0);
  CHECK(near(p.x, 10) && near(p.y, 20) && near(p.w, 300) && near(p.h, 200));
  p = withinMaxSize({10, 20, 300, 200}, std::numeric_limits<double>::infinity(), 900);
  CHECK(near(p.w, 300) && near(p.h, 200));
  // One side only.
  p = withinMaxSize({0, 0, 1000, 800}, 0, 400);
  CHECK(near(p.x, 0) && near(p.w, 1000) && near(p.y, 200) && near(p.h, 400));
}

// ---- Window groups: levels and the group tree --------------------------------------------------

// The tree is whole: every window and group in exactly one level, the parents acyclic, no empty
// group. Reports what is wrong, so a failure says which op broke it.
void CheckTree(const WorkspaceCanvasState& ws, int line) {
  const auto problem = ws.checkGroupTree();
  if (!problem.empty()) std::fprintf(stderr, "group tree (line %d): %s\n", line, problem.c_str());
  check(problem.empty(), "checkGroupTree().empty()", line);
}
#define CHECK_TREE(ws) CheckTree(ws, __LINE__)

void TestGroupCardIds() {
  CHECK(!isGroupCard(1) && !isGroupCard(0xEFFF'FFFF'FFFF'FFFFULL));
  CHECK(isGroupCard(groupCardId(1)) && isGroupCard(kGroupCardBase));
  CHECK(groupOfCard(groupCardId(7)) == 7);
  CHECK(groupOfCard(4001) == 0);
  CHECK(groupDisplayTitle("") == "Untitled group");
  CHECK(groupDisplayTitle("Reading") == "Reading");
}

// Four windows; the two on the left become a group. The group's card takes their place at a fixed
// size, they keep their arrangement inside the group's own Map, and the top level's Map is still
// the one shown.
void TestCreateGroup() {
  using holodesk::canvas::Bounds;
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {4001, 4002, 4003, 4004}) CHECK(ws.admitWindow(w, /*tiled=*/w != 4004, 10));
  CHECK(ws.viewedLevel() == kTopLevel);
  CHECK(ws.levelOf(4001) == std::optional<LevelId>(kTopLevel));
  const Bounds a = *ws.itemBounds(4001), b = *ws.itemBounds(4002);
  const double gap = ws.engine().policy().map_gap;

  // Nothing to group, or items that aren't at that level: no group.
  CHECK(ws.createGroup(kTopLevel, {}, 20) == 0);
  CHECK(ws.createGroup(kTopLevel, {9999}, 20) == 0);
  CHECK(ws.createGroup(5, {4001}, 20) == 0);
  CHECK(ws.groups().empty());

  const GroupId g = ws.createGroup(kTopLevel, {4001, 4002}, 30);
  CHECK(g == 1);
  CHECK_TREE(ws);
  CHECK(ws.viewedLevel() == kTopLevel);
  CHECK(ws.groups() == std::vector<GroupId>{g});
  CHECK(ws.groupParent(g) == std::optional<LevelId>(kTopLevel));
  CHECK(ws.groupsAt(kTopLevel) == std::vector<GroupId>{g});
  CHECK(ws.groupTitle(g).empty());
  CHECK(ws.levelOf(4001) == std::optional<LevelId>(g) && ws.levelOf(4002) == std::optional<LevelId>(g));
  CHECK(ws.levelOf(groupCardId(g)) == std::optional<LevelId>(kTopLevel));
  // The windows stay what Hyprland tiles and hides.
  CHECK(ws.ownsWindow(4001) && ws.activeWindows().contains(4001) && ws.isHiddenWindow(4004));
  // The top level's Map: the group's card and the two windows left, no card for a grouped window.
  CHECK(holodesk::canvas::WindowCard(ws.engine().layout(), 4001) == nullptr);
  const auto top = ws.levelItems(kTopLevel);
  CHECK(std::set<WindowId>(top.begin(), top.end()) == std::set<WindowId>({4003, 4004, groupCardId(g)}));
  const auto members = ws.groupMembers(g);
  CHECK(std::set<WindowId>(members.begin(), members.end()) == std::set<WindowId>({4001, 4002}));
  CHECK(ws.levelWindows(kTopLevel) == std::vector<WindowId>({4003, 4004}) ||
        ws.levelWindows(kTopLevel) == std::vector<WindowId>({4004, 4003}));

  // The group's card: fixed size, clear of every card, near where its members were.
  const Bounds gc = *ws.itemBounds(groupCardId(g));
  CHECK(gc.width == kGroupCardWidth && gc.height == kGroupCardHeight);
  for (WindowId w : {4003, 4004})
    CHECK(!holodesk::canvas::Intersects(gc, *ws.itemBounds(w), gap - 1e-6));
  // Exactly the free spot nearest the middle of where they were, among the cards that stayed.
  {
    std::vector<Bounds> others;
    for (WindowId w : {4003, 4004})
      others.push_back(holodesk::canvas::MapCollisionFootprint(*holodesk::canvas::WindowCard(ws.engine().layout(), w)));
    const double x0 = std::min(a.x, b.x), x1 = std::max(a.right(), b.right());
    const double y0 = std::min(a.y, b.y), y1 = std::max(a.bottom(), b.bottom());
    const double fh = holodesk::canvas::MapCollisionFootprint({0, gc, {groupCardId(g)}}).height;
    const auto want = nearestFreeSpot(others, (x0 + x1) / 2 - kGroupCardWidth / 2, (y0 + y1) / 2 - kGroupCardHeight / 2,
                                      kGroupCardWidth, kGroupCardHeight, fh, gap);
    CHECK(want && gc == *want);
    // Which is within a card's width of the box around them.
    CHECK(gc.x >= x0 - kGroupCardWidth && gc.right() <= x1 + kGroupCardWidth);
  }

  // Inside: the same arrangement, its left edge at x = 0.
  const Bounds ia = *ws.itemBounds(4001), ib = *ws.itemBounds(4002);
  CHECK(ia.width == a.width && ia.height == a.height && ib.width == b.width);
  CHECK(std::abs((ib.x - ia.x) - (b.x - a.x)) < 1e-6 && std::abs((ib.y - ia.y) - (b.y - a.y)) < 1e-6);
  CHECK(std::abs(std::min(ia.x, ib.x)) < 1e-6);
  const auto* inner = ws.engineFor(g);
  CHECK(inner && inner != &ws.engine());
  CHECK(inner && inner->layout().cards.size() == 2);
  // Grouping asks nothing to close.
  CHECK(ws.takeCloseEffects().empty());

  // Groups nest: the group and a window, grouped again.
  const GroupId outer = ws.createGroup(kTopLevel, {groupCardId(g), 4003}, 40);
  CHECK(outer == 2);
  CHECK_TREE(ws);
  CHECK(ws.groupParent(g) == std::optional<LevelId>(outer));
  CHECK(ws.groupParent(outer) == std::optional<LevelId>(kTopLevel));
  CHECK(ws.levelOf(groupCardId(g)) == std::optional<LevelId>(outer));
  CHECK(ws.isAncestorOrSelf(outer, g) && ws.isAncestorOrSelf(g, g) && !ws.isAncestorOrSelf(g, outer));
  // Items from two levels at once: refused.
  CHECK(ws.createGroup(kTopLevel, {4004, 4001}, 50) == 0);
  CHECK_TREE(ws);

  // Every level's cards, for the agents' `cards`.
  std::map<WindowId, LevelId> seen;
  ws.visitLevelCards([&](LevelId level, const holodesk::canvas::Card& card) {
    for (const auto w : card.windows) seen[w] = level;
  });
  CHECK(seen == (std::map<WindowId, LevelId>{{4001, g}, {4002, g}, {4003, outer}, {groupCardId(g), outer},
                                             {4004, kTopLevel}, {groupCardId(outer), kTopLevel}}));

  CHECK(ws.renameGroup(g, "Reading"));
  CHECK(ws.groupTitle(g) == "Reading");
  CHECK(!ws.renameGroup(99, "x"));
}

// Viewing a group's level swaps its Map into the engine; the working set and hidden windows stay
// the workspace's.
void TestSwapToLevel() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {4101, 4102, 4103}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  const GroupId g = ws.createGroup(kTopLevel, {4101, 4102}, 20);
  ws.setMapOpen(true);
  CHECK(ws.togglePick(4103));
  CHECK(!ws.swapToLevel(42, 30));
  CHECK(ws.picking());
  // Its Map keeps cards unstacked like the top level's: an engine with no stack contexts lets
  // any two cards merge.
  CHECK(ws.engineFor(g)->stack_contexts().contains(4101));
  CHECK(ws.engineFor(g)->stack_contexts().contains(groupCardId(g)));
  CHECK(ws.swapToLevel(g, 30));
  CHECK_TREE(ws);
  CHECK(ws.viewedLevel() == g);
  CHECK(!ws.picking());  // a pick belongs to the level it was made on
  CHECK(ws.engineFor(g) == &ws.engine());
  CHECK(holodesk::canvas::WindowCard(ws.engine().layout(), 4101) != nullptr);
  CHECK(holodesk::canvas::WindowCard(ws.engine().layout(), 4103) == nullptr);
  CHECK(ws.activeWindows() == std::set<WindowId>({4101, 4102, 4103}));
  CHECK(ws.engine().viewport() == ws.engineFor(kTopLevel)->viewport());
  // A drag under way in the level left is cancelled, not carried along.
  const auto view = ws.engine().Project(40);
  CHECK(!view.cards.empty());
  if (!view.cards.empty()) {
    const auto& c = view.cards.front();
    CHECK(ws.engine().PointerDown({c.hits.title.x + 20, c.hits.title.y + 10}, 1, 1, 50));
    ws.engine().PointerMove({c.hits.title.x + 200, c.hits.title.y + 10}, 60);
  }
  CHECK(ws.swapToLevel(kTopLevel, 70));
  CHECK(ws.engineFor(g)->gesture().kind == GestureKind::kIdle);
  CHECK(ws.viewedLevel() == kTopLevel);
  CHECK(holodesk::canvas::WindowCard(ws.engine().layout(), 4103) != nullptr);
  CHECK_TREE(ws);
  // New windows join the level being viewed.
  CHECK(ws.swapToLevel(g, 80));
  CHECK(ws.admitWindow(4104, /*tiled=*/false, 90));
  CHECK(ws.levelOf(4104) == std::optional<LevelId>(g));
  CHECK(holodesk::canvas::WindowCard(ws.engine().layout(), 4104) != nullptr);
  // A window already in some level is never given a second card.
  CHECK(ws.swapToLevel(kTopLevel, 100));
  CHECK(ws.admitWindow(4101, /*tiled=*/false, 110));
  CHECK(ws.isHiddenWindow(4101) && ws.levelOf(4101) == std::optional<LevelId>(g));
  CHECK(holodesk::canvas::WindowCard(ws.engine().layout(), 4101) == nullptr);
  // Or straight into a named level.
  CHECK(ws.admitWindowToLevel(g, 4105, /*tiled=*/false, 120));
  CHECK(ws.levelOf(4105) == std::optional<LevelId>(g));
  CHECK(!ws.admitWindowToLevel(77, 4106, /*tiled=*/false, 130));
  CHECK(!ws.ownsWindow(4106));
  CHECK_TREE(ws);
}

// A card joins a group; never a group into itself or into one inside it.
void TestJoinGroup() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {4201, 4202, 4203, 4204, 4205}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  const GroupId inner = ws.createGroup(kTopLevel, {4201, 4202}, 20);
  const GroupId outer = ws.createGroup(kTopLevel, {groupCardId(inner), 4203}, 30);
  const double gap = ws.engine().policy().map_gap;

  CHECK(ws.joinGroup(4204, inner, 40));
  CHECK_TREE(ws);
  CHECK(ws.levelOf(4204) == std::optional<LevelId>(inner));
  // Clear of the members already there.
  for (WindowId w : {4201, 4202})
    CHECK(!holodesk::canvas::Intersects(*ws.itemBounds(4204), *ws.itemBounds(w), gap - 1e-6));
  CHECK(!ws.joinGroup(4204, inner, 50));               // already in it
  CHECK(!ws.joinGroup(groupCardId(outer), outer, 50));  // itself
  CHECK(!ws.joinGroup(groupCardId(outer), inner, 50));  // a group inside it
  CHECK(!ws.joinGroup(4205, 99, 50));                   // no such group
  CHECK(!ws.joinGroup(9999, inner, 50));                // no such window
  CHECK_TREE(ws);
  // A group joins a sibling group.
  const GroupId side = ws.createGroup(kTopLevel, {4205}, 60);
  CHECK(side != 0 && ws.joinGroup(groupCardId(side), outer, 70));
  CHECK(ws.groupParent(side) == std::optional<LevelId>(outer));
  CHECK_TREE(ws);
  // moveToLevel takes a window from any level to any other, the top one included.
  CHECK(ws.moveToLevel(4201, kTopLevel, 80));
  CHECK(ws.levelOf(4201) == std::optional<LevelId>(kTopLevel));
  CHECK(holodesk::canvas::WindowCard(ws.engineFor(kTopLevel)->layout(), 4201) != nullptr);
  CHECK_TREE(ws);
}

// The minus on a card in a group: up a level, beside the group's card. The last one out leaves
// an empty group, which goes.
void TestLiftItem() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {4301, 4302, 4303, 4304}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  const GroupId inner = ws.createGroup(kTopLevel, {4301, 4302}, 20);
  const GroupId outer = ws.createGroup(kTopLevel, {groupCardId(inner), 4303}, 30);
  const double gap = ws.engine().policy().map_gap;

  CHECK(!ws.liftItem(4304, 40));  // already at the top
  CHECK(!ws.liftItem(groupCardId(outer), 40));
  CHECK(ws.liftItem(4301, 40));
  CHECK_TREE(ws);
  CHECK(ws.levelOf(4301) == std::optional<LevelId>(outer));
  const auto card = *ws.itemBounds(groupCardId(inner)), lifted = *ws.itemBounds(4301);
  CHECK(lifted.x >= card.right());  // beside the group's card
  CHECK(!holodesk::canvas::Intersects(lifted, card, gap - 1e-6));
  CHECK(!holodesk::canvas::Intersects(lifted, *ws.itemBounds(4303), gap - 1e-6));

  // A group goes up too.
  CHECK(ws.liftItem(groupCardId(inner), 50));
  CHECK(ws.groupParent(inner) == std::optional<LevelId>(kTopLevel));
  CHECK_TREE(ws);

  // The last member out of a group being viewed: the group goes, and the view goes to its parent.
  CHECK(ws.swapToLevel(inner, 60));
  CHECK(ws.liftItem(4302, 70));
  CHECK(!ws.hasLevel(inner));
  CHECK(ws.groupsAt(kTopLevel) == std::vector<GroupId>{outer});
  CHECK(ws.viewedLevel() == kTopLevel);
  CHECK(ws.survivingLevel(inner) == kTopLevel);
  CHECK(ws.levelOf(groupCardId(inner)) == std::nullopt);
  CHECK(holodesk::canvas::WindowCard(ws.engine().layout(), groupCardId(inner)) == nullptr);
  CHECK_TREE(ws);
}

// The minus on a group at the top: its members land where it sat, the Map pushed aside for them.
void TestDissolveGroup() {
  using holodesk::canvas::Bounds;
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {4401, 4402, 4403, 4404}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  const GroupId g = ws.createGroup(kTopLevel, {4402, 4403}, 20);
  const GroupId nested = ws.createGroup(g, {4403}, 25);
  CHECK(nested != 0);
  const Bounds card = *ws.itemBounds(groupCardId(g));
  const Bounds a = *ws.itemBounds(4402), b = *ws.itemBounds(groupCardId(nested));
  const double gap = ws.engine().policy().map_gap;

  CHECK(!ws.dissolveGroup(kTopLevel, 30));
  CHECK(!ws.dissolveGroup(99, 30));
  CHECK(ws.dissolveGroup(g, 30));
  CHECK_TREE(ws);
  CHECK(!ws.hasLevel(g));
  CHECK(ws.levelOf(4402) == std::optional<LevelId>(kTopLevel));
  CHECK(ws.groupParent(nested) == std::optional<LevelId>(kTopLevel));
  // Their left edge where the group's card was; their arrangement kept.
  const Bounds a2 = *ws.itemBounds(4402), b2 = *ws.itemBounds(groupCardId(nested));
  CHECK(std::abs(std::min(a2.x, b2.x) - card.x) < 1e-6);
  CHECK(std::abs((b2.x - a2.x) - (b.x - a.x)) < 1e-6 && std::abs(a2.y - a.y) < 1e-6);
  // Nothing overlaps or crowds.
  CHECK(!holodesk::canvas::MapCardsCrowded(ws.engine().layout().cards, gap - 1e-6));
  CHECK(ws.engine().layout().cards.size() == 4);

  // A group being viewed: the view goes to the parent first.
  const GroupId v = ws.createGroup(kTopLevel, {4401, 4404}, 40);
  CHECK(ws.swapToLevel(v, 50));
  CHECK(ws.dissolveGroup(v, 60));
  CHECK(ws.viewedLevel() == kTopLevel);
  CHECK(ws.survivingLevel(v) == kTopLevel);
  CHECK_TREE(ws);
}

// Lookups by window reach the level its card is in, while another level's Map is shown.
void TestGroupedWindowsRoute() {
  using holodesk::canvas::Bounds;
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  CHECK(ws.admitWindow(4501, /*tiled=*/true, 10));
  for (WindowId w : {4502, 4503, 4504}) CHECK(ws.admitWindow(w, /*tiled=*/false, 10, std::pair{900.0, 600.0}));
  CHECK(ws.admitWindow(4505, /*tiled=*/true, 10));
  const GroupId g = ws.createGroup(kTopLevel, {4502, 4503, 4505}, 20);
  const double gap = ws.engine().policy().map_gap;

  // An agent places a grouped Map-only card: in the group's own Map, clear of its members.
  const auto placed = ws.placeCard(4502, 50000, 100, 30);
  CHECK(placed && placed->x == 50000 && ws.isPlaced(4502));
  CHECK(ws.itemBounds(4502) == placed);
  CHECK(ws.cardCentre(4502) &&
        std::abs(ws.cardCentre(4502)->x - (placed->x + placed->width / 2)) < 1e-6);
  CHECK(holodesk::canvas::WindowCard(ws.engine().layout(), 4502) == nullptr);
  CHECK(ws.reapplyPlacements(40) == false);

  // Stowing a grouped working-set window: beside the working set in its own level.
  CHECK(ws.stowWindow(4505, 50));
  CHECK(ws.isHiddenWindow(4505) && ws.levelOf(4505) == std::optional<LevelId>(g));
  CHECK(!holodesk::canvas::Intersects(*ws.itemBounds(4505), *ws.itemBounds(4502), gap - 1e-6));
  CHECK_TREE(ws);

  // A grouped window closing: its card goes from the group's Map, wherever the view is.
  const auto out = ws.removeWindow(4503, 60);
  CHECK(out.removed);
  CHECK(!ws.levelOf(4503));
  CHECK(holodesk::canvas::WindowCard(ws.engineFor(g)->layout(), 4503) == nullptr);
  CHECK_TREE(ws);
  // Last ones out: the group goes, its card with it, up the chain.
  const GroupId outer = ws.createGroup(kTopLevel, {groupCardId(g)}, 70);
  CHECK(outer != 0);
  CHECK(ws.removeWindow(4502, 80).removed);
  CHECK(ws.hasLevel(g) && ws.hasLevel(outer));
  ws.setLevelFocusSet(g, {4505});
  CHECK(ws.levelFocusSet(g) == std::vector<WindowId>{4505});
  CHECK(ws.swapToLevel(g, 85));
  CHECK(ws.removeWindow(4505, 90).removed);
  CHECK(!ws.hasLevel(g) && !ws.hasLevel(outer));
  CHECK(ws.viewedLevel() == kTopLevel);
  CHECK(ws.survivingLevel(g) == kTopLevel);
  CHECK(ws.levelItems(kTopLevel) == std::vector<WindowId>({4501, 4504}) ||
        ws.levelItems(kTopLevel) == std::vector<WindowId>({4504, 4501}));
  CHECK(ws.groups().empty());
  CHECK_TREE(ws);
}

// A group's card is never a window to tile, pick, focus or close.
void TestGroupCardsAreNotWindows() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {4601, 4602, 4603}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  const GroupId g = ws.createGroup(kTopLevel, {4601, 4602}, 20);
  const WindowId gc = groupCardId(g);
  ws.setMapOpen(true);
  CHECK(!ws.togglePick(gc));

  const auto view = ws.engine().Project(100);
  const PresentedCard* group = nullptr;
  const PresentedCard* win = nullptr;
  for (const auto& c : view.cards) {
    if (c.window == gc) group = &c;
    if (c.window == 4603) win = &c;
  }
  CHECK(group && win);
  if (!group || !win) return;
  const auto centre = [](const Bounds& b) { return Point{b.x + b.width / 2, b.y + b.height / 2}; };

  // SUPER+Q over a group's card closes nothing; a close asked of it some other way is dropped.
  CHECK(ws.windowAt(centre(group->bounds), 110) == gc);
  CHECK(!ws.closeWindowAt(centre(group->bounds), 110));
  CHECK(ws.engine().PerformForWindow(gc, holodesk::canvas::Action::kClose, 115));
  CHECK(ws.takeCloseEffects().empty());

  // A SUPER marquee over both picks only the window.
  const Point from{std::min(group->bounds.x, win->bounds.x) - 6, std::min(group->bounds.y, win->bounds.y) - 6};
  const Point to{std::max(group->bounds.right(), win->bounds.right()) + 6,
                 std::max(group->bounds.bottom(), win->bounds.bottom()) + 6};
  CHECK(ws.engine().PointerDown(from, 1, 1, 120));
  ws.engine().PointerMove(to, 130);
  CHECK(ws.pickMarquee(140));
  CHECK(ws.pickedWindows() == std::vector<WindowId>{4603});
  ws.clearPick();

  // A plain marquee over both leaves the Map with only the window.
  CHECK(ws.engine().PointerDown(from, 1, 1, 150));
  ws.engine().PointerMove(to, 160);
  ws.engine().PointerUp(to, 1, 170);
  const auto both = ws.consumeMapSelectionIfReady(170);
  CHECK(both.selection_committed);
  CHECK(both.selected == std::vector<WindowId>{4603});
  CHECK(!ws.mapOpen());

  // The engine focusing a group's card alone leaves nothing to tile: the Map stays open, back in
  // the Map.
  ws.setMapOpen(true);
  CHECK(ws.engine().PerformForWindow(gc, holodesk::canvas::Action::kFocus, 200));
  const auto lone = ws.consumeMapSelectionIfReady(210);
  CHECK(!lone.selection_committed && lone.selected.empty());
  CHECK(ws.mapOpen());
  CHECK(ws.engine().layout().mode == holodesk::canvas::Mode::kMap);
  CHECK(ws.activeWindows() == std::set<WindowId>({4603}));  // as the marquee left it
  CHECK_TREE(ws);
}


// The plugin learns of every change of engine: the level viewed, cards moving between levels,
// and a view the model changed itself because a group it showed went.
// A workspace renumbered while one of its groups is viewed keeps its whole level table: the groups,
// the level viewed, each level's engine, and the count of the sizes published to them, so the next
// publication to any level's engine is taken and its cards drawn. The same sizes again after a level
// switch still go (the engine swapped in lacks the ones published since it was left) but move no
// card; a size that is new does.
void TestRenumberedWorkspaceKeepsItsLevels() {
  using Published = WorkspaceCanvasState::Publication;
  using holodesk::canvas::WindowCard;
  const auto presented = [](holodesk::canvas::CanvasEngine& engine, holodesk::canvas::Id item) {
    const auto frame = engine.Project(1000);
    return std::ranges::any_of(frame.cards,
                               [&](const holodesk::canvas::PresentedCard& c) { return c.window == item; });
  };
  WorkspaceCanvasManager mgr;
  auto* ws = &mgr.ensureState(2, {0, 26, 1280, 774});
  for (WindowId w : {1, 2, 3}) CHECK(ws->admitWindow(w, /*tiled=*/true, 10));
  const GroupId g = ws->createGroup(kTopLevel, {1, 2}, 20);
  CHECK(g != 0);
  ws->setMapOpen(true);
  const std::map<WindowId, std::pair<double, double>> top{{3, {600, 750}}};
  std::map<WindowId, std::pair<double, double>> inside{{1, {600, 750}}, {2, {620, 750}}};
  CHECK(ws->publishNativeSizes(top, 1.0) == Published::kPublished);
  // The group's card is held at its fixed size.
  const auto gc = ws->itemBounds(groupCardId(g));
  CHECK(gc && std::abs(gc->width - kGroupCardWidth) < 0.01 && std::abs(gc->height - kGroupCardHeight) < 0.01);
  CHECK(ws->swapToLevel(g, 30));
  CHECK(ws->publishNativeSizes(inside, 1.0) == Published::kPublished);
  CHECK(ws->swapToLevel(kTopLevel, 40));
  CHECK(ws->publishNativeSizes(top, 1.0) == Published::kRepublished);
  CHECK(ws->publishNativeSizes(top, 1.0) == Published::kUnchanged);
  CHECK(ws->swapToLevel(g, 50));
  CHECK(ws->publishNativeSizes(inside, 1.0) == Published::kRepublished);
  CHECK(ws->publishedSizes().configuration == 4);

  // Another workspace already numbered 12, published more often.
  auto* other = &mgr.ensureState(12, {0, 26, 1280, 774});
  CHECK(other->admitWindow(7, true, 10));
  for (double w = 600; w < 607; ++w)
    CHECK(other->publishNativeSizes({{7, {w, 750}}}, 1.0) == Published::kPublished);

  // 2 becomes 12, replacing it, while the group is viewed: everything moves with it.
  CHECK(mgr.renameWorkspace(2, 12));
  CHECK(mgr.findState(2) == nullptr);
  ws = mgr.findState(12);
  CHECK(ws && !ws->ownsWindow(7));
  CHECK_TREE(*ws);
  CHECK(ws->viewedLevel() == g && ws->hasLevel(g) && ws->groupsAt(kTopLevel) == std::vector<GroupId>{g});
  CHECK(ws->levelOf(1) == std::optional<LevelId>(g) && ws->levelOf(3) == std::optional<LevelId>(kTopLevel));
  CHECK(ws->engineFor(kTopLevel) != nullptr);
  CHECK(ws->publishedSizes().configuration == 4);

  // A window in the group is resized there: taken, and drawn at it.
  inside[2] = {640, 750};
  CHECK(ws->publishNativeSizes(inside, 1.0) == Published::kPublished);
  CHECK(ws->publishedSizes().refusals == 0);
  CHECK(presented(ws->engine(), 2) && std::abs(WindowCard(ws->engine().layout(), 2)->bounds.width - 640) < 0.01);
  // Back at the top, whose engine waited in the level table through the renumbering: taken too.
  CHECK(ws->swapToLevel(kTopLevel, 60));
  CHECK(ws->publishNativeSizes(top, 1.0) == Published::kRepublished);
  CHECK(presented(ws->engine(), 3) && presented(ws->engine(), groupCardId(g)));
  // A terminal opens there: its card gets its size.
  CHECK(ws->admitWindow(4, true, 70));
  CHECK(ws->publishNativeSizes({{3, {600, 750}}, {4, {500, 750}}}, 1.0) == Published::kPublished);
  CHECK(presented(ws->engine(), 4) && std::abs(WindowCard(ws->engine().layout(), 4)->bounds.width - 500) < 0.01);
  CHECK(ws->publishedSizes().refusals == 0);
}

// What the group chrome keeps by workspace number follows a renumbered workspace, and what the
// replaced number kept goes.
void TestRenumberWorkspaceKeys() {
  std::map<WorkspaceId, int> blends{{2, 20}, {12, 120}, {3, 30}};
  renumberWorkspaceKeys(blends, 2, 12);
  CHECK((blends == std::map<WorkspaceId, int>{{12, 20}, {3, 30}}));
  renumberWorkspaceKeys(blends, 12, 12);
  CHECK((blends == std::map<WorkspaceId, int>{{12, 20}, {3, 30}}));
  renumberWorkspaceKeys(blends, 5, 3);  // nothing kept for 5: 3's goes all the same
  CHECK((blends == std::map<WorkspaceId, int>{{12, 20}}));

  using Key = std::pair<WorkspaceId, holodesk::canvas::Id>;
  std::map<Key, double> widths{{{2, 7}, 1.0}, {{2, 8}, 2.0}, {{12, 7}, 9.0}, {{3, 7}, 3.0}};
  renumberWorkspaceKeys(widths, 2, 12);
  CHECK((widths == std::map<Key, double>{{{12, 7}, 1.0}, {{12, 8}, 2.0}, {{3, 7}, 3.0}}));
  renumberWorkspaceKeys(widths, 12, 2);
  CHECK((widths == std::map<Key, double>{{{2, 7}, 1.0}, {{2, 8}, 2.0}, {{3, 7}, 3.0}}));
}

void TestLevelsGeneration() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {4701, 4702, 4703, 4704}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  auto gen = ws.levelsGeneration();
  const auto bumped = [&] {
    const bool changed = ws.levelsGeneration() != gen;
    gen = ws.levelsGeneration();
    return changed;
  };
  const GroupId g = ws.createGroup(kTopLevel, {4701, 4702}, 20);
  CHECK(bumped());
  CHECK(ws.swapToLevel(kTopLevel, 25) && !bumped());  // already there
  CHECK(!ws.joinGroup(groupCardId(g), g, 27) && !bumped());
  CHECK(ws.swapToLevel(g, 30) && bumped());
  CHECK(ws.swapToLevel(kTopLevel, 35) && bumped());
  CHECK(ws.joinGroup(4703, g, 40) && bumped());
  CHECK(ws.liftItem(4703, 50) && bumped());
  const GroupId h = ws.createGroup(kTopLevel, {4703}, 55);
  CHECK(bumped());
  CHECK(ws.dissolveGroup(h, 60) && bumped());

  // A close asked for in a group's Map, not yet taken when the view left it, still comes out.
  CHECK(ws.swapToLevel(g, 70));
  ws.setMapOpen(true);
  CHECK(ws.engine().PerformForWindow(4701, holodesk::canvas::Action::kClose, 75));
  CHECK(ws.swapToLevel(kTopLevel, 80));
  CHECK(ws.takeCloseEffects() == std::vector<WindowId>{4701});
  CHECK(ws.takeCloseEffects().empty());

  // The last tiled window of the group being viewed closes: the group goes, the view goes up,
  // and the plugin is told; where it was is kept with its level.
  CHECK(ws.swapToLevel(g, 90));
  bumped();
  CHECK(ws.removeWindow(4702, 100).removed);
  CHECK(ws.hasLevel(g));
  CHECK(ws.last_closed_level == g && ws.last_closed_centre);
  const auto out = ws.removeWindow(4701, 110);
  CHECK(out.removed && out.view_changed);
  CHECK(!ws.hasLevel(g) && ws.viewedLevel() == kTopLevel && bumped());
  CHECK(ws.last_closed_level == g && ws.survivingLevel(ws.last_closed_level) == kTopLevel);
  CHECK(!ws.removeWindow(4703, 120).view_changed);
  CHECK(ws.last_closed_level == kTopLevel);
  CHECK_TREE(ws);
}

// A move the destination Map refuses (canvas-core holds at most max_cards cards) changes nothing:
// the card goes in first and leaves where it was only once it is in.
void TestRefusedGroupMovesChangeNothing() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  CHECK(ws.admitWindow(4801, /*tiled=*/true, 10));
  CHECK(ws.admitWindow(4802, /*tiled=*/true, 10));
  const GroupId g = ws.createGroup(kTopLevel, {4801, 4802}, 20);
  CHECK(g != 0);
  WindowId next = 4900;
  // The top level's Map, full (new windows would go into the group: it holds every tiled one, so it
  // is the tiled level now, and the one the closed Map views).
  while (ws.admitWindowToLevel(kTopLevel, next, /*tiled=*/false, 30)) ++next;
  const auto cap = ws.engine().policy().max_cards;
  CHECK(cap > 0 && ws.engineFor(kTopLevel)->layout().cards.size() == cap);
  CHECK_TREE(ws);
  const auto gen = ws.levelsGeneration();
  const auto top = ws.engineFor(kTopLevel)->layout();
  const auto inside = ws.engineFor(g)->layout();

  CHECK(!ws.liftItem(4801, 40));
  CHECK(!ws.moveToLevel(4802, kTopLevel, 50));
  CHECK(!ws.dissolveGroup(g, 60));
  CHECK_TREE(ws);
  CHECK(ws.levelOf(4801) == std::optional<LevelId>(g) && ws.levelOf(4802) == std::optional<LevelId>(g));
  CHECK(ws.hasLevel(g) && ws.groupParent(g) == std::optional<LevelId>(kTopLevel));
  CHECK(ws.engineFor(kTopLevel)->layout().cards == top.cards);
  CHECK(ws.engineFor(g)->layout().cards == inside.cards);
  CHECK(ws.levelsGeneration() == gen);
  // Into the group still works: it has room.
  CHECK(ws.joinGroup(4900, g, 70));
  CHECK_TREE(ws);
}

// Random sequences of every op keep the tree whole.
void TestGroupTreeStaysWhole() {
  // How often each op did something, over every run: the runs must reach every op, not only
  // its refusals.
  std::map<std::string, int> done;
  int deepest = 0;
  for (unsigned seed = 1; seed <= 40; ++seed) {
    std::mt19937 rng(seed);
    const auto pick = [&](auto n) { return std::uniform_int_distribution<std::size_t>(0, n - 1)(rng); };
    WorkspaceCanvasManager mgr;
    auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
    WindowId next_window = 7001;
    for (int i = 0; i < 6; ++i) CHECK(ws.admitWindow(next_window++, /*tiled=*/i % 2 == 0, 10));
    double now = 20;
    const auto levels = [&] {
      std::vector<LevelId> out{kTopLevel};
      for (const auto g : ws.groups()) out.push_back(g);
      return out;
    };
    const auto all_items = [&] {
      std::vector<WindowId> out;
      for (const auto l : levels())
        for (const auto i : ws.levelItems(l)) out.push_back(i);
      return out;
    };
    for (int step = 0; step < 180; ++step, now += 10) {
      const auto items = all_items();
      const auto lv = levels();
      std::vector<WindowId> hidden(ws.hiddenWindows().begin(), ws.hiddenWindows().end());
      std::vector<WindowId> tiled(ws.activeWindows().begin(), ws.activeWindows().end());
      // A way out of the Map leaves focus mode showing the tiled level's windows only, exactly the
      // ones its diff says.
      bool left_map = false;
      WorkingSetDiff exit_diff;
      switch (pick(25)) {
        case 0:
          ws.admitWindow(next_window++, pick(2) == 0, now);
          break;
        case 1: {
          std::vector<WindowId> owned(ws.activeWindows().begin(), ws.activeWindows().end());
          owned.insert(owned.end(), ws.hiddenWindows().begin(), ws.hiddenWindows().end());
          if (!owned.empty()) CHECK(ws.removeWindow(owned[pick(owned.size())], now).removed);
          break;
        }
        case 2: {
          const LevelId level = lv[pick(lv.size())];
          auto at = ws.levelItems(level);
          std::shuffle(at.begin(), at.end(), rng);
          if (!at.empty()) at.resize(1 + pick(at.size()));
          const GroupId g = ws.createGroup(level, at, now);
          CHECK((g != 0) == !at.empty());
          done["create"] += g != 0;
          break;
        }
        case 3:
          if (!items.empty() && lv.size() > 1) {
            const WindowId item = items[pick(items.size())];
            const GroupId g = lv[1 + pick(lv.size() - 1)];
            const bool cycle = isGroupCard(item) && ws.isAncestorOrSelf(groupOfCard(item), g);
            const bool ok = ws.joinGroup(item, g, now);
            if (cycle) CHECK(!ok);
            done["join"] += ok;
            done["refused cycle"] += cycle;
          }
          break;
        case 4:
          if (!items.empty()) done["lift"] += ws.liftItem(items[pick(items.size())], now);
          break;
        case 5:
          if (lv.size() > 1) {
            CHECK(ws.dissolveGroup(lv[1 + pick(lv.size() - 1)], now));
            ++done["dissolve"];
          }
          break;
        case 6:  // a raw swap, only while the Map is open: a closed Map views the tiled level
          ws.setMapOpen(true);
          CHECK(ws.swapToLevel(lv[pick(lv.size())], now));
          break;
        case 7:
          if (!items.empty()) done["move"] += ws.moveToLevel(items[pick(items.size())], lv[pick(lv.size())], now);
          break;
        case 8:
          if (lv.size() > 1) CHECK(ws.renameGroup(lv[1 + pick(lv.size() - 1)], "g" + std::to_string(step)));
          break;
        case 9:
          if (!hidden.empty()) {
            const double x = std::uniform_real_distribution<double>(-20000, 20000)(rng);
            const double y = std::uniform_real_distribution<double>(-500, 3500)(rng);
            done["place"] += ws.placeCard(hidden[pick(hidden.size())], x, y, now).has_value();
          }
          break;
        case 10:
          if (!tiled.empty()) done["stow"] += ws.stowWindow(tiled[pick(tiled.size())], now);
          break;
        case 11:
          done["admit to level"] += ws.admitWindowToLevel(lv[pick(lv.size())], next_window++, pick(2) == 0, now);
          break;
        case 12:
          ws.reapplyPlacements(now);
          break;
        case 13:
          if (!hidden.empty()) ws.markShown(hidden[pick(hidden.size())]);  // an agent presents one
          break;
        case 14:
          if (!items.empty()) {
            ws.setMapOpen(true);
            done["pick"] += ws.togglePick(items[pick(items.size())]);
          }
          break;
        case 15:
          ws.openOnTiledLevel(now);
          ws.setMapOpen(true);
          done["up"] += ws.up(now).action == NavAction::kSwitchedLevel;
          break;
        case 16: {
          const auto r = ws.down(now);
          done["down"] += r.action != NavAction::kNone;
          left_map = r.action == NavAction::kCloseMap || r.action == NavAction::kCommitted;
          exit_diff = r.diff;
          break;
        }
        case 17:
          ws.setMapOpen(true);
          done["enter"] += ws.enter(lv[pick(lv.size())], now).action == NavAction::kSwitchedLevel;
          break;
        case 18: {
          const auto r = ws.escape(now);
          done["escape"] += r.action != NavAction::kNone;
          left_map = r.action == NavAction::kCloseMap || r.action == NavAction::kCommitted;
          exit_diff = r.diff;
          break;
        }
        case 19:
          if (!hidden.empty()) {
            const auto r = ws.focusFromOutside(hidden[pick(hidden.size())], now);
            left_map = r.action == NavAction::kCommitted;
            done["focus from outside"] += left_map;
            exit_diff = r.diff;
          }
          break;
        case 20: {
          if (ws.commitPick(now)) {
            exit_diff = ws.consumeMapSelectionIfReady(now);
            left_map = exit_diff.selection_committed;
            done["commit"] += left_map;
          }
          break;
        }
        // An agent's group ops: any items, the working set's refused.
        case 21:
        case 22: {
          auto at = items;
          std::shuffle(at.begin(), at.end(), rng);
          if (at.empty()) break;
          at.resize(1 + pick(std::min<std::size_t>(at.size(), 3)));
          const bool working = std::ranges::any_of(at, [&](WindowId w) { return ws.activeWindows().contains(w); });
          const auto r = pick(2) == 0 ? ws.agentCreateGroup(at, "Agent", now)
                                      : ws.agentMoveItems(lv[pick(lv.size())], at, now);
          if (working) CHECK(r.error == AgentGroupError::kInWorkingSet);
          CHECK(std::ranges::none_of(r.windows, [&](WindowId w) { return !r.ok() && !ws.activeWindows().contains(w); }));
          done["agent group op"] += r.ok();
          break;
        }
        case 23:
          if (lv.size() > 1) {
            const double x = std::uniform_real_distribution<double>(-20000, 20000)(rng);
            const double y = std::uniform_real_distribution<double>(-500, 3500)(rng);
            done["place group"] += ws.agentPlaceGroup(lv[1 + pick(lv.size() - 1)], x, y, now).ok();
          }
          break;
        case 24:
          if (lv.size() > 1) {
            const auto r = ws.agentCloseGroup(lv[1 + pick(lv.size() - 1)]);
            for (const WindowId w : r.windows) CHECK(r.ok() != ws.activeWindows().contains(w));
          }
          break;
      }
      if (left_map) {
        CHECK(!ws.mapOpen());
        for (const WindowId w : ws.activeWindows()) CHECK(ws.levelOf(w) == std::optional<LevelId>(ws.tiledLevel()));
        std::set<WindowId> expect(tiled.begin(), tiled.end());
        for (const WindowId w : exit_diff.to_hide) {
          CHECK(expect.contains(w));  // only a tiled window is hidden
          expect.erase(w);
        }
        expect.insert(exit_diff.to_show.begin(), exit_diff.to_show.end());
        CHECK(ws.activeWindows() == expect);
        // Never an empty desktop while a window is left.
        CHECK(!ws.activeWindows().empty() || ws.hiddenWindows().empty());
      }
      for (const auto g : ws.groups()) {
        int depth = 0;
        for (LevelId l = g; l != kTopLevel && depth < 100; l = ws.groupParent(l).value_or(kTopLevel)) ++depth;
        deepest = std::max(deepest, depth);
      }
      auto problem = ws.checkGroupTree();
      // And every level's Map keeps its cards the Map gap apart.
      for (const auto l : levels())
        if (problem.empty() && holodesk::canvas::MapCardsCrowded(ws.engineFor(l)->layout().cards,
                                                                  ws.engine().policy().map_gap - 1e-6))
          problem = "level " + std::to_string(l) + "'s cards crowd";
      if (!problem.empty()) {
        std::fprintf(stderr, "seed %u step %d: %s\n", seed, step, problem.c_str());
        CHECK(problem.empty());
        break;
      }
    }
  }
  for (const char* op : {"create", "join", "refused cycle", "lift", "dissolve", "move", "place", "stow",
                         "admit to level", "pick", "up", "down", "enter", "escape", "focus from outside",
                         "commit", "agent group op", "place group"}) {
    if (done[op] < 20) std::fprintf(stderr, "group ops: %s only %d times\n", op, done[op]);
    CHECK(done[op] >= 20);
  }
  CHECK(deepest >= 3);
}

// ---- Window groups: moving between levels ------------------------------------------------------

// The windows a diff picked, as a set.
std::set<WindowId> Selected(const WorkingSetDiff& d) { return {d.selected.begin(), d.selected.end()}; }

// The owner's walk: group A at the top holds group B; in B's focus mode with b1, b2 tiled. Up three
// times reaches the top (the third does nothing), down three times comes back to exactly that
// focus mode, through the same Maps.
void TestNavigatorUpAndBackDown() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  const WindowId b1 = 5101, b2 = 5102, b3 = 5103, a1 = 5104, t1 = 5105;
  for (WindowId w : {b1, b2}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  for (WindowId w : {b3, a1, t1}) CHECK(ws.admitWindow(w, /*tiled=*/false, 10));
  CHECK(ws.tiledLevel() == kTopLevel);
  const GroupId B = ws.createGroup(kTopLevel, {b1, b2, b3}, 20);
  // Every tiled window went into B: B's windows are what focus mode shows now.
  CHECK(ws.tiledLevel() == B);
  const GroupId A = ws.createGroup(kTopLevel, {groupCardId(B), a1}, 30);
  CHECK(A != 0 && ws.groupParent(B) == std::optional<LevelId>(A));
  CHECK(ws.tiledLevel() == B);  // no window moved
  CHECK_TREE(ws);

  // Closed, nothing moves between levels.
  CHECK(ws.up(35).action == NavAction::kNone && ws.down(35).action == NavAction::kNone);
  // The closed Map follows the tiled level, so it opens there.
  CHECK(ws.viewedLevel() == B);
  CHECK(!ws.openOnTiledLevel(40));
  CHECK(ws.viewedLevel() == B && ws.trail().empty());
  ws.setMapOpen(true);

  auto r = ws.up(50);
  CHECK(r.action == NavAction::kSwitchedLevel && r.level_changed);
  CHECK(ws.viewedLevel() == A && ws.trail() == std::vector<LevelId>{B});
  // A's Map is scrolled to B's card.
  {
    const auto card = *ws.itemBounds(groupCardId(B));
    const double zoom = MapScale(ws.engine().viewport());
    const double left = ws.engine().layout().camera_x, right = left + ws.engine().viewport().width / zoom;
    CHECK(card.x >= left && card.right() <= right);
  }
  CHECK_TREE(ws);
  r = ws.up(60);
  CHECK(r.action == NavAction::kSwitchedLevel && ws.viewedLevel() == kTopLevel);
  CHECK(ws.trail() == std::vector<LevelId>({B, A}));
  r = ws.up(70);  // the top: nothing, and the Map stays open
  CHECK(r.action == NavAction::kNone && !r.level_changed && ws.mapOpen());
  CHECK(ws.viewedLevel() == kTopLevel && ws.trail() == std::vector<LevelId>({B, A}));
  CHECK_TREE(ws);

  r = ws.down(80);
  CHECK(r.action == NavAction::kSwitchedLevel && r.level_changed && ws.viewedLevel() == A);
  CHECK(ws.trail() == std::vector<LevelId>{B});
  r = ws.down(90);
  CHECK(r.action == NavAction::kSwitchedLevel && ws.viewedLevel() == B && ws.trail().empty());
  CHECK_TREE(ws);
  // Nothing was tiled or hidden on the way.
  CHECK(ws.activeWindows() == std::set<WindowId>({b1, b2}));
  r = ws.down(100);
  CHECK(r.action == NavAction::kCloseMap && !r.level_changed);
  CHECK(r.diff.to_hide.empty() && r.diff.to_show.empty() && !r.diff.selection_committed);
  CHECK(!ws.mapOpen());
  CHECK(ws.activeWindows() == std::set<WindowId>({b1, b2}));
  CHECK(ws.isHiddenWindow(b3) && ws.isHiddenWindow(a1) && ws.isHiddenWindow(t1));
  CHECK(ws.tiledLevel() == B && ws.viewedLevel() == B);
  CHECK(!ws.openOnTiledLevel(110));  // already there
  CHECK_TREE(ws);
}

// Up out of the tiled group, then a click into another group and down: that group's windows go to
// focus mode and it is the tiled level; the group left remembers its windows, which down shows
// again from inside it.
void TestNavigatorDownIntoAnotherGroup() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  const WindowId b1 = 5201, b2 = 5202, c1 = 5203, c2 = 5204;
  for (WindowId w : {b1, b2}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  for (WindowId w : {c1, c2}) CHECK(ws.admitWindow(w, /*tiled=*/false, 10));
  const GroupId B = ws.createGroup(kTopLevel, {b1, b2}, 20);
  const GroupId C = ws.createGroup(kTopLevel, {c1, c2}, 30);
  CHECK(ws.tiledLevel() == B);
  ws.openOnTiledLevel(40);
  ws.setMapOpen(true);
  CHECK(ws.up(50).action == NavAction::kSwitchedLevel);
  CHECK(ws.trail() == std::vector<LevelId>{B});
  auto r = ws.enter(C, 60);
  CHECK(r.action == NavAction::kSwitchedLevel && ws.viewedLevel() == C && ws.trail().empty());
  CHECK(ws.enter(C, 65).action == NavAction::kNone);  // already there
  CHECK(ws.enter(99, 65).action == NavAction::kNone);
  // C never was tiled: its window nearest the middle of the view goes to focus mode alone.
  WindowId nearest = 0;
  {
    const double zoom = MapScale(ws.engine().viewport());
    const double mx = ws.engine().layout().camera_x + ws.engine().viewport().width / 2 / zoom, my = kBandHeight / 2;
    double best = 0;
    for (WindowId w : {c1, c2}) {
      const auto c = *ws.cardCentre(w);
      const double d = (c.x - mx) * (c.x - mx) + (c.y - my) * (c.y - my);
      if (!nearest || d < best) nearest = w, best = d;
    }
  }
  r = ws.down(70);
  CHECK(r.action == NavAction::kCommitted && r.diff.selection_committed);
  CHECK(r.diff.selected == std::vector<WindowId>{nearest});
  CHECK(std::set<WindowId>(r.diff.to_hide.begin(), r.diff.to_hide.end()) == std::set<WindowId>({b1, b2}));
  CHECK(r.diff.to_show == std::vector<WindowId>{nearest});
  CHECK(!ws.mapOpen() && ws.activeWindows() == std::set<WindowId>{nearest});
  CHECK(ws.tiledLevel() == C && ws.trail().empty());
  CHECK(ws.levelFocusSet(B) == std::vector<WindowId>({b1, b2}));
  CHECK_TREE(ws);

  // Back into B from the top and down: b1 and b2 again, tiled together.
  CHECK(!ws.openOnTiledLevel(80));
  ws.setMapOpen(true);
  CHECK(ws.up(90).action == NavAction::kSwitchedLevel);
  CHECK(ws.enter(B, 100).action == NavAction::kSwitchedLevel);
  r = ws.down(110);
  CHECK(r.action == NavAction::kCommitted && Selected(r.diff) == std::set<WindowId>({b1, b2}));
  CHECK(r.diff.arrangement && !r.diff.arrangement->leaf());
  CHECK(r.diff.to_hide == std::vector<WindowId>{nearest});
  CHECK(ws.activeWindows() == std::set<WindowId>({b1, b2}) && ws.tiledLevel() == B);
  CHECK(ws.levelFocusSet(C) == std::vector<WindowId>{nearest});
  CHECK_TREE(ws);
}

// A SUPER pick in another level's Map leaves the Map with it, and that level is the tiled one; the
// level tiled before remembers what it showed.
void TestNavigatorSuperPickAtAnotherLevel() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  const WindowId t1 = 5301, t2 = 5302, g1 = 5303, g2 = 5304, g3 = 5305;
  for (WindowId w : {t1, t2}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  for (WindowId w : {g1, g2, g3}) CHECK(ws.admitWindow(w, /*tiled=*/false, 10));
  const GroupId G = ws.createGroup(kTopLevel, {g1, g2, g3}, 20);
  CHECK(ws.tiledLevel() == kTopLevel);
  ws.setMapOpen(true);
  CHECK(ws.enter(G, 30).action == NavAction::kSwitchedLevel);
  CHECK(!ws.togglePick(t1));  // not in the Map shown
  CHECK(ws.togglePick(g1) && ws.togglePick(g3));
  CHECK(ws.commitPick(40));
  const auto diff = ws.consumeMapSelectionIfReady(50);
  CHECK(diff.selection_committed && Selected(diff) == std::set<WindowId>({g1, g3}));
  CHECK(ws.activeWindows() == std::set<WindowId>({g1, g3}));
  CHECK(ws.tiledLevel() == G && ws.viewedLevel() == G);
  CHECK(ws.levelFocusSet(kTopLevel) == std::vector<WindowId>({t1, t2}));
  CHECK_TREE(ws);

  // The top level is above the tiled one: down from it goes back down to G, then to its focus mode.
  CHECK(!ws.openOnTiledLevel(60));
  ws.setMapOpen(true);
  CHECK(ws.enter(kTopLevel, 70).action == NavAction::kSwitchedLevel);
  auto r = ws.down(80);
  CHECK(r.action == NavAction::kSwitchedLevel && ws.viewedLevel() == G);
  r = ws.down(90);
  CHECK(r.action == NavAction::kCloseMap && r.diff.to_hide.empty());
  CHECK(ws.tiledLevel() == G && ws.activeWindows() == std::set<WindowId>({g1, g3}));
  CHECK_TREE(ws);
}

// Down with no trail above the tiled level goes down the path to it: Shift-grouping the tiled
// windows at the top, then down, down, is that group's Map, then its focus mode.
void TestNavigatorDownTowardTheTiledLevel() {
  {
    WorkspaceCanvasManager mgr;
    auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
    const WindowId b1 = 5351, b2 = 5352, h = 5353;
    for (WindowId w : {b1, b2}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
    CHECK(ws.admitWindow(h, /*tiled=*/false, 10));
    ws.setMapOpen(true);
    const GroupId G = ws.createGroup(kTopLevel, {b1, b2}, 20);
    CHECK(ws.tiledLevel() == G && ws.viewedLevel() == kTopLevel && ws.trail().empty());
    auto r = ws.down(30);
    CHECK(r.action == NavAction::kSwitchedLevel && r.level_changed && ws.viewedLevel() == G);
    CHECK(ws.mapOpen() && ws.activeWindows() == std::set<WindowId>({b1, b2}));
    r = ws.down(40);
    CHECK(r.action == NavAction::kCloseMap && !r.level_changed && r.diff.to_hide.empty());
    CHECK(!ws.mapOpen() && ws.activeWindows() == std::set<WindowId>({b1, b2}) && ws.isHiddenWindow(h));
    CHECK_TREE(ws);
  }
  {  // Two deep: the tiled group B inside A, viewed from the top with no trail.
    WorkspaceCanvasManager mgr;
    auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
    const WindowId b1 = 5361, b2 = 5362, a1 = 5363;
    for (WindowId w : {b1, b2}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
    CHECK(ws.admitWindow(a1, /*tiled=*/false, 10));
    ws.setMapOpen(true);
    const GroupId B = ws.createGroup(kTopLevel, {b1, b2}, 20);
    const GroupId A = ws.createGroup(kTopLevel, {groupCardId(B), a1}, 30);
    CHECK(ws.tiledLevel() == B && ws.viewedLevel() == kTopLevel && ws.trail().empty());
    auto r = ws.down(40);
    CHECK(r.action == NavAction::kSwitchedLevel && ws.viewedLevel() == A);
    r = ws.down(50);
    CHECK(r.action == NavAction::kSwitchedLevel && ws.viewedLevel() == B);
    r = ws.down(60);
    CHECK(r.action == NavAction::kCloseMap && r.diff.to_hide.empty());
    CHECK(!ws.mapOpen() && ws.activeWindows() == std::set<WindowId>({b1, b2}));
    CHECK_TREE(ws);
  }
}

// Esc anywhere goes back to the tiled level's Map and closes it with what was tiled.
void TestNavigatorEscapeFromANestedLevel() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  const WindowId t1 = 5401, t2 = 5402, g1 = 5403, g2 = 5404;
  for (WindowId w : {t1, t2}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  for (WindowId w : {g1, g2}) CHECK(ws.admitWindow(w, /*tiled=*/false, 10));
  const GroupId inner = ws.createGroup(kTopLevel, {g2}, 20);
  const GroupId outer = ws.createGroup(kTopLevel, {groupCardId(inner), g1}, 30);
  CHECK(ws.escape(35).action == NavAction::kNone);  // the Map is closed
  CHECK(!ws.openOnTiledLevel(40));
  ws.setMapOpen(true);
  CHECK(ws.enter(outer, 50).action == NavAction::kSwitchedLevel);
  CHECK(ws.enter(inner, 60).action == NavAction::kSwitchedLevel);
  CHECK(ws.up(70).action == NavAction::kSwitchedLevel && ws.trail() == std::vector<LevelId>{inner});
  const auto r = ws.escape(80);
  CHECK(r.action == NavAction::kCloseMap && r.level_changed);
  CHECK(r.diff.to_hide.empty() && !r.diff.selection_committed);
  CHECK(!ws.mapOpen() && ws.viewedLevel() == kTopLevel && ws.trail().empty());
  CHECK(ws.activeWindows() == std::set<WindowId>({t1, t2}) && ws.tiledLevel() == kTopLevel);
  CHECK_TREE(ws);
  // Esc at the tiled level itself: as today.
  ws.setMapOpen(true);
  const auto plain = ws.escape(90);
  CHECK(plain.action == NavAction::kCloseMap && !plain.level_changed && !ws.mapOpen());
}

// A group op that takes tiled windows out of the tiled level while the Map is open. All of them,
// into one level: that level is tiled now. Only some: they stay tiled until the Map closes, which
// hides them, as focus mode shows one level's windows.
void TestNavigatorGroupOpsMoveTheTiledLevel() {
  {  // Shift-group every tiled window: the new group is the tiled level.
    WorkspaceCanvasManager mgr;
    auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
    for (WindowId w : {5501, 5502}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
    CHECK(ws.admitWindow(5503, /*tiled=*/false, 10));
    ws.setMapOpen(true);
    const GroupId g = ws.createGroup(kTopLevel, {5501, 5502}, 20);
    CHECK(ws.tiledLevel() == g && ws.viewedLevel() == kTopLevel);
    CHECK(ws.levelFocusSet(kTopLevel).empty());  // none of its windows is tiled now
    const auto r = ws.escape(30);
    CHECK(r.action == NavAction::kCloseMap && r.level_changed && r.diff.to_hide.empty());
    CHECK(ws.viewedLevel() == g && ws.activeWindows() == std::set<WindowId>({5501, 5502}));
    CHECK_TREE(ws);
    // Its only tiled window lifted out: the level it went to is tiled.
    ws.setMapOpen(true);
    CHECK(ws.joinGroup(5503, g, 40));
    CHECK(ws.liftItem(5501, 50));
    CHECK(ws.tiledLevel() == g);  // 5502 is still in g
    CHECK(ws.liftItem(5502, 60));
    CHECK(ws.tiledLevel() == kTopLevel);
    // Dissolving the tiled group moves every tiled window to its parent.
    const GroupId h = ws.createGroup(kTopLevel, {5501, 5502}, 70);
    CHECK(ws.tiledLevel() == h);
    CHECK(ws.dissolveGroup(h, 80) && ws.tiledLevel() == kTopLevel);
    CHECK_TREE(ws);
  }
  {  // Some of them: hidden as the Map closes; one moved back stays tiled.
    WorkspaceCanvasManager mgr;
    auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
    for (WindowId w : {5511, 5512, 5513}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
    for (WindowId w : {5514, 5515}) CHECK(ws.admitWindow(w, /*tiled=*/false, 10));
    ws.setMapOpen(true);
    const GroupId g = ws.createGroup(kTopLevel, {5511, 5514}, 20);
    const GroupId k = ws.createGroup(kTopLevel, {5512, 5515}, 25);
    CHECK(g != 0 && k != 0 && ws.tiledLevel() == kTopLevel);
    // Nothing changes on screen while the Map is open.
    CHECK(ws.activeWindows() == std::set<WindowId>({5511, 5512, 5513}));
    CHECK(ws.liftItem(5512, 30));  // back into the tiled level
    const auto r = ws.escape(40);
    CHECK(r.action == NavAction::kCloseMap && !r.level_changed);
    CHECK(r.diff.to_hide == std::vector<WindowId>{5511});
    CHECK(ws.activeWindows() == std::set<WindowId>({5512, 5513}) && ws.isHiddenWindow(5511));
    CHECK_TREE(ws);
  }
}

// Focus from outside the Map to a window in another level: it is shown alone, and its level is
// the tiled one. One in the tiled level is the plugin's to handle as today.
void TestNavigatorFocusFromOutside() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  const WindowId t1 = 5601, t2 = 5602, g1 = 5603, g2 = 5604;
  CHECK(ws.admitWindow(t1, /*tiled=*/true, 10));
  for (WindowId w : {t2, g1, g2}) CHECK(ws.admitWindow(w, /*tiled=*/false, 10));
  const GroupId G = ws.createGroup(kTopLevel, {g1, g2}, 20);
  CHECK(ws.focusFromOutside(t2, 30).action == NavAction::kNone);
  CHECK(ws.focusFromOutside(9999, 30).action == NavAction::kNone);
  CHECK(ws.focusFromOutside(groupCardId(G), 30).action == NavAction::kNone);
  CHECK(ws.isHiddenWindow(t2));
  auto r = ws.focusFromOutside(g1, 40);
  CHECK(r.action == NavAction::kCommitted && r.diff.selected == std::vector<WindowId>{g1});
  CHECK(r.diff.to_show == std::vector<WindowId>{g1} && r.diff.to_hide == std::vector<WindowId>{t1});
  CHECK(ws.tiledLevel() == G && ws.activeWindows() == std::set<WindowId>{g1});
  CHECK(ws.levelFocusSet(kTopLevel) == std::vector<WindowId>{t1});
  // The closed Map views G, where it opens.
  CHECK(r.level_changed && ws.viewedLevel() == G);
  CHECK(!ws.openOnTiledLevel(50) && ws.viewedLevel() == G);
  CHECK_TREE(ws);
  // With the Map open: it closes.
  ws.setMapOpen(true);
  r = ws.focusFromOutside(t1, 60);
  CHECK(r.action == NavAction::kCommitted && !ws.mapOpen());
  CHECK(ws.tiledLevel() == kTopLevel && ws.activeWindows() == std::set<WindowId>{t1});
  CHECK_TREE(ws);
}

// Down with nothing to show: a level holding only groups keeps the Map open. Esc with nothing tiled
// never sticks while a window is left anywhere.
void TestNavigatorNothingToShow() {
  {  // A level holding only a group.
    WorkspaceCanvasManager mgr;
    auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
    CHECK(ws.admitWindow(5701, /*tiled=*/true, 10));
    CHECK(ws.admitWindow(5702, /*tiled=*/false, 10));
    const GroupId inner = ws.createGroup(kTopLevel, {5702}, 20);
    const GroupId outer = ws.createGroup(kTopLevel, {groupCardId(inner)}, 30);
    ws.setMapOpen(true);
    CHECK(ws.enter(outer, 40).action == NavAction::kSwitchedLevel);
    const auto r = ws.down(50);
    CHECK(r.action == NavAction::kNone && ws.mapOpen() && ws.viewedLevel() == outer);
    CHECK(ws.activeWindows() == std::set<WindowId>{5701});
  }
  {  // The tiled window closed: the hidden one nearest it.
    WorkspaceCanvasManager mgr;
    auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
    CHECK(ws.admitWindow(5711, /*tiled=*/true, 10));
    for (WindowId w : {5712, 5713}) CHECK(ws.admitWindow(w, /*tiled=*/false, 10));
    ws.setMapOpen(true);
    const auto c = ws.cardCentre(5711), c2 = ws.cardCentre(5712), c3 = ws.cardCentre(5713);
    CHECK(c && c2 && c3);
    if (!c || !c2 || !c3) return;
    const auto d = [&](holodesk::canvas::Point p) { return (p.x - c->x) * (p.x - c->x) + (p.y - c->y) * (p.y - c->y); };
    const std::optional<WindowId> expect = d(*c2) <= d(*c3) ? 5712 : 5713;
    CHECK(ws.removeWindow(5711, 20).removed && ws.activeWindows().empty());
    const auto r = ws.escape(30);
    CHECK(r.action == NavAction::kCommitted && expect && r.diff.selected == std::vector<WindowId>{*expect});
    CHECK(!ws.mapOpen());
  }
  {  // Only groups at the tiled level: a window inside one.
    WorkspaceCanvasManager mgr;
    auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
    CHECK(ws.admitWindow(5721, /*tiled=*/true, 10));
    for (WindowId w : {5722, 5723}) CHECK(ws.admitWindow(w, /*tiled=*/false, 10));
    const GroupId g = ws.createGroup(kTopLevel, {5722, 5723}, 20);
    ws.setMapOpen(true);
    CHECK(ws.removeWindow(5721, 30).removed);
    const auto r = ws.escape(40);
    CHECK(r.action == NavAction::kCommitted && r.diff.selected.size() == 1);
    CHECK(!ws.mapOpen() && ws.tiledLevel() == g);
    CHECK(ws.activeWindows().size() == 1 && ws.levelOf(*ws.activeWindows().begin()) == std::optional<LevelId>(g));
    CHECK_TREE(ws);
  }
  {  // No windows at all: the Map stays.
    WorkspaceCanvasManager mgr;
    auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
    ws.setMapOpen(true);
    CHECK(ws.escape(10).action == NavAction::kNone && ws.mapOpen());
    CHECK(ws.down(10).action == NavAction::kNone && ws.mapOpen());
  }
}

// A level that goes (its last window closed) while it is viewed, tiled or on the trail: each
// becomes the nearest level above it still here.
void TestNavigatorLevelsThatGo() {
  {  // Viewed: B inside A, b1 the only window in either.
    WorkspaceCanvasManager mgr;
    auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
    CHECK(ws.admitWindow(5801, /*tiled=*/true, 10));
    CHECK(ws.admitWindow(5802, /*tiled=*/false, 10));
    const GroupId B = ws.createGroup(kTopLevel, {5802}, 20);
    const GroupId A = ws.createGroup(kTopLevel, {groupCardId(B)}, 30);
    ws.setMapOpen(true);
    ws.enter(A, 40);
    ws.enter(B, 50);
    const auto out = ws.removeWindow(5802, 60);
    CHECK(out.view_changed && ws.viewedLevel() == kTopLevel);
    CHECK(!ws.hasLevel(A) && !ws.hasLevel(B) && ws.tiledLevel() == kTopLevel && ws.trail().empty());
    CHECK_TREE(ws);
    CHECK(ws.down(70).action == NavAction::kCloseMap);
  }
  {  // Tiled and on the trail: B (b1, b2 tiled) inside A (a1).
    WorkspaceCanvasManager mgr;
    auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
    for (WindowId w : {5811, 5812}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
    CHECK(ws.admitWindow(5813, /*tiled=*/false, 10));
    const GroupId B = ws.createGroup(kTopLevel, {5811, 5812}, 20);
    const GroupId A = ws.createGroup(kTopLevel, {groupCardId(B), 5813}, 30);
    CHECK(ws.tiledLevel() == B);
    ws.openOnTiledLevel(40);
    ws.setMapOpen(true);
    CHECK(ws.up(50).action == NavAction::kSwitchedLevel);
    CHECK(ws.up(60).action == NavAction::kSwitchedLevel);
    CHECK(ws.trail() == std::vector<LevelId>({B, A}));
    CHECK(!ws.removeWindow(5811, 70).view_changed);
    CHECK(!ws.removeWindow(5812, 80).view_changed);
    CHECK(!ws.hasLevel(B) && ws.tiledLevel() == A && ws.trail() == std::vector<LevelId>{A});
    CHECK_TREE(ws);
    CHECK(ws.down(90).action == NavAction::kSwitchedLevel && ws.viewedLevel() == A);
    // Nothing is tiled any more: down at the tiled level shows A's window rather than stick.
    const auto r = ws.down(100);
    CHECK(r.action == NavAction::kCommitted && r.diff.selected == std::vector<WindowId>{5813});
    CHECK(!ws.mapOpen() && ws.tiledLevel() == A);
    CHECK_TREE(ws);
  }
  {  // A group op breaks the path: B lifted out of A, which the trail went through.
    WorkspaceCanvasManager mgr;
    auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
    CHECK(ws.admitWindow(5821, /*tiled=*/true, 10));
    for (WindowId w : {5822, 5823}) CHECK(ws.admitWindow(w, /*tiled=*/false, 10));
    const GroupId B = ws.createGroup(kTopLevel, {5821}, 20);
    const GroupId A = ws.createGroup(kTopLevel, {groupCardId(B), 5822}, 30);
    ws.openOnTiledLevel(40);
    ws.setMapOpen(true);
    ws.up(50);
    ws.up(60);
    CHECK(ws.trail() == std::vector<LevelId>({B, A}));
    ws.enter(A, 70);  // a new path: the trail is gone
    CHECK(ws.trail().empty());
    ws.enter(B, 75);
    ws.up(80);
    ws.up(85);
    CHECK(ws.trail() == std::vector<LevelId>({B, A}));
    CHECK(ws.liftItem(groupCardId(B), 90));  // B now sits at the top, beside A
    CHECK(ws.trail() == std::vector<LevelId>{A});
    CHECK_TREE(ws);
  }
}

// Group thumbnails: one uniformly scaled, aspect-true rect per card, inside the body, apart, in order.
void CheckThumbs(const std::vector<holodesk::canvas::Bounds>& in, holodesk::canvas::Bounds rect, double gap,
                 std::size_t* strips = nullptr) {
  const auto out = omarchy::canvas::layoutGroupThumbnails(in, rect, gap);
  CHECK(out.size() == in.size());
  const double eps = 1e-6;
  // A gap too big for the rectangle shrinks; otherwise it is kept exactly.
  const double n = double(std::max<std::size_t>(in.size(), 1));
  const double gap_kept = std::min({gap, rect.width / (2 * n), rect.height / (2 * n)});
  for (std::size_t i = 0; i < out.size(); ++i) {
    CHECK(out[i].x >= rect.x - eps && out[i].y >= rect.y - eps);
    CHECK(out[i].right() <= rect.right() + eps && out[i].bottom() <= rect.bottom() + eps);
    CHECK(out[i].width > 0 && out[i].height > 0);
    CHECK(std::abs(out[i].width * in[i].height - out[i].height * in[i].width) < 1e-6 * in[i].width * in[i].height);
    CHECK(std::abs(out[i].width / in[i].width - out[0].width / in[0].width) < 1e-9);
    for (std::size_t j = i + 1; j < out.size(); ++j) {
      const double g = std::max(gap_kept, 0.0);
      const bool apart = out[i].right() + g <= out[j].x + eps || out[j].right() + g <= out[i].x + eps ||
                         out[i].bottom() + g <= out[j].y + eps || out[j].bottom() + g <= out[i].y + eps;
      CHECK(apart);
    }
  }
  if (strips) {
    std::set<long> rows;
    for (const auto& b : out) rows.insert(std::lround(b.y / 1e-3));
    *strips = rows.size();
  }
}

void TestGroupThumbnails() {
  using holodesk::canvas::Bounds;
  // A group card's body: the background tinted 45% with the title bar's colour, at 60% opacity,
  // whatever either colour's own alpha.
  CHECK(omarchy::canvas::groupBodyTint(0x000000FFu, 0xC8643200u) == 0x5A2D1799u);
  CHECK(omarchy::canvas::groupBodyTint(0x121110FFu, 0x121110FFu) == 0x12111099u);
  const Bounds body{10, 40, 400, 300};
  CHECK(omarchy::canvas::layoutGroupThumbnails({}, body, 6).empty());
  CheckThumbs({Bounds{500, 100, 640, 480}}, body, 6);
  const auto one = omarchy::canvas::layoutGroupThumbnails({Bounds{500, 100, 640, 480}}, body, 6);
  CHECK(std::abs(one[0].x + one[0].width / 2 - 210) < 1e-6 && std::abs(one[0].y + one[0].height / 2 - 190) < 1e-6);

  // Two cards in a wide rectangle share one strip, left stays left.
  std::size_t strips = 0;
  const std::vector<Bounds> two{Bounds{3000, 500, 640, 480}, Bounds{0, 500, 640, 480}};
  CheckThumbs(two, Bounds{0, 0, 1200, 240}, 6, &strips);
  CHECK(strips == 1);
  const auto o2 = omarchy::canvas::layoutGroupThumbnails(two, Bounds{0, 0, 1200, 240}, 6);
  CHECK(o2[1].x < o2[0].x);

  // Twelve similar cards in a roughly 4:3 body wrap into several strips, in x order strip by strip.
  std::vector<Bounds> twelve;
  for (int i = 0; i < 12; ++i) twelve.push_back(Bounds{i * 700.0, 400.0 + (i % 3) * 50, 640, 480});
  CheckThumbs(twelve, body, 6, &strips);
  CHECK(strips > 1);
  const auto o12 = omarchy::canvas::layoutGroupThumbnails(twelve, body, 6);
  for (int i = 1; i < 12; ++i)
    CHECK(o12[i].y > o12[i - 1].y + 1e-9 || (std::abs(o12[i].y - o12[i - 1].y) < 1e-9 && o12[i].x > o12[i - 1].x));

  CheckThumbs({Bounds{0, 0, 640, 480}, Bounds{700, 0, 300, 900}, Bounds{1100, 300, 1200, 300},
               Bounds{2500, 100, 500, 500}, Bounds{2600, 1500, 800, 1200}},
              body, 6);
  // Mixed tall and wide.
  std::vector<Bounds> mixed;
  for (int i = 0; i < 9; ++i)
    mixed.push_back(i % 2 ? Bounds{i * 500.0, 0, 300, 1000} : Bounds{i * 500.0, 900, 1200, 300});
  CheckThumbs(mixed, body, 6);
  // Extreme rectangles, and gaps larger than the rectangle.
  CheckThumbs(twelve, Bounds{0, 0, 2000, 40}, 6);
  CheckThumbs(twelve, Bounds{0, 0, 40, 2000}, 6);
  CheckThumbs(twelve, Bounds{5, 5, 30, 30}, 20);
  const auto none = omarchy::canvas::layoutGroupThumbnails(twelve, Bounds{0, 0, 0, 0}, 6);
  CHECK(none.size() == 12 && none[0].width == 0 && none[11].height == 0);
  // Cards at the same x keep input order for ties and still never overlap.
  CheckThumbs({Bounds{0, 0, 640, 480}, Bounds{0, 600, 640, 480}, Bounds{0, 1200, 640, 480}}, body, 6);
}

void TestTitleEdit() {
  // ASCII editing.
  TitleEdit e("abc");
  CHECK(e.original() == "abc" && e.text() == "abc" && e.caret() == 3);
  e.left();
  e.insert("X");
  CHECK(e.text() == "abXc" && e.textBeforeCaret() == "abX");
  e.backspace();
  e.del();
  CHECK(e.text() == "ab" && e.caret() == 2);
  e.home();
  e.del();
  e.backspace();
  CHECK(e.text() == "b" && e.caret() == 0);
  e.end();
  CHECK(e.caret() == 1);
  e.right();
  CHECK(e.caret() == 1);
  e.home();
  e.left();
  CHECK(e.caret() == 0);

  // Multi-byte boundaries: e-acute (2), han (3), emoji (4).
  TitleEdit m("");
  m.insert("\xC3\xA9\xE6\xBC\xA2\xF0\x9F\x98\x80");
  CHECK(m.caret() == 9);
  m.left();
  CHECK(m.caret() == 5 && m.textBeforeCaret() == "\xC3\xA9\xE6\xBC\xA2");
  m.left();
  CHECK(m.caret() == 2);
  m.right();
  CHECK(m.caret() == 5);
  m.backspace();
  CHECK(m.text() == "\xC3\xA9\xF0\x9F\x98\x80" && m.caret() == 2);
  m.del();
  CHECK(m.text() == "\xC3\xA9" && m.caret() == 2);
  m.backspace();
  CHECK(m.text().empty() && m.caret() == 0);

  // Cap at 64 code points, never splitting a code point.
  TitleEdit c("");
  std::string han;
  for (int i = 0; i < 70; ++i) han += "\xE6\xBC\xA2";
  c.insert(han);
  CHECK(c.text().size() == 64 * 3 && c.caret() == 64 * 3);
  c.insert("a");
  CHECK(c.text().size() == 64 * 3);
  c.backspace();
  c.insert("\xF0\x9F\x98\x80\xF0\x9F\x98\x80");
  CHECK(c.text().size() == 63 * 3 + 4);

  // Select all: typing replaces; backspace and delete clear.
  TitleEdit s("hello");
  s.selectAll();
  CHECK(s.allSelected());
  s.insert("yo");
  CHECK(s.text() == "yo" && !s.allSelected() && s.caret() == 2);
  s.selectAll();
  s.backspace();
  CHECK(s.text().empty() && !s.allSelected());
  TitleEdit d("hello");
  d.selectAll();
  d.del();
  CHECK(d.text().empty());
  TitleEdit n("hello");
  n.selectAll();
  n.left();
  CHECK(!n.allSelected() && n.caret() == 0);
  TitleEdit n2("hello");
  n2.selectAll();
  n2.right();
  CHECK(!n2.allSelected() && n2.caret() == 5);

  // Control characters and newlines are ignored; invalid UTF-8 is dropped.
  TitleEdit k("");
  k.insert("a\nb\tc\x01\x7f\r");
  CHECK(k.text() == "abc");
  k.insert("\xFF\xC3");
  k.insert("\xE6\xBC");
  k.insert("\xC0\x80");
  k.insert("\xED\xA0\x80");
  CHECK(k.text() == "abc");
  k.insert("x\x80y");
  CHECK(k.text() == "abcxy");

  // Unusable input leaves a selection alone; C1 controls and line/paragraph separators drop.
  TitleEdit u("hello");
  u.selectAll();
  u.insert("\t");
  CHECK(u.text() == "hello" && u.allSelected());
  u.insert("\xC2\x85\xE2\x80\xA8\xE2\x80\xA9");
  CHECK(u.text() == "hello" && u.allSelected());
  u.insert("\xC2\xA0");  // NBSP is printable
  CHECK(u.text() == "\xC2\xA0" && !u.allSelected());

  // More invalid UTF-8: overlong, above U+10FFFF, F5, truncated at the end.
  TitleEdit v("");
  v.insert("\xF0\x80\x80\x80\xF4\x90\x80\x80\xF5\x80\x80\x80\xF0\x9F\x98");
  CHECK(v.text().empty());
  v.insert("a\xF0\x9F\x98");
  CHECK(v.text() == "a");

  // Cap reached mid-insert of mixed input; dropped bytes do not consume the cap.
  TitleEdit w(std::string(62, 'a'));
  w.insert("\xFF\xFF\xE6\xBC\xA2\xFF" "b\xF0\x9F\x98\x80");
  CHECK(w.text() == std::string(62, 'a') + "\xE6\xBC\xA2" "b");
  TitleEdit w2("");
  w2.insert(std::string(100, '\xFF') + std::string(64, 'z'));
  CHECK(w2.text() == std::string(64, 'z'));
  TitleEdit w3(std::string(64, 'a'));
  w3.selectAll();
  w3.insert("xy");
  CHECK(w3.text() == "xy");

  // del() at the end is a no-op.
  TitleEdit z("ab");
  z.del();
  CHECK(z.text() == "ab" && z.caret() == 2);

  // commit keeps interior whitespace; a whitespace-only title is untitled.
  CHECK(TitleEdit(" a  b\t").commit() == "a  b");
  CHECK(TitleEdit("\n\r\n").commit().empty());

  // commit trims; revert via original().
  TitleEdit t("  Notes ");
  CHECK(t.commit() == "Notes");
  t.selectAll();
  t.insert("   ");
  CHECK(t.commit().empty());
  CHECK(t.original() == "  Notes ");
}

// What the plugin publishes as the Map's native geometry: only the cards in the Map viewed, each
// window at its window's size and each group's card at the fixed group-card size, whatever the
// scale, held there by a minimum and maximum of that size.
void TestNativeCardConstraints() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  const WindowId a = 5801, b = 5802, c = 5803;
  CHECK(ws.admitWindow(a, /*tiled=*/true, 10));
  for (WindowId w : {b, c}) CHECK(ws.admitWindow(w, /*tiled=*/false, 10));
  const GroupId G = ws.createGroup(kTopLevel, {b, c}, 20);
  CHECK(G != 0);
  const std::map<WindowId, std::pair<double, double>> sizes{{a, {600, 700}}, {b, {500, 400}}, {c, {800, 600}}};
  const double scale = 1.25;
  auto observed = nativeCardConstraints(ws, sizes, scale);
  // The top level's Map: a's card and G's, not G's members (their cards are in G's Map).
  CHECK(observed.size() == 2 && observed.contains(a) && observed.contains(groupCardId(G)));
  CHECK(observed.at(a).geometry.extent.width == 600 && observed.at(a).geometry.extent.height == 700);
  {
    const auto& g = observed.at(groupCardId(G)).geometry;
    CHECK(std::abs(g.extent.width * scale - kGroupCardWidth) < 1e-9);
    CHECK(std::abs(g.extent.height * scale - kGroupCardHeight) < 1e-9);
    CHECK(g.minimum == g.extent && g.maximum == g.extent);
    CHECK(observed.at(groupCardId(G)).logical_to_world == scale);
  }
  CHECK(nativeCardConstraints(ws, sizes, 0).empty());
  // Published, every card has its size: the group's card the fixed one.
  auto& engine = ws.engine();
  for (const auto& [id, constraint] : observed) CHECK(engine.TrackNativeWindow(id));
  CHECK(engine.PublishNativeGeometry({1, 1}, observed, 1.0));
  {
    const auto group = *ws.itemBounds(groupCardId(G));
    CHECK(std::abs(group.width - kGroupCardWidth) < 0.5 && std::abs(group.height - kGroupCardHeight) < 0.5);
    const auto win = *ws.itemBounds(a);
    CHECK(std::abs(win.width - 600 * scale) < 0.5 && std::abs(win.height - 700 * scale) < 0.5);
  }
  // In G's Map: its two windows only.
  ws.setMapOpen(true);
  const auto generation = ws.levelsGeneration();
  CHECK(ws.enter(G, 30).action == NavAction::kSwitchedLevel);
  CHECK(ws.levelsGeneration() != generation);  // the plugin publishes again
  observed = nativeCardConstraints(ws, sizes, scale);
  CHECK(observed.size() == 2 && observed.contains(b) && observed.contains(c));
  CHECK_TREE(ws);
}

// tapestry-status's levels and groups, and the group `cards` names for a window.
void TestGroupReport() {
  CHECK(groupName(3) == "g3" && levelName(kTopLevel) == "top" && levelName(4) == "g4");
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  const WindowId a = 5901, b = 5902, c = 5903, d = 5904;
  CHECK(ws.admitWindow(a, /*tiled=*/true, 10));
  for (WindowId w : {b, c, d}) CHECK(ws.admitWindow(w, /*tiled=*/false, 10));
  const auto address = [](WindowId w) -> std::optional<std::string> {
    if (w == d) return std::nullopt;  // gone from Hyprland
    return "0x" + std::to_string(w);
  };
  CHECK(levelsStatusJson(ws, address) == R"("tiled_level":"top","viewed_level":"top","trail":[],"groups":[])");
  const GroupId inner = ws.createGroup(kTopLevel, {c, d}, 20);
  const GroupId outer = ws.createGroup(kTopLevel, {groupCardId(inner), b}, 30);
  CHECK(ws.renameGroup(outer, "Re\"search"));
  CHECK(windowGroupJson(ws, a) == "null");
  CHECK(windowGroupJson(ws, b) == "\"" + groupName(outer) + "\"");
  CHECK(windowGroupJson(ws, c) == "\"" + groupName(inner) + "\"");
  CHECK(windowGroupJson(ws, 9999) == "null");
  ws.setMapOpen(true);
  CHECK(ws.enter(inner, 40).action == NavAction::kSwitchedLevel);
  CHECK(ws.up(50).action == NavAction::kSwitchedLevel);
  // Each group's card, where it is in its parent's Map, as `cards` gives a window's.
  const auto box = [&](GroupId g) {
    const auto b = *ws.itemBounds(groupCardId(g));
    return std::format(R"("x":{:.1f},"y":{:.1f},"w":{:.1f},"h":{:.1f})", b.x, b.y, b.width, b.height);
  };
  CHECK(ws.itemBounds(groupCardId(inner))->width == kGroupCardWidth);
  const std::string want = R"("tiled_level":"top","viewed_level":")" + groupName(outer) + R"(","trail":[")" +
                           groupName(inner) + R"("],"groups":[{"id":")" + groupName(inner) +
                           R"(","title":"","parent":")" + groupName(outer) + R"(",)" + box(inner) +
                           R"(,"members":["0x5903"]},{"id":")" + groupName(outer) +
                           R"(","title":"Re\"search","parent":"top",)" + box(outer) + R"(,"members":["0x5902"]}])";
  CHECK(levelsStatusJson(ws, address) == want);
  // The agent verbs' reply for a group: the same fields, without the members.
  CHECK(agentGroupJson(ws, outer) == R"({"id":")" + groupName(outer) + R"(","title":"Re\"search","parent":"top",)" +
                                         box(outer) + "}");
}

// An agent organizes the Map-only windows it opened into groups (`tapestry-agent group-*`). Each op
// is checked whole first: a working-set window is never an item, and a refused op changes nothing.
void TestAgentGroupOps() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  const WindowId work = 6001;
  CHECK(ws.admitWindow(work, /*tiled=*/true, 10));
  for (WindowId w : {6101, 6102, 6103, 6104}) CHECK(ws.admitWindow(w, /*tiled=*/false, 10));
  const auto set_of = [](const std::vector<WindowId>& v) { return std::set<WindowId>(v.begin(), v.end()); };

  // Refusals, in the contract's order, before anything moves.
  auto r = ws.agentCreateGroup({6101, 9999}, "News", 20);
  CHECK(r.error == AgentGroupError::kNoSuchWindow);
  r = ws.agentCreateGroup({6101, groupCardId(7)}, "News", 20);
  CHECK(r.error == AgentGroupError::kNoSuchGroup);
  r = ws.agentCreateGroup({6101, work}, "News", 20);
  CHECK(r.error == AgentGroupError::kInWorkingSet && r.windows == std::vector<WindowId>{work});
  for (const char* bad : {"", " News", "News ", "a\nb", "a\tb"})
    CHECK(ws.agentCreateGroup({6101}, bad, 20).error == AgentGroupError::kBadTitle);
  CHECK(ws.agentCreateGroup({6101}, std::string(65, 'x'), 20).error == AgentGroupError::kBadTitle);
  CHECK(ws.groups().empty() && ws.levelOf(6101) == std::optional<LevelId>(kTopLevel));

  // A group at the top level, titled; a repeated item counts once.
  r = ws.agentCreateGroup({6101, 6102, 6101}, "Two  words", 30);
  CHECK(r.ok() && r.group != 0);
  const GroupId news = r.group;
  CHECK_TREE(ws);
  CHECK(ws.groupParent(news) == std::optional<LevelId>(kTopLevel) && ws.groupTitle(news) == "Two  words");
  CHECK(set_of(ws.groupMembers(news)) == std::set<WindowId>({6101, 6102}));
  CHECK(ws.tiledLevel() == kTopLevel && ws.activeWindows() == std::set<WindowId>{work});

  // The user's tiled level is a group; a window arriving Map-only lands there. A group an agent
  // makes of it is made at the top, its items taken there first.
  const GroupId tiled = ws.createGroup(kTopLevel, {work}, 40);
  CHECK(ws.tiledLevel() == tiled);
  CHECK(ws.admitWindow(6105, /*tiled=*/false, 50));
  CHECK(ws.levelOf(6105) == std::optional<LevelId>(tiled));
  r = ws.agentCreateGroup({6105, 6103}, "Later", 60);
  CHECK(r.ok() && ws.groupParent(r.group) == std::optional<LevelId>(kTopLevel));
  const GroupId later = r.group;
  CHECK(set_of(ws.groupMembers(later)) == std::set<WindowId>({6105, 6103}));
  CHECK(ws.groupMembers(tiled) == std::vector<WindowId>{work} && ws.tiledLevel() == tiled);
  CHECK(ws.activeWindows() == std::set<WindowId>{work});
  CHECK_TREE(ws);

  // Moving: into a group, out to the top, a group into another; refused into itself or a group
  // inside it, and for a working-set window or a group that isn't there.
  CHECK(ws.agentMoveItems(news, {6104}, 70).ok() && ws.levelOf(6104) == std::optional<LevelId>(news));
  CHECK(ws.agentMoveItems(news, {6104}, 75).ok());  // already there: nothing to do
  CHECK(ws.agentMoveItems(later, {groupCardId(news)}, 80).ok());
  CHECK(ws.groupParent(news) == std::optional<LevelId>(later));
  CHECK(ws.agentMoveItems(news, {groupCardId(later)}, 90).error == AgentGroupError::kWouldNest);
  CHECK(ws.agentMoveItems(later, {groupCardId(later)}, 90).error == AgentGroupError::kWouldNest);
  CHECK(ws.agentMoveItems(news, {work}, 90).error == AgentGroupError::kInWorkingSet);
  // A group holding the working set is the user's too: refused as an item, by the windows inside.
  r = ws.agentMoveItems(later, {groupCardId(tiled)}, 90);
  CHECK(r.error == AgentGroupError::kInWorkingSet && r.windows == std::vector<WindowId>{work});
  CHECK(ws.agentCreateGroup({groupCardId(tiled), 6104}, "Work", 90).error == AgentGroupError::kInWorkingSet);
  CHECK(ws.groupParent(tiled) == std::optional<LevelId>(kTopLevel));
  CHECK(ws.agentMoveItems(99, {6104}, 90).error == AgentGroupError::kNoSuchGroup);
  CHECK(ws.levelOf(work) == std::optional<LevelId>(tiled) && ws.groupParent(later) == std::optional<LevelId>(kTopLevel));
  CHECK(ws.agentMoveItems(kTopLevel, {6104}, 100).ok() && ws.levelOf(6104) == std::optional<LevelId>(kTopLevel));
  CHECK_TREE(ws);

  // Renaming.
  CHECK(ws.agentRenameGroup(news, "Reading").ok() && ws.groupTitle(news) == "Reading");
  CHECK(ws.agentRenameGroup(news, "").error == AgentGroupError::kBadTitle && ws.groupTitle(news) == "Reading");
  CHECK(ws.agentRenameGroup(99, "x").error == AgentGroupError::kNoSuchGroup);
  CHECK(ws.agentRenameGroup(kTopLevel, "x").error == AgentGroupError::kNoSuchGroup);

  // Closing: every window inside, the groups inside it too; never a group holding the user's work.
  r = ws.agentCloseGroup(later);
  CHECK(r.ok() && set_of(r.windows) == std::set<WindowId>({6105, 6103, 6101, 6102}));
  CHECK(ws.hasLevel(later));  // nothing goes until the windows close
  r = ws.agentCloseGroup(tiled);
  CHECK(r.error == AgentGroupError::kInWorkingSet && r.windows == std::vector<WindowId>{work});
  CHECK(ws.agentCloseGroup(99).error == AgentGroupError::kNoSuchGroup);
  for (WindowId w : {6101, 6102}) ws.removeWindow(w, 110);
  CHECK(!ws.hasLevel(news) && ws.hasLevel(later));  // emptied, it went
  CHECK_TREE(ws);

  // An item inside a group also named: it moves out first, and a group it leaves empty goes.
  const GroupId solo = ws.createGroup(kTopLevel, {6104}, 120);
  CHECK(ws.agentMoveItems(solo, {6103}, 125).ok());  // solo holds 6104 and 6103
  CHECK(ws.agentMoveItems(later, {6104}, 126).ok());  // and now 6103 alone
  r = ws.agentCreateGroup({groupCardId(solo), 6103}, "Merged", 130);
  CHECK(r.ok() && !ws.hasLevel(solo) && ws.groupMembers(r.group) == std::vector<WindowId>{6103});
  CHECK_TREE(ws);

  // With the Map open on the group an op empties, the view goes to the level that held it.
  ws.setMapOpen(true);
  CHECK(ws.enter(r.group, 140).action == NavAction::kSwitchedLevel);
  CHECK(ws.agentMoveItems(kTopLevel, {6103}, 150).ok());
  CHECK(ws.viewedLevel() == kTopLevel && ws.mapOpen());
  CHECK_TREE(ws);
}

// An agent places a group's card as it places a Map-only window's: where it asked, kept there
// across the Map's tidying on opening and size syncs, until the user drags it or the group moves
// or goes.
void TestAgentPlacesGroupCards() {
  using holodesk::canvas::Bounds;
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  CHECK(ws.admitWindow(6201, /*tiled=*/true, 10));
  for (WindowId w : {6301, 6302, 6303, 6304}) CHECK(ws.admitWindow(w, /*tiled=*/false, 20, std::pair{900.0, 600.0}));
  const auto g = ws.agentCreateGroup({6301, 6302}, "Far", 30).group;
  const auto h = ws.agentCreateGroup({6303}, "Near", 40).group;
  CHECK(g && h);
  const WindowId card = groupCardId(g);
  const Bounds working = *ws.itemBounds(6201);

  CHECK(ws.agentPlaceGroup(99, 0, 0, 50).error == AgentGroupError::kNoSuchGroup);
  CHECK(ws.agentPlaceGroup(kTopLevel, 0, 0, 50).error == AgentGroupError::kNoSuchGroup);
  const double far_x = working.x - 20000;
  auto r = ws.agentPlaceGroup(g, far_x, 300, 50);
  CHECK(r.ok() && r.bounds && r.bounds->x == far_x && r.bounds->y == 300);
  CHECK(ws.isPlaced(card) && *ws.itemBounds(card) == *r.bounds);
  CHECK_TREE(ws);

  // Open the Map (from Working mode it tidies the ground between cards): the card stays put.
  const Bounds placed = *ws.itemBounds(card);
  ws.openOnTiledLevel(60);
  ws.openOnWorkingSet(60);
  ws.setMapOpen(true);
  ws.engine().AdvanceCamera(20000);
  CHECK(*ws.itemBounds(card) == placed);
  ws.escape(70);
  ws.openOnWorkingSet(80);
  CHECK(*ws.itemBounds(card) == placed);
  // An unplaced group's card is tidied as before: pulled in toward the working set.
  auto pushed = ws.engine().layout();
  for (auto& c : pushed.cards)
    if (holodesk::canvas::Top(c) == groupCardId(h)) c.bounds.x = working.right() + 30000;
  CHECK(ws.engine().ObserveLayout(pushed, 90, holodesk::canvas::MotionReason::kTile));
  ws.openOnWorkingSet(100);
  CHECK(ws.itemBounds(groupCardId(h))->x < working.right() + 30000);
  CHECK(*ws.itemBounds(card) == placed);

  // A size sync's repair shifts it: reapplying puts it back.
  auto shifted = ws.engine().layout();
  for (auto& c : shifted.cards)
    if (holodesk::canvas::Top(c) == card) c.bounds.x += 500;
  CHECK(ws.engine().ObserveLayout(shifted, 110, holodesk::canvas::MotionReason::kTile));
  CHECK(ws.reapplyPlacements(120) && *ws.itemBounds(card) == placed);

  // In a nested group's Map, not the one viewed: placed there, in its parent's world.
  CHECK(ws.agentMoveItems(h, {card}, 130).ok());
  CHECK(!ws.isPlaced(card));  // a move to another level drops the placement
  r = ws.agentPlaceGroup(g, 5000, 200, 140);
  CHECK(r.ok() && ws.isPlaced(card) && ws.itemBounds(card)->x == 5000);
  CHECK_TREE(ws);

  // The user drags it: no longer placed.
  CHECK(ws.agentMoveItems(kTopLevel, {card}, 150).ok());
  CHECK(ws.agentPlaceGroup(g, far_x, 300, 160).ok());
  const auto* dragged = holodesk::canvas::WindowCard(ws.engine().layout(), card);
  CHECK(dragged != nullptr);
  if (dragged) ws.userMovedCard(dragged->id);
  CHECK(!ws.isPlaced(card));

  // A group that goes takes its placement with it.
  CHECK(ws.agentPlaceGroup(g, far_x, 300, 170).ok());
  ws.removeWindow(6301, 180);
  ws.removeWindow(6302, 190);
  CHECK(!ws.hasLevel(g) && !ws.isPlaced(card));
  CHECK_TREE(ws);
  CHECK(ws.agentPlaceGroup(h, 0, 0, 200).ok());
  CHECK(ws.dissolveGroup(h, 210) && !ws.isPlaced(groupCardId(h)));
  CHECK_TREE(ws);
}

// The close X sits at the right end of every card's title bar, a group's too. The minus sits left
// of it on a window's card inside a group and on every group's card; a window's card at the top has
// none.
void TestCardHeaderBadges() {
  PresentedCard card;
  card.window = 4301;
  card.bounds = {100, 100, 320, 240};
  card.hits.title = {100, 100, 320, 30};
  const auto top = computeCardHeaderLayout(card);
  CHECK(top.minus_badge.width == 0 && top.close_badge.width > 0);
  CHECK(std::abs(top.close_badge.right() - (card.hits.title.right() - kBadgePadDip)) < 1e-9);

  const auto inside = computeCardHeaderLayout(card, /*inside_group=*/true);
  CHECK(inside.close_badge == top.close_badge);
  CHECK(inside.minus_badge.width > 0 && inside.minus_badge.right() < inside.close_badge.x);
  CHECK(inside.title_text.right() <= inside.minus_badge.x);
  const Point minus{inside.minus_badge.x + 5, inside.minus_badge.y + 5};
  CHECK(hitCardControl(card, minus, true) == CardControlHit::kMinus);
  CHECK(hitCardControl(card, minus, false) == CardControlHit::kNone);
  CHECK(hitCardControl(card, {inside.close_badge.x + 5, inside.close_badge.y + 5}, true) ==
        CardControlHit::kClose);

  // A group's card: the X where a window's is and a minus where a window's inside a group is, at
  // the top as inside a group. Its title (with the pencil's room) stops short of the minus.
  card.window = groupCardId(3);
  for (const bool nested : {false, true}) {
    const auto group = computeCardHeaderLayout(card, nested);
    CHECK(group.close_badge == top.close_badge);
    CHECK(group.minus_badge == inside.minus_badge);
    CHECK(std::abs(group.title_text.x - top.title_text.x) < 1e-9);
    CHECK(std::abs(group.title_text.right() + kBadgeSizeDip + kPencilGapDip - inside.title_text.right()) < 1e-9);
    CHECK(group.pencil_badge.right() <= group.minus_badge.x);
    CHECK(hitCardControl(card, {group.close_badge.x + 5, group.close_badge.y + 5}, nested) ==
          CardControlHit::kClose);
    CHECK(hitCardControl(card, minus, nested) == CardControlHit::kMinus);
  }
  // A stacked card keeps its stack badge left of them.
  card.window = 4301;
  card.stack_size = 2;
  const auto stacked = computeCardHeaderLayout(card, true);
  CHECK(stacked.stack_badge.width > 0 && stacked.stack_badge.right() < stacked.minus_badge.x);
}

// Shift picks cards, windows and groups alike, in the level viewed; letting go of Shift makes a
// group of two or more. SUPER picks only windows, and one pick's purpose drops the other's.
void TestShiftPickMakesGroup() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {4301, 4302, 4303, 4304, 4305}) CHECK(ws.admitWindow(w, /*tiled=*/w < 4303, 10));
  const GroupId g = ws.createGroup(kTopLevel, {4304, 4305}, 20);
  CHECK(!ws.togglePick(4303, PickPurpose::kGroup));  // only while the Map is open
  ws.setMapOpen(true);

  // SUPER refuses a group's card; Shift takes it, and a window outside the level viewed is refused.
  CHECK(!ws.togglePick(groupCardId(g)));
  CHECK(ws.togglePick(4301));
  CHECK(ws.picking(PickPurpose::kFocusMode));
  CHECK(ws.togglePick(groupCardId(g), PickPurpose::kGroup));
  CHECK(ws.picking(PickPurpose::kGroup) && !ws.picking(PickPurpose::kFocusMode));
  CHECK(ws.pickedWindows() == std::vector<WindowId>{groupCardId(g)});  // the SUPER pick went
  CHECK(!ws.togglePick(4304, PickPurpose::kGroup));  // inside g, not in the Map viewed
  CHECK(!ws.commitPick(30));                         // a Shift pick never goes to focus mode
  CHECK(!ws.picking());

  // One card picked: no group, and the pick goes.
  CHECK(ws.togglePick(4303, PickPurpose::kGroup));
  CHECK(ws.groupPick(40) == 0);
  CHECK(!ws.picking() && ws.groups() == std::vector<GroupId>{g});

  // A second click takes a card back out; a SUPER pick is no group pick.
  CHECK(ws.togglePick(4303, PickPurpose::kGroup));
  CHECK(!ws.togglePick(4303, PickPurpose::kGroup));
  CHECK(ws.togglePick(4303));
  CHECK(ws.groupPick(45) == 0 && ws.picking(PickPurpose::kFocusMode));
  ws.clearPick();

  // A window and a group make a group, which holds both, at the level viewed.
  CHECK(ws.togglePick(4303, PickPurpose::kGroup));
  CHECK(ws.togglePick(groupCardId(g), PickPurpose::kGroup));
  const GroupId made = ws.groupPick(50);
  CHECK(made != 0 && made != g);
  CHECK_TREE(ws);
  CHECK(!ws.picking());
  CHECK(ws.groupParent(made) == std::optional<LevelId>(kTopLevel));
  CHECK(ws.groupParent(g) == std::optional<LevelId>(made));
  CHECK(ws.levelOf(4303) == std::optional<LevelId>(made));
  CHECK(ws.viewedLevel() == kTopLevel);
}

// A Shift marquee picks the cards it touches, a group's included; a SUPER one only windows.
void TestShiftMarqueePicksGroups() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {4311, 4312, 4313}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  const GroupId g = ws.createGroup(kTopLevel, {4311, 4312}, 20);
  ws.setMapOpen(true);
  const auto marquee = [&](PickPurpose purpose, double now) {
    ws.engine().Project(now);
    // Across the whole work area from its top-left corner: every card.
    const Point from{2, 40}, to{1915, 1070};
    CHECK(ws.engine().PointerDown(from, 1, 1, now));
    ws.engine().PointerMove({(from.x + to.x) / 2, (from.y + to.y) / 2}, now + 10);
    ws.engine().PointerMove(to, now + 20);
    CHECK(ws.pickMarquee(now + 30, purpose));
  };
  marquee(PickPurpose::kGroup, 1000);
  auto picked = ws.pickedWindows();
  std::ranges::sort(picked);
  CHECK(picked == std::vector<WindowId>({4313, groupCardId(g)}));
  ws.clearPick();
  marquee(PickPurpose::kFocusMode, 2000);
  CHECK(ws.pickedWindows() == std::vector<WindowId>{4313});
  ws.clearPick();

  // The rectangle a right-drag draws (a mouse's, whose left-drag pans) picks the same way, for
  // either purpose; the same left-drag from a mouse pans and picks nothing.
  const auto drag = [&](int button, bool mouse, PickPurpose purpose, double now) {
    ws.engine().Project(now);
    const Point from{2, 40}, to{1915, 1070};
    CHECK(ws.engine().PointerDown(from, button, 1, now));
    ws.engine().SetPrimaryDragPans(mouse);
    ws.engine().PointerMove({(from.x + to.x) / 2, (from.y + to.y) / 2}, now + 10);
    ws.engine().PointerMove(to, now + 20);
    const bool took = ws.pickMarquee(now + 30, purpose);
    if (!took) ws.engine().Cancel(now + 30);
    return took;
  };
  CHECK(drag(3, /*mouse=*/true, PickPurpose::kGroup, 3000));
  picked = ws.pickedWindows();
  std::ranges::sort(picked);
  CHECK(picked == std::vector<WindowId>({4313, groupCardId(g)}));
  ws.clearPick();
  CHECK(drag(3, /*mouse=*/true, PickPurpose::kFocusMode, 4000));
  CHECK(ws.pickedWindows() == std::vector<WindowId>{4313});
  ws.clearPick();
  CHECK(!drag(1, /*mouse=*/true, PickPurpose::kGroup, 5000));
  CHECK(!ws.picking());
}

// The minus: a window's card out of the group a level. A window at the top has none; a group's card
// has one wherever it is (TestMinusUnpacksGroup).
void TestMinusItem() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {4321, 4322, 4323, 4324}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  const GroupId inner = ws.createGroup(kTopLevel, {4321, 4322}, 20);
  const GroupId outer = ws.createGroup(kTopLevel, {groupCardId(inner), 4323}, 30);
  CHECK(!ws.minusItem(4324, 40));                   // the Map is closed
  CHECK(!ws.minusItem(groupCardId(outer), 40));     // nor a group's, with the Map closed
  CHECK(ws.hasLevel(outer));
  ws.setMapOpen(true);
  CHECK(!ws.minusItem(4324, 40));                   // a window at the top
  CHECK(!ws.minusItem(4323, 40));                   // not in the Map viewed
  CHECK(!ws.minusItem(groupCardId(inner), 40));     // a group's card not in the Map viewed
  CHECK(ws.hasLevel(inner) && ws.groupParent(inner) == std::optional<LevelId>(outer));
  CHECK(ws.enter(outer, 50).action == NavAction::kSwitchedLevel);
  CHECK(ws.minusItem(4323, 70));                    // a window inside: up a level
  CHECK(ws.levelOf(4323) == std::optional<LevelId>(kTopLevel));
  CHECK(ws.hasLevel(outer) && ws.viewedLevel() == outer);  // the group inside keeps outer
  CHECK_TREE(ws);
}

// The minus on a group's card unpacks the group one level, at the top as inside a group: its cards,
// windows and nested groups alike, go to the Map it was in, and the group goes. A nested group moves
// up whole, still holding its windows. No window is asked to close.
void TestMinusUnpacksGroup() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {4341, 4342, 4343, 4344, 4345}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  const GroupId deepest = ws.createGroup(kTopLevel, {4341}, 20);
  const GroupId inner = ws.createGroup(kTopLevel, {groupCardId(deepest), 4342}, 25);
  const GroupId outer = ws.createGroup(kTopLevel, {groupCardId(inner), 4343}, 30);
  ws.setMapOpen(true);
  (void)ws.takeCloseEffects();

  // Inside outer: inner's minus puts deepest's card and 4342 in outer, the view staying on outer.
  CHECK(ws.enter(outer, 40).action == NavAction::kSwitchedLevel);
  CHECK(ws.minusItem(groupCardId(inner), 50));
  CHECK(!ws.hasLevel(inner));
  CHECK(ws.levelOf(4342) == std::optional<LevelId>(outer));
  CHECK(ws.hasLevel(deepest) && ws.groupParent(deepest) == std::optional<LevelId>(outer));
  CHECK(ws.levelOf(4341) == std::optional<LevelId>(deepest));  // a nested group keeps its windows
  CHECK(ws.viewedLevel() == outer);
  CHECK_TREE(ws);

  // At the top: outer's minus puts everything it held at the top level.
  CHECK(ws.up(60).action != NavAction::kNone);
  CHECK(ws.viewedLevel() == kTopLevel);
  CHECK(ws.minusItem(groupCardId(outer), 70));
  CHECK(!ws.hasLevel(outer));
  for (WindowId w : {4342, 4343}) CHECK(ws.levelOf(w) == std::optional<LevelId>(kTopLevel));
  CHECK(ws.groupParent(deepest) == std::optional<LevelId>(kTopLevel));
  CHECK(ws.levelOf(4341) == std::optional<LevelId>(deepest));
  CHECK(ws.viewedLevel() == kTopLevel);
  CHECK_TREE(ws);

  // Nothing closed along the way.
  CHECK(ws.takeCloseEffects().empty());
}

// A group's card in a pick goes with the group when the minus unpacks it, as when it empties.
void TestMinusUnpacksPickedGroup() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {4351, 4352, 4353}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  const GroupId g = ws.createGroup(kTopLevel, {4351, 4352}, 20);
  ws.setMapOpen(true);
  CHECK(ws.togglePick(groupCardId(g), PickPurpose::kGroup));
  CHECK(ws.togglePick(4353, PickPurpose::kGroup));
  CHECK(ws.minusItem(groupCardId(g), 30));
  CHECK(!ws.hasLevel(g));
  CHECK(!ws.isPicked(groupCardId(g)));
  CHECK(ws.isPicked(4353));
  CHECK_TREE(ws);
}

// The minus ends a card drag under way before it unpacks the group.
void TestMinusEndsGesture() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {4361, 4362, 4363}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  const GroupId g = ws.createGroup(kTopLevel, {4361, 4362}, 20);
  ws.setMapOpen(true);
  double now = 1000;
  const auto view = ws.engine().Project(now);
  PresentedCard c{};
  for (const auto& pc : view.cards)
    if (pc.window == groupCardId(g)) c = pc;
  CHECK(c.bounds.width > 0);
  const Point from{c.hits.title.x + 20, c.hits.title.y + c.hits.title.height / 2};
  CHECK(ws.engine().PointerDown(from, 1, 1, now += 16));
  for (int i = 1; i <= 10; ++i) ws.engine().PointerMove({from.x + 10 * i, from.y + 5 * i}, now += 16);
  CHECK(ws.engine().gesture().kind != GestureKind::kIdle);
  CHECK(ws.minusItem(groupCardId(g), now += 16));
  CHECK(ws.engine().gesture().kind == GestureKind::kIdle);
  CHECK(!ws.hasLevel(g));
  CHECK(ws.levelOf(4361) == std::optional<LevelId>(kTopLevel));
  CHECK_TREE(ws);
}

// Every window inside a group, its nested groups' too, in its Map's card order with a group's card
// standing for that group's windows; never a group's card. None for the top level or no group.
void TestGroupWindowsDeep() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {4331, 4332, 4333, 4334, 4335, 4336}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  const GroupId deepest = ws.createGroup(kTopLevel, {4331}, 20);
  const GroupId inner = ws.createGroup(kTopLevel, {groupCardId(deepest), 4332}, 30);
  const GroupId outer = ws.createGroup(kTopLevel, {4333, groupCardId(inner), 4334}, 40);
  CHECK_TREE(ws);

  CHECK(ws.groupWindowsDeep(deepest) == std::vector<WindowId>{4331});
  const auto inner_windows = ws.groupWindowsDeep(inner);
  std::vector<WindowId> want_inner;
  for (WindowId item : ws.groupMembers(inner)) {
    if (item == groupCardId(deepest)) want_inner.push_back(4331);
    else want_inner.push_back(item);
  }
  CHECK(inner_windows == want_inner);
  CHECK(std::ranges::is_permutation(inner_windows, std::vector<WindowId>{4331, 4332}));

  // The outer group's: its Map's cards in order, the inner group's card expanded in its place.
  std::vector<WindowId> want_outer;
  for (WindowId item : ws.groupMembers(outer)) {
    if (item == groupCardId(inner)) want_outer.insert(want_outer.end(), want_inner.begin(), want_inner.end());
    else want_outer.push_back(item);
  }
  const auto outer_windows = ws.groupWindowsDeep(outer);
  CHECK(outer_windows == want_outer);
  CHECK(std::ranges::is_permutation(outer_windows, std::vector<WindowId>{4331, 4332, 4333, 4334}));
  CHECK(std::ranges::none_of(outer_windows, [](WindowId w) { return isGroupCard(w); }));

  // The windows at the top are no group's.
  CHECK(ws.groupWindowsDeep(kTopLevel).empty());
  CHECK(ws.groupWindowsDeep(99).empty());
}

// A group's X asks every window inside it to close, nested groups' included, and nothing else; the
// group stays until its last window has gone, keeping what an app left open. A window's X asks
// only that window. Only from the Map viewed, with the Map open.
void TestCloseItem() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {4341, 4342, 4343, 4344, 4345}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  const GroupId inner = ws.createGroup(kTopLevel, {4341, 4342}, 20);
  const GroupId outer = ws.createGroup(kTopLevel, {groupCardId(inner), 4343}, 30);
  const GroupId other = ws.createGroup(kTopLevel, {4344}, 35);
  const auto sorted = [](std::vector<WindowId> v) {
    std::ranges::sort(v);
    return v;
  };

  CHECK(!ws.closeItem(groupCardId(outer), 40));  // the Map is closed
  CHECK(ws.takeCloseEffects().empty());
  ws.setMapOpen(true);
  CHECK(!ws.closeItem(groupCardId(inner), 40));  // not in the Map viewed
  CHECK(ws.takeCloseEffects().empty());

  // A window's X at the top: that window only.
  CHECK(ws.closeItem(4345, 50));
  CHECK(ws.takeCloseEffects() == std::vector<WindowId>{4345});

  // The outer group's X: every window in it and in the group inside it, in groupWindowsDeep's
  // order. Nothing changes until they go: the groups, the view, the other group.
  CHECK(ws.closeItem(groupCardId(outer), 60));
  CHECK(ws.takeCloseEffects() == ws.groupWindowsDeep(outer));
  CHECK(sorted(ws.groupWindowsDeep(outer)) == std::vector<WindowId>({4341, 4342, 4343}));
  CHECK(ws.hasLevel(outer) && ws.hasLevel(inner) && ws.hasLevel(other));
  CHECK(ws.viewedLevel() == kTopLevel && ws.mapOpen());
  CHECK(ws.takeCloseEffects().empty());

  // An app that refuses keeps its window, and its group with it; the rest go as they close.
  CHECK(ws.removeWindow(4341, 70).removed);
  CHECK(ws.removeWindow(4343, 70).removed);
  CHECK(ws.hasLevel(outer) && ws.hasLevel(inner));
  CHECK(ws.groupWindowsDeep(outer) == std::vector<WindowId>{4342});
  CHECK_TREE(ws);
  // Its last window closing takes the inner group and then the outer, emptied, with it.
  CHECK(ws.removeWindow(4342, 80).removed);
  CHECK(!ws.hasLevel(inner) && !ws.hasLevel(outer) && ws.hasLevel(other));
  CHECK_TREE(ws);

  // Inside a group: a group's card there closes its own windows only, a window's card that window.
  CHECK(ws.admitWindow(4346, /*tiled=*/true, 90));
  const GroupId around = ws.createGroup(kTopLevel, {4346, groupCardId(other)}, 100);
  CHECK(around != 0);
  CHECK(ws.enter(around, 110).action == NavAction::kSwitchedLevel);
  CHECK(!ws.closeItem(groupCardId(around), 120));  // its own card is in the Map above
  CHECK(ws.closeItem(groupCardId(other), 120));
  CHECK(ws.takeCloseEffects() == std::vector<WindowId>{4344});
  CHECK(ws.closeItem(4346, 130));
  CHECK(ws.takeCloseEffects() == std::vector<WindowId>{4346});
}

// The closes a group's X queued survive whatever happens before the plugin takes them: the view
// moving to another level, and a group inside going (dissolved, or emptied) in between.
void TestCloseItemQueuedCloses() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {4351, 4352, 4353, 4354}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  const GroupId inner = ws.createGroup(kTopLevel, {4351, 4352}, 20);
  const GroupId outer = ws.createGroup(kTopLevel, {groupCardId(inner), 4353}, 30);
  const auto sorted = [](std::vector<WindowId> v) {
    std::ranges::sort(v);
    return v;
  };
  ws.setMapOpen(true);

  // Into the group before the closes are taken.
  CHECK(ws.closeItem(groupCardId(outer), 40));
  CHECK(ws.enter(outer, 50).action == NavAction::kSwitchedLevel);
  CHECK(sorted(ws.takeCloseEffects()) == std::vector<WindowId>({4351, 4352, 4353}));

  // The group inside dissolved before they are taken.
  CHECK(ws.jumpTo(kTopLevel, 60).action != NavAction::kNone);
  CHECK(ws.viewedLevel() == kTopLevel);
  CHECK(ws.closeItem(groupCardId(outer), 70));
  CHECK(ws.dissolveGroup(inner, 80));
  CHECK(!ws.hasLevel(inner));
  CHECK(sorted(ws.takeCloseEffects()) == std::vector<WindowId>({4351, 4352, 4353}));
  CHECK_TREE(ws);

  // The whole group emptied (its windows gone) before they are taken.
  CHECK(ws.closeItem(groupCardId(outer), 90));
  for (WindowId w : {4351, 4352, 4353}) CHECK(ws.removeWindow(w, 100).removed);
  CHECK(!ws.hasLevel(outer));
  CHECK(sorted(ws.takeCloseEffects()) == std::vector<WindowId>({4351, 4352, 4353}));
  CHECK(ws.takeCloseEffects().empty());
  CHECK_TREE(ws);
}

// A stacked card inside a group (two windows on one card, as a stack the engine was let make): a
// group's X closes every window on it, not only the top one.
void TestCloseItemStackedCard() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {4361, 4362, 4363, 4364}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  const GroupId g = ws.createGroup(kTopLevel, {4361, 4362, 4363}, 20);
  ws.setMapOpen(true);
  CHECK(ws.enter(g, 30).action == NavAction::kSwitchedLevel);
  // Let the group's Map stack 4361 and 4362: one shared stack context, then drag one onto the other.
  holodesk::canvas::StackContexts contexts;
  contexts.emplace(4361, "shared");
  contexts.emplace(4362, "shared");
  contexts.emplace(4363, "own");
  ws.engine().SetStackContexts(contexts, 40);
  const auto view = ws.engine().Project(50);
  const PresentedCard* a = nullptr;
  const PresentedCard* b = nullptr;
  for (const auto& c : view.cards) {
    if (c.window == 4361) a = &c;
    if (c.window == 4362) b = &c;
  }
  CHECK(a && b);
  if (!a || !b) return;
  const Point from{a->hits.title.x + 20, a->hits.title.y + 10};
  const Point onto{b->hits.title.x + 20, b->hits.title.y + 10};
  CHECK(ws.engine().PointerDown(from, 1, 1, 60));
  double t = 70;
  for (int i = 1; i <= 10; ++i, t += 16)
    ws.engine().PointerMove({from.x + (onto.x - from.x) * i / 10, from.y + (onto.y - from.y) * i / 10}, t);
  ws.engine().PointerUp(onto, 1, t);
  ws.engine().Project(t + 1000);
  bool stacked = false;
  for (const auto& c : ws.engine().layout().cards) stacked = stacked || c.windows.size() == 2;
  CHECK(stacked);

  CHECK(ws.jumpTo(kTopLevel, t + 1100).action != NavAction::kNone);
  ws.takeCloseEffects();
  CHECK(ws.closeItem(groupCardId(g), t + 1200));
  auto closes = ws.takeCloseEffects();
  std::ranges::sort(closes);
  CHECK(closes == std::vector<WindowId>({4361, 4362, 4363}));
}

// A card dragged by its title bar over a group's card has that group as its drop target, and let
// go there joins it; over bare ground or another window's card, the drag ends as ever.
void TestDropIntoGroup() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {4331, 4332, 4333, 4334}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  const GroupId g = ws.createGroup(kTopLevel, {4331, 4332}, 20);
  ws.setMapOpen(true);
  double now = 1000;
  const auto card = [&](WindowId item) {
    const auto view = ws.engine().Project(now);
    for (const auto& c : view.cards)
      if (c.window == item) return c;
    return PresentedCard{};
  };
  const auto drag = [&](WindowId item, Point to) {
    const auto c = card(item);
    const Point from{c.hits.title.x + 20, c.hits.title.y + c.hits.title.height / 2};
    CHECK(ws.engine().PointerDown(from, 1, 1, now += 16));
    for (int i = 1; i <= 10; ++i) {
      const Point p{from.x + (to.x - from.x) * i / 10, from.y + (to.y - from.y) * i / 10};
      ws.engine().PointerMove(p, now += 16);
      ws.trackDropTarget(p, now);
    }
  };
  const auto target = card(groupCardId(g));
  CHECK(target.bounds.width > 0);
  const Point onto{target.bounds.x + target.bounds.width / 2, target.bounds.y + target.bounds.height / 2};

  // Onto another window's card: no target, the release is the engine's.
  const auto other = card(4334);
  drag(4333, {other.bounds.x + other.bounds.width / 2, other.bounds.y + other.bounds.height / 2});
  CHECK(ws.dropTarget() == 0);
  CHECK(!ws.dropIntoGroup(ws.engine().gesture().current, now));
  ws.engine().PointerUp(ws.engine().gesture().current, 1, now += 16);
  CHECK(ws.levelOf(4333) == std::optional<LevelId>(kTopLevel));
  ws.engine().Project(now += 1000);

  // Onto the group's card: it joins the group.
  drag(4333, onto);
  CHECK(ws.dropTarget() == g);
  CHECK(ws.dropIntoGroup(onto, now += 16));
  CHECK(ws.engine().gesture().kind == GestureKind::kIdle);
  CHECK(ws.dropTarget() == 0);
  CHECK(ws.levelOf(4333) == std::optional<LevelId>(g));
  CHECK_TREE(ws);
  CHECK(ws.viewedLevel() == kTopLevel);

  // A group's card is no drop target for itself, nor is anything with no drag under way.
  ws.engine().Project(now += 1000);
  CHECK(ws.dropTargetAt(onto, now) == 0);
}

// A plain click on a group card's body enters it; a drag there is a marquee (a mouse's left-drag
// pans), and a press on a window's card or with another button enters nothing.
void TestGroupBodyClick() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {4341, 4342, 4343}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  const GroupId g = ws.createGroup(kTopLevel, {4341, 4342}, 20);
  ws.setMapOpen(true);
  double now = 1000;
  const auto view = ws.engine().Project(now);
  PresentedCard group, window;
  for (const auto& c : view.cards) {
    if (c.window == groupCardId(g)) group = c;
    if (c.window == 4343) window = c;
  }
  const Point body{group.hits.content.x + group.hits.content.width / 2,
                   group.hits.content.y + group.hits.content.height / 2};
  CHECK(ws.engine().PointerDown(body, 1, 1, now += 16));
  CHECK(groupBodyClick(ws.engine().gesture(), 1) == g);
  CHECK(groupBodyClick(ws.engine().gesture(), 3) == 0);
  ws.engine().PointerMove({body.x + 60, body.y + 40}, now += 16);
  CHECK(groupBodyClick(ws.engine().gesture(), 1) == 0);  // a marquee now
  ws.engine().Cancel(now += 16);

  // A mouse's press (its primary drag pans): a click still enters, a drag pans and enters nothing,
  // and a pick's modifier held at the release picks nothing from a pan.
  CHECK(ws.engine().PointerDown(body, 1, 1, now += 16));
  ws.engine().SetPrimaryDragPans(true);
  CHECK(groupBodyClick(ws.engine().gesture(), 1) == g);
  ws.engine().PointerMove({body.x + 60, body.y + 40}, now += 16);
  CHECK(ws.engine().gesture().kind == GestureKind::kMapPan);
  CHECK(groupBodyClick(ws.engine().gesture(), 1) == 0);
  CHECK(!ws.pickMarquee(now += 16, PickPurpose::kGroup));
  CHECK(!ws.picking());
  ws.engine().PointerUp({body.x + 60, body.y + 40}, 1, now += 16);
  CHECK(ws.viewedLevel() == kTopLevel);
  ws.engine().Project(now += 1000);
  const auto panned = ws.engine().Project(now);
  for (const auto& c : panned.cards) {
    if (c.window == groupCardId(g)) group = c;
    if (c.window == 4343) window = c;
  }
  const Point body_now{group.hits.content.x + group.hits.content.width / 2,
                       group.hits.content.y + group.hits.content.height / 2};

  // A right press there: a click enters nothing (only a primary click does), and a right-drag is
  // the marquee, whichever device.
  CHECK(ws.engine().PointerDown(body_now, 3, 1, now += 16));
  CHECK(groupBodyClick(ws.engine().gesture(), 3) == 0);
  ws.engine().SetPrimaryDragPans(true);
  ws.engine().PointerMove({body_now.x + 60, body_now.y + 40}, now += 16);
  CHECK(ws.engine().gesture().kind == GestureKind::kSelection);
  CHECK(groupBodyClick(ws.engine().gesture(), 3) == 0);
  ws.engine().Cancel(now += 16);
  ws.engine().Project(now += 1000);
  for (const auto& c : ws.engine().Project(now).cards)
    if (c.window == 4343) window = c;

  const Point on_window{window.hits.content.x + 20, window.hits.content.y + 20};
  CHECK(ws.engine().PointerDown(on_window, 1, 1, now += 16));
  CHECK(ws.engine().gesture().kind == GestureKind::kMapOpen);
  CHECK(groupBodyClick(ws.engine().gesture(), 1) == 0);
  ws.engine().Cancel(now += 16);
  CHECK(groupBodyClick(ws.engine().gesture(), 1) == 0);  // nothing under way
}

// Three-finger swipes: straight down goes a level down, straight up climbs out of a group, only in
// one; everything else pans. Each moves a level once the fingers went 50 px its way, as they lift.
void TestSwipeClassifier() {
  using swipe::Kind;
  using swipe::Move;
  CHECK(swipe::classify(0, 9, true) == Kind::kUndecided);
  CHECK(swipe::classify(3, 12, false) == Kind::kDown);
  CHECK(swipe::classify(3, 12, true) == Kind::kDown);
  CHECK(swipe::classify(4.6, 10, true) == Kind::kDown);   // within 25 degrees of vertical
  CHECK(swipe::classify(4.8, 10, true) == Kind::kPan);    // just outside
  CHECK(swipe::classify(3, -12, true) == Kind::kUp);
  CHECK(swipe::classify(3, -12, false) == Kind::kPan);    // at the top, up pans
  CHECK(swipe::classify(4.8, -10, true) == Kind::kPan);
  CHECK(swipe::classify(12, 0, true) == Kind::kPan);
  CHECK(swipe::classify(-12, 1, false) == Kind::kPan);

  CHECK(swipe::onLift(Kind::kDown, 50, false) == Move::kDown);
  CHECK(swipe::onLift(Kind::kDown, 49, false) == Move::kNone);
  CHECK(swipe::onLift(Kind::kDown, 80, true) == Move::kNone);
  CHECK(swipe::onLift(Kind::kUp, -50, false) == Move::kUp);
  CHECK(swipe::onLift(Kind::kUp, -49, false) == Move::kNone);
  CHECK(swipe::onLift(Kind::kUp, 60, false) == Move::kNone);  // turned back down
  CHECK(swipe::onLift(Kind::kPan, -80, false) == Move::kNone);
  CHECK(swipe::onLift(Kind::kPan, 80, false) == Move::kNone);
}


// A group's card has a pencil just right of its title as drawn, inside the room the title keeps
// free for it; a window's card has none. The pencil is hit where it was drawn.
void TestGroupCardPencil() {
  PresentedCard card;
  card.window = groupCardId(5);
  card.bounds = {100, 100, 320, 240};
  card.hits.title = {100, 100, 320, 30};
  const auto unmeasured = computeCardHeaderLayout(card);
  CHECK(unmeasured.pencil_badge.width > 0);
  CHECK(unmeasured.title_text.right() <= unmeasured.pencil_badge.x);
  CHECK(unmeasured.minus_badge.width > 0 && unmeasured.pencil_badge.right() <= unmeasured.minus_badge.x);

  const auto short_title = computeCardHeaderLayout(card, false, 60.0);
  CHECK(short_title.title_text == unmeasured.title_text);  // the title's room doesn't depend on it
  CHECK(std::abs(short_title.pencil_badge.x - (short_title.title_text.x + 60.0 + kPencilGapDip)) < 1e-9);
  const auto long_title = computeCardHeaderLayout(card, false, 5000.0);
  CHECK(long_title.pencil_badge == unmeasured.pencil_badge);  // cut short at the room's end
  const auto no_title = computeCardHeaderLayout(card, false, -3.0);
  CHECK(std::abs(no_title.pencil_badge.x - (no_title.title_text.x + kPencilGapDip)) < 1e-9);

  const Point on_pencil{short_title.pencil_badge.x + 4, short_title.pencil_badge.y + 4};
  CHECK(hitCardControl(card, on_pencil, false, 60.0) == CardControlHit::kPencil);
  CHECK(hitCardControl(card, on_pencil, false, 200.0) == CardControlHit::kNone);  // the pencil moved on
  // However long the title, the minus stays the minus: the title is cut short before the pencil's room.
  const Point on_minus{short_title.minus_badge.x + 4, short_title.minus_badge.y + 4};
  CHECK(hitCardControl(card, on_minus, false, 5000.0) == CardControlHit::kMinus);
  CHECK(hitCardControl(card, {short_title.close_badge.x + 4, short_title.close_badge.y + 4}, false, 60.0) ==
        CardControlHit::kClose);

  card.window = 4401;
  const auto window = computeCardHeaderLayout(card, true, 60.0);
  CHECK(window.pencil_badge.width == 0);
  CHECK(hitCardControl(card, on_pencil, true, 60.0) == CardControlHit::kNone);

  // A card too narrow for a pencil has none.
  card.window = groupCardId(5);
  card.hits.title = {100, 100, 50, 30};
  CHECK(computeCardHeaderLayout(card).pencil_badge.width == 0);
}

// The body the thumbnails go in, and the blend that carries cards into a group's card.
void TestGroupBodyAndBlend() {
  PresentedCard card;
  card.hits.content = {100, 130, 300, 200};
  const auto body = groupBodyRect(card);
  CHECK(body == (Bounds{110, 140, 280, 180}));
  const auto rects = groupThumbRects({{0, 0, 800, 600}, {900, 0, 400, 600}, {1400, 100, 800, 500}}, body);
  CHECK(rects.size() == 3);
  for (const auto& r : rects) {
    CHECK(r.width > 0 && r.height > 0);
    CHECK(r.x >= body.x - 1e-9 && r.right() <= body.right() + 1e-9);
    CHECK(r.y >= body.y - 1e-9 && r.bottom() <= body.bottom() + 1e-9);
  }
  card.hits.content = {0, 0, 8, 8};  // a tiny card keeps a body
  CHECK(groupBodyRect(card).width > 0 && groupBodyRect(card).height > 0);

  GroupBlend blend;
  const Bounds from{0, 0, 400, 300}, to{500, 500, 40, 30};
  CHECK(blend.at(7, to, 0) == to);  // nothing recorded: already there
  CHECK(!blend.running(0));
  blend.record(7, from, 1000);
  CHECK(blend.at(7, to, 1000) == from);
  CHECK(blend.moving(7, 1000) && blend.running(1100) && !blend.moving(8, 1000));
  const auto mid = blend.at(7, to, 1000 + kGroupBlendMs / 2);
  CHECK(mid.x > from.x && mid.x < to.x && mid.width < from.width && mid.width > to.width);
  CHECK(mid.x > (from.x + to.x) / 2);  // eases out: past halfway at half time
  CHECK(blend.at(7, to, 1000 + kGroupBlendMs) == to);
  CHECK(!blend.running(1000 + kGroupBlendMs));
  CHECK(blend.at(7, to, 900) == to);  // a clock that went back draws it where it belongs
}

// Whether `inner` lies within `outer` on all four edges.
bool Inside(const Bounds& inner, const Bounds& outer) {
  return inner.x >= outer.x - 1e-9 && inner.y >= outer.y - 1e-9 && inner.right() <= outer.right() + 1e-9 &&
         inner.bottom() <= outer.bottom() + 1e-9;
}

// A group among a card's members draws its own members inside it, and a group among those theirs:
// every rect nests inside its parent's body and is clipped to it; the recursion stops at a
// thumbnail too small to read and, whatever the room, kNestedMaxDepth levels down.
void TestNestedGroupThumbs() {
  // A shape: open ones get a title strip and a body under it; small or deep ones are closed.
  const Bounds big{100, 100, 240, 160};
  const auto open = nestedGroupShape(big, 1);
  CHECK(open.open && open.strip.height > 0 && open.strip.height <= kNestedMaxTitleDip);
  CHECK(open.title.width > 0 && open.title_pt >= 6 && open.title_pt <= 10);
  CHECK(open.body.y >= open.strip.bottom() && open.body.x >= big.x && open.body.right() <= big.right() &&
        open.body.bottom() <= big.bottom());
  CHECK(!nestedGroupShape(big, kNestedMaxDepth).open);
  CHECK(nestedGroupShape(big, kNestedMaxDepth).title.width > 0);  // closed, titled
  CHECK(nestedGroupShape({0, 0, 60, kNestedMinThumbDip}, 1).open);
  const auto small = nestedGroupShape({0, 0, 60, kNestedMinThumbDip - 1}, 1);
  CHECK(!small.open && small.title.width > 0);
  const auto speck = nestedGroupShape({0, 0, 12, 6}, 1);
  CHECK(!speck.open && speck.title.width == 0);  // just the outline
  CHECK(!nestedGroupShape({0, 0, 0, 0}, 1).open);

  // A chain of groups G1 > G2 > ... > G6, each holding a window and the next group, side by side.
  const auto window = [](GroupId g) { return WindowId(9000 + g); };
  int asked = 0;
  const auto members_of = [&](GroupId g) {
    ++asked;
    std::vector<std::pair<Id, Bounds>> out{{window(g), Bounds{0, 0, 1200, 800}}};
    if (g < 6) out.emplace_back(groupCardId(g + 1), Bounds{1300, 0, kGroupCardWidth, kGroupCardHeight});
    return out;
  };
  const Bounds clip{0, 0, 4000, 4000};
  const Bounds huge{0, 0, 2400, 1600};
  const auto plan = planNestedGroupThumb(1, huge, clip, members_of);
  CHECK(!plan.empty() && plan.front().item == groupCardId(1) && plan.front().depth == 1);
  // Room enough everywhere: it stops at the depth limit, a closed group there.
  int deepest = 0;
  for (const auto& d : plan) deepest = std::max(deepest, d.depth);
  CHECK(deepest == kNestedMaxDepth);
  CHECK(asked == kNestedMaxDepth - 1);
  for (const auto& d : plan)
    if (isGroupCard(d.item)) CHECK(d.group.open == (d.depth < kNestedMaxDepth));
  // Every thumbnail comes after its parent and sits inside the parent's body and its clip.
  for (std::size_t i = 1; i < plan.size(); ++i) {
    const auto& d = plan[i];
    const ThumbDraw* parent = nullptr;
    for (std::size_t j = i; j-- > 0;)
      if (isGroupCard(plan[j].item) && plan[j].depth == d.depth - 1) {
        parent = &plan[j];
        break;
      }
    CHECK(parent && parent->group.open);
    if (!parent) continue;
    const auto& body = parent->group.body;
    CHECK(d.rect.x >= body.x - 1e-9 && d.rect.right() <= body.right() + 1e-9);
    CHECK(d.rect.y >= body.y - 1e-9 && d.rect.bottom() <= body.bottom() + 1e-9);
    CHECK(Inside(d.clip, body));
    CHECK(Inside(d.clip, parent->clip));
    // Scaled down with the group it is drawn in: its corners too.
    CHECK(d.corner_scale > 0 && d.corner_scale <= 1);
    if (!isGroupCard(d.item)) CHECK(d.corner_scale == parent->group.scale);
    CHECK(d.rect.width < parent->rect.width);
  }
  // Each window is drawn once, at its level.
  for (GroupId g = 1; g < GroupId(kNestedMaxDepth); ++g)
    CHECK(std::ranges::count_if(plan, [&](const ThumbDraw& d) { return d.item == window(g); }) == 1);

  // A card-sized thumbnail runs out of room first: a closed group above the depth limit.
  asked = 0;
  const auto card_sized = planNestedGroupThumb(1, Bounds{0, 0, 120, 80}, clip, members_of);
  int card_deepest = 0;
  for (const auto& d : card_sized) card_deepest = std::max(card_deepest, d.depth);
  CHECK(card_deepest < kNestedMaxDepth && card_deepest >= 2);
  const auto& last_group = *std::find_if(card_sized.rbegin(), card_sized.rend(),
                                         [](const ThumbDraw& d) { return isGroupCard(d.item); });
  CHECK(!last_group.group.open && std::min(last_group.rect.width, last_group.rect.height) < kNestedMinThumbDip);
  // A clip narrower than the thumbnail is passed down, never widened.
  const Bounds narrow{0, 0, 600, 4000};
  // and a group whose body is clipped away entirely has nothing drawn inside it.
  const auto clipped = planNestedGroupThumb(1, huge, narrow, members_of);
  for (const auto& d : clipped) CHECK(Inside(d.clip, narrow));
  CHECK(clipped.size() < plan.size());

  // A group whose body lies wholly outside the clip has nothing after it inside it. At the top:
  // a clip over only the first group's title strip keeps just that group.
  const auto strip_only = planNestedGroupThumb(1, huge, Bounds{0, 0, huge.width, 5}, members_of);
  CHECK(strip_only.size() == 1 && strip_only.front().item == groupCardId(1) && strip_only.front().group.open);
  // Inside: a clip that ends just left of the second group keeps the first group's window and the
  // second group's own entry, and nothing inside the second.
  const auto g2 = std::ranges::find_if(plan, [](const ThumbDraw& d) { return d.item == groupCardId(2); });
  CHECK(g2 != plan.end());
  if (g2 != plan.end()) {
    const Bounds left_part{0, 0, g2->rect.x - 1, huge.height};
    const auto cut = planNestedGroupThumb(1, huge, left_part, members_of);
    const auto at = std::ranges::find_if(cut, [](const ThumbDraw& d) { return d.item == groupCardId(2); });
    CHECK(at != cut.end() && at + 1 == cut.end());
    CHECK(std::ranges::count_if(cut, [&](const ThumbDraw& d) { return d.item == window(1); }) == 1);
    for (const auto& d : cut) CHECK(Inside(d.clip, left_part) || d.clip.width <= 0 || d.clip.height <= 0);
  }
}

// Moving between window-group levels: where a Map frame draws each item (level_transition.hpp),
// and the frames between two levels, there and back, and changing course partway.
void TestLevelTransition() {
  namespace lt = level_transition;
  const Bounds view{0, 0, 1600, 900};
  const auto card_at = [](Id id, Bounds content) {
    PresentedCard c;
    c.window = id;
    c.hits.title = {content.x, content.y - 30, content.width, 30};
    c.hits.content = content;
    c.bounds = {content.x, content.y - 30, content.width, content.height + 30};
    return c;
  };
  // Group 2 holds windows 3 and 4 and group 5; group 5 holds window 6.
  const auto members_of = [](GroupId g) {
    std::vector<std::pair<Id, Bounds>> out;
    if (g == 2)
      out = {{3, Bounds{0, 0, 800, 600}}, {4, Bounds{900, 0, 400, 600}}, {groupCardId(5), Bounds{1400, 0, 600, 400}}};
    if (g == 5) out = {{6, Bounds{0, 0, 800, 600}}};
    return out;
  };

  // The top level: window 1's card and group 2's card.
  const auto win = card_at(1, {100, 130, 400, 300});
  const auto grp = card_at(groupCardId(2), {600, 130, 300, 200});
  const auto top = lt::placesOf(std::vector<PresentedCard>{win, grp}, view, members_of);
  // Each card, then after a group's card its members in its own Map's order, a group among them
  // followed by its own members.
  CHECK(top.size() == 6);
  CHECK(top[0].item == 1 && top[0].rect == win.hits.content && top[0].card == 1.0 && top[0].depth == 0);
  CHECK(top[0].clip == view);
  CHECK(top[1].item == groupCardId(2) && top[1].rect == grp.bounds && top[1].card == 1.0);
  // The thumbnails are where renderGroupCard draws them, held to the card's body.
  const auto thumbs =
      groupThumbRects({{0, 0, 800, 600}, {900, 0, 400, 600}, {1400, 0, 600, 400}}, groupBodyRect(grp));
  CHECK(top[2].item == 3 && top[2].rect == thumbs[0] && top[2].card == 0.0 && top[2].depth == 1);
  CHECK(top[3].item == 4 && top[3].rect == thumbs[1]);
  CHECK(top[4].item == groupCardId(5) && top[4].rect == thumbs[2] && top[4].depth == 1);
  CHECK(top[5].item == 6 && top[5].depth == 2 && Inside(top[5].rect, thumbs[2]));
  CHECK(Inside(top[2].rect, top[2].clip) && Inside(top[2].clip, groupBodyRect(grp)));

  // Group 2's own Map: windows 3 and 4 and group 5's card, as cards.
  const auto inside = lt::placesOf(
      std::vector<PresentedCard>{card_at(3, {100, 200, 400, 300}), card_at(4, {550, 200, 200, 300}),
                                 card_at(groupCardId(5), {1000, 230, 300, 200})},
      view, members_of);
  CHECK(inside.size() == 4);  // 3, 4, group 5, and window 6 on group 5's card

  const auto find = [](const std::vector<lt::Drawn>& drawn, Id id) -> const lt::Drawn* {
    for (const auto& d : drawn)
      if (d.place.item == id) return &d;
    return nullptr;
  };
  // Going in, at the start: the level left as it was, group 2's members still its thumbnails.
  const auto start = lt::blend(top, inside, 0.0, 0.0, view);
  CHECK(find(start, 1)->role == lt::Role::kLeaving && find(start, 1)->place.alpha == 1.0);
  CHECK(find(start, groupCardId(2))->role == lt::Role::kLeaving);
  CHECK(find(start, 3)->role == lt::Role::kMoving && find(start, 3)->place.rect == top[2].rect);
  CHECK(find(start, 3)->place.card == 0.0);
  CHECK(find(start, 3)->place.clip == view);  // not held to the group's body on its way
  // What fades out is drawn first; what moves last, on top, outer before inner.
  CHECK(start.front().role == lt::Role::kLeaving && start.back().role == lt::Role::kMoving);
  CHECK(start.back().place.item == 6);

  // Halfway: half faded, the members between thumbnail and card.
  const auto mid = lt::blend(top, inside, 0.5, 0.5, view);
  CHECK(find(mid, 1)->place.alpha == 0.5);
  const auto r3 = find(mid, 3)->place;
  CHECK(r3.rect.width > top[2].rect.width && r3.rect.width < inside[0].rect.width && r3.card == 0.5);

  // The end: group 2's Map as it is, the level left gone.
  const auto end = lt::blend(top, inside, 1.0, 1.0, view);
  CHECK(!find(end, 1) && !find(end, groupCardId(2)));
  CHECK(find(end, 3)->place.rect == inside[0].rect && find(end, 3)->place.card == 1.0);
  CHECK(find(end, groupCardId(5))->place.card == 1.0 && find(end, 6)->place.card == 0.0);

  // A group's members that only the level shown has (its thumbnail was too small to hold them) are
  // drawn after its card, not under its body.
  const lt::Places closed{inside[2]};  // group 5's card alone, its window not drawn
  const auto opening = lt::blend(closed, inside, 0.5, 0.5, view);
  const auto index_of = [&](Id id) {
    for (std::size_t i = 0; i < opening.size(); ++i)
      if (opening[i].place.item == id) return i;
    return opening.size();
  };
  CHECK(find(opening, 6)->role == lt::Role::kArriving && find(opening, groupCardId(5))->role == lt::Role::kMoving);
  CHECK(index_of(groupCardId(5)) < index_of(6));

  // Climbing out is the same in reverse: the level above fades in.
  const auto back = lt::blend(inside, top, 0.3, 0.3, view);
  CHECK(find(back, 1)->role == lt::Role::kArriving && std::abs(find(back, 1)->place.alpha - 0.3) < 1e-9);
  CHECK(find(back, 3)->role == lt::Role::kMoving);

  // Changing course partway: the next switch starts from the places as drawn, so nothing jumps.
  const auto drawn = lt::blend(top, inside, 0.4, 0.4, view);
  const auto turn = lt::blend(lt::placesDrawn(drawn), top, 0.0, 0.0, view);
  CHECK(find(turn, 3)->place.rect == find(drawn, 3)->place.rect);
  CHECK(std::abs(find(turn, 1)->place.alpha - find(drawn, 1)->place.alpha) < 1e-9);
  CHECK(find(turn, 1)->role == lt::Role::kMoving);  // back on its way in, as faded as it was
  const auto home = lt::blend(lt::placesDrawn(drawn), top, 1.0, 1.0, view);
  CHECK(find(home, 1)->place.alpha == 1.0 && find(home, 3)->place.rect == top[2].rect);

  // The ground glides the short way round the dot grid and lands on the new level's camera.
  CHECK(lt::glide(0, 1000, 24, 1.0) == 1000);
  CHECK(std::abs(lt::glide(0, 1000, 24, 0.0) - 1008) < 1e-9);  // 1008 sits on 0's dots
  CHECK(std::abs(lt::glide(0, 1000, 24, 0.5) - 1004) < 1e-9);
  CHECK(std::abs(std::fmod(lt::glide(5, -700, 24, 0.0) - 5, 24)) < 1e-9);
  CHECK(lt::glide(0, 1000, 0, 0.0) == 1000);  // no grid: straight there

  // A card drawn around a smaller window: its title bar and frame scale with it.
  const auto small = lt::cardMapped(win, win.hits.content, Bounds{10, 20, 100, 75});
  CHECK(small.hits.content == (Bounds{10, 20, 100, 75}));
  CHECK(small.hits.title == (Bounds{10, 12.5, 100, 7.5}));
  CHECK(small.bounds == (Bounds{10, 12.5, 100, 82.5}));
  CHECK(lt::cardMapped(win, Bounds{}, Bounds{1, 2, 3, 4}).bounds == win.bounds);  // nothing to scale from
}

// The typed title scrolls only once the caret would leave its room, and the caret never does.
void TestTitleCaret() {
  CHECK(titleScroll(50, 200) == 0);
  CHECK(titleScroll(0, 0) == kCaretWidthDip);
  CHECK(std::abs(titleScroll(250, 200) - (50 + kCaretWidthDip)) < 1e-9);
  const Bounds area{110, 100, 200, 30};
  const auto at_start = caretRect(area, 0, 0);
  CHECK(at_start.x == area.x && at_start.width == kCaretWidthDip);
  CHECK(std::abs(at_start.height - 30 * kCaretHeightShare) < 1e-9);
  CHECK(at_start.y > area.y && at_start.bottom() < area.bottom());
  CHECK(caretRect(area, 40, 0).x == 150);
  const auto scrolled = caretRect(area, 250, titleScroll(250, area.width));
  CHECK(scrolled.right() <= area.right() + 1e-9 && scrolled.x >= area.x);
  CHECK(caretRect(area, 900, 0).right() <= area.right() + 1e-9);  // clamped
  CHECK(caretRect({0, 0, 0, 30}, 10, 0).width == 0);
}

// Which keys the title takes, and how.
void TestTitleKeys() {
  namespace k = keysym;
  const TitleKeyMods none, ctrl{.ctrl = true}, super{.super = true}, alt{.alt = true};
  CHECK(titleKeyFor(0x0068, none, true) == TitleKey::kInsert);  // 'h'
  CHECK(titleKeyFor(0x20ac, none, true) == TitleKey::kInsert);  // a keysym typing a euro sign
  CHECK(titleKeyFor(k::kReturn, none, true) == TitleKey::kCommit);
  CHECK(titleKeyFor(k::kKpEnter, none, true) == TitleKey::kCommit);
  CHECK(titleKeyFor(k::kEscape, none, true) == TitleKey::kRevert);
  CHECK(titleKeyFor(k::kEscape, ctrl, true) == TitleKey::kRevert);
  CHECK(titleKeyFor(k::kBackSpace, none, true) == TitleKey::kBackspace);
  CHECK(titleKeyFor(k::kDelete, none, true) == TitleKey::kDelete);
  CHECK(titleKeyFor(k::kKpDelete, none, false) == TitleKey::kDelete);
  CHECK(titleKeyFor(k::kLeft, none, false) == TitleKey::kLeft);
  CHECK(titleKeyFor(k::kKpRight, none, false) == TitleKey::kRight);
  CHECK(titleKeyFor(k::kHome, none, false) == TitleKey::kHome);
  CHECK(titleKeyFor(k::kEnd, ctrl, false) == TitleKey::kEnd);
  CHECK(titleKeyFor(k::kA, ctrl, true) == TitleKey::kSelectAll);
  CHECK(titleKeyFor(k::kUpperA, ctrl, true) == TitleKey::kSelectAll);
  CHECK(titleKeyFor(0x0062, ctrl, true) == TitleKey::kSwallow);  // Ctrl+B: nothing, and not typed
  CHECK(titleKeyFor(k::kTab, none, true) == TitleKey::kSwallow);  // not the Map's next-stack
  CHECK(titleKeyFor(k::kUp, none, false) == TitleKey::kSwallow);
  CHECK(titleKeyFor(0x0065, super, true) == TitleKey::kCommitThenPass);  // SUPER+E climbs
  CHECK(titleKeyFor(0x0031, alt, true) == TitleKey::kCommitThenPass);
  CHECK(titleKeyFor(0xffe1, none, false) == TitleKey::kPass);  // Shift_L
  CHECK(titleKeyFor(0xffeb, super, false) == TitleKey::kPass);  // Super_L
  CHECK(titleKeyFor(0xfe03, none, false) == TitleKey::kPass);  // AltGr
  CHECK(titleKeyFor(0x1008ff13, none, false) == TitleKey::kPass);  // a volume key
  CHECK(titleKeyFor(0xffbe, none, false) == TitleKey::kPass);  // F1

  CHECK(titleKeyRepeats(TitleKey::kInsert) && titleKeyRepeats(TitleKey::kBackspace));
  CHECK(titleKeyRepeats(TitleKey::kLeft) && titleKeyRepeats(TitleKey::kDelete));
  CHECK(!titleKeyRepeats(TitleKey::kCommit) && !titleKeyRepeats(TitleKey::kSelectAll));
  CHECK(!titleKeyRepeats(TitleKey::kHome) && !titleKeyRepeats(TitleKey::kRevert));

  CHECK(titleKeyFor(k::kPageUp, none, false) == TitleKey::kSwallow);
  CHECK(titleKeyFor(k::kKpPageDown, none, false) == TitleKey::kSwallow);
  CHECK(titleKeyFor(k::kInsert, none, false) == TitleKey::kSwallow);
  CHECK(titleKeyFor(k::kMenu, none, false) == TitleKey::kSwallow);

  const auto fallback = keyRepeatTiming(std::nullopt);  // no keyboard to ask
  CHECK(fallback && fallback->delay_ms == 600 && std::abs(fallback->interval_ms - 40) < 1e-9);
  const auto set = keyRepeatTiming(KeyboardRepeat{50, 300});
  CHECK(set && set->delay_ms == 300 && std::abs(set->interval_ms - 20) < 1e-9);
  CHECK(!keyRepeatTiming(KeyboardRepeat{0, 600}));  // repeat turned off
  CHECK(!keyRepeatTiming(KeyboardRepeat{-1, 600}));
  CHECK(keyRepeatTiming(KeyboardRepeat{25, 0})->delay_ms == 0);

  // The title ends once its card is wholly out of view; a card growing in from nothing isn't.
  const Bounds view{0, 32, 1920, 1048};
  CHECK(!cardOutOfView({100, 100, 300, 200}, view));
  CHECK(!cardOutOfView({1800, 100, 300, 200}, view));  // partly in view
  CHECK(cardOutOfView({1920, 100, 300, 200}, view));
  CHECK(cardOutOfView({-300, 100, 300, 200}, view));
  CHECK(cardOutOfView({100, 1080, 300, 200}, view));
  CHECK(!cardOutOfView({500, 500, 0, 0}, view));

  // Typing through the model the keys drive: a brand-new group's empty title.
  TitleEdit edit("");
  edit.insert("Docs");
  edit.selectAll();
  edit.insert("R");
  CHECK(edit.text() == "R" && edit.textBeforeCaret() == "R");
}

// An off-screen group's edge marker shows its title's first letter.
void TestGroupMarkerLetter() {
  CHECK(groupMarkerLetter("") == "U");  // "Untitled group"
  CHECK(groupMarkerLetter("research") == "R");
  CHECK(groupMarkerLetter("\xC3\xA9t\xC3\xA9") == "\xC3\xA9");  // é kept whole
  CHECK(groupMarkerLetter("\xF0\x9F\x93\x9A notes") == "\xF0\x9F\x93\x9A");
  CHECK(groupMarkerLetter("  x") == "X");
}

// The breadcrumb at the Map's top-left: home alone at the top; home / A / B inside B; a long path
// keeps home, the first group and the last two around a "…"; each link hit where it is drawn.
void TestBreadcrumbLayout() {
  namespace bc = breadcrumb;
  // A 1920x1200 screen with a 26 px bar: the work area below it, the Map's band 5% of it lower.
  const Bounds work{0, 26, 1920, 1174};
  const Bounds area = holodesk::canvas::AllocateCanvasViewport(work, holodesk::canvas::Mode::kMap).bounds;
  const double at = bc::anchorTop(/*reserved_top=*/26, /*safe_top=*/0);
  bc::Widths w;
  w.home = 14;
  w.separator = 8;
  w.ellipsis = 8;
  const auto mid = [](const Bounds& b) { return Point{b.x + b.width / 2, b.y + b.height / 2}; };

  // The top: home only, the current level, so no link.
  auto top = bc::layout({}, w, area, at);
  CHECK(top.segments.size() == 1 && top.segments[0].kind == bc::Kind::kHome && top.segments[0].current);
  CHECK(!top.segments[0].clickable());
  // kTopGap under the bar, not 8 px into the Map's band (y 92.7, where it was): the band's margin
  // and the edge markers' inset are not between them.
  CHECK(bc::kTopGap == 4 && at == 30);
  CHECK(top.pill.y == 30 && top.pill.bottom() == 58 && top.pill.y < area.y);
  CHECK(std::abs(area.y + bc::kInset - 92.7) < 1e-6);
  CHECK(top.pill.x == area.x + bc::kInset && top.pill.height == bc::kHeight);
  // A left edge marker as high as one goes (a card off to the left at the band's very top) sits
  // in the band, clear of the pill above it.
  {
    holodesk::canvas::MotionSample s;
    s.card = 1;
    s.window = 11;
    s.role = holodesk::canvas::MotionRole::kPane;
    s.bounds = {-500, area.y - 200, 300, 100};
    const auto markers = edge_markers::place({s}, area, area);
    CHECK(markers.size() == 1 && markers[0].left && markers[0].box.y == area.y);
    CHECK(markers[0].box.y >= top.pill.bottom());
  }
  CHECK(top.pill.width == 2 * bc::kPillPad + 2 * bc::kLabelPad + w.home);
  CHECK(bc::contains(top, mid(top.pill)) && !bc::levelAt(top, mid(top.pill)));
  CHECK(!bc::contains(top, {top.pill.right() + 1, mid(top.pill).y}));
  CHECK(!bc::contains(bc::Layout{}, {0, 0}));

  // Two deep: home / A / B, B the current one.
  const GroupId A = 3, B = 7;
  w.groups = {40, 60};
  auto two = bc::layout({A, B}, w, area, at);
  CHECK(two.segments.size() == 5);
  const std::vector<bc::Kind> kinds{bc::Kind::kHome, bc::Kind::kSeparator, bc::Kind::kGroup, bc::Kind::kSeparator,
                                    bc::Kind::kGroup};
  for (std::size_t i = 0; i < kinds.size(); ++i) CHECK(two.segments[i].kind == kinds[i]);
  CHECK(two.segments[2].level == A && two.segments[4].level == B && two.segments[4].current);
  CHECK(two.segments[2].text.width == 40 && two.segments[2].text.x == two.segments[2].box.x + bc::kLabelPad);
  // Side by side, left to right, inside the pill.
  for (std::size_t i = 1; i < two.segments.size(); ++i)
    CHECK(two.segments[i].box.x == two.segments[i - 1].box.right());
  CHECK(two.segments.front().box.x == two.pill.x + bc::kPillPad);
  CHECK(two.segments.back().box.right() + bc::kPillPad == two.pill.right());
  // Each link takes a click on it, the separators and the current level none.
  CHECK(bc::levelAt(two, mid(two.segments[0].box)) == std::optional<LevelId>(kTopLevel));
  CHECK(bc::levelAt(two, mid(two.segments[2].box)) == std::optional<LevelId>(A));
  CHECK(!bc::levelAt(two, mid(two.segments[1].box)) && !bc::levelAt(two, mid(two.segments[3].box)));
  CHECK(!bc::levelAt(two, mid(two.segments[4].box)) && bc::contains(two, mid(two.segments[4].box)));
  CHECK(bc::linkAt(two, mid(two.segments[2].box)) == std::optional<std::size_t>(2));
  // Its edges: the first pixel of A is A's, the pixel before it the separator's.
  CHECK(bc::levelAt(two, {two.segments[2].box.x, mid(two.pill).y}) == std::optional<LevelId>(A));
  CHECK(!bc::levelAt(two, {two.segments[2].box.x - 0.5, mid(two.pill).y}));
  // A title is held to kMaxTitleWidth.
  w.groups = {900, 60};
  CHECK(bc::layout({A, B}, w, area, at).segments[2].text.width == bc::kMaxTitleWidth);

  // Five deep and too wide for 45% of the view: home / G1 / … / G4 / G5.
  const std::vector<LevelId> deep{11, 12, 13, 14, 15};
  w.groups = {170, 170, 170, 170, 170};
  auto five = bc::layout(deep, w, area, at);
  std::vector<bc::Kind> got;
  for (const auto& s : five.segments) got.push_back(s.kind);
  CHECK(got == std::vector<bc::Kind>({bc::Kind::kHome, bc::Kind::kSeparator, bc::Kind::kGroup, bc::Kind::kSeparator,
                                      bc::Kind::kEllipsis, bc::Kind::kSeparator, bc::Kind::kGroup,
                                      bc::Kind::kSeparator, bc::Kind::kGroup}));
  CHECK(five.segments[2].level == 11 && five.segments[6].level == 14 && five.segments[8].level == 15);
  CHECK(five.segments[8].current && !five.segments[4].clickable());
  CHECK(!bc::levelAt(five, mid(five.segments[4].box)) && bc::contains(five, mid(five.segments[4].box)));
  CHECK(bc::levelAt(five, mid(five.segments[6].box)) == std::optional<LevelId>(14));
  CHECK(five.pill.width <= bc::kMaxViewShare * area.width);
  // The same path with room for it, or only three deep, isn't cut.
  w.groups = {20, 20, 20, 20, 20};
  CHECK(bc::layout(deep, w, area, at).segments.size() == 11);
  w.groups = {600, 600, 600};
  CHECK(bc::layout({11, 12, 13}, w, area, at).segments.size() == 7);
  // On the glasses, inside the safe area they are given: kTopGap below its top, kInset in from its
  // left.
  const Bounds safe{300, 120, 1320, 840};
  const double glasses = bc::anchorTop(/*reserved_top=*/0, /*safe_top=*/120);
  CHECK(glasses == 124);
  const auto in_safe = bc::layout({}, w, safe, glasses);
  CHECK(in_safe.pill.x == 308 && in_safe.pill.y == 124);
  // A bar there too: kTopGap below whichever reaches lower, the bar or the safe area's top.
  CHECK(bc::anchorTop(26, 120) == 124 && bc::anchorTop(26, 10) == 30);
  // No bar and no safe area: kTopGap below the screen's top.
  CHECK(bc::anchorTop(0, 0) == bc::kTopGap);
  CHECK(bc::layout({}, w, work, bc::anchorTop(0, 0)).pill.y == bc::kTopGap);

  // A press: a primary click on a link jumps; a secondary one, or one with SUPER or Shift held (a
  // pick under way), is taken and goes nowhere; a separator or the current level is taken too; an
  // edge marker over the pill keeps its press; off the pill nothing is taken.
  const Point on_a = mid(two.segments[2].box);
  auto p = bc::press(two, on_a, /*on_marker=*/false, /*primary=*/true, /*pick_held=*/false);
  CHECK(p.taken && p.jump == std::optional<LevelId>(A));
  p = bc::press(two, on_a, false, /*primary=*/false, false);
  CHECK(p.taken && !p.jump);
  p = bc::press(two, on_a, false, true, /*pick_held=*/true);
  CHECK(p.taken && !p.jump);
  p = bc::press(two, mid(two.segments[1].box), false, true, false);
  CHECK(p.taken && !p.jump);
  p = bc::press(two, mid(two.segments[4].box), false, true, false);
  CHECK(p.taken && !p.jump);
  p = bc::press(two, on_a, /*on_marker=*/true, true, false);
  CHECK(!p.taken && !p.jump);
  p = bc::press(two, {two.pill.right() + 5, on_a.y}, false, true, false);
  CHECK(!p.taken && !p.jump);

  // The link under the pointer lights only where a press would be the breadcrumb's.
  CHECK(bc::litLink(two, on_a, /*map_has_pointer=*/true, false, false) == std::optional<std::size_t>(2));
  CHECK(!bc::litLink(two, std::nullopt, true, false, false));
  CHECK(!bc::litLink(two, on_a, /*map_has_pointer=*/false, false, false));  // a dialog above the Map
  CHECK(!bc::litLink(two, on_a, true, /*on_marker=*/true, false));
  CHECK(!bc::litLink(two, on_a, true, false, /*gesture_active=*/true));
  CHECK(!bc::litLink(two, mid(two.segments[4].box), true, false, false));  // the current level
}

// A click on the breadcrumb: straight to a level above, as if up were pressed once per level, so
// down retraces each; anything but an ancestor of the viewed level, itself included, is refused.
void TestNavigatorJumpTo() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  const WindowId c1 = 5601, c2 = 5602, b1 = 5603, a1 = 5604, t1 = 5605, d1 = 5606, d2 = 5607;
  for (WindowId w : {c1, c2, b1, a1, t1, d1, d2}) CHECK(ws.admitWindow(w, /*tiled=*/false, 10));
  const GroupId C = ws.createGroup(kTopLevel, {c1, c2}, 20);
  const GroupId B = ws.createGroup(kTopLevel, {groupCardId(C), b1}, 30);
  const GroupId A = ws.createGroup(kTopLevel, {groupCardId(B), a1}, 40);
  const GroupId D = ws.createGroup(kTopLevel, {d1, d2}, 45);
  CHECK_TREE(ws);
  CHECK(ws.levelPath(kTopLevel).empty() && ws.levelPath(99).empty());
  CHECK(ws.levelPath(C) == std::vector<GroupId>({A, B, C}));
  CHECK(ws.levelPath(D) == std::vector<GroupId>{D});

  // Closed, nothing moves.
  CHECK(ws.jumpTo(kTopLevel, 50).action == NavAction::kNone);
  ws.setMapOpen(true);
  CHECK(ws.enter(C, 60).action == NavAction::kSwitchedLevel && ws.viewedLevel() == C);
  // The level viewed, one inside it, a sibling's, one gone: refused, nothing changes.
  for (LevelId bad : {C, D, LevelId{99}}) {
    const auto r = ws.jumpTo(bad, 70);
    CHECK(r.action == NavAction::kNone && !r.level_changed);
    CHECK(ws.viewedLevel() == C && ws.trail().empty());
  }

  // Two up, to A: the trail holds C then B, as two presses of up leave it, and A's Map shows B's card.
  auto r = ws.jumpTo(A, 80);
  CHECK(r.action == NavAction::kSwitchedLevel && r.level_changed);
  CHECK(ws.viewedLevel() == A && ws.trail() == std::vector<LevelId>({C, B}));
  CHECK(ws.levelPath(ws.viewedLevel()) == std::vector<GroupId>{A});
  {
    const auto card = *ws.itemBounds(groupCardId(B));
    const double zoom = MapScale(ws.engine().viewport());
    const double left = ws.engine().layout().camera_x, right = left + ws.engine().viewport().width / zoom;
    CHECK(card.x >= left && card.right() <= right);
  }
  CHECK_TREE(ws);
  CHECK(ws.jumpTo(B, 85).action == NavAction::kNone);  // below, not above
  // Down retraces: B, then C.
  CHECK(ws.down(90).action == NavAction::kSwitchedLevel && ws.viewedLevel() == B);
  CHECK(ws.trail() == std::vector<LevelId>{C});
  CHECK(ws.down(100).action == NavAction::kSwitchedLevel && ws.viewedLevel() == C && ws.trail().empty());

  // Home from C after one press of up: the trail goes on from it, C, B, A.
  CHECK(ws.up(110).action == NavAction::kSwitchedLevel && ws.trail() == std::vector<LevelId>{C});
  r = ws.jumpTo(kTopLevel, 120);
  CHECK(r.action == NavAction::kSwitchedLevel && ws.viewedLevel() == kTopLevel);
  CHECK(ws.trail() == std::vector<LevelId>({C, B, A}));
  CHECK(ws.jumpTo(kTopLevel, 125).action == NavAction::kNone);  // already there
  CHECK_TREE(ws);
  for (LevelId want : {A, B, C}) {
    CHECK(ws.down(130).action == NavAction::kSwitchedLevel);
    CHECK(ws.viewedLevel() == want);
  }
  CHECK(ws.trail().empty());
  // Nothing was tiled or hidden on the way.
  CHECK(ws.activeWindows().empty());
  CHECK_TREE(ws);
}

// The title bar under the pointer, for the pencil: only a group's, only its bar, only while idle.
void TestGroupTitleHover() {
  WorkspaceCanvasManager mgr;
  auto& ws = mgr.ensureState(1, {0, 32, 1920, 1048});
  for (WindowId w : {4411, 4412, 4413}) CHECK(ws.admitWindow(w, /*tiled=*/true, 10));
  const GroupId g = ws.createGroup(kTopLevel, {4411, 4412}, 20);
  double now = 1000;
  const auto card = [&](WindowId item) {
    for (const auto& c : ws.engine().Project(now).cards)
      if (c.window == item) return c;
    return PresentedCard{};
  };
  const auto group = card(groupCardId(g));
  const Point bar{group.hits.title.x + 30, group.hits.title.y + group.hits.title.height / 2};
  CHECK(ws.titleBarAt(bar, now) == 0);  // the Map is closed
  ws.setMapOpen(true);
  CHECK(ws.titleBarAt(bar, now) == g);
  CHECK(ws.trackTitleHover(bar, now) && ws.hoveredTitle() == g);
  CHECK(!ws.trackTitleHover(bar, now));
  const Point body{group.hits.content.x + 30, group.hits.content.y + 30};
  CHECK(ws.titleBarAt(body, now) == 0);
  const auto window = card(4413);
  CHECK(ws.titleBarAt({window.hits.title.x + 30, window.hits.title.y + 5}, now) == 0);
  CHECK(ws.trackTitleHover({window.hits.title.x + 30, window.hits.title.y + 5}, now));
  CHECK(ws.hoveredTitle() == 0);

  // Inside the group, its own card isn't in the Map viewed.
  ws.trackTitleHover(bar, now);
  CHECK(ws.enter(g, now += 16).action == NavAction::kSwitchedLevel);
  CHECK(ws.hoveredTitle() == 0);
  ws.setMapOpen(false);
  CHECK(ws.hoveredTitle() == 0);

  // A claimed member's thumbnail wears a thin ring with no name tab; others none.
  agent::Claim claim;
  claim.agent = "codex";
  const auto ring = outline::forThumbnail(&claim);
  CHECK(ring && ring->paint == outline::Paint::kWindow && !ring->label);
  CHECK(ring->width == outline::kThumbnailRingWidth && ring->full);
  CHECK(!outline::forThumbnail(nullptr));
}

// Off the glasses the dots take the ink with the most contrast against the wallpaper under them,
// and the ground blurs only while the camera moves.
void TestScreenCover() {
  using namespace omarchy::canvas::cover;
  const Timing t{};
  // Held whole until the switch is done and has settled, then eased out over the fade.
  Hold h{1000, std::nullopt};
  CHECK(heldAlpha(h, 1000, t) == 1.0);
  CHECK(heldAlpha(h, 1000 + t.max_ms - 1, t) == 1.0);
  h.done_ms = 3000;
  CHECK(fadeFrom(h, t) == 3000 + t.settle_ms);
  CHECK(heldAlpha(h, 3000 + t.settle_ms, t) == 1.0);
  const double mid = heldAlpha(h, 3000 + t.settle_ms + t.fade_ms / 2, t);
  CHECK(mid > 0.4 && mid < 0.6);
  CHECK(heldAlpha(h, 3000 + t.settle_ms + t.fade_ms, t) == 0.0);
  CHECK(!over(h, 3000 + t.settle_ms + t.fade_ms - 1, t));
  CHECK(over(h, 3000 + t.settle_ms + t.fade_ms, t));
  // Never done: the hold still ends at its limit.
  const Hold stuck{1000, std::nullopt};
  CHECK(fadeFrom(stuck, t) == 1000 + t.max_ms);
  CHECK(over(stuck, 1000 + t.max_ms + t.fade_ms, t));
  // Done late, near the limit: the limit wins.
  const Hold late{1000, 1000 + t.max_ms - 10};
  CHECK(fadeFrom(late, t) == 1000 + t.max_ms);
  // A screen that changed shape: the held frame whole, never enlarged, centered.
  const Rect same = heldBox(1920, 1080, 1920, 1080);
  CHECK(same.x == 0 && same.y == 0 && same.w == 1920 && same.h == 1080);
  const Rect wider = heldBox(1920, 1080, 3840, 1080);
  CHECK(wider.x == 960 && wider.y == 0 && wider.w == 1920 && wider.h == 1080);
  const Rect narrower = heldBox(3840, 1080, 1920, 1080);
  CHECK(narrower.x == 0 && narrower.y == 270 && narrower.w == 1920 && narrower.h == 540);
  CHECK(heldBox(0, 1080, 1920, 1080).w == 0);
  // The fade only goes down.
  double prev = 1.0;
  for (int64_t ms = fadeFrom(h, t); ms <= fadeFrom(h, t) + t.fade_ms; ms += 10) {
    const double a = heldAlpha(h, ms, t);
    CHECK(a <= prev);
    prev = a;
  }
}

// What each screen's ground and bar look like: the glasses' own look (black dotted ground, island)
// unless their theme is the laptop's, which gives them the laptop's wallpaper ground and whole bar.
void TestGlassesLook() {
  namespace gl = omarchy::canvas::glasses_look;
  // The laptop: the wallpaper under the dots, the bar whole, whatever the glasses' settings.
  for (const bool laptop_theme : {false, true}) {
    const auto l = gl::lookFor({.on_glasses = false, .laptop_theme = laptop_theme});
    CHECK(l.wallpaper && !l.dark_ground && !l.island);
  }
  // The glasses in their own theme: the black dotted ground and the island, each with its setting.
  const auto own = gl::lookFor({.on_glasses = true});
  CHECK(!own.wallpaper && own.dark_ground && own.island);
  const auto plain = gl::lookFor({.on_glasses = true, .dark_ground = false, .island = false});
  CHECK(!plain.wallpaper && !plain.dark_ground && !plain.island);
  // The glasses in the laptop's theme: the laptop's look, whatever dark_ground and island say.
  for (const bool dark : {false, true})
    for (const bool island : {false, true}) {
      const auto l = gl::lookFor({.on_glasses = true, .laptop_theme = true, .dark_ground = dark, .island = island});
      CHECK(l.wallpaper && !l.dark_ground && !l.island);
    }
}

void TestWallpaperContrast() {
  namespace wp = omarchy::canvas::wallpaper;
  CHECK(near(wp::luminance(0, 0, 0), 0.0) && near(wp::luminance(255, 255, 255), 1.0));
  CHECK(!wp::darkInkOn(wp::luminance(20, 20, 30)));      // a dark wallpaper: light dots
  CHECK(wp::darkInkOn(wp::luminance(230, 225, 210)));    // a light one: dark dots
  CHECK(!wp::darkInkOn(0.17) && wp::darkInkOn(0.19));    // the crossover, about 0.18

  // Cover, centered: a 2:1 image on a square screen shows its middle half.
  const auto mid = wp::coverToImage(50, 50, 100, 100, 200, 100);
  CHECK(near(mid.u, 0.5) && near(mid.v, 0.5));
  CHECK(near(wp::coverToImage(0, 0, 100, 100, 200, 100).u, 0.25));
  CHECK(near(wp::coverToImage(100, 100, 100, 100, 200, 100).u, 0.75));

  // An image dark on the left and light on the right, pooled and laid on a screen of its shape.
  const int iw = 64, ih = 32;
  std::vector<uint8_t> px(static_cast<size_t>(iw) * ih * 4, 0);
  for (int y = 0; y < ih; ++y)
    for (int x = 0; x < iw; ++x) {
      const uint8_t v = x < iw / 2 ? 15 : 240;
      uint8_t* p = &px[(static_cast<size_t>(y) * iw + x) * 4];
      p[0] = p[1] = p[2] = v;
      p[3] = 255;
    }
  const auto grid = wp::poolLuma(px.data(), iw, ih, iw * 4, 2, 1, 0, 16);
  CHECK(grid.valid() && grid.w == 16 && grid.h == 8);
  const auto dark = wp::darkPatches(grid, 1600, 800, 4, 2);
  CHECK(dark.size() == 8);
  CHECK(dark[0] == 0 && dark[1] == 0 && dark[2] == 1 && dark[3] == 1);  // light dots left, dark right
  CHECK(dark[4] == 0 && dark[7] == 1);
  // On a screen narrower than the image only its middle shows: the split stays in the middle.
  const auto narrow = wp::darkPatches(grid, 800, 800, 4, 1);
  CHECK(narrow[0] == 0 && narrow[1] == 0 && narrow[2] == 1 && narrow[3] == 1);
  CHECK(std::ranges::all_of(wp::darkPatches({}, 100, 100, 3, 3), [](uint8_t v) { return v == 0; }));

  // The ink pattern: worked out for the cells over the screen, then repeating on the dot grid, so a
  // dot keeps its ink as the ground moves. Cells of 400 DIPs over the 1600 x 800 screen above.
  const auto map = wp::buildInkMap(grid, 1600, 800, 0, 0, 400, 4, 2, 10, -3);
  CHECK(map.valid() && map.cols == 4 && map.rows == 2);
  CHECK(!map.darkAt(10, -3) && !map.darkAt(11, -3) && map.darkAt(12, -3) && map.darkAt(13, -2));
  CHECK(map.darkAt(10 + 4 + 2, -3) == map.darkAt(12, -3));   // a pattern's width on, the same ink
  CHECK(map.darkAt(10 - 4 + 3, -3 + 2 * 5) == map.darkAt(13, -3));
  CHECK(!wp::InkMap{}.darkAt(0, 0));
  // A dim over the wallpaper can tip a mid-bright patch to light dots.
  CHECK(wp::darkIn(grid, 1600, 800, 1200, 0, 1600, 400) && !wp::darkIn(grid, 1600, 800, 1200, 0, 1600, 400, 0.1));

  // Blur: on while the camera moves, held briefly, then back to sharp.
  wp::BlurState s;
  CHECK(near(wp::stepBlur(s, 0, 0, 1, 0), 0));           // first sight: still
  CHECK(near(wp::stepBlur(s, 0, 0, 1, 16), 0));          // nothing moved
  CHECK(wp::stepBlur(s, 10, 0, 1, 32) > 0.1);            // a pan
  for (double t = 48; t <= 160; t += 16) wp::stepBlur(s, 10 + t, 0, 1, t);
  CHECK(near(s.amount, 1));                              // fully blurred while it keeps moving
  CHECK(near(wp::stepBlur(s, 170, 0, 1, 200), 1));       // held just after it stops
  double t = 200;
  while (t < 1000 && s.amount > 0) wp::stepBlur(s, 170, 0, 1, t += 16);
  CHECK(near(s.amount, 0) && t > 400 && t < 800);        // sharp again a few hundred ms later
  CHECK(wp::stepBlur(s, 170, 0, 0.5, t + 16) > 0);       // a zoom counts as moving too
}

int main() {
  TestGlassesLook();
  TestWallpaperContrast();
  TestScreenCover();
  TestGroupCardPencil();
  TestGroupBodyAndBlend();
  TestNestedGroupThumbs();
  TestLevelTransition();
  TestTitleCaret();
  TestTitleKeys();
  TestGroupMarkerLetter();
  TestBreadcrumbLayout();
  TestNavigatorJumpTo();
  TestGroupTitleHover();
  TestNativeCardConstraints();
  TestGroupReport();
  TestCardHeaderBadges();
  TestShiftPickMakesGroup();
  TestShiftMarqueePicksGroups();
  TestMinusItem();
  TestMinusUnpacksGroup();
  TestMinusUnpacksPickedGroup();
  TestMinusEndsGesture();
  TestGroupWindowsDeep();
  TestCloseItem();
  TestCloseItemQueuedCloses();
  TestCloseItemStackedCard();
  TestDropIntoGroup();
  TestGroupBodyClick();
  TestSwipeClassifier();
  TestTitleEdit();
  TestGroupThumbnails();
  TestGroupCardIds();
  TestCreateGroup();
  TestSwapToLevel();
  TestJoinGroup();
  TestLiftItem();
  TestDissolveGroup();
  TestGroupedWindowsRoute();
  TestGroupCardsAreNotWindows();
  TestGroupTreeStaysWhole();
  TestLevelsGeneration();
  TestRenumberedWorkspaceKeepsItsLevels();
  TestRenumberWorkspaceKeys();
  TestRefusedGroupMovesChangeNothing();
  TestNavigatorUpAndBackDown();
  TestNavigatorDownIntoAnotherGroup();
  TestNavigatorSuperPickAtAnotherLevel();
  TestNavigatorDownTowardTheTiledLevel();
  TestNavigatorEscapeFromANestedLevel();
  TestNavigatorGroupOpsMoveTheTiledLevel();
  TestNavigatorFocusFromOutside();
  TestNavigatorNothingToShow();
  TestNavigatorLevelsThatGo();
  TestRowMaxSize();
  TestRowMaxSizeWatch();
  TestRowMinWidths();
  TestTourPillAndArrivals();
  TestAgentCommandParsing();
  TestAgentGroupCommandParsing();
  TestAgentGroupOps();
  TestAgentPlacesGroupCards();
  TestAgentClaims();
  TestAgentWindowsOpen();
  TestAgentWindowsKeepFocus();
  TestRecentOpens();
  TestFocusReasonSets();
  TestTapestryKeepsWindowsTiled();
  TestArriveHiddenMarks();
  TestMapOnlyWindowsStayCapturable();
  TestAgentWindowsArriveAtTheAgentsSize();
  TestAgentCursor();
  TestOutline();
  TestAgentColours();
  TestAgentDialogOnCard();
  TestAgentDialogOnTile();
  TestHookStatus();
  TestBarStateFollowsTheGlasses();
  TestGlassesScaleRule();
  TestMapOpensOnWorkingSet();
  TestEdgeMarkers();
  TestAppIcons();
  TestRelaunchBringsTheAppsWindow();
  TestSwipeAxis();
  TestRowEverywhereKeepsWidths();
  TestIslandReportsAndCut();
  TestGlassesTimeLog();
  TestWorkingRowWidths();
  TestWorkingRowScrolls();
  TestMapCardsDontStack();
  TestAspectTags();
  TestWorkingRowOpensWhereTheMapHadIt();
  TestWorkingRowOpensOnAStop();
  TestRowToggleSplit();
  TestLoneWindowCenteredOffTheGlasses();
  TestRowSettlesOnWindowsAndBetween();
  TestWorkingRowPlacesNewWindows();
  TestWorkingRowFromTheMap();
  TestXrealSharesThePanelsWorkspaces();
  TestXrealSimulation();
  TestXrealSimulatedWear();
  TestXrealGlassesAreRecognised();
  TestXrealConnection();
  TestXrealVeil();
  TestXrealWear();
  TestXrealLid();
  TestXrealSavedScale();
  TestXrealEdgeFade();
  TestXrealEdgeFadeScale();
  TestXrealSafeArea();
  TestXrealPanelWatch();
  TestMapFollowsFourTileLayout();
  TestMapCloseMovesNothingElse();
  TestMapCardsFollowWindows();
  TestMapSizesFollowRenumberedWorkspace();
  TestMapFollowsStackedTiling();
  TestArrangementFromTileRects();
  TestMapFollowsTiling();
  TestMapTitleStaysOneLine();
  TestLeavingEmptyMapPicksNearestCard();
  TestMarqueeKeepsMapArrangement();
  TestSuperPickTilesApartCards();
  TestSelectAllPicksEveryWindow();
  TestSuperMarqueeAddsToPick();
  TestCloseKeyClosesHoveredCard();
  TestArrangementFromTile();
  TestDotGroundWorldLockAndUvSign();
  TestChromeLayoutAndControlHits();
  TestAgentPlacesMapOnlyCards();
  TestCompactMapGapsKeepsPinnedCards();
  TestAgentStowsAPresentedWindow();
  TestMapOnlyCardBounds();
  TestMapOnlyCardsLandBesideTheWorkingSet();
  TestWorkingSetLifecycle();
  TestTourEvents();
  TestElfBuildIdParser();
  TestMapDragKeepsTheGap();
  TestMapMarqueeFromContentPicksAnyOverlap();
  TestMapPushedGapsAreEven();
  TestMapPushFlipsToTheNearSide();
  TestMapOpensCompacted();
  TestMapOpensCompactedWithoutWorkingSet();
  if (failures != 0) {
    std::fprintf(stderr, "plugin_core_tests: %d failure(s)\n", failures);
    return 1;
  }
  return 0;
}
