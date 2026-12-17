// Contracts for desktop motion handling: loss-driven pacing on direct paths,
// the quality-priority frame-rate floor and the static-hold exit persistence.
#include <iostream>
#include <string>

#include "burst_loss_pacing_policy.h"
#include "desktop_tuning.h"
#include "resolution_adapter.h"
#include "static_critical_run.h"
#include "video_adaptation_policy.h"

namespace {

using minirtc::BurstLossPacingPolicy;
using minirtc::VideoAdaptationPolicy;
using minirtc::webrtc::TimeDelta;
using minirtc::webrtc::Timestamp;

int failures = 0;

void Expect(bool condition, const std::string& message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
  }
}

bool Near(double a, double b) { return a > b - 1e-9 && a < b + 1e-9; }

BurstLossPacingPolicy::Input Sample(int64_t ms, int packets, int lost,
                                    bool applicable = true) {
  BurstLossPacingPolicy::Input input;
  input.at_time = Timestamp::Millis(ms);
  input.applicable = applicable;
  input.packets = packets;
  input.lost = lost;
  return input;
}

void TestPacingShrinksOnLossAndRecovers() {
  BurstLossPacingPolicy policy;
  Expect(Near(policy.multiplier(), 2.5), "starts at the default multiplier");
  Expect(!policy.Update(Sample(0, 20, 10)), "too few packets are not evidence");
  Expect(Near(policy.multiplier(), 2.5), "unchanged without evidence");

  Expect(policy.Update(Sample(1000, 200, 10)), "5% loss narrows pacing");
  Expect(Near(policy.multiplier(), 2.0), "first decrease is 0.8x");
  Expect(!policy.Update(Sample(1500, 200, 10)),
         "the same loss episode does not decrease twice within a second");
  Expect(policy.Update(Sample(2000, 200, 10)), "persistent loss narrows again");
  Expect(Near(policy.multiplier(), 1.6), "second decrease is 0.8x");
  policy.Update(Sample(3000, 200, 10));
  policy.Update(Sample(4000, 200, 10));
  policy.Update(Sample(5000, 200, 10));
  Expect(Near(policy.multiplier(), BurstLossPacingPolicy::kMinMultiplier),
         "the multiplier stops at its floor");

  Expect(!policy.Update(Sample(5500, 200, 4)),
         "loss between clean and decrease thresholds holds the multiplier");
  Expect(!policy.Update(Sample(6000, 200, 0)), "clean run starts");
  bool early = false;
  for (int64_t t = 6500; t <= 10900; t += 400)
    early |= policy.Update(Sample(t, 200, 0));
  Expect(!early, "clean run must last 5 s");
  Expect(policy.Update(Sample(11000, 200, 0)), "clean path recovers");
  Expect(Near(policy.multiplier(), 1.5), "recovery is additive");
  bool fast = false;
  for (int64_t t = 11500; t <= 15500; t += 500)
    fast |= policy.Update(Sample(t, 200, 0));
  Expect(!fast, "recovery steps are 5 s apart");
  Expect(policy.Update(Sample(16000, 200, 0)), "next recovery step");
  Expect(Near(policy.multiplier(), 1.75), "second additive step");

  // Without evidence (paused video, a long still page) the clean run restarts.
  Expect(!policy.Update(Sample(30000, 200, 0)),
         "a gap in evidence restarts the clean run");
  Expect(Near(policy.multiplier(), 1.75), "no recovery across a gap");

  // Sparse loss between page turns keeps the path from counting as clean.
  BurstLossPacingPolicy sparse;
  sparse.Update(Sample(0, 200, 10));
  Expect(Near(sparse.multiplier(), 2.0), "sparse case starts narrowed");
  sparse.Update(Sample(1000, 200, 0));
  for (int64_t t = 2000; t <= 6000; t += 1000) sparse.Update(Sample(t, 20, 1));
  Expect(!sparse.Update(Sample(6100, 200, 0)),
         "loss among sparse refreshes restarts the clean timer");
  Expect(Near(sparse.multiplier(), 2.0), "no recovery after sparse loss");

  Expect(policy.Update(Sample(17000, 200, 0, false)),
         "leaving the direct non-LAN path restores the default");
  Expect(Near(policy.multiplier(), 2.5), "default multiplier restored");
  Expect(!policy.Update(Sample(18000, 200, 50, false)),
         "loss on another path policy does not narrow pacing");
}

