// GPU implementation of the per-ROI fire / smoke pixel statistics. See an/metrics.h for what is computed.
//
// Design (what makes it fast):
//  * One launch handles ALL ROIs of a frame: grid = (row-tiles, rois). Blocks of one ROI interleave its rows, so a 40 MP
//    full-frame ROI and sixteen small ROIs both fill the GPU.
//  * 128-bit-friendly access: threads of a warp read consecutive RGBA pixels (uchar4), 128 B per warp per row; the previous
//    luma plane is read the same way (1 B/pixel). Every pixel is touched exactly once.
//  * Five counters per thread live in registers; they are reduced with warp shuffles, then one shared-memory step, and each
//    block issues only 5 atomics per ROI (not 5 per pixel).
//  * RGBA -> luma for the NEXT comparison is a separate, purely bandwidth-bound pass that moves 4 pixels per thread with 128-bit
//    loads and one 32-bit store.
//  * Single stream, pinned staging buffer, events for timing; the luma planes ping-pong on the device.
#include <cuda_runtime.h>

#include <algorithm>
#include <cstdio>
#include <string>

#include "an/metrics.h"
#include "an/pixel_rules.h"

namespace fs::an::cuda {

namespace {

constexpr int kBlock = 256;
constexpr int kCounters = 5;

__global__ void roiKernel(const uchar4* __restrict__ rgba, int pitch4, int w, const uint8_t* __restrict__ prev, int have_prev,
                          const Roi* __restrict__ rois, uint32_t* __restrict__ out) {
  const Roi roi = rois[blockIdx.y];
  uint32_t c[kCounters] = {0, 0, 0, 0, 0};

  for (int y = roi.y + int(blockIdx.x); y < roi.y + roi.h; y += int(gridDim.x)) {
    const uchar4* row = rgba + size_t(y) * pitch4;
    const uint8_t* prow = prev + size_t(y) * w;
    for (int x = roi.x + int(threadIdx.x); x < roi.x + roi.w; x += kBlock) {
      const uchar4 p = row[x];
      const int Y = lumaOf(p.x, p.y, p.z);
      c[0] += 1;
      const bool fire = isFirePixel(p.x, p.y, p.z);
      const bool smoke = isSmokePixel(p.x, p.y, p.z, Y);
      if (fire | smoke) {
        int d = 0;
        if (have_prev) {
          const int q = prow[x];
          d = Y > q ? Y - q : q - Y;
        }
        if (fire) {
          c[1] += 1;
          c[2] += (have_prev && d >= kFireMotionThr) ? 1u : 0u;
        }
        if (smoke) {
          c[3] += 1;
          c[4] += (have_prev && d >= kSmokeMotionThr) ? 1u : 0u;
        }
      }
    }
  }

  // warp reduction, then one step across the warps of the block
#pragma unroll
  for (int k = 0; k < kCounters; ++k)
#pragma unroll
    for (int o = 16; o > 0; o >>= 1) c[k] += __shfl_down_sync(0xffffffffu, c[k], o);

  __shared__ uint32_t part[kBlock / 32][kCounters];
  const int lane = threadIdx.x & 31, warp = threadIdx.x >> 5;
  if (lane == 0) {
#pragma unroll
    for (int k = 0; k < kCounters; ++k) part[warp][k] = c[k];
  }
  __syncthreads();
  if (threadIdx.x < kCounters) {
    uint32_t s = 0;
#pragma unroll
    for (int wv = 0; wv < kBlock / 32; ++wv) s += part[wv][threadIdx.x];
    if (s) atomicAdd(&out[size_t(blockIdx.y) * kCounters + threadIdx.x], s);
  }
}

// 4 pixels per thread: one 128-bit load, one 32-bit store. Requires w % 4 == 0, pitch % 16 == 0 and 16-byte aligned base.
__global__ void lumaKernelVec(const uint4* __restrict__ rgba, int pitch16, int w, uint32_t* __restrict__ luma4) {
  const int x4 = int(blockIdx.x) * kBlock + int(threadIdx.x);
  if (x4 >= w / 4) return;
  const int y = int(blockIdx.y);
  const uint4 v = rgba[size_t(y) * pitch16 + x4];
  const uint32_t px[4] = {v.x, v.y, v.z, v.w};
  uint32_t packed = 0;
#pragma unroll
  for (int k = 0; k < 4; ++k) {
    const int r = px[k] & 0xff, g = (px[k] >> 8) & 0xff, b = (px[k] >> 16) & 0xff;
    packed |= uint32_t(lumaOf(r, g, b)) << (8 * k);
  }
  luma4[size_t(y) * (w / 4) + x4] = packed;
}

__global__ void lumaKernelScalar(const uchar4* __restrict__ rgba, int pitch4, int w, uint8_t* __restrict__ luma) {
  const int x = int(blockIdx.x) * kBlock + int(threadIdx.x);
  if (x >= w) return;
  const int y = int(blockIdx.y);
  const uchar4 p = rgba[size_t(y) * pitch4 + x];
  luma[size_t(y) * w + x] = uint8_t(lumaOf(p.x, p.y, p.z));
}

}  // namespace

struct MetricsEngine::Impl {
  int max_w, max_h, max_rois;
  uint8_t* d_rgba = nullptr;
  uint8_t* d_luma[2] = {nullptr, nullptr};
  Roi* d_rois = nullptr;
  uint32_t* d_out = nullptr;
  uint8_t* h_frame = nullptr;
  Roi* h_rois = nullptr;
  uint32_t* h_out = nullptr;
  cudaStream_t stream{};
  cudaEvent_t e0{}, e1{}, e2{}, e_h2d{};
  int cur = 0;  // luma plane that holds the PREVIOUS frame
  bool have_prev = false;
  bool good = false;
  std::string err;

