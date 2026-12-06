// fs_replay_worker — a SIMULATED core engine for the demo.
//
// It behaves like fs_core towards the rest of the system (same heartbeats, same assignment protocol, same Kafka topics) but
// instead of decoding RTSP and running TensorRT it replays what was recorded offline from the demo feeds
// (tools/demo/annotate_videos.py for the detections, fs_analyze for the CUDA pixel statistics):
//
//   * every feed loops; the position in a feed is the WALL CLOCK (+ a per-camera phase) modulo its length, so the dashboard's
//     video tiles (which use the same rule) show exactly the frame this worker is "looking at";
//   * detections are sampled at SAMPLE_FPS (like the core's DROP_FRAME_INTERVAL) and fed to the SAME analytics library the
//     core uses: a separate FIRE tracker and SMOKE tracker per camera, an HMM per track that accumulates 1-2 s of evidence
//     (so a lamp does not alert), and the incident metrics: area, duration, growth and spread speed;
//   * a confirmed alert (and every escalation) gets an EVIDENCE snapshot stored in MinIO (S3) and is published to Kafka
//     (fs.detections) with the object key, the bounding box and the metrics.
//
// Cameras of the assignment without a feed are simply idle. Layout of CLIPS_DIR (written by annotate_videos.py / fs_analyze):
//   cameras.json                      {"snapshot_step": 15, "cameras": {"cam-001": "cam-001", ...}}
//   <clip>.boxes.json                 {"fps", "width", "height", "frames": [[{"t","c","x","y","w","h"}, ...], ...]}
//   <clip>.metrics.json   (optional)  {"frames": [[[roi_px, fire_px, fire_motion_px, smoke_px, smoke_motion_px], ...], ...]}
//   <clip>.snap/<frame:06d>.jpg       evidence snapshots every `snapshot_step` frames
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <nlohmann/json.hpp>
#include <sstream>
#include <thread>

#include "an/tracker.h"
#include "fs/kafka.h"
#include "fs/protocol.h"
#include "fs/util.h"
#include "storage/s3.h"

using namespace fs;
using nlohmann::json;

static std::atomic<bool> g_stop{false};
static void onSignal(int) { g_stop = true; }

