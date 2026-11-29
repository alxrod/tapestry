// Copyright 2026 HoloDesk. All rights reserved.
#include <iostream>
#include <limits>
#include <random>

#include "canvas_core/preview_budget.h"

using namespace holodesk::canvas;
namespace {
int checks = 0, failures = 0;
#define CHECK(...) do { ++checks; if (!(__VA_ARGS__)) { ++failures; \
  std::cerr << __LINE__ << " " << #__VA_ARGS__ << '\n'; } } while (false)
constexpr auto kBackground = PreviewPriority::kBackground;
constexpr auto kVisible = PreviewPriority::kVisible;
constexpr auto kTransition = PreviewPriority::kTransition;

void CheckAccounting(const PreviewBudget& budget) {
  std::uint64_t total = 0;
  std::size_t jobs = 0;
  for (const auto& [id, allocation] : budget.allocations()) {
    CHECK(id && allocation.bytes && allocation.bytes <= budget.limits().bytes);
    CHECK(total <= budget.limits().bytes - allocation.bytes);
    total += allocation.bytes;
    jobs += allocation.in_flight;
  }
  CHECK(total == budget.bytes() && total <= budget.limits().bytes);
  CHECK(jobs == budget.in_flight() && jobs <= budget.limits().in_flight);
  CHECK(budget.allocations().size() <= budget.limits().resources);
}
// Model a cache whose victims have no remaining physical pixel readers.
PreviewAdmission Reserve(PreviewBudget& budget, std::uint64_t id,
                         std::uint64_t bytes, PreviewPriority priority) {
  const auto plan = budget.PlanReserve(id, bytes, priority);
  if (!plan.accepted) return {};
  for (const auto victim : plan.evicted) CHECK(budget.Release(victim));
  CHECK(budget.Reserve(id, bytes, priority).accepted);
  return plan;
}
PreviewAdmission Resize(PreviewBudget& budget, std::uint64_t id,
                        std::uint64_t bytes) {
  const auto plan = budget.PlanResize(id, bytes);
  if (!plan.accepted) return {};
  for (const auto victim : plan.evicted) CHECK(budget.Release(victim));
  CHECK(budget.Resize(id, bytes).accepted);
  return plan;
}
void ReclamationWaitsForTheActualPixelOwners() {
  PreviewBudget budget({100, 10, 2});
  CHECK(budget.Reserve(1, 60, kBackground).accepted);
  CHECK(budget.Complete(1, 60));
  const auto before = budget.allocations();
  const auto proposed = budget.PlanReserve(2, 80, kVisible);
  CHECK(proposed.accepted && proposed.evicted == std::vector<std::uint64_t>{1});
  CHECK(budget.allocations() == before && budget.bytes() == 60);
  // Removing a view invalidates weak handles but a recorded paint still reads
  // its pixels. Pin that retired allocation until the real release callback.
  CHECK(budget.Pin(1, true));
  CHECK(!budget.Reserve(2, 80, kVisible).accepted);
  CHECK(!budget.PlanReserve(2, 80, kVisible).accepted);
  CHECK(budget.bytes() == 60);
  CHECK(budget.Release(1));
  CHECK(budget.Reserve(2, 80, kVisible).accepted);
  CheckAccounting(budget);
}
void Finished(PreviewBudget& budget, std::uint64_t id, std::uint64_t bytes,
              PreviewPriority priority) {
  CHECK(Reserve(budget, id, bytes, priority).accepted);
  CHECK(budget.Complete(id, bytes));
}
void InFlightAndPinnedWorkNeverExceedsTheLimit() {
  PreviewBudget budget({100, 10, 2});
  CHECK(Reserve(budget, 1, 60, kBackground).accepted);
  CHECK(!Reserve(budget, 2, 41, kTransition).accepted);
  CHECK(Reserve(budget, 2, 40, kTransition).accepted);
  CHECK(!Reserve(budget, 3, 1, kTransition).accepted);
  CHECK(budget.Complete(1, 20));
  CHECK(budget.Pin(1, true));
  CHECK(!Reserve(budget, 3, 41, kTransition).accepted);
  CHECK(budget.Complete(2, 40));
  CHECK(budget.Pin(2, true));
  CHECK(!Reserve(budget, 3, 41, kTransition).accepted);
  CHECK(budget.Pin(1, false));
  const auto accepted = Reserve(budget, 3, 41, kTransition);
  CHECK(accepted.accepted && accepted.evicted == std::vector<std::uint64_t>{1});
  CHECK(budget.bytes() == 81);
  CheckAccounting(budget);
}
void CancellationKeepsItsReservationUntilTheWorkerFinishes() {
  PreviewBudget budget({100, 10, 1});
  CHECK(Reserve(budget, 1, 80, kTransition).accepted);
  // UI invalidates its document token, but the worker still owns its bytes.
  CHECK(!Reserve(budget, 2, 20, kTransition).accepted);
  CHECK(budget.bytes() == 80 && budget.in_flight() == 1);
  CHECK(budget.Release(1));  // Actual worker completion / reply destruction.
  CHECK(Reserve(budget, 2, 100, kTransition).accepted);
  CHECK(!budget.Release(1));  // A late duplicate release cannot debit page 2.
  CHECK(budget.bytes() == 100 && budget.in_flight() == 1);
  CheckAccounting(budget);
}
void EvictsByPriorityThenExactRecency() {
  PreviewBudget budget({100, 10, 2});
  Finished(budget, 1, 20, kVisible);
  Finished(budget, 2, 20, kBackground);
  Finished(budget, 3, 20, kBackground);
  Finished(budget, 4, 20, kTransition);
  CHECK(budget.Touch(2, kBackground));
  auto admitted = Reserve(budget, 5, 50, kVisible);
  CHECK(admitted.accepted && admitted.evicted ==
      (std::vector<std::uint64_t>{3, 2}));
  CHECK(budget.Complete(5, 50));
  CHECK(budget.Touch(1, kVisible));
  admitted = Reserve(budget, 6, 40, kVisible);
  CHECK(admitted.accepted && admitted.evicted == std::vector<std::uint64_t>{5});
  CHECK(budget.allocations().contains(4));
  CheckAccounting(budget);
}
void FailedAdmissionIsAtomicAndCannotCoolAnExistingResource() {
  PreviewBudget budget({100, 10, 2});
  Finished(budget, 1, 30, kBackground);
  Finished(budget, 2, 70, kTransition);
  const auto before = budget.allocations();
  const auto rejected = Reserve(budget, 3, 50, kBackground);
  CHECK(!rejected.accepted && rejected.evicted.empty());
  CHECK(budget.allocations() == before && budget.bytes() == 100);
  CHECK(!Reserve(budget, 1, 10, kTransition).accepted);
  CHECK(budget.allocations() == before);
  const auto accepted = Reserve(budget, 3, 30, kBackground);
  CHECK(accepted.accepted && accepted.evicted == std::vector<std::uint64_t>{1});
  CheckAccounting(budget);
}
void HeaderAndDecodeShareOneReservationAndShrinkAfterCompletion() {
  PreviewBudget budget({100, 10, 2});
  Finished(budget, 1, 25, kBackground);
  CHECK(Reserve(budget, 2, 20, kVisible).accepted);  // Compressed bytes / header.
  CHECK(Resize(budget, 2, 70).accepted);  // Workspace + output before decoding.
  CHECK(budget.bytes() == 95 && budget.in_flight() == 1);
  CHECK(!Resize(budget, 2, 101).accepted);
  const auto enlarged = Resize(budget, 2, 90);
  CHECK(enlarged.accepted && enlarged.evicted == std::vector<std::uint64_t>{1});
  CHECK(budget.bytes() == 90 && budget.in_flight() == 1);
  CHECK(!budget.Complete(2, 91));
  CHECK(budget.Complete(2, 10));
  CHECK(budget.bytes() == 10 && budget.in_flight() == 0);
  CHECK(!budget.Complete(2, 1));
  CheckAccounting(budget);
}
void ResourceCountBoundsTinyPreviewsToo() {
  PreviewBudget budget({1000, 2, 2});
  Finished(budget, 1, 1, kVisible);
  Finished(budget, 2, 1, kVisible);
  CHECK(budget.Touch(1, kVisible));
  auto admitted = Reserve(budget, 3, 1, kVisible);
  CHECK(admitted.accepted && admitted.evicted == std::vector<std::uint64_t>{2});
  CHECK(budget.Complete(3, 1));
  CHECK(budget.Pin(1, true) && budget.Pin(3, true));
  CHECK(!Reserve(budget, 4, 1, kTransition).accepted);
  CheckAccounting(budget);
}
void InputBoundsAndOverflow() {
  PreviewBudget budget({std::numeric_limits<std::uint64_t>::max(), 2, 1});
  CHECK(!Reserve(budget, 0, 1, kVisible).accepted);
  CHECK(!Reserve(budget, 1, 0, kVisible).accepted);
  CHECK(!Reserve(budget, 1, 1, static_cast<PreviewPriority>(123)).accepted);
  CHECK(Reserve(budget, 1, std::numeric_limits<std::uint64_t>::max(), kVisible).accepted);
  CHECK(!Reserve(budget, 2, 1, kTransition).accepted);
  CHECK(budget.Complete(1, std::numeric_limits<std::uint64_t>::max()));
  const auto replaced = Reserve(budget, 2, 1, kVisible);
  CHECK(replaced.accepted && replaced.evicted == std::vector<std::uint64_t>{1});
  CHECK(!Resize(budget, 7, 10).accepted);
  CHECK(!budget.Complete(7, 10) && !budget.Touch(7, kVisible) && !budget.Pin(7, true));
  CheckAccounting(budget);
  for (const auto limits : {PreviewMemoryLimits{0, 1, 1},
                            PreviewMemoryLimits{1, 0, 1},
                            PreviewMemoryLimits{1, 1, 0}}) {
    PreviewBudget disabled(limits);
    CHECK(!Reserve(disabled, 1, 1, kVisible).accepted);
    CheckAccounting(disabled);
  }
}
void AdversarialLifetimes() {
  PreviewBudget budget({1024, 16, 3});
  std::mt19937 random(1900);
  std::uint64_t next_id = 1;
  for (int step = 0; step < 20000; ++step) {
    const auto selected = std::uint64_t(random() % (next_id + 10));
    const auto before = budget.allocations();
    switch (random() % 6) {
      case 0: {
        // Argument evaluation order differs between Clang and GCC. Sequence
        // draws explicitly so both platforms execute the same seeded journey.
        const auto bytes = random() % 1200;
        const auto priority = static_cast<PreviewPriority>(random() % 3);
        auto admitted = Reserve(budget, next_id++, bytes, priority);
        if (!admitted.accepted) CHECK(budget.allocations() == before);
        break;
      }
      case 1: {
        auto resized = Resize(budget, selected, random() % 1200);
        if (!resized.accepted) CHECK(budget.allocations() == before);
        break;
      }
      case 2: budget.Complete(selected, random() % 1200); break;
      case 3: budget.Pin(selected, random() % 2); break;
      case 4: budget.Touch(selected, static_cast<PreviewPriority>(random() % 3)); break;
      case 5: budget.Release(selected); break;
    }
    CheckAccounting(budget);
  }
}
}  // namespace
// The default budget keeps full-resolution samples for every window a 5K
// (2x) Map can show at once, plus one large capture in flight, without
// evicting a visible sample.
void DefaultBudgetHoldsAFullResolutionMap() {
  PreviewBudget budget;
  // Map windows cover at most the 2560 x 1340 DIP viewport: 5120 x 2680 px,
  // charged twice (raster and texture). Split across six windows.
  const std::uint64_t viewport = 5120ull * 2680 * 4 * 2;
  for (std::uint64_t id = 1; id <= 6; ++id) {
    CHECK(budget.Reserve(id, viewport / 6, kVisible).accepted);
    CHECK(budget.Complete(id, viewport / 6));
  }
  // A 2288 x 1332 capture reserves 16 bytes per pixel until it completes.
  const auto capture = budget.PlanReserve(7, 2288ull * 1332 * 16, kTransition);
  CHECK(capture.accepted);
  CHECK(capture.evicted.empty());
  CheckAccounting(budget);
}
int main() {
  ReclamationWaitsForTheActualPixelOwners();
  InFlightAndPinnedWorkNeverExceedsTheLimit();
  CancellationKeepsItsReservationUntilTheWorkerFinishes();
  EvictsByPriorityThenExactRecency();
  FailedAdmissionIsAtomicAndCannotCoolAnExistingResource();
  HeaderAndDecodeShareOneReservationAndShrinkAfterCompletion();
  ResourceCountBoundsTinyPreviewsToo();
  InputBoundsAndOverflow();
  AdversarialLifetimes();
  DefaultBudgetHoldsAFullResolutionMap();
  std::cout << checks << " preview memory checks; " << failures << " failures\n";
  return failures ? 1 : 0;
}
