#pragma once
// Ring buffer of the Kafka messages the API has consumed/produced, so the dashboard can SHOW the event flow
// (topic, partition, offset, key) next to the alerts. Thread-safe; bounded.
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <string>

#include <nlohmann/json.hpp>

namespace fs {

struct KafkaEvent {
  int64_t ts_ms = 0;       // wall clock when the API handled it
  std::string direction;   // "consume" | "produce"
  std::string topic;
  int partition = -1;
  int64_t offset = -1;     // -1 when unknown (produced messages: delivery offset is not tracked)
  std::string key;
  size_t bytes = 0;
  std::string summary;     // short human-readable description
};

class KafkaLog {
 public:
  explicit KafkaLog(size_t capacity = 300) : capacity_(capacity) {}
  void record(KafkaEvent e);
  /** {"topics":[{name,count,lastPartition,lastOffset,lastTs}], "events":[newest first, at most `limit`]} */
  nlohmann::json snapshot(size_t limit) const;

 private:
  struct TopicStat {
    uint64_t count = 0;
    int partition = -1;
    int64_t offset = -1, ts_ms = 0;
  };
  mutable std::mutex m_;
  size_t capacity_;
  std::deque<KafkaEvent> events_;
  std::map<std::string, TopicStat> topics_;
};

}  // namespace fs
