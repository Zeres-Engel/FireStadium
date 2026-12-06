// fs_analyze — computes the per-detection pixel statistics (fire area, flicker, smoke area, drift) of a recorded clip with the
// CUDA metrics engine. It is the offline twin of what the core engine does on the live frames:
//
//   fs_analyze --video clip.mp4 --boxes clip.boxes.json --out clip.metrics.json
//
// The video is decoded with the same GStreamer/NVDEC elements the core uses (nvv4l2decoder + nvvideoconvert), every frame is
// handed to the GPU, and for each detection of that frame (boxes.json) five counters are produced:
//   [roi_px, fire_px, fire_motion_px, smoke_px, smoke_motion_px]      (-1 for the motion counters on the very first frame)
#include <glib.h>
#include <gst/app/gstappsink.h>
#include <gst/gst.h>
#include <gst/video/video.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>
#include <string>
#include <vector>

#include "an/metrics.h"

using nlohmann::json;
using namespace fs::an::cuda;

int main(int argc, char** argv) {
  std::string video, boxes_path, out_path;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--video" && i + 1 < argc) video = argv[++i];
    else if (a == "--boxes" && i + 1 < argc) boxes_path = argv[++i];
    else if (a == "--out" && i + 1 < argc) out_path = argv[++i];
  }
  if (video.empty() || boxes_path.empty() || out_path.empty()) {
    std::fprintf(stderr, "usage: fs_analyze --video clip.mp4 --boxes clip.boxes.json --out clip.metrics.json\n");
    return 2;
  }
  json boxes;
  {
    std::ifstream f(boxes_path);
    if (!f) { std::fprintf(stderr, "cannot read %s\n", boxes_path.c_str()); return 2; }
    f >> boxes;
  }
  const auto& frames_boxes = boxes.at("frames");

  gst_init(&argc, &argv);
  const std::string desc = "filesrc location=\"" + video + "\" ! qtdemux ! h264parse ! nvv4l2decoder ! nvvideoconvert ! "
                           "video/x-raw,format=RGBA ! appsink name=sink sync=false max-buffers=4 drop=false";
  GError* err = nullptr;
  GstElement* pipe = gst_parse_launch_full(desc.c_str(), nullptr, GST_PARSE_FLAG_FATAL_ERRORS, &err);
  if (!pipe) {
    std::fprintf(stderr, "pipeline: %s\n", err ? err->message : "?");
    return 2;
  }
  GstAppSink* sink = GST_APP_SINK(gst_bin_get_by_name(GST_BIN(pipe), "sink"));
  gst_element_set_state(pipe, GST_STATE_PLAYING);

  std::unique_ptr<MetricsEngine> eng;
  json frames_out = json::array();
  size_t idx = 0;
  double gpu_ms = 0;
  int W = 0, H = 0;
  const auto t0 = std::chrono::steady_clock::now();
  while (true) {
    GstSample* sample = gst_app_sink_try_pull_sample(sink, 10 * GST_SECOND);
    if (!sample) break;  // EOS (or a stall)
    GstCaps* caps = gst_sample_get_caps(sample);
    GstVideoInfo vi;
    gst_video_info_from_caps(&vi, caps);
    W = GST_VIDEO_INFO_WIDTH(&vi);
    H = GST_VIDEO_INFO_HEIGHT(&vi);
    const int stride = GST_VIDEO_INFO_PLANE_STRIDE(&vi, 0);
    if (!eng) {
      eng = std::make_unique<MetricsEngine>(W, H, 256);
      if (!eng->ok()) { std::fprintf(stderr, "cuda: %s\n", eng->error()); return 2; }
    }
    GstBuffer* buf = gst_sample_get_buffer(sample);
    GstMapInfo map;
    gst_buffer_map(buf, &map, GST_MAP_READ);

    std::vector<Roi> rois;
    if (idx < frames_boxes.size()) {
      for (const auto& d : frames_boxes[idx]) {
        const int x = std::clamp(int(d.at("x").get<double>() * W), 0, W - 1), y = std::clamp(int(d.at("y").get<double>() * H), 0, H - 1);
        const int x1 = std::clamp(int((d.at("x").get<double>() + d.at("w").get<double>()) * W + 0.999), x + 1, W);
        const int y1 = std::clamp(int((d.at("y").get<double>() + d.at("h").get<double>()) * H + 0.999), y + 1, H);
        rois.push_back({x, y, x1 - x, y1 - y});
      }
    }
    const bool first = !eng->hasHistory();
    std::vector<RoiMetrics> res(rois.size());
    Timing t;
    if (!eng->analyzeHost(map.data, stride, W, H, rois.data(), int(rois.size()), res.data(), &t)) {
      std::fprintf(stderr, "cuda: %s\n", eng->error());
      return 2;
    }
    gpu_ms += t.kernel_ms + t.h2d_ms;
    json fr = json::array();
    for (const auto& m : res)
      fr.push_back({m.roi_px, m.fire_px, first ? -1 : int(m.fire_motion_px), m.smoke_px, first ? -1 : int(m.smoke_motion_px)});
    frames_out.push_back(std::move(fr));
    gst_buffer_unmap(buf, &map);
    gst_sample_unref(sample);
    ++idx;
  }
  gst_element_set_state(pipe, GST_STATE_NULL);
  gst_object_unref(pipe);
  const double total_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

  if (idx != frames_boxes.size())
    std::fprintf(stderr, "WARNING: decoded %zu frames but boxes.json has %zu: metrics are not aligned with the detections\n", idx, frames_boxes.size());
  json out;
  out["width"] = W;
  out["height"] = H;
  out["frames"] = std::move(frames_out);
  out["fields"] = {"roi_px", "fire_px", "fire_motion_px", "smoke_px", "smoke_motion_px"};
  std::ofstream(out_path) << out.dump() << "\n";
  std::printf("%s: %zu frames %dx%d, gpu %.2f ms/frame (copy + kernels), wall %.1f s\n", video.c_str(), idx, W, H, idx ? gpu_ms / idx : 0.0, total_ms / 1000);
  return idx == frames_boxes.size() ? 0 : 1;
}
