#pragma once
// Pixel classification rules shared by the CUDA kernels and the CPU reference: identical INTEGER arithmetic on both sides,
// so the GPU result must equal the CPU result bit for bit (that is what the self-test checks).
#include <cstdint>

#ifdef __CUDACC__
#define FS_HD __host__ __device__
#else
#define FS_HD
#endif

namespace fs::an::cuda {

constexpr int kFireMotionThr = 12;   // |luma - previous luma| for a fire pixel to count as "flickering"
constexpr int kSmokeMotionThr = 3;   // smoke drifts slowly: a much smaller change already means "moving"

FS_HD inline int lumaOf(int r, int g, int b) { return (77 * r + 150 * g + 29 * b) >> 8; }  // BT.601 weights, /256

/** Flame colour (orange/yellow/red, R >= G > B) or a white-hot core (b < 235 keeps pure-white lamps out). */
FS_HD inline bool isFirePixel(int r, int g, int b) {
  return (r > 170 && r >= g && g > b && (r - b) > 50) || (r >= 245 && g >= 220 && b >= 160 && b < 235);
}

/** Smoke colour: low saturation (grey / white / warm grey) and neither black nor blown out. */
FS_HD inline bool isSmokePixel(int r, int g, int b, int y) {
  const int mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
  const int mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
  return (mx - mn) <= 40 && y >= 60 && y <= 235;
}

}  // namespace fs::an::cuda