void TestQualityPriorityMotionFloor() {
  Expect(VideoAdaptationPolicy::QualityPriorityMotionFloor(6'000'000, 0) == 30,
         "a 6 Mbps budget keeps 30 fps motion");
  Expect(VideoAdaptationPolicy::QualityPriorityMotionFloor(2'000'000, 0) == 15,
         "a 2 Mbps budget keeps 15 fps motion");
  Expect(VideoAdaptationPolicy::QualityPriorityMotionFloor(240'000, 0) == 5,
         "a starved budget keeps the sparse cadence");
  Expect(VideoAdaptationPolicy::QualityPriorityMotionFloor(3'700'000, 0) == 15,
         "a rising budget needs the full threshold");
  Expect(VideoAdaptationPolicy::QualityPriorityMotionFloor(3'700'000, 30) == 30,
         "a falling budget keeps the floor within 10%");
  Expect(VideoAdaptationPolicy::QualityPriorityMotionFloor(3'500'000, 30) == 15,
         "a budget more than 10% below drops one floor");

  minirtc::ResolutionAdapter adapter(
      MiniRtcVideoQualityHigh, 60, MiniRtcVideoContentTypeScreenContent,
      MiniRtcVideoDegradationPreferenceMaintainResolution, true);
  Expect(adapter.FrameRateForBudget(6'000'000, 3456, 2160, 60) >= 30,
         "quality priority keeps page turns at 30 fps or more");
  Expect(adapter.FrameRateForBudget(240'000, 3456, 2160, 60) == 5,
         "quality priority still thins a starved stream");
  minirtc::ResolutionAdapter balanced(
      MiniRtcVideoQualityHigh, 60, MiniRtcVideoContentTypeScreenContent,
      MiniRtcVideoDegradationPreferenceBalanced, true);
  Expect(balanced.FrameRateForBudget(240'000, 3456, 2160, 60) == 30,
         "balanced keeps its own 30 fps floor");
}

void TestStaticHoldExitNeedsPersistence() {
  using Run = minirtc::StaticCriticalRun;
  constexpr int64_t kSustain = 1000;  // the default static_exit_sustain_ms
  Run run;
  run.Observe(1, true, 0);
  Expect(!run.Sustained(kSustain), "one measurement does not release the hold");
  run.Observe(1, true, 1000);
  run.Observe(1, true, 1400);
  Expect(!run.Sustained(kSustain), "a cached value on later ticks is no new sample");
  run.Observe(2, true, 1000);
  Expect(run.Sustained(kSustain), "two measurements over a second release the hold");
  Expect(!run.Sustained(2000), "a longer tuned sustain holds the page longer");

  Run recovered;
  recovered.Observe(1, true, 0);
  recovered.Observe(2, false, 500);
  recovered.Observe(3, true, 1000);
  Expect(!recovered.Sustained(kSustain), "a fresh non-critical measurement breaks the run");

  Run gap;
  gap.Observe(1, true, 0);
  gap.Observe(2, true, 2000);
  Expect(!gap.Sustained(kSustain), "a gap without measurements breaks the run");

  Run paused;
  paused.Observe(1, true, 0);
  paused.Discard(2);  // a measurement arrived while video was paused
  paused.Observe(2, true, 1900);
  paused.Observe(3, true, 3100);
  Expect(!paused.Sustained(kSustain), "a measurement from a pause does not count on resume");

  Run short_run;
  short_run.Observe(1, true, 0);
  short_run.Observe(2, true, 300);
  short_run.Observe(3, true, 600);
  Expect(!short_run.Sustained(kSustain), "a short critical run does not release the hold");
}

void TestTuningFile() {
  using minirtc::DesktopTuning;
  const auto defaults = DesktopTuning::Parse("");
  Expect(defaults == minirtc::DesktopTuningValues{}, "empty file keeps defaults");
  Expect(!defaults.burst_pacing, "loss-driven pacing is off by default");
  std::string applied;
  const auto v = DesktopTuning::Parse(
      "# comment\n"
      "loss_ub_balance_kbps = 2500\n"
      "loss_hold_max_s=20 ; trailing comment\n"
      "burst_pacing = 1\n"
      "burst_pacing_min = 1.5\n"
      "pace_at_cap = 0\n"
      "burst_interval_ms = 99\n"
      "motion_floor_low_fps = 45\n"
      "settle_refresh_first_ms = 200\n"
      "unknown_key = 3\n"
      "static_exit_sustain_ms = abc\n",
      &applied);
  Expect(v.loss_ub_balance_kbps == 2500, "balance parsed");
  Expect(v.loss_hold_max_s == 20, "hold parsed despite trailing comment");
  Expect(v.burst_pacing && Near(v.burst_pacing_min, 1.5), "pacing knobs parsed");
  Expect(!v.pace_at_cap, "pace_at_cap parsed");
  Expect(v.burst_interval_ms == 5, "out-of-range value keeps the default");
  Expect(v.motion_floor_low_fps == v.motion_floor_high_fps,
         "low floor never exceeds the high floor");
  Expect(v.static_exit_sustain_ms == 1000, "non-numeric value keeps the default");
  Expect(applied.find("burst_interval_ms!=99") != std::string::npos,
         "rejected values are reported");
  Expect(applied.find("settle_refresh_first_ms=200") != std::string::npos,
         "application keys are accepted");
  Expect(applied.find("unknown_key!=3") != std::string::npos,
         "unknown keys are reported");
}

void TestTunedPolicies() {
  VideoAdaptationPolicy::MotionFloors floors;
  floors.high_fps = 60;
  floors.high_bps = 8'000'000;
  floors.low_fps = 20;
  floors.low_bps = 1'000'000;
  Expect(VideoAdaptationPolicy::QualityPriorityMotionFloor(9'000'000, 0, floors) == 60,
         "tuned high floor");
  Expect(VideoAdaptationPolicy::QualityPriorityMotionFloor(6'000'000, 0, floors) == 20,
         "tuned low floor");
  Expect(VideoAdaptationPolicy::QualityPriorityMotionFloor(500'000, 0, floors) == 5,
         "sparse floor below the low threshold");

  BurstLossPacingPolicy policy;
  policy.Configure(false, 1.25);
  Expect(!policy.Update(Sample(0, 100, 20)) &&
             Near(policy.multiplier(), BurstLossPacingPolicy::kMaxMultiplier),
         "disabled pacing ignores loss");
  policy.Configure(true, 2.0);
  policy.Update(Sample(0, 100, 20));
  policy.Update(Sample(1000, 100, 20));
  policy.Update(Sample(2000, 100, 20));
  Expect(Near(policy.multiplier(), 2.0), "tuned minimum bounds the multiplier");
  policy.Configure(false, 2.0);
  Expect(Near(policy.multiplier(), BurstLossPacingPolicy::kMaxMultiplier),
         "disabling restores full pacing at once");
}

}  // namespace

int main() {
  TestTuningFile();
  TestTunedPolicies();
  TestPacingShrinksOnLossAndRecovers();
  TestQualityPriorityMotionFloor();
  TestStaticHoldExitNeedsPersistence();
  if (failures) {
    std::cerr << failures << " failure(s)\n";
    return 1;
  }
  std::cout << "desktop_motion_policy_test passed\n";
  return 0;
}
