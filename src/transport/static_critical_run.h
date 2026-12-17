#ifndef _STATIC_CRITICAL_RUN_H_
#define _STATIC_CRITICAL_RUN_H_

#include <cstdint>

namespace minirtc {

// Consecutive critical measurements of one kind (RTT or loss) that may end a
// still page's hold. |sequence| increments whenever the estimator produces
// that measurement, so cached values on later ticks never advance or extend
// a run.
struct StaticCriticalRun {
  static constexpr int kMinSamples = 2;
  // Longer than a loss window (about 1 s) so loss runs stay connected.
  static constexpr int64_t kMaxGapMs = 1500;
  uint64_t sequence = 0;
  int64_t since_ms = -1;
  int64_t last_ms = -1;
  int samples = 0;

  void Reset() {
    since_ms = last_ms = -1;
    samples = 0;
  }
  void Observe(uint64_t current_sequence, bool critical, int64_t now_ms) {
    if (last_ms >= 0 && now_ms - last_ms > kMaxGapMs) Reset();
    if (current_sequence == sequence) return;
    sequence = current_sequence;
    if (!critical) {
      Reset();
      return;
    }
    if (since_ms < 0) since_ms = now_ms;
    last_ms = now_ms;
    ++samples;
  }
  // Called while nothing is watched (no active video): measurements taken
  // meanwhile must not count later under a resume-time timestamp.
  void Discard(uint64_t current_sequence) {
    sequence = current_sequence;
    Reset();
  }
  bool Sustained(int64_t sustain_ms) const {
    return since_ms >= 0 && samples >= kMinSamples && last_ms - since_ms >= sustain_ms;
  }
};

}  // namespace minirtc

#endif
