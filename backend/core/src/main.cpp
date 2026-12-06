// fs_core — core engine of one L4 card: receives the camera list from Kafka (fs.assignments), runs DeepStream
// inference for the assigned cameras, and pushes confirmed detections back to Kafka (fs.detections).
#include <atomic>
#include <chrono>
#include <csignal>
#include <fstream>
#include <mutex>
#include <set>
#include <thread>

#include "core/config.h"
#include "fs/confirm.h"
#include "core/engine.h"
#include "core/nvml.h"
#include "core/pgie.h"
#include "fs/kafka.h"
#include "fs/protocol.h"
#include "fs/util.h"

using namespace fs;

static std::atomic<bool> g_stop{false};
static void onSignal(int) { g_stop = true; }

/** Docker HEALTHCHECK: this file is rewritten on every heartbeat while the pipeline is PLAYING and healthy. */
static void touchHealthFile(const std::string& path) {
  std::ofstream f(path, std::ios::trunc);
  f << nowMs() << '\n';
}

/** Holds the list of assigned cameras (desired) and drives the engine to that state. */
class Controller {
 public:
  Controller(const Config& cfg, Engine& engine, Confirmer& confirmer)
      : cfg_(cfg), engine_(engine), confirmer_(confirmer) {}

  void assign(const std::vector<std::string>& cams) {
    std::set<std::string> want(cams.begin(), cams.end());
    if (static_cast<int>(want.size()) > cfg_.cameras_per_gpu) {
      // Defense in depth: the scheduler already limits to 96, but the engine itself refuses to exceed the cap.
      LOGE("received %zu cameras > cap %d/card — keeping only the first %d", want.size(), cfg_.cameras_per_gpu,
           cfg_.cameras_per_gpu);
      std::set<std::string> cut;
      for (auto& c : want) {
        if (static_cast<int>(cut.size()) >= cfg_.cameras_per_gpu) break;
        cut.insert(c);
      }
      want.swap(cut);
    }
    desired_ = std::move(want);
    reconcile();
  }

  /** Called on a new assign and periodically: removes surplus cameras first, then adds missing ones (if slots remain). */
  void reconcile() {
    for (auto it = active_.begin(); it != active_.end();) {
      if (!desired_.count(*it)) {
        engine_.removeSource(*it);
        confirmer_.forget(*it);
        it = active_.erase(it);
      } else {
        ++it;
      }
    }
    for (auto& cam : desired_) {
      if (active_.count(cam)) continue;
      std::string uri = cfg_.resolveUri(cam);
      if (uri.empty()) {
        if (!warned_.count(cam)) {
          LOGE("no URI for %s (set RTSP_URI_TEMPLATE or CAMERA_URI_FILE)", cam.c_str());
          warned_.insert(cam);
        }
        continue;
      }
      // false = no slot yet (a just-removed source has not finished releasing) -> retry on the next tick
      if (engine_.addSource(cam, uri)) active_.insert(cam);
    }
  }

  int desiredCount() const { return static_cast<int>(desired_.size()); }

 private:
  const Config& cfg_;
  Engine& engine_;
  Confirmer& confirmer_;
  std::set<std::string> desired_, active_, warned_;
};

