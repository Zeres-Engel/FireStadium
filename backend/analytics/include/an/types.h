#pragma once
// fs_analytics — per-class (fire / smoke) tracking, evidence accumulation (HMM) and incident metrics.
// Pure C++20, no dependencies: the same code runs in the core engine and in the simulated core of the demo.
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace fs::an {

enum class Cls { Fire, Smoke };
inline const char* clsName(Cls c) { return c == Cls::Fire ? "fire" : "smoke"; }

/** Axis-aligned box, normalised to 0..1 of the frame, top-left origin. */
struct Box {
  double x = 0, y = 0, w = 0, h = 0;
  double cx() const { return x + w / 2; }
  double cy() const { return y + h / 2; }
  double area() const { return w * h; }
};

inline double iou(const Box& a, const Box& b) {
  const double x0 = std::max(a.x, b.x), y0 = std::max(a.y, b.y);
  const double x1 = std::min(a.x + a.w, b.x + b.w), y1 = std::min(a.y + a.h, b.y + b.h);
  const double inter = std::max(0.0, x1 - x0) * std::max(0.0, y1 - y0);
  const double uni = a.area() + b.area() - inter;
  return uni > 0 ? inter / uni : 0;
}

/** One detection of ONE class on one frame, optionally enriched with pixel statistics (CUDA metrics engine). */
struct Detection {
  Box box;
  double conf = 0;
  double mask_px = -1;  // pixels of the fire / smoke colour mask inside the box; -1 = not measured
  double motion = -1;   // fraction of those pixels that changed since the previous frame (flicker / drift); -1 = not measured
};

/** Everything known about a track after a frame; this is what goes into alerts and the Kafka message. */
struct TrackMetrics {
  int id = 0;
  Cls cls = Cls::Fire;
  int64_t first_ms = 0, last_ms = 0;
  double duration_s = 0;         // last_ms - first_ms
  double accum_s = 0;            // seconds of actual evidence (frames where the track was observed)
  int hits = 0;
  double conf = 0;               // smoothed detector confidence
  Box box;                       // smoothed box
  double area_px = 0;            // smoothed area of the region (mask pixels when measured, else box area)
  double area_frac = 0;          // area_px / frame pixels
  double peak_area_frac = 0;
  double growth_pct_s = 0;       // relative area growth per second (log-linear fit over the growth window)
  double spread_px_s = 0;        // growth of the equivalent radius sqrt(area/pi), px per second
  double motion = -1;            // smoothed motion ratio, -1 = unknown
  double posterior = 0;          // P(real | evidence so far) from the HMM
  bool confirmed = false;
};

}  // namespace fs::an
