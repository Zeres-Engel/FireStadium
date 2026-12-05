#pragma once
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

#include "fs/types.h"

namespace fs {

/** Per-frame merged detection result: the best of one type (fire/smoke) on one camera. */
struct RawDetection {
  std::string camera_id;
  std::string type;        // "fire" | "smoke" | "flare"
  float confidence = 0;
  float area_ratio = 0;    // bbox area / frame area (0..1)
  int64_t ts_ms = 0;
};



/**
 * Reduces false alarms: only emit an alert when there are >= hits positive frames within the window_ms window,
 * then rest for cooldown_ms (unless the severity increases — matches the backend rule).
 * Thread-safe (called from the GStreamer streaming thread).
 */
class Confirmer {
 public:
  Confirmer(int hits, int window_ms, int cooldown_ms)
      : hits_(hits), window_ms_(window_ms), cooldown_ms_(cooldown_ms) {}

  std::optional<Alert> feed(const RawDetection& d);
  /** Clears state when a camera is removed from the worker. */
  void forget(const std::string& camera_id);

  static std::string severityFor(const std::string& type, double conf, double area_ratio);

 private:
  struct State {
    std::deque<std::pair<int64_t, float>> hits;
    int64_t last_alert_ms = INT64_MIN / 2;
    int last_rank = -1;
  };
  int hits_, window_ms_, cooldown_ms_;
  std::mutex m_;
  std::map<std::string, State> states_;  // key = camera|type
};

}  // namespace fs
