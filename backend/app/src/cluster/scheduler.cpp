#include "cluster/scheduler.h"

#include <algorithm>

namespace fs {

int Scheduler::load(const std::string& worker) const {
  int n = 0;
  for (auto& kv : owner_)
    if (kv.second == worker) ++n;
  return n;
}

std::vector<std::string> Scheduler::assignedTo(const std::string& worker) const {
  std::vector<std::string> out;
  for (auto& kv : owner_)
    if (kv.second == worker) out.push_back(kv.first);
  return out;  // std::map is ordered by key => already sorted
}

std::vector<std::string> Scheduler::unassigned() const {
  std::vector<std::string> out;
  for (auto& c : cameras_)
    if (!owner_.count(c)) out.push_back(c);
  return out;
}

std::string Scheduler::ownerOf(const std::string& camera) const {
  auto it = owner_.find(camera);
  return it == owner_.end() ? "" : it->second;
}

std::set<std::string> Scheduler::rebalance(const std::set<std::string>& workers) {
  std::map<std::string, std::set<std::string>> before;
  for (auto& w : workers) {
    auto a = assignedTo(w);
    before[w] = std::set<std::string>(a.begin(), a.end());
  }

  // 1) remove cameras of dead workers
  for (auto it = owner_.begin(); it != owner_.end();)
    it = workers.count(it->second) ? std::next(it) : owner_.erase(it);
  if (workers.empty()) return {};

  // 2) any worker above the balance level sheds some
  const int n = static_cast<int>(cameras_.size());
  const int w = static_cast<int>(workers.size());
  const int target = std::min(cap_, (n + w - 1) / w);
  for (auto& wk : workers) {
    auto mine = assignedTo(wk);
    for (size_t i = static_cast<size_t>(target); i < mine.size(); ++i) owner_.erase(mine[i]);
  }

  // 3) unowned cameras -> the least-loaded worker still under the cap
  std::map<std::string, int> loads;
  for (auto& wk : workers) loads[wk] = load(wk);
  for (auto& cam : cameras_) {
    if (owner_.count(cam)) continue;
    auto best = std::min_element(loads.begin(), loads.end(),
                                 [](const auto& a, const auto& b) { return a.second < b.second; });
    if (best->second >= cap_) break;  // out of capacity
    owner_[cam] = best->first;
    ++best->second;
  }

  std::set<std::string> changed;
  for (auto& wk : workers) {
    auto a = assignedTo(wk);
    if (std::set<std::string>(a.begin(), a.end()) != before[wk]) changed.insert(wk);
  }
  return changed;
}

}  // namespace fs
