#include <glib.h>
#include <gst/gst.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "core/engine.h"
#include "fs/util.h"
#include "gstnvdsmeta.h"

namespace fs {

namespace {

#define NVMM_FEATURE "memory:NVMM"

bool hasProp(GObject* o, const char* name) {
  return g_object_class_find_property(G_OBJECT_GET_CLASS(o), name) != nullptr;
}

bool startsWith(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }

class DeepStreamEngine final : public Engine {
 public:
  explicit DeepStreamEngine(const Config& cfg)
      : cfg_(cfg),
        // One slot per camera the card may hold. The slot count is the camera cap, NOT the engine batch size: the muxer
        // simply forms several batches when more cameras than `batch` deliver frames at the same time.
        slots_(static_cast<size_t>(cfg.cameras_per_gpu)),
        last_frame_(new std::atomic<int64_t>[cfg.cameras_per_gpu]),
        box_last_ms_(static_cast<size_t>(cfg.cameras_per_gpu), 0),
        box_had_(static_cast<size_t>(cfg.cameras_per_gpu), 0) {
    for (int i = 0; i < cfg.cameras_per_gpu; ++i) last_frame_[i] = 0;
  }
  ~DeepStreamEngine() override { stop(); }

  bool start() override;
  void stop() override;
  bool addSource(const std::string& camera_id, const std::string& uri) override;
  void removeSource(const std::string& camera_id) override;

  int sourceCount() const override {
    std::lock_guard<std::mutex> lk(m_);
    return static_cast<int>(by_cam_.size());
  }
  int offlineCount() const override;
  bool fatal() const override { return fatal_.load(); }
  uint64_t framesTotal() const override { return frames_.load(); }
  std::string stateInfo() const override;

 private:
  struct Slot {
    bool used = false;
    std::string cam;
    GstElement* bin = nullptr;
    int64_t added_ms = 0;
  };
  struct Task {
    DeepStreamEngine* self;
    int slot;
    std::string uri;
  };

  // ---- runs in the GMainLoop thread (every add/remove of GStreamer elements goes through here) ----
  static gboolean doAdd(gpointer p);
  static gboolean doRemove(gpointer p);
  static void onPadAdded(GstElement* src, GstPad* pad, gpointer bin);
  static gboolean onBus(GstBus*, GstMessage* msg, gpointer self);
  static GstPadProbeReturn onBatch(GstPad*, GstPadProbeInfo* info, gpointer self);

  void createSource(int slot, const std::string& uri);
  void destroySource(int slot);
  void handleBatch(NvDsBatchMeta* bm);
  int classify(const char* label) const;  // alert type index (fire/smoke/flare) or -1

  Config cfg_;
  mutable std::mutex m_;
  std::vector<Slot> slots_;
  std::map<std::string, int> by_cam_;
  std::unique_ptr<std::atomic<int64_t>[]> last_frame_;  // steady ms of the most recent frame per slot
  // Live-view box throttling, touched only by the nvinfer src-pad probe thread (no lock needed).
  std::vector<int64_t> box_last_ms_;  // steady ms of the last emitted box message per slot
  std::vector<char> box_had_;         // the last emitted message had boxes (so an empty one must follow to clear)

  GstElement *pipeline_ = nullptr, *mux_ = nullptr, *pgie_ = nullptr;
  GMainLoop* loop_ = nullptr;
  std::thread loop_thr_;
  std::atomic<bool> fatal_{false}, running_{false};
  std::atomic<uint64_t> frames_{0};
};

// ---------------------------------------------------------------- startup

bool DeepStreamEngine::start() {
  gst_init(nullptr, nullptr);

  pipeline_ = gst_pipeline_new("fs-core");
  mux_ = gst_element_factory_make("nvstreammux", "mux");
  pgie_ = gst_element_factory_make("nvinfer", "pgie");
  GstElement* sink = gst_element_factory_make("fakesink", "sink");
  if (!pipeline_ || !mux_ || !pgie_ || !sink) {
    LOGE("[ds] missing DeepStream plugin (nvstreammux/nvinfer/fakesink) — running inside the DeepStream image?");
    return false;
  }

  g_object_set(mux_, "batch-size", cfg_.batch_size, "width", cfg_.mux_width, "height", cfg_.mux_height,
               "batched-push-timeout", cfg_.mux_timeout_us, "live-source", cfg_.mux_live ? TRUE : FALSE,
               "gpu-id", cfg_.gpu_id,
               "nvbuf-memory-type", 0, nullptr);
  g_object_set(pgie_, "config-file-path", cfg_.pgie_config.c_str(), "batch-size", cfg_.batch_size,
               "gpu-id", cfg_.gpu_id, nullptr);
  g_object_set(sink, "sync", FALSE, "async", FALSE, "qos", FALSE, nullptr);

  gst_bin_add_many(GST_BIN(pipeline_), mux_, pgie_, sink, nullptr);
  if (!gst_element_link_many(mux_, pgie_, sink, nullptr)) {
    LOGE("[ds] cannot link mux -> nvinfer -> sink");
    return false;
  }

  GstPad* pad = gst_element_get_static_pad(pgie_, "src");
  gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER, &DeepStreamEngine::onBatch, this, nullptr);
  gst_object_unref(pad);

