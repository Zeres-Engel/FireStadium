#include "an/hmm.h"

#include <algorithm>
#include <cmath>

namespace fs::an {

HmmParams fireHmm() { return HmmParams{}; }

HmmParams smokeHmm() {
  HmmParams p;
  p.stay_per_s = 0.93;  // smoke persists longer than a flame
  p.prior_real = 0.20;
  // smoke: a lamp or a grey wall looks like smoke too, but it does not drift and never expands
  const double conf[2][3] = {{0.30, 0.35, 0.35}, {0.15, 0.30, 0.55}};
  const double dyn[2][3] = {{0.75, 0.20, 0.05}, {0.15, 0.55, 0.30}};
  const double growth[2][3] = {{0.28, 0.64, 0.08}, {0.15, 0.40, 0.45}};
  for (int s = 0; s < 2; ++s)
    for (int k = 0; k < 3; ++k) {
      p.conf[s][k] = conf[s][k];
      p.dyn[s][k] = dyn[s][k];
      p.growth[s][k] = growth[s][k];
    }
  p.dyn_lo = 0.02;
  p.dyn_hi = 0.10;
  p.grow_lo = -3.0;
  p.grow_hi = 6.0;
  return p;
}

void Hmm::transition(double dt_s) {
  // per-frame stay probability from the per-second one: stay^dt (so 10 fps and 30 fps behave the same)
  const double stay = std::pow(p_.stay_per_s, std::max(0.0, dt_s));
  const double move = 1.0 - stay;
  real_ = real_ * stay + (1.0 - real_) * move;
}

namespace {
int bucket3(double v, double lo, double hi) { return v < lo ? 0 : (v < hi ? 1 : 2); }
}  // namespace

void Hmm::observe(double dt_s, double conf, double motion, double growth_pct_s, bool growth_known) {
  transition(dt_s);
  const int cb = bucket3(conf, 0.60, 0.80);
  double like_real = p_.conf[1][cb], like_spur = p_.conf[0][cb];
  if (motion >= 0) {
    const int db = bucket3(motion, p_.dyn_lo, p_.dyn_hi);
    like_real *= p_.dyn[1][db];
    like_spur *= p_.dyn[0][db];
  }
  if (growth_known) {
    const int gb = bucket3(growth_pct_s, p_.grow_lo, p_.grow_hi);
    like_real *= p_.growth[1][gb];
    like_spur *= p_.growth[0][gb];
  }
  const double num = real_ * like_real;
  const double den = num + (1.0 - real_) * like_spur;
  real_ = den > 0 ? num / den : real_;
  // keep away from 0/1 so a long run of evidence can still be overturned (and never produces NaN/inf)
  real_ = std::min(1.0 - 1e-9, std::max(1e-9, real_));
}

void Hmm::coast(double dt_s) { transition(dt_s); }

}  // namespace fs::an
