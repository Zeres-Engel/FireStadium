// fs_cuda_check — correctness and speed of the CUDA metrics engine.
//   fs_cuda_check --selftest                 GPU result must equal the CPU reference EXACTLY (random frames, edge ROIs, odd sizes)
//   fs_cuda_check --bench [--iters N] [--json out.json]
//                                             kernel / transfer time per frame at 720p, 4K and 40 MP, one full-frame ROI and 16 ROIs
// Exit code 0 = ok. The numbers are measurements of THIS machine's GPU; they say nothing about other GPUs.
#include <cuda_runtime.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <nlohmann/json.hpp>
#include <random>
#include <string>
#include <vector>

#include "an/metrics.h"

using namespace fs::an::cuda;
using nlohmann::json;

namespace {

void fillFrame(std::vector<uint8_t>& f, int w, int h, std::mt19937& rng, bool structured) {
  std::uniform_int_distribution<int> byte(0, 255);
  for (auto& v : f) v = uint8_t(byte(rng));
  if (!structured) return;
  // blobs that exercise every rule: flame colours, white-hot cores, grey smoke, dark background
  std::uniform_int_distribution<int> px(0, std::max(1, w - 1)), py(0, std::max(1, h - 1)), sz(4, std::max(5, std::min(w, h) / 3));
  for (int b = 0; b < 40; ++b) {
    const int x0 = px(rng), y0 = py(rng), bw = sz(rng), bh = sz(rng), kind = b % 4;
    for (int y = y0; y < std::min(h, y0 + bh); ++y)
      for (int x = x0; x < std::min(w, x0 + bw); ++x) {
        uint8_t* p = &f[(size_t(y) * w + x) * 4];
        if (kind == 0) { p[0] = uint8_t(200 + byte(rng) % 56); p[1] = uint8_t(80 + byte(rng) % 120); p[2] = uint8_t(byte(rng) % 80); }
        else if (kind == 1) { p[0] = 250; p[1] = 230; p[2] = uint8_t(170 + byte(rng) % 80); }
        else if (kind == 2) { const int g = 90 + byte(rng) % 120; p[0] = uint8_t(g); p[1] = uint8_t(g + byte(rng) % 20); p[2] = uint8_t(g - byte(rng) % 15); }
        else { p[0] = p[1] = p[2] = uint8_t(byte(rng) % 40); }
        p[3] = 255;
      }
  }
}

int selftest() {
  struct Size { int w, h; };
  const Size sizes[] = {{1280, 720}, {1001, 333}, {64, 48}, {2048, 1152}};  // 1001 x 333: not a multiple of 4 -> scalar luma path
  std::mt19937 rng(7);
  int bad = 0;
  for (const auto& sz : sizes) {
    MetricsEngine eng(sz.w, sz.h, 64);
    if (!eng.ok()) { std::fprintf(stderr, "engine: %s\n", eng.error()); return 2; }
    std::vector<uint8_t> frame(size_t(sz.w) * sz.h * 4), prev, cur(size_t(sz.w) * sz.h);
    bool have_prev = false;
    for (int step = 0; step < 4; ++step) {
      fillFrame(frame, sz.w, sz.h, rng, true);
      std::vector<Roi> rois;
      rois.push_back({0, 0, sz.w, sz.h});                 // full frame
      rois.push_back({0, 0, 1, 1});                       // single pixel, corner
      rois.push_back({sz.w - 1, sz.h - 1, 1, 1});         // single pixel, opposite corner
      rois.push_back({0, sz.h / 2, sz.w, 1});             // one row
      rois.push_back({sz.w / 2, 0, 1, sz.h});             // one column
      std::uniform_int_distribution<int> rx(0, sz.w - 1), ry(0, sz.h - 1);
      for (int i = 0; i < 30; ++i) {
        Roi r;
        r.x = rx(rng); r.y = ry(rng);
        r.w = 1 + int(rng() % unsigned(sz.w - r.x)); r.h = 1 + int(rng() % unsigned(sz.h - r.y));
        rois.push_back(r);
      }
      std::vector<RoiMetrics> gpu(rois.size()), ref(rois.size());
      if (!eng.analyzeHost(frame.data(), sz.w * 4, sz.w, sz.h, rois.data(), int(rois.size()), gpu.data())) {
        std::fprintf(stderr, "analyze failed: %s\n", eng.error());
        return 2;
      }
      cpuRoiMetrics(frame.data(), sz.w * 4, sz.w, sz.h, have_prev ? prev.data() : nullptr, rois.data(), int(rois.size()), ref.data(), cur.data());
      for (size_t i = 0; i < rois.size(); ++i) {
        if (gpu[i].roi_px != ref[i].roi_px || gpu[i].fire_px != ref[i].fire_px || gpu[i].fire_motion_px != ref[i].fire_motion_px ||
            gpu[i].smoke_px != ref[i].smoke_px || gpu[i].smoke_motion_px != ref[i].smoke_motion_px) {
          std::fprintf(stderr, "MISMATCH %dx%d step %d roi %zu: gpu {%u %u %u %u %u} cpu {%u %u %u %u %u}\n", sz.w, sz.h, step, i, gpu[i].roi_px,
                       gpu[i].fire_px, gpu[i].fire_motion_px, gpu[i].smoke_px, gpu[i].smoke_motion_px, ref[i].roi_px, ref[i].fire_px,
                       ref[i].fire_motion_px, ref[i].smoke_px, ref[i].smoke_motion_px);
          ++bad;
        }
      }
      prev = cur;
      have_prev = true;
    }
    std::printf("selftest %4dx%-4d : 4 frames x 35 ROIs %s\n", sz.w, sz.h, bad ? "MISMATCH" : "identical to the CPU reference");
  }
  // history reset: the first frame after resetHistory() must report no motion at all
  {
    MetricsEngine eng(256, 128, 4);
    std::vector<uint8_t> f(256 * 128 * 4, 200);
    Roi r{0, 0, 256, 128};
    RoiMetrics a, b;
    eng.analyzeHost(f.data(), 256 * 4, 256, 128, &r, 1, &a);
    eng.analyzeHost(f.data(), 256 * 4, 256, 128, &r, 1, &b);
    eng.resetHistory();
    std::vector<uint8_t> g(256 * 128 * 4, 90);
    RoiMetrics c;
    eng.analyzeHost(g.data(), 256 * 4, 256, 128, &r, 1, &c);
    if (c.fire_motion_px != 0 || c.smoke_motion_px != 0) { std::fprintf(stderr, "history reset failed\n"); ++bad; }
  }
  std::puts(bad ? "SELFTEST FAILED" : "SELFTEST PASSED");
  return bad ? 1 : 0;
}

double pct(std::vector<double> v, double p) {
  std::sort(v.begin(), v.end());
  return v.empty() ? 0 : v[std::min(v.size() - 1, size_t(p * v.size()))];
}

int bench(int iters, const std::string& json_path) {
  cudaDeviceProp prop{};
  cudaGetDeviceProperties(&prop, 0);
  int drv = 0, rt = 0;
  cudaDriverGetVersion(&drv);
  cudaRuntimeGetVersion(&rt);
  std::printf("GPU: %s (sm_%d%d, %d SMs, %.0f GB/s peak memory bandwidth), CUDA runtime %d.%d, driver %d.%d\n", prop.name, prop.major, prop.minor,
              prop.multiProcessorCount, 2.0 * prop.memoryClockRate * (prop.memoryBusWidth / 8) / 1e6, rt / 1000, (rt % 1000) / 10, drv / 1000,
              (drv % 1000) / 10);
  json out;
  out["gpu"] = prop.name;
  out["sm"] = std::to_string(prop.major) + "." + std::to_string(prop.minor);
  out["sms"] = prop.multiProcessorCount;
  out["peak_bandwidth_gbs"] = 2.0 * prop.memoryClockRate * (prop.memoryBusWidth / 8) / 1e6;
  out["cuda_runtime"] = rt;
  out["iterations"] = iters;
  out["cases"] = json::array();

  struct Size { const char* name; int w, h; };
  const Size sizes[] = {{"720p (1.0 MP)", 1280, 720}, {"4K (8.3 MP)", 3840, 2160}, {"40 MP (7296x5472)", 7296, 5472}};
  std::mt19937 rng(3);
  std::printf("\n%-20s %-14s %10s %10s %10s %10s %10s %10s\n", "frame", "ROIs", "kernel ms", "p95 ms", "GB/s", "H2D ms", "frames/s", "CPU ms");
  for (const auto& sz : sizes) {
    MetricsEngine eng(sz.w, sz.h, 64);
    if (!eng.ok()) { std::fprintf(stderr, "engine: %s\n", eng.error()); return 2; }
    std::vector<uint8_t> frame(size_t(sz.w) * sz.h * 4);
    fillFrame(frame, sz.w, sz.h, rng, false);
    std::memcpy(eng.pinnedFrame(), frame.data(), frame.size());
    for (int scenario = 0; scenario < 2; ++scenario) {
      std::vector<Roi> rois;
      if (scenario == 0) rois.push_back({0, 0, sz.w, sz.h});  // worst case: one ROI = whole frame
      else
        for (int i = 0; i < 16; ++i) {  // 16 detections of ~5 % of the frame each
          const int bw = sz.w / 4, bh = sz.h / 5;
          rois.push_back({(i % 4) * (sz.w / 4), (i / 4) * (sz.h / 4), bw, bh});
        }
      std::vector<RoiMetrics> res(rois.size());
      Timing t;
      for (int i = 0; i < 5; ++i) eng.analyzeHost(eng.pinnedFrame(), sz.w * 4, sz.w, sz.h, rois.data(), int(rois.size()), res.data(), &t);
      std::vector<double> k, c;
      for (int i = 0; i < iters; ++i) {
        eng.analyzeHost(eng.pinnedFrame(), sz.w * 4, sz.w, sz.h, rois.data(), int(rois.size()), res.data(), &t);
        k.push_back(t.kernel_ms);
        c.push_back(t.h2d_ms);
      }
      double roi_px = 0;
      for (auto& r : rois) roi_px += double(r.w) * r.h;
      const double bytes = roi_px * 5 + double(sz.w) * sz.h * 5;  // ROI: 4 B rgba + 1 B prev luma; luma pass: 4 B read + 1 B write
      const double mean_k = [&] { double s = 0; for (double v : k) s += v; return s / k.size(); }();
      const double mean_c = [&] { double s = 0; for (double v : c) s += v; return s / c.size(); }();
      const double gbs = bytes / (mean_k * 1e-3) / 1e9;
      // one CPU run (single thread) for scale; skipped for the biggest frame with 16 ROIs to keep the run short
      std::vector<uint8_t> luma(size_t(sz.w) * sz.h);
      const auto c0 = std::chrono::steady_clock::now();
      cpuRoiMetrics(frame.data(), sz.w * 4, sz.w, sz.h, luma.data(), rois.data(), int(rois.size()), res.data(), nullptr);
      const double cpu_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - c0).count();
      std::printf("%-20s %-14s %10.3f %10.3f %10.1f %10.3f %10.0f %10.1f\n", sz.name, scenario == 0 ? "1 (full frame)" : "16 (~5% each)", mean_k,
                  pct(k, 0.95), gbs, mean_c, 1000.0 / (mean_k + mean_c), cpu_ms);
      out["cases"].push_back({{"frame", sz.name}, {"width", sz.w}, {"height", sz.h}, {"rois", int(rois.size())}, {"roi_pixels", roi_px},
                              {"kernel_ms_mean", mean_k}, {"kernel_ms_p95", pct(k, 0.95)}, {"effective_gbs", gbs}, {"h2d_ms_mean", mean_c},
                              {"cpu_single_thread_ms", cpu_ms}});
    }
  }
  std::puts("\nH2D = host->device copy of the frame from pinned memory (PCIe of this machine). In production the frame is already in GPU memory (NVDEC output): no H2D.");
  if (!json_path.empty()) std::ofstream(json_path) << out.dump(2) << "\n";
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  bool st = false, bn = false;
  int iters = 50;
  std::string js;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--selftest") st = true;
    else if (a == "--bench") bn = true;
    else if (a == "--iters" && i + 1 < argc) iters = std::atoi(argv[++i]);
    else if (a == "--json" && i + 1 < argc) js = argv[++i];
  }
  if (!st && !bn) { std::puts("usage: fs_cuda_check --selftest | --bench [--iters N] [--json out.json]"); return 2; }
  int rc = 0;
  if (st) rc = selftest();
  if (rc == 0 && bn) rc = bench(iters, js);
  return rc;
}