  GstBus* bus = gst_pipeline_get_bus(GST_PIPELINE(pipeline_));
  gst_bus_add_watch(bus, &DeepStreamEngine::onBus, this);
  gst_object_unref(bus);

  loop_ = g_main_loop_new(nullptr, FALSE);
  loop_thr_ = std::thread([this] { g_main_loop_run(loop_); });

  // PLAYING with no sources yet: nvinfer loads/builds the TensorRT engine at this step (may take a few minutes the first time)
  if (gst_element_set_state(pipeline_, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
    LOGE("[ds] pipeline failed to reach PLAYING (see the nvinfer/model log above)");
    return false;
  }
  running_ = true;
  LOGI("[ds] pipeline running: batch=%d, mux=%dx%d, pgie=%s", cfg_.batch_size, cfg_.mux_width,
       cfg_.mux_height, cfg_.pgie_config.c_str());
  return true;
}

void DeepStreamEngine::stop() {
  if (!pipeline_) return;
  running_ = false;
  gst_element_set_state(pipeline_, GST_STATE_NULL);
  if (loop_) g_main_loop_quit(loop_);
  if (loop_thr_.joinable()) loop_thr_.join();
  if (loop_) {
    g_main_loop_unref(loop_);
    loop_ = nullptr;
  }
  gst_object_unref(pipeline_);
  pipeline_ = nullptr;
}

// ---------------------------------------------------------------- add / remove sources

bool DeepStreamEngine::addSource(const std::string& cam, const std::string& uri) {
  int slot = -1;
  {
    std::lock_guard<std::mutex> lk(m_);
    if (by_cam_.count(cam)) return false;
    for (size_t i = 0; i < slots_.size(); ++i)
      if (!slots_[i].used) { slot = static_cast<int>(i); break; }
    if (slot < 0) return false;  // out of slots = hit the camera/card cap
    slots_[slot].used = true;
    slots_[slot].cam = cam;
    slots_[slot].bin = nullptr;
    slots_[slot].added_ms = steadyMs();
    by_cam_[cam] = slot;
    last_frame_[slot] = 0;
  }
  g_main_context_invoke(nullptr, &DeepStreamEngine::doAdd, new Task{this, slot, uri});
  return true;
}

void DeepStreamEngine::removeSource(const std::string& cam) {
  int slot = -1;
  {
    std::lock_guard<std::mutex> lk(m_);
    auto it = by_cam_.find(cam);
    if (it == by_cam_.end()) return;
    slot = it->second;
    by_cam_.erase(it);  // the slot stays "used" until removal completes, to avoid reuse before the mux pad is released
  }
  g_main_context_invoke(nullptr, &DeepStreamEngine::doRemove, new Task{this, slot, ""});
}

gboolean DeepStreamEngine::doAdd(gpointer p) {
  std::unique_ptr<Task> t(static_cast<Task*>(p));
  t->self->createSource(t->slot, t->uri);
  return G_SOURCE_REMOVE;
}

gboolean DeepStreamEngine::doRemove(gpointer p) {
  std::unique_ptr<Task> t(static_cast<Task*>(p));
  t->self->destroySource(t->slot);
  return G_SOURCE_REMOVE;
}

void DeepStreamEngine::onPadAdded(GstElement*, GstPad* pad, gpointer bin) {
  GstCaps* caps = gst_pad_query_caps(pad, nullptr);
  const GstStructure* s = gst_caps_get_structure(caps, 0);
  const gchar* name = gst_structure_get_name(s);
  GstCapsFeatures* f = gst_caps_get_features(caps, 0);
  if (!std::strncmp(name, "video", 5)) {
    if (gst_caps_features_contains(f, NVMM_FEATURE)) {
      GstPad* ghost = gst_element_get_static_pad(GST_ELEMENT(bin), "src");
      if (!gst_ghost_pad_set_target(GST_GHOST_PAD(ghost), pad))
        LOGE("[ds] cannot attach the source ghost pad");
      gst_object_unref(ghost);
    } else {
      LOGE("[ds] decoder does not output NVMM memory — check NVDEC / that NVIDIA_DRIVER_CAPABILITIES includes 'video'");
    }
  }
  gst_caps_unref(caps);
}

void DeepStreamEngine::createSource(int slot, const std::string& uri) {
  gchar* bname = g_strdup_printf("src-bin-%02d", slot);
  GstElement* bin = gst_bin_new(bname);
  g_free(bname);
  // Source added when the pipeline is already PLAYING: asynchronous child elements (the internal fakesink of nvurisrcbin)
  // must complete their state change inside this bin; otherwise they get stuck in preroll (PAUSED), blocking
  // the decode thread too, and the pipeline stalls after a few frames.
  if (bin) g_object_set(bin, "async-handling", TRUE, nullptr);
  GstElement* src = gst_element_factory_make("nvurisrcbin", nullptr);
  if (!bin || !src) {
    LOGE("[ds] cannot create nvurisrcbin (slot %d)", slot);
    return;
  }

  g_object_set(src, "uri", uri.c_str(), nullptr);
  // Video only: drop the audio branch (saves bandwidth/CPU; an undecodable audio track once jammed
  // the demuxer and blocked the video too).
  if (hasProp(G_OBJECT(src), "disable-audio")) g_object_set(src, "disable-audio", TRUE, nullptr);
  if (hasProp(G_OBJECT(src), "gpu-id")) g_object_set(src, "gpu-id", cfg_.gpu_id, nullptr);
  if (startsWith(uri, "rtsp://")) {
    if (hasProp(G_OBJECT(src), "rtsp-reconnect-interval"))
      g_object_set(src, "rtsp-reconnect-interval", cfg_.rtsp_reconnect_s, nullptr);
    if (hasProp(G_OBJECT(src), "rtsp-reconnect-attempts"))
      g_object_set(src, "rtsp-reconnect-attempts", -1, nullptr);  // retry indefinitely
    if (hasProp(G_OBJECT(src), "latency")) g_object_set(src, "latency", cfg_.rtsp_latency_ms, nullptr);
    if (cfg_.rtsp_tcp && hasProp(G_OBJECT(src), "select-rtp-protocol"))
      g_object_set(src, "select-rtp-protocol", 4, nullptr);  // TCP: more stable than UDP over NVR/WAN
  } else if (hasProp(G_OBJECT(src), "file-loop")) {
    g_object_set(src, "file-loop", TRUE, nullptr);  // file source (testing) loops forever like a live stream
  }
  if (cfg_.drop_frame_interval > 0 && hasProp(G_OBJECT(src), "drop-frame-interval"))
    g_object_set(src, "drop-frame-interval", cfg_.drop_frame_interval, nullptr);

  gst_bin_add(GST_BIN(bin), src);
  g_signal_connect(src, "pad-added", G_CALLBACK(&DeepStreamEngine::onPadAdded), bin);
  if (!gst_element_add_pad(bin, gst_ghost_pad_new_no_target("src", GST_PAD_SRC))) {
    LOGE("[ds] cannot add ghost pad");
    gst_object_unref(bin);
    return;
  }

  gst_bin_add(GST_BIN(pipeline_), bin);

  gchar* pname = g_strdup_printf("sink_%u", slot);
#if GST_CHECK_VERSION(1, 20, 0)
  GstPad* sinkpad = gst_element_request_pad_simple(mux_, pname);
#else
  GstPad* sinkpad = gst_element_get_request_pad(mux_, pname);
#endif
  g_free(pname);
  GstPad* srcpad = gst_element_get_static_pad(bin, "src");
  bool linked = sinkpad && srcpad && gst_pad_link(srcpad, sinkpad) == GST_PAD_LINK_OK;
  if (srcpad) gst_object_unref(srcpad);
  if (sinkpad) gst_object_unref(sinkpad);
  if (!linked) {
    LOGE("[ds] cannot link source slot %d to nvstreammux", slot);
    gst_bin_remove(GST_BIN(pipeline_), bin);
    return;
  }

  {
    std::lock_guard<std::mutex> lk(m_);
    slots_[slot].bin = bin;
  }
  gst_element_sync_state_with_parent(bin);
  LOGI("[ds] + %s (slot %d) <- %s", slots_[slot].cam.c_str(), slot, uri.c_str());
}

void DeepStreamEngine::destroySource(int slot) {
  GstElement* bin = nullptr;
  std::string cam;
  {
    std::lock_guard<std::mutex> lk(m_);
    bin = slots_[slot].bin;
    cam = slots_[slot].cam;
  }
  if (bin) {
    GstStateChangeReturn r = gst_element_set_state(bin, GST_STATE_NULL);
    if (r == GST_STATE_CHANGE_SUCCESS || r == GST_STATE_CHANGE_NO_PREROLL) {
      gchar* pname = g_strdup_printf("sink_%u", slot);
      GstPad* sinkpad = gst_element_get_static_pad(mux_, pname);
      g_free(pname);
      if (sinkpad) {
        gst_pad_send_event(sinkpad, gst_event_new_flush_stop(FALSE));
        gst_element_release_request_pad(mux_, sinkpad);
        gst_object_unref(sinkpad);
      }
      gst_bin_remove(GST_BIN(pipeline_), bin);
    } else {
      LOGE("[ds] cannot stop source slot %d", slot);
    }
  }
  {
    std::lock_guard<std::mutex> lk(m_);
    slots_[slot] = Slot{};
  }
  LOGI("[ds] - %s (slot %d)", cam.c_str(), slot);
}

// ---------------------------------------------------------------- bus / watchdog

gboolean DeepStreamEngine::onBus(GstBus*, GstMessage* msg, gpointer self) {
  auto* e = static_cast<DeepStreamEngine*>(self);
  switch (GST_MESSAGE_TYPE(msg)) {
    case GST_MESSAGE_ERROR: {
      GError* err = nullptr;
      gchar* dbg = nullptr;
      gst_message_parse_error(msg, &err, &dbg);
      const gchar* from = GST_OBJECT_NAME(msg->src);
      bool core_element = from && (!std::strcmp(from, "pgie") || !std::strcmp(from, "mux") ||
                                   !std::strcmp(from, "sink"));
      LOGE("[ds] error from %s: %s (%s)", from ? from : "?", err ? err->message : "?", dbg ? dbg : "");
      if (core_element) {
        e->fatal_ = true;  // main exits with a non-zero code so the orchestrator restarts it
      }
      // error in a single source: nvurisrcbin reconnects by itself; the offlineCount() watchdog will report that camera
      if (err) g_error_free(err);
      g_free(dbg);
      break;
    }
    case GST_MESSAGE_EOS:
      LOGW("[ds] EOS from %s", GST_OBJECT_NAME(msg->src));
      break;
    case GST_MESSAGE_WARNING: {
      GError* err = nullptr;
      gst_message_parse_warning(msg, &err, nullptr);
      LOGW("[ds] warning from %s: %s", GST_OBJECT_NAME(msg->src), err ? err->message : "?");
      if (err) g_error_free(err);
      break;
    }
    default:
      break;
  }
  return TRUE;
}

std::string DeepStreamEngine::stateInfo() const {
  if (!pipeline_) return "NONE";
  GstState cur = GST_STATE_NULL, pend = GST_STATE_NULL;
  gst_element_get_state(pipeline_, &cur, &pend, 0);
  std::string s = gst_element_state_get_name(cur);
  if (pend != GST_STATE_VOID_PENDING) s += std::string("->") + gst_element_state_get_name(pend);
  return s;
}

int DeepStreamEngine::offlineCount() const {
  int64_t now = steadyMs();
  int64_t limit = static_cast<int64_t>(cfg_.offline_after_s) * 1000;
  int n = 0;
  std::lock_guard<std::mutex> lk(m_);
  for (size_t i = 0; i < slots_.size(); ++i) {
    if (!slots_[i].used || !by_cam_.count(slots_[i].cam)) continue;
    int64_t ref = std::max<int64_t>(last_frame_[i].load(), slots_[i].added_ms);
    if (now - ref > limit) ++n;
  }
  return n;
}

// ---------------------------------------------------------------- probe: reads nvinfer results

GstPadProbeReturn DeepStreamEngine::onBatch(GstPad*, GstPadProbeInfo* info, gpointer self) {
  auto* buf = static_cast<GstBuffer*>(info->data);
  NvDsBatchMeta* bm = gst_buffer_get_nvds_batch_meta(buf);
  if (bm) static_cast<DeepStreamEngine*>(self)->handleBatch(bm);
  return GST_PAD_PROBE_OK;
}

// System alert types; the order matches the index returned by classify().
constexpr const char* kAlertTypes[] = {"fire", "smoke", "flare"};
constexpr int kNumAlertTypes = 3;

/** Maps a model label -> alert type (index in kAlertTypes), -1 if it matches none. */
int DeepStreamEngine::classify(const char* label) const {
  if (!label) return -1;
  std::string l = toLower(label);
  for (auto& f : cfg_.fire_labels)
    if (l == f) return 0;
  for (auto& s : cfg_.smoke_labels)
    if (l == s) return 1;
  for (auto& s : cfg_.flare_labels)
    if (l == s) return 2;
  return -1;
}

void DeepStreamEngine::handleBatch(NvDsBatchMeta* bm) {
  const int64_t steady = steadyMs();
  const int64_t wall = nowMs();

  // get the camera names of the slots in the batch under a single lock
  std::vector<std::string> cams(slots_.size());
  {
    std::lock_guard<std::mutex> lk(m_);
    for (size_t i = 0; i < slots_.size(); ++i)
      if (slots_[i].used && by_cam_.count(slots_[i].cam)) cams[i] = slots_[i].cam;
  }

  for (NvDsMetaList* lf = bm->frame_meta_list; lf; lf = lf->next) {
    auto* fm = static_cast<NvDsFrameMeta*>(lf->data);
    const size_t slot = fm->pad_index;
    if (slot >= cams.size()) continue;
    last_frame_[slot] = steady;
    ++frames_;
    if (cams[slot].empty() || (!handler_ && !box_handler_)) continue;

    // Merge per frame: take the best detection of each type so one frame counts as only 1 "hit"
    float best_conf[kNumAlertTypes] = {}, best_area[kNumAlertTypes] = {};
    bool seen[kNumAlertTypes] = {};
    const float fw = std::max(1.0f, float(fm->source_frame_width)), fh = std::max(1.0f, float(fm->source_frame_height));
    const float frame_area = fw * fh;
    // The live-view stream is throttled to box_fps per camera; the boxes are collected only on frames that will be sent.
    const bool want_boxes =
        box_handler_ && cfg_.box_fps > 0 && (steady - box_last_ms_[slot]) >= int64_t(1000.0 / cfg_.box_fps);
    FrameBoxes fb;

    for (NvDsMetaList* lo = fm->obj_meta_list; lo; lo = lo->next) {
      auto* o = static_cast<NvDsObjectMeta*>(lo->data);
      const int k = classify(o->obj_label);
      if (k < 0) continue;
      if (o->confidence < cfg_.min_conf) continue;
      if (o->confidence > best_conf[k]) {
        best_conf[k] = o->confidence;
        best_area[k] = (o->rect_params.width * o->rect_params.height) / frame_area;
      }
      seen[k] = true;
      if (want_boxes) {
        // rect_params are in the muxer's output resolution (source_frame_* = original); normalise by the muxer size
        FrameBox b;
        b.type = kAlertTypes[k];
        b.conf = o->confidence;
        const float mw = float(cfg_.mux_width), mh = float(cfg_.mux_height);
        b.x = std::clamp(o->rect_params.left / mw, 0.0f, 1.0f);
        b.y = std::clamp(o->rect_params.top / mh, 0.0f, 1.0f);
        b.w = std::clamp(o->rect_params.width / mw, 0.0f, 1.0f - b.x);
        b.h = std::clamp(o->rect_params.height / mh, 0.0f, 1.0f - b.y);
        if (b.w > 0 && b.h > 0) fb.boxes.push_back(std::move(b));
      }
    }
    if (want_boxes && (!fb.boxes.empty() || box_had_[slot])) {
      fb.camera_id = cams[slot];
      fb.ts_ms = wall;
      box_had_[slot] = fb.boxes.empty() ? 0 : 1;
      box_last_ms_[slot] = steady;
      box_handler_(fb);
    } else if (want_boxes) {
      box_last_ms_[slot] = steady;  // nothing to say; still honour the interval
    }
    if (!handler_) continue;
    for (int k = 0; k < kNumAlertTypes; ++k) {
      if (!seen[k]) continue;
      RawDetection d;
      d.camera_id = cams[slot];
      d.type = kAlertTypes[k];
      d.confidence = best_conf[k];
      d.area_ratio = best_area[k];
      d.ts_ms = wall;
      handler_(d);
    }
  }
}

}  // namespace

std::unique_ptr<Engine> makeDeepStreamEngine(const Config& cfg) {
  return std::make_unique<DeepStreamEngine>(cfg);
}

}  // namespace fs
