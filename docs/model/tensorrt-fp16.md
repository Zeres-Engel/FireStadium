# TensorRT FP16 with DeepStream

The detector runs as a **TensorRT FP16 engine inside DeepStream 7.1** (`nvinfer`). The project owner converted and tested the model in FP16, and this repository carries the whole conversion chain plus a test that compares FP16 against FP32 and against the original PyTorch model.

## Conversion chain

```
HuggingFace checkpoint (PyTorch, FP32)
  -> model-export: own ONNX export, ONNX Runtime vs PyTorch compared (max deviation ~3e-4, fails above tolerance)
  -> model.onnx + labels.txt                (FP32 weights, the model contract in models/README.md)
  -> fs_core --prepare (job model-prepare): nvinfer builds the TensorRT engine once, with network-mode=2 (FP16)
  -> engine_<fnv1a(model.onnx)>_b<batch>_gpu<id>_fp16.engine
  -> fs_core loads the engine in seconds on every start
```

The ONNX stays FP32; TensorRT lowers layers to FP16 while it builds the engine. `NETWORK_MODE` selects the precision: `0` = FP32, `1` = INT8, `2` = FP16 (default, `backend/core/include/core/config.h`, `docker-compose.yml`).
INT8 was **not** tried: it needs a calibration set that this repository does not have.

## Engine caching rules

- The engine file name carries the precision, the batch size, the GPU index and a content hash of `model.onnx`. Swapping the model, the batch or the precision can never load a stale engine; it rebuilds (minutes), and a cached engine loads in seconds.
- A TensorRT engine is specific to the GPU architecture and the TensorRT version. Build it on the card that will run it (an L4 is `sm_89`); do not copy engines between machines. Build the L4 engine on the L4.
- nvinfer saves a freshly built engine under its own default name; `fs_core` renames it to the hashed name (`discardStaleDefaultEngine`, `adoptDefaultEngine`, unit-tested). See [CLAUDE.md pitfalls](../../CLAUDE.md) and [troubleshooting](../deploy/troubleshooting.md).

## FP16 against FP32, measured here

Both precisions were built from the same `model.onnx` of D-FINE nano and run through the **production pipeline** (same rendered nvinfer config, same parser) on the golden suite `tests/golden/dfine_n_coco.txt` (COCO cats image plus negatives; expectations come from the original PyTorch model).
Run on 2026-12-06 on the dev GPU (an NVIDIA GPU that is **not** an L4):

| | FP32 engine | FP16 engine |
|---|---|---|
| Golden suite | all assertions pass | all assertions pass |
| cat (left) | 0.96, box (13,56)-(317,471) | 0.96, box (13,56)-(317,471) |
| remote (left) | 0.93, box (40,74)-(176,118) | 0.93, box (40,74)-(176,118) |
| cat (right) | 0.92, box (343,27)-(640,371) | 0.92, box (342,27)-(640,371) |
| sofa | 0.85 | 0.85 |
| remote (right) | 0.68 | 0.68 |
| Engine file size (batch 8) | 25.0 MB | 18.4 MB |

Scores are identical at two decimals and the boxes differ by at most one pixel. The IoU checks against the PyTorch boxes pass for both precisions.

What this does **not** show: FP16 versus FP32 speed. No such comparison was run in this repository, so none is quoted. The L4 operating point in [../demo/l4-sizing.md](../demo/l4-sizing.md) was measured by the project owner with the FP16 engine; that run is not part of the repository.

Caveats: one COCO image is a small sample, and the shipped weights are the COCO model, not a fire/smoke model. A new model must be re-checked the same way (compare an FP16 engine against an independent ONNX Runtime or PyTorch run before trusting it).

## Reproduce

```bash
# FP16 (default)
docker compose --profile gpu run --rm --no-deps model-prepare
# FP32 for comparison
NETWORK_MODE=0 docker compose --profile gpu run --rm --no-deps model-prepare
# golden suite on either engine
NETWORK_MODE=2 docker compose --profile test run --rm model-golden
NETWORK_MODE=0 docker compose --profile test run --rm model-golden
# standalone check of the ONNX with trtexec
trtexec --onnx=models/dfine_n_coco/model.onnx --fp16
```

See also [d-fine.md](d-fine.md), [../config/configuration.md](../config/configuration.md), [../test/testing.md](../test/testing.md).
