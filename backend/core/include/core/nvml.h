#pragma once

namespace fs {

/** Measures real GPU utilization via NVML (dlopen libnvidia-ml.so.1, no link needed at build time).
 *  Returns 0..1, or -1 if NVML is unusable (container lacks the "utility" capability). */
double gpuUtilization(int gpu_id);

}  // namespace fs
