#pragma once
// Class-specific tracker. Fire and smoke are tracked by separate instances with different motion models and thresholds:
//   fire  : small, jittery, appears/disappears quickly -> tight association gate, high process noise, short coast, 1 s of evidence
//   smoke : large, drifts upward with the air, grows slowly, fragments/merges -> wide gate, upward drift prior, long coast, 2 s of evidence
// Every track carries a Kalman filter, an area history (for growth and spread speed) and an HMM that accumulates evidence.
#include <deque>
#include <string>
#include <vector>

#include "an/hmm.h"
#include "an/types.h"

namespace fs::an {

struct TrackerParams {
  Cls cls = Cls::Fire;
  double gate_mult = 1.2;       // centroid gate = gate_mult * max(w_px, h_px) of the track box
  double min_iou = 0.05;
  double q_pos = 0.40;          // acceleration noise std (normalised units / s^2)
  double r_meas = 0.010;        // measurement noise std (normalised units)
  double prior_vy = 0.0;        // initial vertical velocity prior (normalised / s, negative = up in the image)
  double size_alpha = 0.5;      // EMA weight of the new measurement for box size
  double area_alpha = 0.5;      // EMA weight of the new measurement for area (log domain)
  double max_miss_s = 0.5;      // a track survives this long without a detection
  int min_hits = 3;
  double hmm_tau = 0.90;        // posterior needed to alert
  double min_accum_s = 1.0;     // seconds of observed evidence needed to alert (the "1~2 s accumulation")
  double growth_window_s = 2.0; // window of the growth / spread regression
  double merge_iou = 2.0;       // tracks overlapping more than this are merged (>1 disables)
  HmmParams hmm;
};
TrackerParams fireParams();
TrackerParams smokeParams();

struct TrackEvent {
  enum Kind { Alert, Escalation, Ended } kind = Alert;
  TrackMetrics m;
  std::string severity;  // severity at this event (Alert/Escalation)
};

/** Severity of a track right now. Only fire can be critical; smoke tops out at high. */
std::string severityFor(const TrackMetrics& m);
int severityRank(const std::string& s);

class Tracker {
 public:
  explicit Tracker(const TrackerParams& p) : p_(p) {}
  /** One frame of detections of this tracker's class. Timestamps must be non-decreasing. */
  std::vector<TrackEvent> step(int64_t ts_ms, int width, int height, const std::vector<Detection>& dets);
  std::vector<TrackMetrics> tracks() const;
  size_t size() const { return tracks_.size(); }
  const TrackerParams& params() const { return p_; }

 private:
  struct Kalman1D {
    double x = 0, v = 0, p00 = 1, p01 = 0, p11 = 1;
    void predict(double dt, double q);
    void update(double z, double r);
  };
  struct Track {
    int id = 0;
    Kalman1D kx, ky;
    Box box;
    double conf = 0, motion = -1;
    double ln_area = 0;  // smoothed log area (px)
    std::deque<std::pair<double, double>> hist;  // (t seconds, smoothed area px) inside the growth window
    int64_t first_ms = 0, last_ms = 0;
    int hits = 0;
    double accum_s = 0, peak_frac = 0, growth_pct_s = 0, spread_px_s = 0;
    bool alerted = false;
    int alert_rank = -1;
    Hmm hmm;
  };
  TrackMetrics metricsOf(const Track& t) const;
  void refit(Track& t) const;

  TrackerParams p_;
  std::vector<Track> tracks_;
  int next_id_ = 1;
  int64_t prev_ms_ = -1;
  int w_ = 1, h_ = 1;
};

/** Fire tracker + smoke tracker side by side; this is what a camera runs. */
class Analyzer {
 public:
  Analyzer() : fire_(fireParams()), smoke_(smokeParams()) {}
  Analyzer(const TrackerParams& fire, const TrackerParams& smoke) : fire_(fire), smoke_(smoke) {}
  std::vector<TrackEvent> step(int64_t ts_ms, int width, int height, const std::vector<Detection>& fire,
                               const std::vector<Detection>& smoke);
  const Tracker& fire() const { return fire_; }
  const Tracker& smoke() const { return smoke_; }

 private:
  Tracker fire_, smoke_;
};

}  // namespace fs::an
