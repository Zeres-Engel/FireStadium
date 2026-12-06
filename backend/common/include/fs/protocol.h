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
//  fs.boxes           key=camera_id  per-frame bounding boxes for live view, retained 1 minute, lossy by design.
//                     Worker -> backend (relayed to SSE clients, never stored).
//  fs.assignments     key=worker_id  1 partition, COMPACTED. Backend -> worker.
//                     value = camera list; null value (tombstone) = worker has been considered dead.
constexpr const char* kTopicDetections = "fs.detections";
constexpr const char* kTopicDlq = "fs.detections.dlq";
constexpr const char* kTopicHeartbeats = "fs.heartbeats";
constexpr const char* kTopicAssignments = "fs.assignments";
constexpr const char* kTopicBoxes = "fs.boxes";

struct DetectionMsg {
  std::string id, camera_id, type, severity, detected_at, worker_id;
  double confidence = 0;
  std::string evidence_key;  // object key in object storage, empty = no evidence
  bool has_box = false;
  double bx = 0, by = 0, bw = 0, bh = 0;
  IncidentMetrics metrics;
  std::string event = "alert";
  // Not part of the wire format: filled by the consumer (API) from the Kafka message coordinates.
  int kafka_partition = -1;
  int64_t kafka_offset = -1;
};

/** One detected object on a frame; coordinates are normalised to 0..1 of the source frame (top-left origin). */
struct BoxItem {
  std::string type;  // fire | smoke | flare
  double conf = 0;
  double x = 0, y = 0, w = 0, h = 0;
};

struct BoxesMsg {
  std::string camera_id;
  int64_t ts_ms = 0;  // wall clock when the frame was processed
  std::vector<BoxItem> boxes;  // empty = "nothing detected now" (clears the overlay)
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
std::string makeBoxesJson(const BoxesMsg& m);
std::string makeAssignJson(const std::string& worker_id, const std::vector<std::string>& cameras);

/** nullopt if the JSON is malformed or a value is invalid (type/severity/confidence...). */
std::optional<DetectionMsg> parseDetection(const std::string& body);
std::optional<BoxesMsg> parseBoxes(const std::string& body);
std::optional<HeartbeatMsg> parseHeartbeat(const std::string& body);
std::optional<std::vector<std::string>> parseAssign(const std::string& body);

}  // namespace fs
