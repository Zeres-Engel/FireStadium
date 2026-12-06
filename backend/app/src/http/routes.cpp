#include "http/routes.h"

#include <algorithm>
#include <set>
#include <sstream>

#include <nlohmann/json.hpp>

#include "fs/protocol.h"
#include "fs/util.h"

namespace fs {

using nlohmann::json;

namespace {
void addCors(httplib::Response& res) { res.set_header("Access-Control-Allow-Origin", "*"); }
}  // namespace

void registerRoutes(httplib::Server& svr, ApiContext& ctx) {
  // references (not copies): the handlers below capture them and run long after this function has returned
  Cluster& cluster = ctx.cluster;
  AlertStore& alerts = ctx.alerts;
  Hub& hub = ctx.hub;
  Hub& box_hub = ctx.box_hub;
  KafkaLog& klog = ctx.klog;
  S3Client& s3 = ctx.s3;
  KafkaProducer& producer = ctx.producer;
  const std::string& brokers = ctx.brokers;
  const int& min_workers = ctx.min_workers;
  const int& recommended = ctx.recommended;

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

  // Kafka view: counters per topic + the most recent messages (consumed and produced by the API)
  svr.Get("/api/kafka", [&](const httplib::Request& req, httplib::Response& res) {
    addCors(res);
    size_t limit = 60;
    if (req.has_param("limit")) {
      try {
        limit = std::min<size_t>(300, std::stoul(req.get_param_value("limit")));
      } catch (...) {
      }
    }
    json j = klog.snapshot(limit);
    j["brokers"] = brokers;
    res.set_content(j.dump(), "application/json");
  });

  // Evidence snapshot of an alert: the object stored in MinIO, streamed through the API (the bucket is private)
  svr.Get(R"(/api/alerts/([^/]+)/evidence)", [&](const httplib::Request& req, httplib::Response& res) {
    addCors(res);
    auto d = alerts.find(req.matches[1]);
    if (!d || d->evidence_key.empty()) {
      res.status = 404;
      res.set_content(R"({"detail":"no evidence for this alert"})", "application/json");
      return;
    }
    std::string ctype, err;
    auto body = s3.get(d->evidence_key, &ctype, &err);
    if (!body) {
      LOGW("evidence %s: %s", d->evidence_key.c_str(), err.c_str());
      res.status = 502;
      res.set_content(R"({"detail":"object storage unavailable or object missing"})", "application/json");
      return;
    }
    res.set_header("Cache-Control", "private, max-age=3600");
    res.set_content(*body, ctype.empty() ? "image/jpeg" : ctype);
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

  // GET /api/boxes?cameras=cam-001,cam-002  (required list, max 64) -> SSE `event: boxes` per processed frame
  svr.Get("/api/boxes", [&](const httplib::Request& req, httplib::Response& res) {
    std::set<std::string> want;
    {
      std::stringstream ss(req.get_param_value("cameras"));
      std::string id;
      while (std::getline(ss, id, ',') && want.size() < 64)
        if (!id.empty()) want.insert(id);
    }
    if (want.empty()) {
      res.status = 400;
      res.set_content(R"({"detail":"query parameter 'cameras' (comma separated ids) is required"})", "application/json");
      return;
    }
    auto sub = box_hub.subscribe();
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
        [sub, want](size_t, httplib::DataSink& sink) {
          std::string payload, chunk;
          if (sub->wait(&payload, 15000)) {
            const size_t tab = payload.find('\t');
            if (tab == std::string::npos || !want.count(payload.substr(0, tab))) return true;  // not subscribed
            chunk = "event: boxes\ndata: " + payload.substr(tab + 1) + "\n\n";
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
          return sink.write(chunk.data(), chunk.size());
        },
        [sub, &box_hub](bool) { box_hub.unsubscribe(sub); });
  });
}

}  // namespace fs
