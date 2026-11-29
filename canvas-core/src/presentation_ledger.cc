// Copyright 2026 HoloDesk. All rights reserved.
#include "canvas_core/presentation_ledger.h"
#include "canvas_core/map_camera.h"

#include <algorithm>
#include <cmath>

namespace holodesk::canvas {
namespace {
bool FiniteBounds(Bounds b) {
  return std::isfinite(b.x) && std::isfinite(b.y) &&
         std::isfinite(b.width) && std::isfinite(b.height);
}
bool ValidFrame(const MotionFrame& frame) {
  if (frame.camera && !ValidMapCameraPose(*frame.camera)) return false;
  if (!std::isfinite(frame.time_ms) || !std::isfinite(frame.progress) ||
      frame.progress < 0 || frame.progress > 1) return false;
  for (const auto& sample : frame.samples) {
    if (!FiniteBounds(sample.bounds) || sample.bounds.width < 0 ||
        sample.bounds.height < 0 || !FiniteBounds(sample.velocity) ||
        !FiniteBounds(sample.content_extent) || !std::isfinite(sample.opacity) ||
        sample.opacity < 0 || sample.opacity > 1 ||
        !std::isfinite(sample.opacity_velocity)) return false;
  }
  return true;
}
}  // namespace

MotionFrame SampleNativeCurveFrame(const MotionPlan& plan, const MotionFrame& applied,
                                   double sample_ms) {
  auto result = SampleMotionPlan(plan, sample_ms);
  if (applied.generation != plan.generation ||
      std::ranges::none_of(applied.samples, [](const auto& sample) {
        return sample.hairline.has_value();
      })) return result;
  for (auto& sample : result.samples) {
    const auto installed = std::ranges::find_if(applied.samples, [&](const auto& face) {
      return face.card == sample.card && face.window == sample.window && face.role == sample.role;
    });
    if (installed != applied.samples.end()) sample.hairline = installed->hairline;
  }
  return result;
}

PresentationLedger::PresentationLedger(std::size_t capacity)
    : capacity_(std::min(capacity, kMaxCapacity)) {}
PresentationLedger::~PresentationLedger() = default;
void PresentationLedger::Reset(int host) {
  host_ = std::max(0, host);
  presented_source_ = -1;
  presented_sample_ms_ = 0;
  presented_execution_ = PresentationExecution::kReference;
  entries_.clear();
}
bool PresentationLedger::Record(int source, MotionFrame applied,
                                std::shared_ptr<const MotionPlan> independent) {
  const auto execution=independent ? PresentationExecution::kNativeCurves
                                  : PresentationExecution::kReference;
  return RecordPending(source,std::move(applied),std::move(independent),execution);
}
bool PresentationLedger::RecordNativeLayers(int source, MotionFrame applied) {
  if (!applied.generation) return false;
  return RecordPending(source,std::move(applied),{},PresentationExecution::kNativeLayers);
}
bool PresentationLedger::RecordPending(int source, MotionFrame applied,
    std::shared_ptr<const MotionPlan> independent, PresentationExecution execution) {
  if (!host_ || !capacity_ || source < 0 || source <= presented_source_ ||
      (!entries_.empty() && source < entries_.back().source_frame) ||
      !ValidFrame(applied)) return false;
  if (independent && (independent->generation != applied.generation ||
                      !ExportIndependentMotion(*independent))) return false;
  Entry entry{source, std::move(applied), std::move(independent), execution};
  if (!entries_.empty() && source == entries_.back().source_frame)
    entries_.back() = std::move(entry);
  else
    entries_.push_back(std::move(entry));
  while (entries_.size() > capacity_) entries_.pop_front();
  return true;
}
std::optional<MotionFrame> PresentationLedger::Present(PresentationReceipt receipt) {
  if (!host_ || receipt.host != host_ || receipt.source_frame < 0 ||
      !std::isfinite(receipt.sample_ms) || receipt.sample_ms <= 0 ||
      receipt.source_frame < presented_source_ ||
      receipt.sample_ms < presented_sample_ms_) return {};
  // A compositor can submit other changes without a new canvas write. The
  // latest canvas commit at or before the actual source remains its pose.
  auto selected = entries_.end();
  for (auto it = entries_.begin(); it != entries_.end(); ++it) {
    if (it->source_frame > receipt.source_frame) break;
    selected = it;
  }
  if (selected == entries_.end()) return {};
  auto result = selected->independent
      ? SampleNativeCurveFrame(*selected->independent, selected->applied,
            std::max(receipt.sample_ms, selected->independent->start_ms))
      : selected->applied;
  if (!ValidFrame(result)) return {};
  presented_source_ = receipt.source_frame;
  presented_sample_ms_ = receipt.sample_ms;
  presented_execution_ = selected->execution;
  // Keep the selected record and every newer pending commit. No displayed
  // state is borrowed from a future commit just because its UI work is done.
  entries_.erase(entries_.begin(), selected);
  return result;
}
}  // namespace holodesk::canvas
