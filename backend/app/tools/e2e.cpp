// fs_e2e — e2e test of the CONTROL PLANE through real Kafka + a real backend (no GPU, no real workers needed).
//
// The program plays virtual workers: sends heartbeats to fs.heartbeats, reads fs.assignments (independently of the
// backend API), sends detections to fs.detections — then verifies the backend over HTTP/SSE and through Kafka itself.
//
// Prerequisites: backend + kafka running and NO other workers (no sim-worker, no core).
// For a fast run, the backend should use small WORKER_TIMEOUT/REBALANCE_DEBOUNCE/ALERT_COOLDOWN (tests/run-all.sh sets these up).
// Exit code: 0 all passed · 1 some check failed · 2 setup error.
#include <httplib.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <set>
#include <thread>
#include <vector>

#include "fs/kafka.h"
#include "fs/protocol.h"
#include "fs/util.h"

using namespace fs;
using nlohmann::json;
using namespace std::chrono_literals;

namespace {

int g_checks = 0, g_failed = 0;
bool g_test_ok = true;

#define EXPECT(cond, ...)                                                      \
  do {                                                                         \
    ++g_checks;                                                                \
    if (!(cond)) {                                                             \
      ++g_failed;                                                              \
      g_test_ok = false;                                                       \
      std::printf("      ✗ %s:%d  %s", __FILE__, __LINE__, #cond);              \
      std::printf("  — " __VA_ARGS__);                                         \
      std::printf("\n");                                                       \
    }                                                                          \
  } while (0)

struct Env {
  std::string brokers = envStr("KAFKA_BROKERS", "kafka:9092");
  std::string api_host = "backend";
  int api_port = 8000;
  int total = envInt("TOTAL_CAMERAS", 966);
  int cap = envInt("CAMERAS_PER_GPU", 96);
  int worker_timeout = envInt("WORKER_TIMEOUT", 15);  // seconds, must match the backend
  int cooldown = envInt("ALERT_COOLDOWN", 30);        // seconds, must match the backend
  std::string run_id = randomHex(6);
} E;

void parseApiUrl() {
  std::string u = envStr("API_URL", "http://backend:8000");
  const std::string pre = "http://";
  if (u.compare(0, pre.size(), pre) == 0) u = u.substr(pre.size());
  const size_t c = u.rfind(':');
  if (c != std::string::npos) {
    E.api_host = u.substr(0, c);
    E.api_port = std::stoi(u.substr(c + 1));
  } else {
    E.api_host = u;
  }
}

/** Waits until the condition holds, within `timeout_s` seconds (polls every 200 ms). */
bool waitFor(double timeout_s, const std::function<bool()>& pred) {
  const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(static_cast<int>(timeout_s * 1000));
  while (std::chrono::steady_clock::now() < end) {
    if (pred()) return true;
    std::this_thread::sleep_for(200ms);
  }
  return pred();
}

// ------------------------------------------------------------------ API

json apiGet(const std::string& path) {
  httplib::Client cli(E.api_host, E.api_port);
  cli.set_connection_timeout(3);
  cli.set_read_timeout(5);
  auto r = cli.Get(path);
  if (!r || r->status != 200) return json();
  try {
    return json::parse(r->body);
  } catch (...) {
    return json();
  }
}

int apiPostStatus(const std::string& path, json* body = nullptr) {
  httplib::Client cli(E.api_host, E.api_port);
  cli.set_read_timeout(5);
  auto r = cli.Post(path, "", "text/plain");
  if (!r) return -1;
  if (body) {
    try {
      *body = json::parse(r->body);
    } catch (...) {
    }
  }
  return r->status;
}

json status() { return apiGet("/api/status"); }

bool alertWithId(const std::string& id, json* out = nullptr) {
  json a = apiGet("/api/alerts?limit=2000");
  if (!a.is_array()) return false;
  for (auto& x : a)
    if (x.value("id", "") == id) {
      if (out) *out = x;
      return true;
    }
  return false;
}

// ------------------------------------------------------------------ Kafka: assignments + virtual workers

struct AssignState {
  struct Entry {
    std::vector<std::string> cams;
    int msgs = 0;
    bool tombstone = false;
  };
  std::mutex m;
  std::map<std::string, Entry> by;
  void apply(const KafkaMessage& km) {
    std::lock_guard<std::mutex> lk(m);
    Entry& e = by[km.key];
    ++e.msgs;
    if (!km.has_value) {
      e.cams.clear();
      e.tombstone = true;
      return;
    }
    auto a = parseAssign(km.value);
    if (a) {
      e.cams = *a;
      e.tombstone = false;
    }
  }
  Entry get(const std::string& id) {
    std::lock_guard<std::mutex> lk(m);
    auto it = by.find(id);
    return it == by.end() ? Entry{} : it->second;
  }
};

struct VW {
  std::string id;
  std::atomic<bool> alive{true};
  std::atomic<int> report_override{-1};  // >=0: report a wrong camera count (simulates a worker that just restarted)
};

class Fleet {
 public:
  Fleet(KafkaProducer& prod, AssignState& as) : prod_(prod), as_(as) {}
  ~Fleet() { stop(); }

  void start(int n) {
    for (int i = 1; i <= n; ++i) {
      auto w = std::make_unique<VW>();
      char b[64];
      std::snprintf(b, sizeof b, "e2e-%s-w%02d", E.run_id.c_str(), i);
      w->id = b;
      ws_.push_back(std::move(w));
    }
    hb_ = std::thread([this] {
      while (!stop_) {
        for (auto& w : ws_) {
          if (!w->alive) continue;
          const int ov = w->report_override.load();
          const int cams = ov >= 0 ? ov : static_cast<int>(as_.get(w->id).cams.size());
          prod_.produce(kTopicHeartbeats, w->id, makeHeartbeatJson(w->id, nowMs() / 1000.0, cams, 0.5, 0));
        }
        for (int i = 0; i < 10 && !stop_; ++i) std::this_thread::sleep_for(100ms);  // 1-second tick
      }
    });
  }
  void stop() {
    stop_ = true;
    if (hb_.joinable()) hb_.join();
  }
  VW& w(int i) { return *ws_[i]; }
  size_t size() const { return ws_.size(); }
  int aliveCount() const {
    int n = 0;
    for (auto& x : ws_) n += x->alive ? 1 : 0;
    return n;
  }

  /** Each camera is held by exactly 1 live worker, none exceeds the cap; returns the number of cameras assigned. */
  int coverage(std::string* why) {
    std::map<std::string, int> owner_count;
    int assigned = 0;
    for (auto& x : ws_) {
      if (!x->alive) continue;
      auto e = as_.get(x->id);
      if (static_cast<int>(e.cams.size()) > E.cap) {
        *why = x->id + " holds " + std::to_string(e.cams.size()) + " cameras > cap " + std::to_string(E.cap);
        return -1;
      }
      for (auto& c : e.cams) ++owner_count[c];
      assigned += static_cast<int>(e.cams.size());
    }
    for (auto& kv : owner_count)
      if (kv.second > 1) {
        *why = "camera " + kv.first + " assigned to " + std::to_string(kv.second) + " workers";
        return -1;
      }
    return assigned;
  }
  int maxLoad() {
    int mx = 0;
    for (auto& x : ws_)
      if (x->alive) mx = std::max<int>(mx, static_cast<int>(as_.get(x->id).cams.size()));
    return mx;
  }
  int minLoad() {
    int mn = 1 << 30;
    for (auto& x : ws_)
      if (x->alive) mn = std::min<int>(mn, static_cast<int>(as_.get(x->id).cams.size()));
    return mn;
  }

 private:
  KafkaProducer& prod_;
  AssignState& as_;
  std::vector<std::unique_ptr<VW>> ws_;
  std::thread hb_;
  std::atomic<bool> stop_{false};
};

// ------------------------------------------------------------------ send detection

std::string sendDetection(KafkaProducer& prod, const std::string& cam, const std::string& type,
                          const std::string& severity, double conf = 0.9) {
  Alert a;
  a.camera_id = cam;
  a.type = type;
  a.severity = severity;
  a.confidence = conf;
  a.ts_ms = nowMs();
  const std::string body = makeDetectionJson(a, "e2e");
  prod.produce(kTopicDetections, cam, body);
  return json::parse(body).value("id", "");
}

// ------------------------------------------------------------------ test harness

struct Ctx {
  KafkaProducer* prod;
  AssignState* as;
  Fleet* fleet;
};

void runTest(const char* name, const std::function<void()>& fn) {
  g_test_ok = true;
  const auto t0 = std::chrono::steady_clock::now();
  std::printf("  ▸ %s\n", name);
  std::fflush(stdout);
  try {
    fn();
  } catch (const std::exception& e) {
    g_test_ok = false;
    ++g_failed;
    std::printf("      ✗ exception: %s\n", e.what());
  }
  const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  std::printf("    %s  (%.1fs)\n", g_test_ok ? "PASS" : "FAIL", s);
  std::fflush(stdout);
}

}  // namespace

int main() {
  std::setvbuf(stdout, nullptr, _IOLBF, 0);
  parseApiUrl();
  std::printf("fs_e2e: run=%s  kafka=%s  api=%s:%d  cap=%d  total=%d  worker_timeout=%ds  cooldown=%ds\n",
              E.run_id.c_str(), E.brokers.c_str(), E.api_host.c_str(), E.api_port, E.cap, E.total,
              E.worker_timeout, E.cooldown);

  // ---- prerequisites ----
  if (!waitFor(60, [] { return apiGet("/api/health").value("ok", false); })) {
    std::printf("ERROR: backend not ready\n");
    return 2;
  }
  if (!waitFor(E.worker_timeout + 15, [] { return status().value("workers", -1) == 0; })) {
    std::printf("ERROR: backend already has other workers (%d). Stop sim-worker/core before running e2e.\n",
                status().value("workers", -1));
    return 2;
  }

  KafkaProducer prod(E.brokers, "e2e-" + E.run_id);
  if (!prod.valid()) return 2;

  AssignState as;
  std::atomic<bool> stop_consumers{false};
  std::thread assign_thr([&] {
    KafkaConsumer c(ConsumerOptions{.brokers = E.brokers,
                                    .group_id = "e2e-assign-" + E.run_id,
                                    .client_id = "e2e-assign",
                                    .topics = {},
                                    .offset_reset = "earliest",
                                    .commit = false,
                                    .assign_topic = kTopicAssignments});
    c.run(stop_consumers, [&](const KafkaMessage& m) {
      if (m.key.rfind("e2e-" + E.run_id, 0) == 0) as.apply(m);  // only workers from this run
    });
  });
  Fleet fleet(prod, as);
  Ctx ctx{&prod, &as, &fleet};
  (void)ctx;

  const int N = (E.total + E.cap - 1) / E.cap + 1;  // 12 for 966/96: minimum + 1 spare
  std::printf("virtual workers: %d (=ceil(%d/%d)+1)\n\n", N, E.total, E.cap);

  // ============================================================ SCHEDULER / FAILOVER
  runTest("1. 12 workers split all 966 cameras, none exceeds the cap, each camera has exactly 1 owner", [&] {
    fleet.start(N);
    std::string why;
    const bool ok = waitFor(40, [&] { return fleet.coverage(&why) == E.total; });
    EXPECT(ok, "cover=%d expected %d (%s)", fleet.coverage(&why), E.total, why.c_str());
    json s = status();
    EXPECT(s.value("workers", 0) == N, "workers=%d", s.value("workers", 0));
    EXPECT(s.value("cameras_assigned", 0) == E.total, "assigned=%d", s.value("cameras_assigned", 0));
    EXPECT(s.value("cameras_unassigned", -1) == 0, "unassigned");
    EXPECT(s.value("tolerates_one_worker_loss", false), "N+1 must be sufficient with %d cards", N);
    EXPECT(fleet.maxLoad() <= E.cap, "max=%d", fleet.maxLoad());
    // balance: 966/12 = 80.5 → at most a few cameras of skew (sequential joins, sticky)
    EXPECT(fleet.maxLoad() - fleet.minLoad() <= 12, "load skew %d..%d", fleet.minLoad(), fleet.maxLoad());
  });

  runTest("2. lose 1 card: the remaining 11 cards carry all 966, the dead card is tombstoned", [&] {
    fleet.w(0).alive = false;
    std::string why;
    const bool ok = waitFor(E.worker_timeout + 25, [&] {
      return status().value("workers", 0) == N - 1 && fleet.coverage(&why) == E.total &&
             as.get(fleet.w(0).id).tombstone;
    });
    EXPECT(ok, "cover=%d (%s) tombstone=%d", fleet.coverage(&why), why.c_str(), as.get(fleet.w(0).id).tombstone);
    json s = status();
    EXPECT(s.value("cameras_assigned", 0) == E.total, "assigned=%d", s.value("cameras_assigned", 0));
    EXPECT(!s.value("tolerates_one_worker_loss", true), "with %d cards left it cannot tolerate another loss", N - 1);
    EXPECT(fleet.maxLoad() <= E.cap, "max=%d", fleet.maxLoad());
  });

  runTest("3. lose another card: insufficient capacity — exactly 6 cameras unowned, every card exactly at cap 96", [&] {
    fleet.w(1).alive = false;
    std::string why;
    const int want_assigned = (N - 2) * E.cap;  // 10*96 = 960
    const bool ok = waitFor(E.worker_timeout + 25, [&] {
      return status().value("workers", 0) == N - 2 && status().value("cameras_assigned", 0) == want_assigned &&
             fleet.coverage(&why) == want_assigned;
    });
    EXPECT(ok, "cover=%d expected %d (%s)", fleet.coverage(&why), want_assigned, why.c_str());
    json s = status();
    EXPECT(s.value("cameras_unassigned", -1) == E.total - want_assigned, "unassigned=%d", s.value("cameras_unassigned", -1));
    EXPECT(s.value("capacity_deficit", -1) == E.total - want_assigned, "deficit=%d", s.value("capacity_deficit", -1));
    EXPECT(fleet.minLoad() == E.cap && fleet.maxLoad() == E.cap, "load %d..%d (must be exactly %d, no overfilling)",
           fleet.minLoad(), fleet.maxLoad(), E.cap);
  });

  runTest("4. recovery: 2 cards come back, all 966 cameras covered, ≤96/card", [&] {
    fleet.w(0).alive = true;
    fleet.w(1).alive = true;
    std::string why;
    const bool ok = waitFor(40, [&] {
      return status().value("workers", 0) == N && fleet.coverage(&why) == E.total;
    });
    EXPECT(ok, "cover=%d (%s)", fleet.coverage(&why), why.c_str());
    EXPECT(status().value("cameras_unassigned", -1) == 0, "unassigned");
    EXPECT(fleet.maxLoad() <= E.cap, "max=%d", fleet.maxLoad());
  });

  runTest("5. worker reports wrong camera count (just restarted) => backend resends assign", [&] {
    VW& w = fleet.w(2);
    const int before = as.get(w.id).msgs;
    w.report_override = 0;  // "I am holding 0 cameras"
    const bool ok = waitFor(12, [&] { return as.get(w.id).msgs > before; });
    w.report_override = -1;
    EXPECT(ok, "no resent assign seen (msgs=%d, before=%d)", as.get(w.id).msgs, before);
  });

  // ============================================================ DETECTION / ALERT
  runTest("6. valid detection goes Kafka -> backend -> /api/alerts with the right fields", [&] {
    const std::string id = sendDetection(prod, "cam-900", "fire", "critical", 0.97);
    json a;
    const bool ok = waitFor(15, [&] { return alertWithId(id, &a); });
    EXPECT(ok, "alert %s did not appear", id.c_str());
    if (ok) {
      EXPECT(a.value("cameraId", "") == "cam-900", "cameraId");
      EXPECT(a.value("type", "") == "fire", "type");
      EXPECT(a.value("severity", "") == "critical", "severity");
      EXPECT(a.value("state", "") == "unhandled", "state");
      EXPECT(a.value("confidence", 0.0) > 0.96, "confidence");
      EXPECT(!a.value("detectedAt", "").empty(), "detectedAt");
    }
  });

  runTest("7. every valid alert type (fire/smoke/flare) is accepted", [&] {
    std::map<std::string, std::string> ids;
    const char* cams[] = {"cam-901", "cam-902", "cam-903"};
    const char* types[] = {"fire", "smoke", "flare"};
    for (int i = 0; i < 3; ++i) ids[types[i]] = sendDetection(prod, cams[i], types[i], "high");
    for (auto& kv : ids) {
      json a;
      const bool ok = waitFor(15, [&] { return alertWithId(kv.second, &a); });
      EXPECT(ok, "type %s did not get in", kv.first.c_str());
      if (ok) EXPECT(a.value("type", "") == kv.first, "type of %s", kv.first.c_str());
    }
  });

  runTest("8. dedup by (camera, TYPE): same type merged, different type and escalation pass", [&] {
    const std::string cam = "cam-910";
    const std::string smoke1 = sendDetection(prod, cam, "smoke", "high");
    EXPECT(waitFor(15, [&] { return alertWithId(smoke1); }), "first smoke");
    const int suppressed0 = status().value("alerts_suppressed", 0);

    const std::string smoke2 = sendDetection(prod, cam, "smoke", "high");     // duplicate -> merged
    const std::string flare1 = sendDetection(prod, cam, "flare", "high");     // different type -> passes
    const std::string smoke3 = sendDetection(prod, cam, "smoke", "critical"); // leo thang -> qua
    EXPECT(waitFor(15, [&] { return alertWithId(flare1); }), "flare of a different type must pass");
    EXPECT(waitFor(15, [&] { return alertWithId(smoke3); }), "escalation to critical must pass");
    EXPECT(waitFor(10, [&] { return status().value("alerts_suppressed", 0) > suppressed0; }), "merge counter increases");
    EXPECT(!alertWithId(smoke2), "duplicate smoke at the same level must NOT be stored");

    if (E.cooldown <= 10) {  // after cooldown the same type at the same level passes again
      std::this_thread::sleep_for(std::chrono::seconds(E.cooldown + 2));
      const std::string smoke4 = sendDetection(prod, cam, "smoke", "critical");
      EXPECT(waitFor(15, [&] { return alertWithId(smoke4); }), "must pass again after cooldown");
    } else {
      std::printf("      (skipping the cooldown-expiry check: ALERT_COOLDOWN=%ds > 10s)\n", E.cooldown);
    }
  });

  runTest("9. corrupt message / invalid values go to the DLQ, without breaking the backend", [&] {
    const std::string tag = "e2e-bad-" + E.run_id;
    prod.produce(kTopicDetections, "cam-920", "this is not json " + tag);
    prod.produce(kTopicDetections, "cam-921",
                 R"({"id":")" + tag + R"(","camera_id":"cam-921","type":"flood","severity":"high","confidence":0.5,"detected_at":"t"})");
    std::atomic<int> found{0};
    std::atomic<bool> stop{false};
    std::thread t([&] {
      KafkaConsumer c(ConsumerOptions{.brokers = E.brokers,
                                      .group_id = "e2e-dlq-" + E.run_id,
                                      .client_id = "e2e-dlq",
                                      .topics = {},
                                      .offset_reset = "earliest",
                                      .commit = false,
                                      .assign_topic = kTopicDlq});
      c.run(stop, [&](const KafkaMessage& m) {
        if (m.value.find(tag) != std::string::npos) ++found;
      });
    });
    const bool ok = waitFor(25, [&] { return found.load() >= 2; });
    stop = true;
    t.join();
    EXPECT(ok, "DLQ received %d/2 corrupt messages", found.load());
    EXPECT(apiGet("/api/health").value("ok", false), "backend still healthy");
  });

  runTest("10. SSE: a new alert reaches the client within a few seconds", [&] {
    std::mutex bm;
    std::string buf;
    std::atomic<bool> stop{false};
    std::thread t([&] {
      httplib::Client cli(E.api_host, E.api_port);
      cli.set_read_timeout(60);
      cli.Get("/api/stream", [](const httplib::Response&) { return true; },
              [&](const char* d, size_t n) {
                std::lock_guard<std::mutex> lk(bm);
                buf.append(d, n);
                return !stop.load();
              });
    });
    std::this_thread::sleep_for(1500ms);  // wait for the SSE connection to be established
    const std::string id = sendDetection(prod, "cam-930", "flare", "high");
    const bool ok = waitFor(15, [&] {
      std::lock_guard<std::mutex> lk(bm);
      return buf.find(id) != std::string::npos;
    });
    {
      std::lock_guard<std::mutex> lk(bm);
      EXPECT(buf.find("event: alert") != std::string::npos, "no 'event: alert' line");
    }
    EXPECT(ok, "SSE did not receive alert %s", id.c_str());
    EXPECT(status().value("sse_clients", 0) >= 1, "sse_clients must be >= 1 while connected");
    stop = true;
    // wake up the read loop with one more alert, then wait for the thread to finish
    sendDetection(prod, "cam-931", "fire", "high");
    t.join();
    EXPECT(waitFor(20, [&] { return status().value("sse_clients", 1) == 0; }), "SSE client must be released");
  });

  runTest("11. API changes alert state + input validation", [&] {
    const std::string id = sendDetection(prod, "cam-940", "smoke", "medium");
    EXPECT(waitFor(15, [&] { return alertWithId(id); }), "alert");
    json b;
    EXPECT(apiPostStatus("/api/alerts/" + id + "/state?state=handling", &b) == 200, "handling");
    EXPECT(b.value("state", "") == "handling", "returned state");
    EXPECT(apiPostStatus("/api/alerts/" + id + "/state?state=resolved", &b) == 200, "resolved");
    json a;
    alertWithId(id, &a);
    EXPECT(a.value("state", "") == "resolved", "state is persisted");
    EXPECT(apiPostStatus("/api/alerts/" + id + "/state?state=bay-bien") == 400, "bad state must be 400");
    EXPECT(apiPostStatus("/api/alerts/khong-co-id/state?state=resolved") == 404, "unknown id must be 404");

    // after resolved, an alert of the same type/level on that camera passes immediately even within the cooldown
    const std::string again = sendDetection(prod, "cam-940", "smoke", "medium");
    EXPECT(waitFor(15, [&] { return alertWithId(again); }), "alert after resolved must pass");
  });

  runTest("12. /api/cameras and /api/workers are consistent with the state", [&] {
    json cams = apiGet("/api/cameras");
    EXPECT(cams.is_array() && static_cast<int>(cams.size()) == E.total, "camera count");
    int owned = 0;
    if (cams.is_array())
      for (auto& c : cams)
        if (!c["worker"].is_null()) ++owned;
    EXPECT(owned == E.total, "cameras with an owner=%d", owned);
    json ws = apiGet("/api/workers");
    EXPECT(ws.is_array() && static_cast<int>(ws.size()) == N, "worker count=%zu", ws.is_array() ? ws.size() : 0);
    if (ws.is_array())
      for (auto& w : ws) EXPECT(w.value("cameras", 999) <= E.cap, "worker exceeds the cap");
  });

  // ---- cleanup ----
  fleet.stop();
  stop_consumers = true;
  assign_thr.join();

  std::printf("\n== e2e: %d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
