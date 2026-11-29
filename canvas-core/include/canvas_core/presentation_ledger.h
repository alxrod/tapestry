// Copyright 2026 HoloDesk. All rights reserved.
#ifndef HOLODESK_CORE_LAYOUT_PRESENTATION_LEDGER_H_
#define HOLODESK_CORE_LAYOUT_PRESENTATION_LEDGER_H_

#include <cstddef>
#include <deque>
#include <memory>

#include "canvas_core/motion_plan.h"

namespace holodesk::canvas {

struct PresentationReceipt {
  int host = 0, source_frame = -1;
  double sample_ms = 0;
};
enum class PresentationExecution { kReference, kNativeCurves, kNativeLayers };

// Sample compositor curves while retaining the title-bar phase actually
// installed by Views in the same source frame.
MotionFrame SampleNativeCurveFrame(const MotionPlan&, const MotionFrame& applied,
                                   double sample_ms);

// A bounded value-only record of canvas writes to pending compositor commits.
// Repeated writes to one pending commit replace its pose. A later successful
// frame resolves from its actual source commit, never a callback's old closure.
// Capacity is supplied by the adapter and capped at the native receipt horizon.
class PresentationLedger {
 public:
  static constexpr std::size_t kMaxCapacity = 1024;
  explicit PresentationLedger(std::size_t capacity);
  ~PresentationLedger();
  void Reset(int host = 0);
  int host() const { return host_; }
  std::size_t size() const { return entries_.size(); }
  bool Record(int source_frame, MotionFrame applied,
              std::shared_ptr<const MotionPlan> independent = {});
  // Tag the pose actually written to native scene layers for this pending
  // source commit. Later feedback returns that pose, not a new time sample.
  // Execution comes from the submitted record, never the current UI mode.
  bool RecordNativeLayers(int source_frame, MotionFrame applied);
  // Successful receipts only. Older delivered records are pruned; the most
  // recent pose stays available to later CC frames without another UI write.
  std::optional<MotionFrame> Present(PresentationReceipt);
  PresentationExecution last_execution() const { return presented_execution_; }
  bool last_presentation_was_independent() const {
    return presented_execution_ == PresentationExecution::kNativeCurves;
  }

 private:
  struct Entry {
    int source_frame;
    MotionFrame applied;
    std::shared_ptr<const MotionPlan> independent;
    PresentationExecution execution;
  };
  bool RecordPending(int source_frame, MotionFrame,
                     std::shared_ptr<const MotionPlan>, PresentationExecution);
  std::size_t capacity_;
  int host_ = 0, presented_source_ = -1;
  double presented_sample_ms_ = 0;
  PresentationExecution presented_execution_ = PresentationExecution::kReference;
  std::deque<Entry> entries_;
};

}  // namespace holodesk::canvas
#endif
