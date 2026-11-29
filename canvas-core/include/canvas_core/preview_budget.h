// Copyright 2026 HoloDesk. All rights reserved.
#ifndef HOLODESK_CORE_LAYOUT_PREVIEW_BUDGET_H_
#define HOLODESK_CORE_LAYOUT_PREVIEW_BUDGET_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

namespace holodesk::canvas {

enum class PreviewPriority { kBackground, kVisible, kTransition };
struct PreviewMemoryLimits {
  // Full-resolution samples for every window a 5K (2x) Map shows at once,
  // charged for raster and texture, plus one large capture in flight.
  std::uint64_t bytes = 256 * 1024 * 1024;
  std::size_t resources = 256;
  std::size_t in_flight = 4;
};
struct PreviewAllocation {
  std::uint64_t bytes = 0;
  PreviewPriority priority = PreviewPriority::kBackground;
  bool in_flight = true;
  bool pinned = false;
  bool operator==(const PreviewAllocation&) const = default;
};
struct PreviewAdmission {
  bool accepted = false;
  std::vector<std::uint64_t> evicted;
};

// Pure admission/accounting policy. Resource IDs are opaque, unique for the
// lifetime of the native cache, and never identify a page by its address.
// Reservations include asynchronous work and remain charged after cancellation
// until that work actually releases its allocation. Native code owns pixels,
// retires proposed victims, then reserves only after their final pixel owners
// actually release them. A recorded paint can outlive a view's weak handle.
// The same resource serves every presentation role; readers do not clone it.
class PreviewBudget {
 public:
  explicit PreviewBudget(PreviewMemoryLimits limits = {});
  ~PreviewBudget();
  PreviewAdmission PlanReserve(std::uint64_t resource, std::uint64_t bytes,
                               PreviewPriority priority) const;
  PreviewAdmission PlanResize(std::uint64_t resource, std::uint64_t bytes) const;
  // These mutations never evict or assume that retiring a frame freed pixels.
  // Reclamation plans are advisory; only Release debits an existing allocation.
  PreviewAdmission Reserve(std::uint64_t resource, std::uint64_t bytes,
                           PreviewPriority priority);
  PreviewAdmission Resize(std::uint64_t resource, std::uint64_t bytes);
  // Retire temporary decoder/capture costs only after the work is finished.
  // A completed allocation is evictable unless its native consumer pins it.
  bool Complete(std::uint64_t resource, std::uint64_t retained_bytes);
  bool Touch(std::uint64_t resource, PreviewPriority priority);
  bool Pin(std::uint64_t resource, bool pinned);
  bool Release(std::uint64_t resource);
  std::uint64_t bytes() const { return bytes_; }
  std::size_t in_flight() const { return in_flight_; }
  const PreviewMemoryLimits& limits() const { return limits_; }
  const std::map<std::uint64_t, PreviewAllocation>& allocations() const {
    return allocations_;
  }

 private:
  PreviewAdmission Plan(std::uint64_t resource, std::uint64_t bytes,
                        PreviewPriority priority, bool resize) const;
  void MakeRecent(std::uint64_t resource);
  PreviewMemoryLimits limits_;
  std::map<std::uint64_t, PreviewAllocation> allocations_;
  // Exact LRU order without wall clocks, unbounded counters or wraparound.
  std::vector<std::uint64_t> least_recent_first_;
  std::uint64_t bytes_ = 0;
  std::size_t in_flight_ = 0;
};
}  // namespace holodesk::canvas
#endif
