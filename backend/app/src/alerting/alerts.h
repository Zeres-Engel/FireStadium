#pragma once
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "fs/protocol.h"

namespace fs {

/** Alert in a form matching the frontend CameraAlert interface (types.ts). */
nlohmann::json alertToJson(const DetectionMsg& d, const std::string& state);

/**
 * In-memory alert store + spam suppression: the same (camera, type) within `cooldown_ms` is dropped,
 * unless the severity increases. Thread-safe.
 */
class AlertStore {
 public:
  AlertStore(int64_t cooldown_ms, size_t max_items = 5000)
      : cooldown_ms_(cooldown_ms), max_items_(max_items) {}

  /** true if the alert was accepted (with JSON for SSE broadcast); false if merged due to cooldown. */
  bool ingest(const DetectionMsg& d, int64_t now_ms, std::string* out_json);

  std::vector<nlohmann::json> list(size_t limit, bool active_only) const;  // newest first
  std::optional<nlohmann::json> setState(const std::string& id, const std::string& state);
  std::optional<DetectionMsg> find(const std::string& id) const;

  uint64_t received() const;
  uint64_t suppressed() const;

 private:
  struct Rec {
    DetectionMsg d;
    std::string state;
    int64_t t_ms;
  };
  mutable std::mutex m_;
  int64_t cooldown_ms_;
  size_t max_items_;
  std::deque<Rec> items_;
  std::map<std::string, std::pair<std::string, int64_t>> last_;  // camera -> (alert id, ...)
  uint64_t received_ = 0, suppressed_ = 0;
};

/** Broadcasts alerts to SSE clients. Each client has its own queue; a slow client is disconnected (it reconnects on its own). */
class Hub {
 public:
  struct Subscriber {
    std::mutex m;
    std::condition_variable cv;
    std::deque<std::string> q;
    bool closed = false;
    /** Waits for data; false on timeout. `closed` is checked separately. */
    bool wait(std::string* out, int timeout_ms);
  };

  explicit Hub(size_t max_clients = 64, size_t max_queue = 500)
      : max_clients_(max_clients), max_queue_(max_queue) {}

  std::shared_ptr<Subscriber> subscribe();  // nullptr if there are already enough clients
  void unsubscribe(const std::shared_ptr<Subscriber>& s);
  void publish(const std::string& payload);
  void closeAll();
  size_t clients() const;

 private:
  mutable std::mutex m_;
  std::set<std::shared_ptr<Subscriber>> subs_;
  size_t max_clients_, max_queue_;
};

}  // namespace fs
