#include "core/nvml.h"

#include <dlfcn.h>

#include <mutex>

#include "fs/util.h"

namespace fs {

namespace {
struct NvmlUtil {
  unsigned int gpu;
  unsigned int memory;
};
using InitFn = int (*)();
using HandleFn = int (*)(unsigned int, void**);
using UtilFn = int (*)(void*, NvmlUtil*);

struct Nvml {
  bool ok = false;
  void* lib = nullptr;
  HandleFn handle = nullptr;
  UtilFn util = nullptr;
  Nvml() {
    lib = dlopen("libnvidia-ml.so.1", RTLD_NOW);
    if (!lib) return;
    auto init = reinterpret_cast<InitFn>(dlsym(lib, "nvmlInit_v2"));
    handle = reinterpret_cast<HandleFn>(dlsym(lib, "nvmlDeviceGetHandleByIndex_v2"));
    util = reinterpret_cast<UtilFn>(dlsym(lib, "nvmlDeviceGetUtilizationRates"));
    ok = init && handle && util && init() == 0;
    if (!ok) LOGW("[nvml] failed to initialize; gpu_util will report -1");
  }
};
}  // namespace

double gpuUtilization(int gpu_id) {
  static Nvml nvml;
  static std::mutex m;
  if (!nvml.ok) return -1;
  std::lock_guard<std::mutex> lk(m);
  void* h = nullptr;
  if (nvml.handle(static_cast<unsigned>(gpu_id), &h) != 0) return -1;
  NvmlUtil u{};
  if (nvml.util(h, &u) != 0) return -1;
  return u.gpu / 100.0;
}

}  // namespace fs
