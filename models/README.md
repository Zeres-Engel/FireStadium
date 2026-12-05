# models/

Model directory for the core engine (mounted into the container at `/models`). Large files are **not committed to git**.

```
models/
  dfine_n_coco/                 ORIGINAL D-FINE nano model (COCO, 80 classes)
    hf/                         HuggingFace checkpoint, downloaded and sha256-verified (model-fetch)
    model.onnx                  ONNX produced by model-export + numerically verified against PyTorch
    labels.txt                  80 COCO classes, in exact id order
    EXPORT.json                 source, torch version, measured deviation
    engine_<hash>_b8_gpu0_fp16.engine   built TensorRT engine (cache, auto-generated)
  <self_trained_model>/         your fire/smoke/flare model
    model.onnx   labels.txt     (labels.txt: fire / smoke / flare, in EXACTLY the training order)
  _pretrained/dfine_n_coco.pth  original PyTorch weights in D-FINE repo format (FETCH_PRETRAINED=1)
```

## What the original model can and cannot do

The COCO version of D-FINE-N (42.8 AP, 4M parameters) detects the 80 COCO object classes (people, vehicles, ...).
**COCO has no fire, smoke or flare class, so the original model does NOT detect any of the three.**
It is here to (1) exercise the whole pipeline, and (2) serve as a pretrained starting point for fine-tuning.
With the original model, the core runs normally but raises no alerts (no label matches `fire`/`smoke`/`flare`).

## Model processing chain

```
model-fetch   download the original checkpoint, verify sha256 according to models.lock (commit-pinned URLs)
model-export  HF checkpoint -> model.onnx + labels.txt, numerically VERIFIED against PyTorch
model-prepare build the TensorRT engine once (a few minutes), stored next to the ONNX
core          load the engine (a few seconds) and run
```
`docker compose --profile gpu up --build -d` runs the whole chain. To run the steps individually:

```
docker compose --profile models run --rm model-fetch                       # download the original checkpoint
FETCH_PRETRAINED=1 docker compose --profile models run --rm model-fetch   # + .pth weights for fine-tuning
docker compose --profile models run --rm model-export                      # export + verify the ONNX
```

### Why export the ONNX ourselves instead of downloading a prebuilt one

The file `onnx-community/dfine_n_coco-ONNX` **deviates heavily from the original model** (measured: maximum logits error 8.8; on the COCO image of two
cats, PyTorch gives `cat 0.96 / 0.93`, while that ONNX misses both and only sees `remote`). A pipeline bug was ruled out:
an independent ONNX Runtime on CPU gives exactly the same result as TensorRT. The version exported from the original weights deviates only ~3e-4 and gives
`cat 0.96 / 0.93 / remote 0.92 / sofa 0.84`. `model-export` always verifies this way and **rejects** a model whose deviation
exceeds the tolerance.

## Model contract (so a self-trained model runs without code changes)

| | |
|---|---|
| Architecture | D-FINE (DETR, no NMS) |
| Input | `pixel_values` `[B, 3, H, W]` FLOAT, RGB, **0..1** (divide by 255, no mean/std subtraction), direct resize to H×W without keeping the aspect ratio. Default 640×640 (`INPUT_SIZE`) |
| Output 1 | `logits` `[B, Q, C]` FLOAT, **not** passed through sigmoid (Q is typically 300) |
| Output 2 | `pred_boxes` `[B, Q, 4]` FLOAT, `(cx, cy, w, h)` normalised to 0..1 |
| Number of classes `C` | **exactly the number of lines in `labels.txt`**. A mismatch is an error: the parser rejects the model and logs the reason |
| Class order | `labels.txt` has one class per line, in exactly the id order used at training time. Recommended: `fire`, `smoke`, `flare` |

ONNX files that **include post-processing** (inputs `images` + `orig_target_sizes`, outputs `labels/boxes/scores`, as produced by
`export_onnx.py` in the D-FINE repo) are **not compatible**. `model-export` produces the raw form above.

## Bringing in a self-trained model

The most reliable route is to fine-tune with **HuggingFace transformers** (`DFineForObjectDetection`), because
`model-export` reads exactly that checkpoint:

1. Place the fine-tuned checkpoint (a directory with `config.json`, `model.safetensors`; its `id2label` must be
   `0: fire, 1: smoke, 2: flare`) in `models/fire_flare_v1/hf/`.
2. Export + verify the ONNX:
   ```
   docker compose --profile models run --rm model-export --source /models/fire_flare_v1/hf --out /models/fire_flare_v1
   ```
   → produces `model.onnx` and `labels.txt` (from `id2label`, in id order).
3. Run with `MODEL_NAME=fire_flare_v1`:
   ```
   MODEL_NAME=fire_flare_v1 docker compose --profile gpu up --build -d
   ```
   The engine file name contains the **content hash of `model.onnx`**, so replacing the model always builds a new engine (an old
   engine is never run by mistake). Labels → alert type via `FIRE_LABELS` / `SMOKE_LABELS` / `FLARE_LABELS`
   (defaults `fire` / `smoke` / `flare`).

If you train with the original `Peterande/D-FINE` repo (`.pth` + yml format), convert to HF format first
(transformers has a conversion script for the original D-FINE checkpoints; **not verified here**). Alternatively, export a raw ONNX that matches the
contract in the table above yourself and drop `model.onnx` + `labels.txt` directly into `models/<name>/`.

## Tuning the balance between sensitivity and false alarms

| Variable | Effect |
|---|---|
| `DETECT_THRESHOLD` (0.30) | score threshold in the parser |
| `MIN_CONF` (0.5) | score threshold for a frame to count as "positive" |
| `CONFIRM_HITS` / `CONFIRM_WINDOW_MS` (3 / 3000) | needs ≥3 positive frames within 3 seconds before alerting |
| `COOLDOWN_MS` (10000) | pause between two alerts for the same camera/type (unless severity increases) |
| `INFER_INTERVAL`, `DROP_FRAME_INTERVAL` | reduce GPU load by inferring less often |
| `NETWORK_MODE` (2=FP16) | 0=FP32 1=INT8. FP32 and FP16 were tried on D-FINE-N: same results |

## Training tips (not verified here, for reference)

- A stadium has many things that are easily confused with fire/flares: floodlights, red/orange shirts and flags, glaring sunlight, stage smoke machines, fireworks in shows. Include **hard negative images** of these in the training set.
- Smoke/smoke flares: needs day/night, sun/rain data and high camera angles like the real installation.
- Keep the class order `fire, smoke, flare` consistent across the data, `id2label` and `labels.txt`.

## License

D-FINE: Apache-2.0 (Peterande/D-FINE; `ustc-community/dfine-nano-coco`). COCO data: CC BY 4.0.
