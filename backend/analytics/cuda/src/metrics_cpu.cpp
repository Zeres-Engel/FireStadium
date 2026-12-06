#include "an/metrics.h"
#include "an/pixel_rules.h"

namespace fs::an::cuda {

void cpuRoiMetrics(const uint8_t* rgba, int pitch_bytes, int w, int h, const uint8_t* prev_luma, const Roi* rois, int n,
                   RoiMetrics* out, uint8_t* luma_out) {
  for (int i = 0; i < n; ++i) {
    RoiMetrics m;
    const Roi& r = rois[i];
    for (int y = r.y; y < r.y + r.h; ++y) {
      const uint8_t* row = rgba + size_t(y) * pitch_bytes;
      for (int x = r.x; x < r.x + r.w; ++x) {
        const int R = row[4 * x], G = row[4 * x + 1], B = row[4 * x + 2];
        const int Y = lumaOf(R, G, B);
        ++m.roi_px;
        const int d = prev_luma ? (Y > prev_luma[size_t(y) * w + x] ? Y - prev_luma[size_t(y) * w + x] : prev_luma[size_t(y) * w + x] - Y) : 0;
        if (isFirePixel(R, G, B)) {
          ++m.fire_px;
          if (prev_luma && d >= kFireMotionThr) ++m.fire_motion_px;
        }
        if (isSmokePixel(R, G, B, Y)) {
          ++m.smoke_px;
          if (prev_luma && d >= kSmokeMotionThr) ++m.smoke_motion_px;
        }
      }
    }
    out[i] = m;
  }
  if (luma_out) {
    for (int y = 0; y < h; ++y) {
      const uint8_t* row = rgba + size_t(y) * pitch_bytes;
      for (int x = 0; x < w; ++x) luma_out[size_t(y) * w + x] = uint8_t(lumaOf(row[4 * x], row[4 * x + 1], row[4 * x + 2]));
    }
  }
}

}  // namespace fs::an::cuda
