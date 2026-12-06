#include "fs/protocol.h"

#include <cmath>
#include <nlohmann/json.hpp>

#include "fs/util.h"

namespace fs {

using nlohmann::json;

std::string makeDetectionJson(const Alert& a, const std::string& worker_id) {
  json j;
  j["id"] = "al-" + randomHex(12);
  j["camera_id"] = a.camera_id;
  j["type"] = a.type;
  j["severity"] = a.severity;
  j["confidence"] = a.confidence;
  j["detected_at"] = isoUtc(a.ts_ms);
  j["worker_id"] = worker_id;
  if (!a.evidence_key.empty()) j["evidence_key"] = a.evidence_key;
  if (a.has_box) j["box"] = {{"x", a.bx}, {"y", a.by}, {"w", a.bw}, {"h", a.bh}};
  j["event"] = a.event;
  if (a.metrics.valid) {
    const auto& m = a.metrics;
    auto r = [](double v) { return std::round(v * 10000.0) / 10000.0; };
    j["metrics"] = {{"track_id", m.track_id},         {"area_frac", r(m.area_frac)},         {"area_px", std::round(m.area_px)},
                    {"peak_area_frac", r(m.peak_area_frac)}, {"duration_s", r(m.duration_s)}, {"growth_pct_s", r(m.growth_pct_s)},
                    {"spread_px_s", r(m.spread_px_s)},       {"posterior", r(m.posterior)},   {"motion", r(m.motion)}};
  }
  return j.dump();
}

std::string makeHeartbeatJson(const std::string& worker_id, double ts_s, int cameras,
                              double gpu_util, int cameras_offline) {
  json j;
  j["worker_id"] = worker_id;
  j["ts"] = ts_s;
  j["cameras"] = cameras;
  j["gpu_util"] = gpu_util;
  j["cameras_offline"] = cameras_offline;
  return j.dump();
}

namespace {
double round4(double v) { return std::round(v * 10000.0) / 10000.0; }  // keeps the JSON compact (it is sent ~5x/s/camera)
}  // namespace

std::string makeBoxesJson(const BoxesMsg& m) {
  json j;
  j["camera_id"] = m.camera_id;
  j["ts"] = m.ts_ms;
  json arr = json::array();
  for (const auto& b : m.boxes)
    arr.push_back({{"t", b.type}, {"c", round4(b.conf)}, {"x", round4(b.x)}, {"y", round4(b.y)},
                   {"w", round4(b.w)}, {"h", round4(b.h)}});
  j["boxes"] = std::move(arr);
  return j.dump();
}

std::string makeAssignJson(const std::string& worker_id, const std::vector<std::string>& cameras) {
  json j;
  j["worker_id"] = worker_id;
  j["cameras"] = cameras;
  return j.dump();
}

std::optional<DetectionMsg> parseDetection(const std::string& body) {
  try {
    auto j = json::parse(body);
    DetectionMsg d;
    d.id = j.at("id").get<std::string>();
    d.camera_id = j.at("camera_id").get<std::string>();
    d.type = j.at("type").get<std::string>();
    d.severity = j.at("severity").get<std::string>();
    d.confidence = j.at("confidence").get<double>();
    d.detected_at = j.at("detected_at").get<std::string>();
    d.worker_id = j.value("worker_id", std::string());
    d.evidence_key = j.value("evidence_key", std::string());
    if (j.contains("box") && j["box"].is_object()) {
      const auto& b = j["box"];
      d.bx = b.at("x").get<double>();
      d.by = b.at("y").get<double>();
      d.bw = b.at("w").get<double>();
      d.bh = b.at("h").get<double>();
      d.has_box = d.bx >= 0 && d.by >= 0 && d.bw > 0 && d.bh > 0 && d.bx + d.bw <= 1.0001 && d.by + d.bh <= 1.0001;
    }
    d.event = j.value("event", std::string("alert"));
    if (j.contains("metrics") && j["metrics"].is_object()) {
      const auto& m = j["metrics"];
      d.metrics.valid = true;
      d.metrics.track_id = m.value("track_id", 0);
      d.metrics.area_frac = m.value("area_frac", 0.0);
      d.metrics.area_px = m.value("area_px", 0.0);
      d.metrics.peak_area_frac = m.value("peak_area_frac", 0.0);
      d.metrics.duration_s = m.value("duration_s", 0.0);
      d.metrics.growth_pct_s = m.value("growth_pct_s", 0.0);
      d.metrics.spread_px_s = m.value("spread_px_s", 0.0);
      d.metrics.posterior = m.value("posterior", 0.0);
      d.metrics.motion = m.value("motion", -1.0);
    }
    if (d.id.empty() || d.camera_id.empty() || !validAlertType(d.type) ||
        severityRank(d.severity) < 0 || d.confidence < 0 || d.confidence > 1)
      return std::nullopt;
    return d;
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

std::optional<BoxesMsg> parseBoxes(const std::string& body) {
  try {
    auto j = json::parse(body);
    BoxesMsg m;
    m.camera_id = j.at("camera_id").get<std::string>();
    m.ts_ms = j.at("ts").get<int64_t>();
    if (m.camera_id.empty()) return std::nullopt;
    for (auto& e : j.at("boxes")) {
      BoxItem b;
      b.type = e.at("t").get<std::string>();
      b.conf = e.at("c").get<double>();
      b.x = e.at("x").get<double>();
      b.y = e.at("y").get<double>();
      b.w = e.at("w").get<double>();
      b.h = e.at("h").get<double>();
      if (!validAlertType(b.type) || b.conf < 0 || b.conf > 1 || b.x < 0 || b.y < 0 || b.w <= 0 || b.h <= 0 ||
          b.x + b.w > 1.0001 || b.y + b.h > 1.0001)
        return std::nullopt;
      m.boxes.push_back(std::move(b));
    }
    return m;
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

std::optional<HeartbeatMsg> parseHeartbeat(const std::string& body) {
  try {
    auto j = json::parse(body);
    HeartbeatMsg h;
    h.worker_id = j.at("worker_id").get<std::string>();
    if (h.worker_id.empty()) return std::nullopt;
    h.ts = j.value("ts", 0.0);
    h.cameras = j.value("cameras", 0);
    h.gpu_util = j.value("gpu_util", 0.0);
    h.cameras_offline = j.value("cameras_offline", 0);
    return h;
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

std::optional<std::vector<std::string>> parseAssign(const std::string& body) {
  try {
    auto j = json::parse(body);
    if (!j.contains("cameras") || !j["cameras"].is_array()) return std::nullopt;
    std::vector<std::string> cams;
    for (auto& c : j["cameras"]) cams.push_back(c.get<std::string>());
    return cams;
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

}  // namespace fs
