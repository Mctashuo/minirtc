#ifndef _DESKTOP_TUNING_H_
#define _DESKTOP_TUNING_H_

#include <cstdint>
#include <mutex>
#include <string>
#include <tuple>

namespace minirtc {

// Field-test knobs for desktop video, read from a small key = value file so
// a running session can be tuned without reinstalling. A missing file or a
// missing, unknown or out-of-range key keeps the built-in default.
struct DesktopTuningValues {
  // Loss-based estimator: balance of the instant upper bound
  // (balance / (average loss - offset)) and the longest loss HOLD.
  // Upstream default 100 kbps caps the estimate near 3 Mbps at 8% loss.
  int loss_ub_balance_kbps = 1000;
  int loss_hold_max_s = 10;
  // Loss-driven pacing multiplier on direct non-LAN paths.
  bool burst_pacing = false;
  double burst_pacing_min = 1.25;
  // Pace from min(estimate, application ceiling).
  bool pace_at_cap = true;
  // Pacer burst interval for desktop video on direct non-LAN paths.
  int burst_interval_ms = 5;
  // Quality-priority motion frame-rate floors.
  int motion_floor_high_fps = 30;
  int motion_floor_high_kbps = 4000;
  int motion_floor_low_fps = 15;
  int motion_floor_low_kbps = 1500;
  // How long critical network conditions must persist to leave a still
  // page's hold. At most 3000: the existing 3 s non-candidate exit would
  // pre-empt a longer value.
  int static_exit_sustain_ms = 1000;

  auto Tie() const {
    return std::tie(loss_ub_balance_kbps, loss_hold_max_s, burst_pacing,
                    burst_pacing_min, pace_at_cap, burst_interval_ms,
                    motion_floor_high_fps, motion_floor_high_kbps,
                    motion_floor_low_fps, motion_floor_low_kbps,
                    static_exit_sustain_ms);
  }
  bool operator==(const DesktopTuningValues& o) const { return Tie() == o.Tie(); }
};

class DesktopTuning {
 public:
  static DesktopTuning& Instance();

  // Re-reads the file at most every two seconds and applies it when its
  // contents changed. Thread-safe.
  void Poll(int64_t now_ms);
  DesktopTuningValues Get() const;
  // Increments whenever the effective values change.
  uint64_t generation() const;

  // Exposed for tests.
  static DesktopTuningValues Parse(const std::string& text,
                                   std::string* applied = nullptr);
  static std::string DefaultPath();

 private:
  DesktopTuning() = default;
  mutable std::mutex mutex_;
  DesktopTuningValues values_;
  uint64_t generation_ = 0;
  int64_t next_check_ms_ = 0;
  bool file_seen_ = false;
  std::string file_text_;
};

}  // namespace minirtc

#endif
