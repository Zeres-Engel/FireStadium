// bbox parser for YOLO-family models exported to ONNX in "v8" style (Ultralytics YOLOv8/11/26, non end2end) with nvinfer.
//
//   input : images  [B,3,H,W]  RGB 0..1, letterbox (keep aspect ratio, pad both sides)  -> maintain-aspect-ratio=1
//   output: output0 [B, 4+C, A]   (A = number of anchors, e.g. 8400 at 640x640)
//             rows 0..3 = cx, cy, w, h in PIXELS of the network input image
//             rows 4..  = per-class probabilities, ALREADY sigmoid (no separate objectness)
//   Some exports are transposed [B, A, 4+C]: the parser accepts both forms.
//
// The parser only filters by per-class threshold and converts cx,cy,w,h -> left,top,w,h. NMS is done by nvinfer
// (cluster-mode=2, nms-iou-threshold in the config), unlike D-FINE (no NMS needed).
//
// Contract: the class count C in the ONNX MUST equal num-detected-classes (line count of labels.txt); reject on mismatch.
// This is a "test" / compatibility model; the main model of the project is D-FINE (dfine_parser.cpp).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "nvdsinfer_custom_impl.h"

namespace {

constexpr size_t kMaxPreNms = 1000;  // cap the number of candidates fed into NMS (keep the highest scores)

void logOnce(bool& flag, const char* msg, unsigned a = 0, unsigned b = 0) {
  if (flag) return;
  flag = true;
  std::fprintf(stderr, "[yolov8-parser] ERROR: ");
  std::fprintf(stderr, msg, a, b);
  std::fprintf(stderr, "\n");
}

}  // namespace

extern "C" bool NvDsInferParseYoloV8(std::vector<NvDsInferLayerInfo> const& outputLayersInfo,
                                     NvDsInferNetworkInfo const& networkInfo,
                                     NvDsInferParseDetectionParams const& detectionParams,
                                     std::vector<NvDsInferObjectDetectionInfo>& objectList) {
  static bool e_layer = false, e_type = false, e_shape = false, e_range = false;

  if (outputLayersInfo.empty()) {
    logOnce(e_layer, "no output from the network");
    return false;
  }
  const NvDsInferLayerInfo& l = outputLayersInfo[0];
  if (l.dataType != FLOAT) {
    logOnce(e_type, "output must be FLOAT32");
    return false;
  }

  const NvDsInferDims& d = l.inferDims;
  if (d.numDims < 2) {
    logOnce(e_shape, "output needs at least 2 dimensions");
    return false;
  }
  const unsigned rows = d.d[d.numDims - 2];
  const unsigned cols = d.d[d.numDims - 1];
  const unsigned want = 4 + detectionParams.numClassesConfigured;

  bool channel_major;  // true: [4+C, A]; false: [A, 4+C]
  unsigned anchors;
  if (rows == want) {
    channel_major = true;
    anchors = cols;
  } else if (cols == want) {
    channel_major = false;
    anchors = rows;
  } else {
    logOnce(e_shape,
            "output has dimension [%u x ...] that does not match 4 + configured class count (%u): check that labels.txt has the right number of classes for the model",
            rows < cols ? rows : cols, want);
    return false;
  }

  const float* o = static_cast<const float*>(l.buffer);
  const unsigned C = detectionParams.numClassesConfigured;
  const float W = static_cast<float>(networkInfo.width);
  const float H = static_cast<float>(networkInfo.height);
  auto at = [&](unsigned row, unsigned a) -> float {
    return channel_major ? o[static_cast<size_t>(row) * anchors + a] : o[static_cast<size_t>(a) * want + row];
  };

  struct Cand {
    float score;
    unsigned cls, a;
  };
  std::vector<Cand> cands;
  cands.reserve(256);

  for (unsigned a = 0; a < anchors; ++a) {
    unsigned best = 0;
    float bs = at(4, a);
    for (unsigned c = 1; c < C; ++c) {
      const float s = at(4 + c, a);
      if (s > bs) {
        bs = s;
        best = c;
      }
    }
    if (bs > 1.0001f || bs < -0.0001f) {
      logOnce(e_range, "class score outside [0,1] (may be a logit before sigmoid) — export the ONNX with sigmoid at the output");
      return false;
    }
    const float thr = best < detectionParams.perClassPreclusterThreshold.size()
                          ? detectionParams.perClassPreclusterThreshold[best]
                          : 0.0f;
    if (bs >= thr) cands.push_back({bs, best, a});
  }

  if (cands.size() > kMaxPreNms) {
    std::partial_sort(cands.begin(), cands.begin() + kMaxPreNms, cands.end(),
                      [](const Cand& x, const Cand& y) { return x.score > y.score; });
    cands.resize(kMaxPreNms);
  }

  for (const Cand& k : cands) {
    const float cx = at(0, k.a), cy = at(1, k.a), w = at(2, k.a), h = at(3, k.a);
    float left = cx - 0.5f * w, top = cy - 0.5f * h;
    float right = left + w, bottom = top + h;
    left = std::max(0.0f, std::min(left, W));
    top = std::max(0.0f, std::min(top, H));
    right = std::max(0.0f, std::min(right, W));
    bottom = std::max(0.0f, std::min(bottom, H));
    if (right - left < 1.0f || bottom - top < 1.0f) continue;

    NvDsInferObjectDetectionInfo obj;
    obj.classId = k.cls;
    obj.left = left;
    obj.top = top;
    obj.width = right - left;
    obj.height = bottom - top;
    obj.detectionConfidence = k.score;
    objectList.push_back(obj);
  }
  return true;
}

CHECK_CUSTOM_PARSE_FUNC_PROTOTYPE(NvDsInferParseYoloV8);
