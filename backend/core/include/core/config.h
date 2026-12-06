#pragma once
#include <map>
#include <string>
#include <vector>

namespace fs {

/** All configuration comes from environment variables (see docker-compose.yml). */
struct Config {
  std::string worker_id;

  // Kafka: broker list, comma-separated (KAFKA_BROKERS=kafka:9092)
  std::string kafka_brokers = "kafka:9092";

  // Sizing: 1 L4 card runs 96 cameras stably @ ~70% util => HARD CAP, the engine refuses to exceed it.
  int cameras_per_gpu = 96;
  double heartbeat_interval_s = 5;
  int gpu_id = 0;

  // camera id -> URI. CAMERA_URI_FILE takes priority (JSON {"cam-001":"rtsp://..."}), then RTSP_URI_TEMPLATE
  std::string uri_template;  // vd rtsp://nvr.local:554/{id}
  std::map<std::string, std::string> uri_map;

  // Model (D-FINE). Directory convention:  <models_root>/<model_name>/{model.onnx, labels.txt}
  // labels.txt: one class per line, in EXACTLY the training order (fire/smoke/flare model: fire, smoke, flare).
  std::string models_root = "/models";
  std::string model_name = "dfine_n_coco";
  std::string model_arch = "dfine";  // dfine (primary) | yolov8 (test/compatibility): selects template + parser
  std::string pgie_template;         // empty: /opt/core/config/pgie_<model_arch>.txt.in
  std::string parser_lib = "/opt/core/lib/libnvdsinfer_parsers.so";
  std::string pgie_config;        // empty: render from pgie_template; if PGIE_CONFIG is set: use that file as is
  std::string engine_file;        // (filled in by preparePgieConfig) TensorRT engine path, with the ONNX fingerprint
  int input_size = 640;           // D-FINE: square image, direct resize (aspect ratio not preserved)
  int network_mode = 2;           // 0=FP32 1=INT8 2=FP16 (L4/Ada runs FP16 very well)
  double detect_threshold = 0.30; // score threshold in the parser; filter more strictly with min_conf + temporal confirmation
  int infer_interval = 0;         // nvinfer `interval`: skip N batches between two inferences (reduces GPU load)

  std::string model_dir() const { return models_root + "/" + model_name; }

  // DeepStream
  int batch_size = 96;
  int mux_width = 1280;
  int mux_height = 720;
  int mux_timeout_us = 40000;     // batched-push-timeout
  bool mux_live = true;           // live-source: true for RTSP; false when testing with files (decoding is faster than real time)
  int rtsp_reconnect_s = 10;
  int rtsp_latency_ms = 200;
  bool rtsp_tcp = true;
  int drop_frame_interval = 0;    // 0 = process every frame; N = skip N frames between two processed frames
  int offline_after_s = 10;       // no frame within N seconds => camera offline

  // Model labels treated as fire / smoke (case-insensitive match)
  std::vector<std::string> fire_labels{"fire"};
  std::vector<std::string> smoke_labels{"smoke"};
  std::vector<std::string> flare_labels{"flare"};  // flares / smoke flares

  // Temporal confirmation: only report when >= confirm_hits frames have a detection within confirm_window_ms.
  double min_conf = 0.5;
  double box_fps = 5;  // per-camera rate of the live-view box stream (fs.boxes); 0 disables it
  int confirm_hits = 3;
  int confirm_window_ms = 3000;
  int cooldown_ms = 10000;

  static Config fromEnv();
  /** Returns "" if the URI cannot be derived. */
  std::string resolveUri(const std::string& camera_id) const;
};


}  // namespace fs
