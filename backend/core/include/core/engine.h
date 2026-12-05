#pragma once
#include <functional>
#include <memory>
#include <string>

#include "core/confirm.h"
#include "core/config.h"

namespace fs {

/**
 * Inference engine on one GPU card. One DeepStream pipeline shared by all cameras:
 *
 *   nvurisrcbin x N (RTSP, NVDEC) -> nvstreammux (batch) -> nvinfer (TensorRT) -> fakesink
 *                                                              |
 *                                                  pad probe: reads NvDsBatchMeta,
 *                                                  merges per frame -> RawDetection
 *
 * Sources are added/removed at runtime (without stopping the pipeline) when an assign command is received.
 */
class Engine {
 public:
  using DetectionHandler = std::function<void(const RawDetection&)>;
  virtual ~Engine() = default;

  virtual bool start() = 0;  // build the pipeline + run the GMainLoop in its own thread
  virtual void stop() = 0;

  /** Returns false if out of slots (cameras_per_gpu cap) or the camera already exists. Non-blocking. */
  virtual bool addSource(const std::string& camera_id, const std::string& uri) = 0;
  virtual void removeSource(const std::string& camera_id) = 0;

  virtual int sourceCount() const = 0;    // number of cameras holding a slot (assigned to the worker)
  virtual int offlineCount() const = 0;   // cameras with no frame for more than offline_after_s
  virtual bool fatal() const = 0;         // pipeline is dead (nvinfer/nvstreammux error)
  virtual uint64_t framesTotal() const = 0;  // total number of frames inferred (to compute real FPS)
  virtual std::string stateInfo() const = 0; // actual pipeline state, e.g. "PLAYING" or "PAUSED->PLAYING"

  void onDetection(DetectionHandler h) { handler_ = std::move(h); }

 protected:
  DetectionHandler handler_;
};

std::unique_ptr<Engine> makeDeepStreamEngine(const Config& cfg);

}  // namespace fs