namespace {

struct Det {
  std::string type;
  float conf = 0, x = 0, y = 0, w = 0, h = 0;
};
struct Clip {
  std::string name;
  double fps = 30;
  int width = 1280, height = 720;
  int64_t duration_ms = 1;
  std::vector<std::vector<Det>> frames;
  // optional CUDA pixel statistics, aligned with `frames` (same order of detections)
  std::vector<std::vector<std::array<int, 5>>> metrics;
};

std::optional<std::string> readFile(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return std::nullopt;
  std::ostringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

std::optional<Clip> loadClip(const std::string& dir, const std::string& name) {
  auto body = readFile(dir + "/" + name + ".boxes.json");
  if (!body) return std::nullopt;
  try {
    auto j = json::parse(*body);
    Clip c;
    c.name = name;
    c.fps = j.at("fps").get<double>();
    c.width = j.value("width", 1280);
    c.height = j.value("height", 720);
    for (const auto& fr : j.at("frames")) {
      std::vector<Det> dets;
      for (const auto& d : fr)
        dets.push_back(Det{d.at("t").get<std::string>(), d.at("c").get<float>(), d.at("x").get<float>(), d.at("y").get<float>(),
                           d.at("w").get<float>(), d.at("h").get<float>()});
      c.frames.push_back(std::move(dets));
    }
    if (c.frames.empty() || c.fps <= 0) return std::nullopt;
    c.duration_ms = static_cast<int64_t>(c.frames.size() * 1000.0 / c.fps + 0.5);
    if (auto mb = readFile(dir + "/" + name + ".metrics.json")) {
      auto m = json::parse(*mb);
      for (const auto& fr : m.at("frames")) {
        std::vector<std::array<int, 5>> v;
        for (const auto& e : fr) v.push_back({e[0].get<int>(), e[1].get<int>(), e[2].get<int>(), e[3].get<int>(), e[4].get<int>()});
        c.metrics.push_back(std::move(v));
      }
      if (c.metrics.size() != c.frames.size()) {
        LOGW("clip %s: metrics.json has %zu frames but boxes.json has %zu: ignoring the metrics", name.c_str(), c.metrics.size(), c.frames.size());
        c.metrics.clear();
      }
    }
    return c;
  } catch (const std::exception& e) {
    LOGE("clip %s: %s", name.c_str(), e.what());
    return std::nullopt;
  }
}

/** Splits the recorded detections of one frame into fire / smoke lists, enriched with the pixel statistics when available. */
void toAnalyticsInput(const Clip& clip, size_t fi, std::vector<an::Detection>* fire, std::vector<an::Detection>* smoke) {
  const auto& dets = clip.frames[fi];
  for (size_t k = 0; k < dets.size(); ++k) {
    const Det& d = dets[k];
    an::Detection a;
    a.box = {d.x, d.y, d.w, d.h};
    a.conf = d.conf;
    if (!clip.metrics.empty() && k < clip.metrics[fi].size()) {
      const auto& m = clip.metrics[fi][k];  // [roi, fire, fire_motion, smoke, smoke_motion]
      const bool is_fire = d.type == "fire";
      const int mask = is_fire ? m[1] : m[3], mot = is_fire ? m[2] : m[4];
      a.mask_px = mask;
      a.motion = (mot >= 0 && mask >= 20) ? double(mot) / mask : -1;  // too few pixels (or first frame): no usable motion
    }
    if (d.type == "fire") fire->push_back(a);
    else if (d.type == "smoke") smoke->push_back(a);
  }
}

}  // namespace

int main() {
  std::signal(SIGINT, onSignal);
  std::signal(SIGTERM, onSignal);

  char host[256] = {0};
  gethostname(host, sizeof host - 1);
  const std::string wid = envStr("WORKER_ID", host);
  const std::string brokers = envStr("KAFKA_BROKERS", "kafka:9092");
  const std::string dir = envStr("CLIPS_DIR", "/clips");
  const double sample_fps = envDouble("SAMPLE_FPS", 6);
  const double hb_s = envDouble("HEARTBEAT_INTERVAL", 5);

  // ---- clips ----
  std::map<std::string, Clip> clips;           // clip name -> data
  std::map<std::string, std::string> cam_clip; // camera -> clip name
  int snap_step = 15;
  {
    auto body = readFile(dir + "/cameras.json");
    if (!body) {
      LOGE("%s/cameras.json not found (run tools/demo/annotate_videos.py)", dir.c_str());
      return 2;
    }
    auto j = json::parse(*body);
    snap_step = j.value("snapshot_step", 15);
    for (auto& [cam, name] : j.at("cameras").items()) {
      const std::string n = name.get<std::string>();
      if (!clips.count(n)) {
        auto c = loadClip(dir, n);
        if (!c) {
          LOGE("cannot load clip %s", n.c_str());
          return 2;
        }
        clips.emplace(n, std::move(*c));
      }
      cam_clip[cam] = n;
    }
  }
  size_t with_metrics = 0;
  for (auto& [n, c] : clips) with_metrics += c.metrics.empty() ? 0 : 1;
  S3Client s3(s3ConfigFromEnv());
  LOGI("[%s] replay worker: %zu cameras with footage, %zu with CUDA pixel metrics, sampling %.1f fps, evidence -> s3://%s (%s:%d), kafka=%s",
       wid.c_str(), cam_clip.size(), with_metrics, sample_fps, s3.config().bucket.c_str(), s3.config().host.c_str(), s3.config().port, brokers.c_str());
  if (!s3.valid()) LOGW("S3_ACCESS_KEY/S3_SECRET_KEY not set: alerts will be sent WITHOUT evidence");
  if (with_metrics < clips.size()) LOGW("some feeds have no metrics.json: the HMM then sees confidence and growth only (no flicker/drift evidence)");

  for (int i = 0; i < 60 && s3.valid() && !g_stop; ++i) {  // MinIO may still be starting
    std::string err;
    if (s3.ensureBucket(&err)) break;
    if (i % 5 == 0) LOGW("object storage not ready yet: %s", err.c_str());
    std::this_thread::sleep_for(std::chrono::seconds(2));
  }
  KafkaProducer producer(brokers, "replay-" + wid);
  if (!producer.valid()) return 2;

  // ---- assignment (same protocol as fs_core: fs.assignments partition 0 from the beginning, filter by own key) ----
  std::mutex m;
  std::vector<std::string> cameras;
  std::thread sub([&] {
    KafkaConsumer c(ConsumerOptions{.brokers = brokers,
                                    .group_id = "replay-" + wid,
                                    .client_id = "replay-" + wid,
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

  std::map<std::string, an::Analyzer> analyzers;  // one fire tracker + one smoke tracker per camera
  const int64_t tick_ms = static_cast<int64_t>(1000.0 / sample_fps);
  int64_t next_hb = 0;

  while (!g_stop) {
    const int64_t t0 = steadyMs();
    std::vector<std::string> snap;
    {
      std::lock_guard<std::mutex> lk(m);
      snap = cameras;
    }

    if (t0 >= next_hb) {
      // gpu_util -1 = "cannot read": there is no GPU behind this worker
      producer.produce(kTopicHeartbeats, wid, makeHeartbeatJson(wid, nowMs() / 1000.0, static_cast<int>(snap.size()), -1, 0));
      next_hb = t0 + static_cast<int64_t>(hb_s * 1000);
    }

    const int64_t wall = nowMs();
    for (const auto& cam : snap) {
      auto cc = cam_clip.find(cam);
      if (cc == cam_clip.end()) continue;
      const Clip& clip = clips.at(cc->second);
      // Same rule as the dashboard's clipSync.ts: wall clock + a per-camera phase, modulo the clip length.
      int64_t cam_no = 0;
      for (char ch : cam)
        if (ch >= '0' && ch <= '9') cam_no = cam_no * 10 + (ch - '0');
      const int64_t pos = (wall + (cam_no * 2711) % clip.duration_ms) % clip.duration_ms;
      const size_t fi = std::min<size_t>(clip.frames.size() - 1, static_cast<size_t>(pos * clip.fps / 1000.0));

      std::vector<an::Detection> fire, smoke;
      toAnalyticsInput(clip, fi, &fire, &smoke);
      auto& analyzer = analyzers[cam];
      for (const auto& ev : analyzer.step(wall, clip.width, clip.height, fire, smoke)) {
        const auto& tm = ev.m;
        if (ev.kind == an::TrackEvent::Ended) {
          LOGI("ENDED %s %s track=%d lasted %.1fs peak area %.2f%%", cam.c_str(), an::clsName(tm.cls), tm.id, tm.duration_s, tm.peak_area_frac * 100);
          continue;
        }
        Alert alert;
        alert.camera_id = cam;
        alert.type = an::clsName(tm.cls);
        alert.severity = ev.severity;
        alert.confidence = std::max(0.0, std::min(1.0, tm.conf));
        alert.ts_ms = wall;
        alert.event = ev.kind == an::TrackEvent::Alert ? "alert" : "escalation";
        alert.has_box = true;
        alert.bx = std::max(0.0, tm.box.x);
        alert.by = std::max(0.0, tm.box.y);
        alert.bw = std::min(tm.box.w, 1.0 - alert.bx);
        alert.bh = std::min(tm.box.h, 1.0 - alert.by);
        alert.metrics = {true, tm.id, tm.area_frac, tm.area_px, tm.peak_area_frac, tm.duration_s, tm.growth_pct_s, tm.spread_px_s, tm.posterior, tm.motion};

        // evidence: the snapshot of (about) this frame, stored in object storage BEFORE the alert is published
        if (s3.valid()) {
          char name[32];
          std::snprintf(name, sizeof name, "%06zu.jpg", (fi / snap_step) * snap_step);
          auto jpg = readFile(dir + "/" + clip.name + ".snap/" + name);
          if (jpg) {
            const std::string key = "evidence/" + cam + "/" + std::to_string(wall) + "-" + alert.type + ".jpg";
            std::string err;
            if (s3.put(key, *jpg, "image/jpeg", &err)) alert.evidence_key = key;
            else LOGW("evidence upload failed (%s): %s", key.c_str(), err.c_str());
          } else {
            LOGW("no snapshot for %s frame %zu", clip.name.c_str(), fi);
          }
        }
        LOGI("%s %s %s %s track=%d conf=%.2f P(real)=%.3f area=%.2f%% growth=%+.0f%%/s spread=%+.1fpx/s dur=%.1fs evidence=%s",
             alert.event == "alert" ? "ALERT" : "ESCALATION", cam.c_str(), alert.type.c_str(), alert.severity.c_str(), tm.id, alert.confidence,
             tm.posterior, tm.area_frac * 100, tm.growth_pct_s, tm.spread_px_s, tm.duration_s, alert.evidence_key.empty() ? "-" : alert.evidence_key.c_str());
        producer.produce(kTopicDetections, alert.camera_id, makeDetectionJson(alert, wid));
      }
    }

    const int64_t spent = steadyMs() - t0;
    if (spent < tick_ms) std::this_thread::sleep_for(std::chrono::milliseconds(tick_ms - spent));
  }
  g_stop = true;
  sub.join();
  return 0;
}
