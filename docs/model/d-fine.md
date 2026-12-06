# — D-FINE model and the model pipeline

## What D-FINE is and why the nano variant

**D-FINE** is a real-time DETR-style object detector (Apache-2.0). Two properties matter for this system:

- **No NMS needed**: the model is trained with one-to-one (Hungarian) matching, so each object produces few duplicate predictions ⇒ simple post-processing and stable latency.
- **Nano** (D-FINE-N): 4 million parameters, 42.8 AP on COCO, very light ⇒ suitable for packing 96 cameras per card.

> **The model currently installed is the original COCO-trained weights (80 classes).** COCO has **no** fire, smoke or flare classes ⇒ this model **does not detect** any of the three. It is there to (1) exercise the whole pipeline, and (2) serve as a pretrained starting point for fine-tuning. The core runs normally but raises no alerts (no label matches `fire`/`smoke`/`flare`).

## The model processing chain

```mermaid
flowchart LR
    A["model-fetch<br/>download original checkpoint<br/>verify sha256"] --> B["model-export<br/>HF → raw ONNX<br/>VERIFIED vs PyTorch"]
    B --> C["model-prepare<br/>fs_core --prepare<br/>build TensorRT engine"]
    C --> D["core<br/>load engine (a few seconds)"]
    subgraph models["./models/&lt;name&gt;/"]
      F1["hf/ (checkpoint)"] --> F2["model.onnx + labels.txt"] --> F3["engine_&lt;hash&gt;_b8_gpu0_fp16.engine"]
    end
```

| Step | Tool | What it does | Guarantee |
|---|---|---|---|
| `model-fetch` | POSIX shell (`backend/docker/model-fetch`) | Downloads according to `models.lock`: **commit-pinned** URLs, checks **size + sha256**, writes through a `.part` file and then renames | wrong hash ⇒ error; never leaves a corrupt/partial file; idempotent |
| `model-export` | **Isolated** Python/PyTorch (`backend/docker/model-export`) | HuggingFace checkpoint → `model.onnx` matching the contract + `labels.txt` from `id2label` | compares ONNX Runtime against PyTorch (batch 1 and 2); beyond tolerance (logits 5e-2, boxes 5e-3) ⇒ **rejected**. Measured: ~3e-4 |
| `model-prepare` | `fs_core --prepare` | Validates the model, renders the nvinfer config, **builds the TensorRT engine once**, then exits | the 12 workers never build/write the same file concurrently |
| `core` | `fs_core` | Loads the cached engine | the engine name contains the hash of `model.onnx` |

### Why NOT use a prebuilt ONNX

The file `onnx-community/dfine_n_coco-ONNX` **deviates heavily** from the original model: maximum logits error **8.8**. On the COCO image of two cats, original PyTorch gives `cat 0.96 / 0.93`, while that ONNX **misses both** (it only sees `remote`) and misses large objects in general. A pipeline bug was ruled out by running ONNX Runtime on CPU independently: it gives exactly the same wrong result as TensorRT. FP32 vs FP16 makes no difference. For this reason the system **exports its own ONNX** from the original weights and always verifies it.

## Model contract (required for a self-trained model to run)

| | |
|---|---|
| Architecture | D-FINE (DETR, no NMS) |
| Input | `pixel_values` `[B, 3, H, W]` FLOAT, **RGB, 0..1** (divide by 255, **no** mean/std subtraction), **direct resize** to H×W without keeping the aspect ratio. Default 640×640 (`INPUT_SIZE`) |
| Output 1 | `logits` `[B, Q, C]` FLOAT, **not** passed through sigmoid (Q is typically 300) |
| Output 2 | `pred_boxes` `[B, Q, 4]` FLOAT, `(cx, cy, w, h)` normalised to 0..1 |
| Number of classes `C` | **exactly the number of lines in `labels.txt`** — a mismatch ⇒ the parser rejects the model and logs the reason |
| Class order | `labels.txt`, one class per line, in exactly the id order used at training time. **Recommended: `fire`, `smoke`, `flare`** |

ONNX files that **include post-processing** (inputs `images` + `orig_target_sizes`, outputs `labels/boxes/scores`, as produced by `export_onnx.py` in the D-FINE repo) are **not compatible**. `model-export` always produces the raw form above.

### Post-processing in the C++ parser (`backend/core/parser/dfine_parser.cpp`)