  bool check(cudaError_t e, const char* what) {
    if (e == cudaSuccess) return true;
    err = std::string(what) + ": " + cudaGetErrorString(e);
    good = false;
    return false;
  }
};

MetricsEngine::MetricsEngine(int max_w, int max_h, int max_rois) : impl_(new Impl) {
  Impl& s = *impl_;
  s.max_w = max_w;
  s.max_h = max_h;
  s.max_rois = max_rois;
  s.good = true;
  const size_t px = size_t(max_w) * max_h;
  s.check(cudaMalloc(&s.d_rgba, px * 4), "alloc rgba");
  s.check(cudaMalloc(&s.d_luma[0], px), "alloc luma0");
  s.check(cudaMalloc(&s.d_luma[1], px), "alloc luma1");
  s.check(cudaMalloc(&s.d_rois, sizeof(Roi) * max_rois), "alloc rois");
  s.check(cudaMalloc(&s.d_out, sizeof(uint32_t) * kCounters * max_rois), "alloc out");
  s.check(cudaHostAlloc(&s.h_frame, px * 4, cudaHostAllocDefault), "alloc pinned frame");
  s.check(cudaHostAlloc(&s.h_rois, sizeof(Roi) * max_rois, cudaHostAllocDefault), "alloc pinned rois");
  s.check(cudaHostAlloc(&s.h_out, sizeof(uint32_t) * kCounters * max_rois, cudaHostAllocDefault), "alloc pinned out");
  s.check(cudaStreamCreate(&s.stream), "stream");
  s.check(cudaEventCreate(&s.e0), "event");
  s.check(cudaEventCreate(&s.e1), "event");
  s.check(cudaEventCreate(&s.e2), "event");
  s.check(cudaEventCreate(&s.e_h2d), "event");
}

MetricsEngine::~MetricsEngine() {
  Impl& s = *impl_;
  cudaFree(s.d_rgba);
  cudaFree(s.d_luma[0]);
  cudaFree(s.d_luma[1]);
  cudaFree(s.d_rois);
  cudaFree(s.d_out);
  cudaFreeHost(s.h_frame);
  cudaFreeHost(s.h_rois);
  cudaFreeHost(s.h_out);
  cudaStreamDestroy(s.stream);
  cudaEventDestroy(s.e0);
  cudaEventDestroy(s.e1);
  cudaEventDestroy(s.e2);
  cudaEventDestroy(s.e_h2d);
}

bool MetricsEngine::ok() const { return impl_->good; }
const char* MetricsEngine::error() const { return impl_->err.c_str(); }
uint8_t* MetricsEngine::pinnedFrame() { return impl_->h_frame; }
void MetricsEngine::resetHistory() { impl_->have_prev = false; }
bool MetricsEngine::hasHistory() const { return impl_->have_prev; }

bool MetricsEngine::analyzeHost(const uint8_t* rgba, int pitch_bytes, int w, int h, const Roi* rois, int n, RoiMetrics* out, Timing* t) {
  Impl& s = *impl_;
  if (!s.good || w > s.max_w || h > s.max_h) return false;
  cudaEventRecord(s.e0, s.stream);
  // the frame may be pinned (fast) or pageable (the driver stages it)
  if (!s.check(cudaMemcpy2DAsync(s.d_rgba, size_t(w) * 4, rgba, pitch_bytes, size_t(w) * 4, h, cudaMemcpyHostToDevice, s.stream), "h2d"))
    return false;
  cudaEventRecord(s.e_h2d, s.stream);
  const bool ok = analyzeDevice(s.d_rgba, w * 4, w, h, rois, n, out, t);
  if (ok && t) {
    float ms = 0;
    cudaEventElapsedTime(&ms, s.e0, s.e_h2d);
    t->h2d_ms = ms;
  }
  return ok;
}

bool MetricsEngine::analyzeDevice(const uint8_t* d_rgba, int pitch_bytes, int w, int h, const Roi* rois, int n, RoiMetrics* out, Timing* t) {
  Impl& s = *impl_;
  if (!s.good || n < 0 || n > s.max_rois || w > s.max_w || h > s.max_h) return false;
  if (n > 0) {
    std::copy(rois, rois + n, s.h_rois);
    if (!s.check(cudaMemcpyAsync(s.d_rois, s.h_rois, sizeof(Roi) * n, cudaMemcpyHostToDevice, s.stream), "rois")) return false;
    if (!s.check(cudaMemsetAsync(s.d_out, 0, sizeof(uint32_t) * kCounters * n, s.stream), "memset")) return false;
  }
  cudaEventRecord(s.e1, s.stream);

  const int pitch4 = pitch_bytes / 4;
  if (n > 0) {
    // enough blocks per ROI to fill the machine whatever the ROI size; blocks beyond the ROI height exit at once
    int max_h_roi = 1;
    for (int i = 0; i < n; ++i) max_h_roi = std::max(max_h_roi, rois[i].h);
    const int tiles = std::min(max_h_roi, 256);
    roiKernel<<<dim3(tiles, n), kBlock, 0, s.stream>>>(reinterpret_cast<const uchar4*>(d_rgba), pitch4, w, s.d_luma[s.cur],
                                                        s.have_prev ? 1 : 0, s.d_rois, s.d_out);
    if (!s.check(cudaGetLastError(), "roi kernel")) return false;
  }

  // luma plane of THIS frame -> the other buffer, which becomes "previous" for the next call
  const int nxt = 1 - s.cur;
  const bool vec = (w % 4 == 0) && (pitch_bytes % 16 == 0) && (reinterpret_cast<uintptr_t>(d_rgba) % 16 == 0);
  if (vec) {
    lumaKernelVec<<<dim3((w / 4 + kBlock - 1) / kBlock, h), kBlock, 0, s.stream>>>(reinterpret_cast<const uint4*>(d_rgba), pitch_bytes / 16, w,
                                                                                     reinterpret_cast<uint32_t*>(s.d_luma[nxt]));
  } else {
    lumaKernelScalar<<<dim3((w + kBlock - 1) / kBlock, h), kBlock, 0, s.stream>>>(reinterpret_cast<const uchar4*>(d_rgba), pitch4, w, s.d_luma[nxt]);
  }
  if (!s.check(cudaGetLastError(), "luma kernel")) return false;
  cudaEventRecord(s.e2, s.stream);

  if (n > 0 && !s.check(cudaMemcpyAsync(s.h_out, s.d_out, sizeof(uint32_t) * kCounters * n, cudaMemcpyDeviceToHost, s.stream), "d2h")) return false;
  if (!s.check(cudaStreamSynchronize(s.stream), "sync")) return false;

  for (int i = 0; i < n; ++i) {
    out[i].roi_px = uint32_t(size_t(rois[i].w) * rois[i].h);
    out[i].fire_px = s.h_out[i * kCounters + 1];
    out[i].fire_motion_px = s.h_out[i * kCounters + 2];
    out[i].smoke_px = s.h_out[i * kCounters + 3];
    out[i].smoke_motion_px = s.h_out[i * kCounters + 4];
  }
  if (t) {
    float ms = 0;
    cudaEventElapsedTime(&ms, s.e1, s.e2);
    t->kernel_ms = ms;
  }
  s.cur = nxt;
  s.have_prev = true;
  return true;
}

}  // namespace fs::an::cuda
