#include "desktop_tuning.h"

#include <sys/stat.h>

#ifndef S_ISREG
#define S_ISREG(m) (((m) & S_IFMT) == S_IFREG)
#endif

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include "log.h"

namespace minirtc {
namespace {

std::string Trim(const std::string& s) {
  const auto begin = s.find_first_not_of(" \t\r");
  if (begin == std::string::npos) return "";
  const auto end = s.find_last_not_of(" \t\r");
  return s.substr(begin, end - begin + 1);
}

bool ParseNumber(const std::string& text, double* value) {
  char* end = nullptr;
  const double parsed = std::strtod(text.c_str(), &end);
  if (end == text.c_str() || *end != '\0' || !(parsed == parsed)) return false;
  *value = parsed;
  return true;
}

}  // namespace

DesktopTuning& DesktopTuning::Instance() {
  static DesktopTuning* instance = new DesktopTuning();
  return *instance;
}

std::string DesktopTuning::DefaultPath() {
  if (const char* path = std::getenv("MINIRTC_TUNING_FILE"); path && *path)
    return path;
#if defined(__APPLE__)
  if (const char* home = std::getenv("HOME"); home && *home)
    return std::string(home) +
           "/Library/Application Support/CrossDesk/qos_tuning.ini";
#endif
  return "";
}

DesktopTuningValues DesktopTuning::Parse(const std::string& text,
                                         std::string* applied) {
  DesktopTuningValues v;
  std::ostringstream log;
  std::istringstream lines(text);
  std::string line;
  while (std::getline(lines, line)) {
    if (const auto comment = line.find_first_of("#;"); comment != std::string::npos)
      line.resize(comment);
    const auto eq = line.find('=');
    if (eq == std::string::npos) continue;
    const std::string key = Trim(line.substr(0, eq));
    double x = 0;
    if (key.empty() || !ParseNumber(Trim(line.substr(eq + 1)), &x)) continue;
    const auto set_int = [&](int* field, double lo, double hi) {
      if (x < lo || x > hi) return false;
      *field = static_cast<int>(x);
      return true;
    };
    bool ok = false;
    if (key == "loss_ub_balance_kbps") ok = set_int(&v.loss_ub_balance_kbps, 10, 20000);
    else if (key == "loss_hold_max_s") ok = set_int(&v.loss_hold_max_s, 1, 60);
    else if (key == "burst_pacing") { ok = x == 0 || x == 1; if (ok) v.burst_pacing = x == 1; }
    else if (key == "burst_pacing_min") { ok = x >= 1.0 && x <= 2.5; if (ok) v.burst_pacing_min = x; }
    else if (key == "pace_at_cap") { ok = x == 0 || x == 1; if (ok) v.pace_at_cap = x == 1; }
    else if (key == "burst_interval_ms") ok = set_int(&v.burst_interval_ms, 1, 40);
    else if (key == "motion_floor_high_fps") ok = set_int(&v.motion_floor_high_fps, 5, 60);
    else if (key == "motion_floor_high_kbps") ok = set_int(&v.motion_floor_high_kbps, 100, 100000);
    else if (key == "motion_floor_low_fps") ok = set_int(&v.motion_floor_low_fps, 5, 60);
    else if (key == "motion_floor_low_kbps") ok = set_int(&v.motion_floor_low_kbps, 100, 100000);
    else if (key == "static_exit_sustain_ms") ok = set_int(&v.static_exit_sustain_ms, 0, 10000);
    // Read by the capturer in the application.
    else if (key == "settle_refresh_first_ms" || key == "settle_refresh_second_ms") ok = true;
    log << (log.tellp() > 0 ? " " : "") << key << (ok ? "=" : "!=") << Trim(line.substr(eq + 1));
  }
  // The low floor never exceeds the high one.
  v.motion_floor_low_fps = std::min(v.motion_floor_low_fps, v.motion_floor_high_fps);
  v.motion_floor_low_kbps = std::min(v.motion_floor_low_kbps, v.motion_floor_high_kbps);
  if (applied) *applied = log.str();
  return v;
}

void DesktopTuning::Poll(int64_t now_ms) {
  std::lock_guard lock(mutex_);
  if (now_ms < next_check_ms_) return;
  next_check_ms_ = now_ms + 2000;
  const std::string path = DefaultPath();
  if (path.empty()) return;
  struct stat info {};
  // Only a regular file: opening a FIFO would block the caller's queue.
  const bool exists = ::stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode);
  // Nanoseconds: two saves of equal size within one second still differ.
#if defined(__APPLE__)
  const int64_t mtime = exists ? int64_t(info.st_mtimespec.tv_sec) * 1'000'000'000 +
                                     info.st_mtimespec.tv_nsec
                               : 0;
#elif defined(_WIN32)
  const int64_t mtime = exists ? int64_t(info.st_mtime) * 1'000'000'000 : 0;
#else
  const int64_t mtime = exists ? int64_t(info.st_mtim.tv_sec) * 1'000'000'000 +
                                     info.st_mtim.tv_nsec
                               : 0;
#endif
  const int64_t size = exists ? static_cast<int64_t>(info.st_size) : -1;
  if (exists == file_seen_ && mtime == file_mtime_ && size == file_size_) return;
  file_seen_ = exists;
  file_mtime_ = mtime;
  file_size_ = size;
  std::string text;
  if (exists && size <= 64 * 1024) {
    std::ifstream input(path, std::ios::binary);
    std::ostringstream buffer;
    buffer << input.rdbuf();
    text = buffer.str();
  }
  std::string applied;
  const DesktopTuningValues next = Parse(text, &applied);
  LOG_INFO("Desktop tuning file {}: {}", exists ? "read" : "absent",
           applied.empty() ? "defaults" : applied);
  if (next == values_) return;
  values_ = next;
  ++generation_;
}

DesktopTuningValues DesktopTuning::Get() const {
  std::lock_guard lock(mutex_);
  return values_;
}

uint64_t DesktopTuning::generation() const {
  std::lock_guard lock(mutex_);
  return generation_;
}

}  // namespace minirtc
