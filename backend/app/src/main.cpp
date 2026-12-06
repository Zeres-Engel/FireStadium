// fs_api — control-plane: consumes detection + heartbeat from Kafka, coordinates cameras across workers
// (publishes fs.assignments), and serves the HTTP API + SSE for the frontend.
#include <httplib.h>

#include <atomic>
#include <csignal>
#include <set>
#include <sstream>
#include <thread>

#include "alerting/alerts.h"
#include "cluster/cluster.h"
#include "telemetry/kafkalog.h"
#include "http/routes.h"
#include "storage/s3.h"
#include "fs/kafka.h"
#include "fs/protocol.h"
#include "fs/util.h"

using namespace fs;
using nlohmann::json;

static std::atomic<bool> g_stop{false};
static void onSignal(int) { g_stop = true; }

namespace {

int64_t envMs(const char* name, double def_seconds) {
  return static_cast<int64_t>(envDouble(name, def_seconds) * 1000);
}

std::vector<std::string> cameraIds(int total) {
  std::vector<std::string> ids;
  char buf[32];
  for (int i = 1; i <= total; ++i) {
    std::snprintf(buf, sizeof buf, "cam-%03d", i);
    ids.emplace_back(buf);
  }
  return ids;
}

}  // namespace

int main(int argc, char** argv) {
  // Healthcheck mode for Docker (the runtime image has no curl): `fs_api --health`
  // Exits 0 if the API in the same container is returning {"ok":true}.
  if (argc > 1 && std::string(argv[1]) == "--health") {
    httplib::Client cli("127.0.0.1", envInt("PORT", 8000));
    cli.set_connection_timeout(2);
    cli.set_read_timeout(2);
    auto res = cli.Get("/api/health");
    return (res && res->status == 200 && res->body.find("\"ok\":true") != std::string::npos) ? 0 : 1;
  }

  std::signal(SIGINT, onSignal);
  std::signal(SIGTERM, onSignal);

  const std::string brokers = envStr("KAFKA_BROKERS", "kafka:9092");
  const int total = envInt("TOTAL_CAMERAS", 966);
  // 1 L4 card runs stably at 96 cameras @ ~70% util => hard cap
  const int per_gpu = envInt("CAMERAS_PER_GPU", 96);
  const int port = envInt("PORT", 8000);
  const int min_workers = (total + per_gpu - 1) / per_gpu;
  // losing 1 card still leaves enough room: (W-1)*cap >= total  =>  W = ceil(total/cap) + 1
  const int recommended = min_workers + 1;

  Cluster cluster(cameraIds(total), per_gpu, envMs("WORKER_TIMEOUT", 15), envMs("REBALANCE_DEBOUNCE", 2));
  AlertStore alerts(envMs("ALERT_COOLDOWN", 30));
  Hub hub(static_cast<size_t>(envInt("MAX_SSE_CLIENTS", 64)));
  // live-view boxes: separate hub (high rate, no history); payload = "<camera_id>	<json>" so clients can filter cheaply
  Hub box_hub(static_cast<size_t>(envInt("MAX_SSE_CLIENTS", 64)), /*max_queue=*/400);

  KafkaLog klog;                          // what the dashboard's Kafka view shows
  S3Client s3(s3ConfigFromEnv());         // evidence snapshots live in object storage (MinIO), read through this API
  if (!s3.valid()) LOGW("S3_ACCESS_KEY/S3_SECRET_KEY not set: alert evidence cannot be served");
  std::thread bucket_thr([&] {
    for (int i = 0; i < 120 && !g_stop && s3.valid(); ++i) {
      std::string err;
      if (s3.ensureBucket(&err)) {
        LOGI("object storage ready: bucket '%s' at %s:%d", s3.config().bucket.c_str(), s3.config().host.c_str(), s3.config().port);
        return;
      }
      if (i % 10 == 0) LOGW("object storage not ready yet: %s", err.c_str());
      std::this_thread::sleep_for(std::chrono::seconds(2));
    }
  });
  KafkaProducer producer(brokers, "fs-api");
  if (!producer.valid()) return 2;
  LOGI("fs_api: %d cameras, cap %d/card, minimum %d cards (recommended %d for N+1), kafka=%s", total,
       per_gpu, min_workers, recommended, brokers.c_str());

  auto sendAssign = [&](const std::string& worker) {
    const std::string body = makeAssignJson(worker, cluster.assignmentOf(worker));
    producer.produce(kTopicAssignments, worker, body);
    klog.record({nowMs(), "produce", kTopicAssignments, 0, -1, worker, body.size(),
                 "assign " + std::to_string(cluster.assignmentOf(worker).size()) + " cameras -> " + worker});
  };

  // ---------- consumer: detection (at-least-once, commit after processing) ----------
  std::thread alert_thr([&] {
    KafkaConsumer c(ConsumerOptions{.brokers = brokers,
                                    .group_id = "fs-api-alerts",
                                    .client_id = "fs-api-alerts",
                                    .topics = {kTopicDetections},
                                    .offset_reset = "latest",
                                    .commit = true,
                                    .assign_topic = ""});
    c.run(g_stop, [&](const KafkaMessage& m) {
      if (!m.has_value) return;
      auto d = parseDetection(m.value);
      if (!d) {
        LOGW("invalid detection @%s[%d]:%lld -> %s", m.topic.c_str(), m.partition,
             static_cast<long long>(m.offset), kTopicDlq);
        producer.produce(kTopicDlq, m.key, m.value);  // poison message: do not block the main flow
        return;
      }
      d->kafka_partition = m.partition;
      d->kafka_offset = m.offset;
      const bool accepted = alerts.ingest(*d, steadyMs(), nullptr);
      klog.record({nowMs(), "consume", m.topic, m.partition, m.offset, m.key, m.value.size(),
                   d->type + " " + d->severity + " " + std::to_string(int(d->confidence * 100)) + "% " + d->camera_id +
                       (d->metrics.valid ? " area " + std::to_string(int(d->metrics.area_frac * 1000) / 10.0).substr(0, 4) + "% " + (d->metrics.growth_pct_s >= 0 ? "+" : "") + std::to_string(int(d->metrics.growth_pct_s)) + "%/s" : std::string()) +
                       (d->evidence_key.empty() ? "" : " +evidence") + (accepted ? "" : " (suppressed: cooldown)")});
      if (accepted) hub.publish(alertToJson(*d, "unhandled").dump());
    });
  });

  // ---------- consumer: live-view boxes (relay only; nothing is stored, offsets are not committed) ----------
  std::thread box_thr([&] {
    KafkaConsumer c(ConsumerOptions{.brokers = brokers,
                                    .group_id = "fs-api-boxes",
                                    .client_id = "fs-api-boxes",
                                    .topics = {kTopicBoxes},
                                    .offset_reset = "latest",
                                    .commit = false,
                                    .assign_topic = ""});
    c.run(g_stop, [&](const KafkaMessage& m) {
      if (!m.has_value) return;
      if (!parseBoxes(m.value)) return;  // malformed: drop silently (high rate, only the next message matters)
      box_hub.publish(m.key + "\t" + m.value);
    });
  });

  // ---------- consumer: heartbeat ----------
  std::thread health_thr([&] {
    KafkaConsumer c(ConsumerOptions{.brokers = brokers,
                                    .group_id = "fs-api-health",
                                    .client_id = "fs-api-health",
                                    .topics = {kTopicHeartbeats},
                                    .offset_reset = "latest",
                                    .commit = false,
                                    .assign_topic = ""});
    c.run(g_stop, [&](const KafkaMessage& m) {
      if (!m.has_value) return;
      auto hb = parseHeartbeat(m.value);
      if (!hb) return;
      klog.record({nowMs(), "consume", m.topic, m.partition, m.offset, m.key, m.value.size(),
                   "heartbeat: " + std::to_string(hb->cameras) + " cameras, gpu " +
                       (hb->gpu_util < 0 ? std::string("n/a") : std::to_string(int(hb->gpu_util * 100)) + "%")});
      auto r = cluster.heartbeat(*hb, steadyMs());
      if (r.resend) sendAssign(hb->worker_id);
    });
  });

  // ---------- reaper: detect dead workers + rebalance (debounce) ----------
  std::thread reaper([&] {
    while (!g_stop) {
      std::this_thread::sleep_for(std::chrono::seconds(1));
      int64_t now = steadyMs();
      for (auto& dead : cluster.reap(now)) {
        LOGW("worker %s lost heartbeat -> considered dead", dead.c_str());
        producer.produce(kTopicAssignments, dead, "", /*tombstone=*/true);
      }
      std::vector<std::string> changed;
      if (cluster.maybeRebalance(now, &changed)) {
        LOGI("rebalance: %zu workers had their camera list changed", changed.size());
        for (auto& w : changed) sendAssign(w);
      }
    }
  });

  // ---------- HTTP ----------
  httplib::Server svr;
  const size_t threads = static_cast<size_t>(envInt("HTTP_THREADS", 96));  // each SSE client holds 1 thread
  svr.new_task_queue = [threads] { return new httplib::ThreadPool(threads); };

  ApiContext ctx{cluster, alerts, hub, box_hub, klog, s3, producer, brokers, min_workers, recommended};
  registerRoutes(svr, ctx);

  std::thread stopper([&] {
    while (!g_stop) std::this_thread::sleep_for(std::chrono::milliseconds(200));
    hub.closeAll();
    box_hub.closeAll();
    svr.stop();
  });

  LOGI("API listening on port %d", port);
  if (!svr.listen("0.0.0.0", port)) LOGE("could not open port %d", port);

  g_stop = true;
  stopper.join();
  reaper.join();
  bucket_thr.join();
  alert_thr.join();
  box_thr.join();
  health_thr.join();
  return 0;
}
