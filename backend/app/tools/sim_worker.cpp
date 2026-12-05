// fs_sim_worker — SIMULATED worker (no GPU) for trying out the control-plane: heartbeat, receive assign,
// emit random detections. Uses exactly the same Kafka client + protocol as the real core.
// For testing/load only; production uses backend/core (DeepStream).
#include <atomic>
#include <csignal>
#include <mutex>
#include <random>
#include <thread>

#include "fs/kafka.h"
#include "fs/protocol.h"
#include "fs/util.h"

using namespace fs;

static std::atomic<bool> g_stop{false};
static void onSignal(int) { g_stop = true; }

int main() {
  std::signal(SIGINT, onSignal);
  std::signal(SIGTERM, onSignal);

  char host[256] = {0};
  gethostname(host, sizeof host - 1);
  const std::string wid = envStr("WORKER_ID", host);
  const std::string brokers = envStr("KAFKA_BROKERS", "kafka:9092");
  const double events_per_min = envDouble("SIM_EVENTS_PER_MIN", 1);
  const int cap = envInt("CAMERAS_PER_GPU", 96);
  const double hb_s = envDouble("HEARTBEAT_INTERVAL", 5);

  KafkaProducer producer(brokers, "sim-" + wid);
  if (!producer.valid()) return 2;

  std::mutex m;
  std::vector<std::string> cameras;

  std::thread sub([&] {
    KafkaConsumer c(ConsumerOptions{.brokers = brokers,
                                    .group_id = "sim-" + wid,
                                    .client_id = "sim-" + wid,
                                    .topics = {},
                                    .offset_reset = "earliest",
                                    .commit = false,
                                    .assign_topic = kTopicAssignments});
    c.run(g_stop, [&](const KafkaMessage& msg) {
      if (msg.key != wid) return;
      std::vector<std::string> cams;
      if (msg.has_value) {
        auto a = parseAssign(msg.value);
        if (!a) return;
        cams = *a;
      }
      std::lock_guard<std::mutex> lk(m);
      cameras = std::move(cams);
      LOGI("[%s] assigned %zu cameras", wid.c_str(), cameras.size());
    });
  });

  std::mt19937 rng{std::random_device{}()};
  const char* sev[] = {"medium", "high", "high", "critical"};
  const double conf[] = {0.72, 0.84, 0.9, 0.97};
  int64_t next_hb = 0;
  LOGI("[%s] sim worker up (kafka=%s)", wid.c_str(), brokers.c_str());

  while (!g_stop) {
    std::this_thread::sleep_for(std::chrono::seconds(1));
    int64_t now = steadyMs();
    std::vector<std::string> snap;
    {
      std::lock_guard<std::mutex> lk(m);
      snap = cameras;
    }
    if (now >= next_hb) {
      // util estimated linearly from sizing: 96 cameras ~ 70%
      double util = 0.70 * static_cast<double>(snap.size()) / cap;
      producer.produce(kTopicHeartbeats, wid,
                       makeHeartbeatJson(wid, nowMs() / 1000.0, static_cast<int>(snap.size()), util, 0));
      next_hb = now + static_cast<int64_t>(hb_s * 1000);
    }
    if (!snap.empty() && std::uniform_real_distribution<>(0, 1)(rng) < events_per_min / 60.0) {
      Alert a;
      a.camera_id = snap[rng() % snap.size()];
      a.type = (rng() & 1) ? "fire" : "smoke";
      int k = static_cast<int>(rng() % 4);
      a.severity = sev[k];
      a.confidence = conf[k];
      a.ts_ms = nowMs();
      producer.produce(kTopicDetections, a.camera_id, makeDetectionJson(a, wid));
    }
  }
  sub.join();
  return 0;
}
