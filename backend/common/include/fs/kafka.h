#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace fs {

/**
 * Producer (librdkafka): idempotent + acks=all => no loss, no duplicates from retries.
 * produce() does not block; delivery reports are handled on an internal poll thread. Thread-safe.
 * The broker not being ready at startup is fine: librdkafka reconnects on its own and keeps messages in the queue.
 */
class KafkaProducer {
 public:
  KafkaProducer(const std::string& brokers, const std::string& client_id);
  ~KafkaProducer();
  KafkaProducer(const KafkaProducer&) = delete;
  KafkaProducer& operator=(const KafkaProducer&) = delete;

  bool valid() const;
  /** tombstone=true: send a null value (removes the key from a compacted topic). false if the internal queue is full. */
  bool produce(const std::string& topic, const std::string& key, const std::string& value,
               bool tombstone = false);

  uint64_t delivered() const;
  uint64_t failed() const;      // message.timeout.ms expired and the broker still did not accept it
  uint64_t queueFull() const;   // rejected because the internal queue is full

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

struct KafkaMessage {
  std::string topic, key, value;
  bool has_value = false;  // false = tombstone
  int32_t partition = 0;
  int64_t offset = 0;
};

struct ConsumerOptions {
  std::string brokers;
  std::string group_id;
  std::string client_id;
  std::vector<std::string> topics;      // subscribe mode (consumer group)
  std::string offset_reset = "latest";  // earliest | latest, when the group has no offset yet
  bool commit = true;                   // commit offset SAU khi handler xong => at-least-once
  /** If non-empty: skip the group and manually assign partition 0 of the topic from the BEGINNING. Used for a compacted topic
   *  with 1 partition (fs.assignments) so the latest state can be re-read at startup. */
  std::string assign_topic;
};

class KafkaConsumer {
 public:
  using Handler = std::function<void(const KafkaMessage&)>;

  explicit KafkaConsumer(ConsumerOptions opts);
  ~KafkaConsumer();
  KafkaConsumer(const KafkaConsumer&) = delete;
  KafkaConsumer& operator=(const KafkaConsumer&) = delete;

  bool valid() const;
  /** Blocks until stop=true. The handler runs on the thread that calls run(). Transient errors are retried automatically. */
  void run(const std::atomic<bool>& stop, const Handler& handler);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace fs