int main(int argc, char** argv) {
  std::signal(SIGINT, onSignal);
  std::signal(SIGTERM, onSignal);

  // `fs_core --prepare`: only checks the model, renders the config and BUILDS THE TensorRT ENGINE, then exits (code 0).
  // Run once before enabling the workers: the D-FINE engine takes a few minutes to build, and several
  // workers should not build/write the same file at the same time.
  const bool prepare_only = argc > 1 && std::string(argv[1]) == "--prepare";

  Config cfg = Config::fromEnv();
  LOGI("fs_core %s: worker=%s gpu=%d cap=%d cameras/card batch=%d kafka=%s",
       prepare_only ? "--prepare" : "startup", cfg.worker_id.c_str(), cfg.gpu_id, cfg.cameras_per_gpu,
       cfg.batch_size, cfg.kafka_brokers.c_str());

  std::string perr;
  if (!preparePgieConfig(cfg, &perr)) {
    LOGE("model not ready: %s", perr.c_str());
    return 2;
  }

  discardStaleDefaultEngine(cfg);  // avoid mistaking a leftover default-named engine of another model

  if (prepare_only) {
    auto e = makeDeepStreamEngine(cfg);
    if (!e->start()) {
      LOGE("cannot build the engine");
      return 2;
    }
    std::string aerr;
    if (!adoptDefaultEngine(cfg, &aerr)) {
      LOGE("%s", aerr.c_str());
      return 2;
    }
    e->stop();
    LOGI("engine ready: %s", cfg.engine_file.empty() ? "(explicit config)" : cfg.engine_file.c_str());
    return 0;
  }

  KafkaProducer producer(cfg.kafka_brokers, "core-" + cfg.worker_id);
  if (!producer.valid()) return 2;
  Confirmer confirmer(cfg.confirm_hits, cfg.confirm_window_ms, cfg.cooldown_ms);

  auto engine = makeDeepStreamEngine(cfg);
  engine->onDetection([&](const RawDetection& d) {
    if (auto a = confirmer.feed(d)) {
      LOGI("ALERT %s %s %s conf=%.2f", a->camera_id.c_str(), a->type.c_str(), a->severity.c_str(),
           a->confidence);
      // key = camera_id: all alerts of one camera go to the same partition => order preserved
      producer.produce(kTopicDetections, a->camera_id, makeDetectionJson(*a, cfg.worker_id));
    }
  });
  // Live-view boxes: high rate, loss-tolerant (a dropped message is replaced by the next one 200 ms later)
  engine->onBoxes([&](const FrameBoxes& f) {
    BoxesMsg m;
    m.camera_id = f.camera_id;
    m.ts_ms = f.ts_ms;
    for (const auto& b : f.boxes) m.boxes.push_back(BoxItem{b.type, b.conf, b.x, b.y, b.w, b.h});
    producer.produce(kTopicBoxes, f.camera_id, makeBoxesJson(m));
  });
  if (!engine->start()) {
    LOGE("engine failed to start");
    return 2;
  }
  {
    std::string aerr;
    if (!adoptDefaultEngine(cfg, &aerr)) LOGW("%s", aerr.c_str());  // first run built it itself: rename so the next start loads it right away
  }

  Controller ctl(cfg, *engine, confirmer);

  // Receive assign: read the compacted topic from the beginning, filtering by key = worker_id. Right after startup it re-reads
  // the whole history of its own key, so only the last version is applied after a quiet period (avoids needless stream open/close).
  std::mutex pm;
  bool has_pending = false;
  std::vector<std::string> pending;
  int64_t pending_ms = 0;
  constexpr int64_t kQuietMs = 1000;

  KafkaConsumer consumer(ConsumerOptions{.brokers = cfg.kafka_brokers,
                                         .group_id = "core-" + cfg.worker_id,
                                         .client_id = "core-" + cfg.worker_id,
                                         .topics = {},
                                         .offset_reset = "earliest",
                                         .commit = false,
                                         .assign_topic = kTopicAssignments});
  if (!consumer.valid()) return 2;
  std::thread sub([&] {
    consumer.run(g_stop, [&](const KafkaMessage& m) {
      if (m.key != cfg.worker_id) return;
      std::vector<std::string> cams;
      if (m.has_value) {  // tombstone = empty list
        auto a = parseAssign(m.value);
        if (!a) {
          LOGW("ignoring malformed assign @%lld", static_cast<long long>(m.offset));
          return;
        }
        cams = std::move(*a);
      }
      std::lock_guard<std::mutex> lk(pm);
      pending = std::move(cams);
      pending_ms = steadyMs();
      has_pending = true;
    });
  });

  // Main loop: apply assign + reconcile + heartbeat + pipeline monitoring
  const std::string health_file = envStr("HEALTH_FILE", "/tmp/fs_core.alive");
  auto next_hb = std::chrono::steady_clock::now();
  int64_t last_stat_ms = steadyMs();
  uint64_t last_frames = 0;
  while (!g_stop && !engine->fatal()) {
    // Real FPS of the whole card (sum over all cameras): the number to watch when validating 96 cameras/card
    if (int64_t now_ms = steadyMs(); now_ms - last_stat_ms >= 10000) {
      uint64_t f = engine->framesTotal();
      double fps = (f - last_frames) * 1000.0 / static_cast<double>(now_ms - last_stat_ms);
      LOGI("[stats] pipeline=%s camera=%d offline=%d fps_total=%.1f gpu_util=%.2f", engine->stateInfo().c_str(), ctl.desiredCount(),
           engine->offlineCount(), fps, gpuUtilization(cfg.gpu_id));
      last_stat_ms = now_ms;
      last_frames = f;
    }
    {
      std::lock_guard<std::mutex> lk(pm);
      if (has_pending && steadyMs() - pending_ms >= kQuietMs) {
        LOGI("assign: %zu camera", pending.size());
        ctl.assign(pending);
        has_pending = false;
      }
    }
    ctl.reconcile();

    auto now = std::chrono::steady_clock::now();
    if (now >= next_hb) {
      // gpu_util: real measurement from NVML; -1 if it cannot be read
      double util = gpuUtilization(cfg.gpu_id);
      // "cameras" = number of assigned cameras (matches the scheduler), not the number currently producing video
      producer.produce(kTopicHeartbeats, cfg.worker_id,
                       makeHeartbeatJson(cfg.worker_id, nowMs() / 1000.0, ctl.desiredCount(), util,
                                         engine->offlineCount()));
      if (!engine->fatal() && engine->stateInfo() == "PLAYING") touchHealthFile(health_file);
      next_hb = now + std::chrono::milliseconds(static_cast<int>(cfg.heartbeat_interval_s * 1000));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
  }

  int rc = engine->fatal() ? 3 : 0;
  LOGI("stopping (%s)", rc ? "pipeline error" : "stop signal");
  g_stop = true;
  if (sub.joinable()) sub.join();
  engine->stop();
  return rc;  // producer flush trong destructor
}
