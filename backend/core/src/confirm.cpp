#include "core/confirm.h"

#include <algorithm>

namespace fs {


std::string Confirmer::severityFor(const std::string& type, double conf, double area) {
  int rank = conf >= 0.95 ? 3 : conf >= 0.85 ? 2 : 1;
  if (area >= 0.10 && rank < 3) ++rank;     // large fire/smoke in the frame -> more severe
  if (type != "fire") rank = std::min(rank, 2);  // smoke/flares at most "high"; "critical" is reserved for fire
  return rank >= 3 ? "critical" : rank == 2 ? "high" : "medium";
}

std::optional<Alert> Confirmer::feed(const RawDetection& d) {
  std::lock_guard<std::mutex> lk(m_);
  State& st = states_[d.camera_id + "|" + d.type];

  st.hits.emplace_back(d.ts_ms, d.confidence);
  while (!st.hits.empty() && d.ts_ms - st.hits.front().first > window_ms_) st.hits.pop_front();
  if (static_cast<int>(st.hits.size()) < hits_) return std::nullopt;

  float best = 0;
  for (auto& h : st.hits) best = std::max(best, h.second);
  std::string sev = severityFor(d.type, best, d.area_ratio);
  int rank = severityRank(sev);

  bool cooled = d.ts_ms - st.last_alert_ms >= cooldown_ms_;
  if (!cooled && rank <= st.last_rank) return std::nullopt;

  st.last_alert_ms = d.ts_ms;
  st.last_rank = rank;
  st.hits.clear();  // must accumulate enough new hits for the next report

  Alert a;
  a.camera_id = d.camera_id;
  a.type = d.type;
  a.severity = sev;
  a.confidence = best;
  a.ts_ms = d.ts_ms;
  return a;
}

void Confirmer::forget(const std::string& camera_id) {
  std::lock_guard<std::mutex> lk(m_);
  for (auto it = states_.begin(); it != states_.end();) {
    if (it->first.compare(0, camera_id.size() + 1, camera_id + "|") == 0) it = states_.erase(it);
    else ++it;
  }
}

}  // namespace fs
