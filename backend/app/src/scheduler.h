#pragma once
#include <map>
#include <set>
#include <string>
#include <vector>

namespace fs {

/**
 * Distributes cameras across workers (each worker = 1 L4 card).
 *  - Hard cap `cap` cameras/worker (96 = level verified stable at ~70% util).
 *  - Sticky: only move cameras when needed (worker died / new worker joined) to avoid pointlessly dropping RTSP.
 *  - Insufficient capacity (workers*cap < total cameras): surplus cameras stay unassigned, do NOT overfill beyond the cap.
 * Not thread-safe: Cluster holds the lock.
 */
class Scheduler {
 public:
  Scheduler(std::vector<std::string> cameras, int cap) : cameras_(std::move(cameras)), cap_(cap) {}

  int cap() const { return cap_; }
  const std::vector<std::string>& cameras() const { return cameras_; }
  int load(const std::string& worker) const;
  std::vector<std::string> assignedTo(const std::string& worker) const;  // sorted
  std::vector<std::string> unassigned() const;
  std::string ownerOf(const std::string& camera) const;  // "" if not yet assigned

  /** Rebalances for the current set of workers. Returns the workers whose camera list changed. */
  std::set<std::string> rebalance(const std::set<std::string>& workers);

 private:
  std::vector<std::string> cameras_;
  int cap_;
  std::map<std::string, std::string> owner_;  // camera -> worker
};

}  // namespace fs
