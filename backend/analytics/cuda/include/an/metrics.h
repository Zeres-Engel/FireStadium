#pragma once
// Per-ROI pixel statistics of a frame, computed on the GPU in a single pass:
//   roi_px           pixels of the ROI
//   fire_px          pixels with flame colour                       -> true FIRE AREA (not the area of the box)
//   fire_motion_px   of those, pixels whose luma changed >= 12      -> flicker (lamps do not flicker)
//   smoke_px         low-saturation mid-bright pixels
//   smoke_motion_px  of those, pixels whose luma changed >= 3       -> drift (a grey wall does not move)
// The previous frame's luma plane is kept on the device, so each frame costs one read of the ROIs and one cheap pass over
// the whole frame (RGBA -> luma) to prepare the next comparison.
#include <cstddef>
#include <cstdint>
#include <memory>

namespace fs::an::cuda {

struct Roi { int x = 0, y = 0, w = 0, h = 0; };  // pixels, clamped to the frame by the callers
struct RoiMetrics { uint32_t roi_px = 0, fire_px = 0, fire_motion_px = 0, smoke_px = 0, smoke_motion_px = 0; };

/** Reference implementation (also used to validate the GPU). `prev_luma` may be null (first frame: no motion). `luma_out` may be null. */
void cpuRoiMetrics(const uint8_t* rgba, int pitch_bytes, int w, int h, const uint8_t* prev_luma, const Roi* rois, int n,
                   RoiMetrics* out, uint8_t* luma_out);

struct Timing { double h2d_ms = 0, kernel_ms = 0; };

class MetricsEngine {
 public:
  MetricsEngine(int max_w, int max_h, int max_rois = 256);
  ~MetricsEngine();
  MetricsEngine(const MetricsEngine&) = delete;
  MetricsEngine& operator=(const MetricsEngine&) = delete;

  bool ok() const;
  const char* error() const;
  /** Pinned host staging buffer (max_w*max_h*4 bytes): decode straight into it to get full PCIe speed. */
  uint8_t* pinnedFrame();
  /** Frame already in `pinnedFrame()` (or any host memory: slower, pageable copy). */
  bool analyzeHost(const uint8_t* rgba, int pitch_bytes, int w, int h, const Roi* rois, int n, RoiMetrics* out, Timing* t = nullptr);
  /** Frame already on the device. */
  bool analyzeDevice(const uint8_t* d_rgba, int pitch_bytes, int w, int h, const Roi* rois, int n, RoiMetrics* out, Timing* t = nullptr);
  /** The next frame is not related to the previous one (new clip / camera): its motion counters are reported as 0 for the first frame. */
  void resetHistory();
  bool hasHistory() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace fs::an::cuda
