#pragma once
#include <optional>
#include <string>
#include <vector>

#include "fs/types.h"

namespace fs {

// ===== Kafka topics (declared by kafka-init in docker-compose.yml) =====
//  fs.detections      key=camera_id  12 partitions, retained 7 days. Worker -> backend.
//  fs.detections.dlq  key=camera_id  messages that cannot be parsed / are invalid.
//  fs.heartbeats      key=worker_id  retained 5 minutes. Worker -> backend.
//  fs.assignments     key=worker_id  1 partition, COMPACTED. Backend -> worker.
//                     value = camera list; null value (tombstone) = worker has been considered dead.
constexpr const char* kTopicDetections = "fs.detections";
constexpr const char* kTopicDlq = "fs.detections.dlq";
constexpr const char* kTopicHeartbeats = "fs.heartbeats";
constexpr const char* kTopicAssignments = "fs.assignments";

struct DetectionMsg {
  std::string id, camera_id, type, severity, detected_at, worker_id;
  double confidence = 0;
};

struct HeartbeatMsg {
  std::string worker_id;
  double ts = 0;
  int cameras = 0;          // number of cameras assigned (matches the scheduler)
  double gpu_util = 0;      // 0..1; -1 if the worker cannot read NVML
  int cameras_offline = 0;
};

std::string makeDetectionJson(const Alert& a, const std::string& worker_id);
std::string makeHeartbeatJson(const std::string& worker_id, double ts_s, int cameras,
                              double gpu_util, int cameras_offline);
std::string makeAssignJson(const std::string& worker_id, const std::vector<std::string>& cameras);

/** nullopt if the JSON is malformed or a value is invalid (type/severity/confidence...). */
std::optional<DetectionMsg> parseDetection(const std::string& body);
std::optional<HeartbeatMsg> parseHeartbeat(const std::string& body);
std::optional<std::vector<std::string>> parseAssign(const std::string& body);

}  // namespace fs
