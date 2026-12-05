#pragma once
#include <cstdint>
#include <string>

namespace fs {

/** Alert confirmed at the worker, ready to be sent to the backend. */
struct Alert {
  std::string camera_id;
  std::string type;      // "fire" | "smoke" | "flare"
  std::string severity;  // "low" | "medium" | "high" | "critical"
  double confidence = 0;
  int64_t ts_ms = 0;
};

/** low=0 < medium=1 < high=2 < critical=3; unknown string = -1. */
int severityRank(const std::string& s);
bool validAlertType(const std::string& t);

}  // namespace fs
