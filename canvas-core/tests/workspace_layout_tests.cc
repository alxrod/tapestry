// Copyright 2026 HoloDesk. All rights reserved.
#include <iostream>
#include <limits>
#include <random>

#include "canvas_core/canvas_engine.h"
#include "canvas_core/workspace_layout.h"
#include "canvas_core/scene_layout.h"

using namespace holodesk::canvas;
namespace {
int checks = 0, failures = 0;
#define CHECK(...) do { ++checks; if (!(__VA_ARGS__)) { ++failures; \
  std::cerr << __LINE__ << " " << #__VA_ARGS__ << '\n'; } } while (false)
constexpr Bounds kHost{0, 0, 1400, 900};

void Identities() {
  SavedLayout saved;
  CHECK(BindWindow(saved, "first") == 1);
  CHECK(BindWindow(saved, "second") == 2);
  CHECK(BindWindow(saved, "first") == 1);
  saved.window_ids.erase("first");
  CHECK(BindWindow(saved, "third") == 3);
  auto before = saved;
  CHECK(!BindWindow(saved, ""));
  CHECK(saved == before);
  saved.next_window_id = std::numeric_limits<Id>::max();
  before = saved;
  CHECK(BindWindow(saved, "second") == 2);
  CHECK(!BindWindow(saved, "overflow"));
  CHECK(saved == before);
  saved.next_window_id = 2;
  before = saved;
  CHECK(!BindWindow(saved, "collision"));
  CHECK(saved == before);
}
void Migration() {
  const std::vector<PageRecord> pages = {
      {"left", "normal", {-900, 80, 640, 830}},
      {"right", "normal", {100, 180, 800, 900}}};
  const auto migrated = MigrateLegacyLayout(pages, -1100, "right");
  CHECK(migrated.value.has_value() && migrated.error.empty());
  if (!migrated.value) return;
  const auto& saved = *migrated.value;
  CHECK(ValidateSavedLayout(saved, pages).empty());
  CHECK(saved.layout.camera_x == -1100 && saved.layout.camera_y == 0);
  CHECK(saved.layout.mode == Mode::kMap);
  CHECK(saved.layout.cards[0].bounds == pages[0].bounds);
  CHECK(saved.layout.cards[1].bounds == pages[1].bounds);
  CHECK(Top(*FindCard(saved.layout, saved.layout.active)) ==
        saved.window_ids.at("right"));
  CHECK(MigrateLegacyLayout(pages, -1100, "right").value == migrated.value);
  auto large = MigrateLegacyLayout({{"large", "normal", {400, 100, 1200, 4000}}},
                                   123, "large");
  CHECK(large.value.has_value());
  if (large.value) {
    const auto bounds = large.value->layout.cards.front().bounds;
    CHECK(bounds.x == 400 && bounds.y == 0 && bounds.height == kBandHeight);
    CHECK(std::abs(bounds.width / bounds.height - .3) < 1e-9);
  }
  auto empty = MigrateLegacyLayout({}, 33, "");
  CHECK(empty.value.has_value());
  CHECK(empty.value && empty.value->layout.active == 0);
  auto duplicate = pages;
  duplicate[1].id = duplicate[0].id;
  CHECK(!MigrateLegacyLayout(duplicate, 0, "").value);
  auto invalid = pages;
  invalid[0].bounds.height = 0;
  CHECK(!MigrateLegacyLayout(invalid, 0, "").value);
  invalid = pages;
  invalid[0].bounds.x = 1e308;
  CHECK(!MigrateLegacyLayout(invalid, 0, "").value);
  CHECK(!MigrateLegacyLayout(pages, std::numeric_limits<double>::infinity(), "").value);
}
void MigrationGrowsShortCardsToMapMinimum() {
  for (double minimum : {Policy{}.map_min_height, 720.}) {
    Policy policy;
    policy.map_min_height = minimum;
    for (double y : {80., kBandHeight - 400}) {
      const std::vector<PageRecord> pages = {
          {"short", "normal", {-900, y, 600, 400}}};
      const auto migrated = MigrateLegacyLayout(pages, 0, "short", policy);
      CHECK(migrated.value.has_value() && migrated.error.empty());
      if (!migrated.value) continue;
      const auto bounds = migrated.value->layout.cards.front().bounds;
      CHECK(bounds.height == policy.map_min_height);
      CHECK(bounds.x == pages[0].bounds.x && bounds.width == pages[0].bounds.width);
      CHECK(bounds.y == std::min(y, kBandHeight - policy.map_min_height));
      CHECK(bounds.y >= 0 && bounds.bottom() <= kBandHeight);
      CHECK(ValidateSavedLayout(*migrated.value, pages, policy).empty());
    }
  }
}
void MigrationSeparatesCardsAfterGrowing() {
  const Policy policy;
  const std::vector<PageRecord> pages = {
      {"upper", "normal", {100, 80, 600, 400}},
      {"lower", "normal", {100, 500, 600, 400}}};
  const auto migrated = MigrateLegacyLayout(pages, 0, "upper", policy);
  CHECK(migrated.value.has_value() && migrated.error.empty());
  if (!migrated.value) return;
  const auto& cards = migrated.value->layout.cards;
  CHECK(cards.size() == pages.size());
  for (const auto& page : pages) {
    const auto* card = WindowCard(migrated.value->layout,
                                  migrated.value->window_ids.at(page.id));
    CHECK(card && card->bounds.height == policy.map_min_height);
    CHECK(card && card->bounds.width == page.bounds.width);
    CHECK(card && card->bounds.y >= 0 && card->bounds.bottom() <= kBandHeight);
  }
  CHECK(!Intersects(cards[0].bounds, cards[1].bounds, policy.map_gap - 1e-6));
  CHECK(ValidateSavedLayout(*migrated.value, pages, policy).empty());
}
void MigrationPreservesMinimumAndLargerCards() {
  const Policy policy;
  for (double height : {policy.map_min_height, 830., 4000.}) {
    const std::vector<PageRecord> pages = {
        {"large", "normal", {400, 100, 1200, height}}};
    const auto migrated = MigrateLegacyLayout(pages, 0, "large", policy);
    CHECK(migrated.value.has_value() && migrated.error.empty());
    if (!migrated.value) continue;
    const auto bounds = migrated.value->layout.cards.front().bounds;
    const double scale = std::min(1.0, kBandHeight / height);
    const double expected_height = std::min(height, kBandHeight);
    CHECK(bounds.x == 400);
    CHECK(bounds.y == std::min(100., kBandHeight - expected_height));
    CHECK(bounds.width == 1200 * scale && bounds.height == expected_height);
    CHECK(ValidateSavedLayout(*migrated.value, pages, policy).empty());
  }
}
void MembershipAndContexts() {
  const std::vector<PageRecord> pages = {
      {"one", "normal", {0, 0, 640, 830}},
      {"two", "normal", {900, 0, 640, 830}}};
  auto migration = MigrateLegacyLayout(pages, 0, "one");
  CHECK(migration.value.has_value());
  if (!migration.value) return;
  auto saved = *migration.value;
  saved.layout.cards[0].windows.push_back(saved.layout.cards[1].windows[0]);
  saved.layout.cards.pop_back();
  CHECK(ValidateSavedLayout(saved, pages).empty());
  auto foreign = pages;
  foreign[1].stack_context = "private-context";
  CHECK(!ValidateSavedLayout(saved, foreign).empty());
  saved.window_ids["two"] = saved.window_ids["one"];
  CHECK(!ValidateSavedLayout(saved, pages).empty());
  saved = *migration.value;
  saved.layout.cards.pop_back();
  CHECK(!ValidateSavedLayout(saved, pages).empty());
  saved = *migration.value;
  saved.layout.next_id = saved.layout.cards.back().id;
  CHECK(!ValidateSavedLayout(saved, pages).empty());
  saved = *migration.value;
  saved.layout.mode = static_cast<Mode>(99);
  CHECK(!ValidateSavedLayout(saved, pages).empty());
  saved = *migration.value;
  saved.layout.cards[0].bounds = {0, 0, 640, 800};
  saved.layout.cards[1].bounds = {0, 800, 640, 800};
  saved.layout.map_docks.push_back({saved.layout.next_id++,
      saved.layout.cards[0].id, saved.layout.cards[1].id,
      static_cast<Axis>(99), saved.layout.cards[1].id});
  CHECK(ValidateSavedLayout(saved, pages) == "Invalid linked-group axis.");
  saved = *migration.value;
  saved.layout.tree = Tile{saved.layout.next_id++, saved.layout.cards[0].id,
                           static_cast<Axis>(99), .5, {}};
  CHECK(ValidateSavedLayout(saved, pages) == "Invalid tile axis.");
}
void ExplicitPlacementAppliesOnlyToItsAdmissionPage() {
  const PageRecord mine{"mine", "normal", {0, 0, 640, 830}};
  const PageRecord private_page{"private", "private-owner", {-1800, 0, 640, 830}};
  auto original = *MigrateLegacyLayout({mine, private_page}, 75, mine.id).value;
  original.layout.mode = Mode::kFocus;
  const auto mine_window = original.window_ids.at(mine.id);
  const auto mine_card = *WindowCard(original.layout, mine_window);
  const auto private_card =
      *WindowCard(original.layout, original.window_ids.at(private_page.id));
  const PageRecord agent{"agent", "normal", {2400, 40, 1280, 841}};
  const PageRecord incidental{"incidental", "normal", {4200, 0, 640, 830}};
  const auto result = ReconcileLivePages(
      original, {mine, private_page, agent, incidental},
      {agent.id, {}, true, AdmissionPlacement::kSeparateCard});
  CHECK(result.value);
  if (!result.value) return;
  const auto& after = *result.value;
  const auto* opened = WindowCard(after.layout, after.window_ids.at(agent.id));
  CHECK(opened && opened->id != mine_card.id && opened->windows.size() == 1);
  CHECK(opened && opened->bounds == agent.bounds);
  CHECK(after.layout.cards.size() == original.layout.cards.size() + 2);
  CHECK(after.layout.mode == original.layout.mode);
  CHECK(after.layout.active == original.layout.active);
  CHECK(after.layout.camera_x == original.layout.camera_x);
  CHECK(after.layout.camera_y == original.layout.camera_y);
  CHECK(WindowCard(after.layout, mine_window)->bounds == mine_card.bounds);
  CHECK(Top(*WindowCard(after.layout, mine_window)) == mine_window);
  const auto* incidental_card =
      WindowCard(after.layout, after.window_ids.at(incidental.id));
  CHECK(incidental_card && opened && incidental_card->id != mine_card.id &&
        incidental_card->id != opened->id && incidental_card->windows.size() == 1);
  CHECK(incidental_card && incidental_card->bounds == incidental.bounds);
  CHECK(*WindowCard(after.layout, after.window_ids.at(private_page.id)) ==
        private_card);

  // Ordinary foreground/background opener admission retains its stack policy.
  for (bool background : {false, true}) {
    const auto child = ReconcileLivePages(
        original, {mine, private_page, agent}, {agent.id, mine.id, background});
    CHECK(child.value);
    if (!child.value) continue;
    const auto child_window = child.value->window_ids.at(agent.id);
    CHECK(WindowCard(child.value->layout, child_window)->id == mine_card.id);
    CHECK(Top(*WindowCard(child.value->layout, mine_window)) ==
          (background ? mine_window : child_window));
    CHECK(WindowCard(child.value->layout, child_window)->bounds == mine_card.bounds);
    CHECK(*WindowCard(child.value->layout,
                     child.value->window_ids.at(private_page.id)) == private_card);
  }
}
void CrowdedLayouts() {
  std::mt19937 random(761);
  for (int count : {1, 4, 16, 100}) {
    std::vector<PageRecord> pages;
    for (int i = 0; i < count; ++i)
      pages.push_back({"page-" + std::to_string(i), "normal",
          {double(random() % 800), double(random() % 4000) - 500,
           double(400 + random() % 1200), double(600 + random() % 2800)}});
    const auto result = MigrateLegacyLayout(pages, -80, "page-0");
    CHECK(result.value.has_value());
    if (!result.value) continue;
    CHECK(ValidateSavedLayout(*result.value, pages).empty());
    CHECK(result.value == MigrateLegacyLayout(pages, -80, "page-0").value);
    CHECK(result.value->window_ids.size() == pages.size());
    for (const auto& card : result.value->layout.cards) {
      CHECK(card.bounds.y >= 0 && card.bounds.bottom() <= kBandHeight);
      CHECK(card.windows.size() == 1);
    }
  }
}
void NativeMembershipAndHistory() {
  const std::vector<PageRecord> pages = {
      {"one", "normal", {0, 0, 640, 830}},
      {"two", "normal", {900, 0, 640, 830}}};
  const auto original = *MigrateLegacyLayout(pages, -80, "one").value;
  const auto first = original.window_ids.at("one");
  const auto second = original.window_ids.at("two");
  auto live = original.layout;
  CHECK(AdmitLayoutWindow(live, 99, first, true, NewWindowBounds(live, kHost)));
  CHECK(Top(*WindowCard(live, first)) == first);
  auto restored = RestoreLiveLayout(original.layout, live);
  CHECK(restored.has_value());
  CHECK(restored && Top(*WindowCard(*restored, first)) == first);
  CHECK(restored && WindowCard(*restored, 99)->id == WindowCard(*restored, first)->id);

  live = original.layout;
  CHECK(SwapStacks(live, live.cards[0].id, live.cards[1].id));
  CHECK(AdmitLayoutWindow(live, 99, first, false, NewWindowBounds(live, kHost)));
  restored = RestoreLiveLayout(original.layout, live);
  CHECK(restored.has_value());
  CHECK(restored && WindowCard(*restored, 99)->id == original.layout.cards[0].id);
  CHECK(restored && Top(*WindowCard(*restored, first)) == 99);
  CHECK(restored && ValidateLayout(*restored, {}).empty());

  live = original.layout;
  PruneLayoutWindow(live, first);
  restored = RestoreLiveLayout(original.layout, live);
  CHECK(restored && !WindowCard(*restored, first));
  CHECK(restored && WindowCard(*restored, second));

  live = original.layout;
  live.tree = BuildTiles(live.cards, {0, 0, 1200, 800}, {}, &live.next_id);
  live.mode = Mode::kMultitask;
  CHECK(AdmitLayoutWindow(live, 99, 0, true, NewWindowBounds(live, kHost), {}, AdmissionPlacement::kSeparateCard));
  CHECK(live.mode == Mode::kMultitask && live.active == original.layout.active);
  CHECK(WindowCard(live, 99)->windows.size() == 1);
  CHECK(ValidateLayout(live, {}).empty());
  CHECK(AdmitLayoutWindow(live, 100, 0, false, NewWindowBounds(live, kHost), {}, AdmissionPlacement::kSeparateCard));
  CHECK(live.mode == Mode::kFocus && Top(*FindCard(live, live.active)) == 100);

  live = original.layout;
  live.next_id = std::numeric_limits<Id>::max();
  const auto before = live;
  CHECK(!AdmitLayoutWindow(live, 99, 0, false, NewWindowBounds(live, kHost)));
  CHECK(live == before);
  live = original.layout;
  CHECK(AdmitLayoutWindow(live, 99, 0, false, NewWindowBounds(live, kHost)));
  CHECK(SwapStacks(live, live.cards[0].id, live.cards.back().id));
  live.next_id = std::numeric_limits<Id>::max();
  CHECK(!RestoreLiveLayout(original.layout, live));
}
void SavedMembershipTransactions() {
  auto pages = std::vector<PageRecord>{{"one", "normal", {0, 0, 640, 830}},
                                      {"two", "normal", {900, 0, 640, 830}}};
  const auto initial = *MigrateLegacyLayout(pages, 0, "one").value;
  auto focused = initial;
  focused.layout.mode = Mode::kFocus;
  pages.push_back({"child", "normal", {500, 500, 640, 830}});
  const auto opened = ReconcileLivePages(focused, pages, {"child", "one", false});
  CHECK(opened.value.has_value());
  if (!opened.value) return;
  const auto live = *opened.value;
  const auto child_id = live.window_ids.at("child");
  CHECK(WindowCard(live.layout, child_id)->id == initial.layout.cards.front().id);
  CHECK(Top(*WindowCard(live.layout, child_id)) == child_id);
  auto restored = RestoreSavedLayout(initial, live, pages);
  CHECK(restored.value.has_value());
  CHECK(restored.value && restored.value->window_ids == live.window_ids);
  CHECK(restored.value && restored.value->next_window_id == live.next_window_id);
  pages.push_back({"app", "app", {0, 0, 640, 830}});
  auto separate = ReconcileLivePages(live, pages, {"app", "one", false});
  CHECK(separate.value.has_value());
  CHECK(separate.value && WindowCard(separate.value->layout,
        separate.value->window_ids.at("app"))->windows.size() == 1);
  pages.pop_back();
  pages.erase(pages.begin());
  const auto removed = ReconcileLivePages(live, pages);
  CHECK(removed.value.has_value());
  if (!removed.value) return;
  CHECK(!removed.value->window_ids.contains("one"));
  auto checkpoint = RestoreSavedLayout(initial, *removed.value, pages);
  CHECK(checkpoint.value.has_value());
  CHECK(checkpoint.value && !checkpoint.value->window_ids.contains("one"));
  pages.insert(pages.begin(), {"one", "normal", {0, 0, 640, 830}});
  auto compensated = RestoreSavedWindow(*removed.value, live, "one", pages);
  CHECK(compensated.value.has_value());
  CHECK(compensated.value && compensated.value->window_ids == live.window_ids);
  CHECK(compensated.value && compensated.value->layout.cards == live.layout.cards);
  auto linked = initial;
  linked.layout.cards[1].bounds.x = linked.layout.cards[0].bounds.right();
  linked.layout.map_docks.push_back({linked.layout.next_id++, linked.layout.cards[0].id,
      linked.layout.cards[1].id, Axis::kAcross, linked.layout.cards[1].id});
  auto pair_pages = pages;
  pair_pages.pop_back();
  auto one_page = pair_pages;
  one_page.pop_back();
  auto pruned_link = ReconcileLivePages(linked, one_page);
  CHECK(pruned_link.value.has_value());
  if (pruned_link.value) {
    auto restore_link = RestoreSavedWindow(*pruned_link.value, linked, "two", pair_pages);
    CHECK(restore_link.value == linked);
    pruned_link.value->layout.cards.front().bounds.x += 1000;
    auto edited = RestoreSavedWindow(*pruned_link.value, linked, "two", pair_pages);
    CHECK(edited.value.has_value());
    CHECK(edited.value && edited.value->layout.cards.front().bounds.x == 1000);
    CHECK(edited.value && edited.value->layout.map_docks.empty());
  }
  auto rebound = initial;
  rebound.window_ids["two"] = 99;
  CHECK(!RestoreSavedLayout(rebound, live, pages).value);
  auto exhausted = focused;
  exhausted.next_window_id = std::numeric_limits<Id>::max();
  CHECK(!ReconcileLivePages(exhausted, pages).value);
  CHECK(exhausted.next_window_id == std::numeric_limits<Id>::max());
}
void DurableSceneProjection() {
  std::vector<ScenePage> records = {
      {{"one", "normal", {0, 0, 640, 830}}, PagePersistence::kDurable},
      {{"private", "private", {700, 0, 640, 830}}, PagePersistence::kSessionOnly},
      {{"two", "normal", {1400, 0, 640, 830}}, PagePersistence::kDurable}};
  std::vector<PageRecord> pages;
  for (const auto& row : records) pages.push_back(row.page);
  auto scene = *MigrateLegacyLayout(pages, -80, "private").value;
  scene.layout.tree = BuildWorkspaceTiles(scene.layout,
      {scene.layout.cards[0].id, scene.layout.cards[1].id, scene.layout.cards[2].id},
      {0, 0, 1600, 1000}, {}, &scene.layout.next_id);
  scene.layout.mode = Mode::kMultitask;
  const auto before = scene;
  auto projected = ProjectDurableLayout(scene, records);
  CHECK(projected.value.has_value());
  CHECK(scene == before);
  if (!projected.value) return;
  CHECK(projected.value->window_ids.size() == 2);
  CHECK(!projected.value->window_ids.contains("private"));
  CHECK(!WindowCard(projected.value->layout, scene.window_ids.at("private")));
  CHECK(projected.value->window_ids.at("one") == scene.window_ids.at("one"));
  CHECK(projected.value->next_window_id == scene.next_window_id);
  CHECK(projected.value->layout.next_id == scene.layout.next_id);
  CHECK(ValidateSavedLayout(*projected.value, {pages[0], pages[2]}).empty());
  CHECK(FindLeaf(*projected.value->layout.tree, projected.value->layout.active));
  auto all_durable = records;
  all_durable[1].persistence = PagePersistence::kDurable;
  CHECK(ProjectDurableLayout(scene, all_durable).value == scene);
  auto all_session = records;
  for (auto& row : all_session) row.persistence = PagePersistence::kSessionOnly;
  auto empty = ProjectDurableLayout(scene, all_session);
  CHECK(empty.value.has_value());
  CHECK(empty.value && empty.value->layout.mode == Mode::kMap);
  CHECK(empty.value && empty.value->layout.cards.empty() && !empty.value->layout.tree);
  CHECK(empty.value && empty.value->window_ids.empty());
  CHECK(empty.value && empty.value->next_window_id == scene.next_window_id);
  auto invalid = records;
  invalid[0].persistence = static_cast<PagePersistence>(99);
  CHECK(!ProjectDurableLayout(scene, invalid).value);
  invalid = records;
  invalid.pop_back();
  CHECK(!ProjectDurableLayout(scene, invalid).value);

  // A transient utility page may share its normal profile's stack. Removing
  // it from persistence reveals the durable top without saving its binding.
  scene = *MigrateLegacyLayout(pages, -80, "one").value;
  scene.layout.cards[0].windows.push_back(scene.window_ids.at("private"));
  scene.layout.cards.erase(scene.layout.cards.begin() + 1);
  CHECK(!ProjectDurableLayout(scene, records).value);  // private context cannot stack.
  records[1].page.stack_context = "normal";
  projected = ProjectDurableLayout(scene, records);
  CHECK(projected.value.has_value());
  CHECK(projected.value && Top(projected.value->layout.cards.front()) == scene.window_ids.at("one"));

  scene = *MigrateLegacyLayout(pages, -80, "one").value;
  for (std::size_t i = 0; i < scene.layout.cards.size(); ++i)
    scene.layout.cards[i].bounds = {i * 640.0, 0, 640, 830};
  const auto pair = scene.layout.next_id++;
  scene.layout.map_docks.push_back({pair, scene.layout.cards[0].id,
      scene.layout.cards[1].id, Axis::kAcross, scene.layout.cards[1].id});
  scene.layout.map_docks.push_back({scene.layout.next_id++, pair,
      scene.layout.cards[2].id, Axis::kAcross, scene.layout.cards[2].id});
  projected = ProjectDurableLayout(scene, records);
  CHECK(projected.value.has_value());
  CHECK(projected.value && ValidateSavedLayout(*projected.value, {pages[0], pages[2]}).empty());
}
bool Near(double a, double b) { return std::abs(a - b) < 1e-6; }
// A new standalone window is a third of the band tall, in the proportions of
// Alex's November 2 windows, and opens centered in the Map view.
void NewWindowDefaults() {
  CHECK(Near(kNewWindowHeight, kBandHeight / 3));
  CHECK(Near(kNewWindowWidth / kNewWindowHeight, kNewWindowAspect));
  // Alex's own windows, sized in Map on a ~940 x 1000 DIP app window.
  const Bounds host{0, 0, 940, 1000};
  const std::vector<PageRecord> pages = {
      {"x", "normal", {1528.450369292748, 0, 1206.925812723814, 982.1465665566251}},
      {"hello", "normal", {236.45667804386767, 897.9960098198301, 1229.5296937947628, 936.573078698523}},
      {"verge", "normal", {1709.4170000559536, 1604.9768317759622, 1276.4746530886305, 914.2333328670547}}};
  auto saved = *MigrateLegacyLayout(pages, 0, "x").value;
  double width = 0, height = 0;
  for (const auto& page : pages) {
    width += page.bounds.width / pages.size();
    height += page.bounds.height / pages.size();
  }
  CHECK(std::abs(width / height - kNewWindowAspect) < .01);
  CHECK(std::abs(height / kNewWindowHeight - 1) < .03);

  const auto map = AllocateCanvasViewport(host, Mode::kMap).bounds;
  const auto in_view = [&](const Layout& layout, Bounds bounds) {
    const auto shown = ProjectMap(bounds, map, layout.camera_x, layout.camera_y);
    return shown.x >= map.x - 1e-6 && shown.right() <= map.right() + 1e-6 &&
           shown.y >= map.y - 1e-6 && shown.bottom() <= map.bottom() + 1e-6;
  };
  // An empty view centers the new window, wherever the camera is.
  for (double camera : {0., 5000., -2000.}) {
    Layout layout;
    layout.camera_x = camera;
    const auto bounds = NewWindowBounds(layout, host);
    CHECK(Near(bounds.width, kNewWindowWidth) && Near(bounds.height, kNewWindowHeight));
    const auto shown = ProjectMap(bounds, map, layout.camera_x, layout.camera_y);
    CHECK(Near(shown.x + shown.width / 2, map.x + map.width / 2));
    CHECK(Near(shown.y + shown.height / 2, map.y + map.height / 2));
    CHECK(in_view(layout, bounds));
  }

  // In Alex's view the new window takes free space beside his windows. The
  // browser passes those bounds as the new page's record; no window moves.
  auto live = pages;
  live.push_back({"new", "normal", NewWindowBounds(saved.layout, host)});
  CHECK(in_view(saved.layout, live.back().bounds));
  const auto admitted = ReconcileLivePages(saved, live, {"new", "", false});
  CHECK(admitted.value.has_value() && admitted.error.empty());
  if (admitted.value) {
    const auto& layout = admitted.value->layout;
    const auto* added = WindowCard(layout, admitted.value->window_ids.at("new"));
    CHECK(added && added->windows.size() == 1 && added->bounds == live.back().bounds);
    for (const auto& page : pages)
      CHECK(WindowCard(layout, admitted.value->window_ids.at(page.id))->bounds ==
            page.bounds);
    for (std::size_t i = 0; i < layout.cards.size(); ++i)
      for (std::size_t j = i + 1; j < layout.cards.size(); ++j)
        CHECK(!Intersects(layout.cards[i].bounds, layout.cards[j].bounds, 20 - 1e-6));
  }

  // A full view centers it; the windows it lands on move aside, keeping
  // their size, and every window stays inside the band.
  std::vector<PageRecord> full;
  for (int row = 0; row < 3; ++row)
    for (int column = 0; column < 4; ++column)
      full.push_back({"grid" + std::to_string(row * 4 + column), "normal",
                      {column * 920.0, row * 920.0, 900, 900}});
  auto crowded = *MigrateLegacyLayout(full, 0, "grid0").value;
  const auto centered = NewWindowBounds(crowded.layout, host);
  CHECK(Near(ProjectMap(centered, map, 0, 0).x + ProjectMap(centered, map, 0, 0).width / 2,
             map.x + map.width / 2));
  full.push_back({"new", "normal", centered});
  const auto pushed = ReconcileLivePages(crowded, full, {"new", "", false});
  CHECK(pushed.value.has_value());
  if (pushed.value) {
    const auto& layout = pushed.value->layout;
    CHECK(WindowCard(layout, pushed.value->window_ids.at("new"))->bounds == centered);
    for (std::size_t i = 0; i + 1 < full.size(); ++i) {
      const auto* card = WindowCard(layout, pushed.value->window_ids.at(full[i].id));
      CHECK(card->bounds.width == full[i].bounds.width &&
            card->bounds.height == full[i].bounds.height);
    }
    for (std::size_t i = 0; i < layout.cards.size(); ++i) {
      CHECK(layout.cards[i].bounds.y >= 0 &&
            layout.cards[i].bounds.bottom() <= kBandHeight);
      for (std::size_t j = i + 1; j < layout.cards.size(); ++j)
        CHECK(!Intersects(layout.cards[i].bounds, layout.cards[j].bounds, 20 - 1e-6));
    }
  }

  // A window that joins a stack keeps the stack's size.
  auto stacked = saved.layout;
  const Id x = saved.window_ids.at("x");
  CHECK(AdmitLayoutWindow(stacked, 99, x, true, NewWindowBounds(stacked, host)));
  CHECK(WindowCard(stacked, 99) == WindowCard(stacked, x));
  CHECK(WindowCard(stacked, 99)->bounds == WindowCard(saved.layout, x)->bounds);

  // Canvas Lab's engine admission opens windows the same way.
  CanvasEngine engine(saved.layout, Policy{});
  engine.SetViewport(host, 0);
  const auto expected = NewWindowBounds(engine.layout(), host);
  engine.AdmitWindow(500, 0, false, 10);
  const auto* opened = WindowCard(engine.layout(), 500);
  CHECK(opened && opened->windows.size() == 1 && opened->bounds == expected);
}
}  // namespace
int main() {
  Identities();
  Migration();
  MigrationGrowsShortCardsToMapMinimum();
  MigrationSeparatesCardsAfterGrowing();
  MigrationPreservesMinimumAndLargerCards();
  MembershipAndContexts();
  ExplicitPlacementAppliesOnlyToItsAdmissionPage();
  CrowdedLayouts();
  NativeMembershipAndHistory();
  SavedMembershipTransactions();
  DurableSceneProjection();
  NewWindowDefaults();
  std::cout << checks << " workspace layout checks, " << failures << " failures\n";
  return failures ? 1 : 0;
}
