#include "fs/kafka.h"

#include <librdkafka/rdkafkacpp.h>

#include <chrono>
#include <thread>

#include "fs/util.h"

namespace fs {

namespace {

void setConf(RdKafka::Conf& conf, const char* key, const std::string& val) {
  std::string err;
  if (conf.set(key, val, err) != RdKafka::Conf::CONF_OK)
    LOGW("[kafka] could not set %s=%s: %s", key, val.c_str(), err.c_str());
}

// Rate-limit repeated logs (e.g. broker not up yet)
bool shouldLog(std::atomic<int64_t>& last_ms, int64_t every_ms) {
  int64_t now = steadyMs();
  int64_t prev = last_ms.load();
  if (now - prev < every_ms) return false;
  return last_ms.compare_exchange_strong(prev, now);
}

}  // namespace

// ========================================================================= Producer

struct KafkaProducer::Impl : public RdKafka::DeliveryReportCb {
  std::unique_ptr<RdKafka::Producer> producer;
  std::thread poller;
  std::atomic<bool> stop{false};
  std::atomic<uint64_t> ok{0}, bad{0}, full{0};
  std::atomic<int64_t> last_log{0};

  void dr_cb(RdKafka::Message& m) override {
    if (m.err() == RdKafka::ERR_NO_ERROR) {
      ++ok;
    } else {
      ++bad;
      if (shouldLog(last_log, 5000))
        LOGE("[kafka] delivery failed topic=%s: %s", m.topic_name().c_str(), m.errstr().c_str());
    }
  }
};

KafkaProducer::KafkaProducer(const std::string& brokers, const std::string& client_id)
    : impl_(new Impl) {
  std::unique_ptr<RdKafka::Conf> conf(RdKafka::Conf::create(RdKafka::Conf::CONF_GLOBAL));
  std::string err;
  setConf(*conf, "bootstrap.servers", brokers);
  setConf(*conf, "client.id", client_id);
  setConf(*conf, "acks", "all");
  setConf(*conf, "enable.idempotence", "true");  // retries do not create duplicates, keep per-partition order
  setConf(*conf, "compression.type", "lz4");
  setConf(*conf, "linger.ms", "5");
  setConf(*conf, "queue.buffering.max.messages", "100000");
  setConf(*conf, "message.timeout.ms", "120000");
  setConf(*conf, "socket.keepalive.enable", "true");
  setConf(*conf, "reconnect.backoff.max.ms", "5000");
  if (conf->set("dr_cb", static_cast<RdKafka::DeliveryReportCb*>(impl_.get()), err) !=
      RdKafka::Conf::CONF_OK) {
    LOGE("[kafka] dr_cb: %s", err.c_str());
    return;
  }
  impl_->producer.reset(RdKafka::Producer::create(conf.get(), err));
  if (!impl_->producer) {
    LOGE("[kafka] could not create producer: %s", err.c_str());
    return;
  }
  impl_->poller = std::thread([this] {
    while (!impl_->stop) impl_->producer->poll(200);
  });
}

KafkaProducer::~KafkaProducer() {
  if (!impl_) return;
  if (impl_->producer) impl_->producer->flush(10000);  // flush remaining messages in the queue
  impl_->stop = true;
  if (impl_->poller.joinable()) impl_->poller.join();
  impl_->producer.reset();
}

bool KafkaProducer::valid() const { return impl_ && impl_->producer; }

bool KafkaProducer::produce(const std::string& topic, const std::string& key,
                            const std::string& value, bool tombstone) {
  if (!valid()) return false;
  RdKafka::ErrorCode ec = impl_->producer->produce(
      topic, RdKafka::Topic::PARTITION_UA, RdKafka::Producer::RK_MSG_COPY,
      tombstone ? nullptr : const_cast<char*>(value.data()), tombstone ? 0 : value.size(),
      key.data(), key.size(), 0, nullptr);
  if (ec == RdKafka::ERR_NO_ERROR) return true;
  if (ec == RdKafka::ERR__QUEUE_FULL) ++impl_->full;
  if (shouldLog(impl_->last_log, 5000))
    LOGE("[kafka] produce %s: %s", topic.c_str(), RdKafka::err2str(ec).c_str());
  return false;
}

uint64_t KafkaProducer::delivered() const { return impl_ ? impl_->ok.load() : 0; }
uint64_t KafkaProducer::failed() const { return impl_ ? impl_->bad.load() : 0; }
uint64_t KafkaProducer::queueFull() const { return impl_ ? impl_->full.load() : 0; }

// ========================================================================= Consumer

struct KafkaConsumer::Impl {
  ConsumerOptions opts;
  std::unique_ptr<RdKafka::KafkaConsumer> consumer;
  std::atomic<int64_t> last_log{0};
};

KafkaConsumer::KafkaConsumer(ConsumerOptions opts) : impl_(new Impl) {
  impl_->opts = std::move(opts);
  const ConsumerOptions& o = impl_->opts;

  std::unique_ptr<RdKafka::Conf> conf(RdKafka::Conf::create(RdKafka::Conf::CONF_GLOBAL));
  std::string err;
  setConf(*conf, "bootstrap.servers", o.brokers);
  setConf(*conf, "group.id", o.group_id);
  setConf(*conf, "client.id", o.client_id);
  setConf(*conf, "enable.auto.commit", "false");  // commit manually after processing is done
  setConf(*conf, "auto.offset.reset", o.offset_reset);
  setConf(*conf, "enable.partition.eof", "false");
  setConf(*conf, "session.timeout.ms", "30000");
  setConf(*conf, "socket.keepalive.enable", "true");
  setConf(*conf, "reconnect.backoff.max.ms", "5000");

  impl_->consumer.reset(RdKafka::KafkaConsumer::create(conf.get(), err));
  if (!impl_->consumer) {
    LOGE("[kafka] could not create consumer: %s", err.c_str());
    return;
  }

  RdKafka::ErrorCode ec;
  if (!o.assign_topic.empty()) {
    std::vector<RdKafka::TopicPartition*> tp{
        RdKafka::TopicPartition::create(o.assign_topic, 0, RdKafka::Topic::OFFSET_BEGINNING)};
    ec = impl_->consumer->assign(tp);
    for (auto* p : tp) delete p;
  } else {
    ec = impl_->consumer->subscribe(o.topics);
  }
  if (ec != RdKafka::ERR_NO_ERROR) {
    LOGE("[kafka] subscribe/assign error: %s", RdKafka::err2str(ec).c_str());
    impl_->consumer.reset();
  }
}

KafkaConsumer::~KafkaConsumer() {
  if (impl_ && impl_->consumer) impl_->consumer->close();
}

bool KafkaConsumer::valid() const { return impl_ && impl_->consumer; }

void KafkaConsumer::run(const std::atomic<bool>& stop, const Handler& handler) {
  if (!valid()) return;
  while (!stop) {
    std::unique_ptr<RdKafka::Message> m(impl_->consumer->consume(500));
    switch (m->err()) {
      case RdKafka::ERR_NO_ERROR: {
        KafkaMessage km;
        km.topic = m->topic_name();
        if (m->key()) km.key = *m->key();
        if (m->payload()) {
          km.value.assign(static_cast<const char*>(m->payload()), m->len());
          km.has_value = true;
        }
        km.partition = m->partition();
        km.offset = m->offset();
        try {
          handler(km);
        } catch (const std::exception& e) {
          LOGE("[kafka] handler threw exception (%s) at %s[%d]@%lld", e.what(), km.topic.c_str(),
               km.partition, static_cast<long long>(km.offset));
        }
        // commit after the handler: a crash midway => redelivered (at-least-once)
        if (impl_->opts.commit) impl_->consumer->commitAsync(m.get());
        break;
      }
      case RdKafka::ERR__TIMED_OUT:
      case RdKafka::ERR__PARTITION_EOF:
        break;
      default:
        if (shouldLog(impl_->last_log, 10000))
          LOGW("[kafka] consumer: %s", m->errstr().c_str());
        break;
    }
  }
}

}  // namespace fs
