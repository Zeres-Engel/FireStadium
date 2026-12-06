#pragma once
#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "fs/protocol.h"
#include "cluster/scheduler.h"

namespace fs {

struct WorkerView {
  std::string worker_id;
  int cameras;
  double gpu_util;
  int cameras_offline;
  double last_seen_s;
};

struct ClusterStatus {
  int cameras_total, cameras_assigned, cameras_unassigned;
  int workers, per_gpu_cap;
  int capacity_cameras, capacity_deficit;
  bool tolerates_one_worker_loss;
  uint64_t rebalances;
};

/**
 * Worker registry + coordination. Thread-safe. Time is passed in (ms, monotonic clock)
 * so it can be tested without really sleeping.
 */
class Cluster {
 public:
  Cluster(std::vector<std::string> cameras, int cap, int64_t timeout_ms, int64_t debounce_ms)
      : sched_(std::move(cameras), cap), timeout_ms_(timeout_ms), debounce_ms_(debounce_ms) {}

  struct HbResult {
    bool is_new = false;  // new worker => already marked as needing rebalance
    bool resend = false;  // worker reports a camera count that differs from the scheduler => resend assign
  };
  HbResult heartbeat(const HeartbeatMsg& hb, int64_t now_ms);

  /** Removes workers silent for longer than the timeout; returns the list of dead workers. */
  std::vector<std::string> reap(int64_t now_ms);

  /** If the rebalance is due (after debounce) run it; returns true if it ran. `changed` = workers that changed. */
  bool maybeRebalance(int64_t now_ms, std::vector<std::string>* changed);

  std::vector<std::string> assignmentOf(const std::string& worker) const;
  std::vector<WorkerView> workers(int64_t now_ms) const;
  std::vector<std::pair<std::string, std::string>> cameraOwners() const;  // (camera, worker|"")
  ClusterStatus status() const;

 private:
  void markDirty(int64_t now_ms) {
    if (dirty_since_ < 0) dirty_since_ = now_ms;
  }
  struct Info {
    int64_t last_seen_ms = 0;
    int cameras = 0, offline = 0;
    double gpu_util = 0;
  };
  mutable std::mutex m_;
  Scheduler sched_;
  std::map<std::string, Info> workers_;
  int64_t timeout_ms_, debounce_ms_;
  int64_t dirty_since_ = -1;
  uint64_t rebalances_ = 0;
};

}  // namespace fs
