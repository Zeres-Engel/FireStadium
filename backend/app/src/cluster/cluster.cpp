#include "cluster/cluster.h"

#include <algorithm>

namespace fs {

Cluster::HbResult Cluster::heartbeat(const HeartbeatMsg& hb, int64_t now_ms) {
  std::lock_guard<std::mutex> lk(m_);
  HbResult r;
  r.is_new = !workers_.count(hb.worker_id);
  Info& i = workers_[hb.worker_id];
  i.last_seen_ms = now_ms;
  i.cameras = hb.cameras;
  i.offline = hb.cameras_offline;
  i.gpu_util = hb.gpu_util;
  if (r.is_new) {
    markDirty(now_ms);
  } else if (hb.cameras != sched_.load(hb.worker_id)) {
    // worker restarted / has not received its assignment => resend
    r.resend = true;
  }
  return r;
}

std::vector<std::string> Cluster::reap(int64_t now_ms) {
  std::lock_guard<std::mutex> lk(m_);
  std::vector<std::string> dead;
  for (auto it = workers_.begin(); it != workers_.end();) {
    if (now_ms - it->second.last_seen_ms > timeout_ms_) {
      dead.push_back(it->first);
      it = workers_.erase(it);
    } else {
      ++it;
    }
  }
  if (!dead.empty()) markDirty(now_ms);
  return dead;
}

bool Cluster::maybeRebalance(int64_t now_ms, std::vector<std::string>* changed) {
  std::lock_guard<std::mutex> lk(m_);
  if (dirty_since_ < 0 || now_ms - dirty_since_ < debounce_ms_) return false;
  dirty_since_ = -1;
  std::set<std::string> ws;
  for (auto& kv : workers_) ws.insert(kv.first);
  auto ch = sched_.rebalance(ws);
  ++rebalances_;
  if (changed) changed->assign(ch.begin(), ch.end());
  return true;
}

std::vector<std::string> Cluster::assignmentOf(const std::string& worker) const {
  std::lock_guard<std::mutex> lk(m_);
  return sched_.assignedTo(worker);
}

std::vector<WorkerView> Cluster::workers(int64_t now_ms) const {
  std::lock_guard<std::mutex> lk(m_);
  std::vector<WorkerView> out;
  for (auto& kv : workers_)
    out.push_back({kv.first, sched_.load(kv.first), kv.second.gpu_util, kv.second.offline,
                   (now_ms - kv.second.last_seen_ms) / 1000.0});
  return out;
}

std::vector<std::pair<std::string, std::string>> Cluster::cameraOwners() const {
  std::lock_guard<std::mutex> lk(m_);
  std::vector<std::pair<std::string, std::string>> out;
  for (auto& c : sched_.cameras()) out.emplace_back(c, sched_.ownerOf(c));
  return out;
}

ClusterStatus Cluster::status() const {
  std::lock_guard<std::mutex> lk(m_);
  ClusterStatus s{};
  const int total = static_cast<int>(sched_.cameras().size());
  const int n = static_cast<int>(workers_.size());
  s.cameras_total = total;
  s.cameras_unassigned = static_cast<int>(sched_.unassigned().size());
  s.cameras_assigned = total - s.cameras_unassigned;
  s.workers = n;
  s.per_gpu_cap = sched_.cap();
  s.capacity_cameras = n * sched_.cap();
  s.capacity_deficit = std::max(0, total - s.capacity_cameras);
  // if 1 worker is lost, does the rest have enough room for all cameras?
  s.tolerates_one_worker_loss = n > 0 && (n - 1) * sched_.cap() >= total;
  s.rebalances = rebalances_;
  return s;
}

}  // namespace fs
