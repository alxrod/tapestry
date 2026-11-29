// Copyright 2026 HoloDesk. All rights reserved.
#include "canvas_core/preview_budget.h"

#include <algorithm>

namespace holodesk::canvas {
namespace {
bool Valid(PreviewPriority priority) {
  return priority == PreviewPriority::kBackground ||
         priority == PreviewPriority::kVisible ||
         priority == PreviewPriority::kTransition;
}
}  // namespace

PreviewBudget::PreviewBudget(PreviewMemoryLimits limits) : limits_(limits) {}
PreviewBudget::~PreviewBudget() = default;

PreviewAdmission PreviewBudget::Reserve(std::uint64_t id, std::uint64_t bytes,
                                       PreviewPriority priority) {
  const auto plan = PlanReserve(id, bytes, priority);
  if (!plan.accepted || !plan.evicted.empty()) return {};
  allocations_.emplace(id, PreviewAllocation{bytes, priority});
  bytes_ += bytes;
  ++in_flight_;
  MakeRecent(id);
  return plan;
}
PreviewAdmission PreviewBudget::Resize(std::uint64_t id, std::uint64_t bytes) {
  const auto plan = PlanResize(id, bytes);
  if (!plan.accepted || !plan.evicted.empty()) return {};
  auto& allocation = allocations_.at(id);
  bytes_ -= allocation.bytes;
  allocation.bytes = bytes;
  bytes_ += bytes;
  MakeRecent(id);
  return plan;
}
PreviewAdmission PreviewBudget::PlanReserve(std::uint64_t id, std::uint64_t bytes,
                                           PreviewPriority priority) const {
  return Plan(id, bytes, priority, false);
}
PreviewAdmission PreviewBudget::PlanResize(std::uint64_t id,
                                          std::uint64_t bytes) const {
  const auto found = allocations_.find(id);
  return found == allocations_.end() ? PreviewAdmission{}
      : Plan(id, bytes, found->second.priority, true);
}
PreviewAdmission PreviewBudget::Plan(std::uint64_t id, std::uint64_t bytes,
                                    PreviewPriority priority, bool resize) const {
  const auto current = allocations_.find(id);
  if (!id || !bytes || bytes > limits_.bytes || !Valid(priority) ||
      resize != (current != allocations_.end()) ||
      (!resize && in_flight_ >= limits_.in_flight)) return {};
  const auto old_bytes = resize ? current->second.bytes : 0;
  // Subtract first: even a caller-supplied UINT64_MAX cannot overflow totals.
  auto remaining = bytes_ - old_bytes;
  auto count = allocations_.size() + (resize ? 0 : 1);
  PreviewAdmission result;
  for (const auto rank : {PreviewPriority::kBackground, PreviewPriority::kVisible,
                          PreviewPriority::kTransition}) {
    if (rank > priority) break;
    for (const auto candidate : least_recent_first_) {
      if (remaining <= limits_.bytes - bytes && count <= limits_.resources)
        break;
      const auto& allocation = allocations_.at(candidate);
      if (candidate == id || allocation.in_flight || allocation.pinned ||
          allocation.priority != rank) continue;
      remaining -= allocation.bytes;
      --count;
      result.evicted.push_back(candidate);
    }
  }
  if (remaining > limits_.bytes - bytes || count > limits_.resources)
    return {};  // Rejection never evicts, changes LRU or consumes a job slot.
  result.accepted = true;
  return result;
}
bool PreviewBudget::Complete(std::uint64_t id, std::uint64_t retained_bytes) {
  const auto found = allocations_.find(id);
  if (found == allocations_.end() || !found->second.in_flight ||
      !retained_bytes || retained_bytes > found->second.bytes) return false;
  bytes_ -= found->second.bytes - retained_bytes;
  found->second.bytes = retained_bytes;
  found->second.in_flight = false;
  --in_flight_;
  MakeRecent(id);
  return true;
}
bool PreviewBudget::Touch(std::uint64_t id, PreviewPriority priority) {
  const auto found = allocations_.find(id);
  if (found == allocations_.end() || !Valid(priority)) return false;
  found->second.priority = priority;
  MakeRecent(id);
  return true;
}
bool PreviewBudget::Pin(std::uint64_t id, bool pinned) {
  const auto found = allocations_.find(id);
  if (found == allocations_.end()) return false;
  found->second.pinned = pinned;
  return true;
}
bool PreviewBudget::Release(std::uint64_t id) {
  const auto found = allocations_.find(id);
  if (found == allocations_.end()) return false;
  bytes_ -= found->second.bytes;
  if (found->second.in_flight) --in_flight_;
  allocations_.erase(found);
  std::erase(least_recent_first_, id);
  return true;
}
void PreviewBudget::MakeRecent(std::uint64_t id) {
  std::erase(least_recent_first_, id);
  least_recent_first_.push_back(id);
}
}  // namespace holodesk::canvas
