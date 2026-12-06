#pragma once
// Two-state hidden Markov model that accumulates evidence over a few seconds:
//   state 0 = SPURIOUS (a lamp, a reflection, a red shirt, a screen ... something that looks like fire/smoke in single frames)
//   state 1 = REAL     (an actual flame / smoke plume)
// Each frame yields an observation made of three independent features (naive-Bayes emission):
//   confidence bucket (detector score), dynamics bucket (flicker / drift measured on pixels) and growth bucket (area trend).
// A static lamp can score high on every single frame, but it never flickers, never grows, so its posterior stays low;
// a flame flickers and spreads, so its posterior climbs within a second or two.
#include "an/types.h"

namespace fs::an {

struct HmmParams {
  // P(stay in the same state) per second; converted to the actual frame interval, so the behaviour does not depend on fps.
  double stay_per_s = 0.90;
  double prior_real = 0.20;  // prior that a new detection is real
  // Emission tables, one row per state (spurious, real); columns = buckets. Rows sum to 1.
  double conf[2][3] = {{0.30, 0.35, 0.35}, {0.15, 0.30, 0.55}};     // low / mid / high detector score
  double dyn[2][3] = {{0.80, 0.15, 0.05}, {0.08, 0.42, 0.50}};      // static / dynamic / strongly dynamic
  double growth[2][3] = {{0.30, 0.62, 0.08}, {0.18, 0.47, 0.35}};   // shrinking / stable / growing
  double dyn_lo = 0.03, dyn_hi = 0.15;   // thresholds on the motion ratio
  double grow_lo = -5.0, grow_hi = 10.0; // thresholds on growth_pct_s
};

/** Preset tuned per class: smoke moves slowly, so its dynamics thresholds are lower and growth counts for more. */
HmmParams fireHmm();
HmmParams smokeHmm();

class Hmm {
 public:
  explicit Hmm(const HmmParams& p = HmmParams{}) : p_(p), real_(p.prior_real) {}
  /** Observation of a frame `dt_s` after the previous one. motion < 0 = unknown (feature ignored). */
  void observe(double dt_s, double conf, double motion, double growth_pct_s, bool growth_known);
  /** No detection on this frame: only the transition (evidence decays towards the prior). */
  void coast(double dt_s);
  double posterior() const { return real_; }
  void reset() { real_ = p_.prior_real; }

 private:
  void transition(double dt_s);
  HmmParams p_;
  double real_;  // P(REAL | evidence); P(SPURIOUS) = 1 - real_
};

}  // namespace fs::an
