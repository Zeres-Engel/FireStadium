#include "core/config.h"

#include <unistd.h>

#include <stdexcept>

#include <fstream>
#include <nlohmann/json.hpp>

#include "fs/util.h"

namespace fs {



Config Config::fromEnv() {
  Config c;

  char host[256] = {0};
  gethostname(host, sizeof host - 1);
  c.worker_id = envStr("WORKER_ID", host);

  c.kafka_brokers = envStr("KAFKA_BROKERS", c.kafka_brokers);

  c.cameras_per_gpu = envInt("CAMERAS_PER_GPU", c.cameras_per_gpu);
  c.heartbeat_interval_s = envDouble("HEARTBEAT_INTERVAL", c.heartbeat_interval_s);
  c.gpu_id = envInt("GPU_ID", c.gpu_id);

  c.uri_template = envStr("RTSP_URI_TEMPLATE", "");
  std::string uri_file = envStr("CAMERA_URI_FILE", "");
  if (!uri_file.empty()) {
    try {
      std::ifstream f(uri_file);
      if (!f) throw std::runtime_error("cannot open file");
      nlohmann::json j = nlohmann::json::parse(f);
      for (auto it = j.begin(); it != j.end(); ++it) c.uri_map[it.key()] = it.value().get<std::string>();
      LOGI("loaded %zu camera URIs from %s", c.uri_map.size(), uri_file.c_str());
    } catch (const std::exception& e) {
      LOGE("CAMERA_URI_FILE (%s) error: %s", uri_file.c_str(), e.what());
    }
  }

  c.models_root = envStr("MODELS_DIR", c.models_root);
  c.model_name = envStr("MODEL_NAME", c.model_name);
  c.model_arch = toLower(envStr("MODEL_ARCH", c.model_arch));
  c.pgie_template = envStr("PGIE_TEMPLATE", "/opt/core/config/pgie_" + c.model_arch + ".txt.in");
  c.parser_lib = envStr("PARSER_LIB", c.parser_lib);
  c.pgie_config = envStr("PGIE_CONFIG", "");
  c.input_size = envInt("INPUT_SIZE", c.input_size);
  c.network_mode = envInt("NETWORK_MODE", c.network_mode);
  c.detect_threshold = envDouble("DETECT_THRESHOLD", c.detect_threshold);
  c.infer_interval = envInt("INFER_INTERVAL", c.infer_interval);
  c.batch_size = envInt("BATCH_SIZE", c.cameras_per_gpu);
  c.mux_width = envInt("MUX_WIDTH", c.mux_width);
  c.mux_height = envInt("MUX_HEIGHT", c.mux_height);
  c.mux_timeout_us = envInt("MUX_TIMEOUT_US", c.mux_timeout_us);
  c.mux_live = envInt("MUX_LIVE", 1) != 0;
  c.rtsp_reconnect_s = envInt("RTSP_RECONNECT_S", c.rtsp_reconnect_s);
  c.rtsp_latency_ms = envInt("RTSP_LATENCY_MS", c.rtsp_latency_ms);
  c.rtsp_tcp = envInt("RTSP_TCP", 1) != 0;
  c.drop_frame_interval = envInt("DROP_FRAME_INTERVAL", c.drop_frame_interval);
  c.offline_after_s = envInt("OFFLINE_AFTER_S", c.offline_after_s);

  auto fl = splitCsv(envStr("FIRE_LABELS", "fire"));
  auto sl = splitCsv(envStr("SMOKE_LABELS", "smoke"));
  auto pl = splitCsv(envStr("FLARE_LABELS", "flare"));
  if (!fl.empty()) c.fire_labels = fl;
  if (!sl.empty()) c.smoke_labels = sl;
  if (!pl.empty()) c.flare_labels = pl;
  for (auto& s : c.fire_labels) s = toLower(s);
  for (auto& s : c.smoke_labels) s = toLower(s);
  for (auto& s : c.flare_labels) s = toLower(s);

  c.min_conf = envDouble("MIN_CONF", c.min_conf);
  c.box_fps = envDouble("BOX_FPS", c.box_fps);
  c.confirm_hits = envInt("CONFIRM_HITS", c.confirm_hits);
  c.confirm_window_ms = envInt("CONFIRM_WINDOW_MS", c.confirm_window_ms);
  c.cooldown_ms = envInt("COOLDOWN_MS", c.cooldown_ms);

  // batch must not exceed the camera/card cap
  if (c.batch_size > c.cameras_per_gpu) c.batch_size = c.cameras_per_gpu;
  if (c.batch_size < 1) c.batch_size = 1;
  return c;
}

std::string Config::resolveUri(const std::string& id) const {
  auto it = uri_map.find(id);
  if (it != uri_map.end()) return it->second;
  if (uri_template.empty()) return "";
  std::string u = uri_template;
  const std::string key = "{id}";
  for (size_t p = u.find(key); p != std::string::npos; p = u.find(key, p + id.size()))
    u.replace(p, key.size(), id);
  return u;
}

}  // namespace fs
