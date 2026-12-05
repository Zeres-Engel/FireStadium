// fs_api — control-plane: consumes detection + heartbeat from Kafka, coordinates cameras across workers
// (publishes fs.assignments), and serves the HTTP API + SSE for the frontend.
#include <httplib.h>

#include <atomic>
#include <csignal>
#include <thread>

#include "alerts.h"
#include "cluster.h"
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

void addCors(httplib::Response& res) { res.set_header("Access-Control-Allow-Origin", "*"); }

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

  KafkaProducer producer(brokers, "fs-api");
  if (!producer.valid()) return 2;
  LOGI("fs_api: %d cameras, cap %d/card, minimum %d cards (recommended %d for N+1), kafka=%s", total,
       per_gpu, min_workers, recommended, brokers.c_str());

  auto sendAssign = [&](const std::string& worker) {
    producer.produce(kTopicAssignments, worker, makeAssignJson(worker, cluster.assignmentOf(worker)));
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
      std::string json_out;
      if (alerts.ingest(*d, steadyMs(), &json_out)) hub.publish(json_out);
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

  svr.Get("/api/health", [&](const httplib::Request&, httplib::Response& res) {
    addCors(res);
    res.set_content(json{{"ok", producer.valid()}}.dump(), "application/json");
  });

  svr.Get("/api/status", [&](const httplib::Request&, httplib::Response& res) {
    addCors(res);
    auto s = cluster.status();
    json j = {{"cameras_total", s.cameras_total},
              {"cameras_assigned", s.cameras_assigned},
              {"cameras_unassigned", s.cameras_unassigned},
              {"workers", s.workers},
              {"workers_min", min_workers},
              {"workers_recommended_n1", recommended},
              {"capacity_cameras", s.capacity_cameras},
              {"capacity_deficit", s.capacity_deficit},
              {"tolerates_one_worker_loss", s.tolerates_one_worker_loss},
              {"per_gpu_cap", s.per_gpu_cap},
              {"alerts_received", alerts.received()},
              {"alerts_suppressed", alerts.suppressed()},
              {"rebalances", s.rebalances},
              {"sse_clients", hub.clients()},
              {"kafka_produce_failed", producer.failed()},
              {"kafka_queue_full", producer.queueFull()}};
    res.set_content(j.dump(), "application/json");
  });

  svr.Get("/api/workers", [&](const httplib::Request&, httplib::Response& res) {
    addCors(res);
    json arr = json::array();
    for (auto& w : cluster.workers(steadyMs()))
      arr.push_back({{"worker_id", w.worker_id},
                     {"cameras", w.cameras},
                     {"gpu_util", w.gpu_util},
                     {"cameras_offline", w.cameras_offline},
                     {"last_seen_s", static_cast<double>(static_cast<int>(w.last_seen_s * 10)) / 10}});
    res.set_content(arr.dump(), "application/json");
  });

  svr.Get("/api/cameras", [&](const httplib::Request&, httplib::Response& res) {
    addCors(res);
    json arr = json::array();
    for (auto& [cam, worker] : cluster.cameraOwners())
      arr.push_back({{"id", cam}, {"worker", worker.empty() ? json(nullptr) : json(worker)}});
    res.set_content(arr.dump(), "application/json");
  });

  svr.Get("/api/alerts", [&](const httplib::Request& req, httplib::Response& res) {
    addCors(res);
    size_t limit = 100;
    if (req.has_param("limit")) {
      try {
        limit = std::min<size_t>(5000, std::stoul(req.get_param_value("limit")));
      } catch (...) {
      }
    }
    bool active = req.get_param_value("active_only") == "true";
    res.set_content(json(alerts.list(limit, active)).dump(), "application/json");
  });

  svr.Post(R"(/api/alerts/([^/]+)/state)", [&](const httplib::Request& req, httplib::Response& res) {
    addCors(res);
    std::string state = req.get_param_value("state");
    if (state != "unhandled" && state != "handling" && state != "resolved") {
      res.status = 400;
      res.set_content(R"({"detail":"invalid state"})", "application/json");
      return;
    }
    auto j = alerts.setState(req.matches[1], state);
    if (!j) {
      res.status = 404;
      res.set_content(R"({"detail":"alert not found"})", "application/json");
      return;
    }
    res.set_content(j->dump(), "application/json");
  });

  svr.Get("/api/stream", [&](const httplib::Request&, httplib::Response& res) {
    auto sub = hub.subscribe();
    if (!sub) {
      res.status = 503;
      res.set_content(R"({"detail":"too many SSE clients"})", "application/json");
      return;
    }
    addCors(res);
    res.set_header("Cache-Control", "no-cache");
    res.set_header("X-Accel-Buffering", "no");
    res.set_chunked_content_provider(
        "text/event-stream",
        [sub](size_t, httplib::DataSink& sink) {
          std::string payload, chunk;
          if (sub->wait(&payload, 15000)) {
            chunk = "event: alert\ndata: " + payload + "\n\n";
          } else {
            bool closed;
            {
              std::lock_guard<std::mutex> lk(sub->m);
              closed = sub->closed;
            }
            if (closed) {
              sink.done();
              return true;
            }
            chunk = ": keepalive\n\n";
          }
          return sink.write(chunk.data(), chunk.size());  // false when the client has disconnected
        },
        [sub, &hub](bool) { hub.unsubscribe(sub); });
  });

  std::thread stopper([&] {
    while (!g_stop) std::this_thread::sleep_for(std::chrono::milliseconds(200));
    hub.closeAll();
    svr.stop();
  });

  LOGI("API listening on port %d", port);
  if (!svr.listen("0.0.0.0", port)) LOGE("could not open port %d", port);

  g_stop = true;
  stopper.join();
  reaper.join();
  alert_thr.join();
  health_thr.join();
  return 0;
}
