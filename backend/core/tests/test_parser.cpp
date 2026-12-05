// D-FINE parser test using synthetic tensors (no GPU/TensorRT needed). Only the DeepStream headers are required.
#include <cmath>
#include <cstdio>
#include <vector>

#include "nvdsinfer_custom_impl.h"

extern "C" bool NvDsInferParseDFine(std::vector<NvDsInferLayerInfo> const&, NvDsInferNetworkInfo const&,
                                    NvDsInferParseDetectionParams const&,
                                    std::vector<NvDsInferObjectDetectionInfo>&);

static int g_fail = 0;
#define CHECK(cond)                                                          \
  do {                                                                       \
    if (!(cond)) {                                                           \
      std::fprintf(stderr, "FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);   \
      ++g_fail;                                                              \
    }                                                                        \
  } while (0)

static bool near(float a, float b, float eps = 0.01f) { return std::fabs(a - b) <= eps; }

static NvDsInferLayerInfo layer(const char* name, std::vector<float>& data, unsigned a, unsigned b,
                                bool with_batch = false) {
  NvDsInferLayerInfo l{};
  l.dataType = FLOAT;
  l.layerName = name;
  l.buffer = data.data();
  if (with_batch) {
    l.inferDims.numDims = 3;
    l.inferDims.d[0] = 1;
    l.inferDims.d[1] = a;
    l.inferDims.d[2] = b;
    l.inferDims.numElements = a * b;
  } else {
    l.inferDims.numDims = 2;
    l.inferDims.d[0] = a;
    l.inferDims.d[1] = b;
    l.inferDims.numElements = a * b;
  }
  return l;
}

static NvDsInferParseDetectionParams params(unsigned classes, std::vector<float> thr) {
  NvDsInferParseDetectionParams p;
  p.numClassesConfigured = classes;
  p.perClassPreclusterThreshold = std::move(thr);
  return p;
}

static const NvDsInferNetworkInfo kNet{640, 640, 3};

// logit of probability p
static float logit(float p) { return std::log(p / (1.0f - p)); }

static void testDecode() {
  const unsigned Q = 4, C = 3;
  std::vector<float> lg(Q * C, -10.0f), bx(Q * 4, 0.0f);
  // q0: class 1 score 0.95, box in the middle of the frame 0.2×0.4
  lg[0 * C + 1] = logit(0.95f);
  bx[0] = 0.5f; bx[1] = 0.5f; bx[2] = 0.2f; bx[3] = 0.4f;
  // q1: class 0 score 0.5 (below the 0.6 threshold of class 0)
  lg[1 * C + 0] = logit(0.5f);
  bx[4] = 0.3f; bx[5] = 0.3f; bx[6] = 0.1f; bx[7] = 0.1f;
  // q2: BOTH class 0 (0.9) and class 2 (0.92) — one query yields several classes
  lg[2 * C + 0] = logit(0.9f);
  lg[2 * C + 2] = logit(0.92f);
  bx[8] = 0.75f; bx[9] = 0.25f; bx[10] = 0.1f; bx[11] = 0.2f;
  // q3: class 2 score 0.8 (below the 0.9 threshold of class 2)
  lg[3 * C + 2] = logit(0.8f);
  bx[12] = 0.5f; bx[13] = 0.5f; bx[14] = 0.5f; bx[15] = 0.5f;

  std::vector<NvDsInferLayerInfo> layers{layer("logits", lg, Q, C), layer("pred_boxes", bx, Q, 4)};
  std::vector<NvDsInferObjectDetectionInfo> out;
  CHECK(NvDsInferParseDFine(layers, kNet, params(C, {0.6f, 0.5f, 0.9f}), out));

  CHECK(out.size() == 3);  // q0/c1, q2/c0, q2/c2 ; q1 and q3 are rejected by the threshold
  bool saw_q0 = false, saw_q2c0 = false, saw_q2c2 = false;
  for (auto& o : out) {
    if (o.classId == 1) {  // q0: cx=.5 cy=.5 w=.2 h=.4 => left=(.5-.1)*640=256 top=(.5-.2)*640=192 w=128 h=256
      saw_q0 = true;
      CHECK(near(o.left, 256) && near(o.top, 192) && near(o.width, 128) && near(o.height, 256));
      CHECK(near(o.detectionConfidence, 0.95f, 0.001f));
    } else if (o.classId == 0) {  // q2: cx=.75 cy=.25 w=.1 h=.2 => left=.7*640=448 top=.15*640=96 w=64 h=128
      saw_q2c0 = true;
      CHECK(near(o.left, 448) && near(o.top, 96) && near(o.width, 64) && near(o.height, 128));
    } else if (o.classId == 2) {
      saw_q2c2 = true;
      CHECK(near(o.detectionConfidence, 0.92f, 0.001f));
    }
  }
  CHECK(saw_q0 && saw_q2c0 && saw_q2c2);
}

static void testBatchDimAccepted() {
  const unsigned Q = 2, C = 2;
  std::vector<float> lg(Q * C, -10.0f), bx(Q * 4, 0.5f);
  lg[0] = logit(0.9f);
  std::vector<NvDsInferLayerInfo> layers{layer("logits", lg, Q, C, true), layer("pred_boxes", bx, Q, 4, true)};
  std::vector<NvDsInferObjectDetectionInfo> out;
  CHECK(NvDsInferParseDFine(layers, kNet, params(C, {0.5f, 0.5f}), out));
  CHECK(out.size() == 1);
}

static void testClassMismatchRejected() {
  const unsigned Q = 2, C = 80;  // COCO model, 80 classes
  std::vector<float> lg(Q * C, 5.0f), bx(Q * 4, 0.5f);
  std::vector<NvDsInferLayerInfo> layers{layer("logits", lg, Q, C), layer("pred_boxes", bx, Q, 4)};
  std::vector<NvDsInferObjectDetectionInfo> out;
  // config declares 3 classes (fire, smoke, flare) but the ONNX has 80 -> must reject, emit no boxes
  CHECK(!NvDsInferParseDFine(layers, kNet, params(3, {0.3f, 0.3f, 0.3f}), out));
  CHECK(out.empty());
}

static void testMissingLayer() {
  std::vector<float> lg(6, 0.0f);
  std::vector<NvDsInferLayerInfo> layers{layer("logits", lg, 2, 3)};  // pred_boxes missing
  std::vector<NvDsInferObjectDetectionInfo> out;
  CHECK(!NvDsInferParseDFine(layers, kNet, params(3, {0.3f, 0.3f, 0.3f}), out));
}

static void testClipAndDegenerate() {
  const unsigned Q = 3, C = 1;
  std::vector<float> lg(Q * C, logit(0.9f)), bx(Q * 4, 0.0f);
  // q0: overflows right/bottom -> clipped to the frame edge
  bx[0] = 0.95f; bx[1] = 0.95f; bx[2] = 0.2f; bx[3] = 0.2f;
  // q1: box with zero width -> dropped
  bx[4] = 0.5f; bx[5] = 0.5f; bx[6] = 0.0f; bx[7] = 0.3f;
  // q2: entirely outside the frame -> degenerate after clipping -> dropped
  bx[8] = 1.5f; bx[9] = 0.5f; bx[10] = 0.1f; bx[11] = 0.1f;
  std::vector<NvDsInferLayerInfo> layers{layer("logits", lg, Q, C), layer("pred_boxes", bx, Q, 4)};
  std::vector<NvDsInferObjectDetectionInfo> out;
  CHECK(NvDsInferParseDFine(layers, kNet, params(C, {0.5f}), out));
  CHECK(out.size() == 1);
  if (!out.empty()) {
    CHECK(near(out[0].left + out[0].width, 640.0f) && near(out[0].top + out[0].height, 640.0f));
    CHECK(out[0].left >= 0 && out[0].top >= 0);
  }
}

static void testTopKCap() {
  const unsigned Q = 500, C = 2;  // 1000 pairs all exceed the threshold -> keep only 300
  std::vector<float> lg(Q * C, logit(0.9f)), bx(Q * 4, 0.5f);
  for (unsigned q = 0; q < Q; ++q) { bx[q * 4 + 2] = 0.1f; bx[q * 4 + 3] = 0.1f; }
  std::vector<NvDsInferLayerInfo> layers{layer("logits", lg, Q, C), layer("pred_boxes", bx, Q, 4)};
  std::vector<NvDsInferObjectDetectionInfo> out;
  CHECK(NvDsInferParseDFine(layers, kNet, params(C, {0.5f, 0.5f}), out));
  CHECK(out.size() == 300);
}

// ======================= YOLOv8-format parser =======================
extern "C" bool NvDsInferParseYoloV8(std::vector<NvDsInferLayerInfo> const&, NvDsInferNetworkInfo const&,
                                     NvDsInferParseDetectionParams const&,
                                     std::vector<NvDsInferObjectDetectionInfo>&);

// output0 in [4+C, A] form (channel-major): rows 0..3 = cx,cy,w,h in pixels; rows 4.. = class probabilities
static std::vector<float> yoloTensor(unsigned C, unsigned A) {
  return std::vector<float>(static_cast<size_t>(4 + C) * A, 0.0f);
}
static void yset(std::vector<float>& t, unsigned C, unsigned A, bool transposed, unsigned row, unsigned a, float v) {
  if (transposed) t[static_cast<size_t>(a) * (4 + C) + row] = v;
  else t[static_cast<size_t>(row) * A + a] = v;
  (void)C;
}

static void testYoloDecode(bool transposed) {
  const unsigned C = 2, A = 4;
  auto t = yoloTensor(C, A);
  // anchor 0: class 1, score 0.9, box centered at (320,320), width 100, height 200 (network pixels, 640)
  yset(t, C, A, transposed, 0, 0, 320); yset(t, C, A, transposed, 1, 0, 320);
  yset(t, C, A, transposed, 2, 0, 100); yset(t, C, A, transposed, 3, 0, 200);
  yset(t, C, A, transposed, 4 + 1, 0, 0.9f);
  // anchor 1: class 0, score 0.2 (below the class 0 threshold of 0.3) -> dropped
  yset(t, C, A, transposed, 0, 1, 100); yset(t, C, A, transposed, 1, 1, 100);
  yset(t, C, A, transposed, 2, 1, 40);  yset(t, C, A, transposed, 3, 1, 40);
  yset(t, C, A, transposed, 4 + 0, 1, 0.2f);
  // anchor 2: class 0, score 0.5, overflows the right/bottom edge -> clipped
  yset(t, C, A, transposed, 0, 2, 630); yset(t, C, A, transposed, 1, 2, 630);
  yset(t, C, A, transposed, 2, 2, 60);  yset(t, C, A, transposed, 3, 2, 60);
  yset(t, C, A, transposed, 4 + 0, 2, 0.5f);
  // anchor 3: nothing (all scores 0)

  NvDsInferLayerInfo l{};
  l.dataType = FLOAT;
  l.layerName = "output0";
  l.buffer = t.data();
  l.inferDims.numDims = 2;
  l.inferDims.d[0] = transposed ? A : 4 + C;
  l.inferDims.d[1] = transposed ? 4 + C : A;
  l.inferDims.numElements = (4 + C) * A;
  std::vector<NvDsInferLayerInfo> layers{l};
  std::vector<NvDsInferObjectDetectionInfo> out;
  CHECK(NvDsInferParseYoloV8(layers, kNet, params(C, {0.3f, 0.3f}), out));
  CHECK(out.size() == 2);
  for (auto& o : out) {
    if (o.classId == 1) {  // left=320-50 top=320-100 w=100 h=200
      CHECK(near(o.left, 270) && near(o.top, 220) && near(o.width, 100) && near(o.height, 200));
      CHECK(near(o.detectionConfidence, 0.9f, 0.001f));
    } else {  // anchor 2 clipped to the edge: left=600 top=600, up to 640 => w=h=40
      CHECK(o.classId == 0);
      CHECK(near(o.left, 600) && near(o.top, 600) && near(o.width, 40) && near(o.height, 40));
    }
  }
}

static void testYoloRejects() {
  // class count mismatch: the model has 1 class (5 rows) but the config has 3 classes
  std::vector<float> t(5 * 10, 0.0f);
  NvDsInferLayerInfo l{};
  l.dataType = FLOAT; l.layerName = "output0"; l.buffer = t.data();
  l.inferDims.numDims = 2; l.inferDims.d[0] = 5; l.inferDims.d[1] = 10; l.inferDims.numElements = 50;
  std::vector<NvDsInferLayerInfo> layers{l};
  std::vector<NvDsInferObjectDetectionInfo> out;
  CHECK(!NvDsInferParseYoloV8(layers, kNet, params(3, {0.3f, 0.3f, 0.3f}), out));

  // score > 1 (logit before sigmoid) -> reject instead of emitting a wrong score
  std::vector<float> g(5 * 10, 0.0f);
  g[4 * 10 + 3] = 7.5f;
  NvDsInferLayerInfo l2 = l;
  l2.buffer = g.data();
  std::vector<NvDsInferLayerInfo> layers2{l2};
  CHECK(!NvDsInferParseYoloV8(layers2, kNet, params(1, {0.3f}), out));

  // no output
  std::vector<NvDsInferLayerInfo> none;
  CHECK(!NvDsInferParseYoloV8(none, kNet, params(1, {0.3f}), out));
}

int main() {
  testDecode();
  testBatchDimAccepted();
  testClassMismatchRejected();
  testMissingLayer();
  testClipAndDegenerate();
  testTopKCap();
  testYoloDecode(false);
  testYoloDecode(true);
  testYoloRejects();
  if (g_fail) {
    std::fprintf(stderr, "%d checks failed\n", g_fail);
    return 1;
  }
  std::puts("parser_tests: all passed");
  return 0;
}
