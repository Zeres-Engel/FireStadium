#pragma once
#include <cstdint>
#include <string>

namespace fs {

/** What the trackers know about the incident behind an alert (all optional: older workers do not send it). */
struct IncidentMetrics {
  bool valid = false;
  int track_id = 0;
  double area_frac = 0;       // area of the fire / smoke region as a fraction of the frame
  double area_px = 0;         // same, in pixels
  double peak_area_frac = 0;
  double duration_s = 0;      // how long this incident has been tracked
  double growth_pct_s = 0;    // relative area growth per second
  double spread_px_s = 0;     // growth of the equivalent radius, pixels per second
  double posterior = 0;       // HMM: P(real | evidence so far)
  double motion = -1;         // flicker / drift ratio measured on the pixels, -1 = not measured
};

/** Alert confirmed at the worker, ready to be sent to the backend. */
struct Alert {
  std::string camera_id;
  std::string type;      // "fire" | "smoke" | "flare"
  std::string severity;  // "low" | "medium" | "high" | "critical"
  double confidence = 0;
  int64_t ts_ms = 0;
  // Optional, filled by the worker after confirmation:
  std::string evidence_key;  // object key of the evidence snapshot in object storage (MinIO/S3); empty = none
  bool has_box = false;      // bounding box of the best detection, normalised 0..1 (top-left origin)
  double bx = 0, by = 0, bw = 0, bh = 0;
  IncidentMetrics metrics;
  std::string event = "alert";  // "alert" (first confirmation) | "escalation" (severity went up)
};

/** low=0 < medium=1 < high=2 < critical=3; unknown string = -1. */
int severityRank(const std::string& s);
bool validAlertType(const std::string& t);

}  // namespace fs
