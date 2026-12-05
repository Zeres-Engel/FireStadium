// bbox parser for D-FINE (real-time DETR, no NMS) used with DeepStream nvinfer.
//
// The ONNX (HF "dfine_*_coco-ONNX", and any fine-tuned D-FINE model exported in the same format) has:
//   input : pixel_values [B, 3, H, W]   (RGB, 0..1, direct resize to H×W — aspect ratio not preserved)
//   output: logits       [B, Q, C]      (before sigmoid; Q = number of queries, usually 300)
//           pred_boxes   [B, Q, 4]      (cx, cy, w, h normalized 0..1 by the input size)
//
// Post-processing like the D-FINE PostProcessor (focal loss => sigmoid, NOT softmax):
//   score(q, c) = sigmoid(logits[q][c])   — one query can yield several classes, each (q, c) pair is evaluated separately.
// No NMS is needed because the model is trained with 1-to-1 matching (Hungarian), so use cluster-mode=4 in nvinfer.
//
// nvinfer calls this function for EACH frame of the batch; returned coordinates are in network size (W×H), and nvinfer
// converts them to the original frame coordinates by itself.
//
// Contract for custom models: the class count C in the ONNX MUST equal num-detected-classes (derived from
// labels.txt). A mismatch is a config error => reject (return false) with a clear message, and never emit bboxes with wrong labels.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "nvdsinfer_custom_impl.h"

namespace {

constexpr size_t kMaxDetections = 300;  // like the top-300 of the D-FINE PostProcessor

inline float sigmoid(float x) { return 1.0f / (1.0f + std::exp(-x)); }

const NvDsInferLayerInfo* findLayer(const std::vector<NvDsInferLayerInfo>& layers, const char* name) {
  for (const auto& l : layers)
    if (l.layerName && std::strcmp(l.layerName, name) == 0) return &l;
  return nullptr;
}

/** Gets (Q, C) of a tensor [ (B,) Q, C ]; B (if present) is not counted. */
bool queryClassDims(const NvDsInferLayerInfo& l, unsigned& q, unsigned& c) {
  const NvDsInferDims& d = l.inferDims;
  if (d.numDims == 3) {  // [B, Q, C]
    q = d.d[1];
    c = d.d[2];
    return true;
  }
  if (d.numDims == 2) {  // [Q, C]
    q = d.d[0];
    c = d.d[1];
    return true;
  }
  return false;
}

// Each config error is printed only once (this function runs hundreds of times per second).
void logOnce(bool& flag, const char* msg, unsigned a = 0, unsigned b = 0) {
  if (flag) return;
  flag = true;
  std::fprintf(stderr, "[dfine-parser] ERROR: ");
  std::fprintf(stderr, msg, a, b);
  std::fprintf(stderr, "\n");
}

}  // namespace

extern "C" bool NvDsInferParseDFine(std::vector<NvDsInferLayerInfo> const& outputLayersInfo,
                                    NvDsInferNetworkInfo const& networkInfo,
                                    NvDsInferParseDetectionParams const& detectionParams,
                                    std::vector<NvDsInferObjectDetectionInfo>& objectList) {
  static bool e_layers = false, e_shape = false, e_classes = false, e_type = false;

  const NvDsInferLayerInfo* logits = findLayer(outputLayersInfo, "logits");
  const NvDsInferLayerInfo* boxes = findLayer(outputLayersInfo, "pred_boxes");
  if (!logits || !boxes) {
    logOnce(e_layers, "outputs 'logits'/'pred_boxes' not found (is this a raw D-FINE ONNX?)");
    return false;
  }
  if (logits->dataType != FLOAT || boxes->dataType != FLOAT) {
    logOnce(e_type, "output must be FLOAT32");
    return false;
  }

  unsigned q_l = 0, c_l = 0, q_b = 0, c_b = 0;
  if (!queryClassDims(*logits, q_l, c_l) || !queryClassDims(*boxes, q_b, c_b) || q_l != q_b || c_b != 4) {
    logOnce(e_shape, "output shape does not match logits[Q,C] / pred_boxes[Q,4]");
    return false;
  }
  if (c_l != detectionParams.numClassesConfigured) {
    logOnce(e_classes,
            "model has %u classes but the config declares %u classes — labels.txt must match the training order and class count",
            c_l, detectionParams.numClassesConfigured);
    return false;
  }

  const float* lg = static_cast<const float*>(logits->buffer);
  const float* bx = static_cast<const float*>(boxes->buffer);
  const float W = static_cast<float>(networkInfo.width);
  const float H = static_cast<float>(networkInfo.height);

  struct Cand {
    float score;
    unsigned cls;
    unsigned q;
  };
  std::vector<Cand> cands;
  cands.reserve(64);

  // sigmoid is monotonic => compare logit with logit(threshold) first; only compute exp for elements above the threshold.
  // (300 queries × 80 classes × many cameras: calling exp on everything would burn the nvinfer thread CPU.)
  std::vector<float> thr(c_l, 0.0f), logit_thr(c_l, -INFINITY);
  for (unsigned c = 0; c < c_l; ++c) {
    thr[c] = c < detectionParams.perClassPreclusterThreshold.size()
                 ? detectionParams.perClassPreclusterThreshold[c]
                 : 0.0f;
    if (thr[c] >= 1.0f) logit_thr[c] = INFINITY;
    else if (thr[c] > 0.0f) logit_thr[c] = std::log(thr[c] / (1.0f - thr[c]));
  }

  for (unsigned q = 0; q < q_l; ++q) {
    const float* row = lg + static_cast<size_t>(q) * c_l;
    for (unsigned c = 0; c < c_l; ++c) {
      if (row[c] < logit_thr[c]) continue;
      const float score = sigmoid(row[c]);
      if (score >= thr[c]) cands.push_back({score, c, q});
    }
  }

  if (cands.size() > kMaxDetections) {
    std::partial_sort(cands.begin(), cands.begin() + kMaxDetections, cands.end(),
                      [](const Cand& a, const Cand& b) { return a.score > b.score; });
    cands.resize(kMaxDetections);
  }

  for (const Cand& k : cands) {
    const float* b = bx + static_cast<size_t>(k.q) * 4;
    const float cx = b[0] * W, cy = b[1] * H, w = b[2] * W, h = b[3] * H;
    float left = cx - 0.5f * w, top = cy - 0.5f * h;
    float right = left + w, bottom = top + h;
    // clip to the network frame
    left = std::max(0.0f, std::min(left, W));
    top = std::max(0.0f, std::min(top, H));
    right = std::max(0.0f, std::min(right, W));
    bottom = std::max(0.0f, std::min(bottom, H));
    if (right - left < 1.0f || bottom - top < 1.0f) continue;  // degenerate

    NvDsInferObjectDetectionInfo o;
    o.classId = k.cls;
    o.left = left;
    o.top = top;
    o.width = right - left;
    o.height = bottom - top;
    o.detectionConfidence = k.score;
    objectList.push_back(o);
  }
  return true;
}

CHECK_CUSTOM_PARSE_FUNC_PROTOTYPE(NvDsInferParseDFine);
