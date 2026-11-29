// Copyright 2026 HoloDesk. All rights reserved.
#include <iostream>
#include <limits>
#include <map>

#include "canvas_core/presentation_ledger.h"

using namespace holodesk::canvas;
namespace {
int checks = 0, failures = 0;
#define CHECK(...) do { ++checks; if (!(__VA_ARGS__)) { ++failures; \
  std::cerr << __LINE__ << " " << #__VA_ARGS__ << '\n'; } } while (false)

MotionFrame Frame(Id generation, double time, double x) {
  MotionFrame result;
  result.generation = generation;
  result.time_ms = time;
  MotionSample sample;
  sample.card = sample.window = 1;
  sample.bounds = {x, 20, 400, 300};
  sample.content_extent = {0, 0, 400, 260};
  result.samples.push_back(sample);
  return result;
}
std::shared_ptr<const MotionPlan> Plan(Id generation, double start) {
  MotionPlan plan;
  plan.generation = generation;
  plan.start_ms = start;
  plan.duration_ms = 220;
  auto from = Frame(generation, start, 10).samples.front();
  auto to = from;
  to.bounds = {800, 100, 900, 700};
  plan.tracks.push_back({from, to});
  plan.affected_cards = {1};
  return std::make_shared<const MotionPlan>(std::move(plan));
}
void CoalescingAndCarryover() {
  PresentationLedger ledger(8);
  CHECK(!ledger.Record(4, Frame(1, 10, 1)));
  ledger.Reset(7);
  CHECK(!ledger.last_presentation_was_independent());
  CHECK(ledger.Record(4, Frame(1, 10, 1)));
  CHECK(ledger.Record(4, Frame(1, 12, 20)));
  CHECK(ledger.Record(5, Frame(2, 14, 30)));
  CHECK(ledger.size() == 2);
  CHECK(!ledger.Present({7, 3, 15}));
  auto first = ledger.Present({7, 4, 15});
  CHECK(!ledger.last_presentation_was_independent());
  CHECK(first && first->generation == 1 && first->time_ms == 12 &&
        first->samples.front().bounds.x == 20);
  // A callback originally requested with the first write can survive a failed
  // frame and run for commit 5. Only that actual receipt selects generation 2.
  auto next = ledger.Present({7, 5, 17});
  CHECK(next && next->generation == 2 && next->samples.front().bounds.x == 30);
  CHECK(ledger.size() == 1);
  CHECK(!ledger.Record(5, Frame(3, 18, 99)));  // Already submitted, not pending.
  CHECK(!ledger.Present({7, 4, 18}));
  CHECK(!ledger.Present({7, 5, 16}));
  // A later CC-only commit retains this reference pose, not a resampled one.
  auto unchanged = ledger.Present({7, 9, 100});
  CHECK(unchanged && unchanged->time_ms == 14 &&
        unchanged->samples.front().bounds.x == 30);
  CHECK(!ledger.Present({8, 10, 110}));
  ledger.Reset(8);
  CHECK(!ledger.Present({7, 10, 120}));
  CHECK(!ledger.Present({8, 10, 120}));
  CHECK(ledger.Record(0, Frame(4, 130, 40)));
  CHECK(ledger.Present({8, 0, 140}).has_value());
  ledger.Reset();
  CHECK(ledger.host() == 0 && ledger.size() == 0);
}
void NativeTimeAndEndpoint() {
  PresentationLedger ledger(4);
  ledger.Reset(3);
  const auto plan = Plan(8, 1000);
  CHECK(ledger.Record(20, SampleMotionPlan(*plan, 1000), plan));
  CHECK(!ledger.Present({3, 19, 1100}));  // Models not installed in commit 19.
  for (double now : {1000., 1017., 1073., 1199., 1220., 1300.}) {
    const auto actual = ledger.Present({3, 20, now});
    CHECK(ledger.last_presentation_was_independent());
    const auto expected = SampleMotionPlan(*plan, now);
    CHECK(actual && actual->time_ms == now && actual->generation == 8);
    if (actual) {
      CHECK(DiffMotionFrames(*actual, expected).empty());
      CHECK(actual->progress == expected.progress);
      CHECK(actual->animating == expected.animating);
      CHECK(ValidatePresentedFrame(*plan, *actual));
    }
  }
  CHECK(!ledger.Present({3, 20, 1200}));  // Old feedback cannot rewind CC.
  auto newer = Plan(9, 1400);
  CHECK(ledger.Record(22, SampleMotionPlan(*newer, 1400), newer));
  auto old_commit = ledger.Present({3, 21, 1410});
  CHECK(old_commit && old_commit->generation == 8 && old_commit->progress == 1);
  auto new_commit = ledger.Present({3, 22, 1420});
  CHECK(new_commit && new_commit->generation == 9 && new_commit->progress < 1);
  // Cancelling native models is a new, fixed reference submission. Receiving
  // its pose must not be mistaken for continued execution of the old program.
  auto cancelled=SampleMotionPlan(*newer,1410);
  CHECK(ledger.Record(23,cancelled));
  auto reference=ledger.Present({3,23,1450});
  CHECK(reference && !ledger.last_presentation_was_independent());
  CHECK(reference && DiffMotionFrames(*reference,cancelled).empty());
  CHECK(reference && reference->time_ms==1410);
}
void NativeCurvesKeepTheHairlinePhaseFromTheSubmittedCommit() {
  PresentationLedger ledger(8);
  ledger.Reset(7);
  auto plan = std::make_shared<MotionPlan>(*Plan(30, 1000));
  plan->constraint = MotionConstraint::kCrossfade;
  auto& track = plan->tracks.front();
  track.from.opacity = 0;
  track.from.bounds = track.to.bounds;
  auto outgoing = track;
  outgoing.from.window = outgoing.to.window = 2;
  outgoing.from.role = outgoing.to.role = MotionRole::kOutgoing;
  outgoing.from.opacity = 1;
  outgoing.to.opacity = 0;
  plan->tracks.push_back(outgoing);

  auto first = SampleMotionPlan(*plan, 1000);
  std::swap(first.samples[0], first.samples[1]);
  first.samples[0].hairline = HairlinePhase{false, .25};
  first.samples[1].hairline = HairlinePhase{true, 1};
  CHECK(ledger.Record(10, first, plan));
  auto newer = SampleMotionPlan(*plan, 1030);
  newer.samples[0].hairline = HairlinePhase{false, 0};
  CHECK(ledger.Record(11, newer, plan));

  const auto shown = ledger.Present({7, 10, 1050});
  CHECK(shown && shown->samples.size() == 2 && ledger.last_presentation_was_independent());
  if (!shown || shown->samples.size() != 2) return;
  CHECK(shown->time_ms == 1050 && shown->samples[0].opacity > 0);
  CHECK(shown->samples[0].window == 1 && shown->samples[0].hairline == HairlinePhase{true, 1});
  CHECK(shown->samples[1].window == 2 && shown->samples[1].hairline == HairlinePhase{false, .25});
  CHECK(ValidatePresentedFrame(*plan, *shown));

  const auto latest = ledger.Present({7, 11, 1060});
  CHECK(latest && latest->samples.size() == 2);
  if (!latest || latest->samples.size() != 2) return;
  CHECK(latest->samples[0].hairline == HairlinePhase{false, 0});
  CHECK(!latest->samples[1].hairline);
}

void NativeLayersKeepTheActuallySubmittedPose() {
  PresentationLedger ledger(8);ledger.Reset(7);
  const auto plan=Plan(30,1000);
  const auto reference=SampleMotionPlan(*plan,1000),
      painted=SampleMotionPlan(*plan,1030);
  CHECK(ledger.Record(10,reference));
  CHECK(ledger.RecordNativeLayers(11,painted));
  CHECK(ledger.Record(12,SampleMotionPlan(*plan,1040),plan));
  CHECK(ledger.Present({7,10,1070}));
  CHECK(ledger.last_execution()==PresentationExecution::kReference);
  const auto native=ledger.Present({7,11,1080});
  CHECK(native && DiffMotionFrames(*native,painted).empty() && native->time_ms==1030);
  CHECK(ledger.last_execution()==PresentationExecution::kNativeLayers);
  CHECK(!ledger.last_presentation_was_independent());
  CHECK(!ledger.Present({8,12,1090}));
  CHECK(ledger.last_execution()==PresentationExecution::kNativeLayers);
  const auto unchanged=ledger.Present({7,11,1090});
  CHECK(unchanged && unchanged->time_ms==1030);
  const auto curves=ledger.Present({7,12,1100});
  CHECK(curves && curves->time_ms==1100);
  CHECK(ledger.last_execution()==PresentationExecution::kNativeCurves);
  // A pending reference cancellation replaces the native scene write, even
  // while a different execution backend is active in the UI.
  CHECK(ledger.RecordNativeLayers(13,SampleMotionPlan(*plan,1060)));
  CHECK(ledger.Record(13,SampleMotionPlan(*plan,1061)));
  const auto cancelled=ledger.Present({7,13,1120});
  CHECK(cancelled && cancelled->time_ms==1061);
  CHECK(ledger.last_execution()==PresentationExecution::kReference);
  CHECK(ledger.RecordNativeLayers(15,SampleMotionPlan(*plan,1110)));
  CHECK(ledger.RecordNativeLayers(15,SampleMotionPlan(*plan,1115)));
  CHECK(ledger.Record(16,SampleMotionPlan(*plan,1120),plan));
  const auto latest=ledger.Present({7,15,1200});
  CHECK(latest && latest->time_ms==1115);
  CHECK(ledger.last_execution()==PresentationExecution::kNativeLayers);
  CHECK(!ledger.RecordNativeLayers(15,painted));
  auto invalid=painted;invalid.generation=0;
  CHECK(!ledger.RecordNativeLayers(17,invalid));
  invalid=painted;invalid.samples.front().bounds.width=-1;
  CHECK(!ledger.RecordNativeLayers(17,invalid));
  CHECK(ledger.last_execution()==PresentationExecution::kNativeLayers);
  ledger.Reset(8);
  CHECK(ledger.last_execution()==PresentationExecution::kReference);
}
void BoundsAndBadValues() {
  PresentationLedger disabled(0);
  disabled.Reset(1);
  CHECK(!disabled.Record(1, Frame(1, 1, 1)));
  PresentationLedger ledger(3);
  ledger.Reset(1);
  for (int i = 1; i <= 7; ++i) CHECK(ledger.Record(i, Frame(1, i, i)));
  CHECK(ledger.size() == 3);
  CHECK(!ledger.Present({1, 4, 10}));
  CHECK(ledger.Present({1, 5, 10}).has_value());
  CHECK(!ledger.Record(6, Frame(1, 11, 1)));  // Newer pending commit exists.
  CHECK(!ledger.Record(-1, Frame(1, 12, 1)));
  for (double bad : {0., -1., std::numeric_limits<double>::infinity(),
                     std::numeric_limits<double>::quiet_NaN()})
    CHECK(!ledger.Present({1, 7, bad}));
  auto invalid = Frame(1, 12, 1);
  invalid.samples.front().bounds.width = -1;
  CHECK(!ledger.Record(8, invalid));
  invalid = Frame(1, 12, 1);
  invalid.samples.front().opacity = 2;
  CHECK(!ledger.Record(8, invalid));
  auto plan = std::make_shared<MotionPlan>(*Plan(1, 12));
  plan->waiting = true;
  CHECK(!ledger.Record(8, Frame(1, 12, 1), plan));
  CHECK(!ledger.Record(8, Frame(2, 12, 1), Plan(1, 12)));
}
void ExecutionProvenanceUsesTheSubmittedCommit() {
  PresentationLedger ledger(8);ledger.Reset(4);
  const auto plan=Plan(15,1000);
  CHECK(ledger.Record(10,SampleMotionPlan(*plan,1000)));
  CHECK(ledger.Record(11,SampleMotionPlan(*plan,1010),plan));
  const auto before_models=ledger.Present({4,10,1050});
  CHECK(before_models && before_models->generation==15);
  CHECK(!ledger.last_presentation_was_independent());
  const auto with_models=ledger.Present({4,11,1070});
  CHECK(with_models && ledger.last_presentation_was_independent());
  CHECK(ledger.Record(12,SampleMotionPlan(*plan,1080),plan));
  CHECK(ledger.Record(12,SampleMotionPlan(*plan,1060))); // Coalesced cancellation wins.
  const auto cancelled=ledger.Present({4,12,1100});
  CHECK(cancelled && cancelled->time_ms==1060);
  CHECK(!ledger.last_presentation_was_independent());
}
void ReplayedSubmissionStreams() {
  // Independent expected values for long streams with repeated UI writes,
  // delayed receipts, skipped canvas commits and bounded eviction.
  for (std::size_t capacity : {1u, 2u, 7u, 64u}) {
    PresentationLedger ledger(capacity);
    ledger.Reset(17);
    std::map<int, double> expected;
    for (int source = 1; source < 1000; ++source) {
      const double x = source * 3.;
      CHECK(ledger.Record(source, Frame(source, source * 4., x)));
      CHECK(ledger.Record(source, Frame(source, source * 4. + 1, x + 1)));
      expected[source] = x + 1;
      while (expected.size() > capacity) expected.erase(expected.begin());
      CHECK(ledger.size() <= capacity);
      if (source % 5) continue;
      const int submitted = source - 2;
      const auto frame = ledger.Present({17, submitted, source * 4. + 2});
      const auto found = expected.find(submitted);
      CHECK(bool(frame) == (found != expected.end()));
      if (frame) {
        CHECK(frame->generation == Id(submitted));
        CHECK(frame->samples.front().bounds.x == found->second);
        expected.erase(expected.begin(), found);
      }
    }
  }
}
}  // namespace
int main() {
  CoalescingAndCarryover();
  NativeTimeAndEndpoint();
  NativeCurvesKeepTheHairlinePhaseFromTheSubmittedCommit();
  NativeLayersKeepTheActuallySubmittedPose();
  BoundsAndBadValues();
  ExecutionProvenanceUsesTheSubmittedCommit();
  ReplayedSubmissionStreams();
  std::cout << checks << " presentation ledger checks, " << failures << " failures\n";
  return failures ? 1 : 0;
}