- Score = `sigmoid(logits[q][c])` for **each (query, class) pair** — one query can yield several classes (like D-FINE's `PostProcessor`; **not** softmax).
- Box: `(cx,cy,w,h)·(W,H)` → `left, top, w, h`, clipped to the network frame, degenerate boxes dropped.
- Per-class threshold (`DETECT_THRESHOLD`); keeps at most the 300 highest-scoring predictions; `cluster-mode=4` (no NMS in nvinfer).
- Optimisation: compares `logit` against `logit(threshold)` before computing `exp`, avoiding 24,000 `sigmoid` calls per frame.

## Bringing in your own fire/smoke/flare model

The most reliable route is to fine-tune with **HuggingFace transformers** (`DFineForObjectDetection`), because `model-export` reads exactly that checkpoint:

1. Place the fine-tuned checkpoint (with `config.json`, `model.safetensors`; `id2label` must be `{0: fire, 1: smoke, 2: flare}`) in `models/fire_flare_v1/hf/`.
2. Export + verify:
   ```bash
   docker compose --profile models run --rm model-export \
       --source /models/fire_flare_v1/hf --out /models/fire_flare_v1
   ```
   → produces `model.onnx`, `labels.txt`, `EXPORT.json`.
3. Run:
   ```bash
   MODEL_NAME=fire_flare_v1 docker compose --profile gpu up --build -d
   ```
   The `model-prepare` job builds a new engine (its name contains the ONNX content hash) before the core starts.
4. Labels → alert type via `FIRE_LABELS`, `SMOKE_LABELS`, `FLARE_LABELS` (defaults `fire`/`smoke`/`flare` — they match out of the box).
5. Add a golden test suite `tests/golden/fire_flare_v1.txt` + reference images (see [06](../test/testing.md)).

If you train with the original `Peterande/D-FINE` repo (`.pth` + yml format): convert to HF format (transformers has a conversion script for the original D-FINE checkpoints — **not verified here**), or export a raw ONNX that matches the contract yourself and drop `model.onnx` + `labels.txt` directly into `models/<name>/`. The original repo-format weights (`dfine_n_coco.pth`) are downloaded with `FETCH_PRETRAINED=1`.

### Training tips (for reference, not verified here)

- A stadium has many things that are easily confused with fire/flares: **floodlights, red/orange shirts and flags, glaring sunlight, stage smoke machines, fireworks in shows**. Include **hard negative images** of these in the training set.
- Smoke/smoke flares: needs day/night, sun/rain data and high camera angles like the real installation.
- Keep the class order consistent across the data, `id2label` and `labels.txt`.

## TensorRT engine

- Path: `models/<name>/engine_<fnv1a(model.onnx)>_b<batch>_gpu<id>_<fp32|int8|fp16>.engine`.
- The **content fingerprint** in the name ⇒ replacing `model.onnx` always triggers a new engine build; an **old engine of a different model is never run by mistake** (a dangerous silent failure).
- Changing `BATCH_SIZE`, `NETWORK_MODE` (0=FP32, 1=INT8, 2=FP16) or the GPU also triggers a rebuild.
- Build time: several minutes for FP16; reloading takes a few seconds.
- The engine depends on the **GPU architecture and the TensorRT version**: an engine built for one GPU architecture (for example Ampere) is **not usable** on another (for example the L4's Ada) — it must be rebuilt on the target machine (the `model-prepare` job does this).
- nvinfer has a quirk: it **ignores** `model-engine-file` if the file does not yet exist and writes the newly built engine under the **default name** `model.onnx_b<batch>_gpu<id>_<prec>.engine`. `fs_core` **deletes the stale default file before building** and **renames the new engine to the hashed name after building** (`discardStaleDefaultEngine` / `adoptDefaultEngine`). Without this step every start would rebuild for minutes.

## The nvinfer config is rendered, not handwritten

`fs_core` reads the template `backend/core/config/pgie_<arch>.txt.in` and substitutes the `${...}` variables: `GPU_ID`, `BATCH_SIZE`, `INPUT_SIZE`, `NETWORK_MODE`, `PRECISION`, `NUM_CLASSES` (**= number of lines in `labels.txt`**), `MODEL_DIR`, `PARSER_LIB`, `ENGINE_FILE`, `DETECT_THRESHOLD`, `INFER_INTERVAL`. The renderer is **strict**: an undefined variable is an error (comment lines starting with `#` are copied verbatim). Set `PGIE_CONFIG` to use a custom config file as-is instead of rendering.

Important nvinfer key: an ONNX with dynamic axes ⇒ use `infer-dims=3;H;W`. (`network-input-shape` is a key of the `nvdspreprocess` plugin, **not** of nvinfer — using it by mistake reports "unknown or legacy key" and the engine build fails.)

## "Test subject" model in YOLOv8 format

To test the pipeline on **real smoke**, the repo additionally supports YOLO-family models exported to ONNX in v8 style (`MODEL_ARCH=yolov8`; parser `yolov8_parser.cpp`, template `pgie_yolov8.txt.in`; letterbox, `output0 [B,4+C,A]` with already-sigmoided probabilities, NMS done by nvinfer). Trial model: `kenantabak/yolo26s-wildfire-smoke-early-detection-tr` (1 class `smoke`, CC BY 4.0). **For testing only**, it is not the project's model; the main model is D-FINE.

```bash
MODEL_NAME=yolo26s_smoke MODEL_ARCH=yolov8 DETECT_THRESHOLD=0.25 MIN_CONF=0.25 ...
```

## Balancing sensitivity against false alarms

| Variable | Default | Effect |
|---|---|---|
| `DETECT_THRESHOLD` | 0.30 | score threshold in the parser (early filter) |
| `MIN_CONF` | 0.5 | threshold for a frame to count as "positive" |
| `CONFIRM_HITS` / `CONFIRM_WINDOW_MS` | 3 / 3000 | needs ≥3 positive frames within 3 seconds before alerting |
| `COOLDOWN_MS` | 10000 | pause between two alerts for the same camera/type (unless severity increases) |
| `INFER_INTERVAL`, `DROP_FRAME_INTERVAL` | 0, 0 | reduce GPU load by inferring less often |
| `NETWORK_MODE` | 2 (FP16) | FP32 compared with FP16 on D-FINE-N: same results |

The trial smoke model only scores ~0.5–0.6 on real images (published mAP@50 94%), so a model of that kind needs a lower `MIN_CONF`. The final values for the real model must be chosen from stadium data (precision/recall curves), not guessed.
