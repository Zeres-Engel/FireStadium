#include "fs/protocol.h"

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
    if (d.id.empty() || d.camera_id.empty() || !validAlertType(d.type) ||
        severityRank(d.severity) < 0 || d.confidence < 0 || d.confidence > 1)
      return std::nullopt;
    return d;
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
