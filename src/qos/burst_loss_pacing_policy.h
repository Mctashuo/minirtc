#ifndef _BURST_LOSS_PACING_POLICY_H_
#define _BURST_LOSS_PACING_POLICY_H_

#include <algorithm>

#include "api/units/time_delta.h"
#include "api/units/timestamp.h"

namespace minirtc {

// Desktop frames are bursty: a still page sends almost nothing, then a page
// turn queues several hundred kilobytes at once. The pacer drains that queue at
// a multiple of the network estimate. On a direct path that is not a local
// network, a multiple above what the path delivers shows up as loss reported
// by the receiver. Start at the default multiple and shrink it while feedback
// reports loss, then recover slowly once the path stays clean. LAN and relay
// paths keep their own pacing policies.
class BurstLossPacingPolicy {
 public:
  static constexpr double kMaxMultiplier = 2.5;
  static constexpr double kMinMultiplier = 1.25;
  static constexpr double kDecreaseFactor = 0.8;
  static constexpr double kIncreaseStep = 0.25;
  // Fewer settled packets than this are not evidence either way.
  static constexpr int kMinPackets = 50;
  static constexpr int kDecreaseLossPermille = 30;
  static constexpr int kCleanLossPermille = 10;
  static constexpr webrtc::TimeDelta kDecreaseInterval =
      webrtc::TimeDelta::Seconds(1);
  static constexpr webrtc::TimeDelta kCleanDuration =
      webrtc::TimeDelta::Seconds(5);
  // A clean period needs continuous evidence: a longer gap between samples
  // (paused video, a long still page) restarts it.
  static constexpr webrtc::TimeDelta kMaxEvidenceGap =
      webrtc::TimeDelta::Seconds(1);

  struct Input {
    webrtc::Timestamp at_time = webrtc::Timestamp::MinusInfinity();
    // Screen content on a direct path that is neither relayed nor a LAN
    // route.
    bool applicable = false;
    int packets = 0;
    int lost = 0;
  };

  // Disabled, the multiplier stays at its maximum. |min_multiplier| is
  // clamped to [1, kMaxMultiplier].
  void Configure(bool enabled, double min_multiplier) {
    enabled_ = enabled;
    min_multiplier_ = std::clamp(min_multiplier, 1.0, kMaxMultiplier);
    if (!enabled_) Reset();
    else if (multiplier_ < min_multiplier_) multiplier_ = min_multiplier_;
  }
  bool enabled() const { return enabled_; }

  // Returns true when the multiplier changed.
  bool Update(const Input& input) {
    if (!enabled_ || !input.applicable) {
      const bool changed = multiplier_ != kMaxMultiplier;
      Reset();
      return changed;
    }
    if (input.packets <= 0 || input.lost < 0) return false;
    if (last_evidence_.IsFinite() &&
        input.at_time - last_evidence_ > kMaxEvidenceGap)
      clean_since_ = webrtc::Timestamp::MinusInfinity();
    if (input.packets >= kMinPackets || input.lost > 0)
      last_evidence_ = input.at_time;
    if (input.packets < kMinPackets) {
      // Too few packets to narrow pacing, but any loss among a still page's
      // sparse refreshes means the path has not been clean.
      if (input.lost > 0) clean_since_ = webrtc::Timestamp::MinusInfinity();
      return false;
    }
    const int64_t loss_permille =
        static_cast<int64_t>(input.lost) * 1000 / input.packets;
    if (loss_permille >= kDecreaseLossPermille) {
      clean_since_ = webrtc::Timestamp::MinusInfinity();
      if (multiplier_ <= min_multiplier_ ||
          (last_decrease_.IsFinite() &&
           input.at_time - last_decrease_ < kDecreaseInterval)) {
        return false;
      }
      multiplier_ = std::max(min_multiplier_, multiplier_ * kDecreaseFactor);
      last_decrease_ = input.at_time;
      last_increase_ = input.at_time;
      return true;
    }
    if (loss_permille > kCleanLossPermille) {
      clean_since_ = webrtc::Timestamp::MinusInfinity();
      return false;
    }
    if (clean_since_.IsInfinite()) clean_since_ = input.at_time;
    if (multiplier_ >= kMaxMultiplier ||
        input.at_time - clean_since_ < kCleanDuration ||
        (last_increase_.IsFinite() &&
         input.at_time - last_increase_ < kCleanDuration)) {
      return false;
    }
    multiplier_ = std::min(kMaxMultiplier, multiplier_ + kIncreaseStep);
    last_increase_ = input.at_time;
    return true;
  }

  double multiplier() const { return multiplier_; }

  // Called when feedback stops (video paused): recovery needs a new clean run.
  void RestartCleanPeriod() {
    clean_since_ = webrtc::Timestamp::MinusInfinity();
    last_evidence_ = webrtc::Timestamp::MinusInfinity();
  }

  void Reset() {
    multiplier_ = kMaxMultiplier;
    last_decrease_ = webrtc::Timestamp::MinusInfinity();
    last_increase_ = webrtc::Timestamp::MinusInfinity();
    clean_since_ = webrtc::Timestamp::MinusInfinity();
    last_evidence_ = webrtc::Timestamp::MinusInfinity();
  }

 private:
  bool enabled_ = true;
  double min_multiplier_ = kMinMultiplier;
  double multiplier_ = kMaxMultiplier;
  webrtc::Timestamp last_decrease_ = webrtc::Timestamp::MinusInfinity();
  webrtc::Timestamp last_increase_ = webrtc::Timestamp::MinusInfinity();
  webrtc::Timestamp clean_since_ = webrtc::Timestamp::MinusInfinity();
  webrtc::Timestamp last_evidence_ = webrtc::Timestamp::MinusInfinity();
};

}  // namespace minirtc

#endif
