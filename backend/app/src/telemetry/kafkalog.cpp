#include "telemetry/kafkalog.h"

namespace fs {

void KafkaLog::record(KafkaEvent e) {
  std::lock_guard<std::mutex> lk(m_);
  auto& t = topics_[e.topic + (e.direction == "produce" ? " (out)" : "")];
  ++t.count;
  t.partition = e.partition;
  t.offset = e.offset;
  t.ts_ms = e.ts_ms;
  events_.push_back(std::move(e));
  while (events_.size() > capacity_) events_.pop_front();
}

nlohmann::json KafkaLog::snapshot(size_t limit) const {
  std::lock_guard<std::mutex> lk(m_);
  nlohmann::json topics = nlohmann::json::array(), events = nlohmann::json::array();
  for (const auto& [name, t] : topics_)
    topics.push_back({{"name", name}, {"count", t.count}, {"lastPartition", t.partition}, {"lastOffset", t.offset}, {"lastTs", t.ts_ms}});
  for (auto it = events_.rbegin(); it != events_.rend() && events.size() < limit; ++it)
    events.push_back({{"ts", it->ts_ms}, {"direction", it->direction}, {"topic", it->topic}, {"partition", it->partition},
                      {"offset", it->offset}, {"key", it->key}, {"bytes", it->bytes}, {"summary", it->summary}});
  return {{"topics", topics}, {"events", events}};
}

}  // namespace fs
