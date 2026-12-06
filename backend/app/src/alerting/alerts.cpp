#include "alerting/alerts.h"

#include <chrono>

#include "fs/types.h"

namespace fs {

using nlohmann::json;

json alertToJson(const DetectionMsg& d, const std::string& state) {
  json j{{"id", d.id},
         {"cameraId", d.camera_id},
         {"type", d.type},
         {"severity", d.severity},
         {"confidence", d.confidence},
         {"detectedAt", d.detected_at},
         {"state", state},
         {"workerId", d.worker_id}};
  if (!d.evidence_key.empty()) {
    j["evidenceUrl"] = "/api/alerts/" + d.id + "/evidence";  // served by the API from object storage
    j["evidenceKey"] = d.evidence_key;
  }
  j["event"] = d.event;
  if (d.metrics.valid) {
    const auto& m = d.metrics;
    j["metrics"] = {{"trackId", m.track_id},           {"areaFrac", m.area_frac},   {"areaPx", m.area_px},
                    {"peakAreaFrac", m.peak_area_frac}, {"durationS", m.duration_s}, {"growthPctS", m.growth_pct_s},
                    {"spreadPxS", m.spread_px_s},       {"posterior", m.posterior},  {"motion", m.motion}};
  }
  if (d.has_box) j["box"] = {{"x", d.bx}, {"y", d.by}, {"w", d.bw}, {"h", d.bh}};
  if (d.kafka_offset >= 0) j["kafka"] = {{"topic", kTopicDetections}, {"partition", d.kafka_partition}, {"offset", d.kafka_offset}};
  return j;
}

// ----------------------------------------------------------------------- AlertStore

bool AlertStore::ingest(const DetectionMsg& d, int64_t now_ms, std::string* out_json) {
  std::lock_guard<std::mutex> lk(m_);
  ++received_;

  // is the latest alert of the SAME camera AND SAME type still open? (a different type is different information: flare after smoke must still be reported)
  for (auto it = items_.rbegin(); it != items_.rend(); ++it) {
    if (it->d.camera_id != d.camera_id || it->d.type != d.type) continue;
    if (it->state != "resolved") {
      bool escalated = severityRank(d.severity) > severityRank(it->d.severity);
      if (now_ms - it->t_ms < cooldown_ms_ && !escalated) {
        ++suppressed_;
        return false;
      }
    }
    break;  // only consider the latest alert of (camera, type)
  }

  items_.push_back(Rec{d, "unhandled", now_ms});
  while (items_.size() > max_items_) items_.pop_front();
  if (out_json) *out_json = alertToJson(d, "unhandled").dump();
  return true;
}

std::vector<json> AlertStore::list(size_t limit, bool active_only) const {
  std::lock_guard<std::mutex> lk(m_);
  std::vector<json> out;
  for (auto it = items_.rbegin(); it != items_.rend() && out.size() < limit; ++it) {
    if (active_only && it->state == "resolved") continue;
    out.push_back(alertToJson(it->d, it->state));
  }
  return out;
}

std::optional<json> AlertStore::setState(const std::string& id, const std::string& state) {
  std::lock_guard<std::mutex> lk(m_);
  for (auto& r : items_) {
    if (r.d.id == id) {
      r.state = state;
      return alertToJson(r.d, r.state);
    }
  }
  return std::nullopt;
}

std::optional<DetectionMsg> AlertStore::find(const std::string& id) const {
  std::lock_guard<std::mutex> lk(m_);
  for (const auto& r : items_)
    if (r.d.id == id) return r.d;
  return std::nullopt;
}

uint64_t AlertStore::received() const {
  std::lock_guard<std::mutex> lk(m_);
  return received_;
}
uint64_t AlertStore::suppressed() const {
  std::lock_guard<std::mutex> lk(m_);
  return suppressed_;
}

// ----------------------------------------------------------------------- Hub

bool Hub::Subscriber::wait(std::string* out, int timeout_ms) {
  std::unique_lock<std::mutex> lk(m);
  cv.wait_for(lk, std::chrono::milliseconds(timeout_ms), [this] { return closed || !q.empty(); });
  if (q.empty()) return false;
  *out = std::move(q.front());
  q.pop_front();
  return true;
}

std::shared_ptr<Hub::Subscriber> Hub::subscribe() {
  std::lock_guard<std::mutex> lk(m_);
  if (subs_.size() >= max_clients_) return nullptr;
  auto s = std::make_shared<Subscriber>();
  subs_.insert(s);
  return s;
}

void Hub::unsubscribe(const std::shared_ptr<Subscriber>& s) {
  std::lock_guard<std::mutex> lk(m_);
  subs_.erase(s);
}

void Hub::publish(const std::string& payload) {
  std::lock_guard<std::mutex> lk(m_);
  for (auto it = subs_.begin(); it != subs_.end();) {
    auto& s = *it;
    bool drop = false;
    {
      std::lock_guard<std::mutex> sl(s->m);
      if (s->q.size() >= max_queue_) {
        s->closed = true;  // client too slow -> disconnect, it will reconnect on its own
        drop = true;
      } else {
        s->q.push_back(payload);
      }
    }
    s->cv.notify_one();
    it = drop ? subs_.erase(it) : std::next(it);
  }
}

void Hub::closeAll() {
  std::lock_guard<std::mutex> lk(m_);
  for (auto& s : subs_) {
    {
      std::lock_guard<std::mutex> sl(s->m);
      s->closed = true;
    }
    s->cv.notify_all();
  }
  subs_.clear();
}

size_t Hub::clients() const {
  std::lock_guard<std::mutex> lk(m_);
  return subs_.size();
}

}  // namespace fs
