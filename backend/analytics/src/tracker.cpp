#include "an/tracker.h"

#include <algorithm>
#include <cmath>

namespace fs::an {

namespace {
constexpr double kPi = 3.14159265358979323846;
}

TrackerParams fireParams() {
  TrackerParams p;
  p.cls = Cls::Fire;
  p.gate_mult = 1.2;
  p.min_iou = 0.05;
  p.q_pos = 0.40;   // flames jitter a lot
  p.r_meas = 0.010;
  p.size_alpha = 0.6;
  p.area_alpha = 0.5;
  p.max_miss_s = 0.5;
  p.min_hits = 3;
  p.hmm_tau = 0.90;
  p.min_accum_s = 1.0;
  p.growth_window_s = 2.0;
  p.merge_iou = 2.0;
  p.hmm = fireHmm();
  return p;
}

TrackerParams smokeParams() {
  TrackerParams p;
  p.cls = Cls::Smoke;
  p.gate_mult = 3.0;     // plumes are big and their boxes change a lot between frames
  p.min_iou = 0.02;
  p.q_pos = 0.05;        // slow, smooth motion
  p.r_meas = 0.030;      // smoke boxes are fuzzy
  p.prior_vy = -0.02;    // rises
  p.size_alpha = 0.3;
  p.area_alpha = 0.3;
  p.max_miss_s = 3.0;    // smoke is easily lost for a moment
  p.min_hits = 4;
  p.hmm_tau = 0.90;
  p.min_accum_s = 2.0;
  p.growth_window_s = 4.0;
  p.merge_iou = 0.6;
  p.hmm = smokeHmm();
  return p;
}

int severityRank(const std::string& s) {
  if (s == "low") return 0;
  if (s == "medium") return 1;
  if (s == "high") return 2;
  if (s == "critical") return 3;
  return -1;
}

std::string severityFor(const TrackMetrics& m) {
  if (m.cls == Cls::Fire) {
    if (m.area_frac >= 0.02) return "critical";
    if (m.growth_pct_s >= 40 && m.area_frac >= 0.004) return "critical";  // small but spreading fast
    if (m.duration_s >= 10 && m.area_frac >= 0.01) return "critical";      // persistent and sizeable
    return "high";
  }
  if (m.area_frac >= 0.10) return "high";
  if (m.growth_pct_s >= 25 && m.area_frac >= 0.01) return "high";
  return "medium";
}

// ------------------------------------------------------------------ Kalman

void Tracker::Kalman1D::predict(double dt, double q) {
  if (dt <= 0) return;
  x += v * dt;
  const double q2 = q * q;
  const double n00 = p00 + dt * (2 * p01 + dt * p11) + q2 * dt * dt * dt * dt / 4;
  const double n01 = p01 + dt * p11 + q2 * dt * dt * dt / 2;
  const double n11 = p11 + q2 * dt * dt;
  p00 = n00;
  p01 = n01;
  p11 = n11;
}

void Tracker::Kalman1D::update(double z, double r) {
  const double s = p00 + r * r;
  const double k0 = p00 / s, k1 = p01 / s;
  const double y = z - x;
  x += k0 * y;
  v += k1 * y;
  const double o00 = p00, o01 = p01;
  p00 = o00 - k0 * o00;
  p01 = o01 - k0 * o01;
  p11 = p11 - k1 * o01;
}

// ------------------------------------------------------------------ track helpers

TrackMetrics Tracker::metricsOf(const Track& t) const {
  TrackMetrics m;
  m.id = t.id;
  m.cls = p_.cls;
  m.first_ms = t.first_ms;
  m.last_ms = t.last_ms;
  m.duration_s = (t.last_ms - t.first_ms) / 1000.0;
  m.accum_s = t.accum_s;
  m.hits = t.hits;
  m.conf = t.conf;
  m.box = t.box;
  m.area_px = std::exp(t.ln_area);
  m.area_frac = m.area_px / (double(w_) * double(h_));
  m.peak_area_frac = std::max(t.peak_frac, m.area_frac);
  m.growth_pct_s = t.growth_pct_s;
  m.spread_px_s = t.spread_px_s;
  m.motion = t.motion;
  m.posterior = t.hmm.posterior();
  m.confirmed = t.hits >= p_.min_hits;
  return m;
}

// Least-squares slope of ln(area) and of the equivalent radius over the growth window.
void Tracker::refit(Track& t) const {
  const size_t n = t.hist.size();
  t.growth_pct_s = 0;
  t.spread_px_s = 0;
  if (n < 4) return;
  const double span = t.hist.back().first - t.hist.front().first;
  if (span < 0.5 * p_.growth_window_s) return;  // not enough time covered for a trustworthy slope
  double st = 0, sl = 0, sr = 0;
  for (auto& [ts, a] : t.hist) {
    st += ts;
    sl += std::log(std::max(a, 1.0));
    sr += std::sqrt(std::max(a, 1.0) / kPi);
  }
  const double mt = st / n, ml = sl / n, mr = sr / n;
  double vt = 0, cl = 0, cr = 0;
  for (auto& [ts, a] : t.hist) {
    const double dt = ts - mt;
    vt += dt * dt;
    cl += dt * (std::log(std::max(a, 1.0)) - ml);
    cr += dt * (std::sqrt(std::max(a, 1.0) / kPi) - mr);
  }
  if (vt <= 0) return;
  const double b = cl / vt;
  t.growth_pct_s = std::min(1000.0, std::max(-90.0, (std::exp(b) - 1.0) * 100.0));
  t.spread_px_s = cr / vt;
}

std::vector<TrackMetrics> Tracker::tracks() const {
  std::vector<TrackMetrics> out;
  for (const auto& t : tracks_) out.push_back(metricsOf(t));
  return out;
}

// ------------------------------------------------------------------ step

std::vector<TrackEvent> Tracker::step(int64_t ts_ms, int width, int height, const std::vector<Detection>& dets) {
  std::vector<TrackEvent> events;
  w_ = std::max(1, width);
  h_ = std::max(1, height);
  const double frame_px = double(w_) * double(h_);
  double dt = prev_ms_ < 0 ? 0.0 : std::min(1.0, std::max(0.0, (ts_ms - prev_ms_) / 1000.0));
  prev_ms_ = ts_ms;

  for (auto& t : tracks_) {
    t.kx.predict(dt, p_.q_pos);
    t.ky.predict(dt, p_.q_pos);
  }

  // ---- association: greedy by cost, gated by overlap or centroid distance ----
  struct Cand { double cost; size_t ti, di; };
  std::vector<Cand> cands;
  for (size_t ti = 0; ti < tracks_.size(); ++ti) {
    const Track& t = tracks_[ti];
    Box pred = t.box;
    pred.x = t.kx.x - t.box.w / 2;
    pred.y = t.ky.x - t.box.h / 2;
    const double gate = p_.gate_mult * std::max(t.box.w * w_, t.box.h * h_);
    for (size_t di = 0; di < dets.size(); ++di) {
      const double ov = iou(pred, dets[di].box);
      const double dx = (dets[di].box.cx() - pred.cx()) * w_, dy = (dets[di].box.cy() - pred.cy()) * h_;
      const double dist = std::sqrt(dx * dx + dy * dy);
      if (ov < p_.min_iou && dist > gate) continue;
      cands.push_back({(1.0 - ov) + 0.5 * dist / std::max(gate, 1.0), ti, di});
    }
  }
  std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.cost < b.cost; });
  std::vector<int> det_of(tracks_.size(), -1);
  std::vector<char> det_used(dets.size(), 0);
  for (const auto& c : cands) {
    if (det_of[c.ti] >= 0 || det_used[c.di]) continue;
    det_of[c.ti] = int(c.di);
    det_used[c.di] = 1;
  }

  // ---- update matched / coast unmatched ----
  for (size_t ti = 0; ti < tracks_.size(); ++ti) {
    Track& t = tracks_[ti];
    if (det_of[ti] < 0) {
      t.hmm.coast(dt);
      continue;
    }
    const Detection& d = dets[size_t(det_of[ti])];
    t.kx.update(d.box.cx(), p_.r_meas);
    t.ky.update(d.box.cy(), p_.r_meas);
    t.box.w = (1 - p_.size_alpha) * t.box.w + p_.size_alpha * d.box.w;
    t.box.h = (1 - p_.size_alpha) * t.box.h + p_.size_alpha * d.box.h;
    t.box.x = t.kx.x - t.box.w / 2;
    t.box.y = t.ky.x - t.box.h / 2;
    t.conf = 0.5 * t.conf + 0.5 * d.conf;
    if (d.motion >= 0) t.motion = t.motion < 0 ? d.motion : 0.5 * t.motion + 0.5 * d.motion;
    const double meas_px = d.mask_px >= 0 ? d.mask_px : d.box.area() * frame_px;
    t.ln_area = (1 - p_.area_alpha) * t.ln_area + p_.area_alpha * std::log(std::max(meas_px, 1.0));
    const double ts_s = ts_ms / 1000.0;
    t.hist.emplace_back(ts_s, std::exp(t.ln_area));
    while (!t.hist.empty() && ts_s - t.hist.front().first > p_.growth_window_s) t.hist.pop_front();
    refit(t);
    t.peak_frac = std::max(t.peak_frac, std::exp(t.ln_area) / frame_px);
    t.hits += 1;
    t.accum_s += std::min(dt, 0.5);
    t.last_ms = ts_ms;
    t.hmm.observe(dt, d.conf, d.motion, t.growth_pct_s, t.hist.size() >= 4);
  }

  // ---- retire tracks that have been silent too long ----
  for (size_t i = 0; i < tracks_.size();) {
    if ((ts_ms - tracks_[i].last_ms) / 1000.0 > p_.max_miss_s) {
      if (tracks_[i].alerted) events.push_back({TrackEvent::Ended, metricsOf(tracks_[i]), ""});
      tracks_.erase(tracks_.begin() + long(i));
    } else {
      ++i;
    }
  }

  // ---- new tracks from unmatched detections ----
  for (size_t di = 0; di < dets.size(); ++di) {
    if (det_used[di]) continue;
    const Detection& d = dets[di];
    Track t;
    t.id = next_id_++;
    t.kx.x = d.box.cx();
    t.ky.x = d.box.cy();
    t.ky.v = p_.prior_vy;
    t.kx.p00 = t.ky.p00 = p_.r_meas * p_.r_meas;
    t.kx.p11 = t.ky.p11 = 0.05;
    t.box = d.box;
    t.conf = d.conf;
    t.motion = d.motion;
    const double meas_px = d.mask_px >= 0 ? d.mask_px : d.box.area() * frame_px;
    t.ln_area = std::log(std::max(meas_px, 1.0));
    t.hist.emplace_back(ts_ms / 1000.0, std::exp(t.ln_area));
    t.peak_frac = std::exp(t.ln_area) / frame_px;
    t.first_ms = t.last_ms = ts_ms;
    t.hits = 1;
    t.hmm = Hmm(p_.hmm);
    t.hmm.observe(0.0, d.conf, d.motion, 0.0, false);
    tracks_.push_back(std::move(t));
  }

  // ---- merge fragments (smoke): the older track absorbs the younger one it overlaps ----
  if (p_.merge_iou <= 1.0) {
    for (size_t i = 0; i < tracks_.size(); ++i) {
      for (size_t j = i + 1; j < tracks_.size();) {
        if (iou(tracks_[i].box, tracks_[j].box) <= p_.merge_iou) {
          ++j;
          continue;
        }
        if (tracks_[j].first_ms < tracks_[i].first_ms) std::swap(tracks_[i], tracks_[j]);
        Track& keep = tracks_[i];
        const Track& drop = tracks_[j];
        keep.alerted = keep.alerted || drop.alerted;
        keep.alert_rank = std::max(keep.alert_rank, drop.alert_rank);
        if (drop.hmm.posterior() > keep.hmm.posterior()) keep.hmm = drop.hmm;
        tracks_.erase(tracks_.begin() + long(j));
      }
    }
  }

  // ---- alerts: evidence accumulated (HMM posterior + seconds of evidence), then escalations ----
  for (auto& t : tracks_) {
    if (t.hits < p_.min_hits || t.last_ms != ts_ms) continue;
    const TrackMetrics m = metricsOf(t);
    const std::string sev = severityFor(m);
    const int rank = severityRank(sev);
    if (!t.alerted) {
      if (m.posterior >= p_.hmm_tau && m.accum_s >= p_.min_accum_s) {
        t.alerted = true;
        t.alert_rank = rank;
        events.push_back({TrackEvent::Alert, m, sev});
      }
    } else if (rank > t.alert_rank) {
      t.alert_rank = rank;
      events.push_back({TrackEvent::Escalation, m, sev});
    }
  }
  return events;
}

std::vector<TrackEvent> Analyzer::step(int64_t ts_ms, int width, int height, const std::vector<Detection>& fire,
                                       const std::vector<Detection>& smoke) {
  auto ev = fire_.step(ts_ms, width, height, fire);
  auto ev2 = smoke_.step(ts_ms, width, height, smoke);
  ev.insert(ev.end(), ev2.begin(), ev2.end());
  return ev;
}

}  // namespace fs::an
