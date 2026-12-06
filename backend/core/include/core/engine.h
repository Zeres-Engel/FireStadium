#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "fs/confirm.h"
#include "core/config.h"

namespace fs {

/** Boxes of one processed frame of one camera (normalised 0..1), for the live-view overlay. */
struct FrameBox {
  std::string type;  // fire | smoke | flare
  float conf = 0, x = 0, y = 0, w = 0, h = 0;
};
struct FrameBoxes {
  std::string camera_id;
  int64_t ts_ms = 0;
  std::vector<FrameBox> boxes;  // empty = clear the overlay
};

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
  using BoxHandler = std::function<void(const FrameBoxes&)>;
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
  void onBoxes(BoxHandler h) { box_handler_ = std::move(h); }  // set before start()

 protected:
  DetectionHandler handler_;
  BoxHandler box_handler_;
};

std::unique_ptr<Engine> makeDeepStreamEngine(const Config& cfg);

}  // namespace fs
