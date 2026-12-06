# 06 — Testing

One command runs everything: **`bash tests/run-all.sh`** (Git Bash / WSL / Linux). Logs for each layer are in `tests/.logs/`.

```
bash tests/run-all.sh                  run everything (the GPU layer skips itself if the NVIDIA runtime is missing)
bash tests/run-all.sh --skip-gpu       skip the layer that needs a GPU
bash tests/run-all.sh --skip-e2e       skip e2e (~2–3 minutes)
bash tests/run-all.sh --only golden    a single layer: static | unit | frontend | e2e | golden
```

## 1. Five layers

| # | Layer | What it checks | Needs GPU | Time (warm cache) |
|---|---|---|---|---|
| 1 | **static** | `docker compose config` is valid; syntax of every shell script; format of `*.lock` files (5 fields, valid sha256); no CRLF in scripts that run in Linux containers | no | a few seconds |
| 2 | **unit** | `ctest` **runs right inside `docker build`** (a failing test ⇒ the image is not produced) | no | a few seconds to a few minutes |
| 3 | **frontend** | `tsc -b` + `vite build` + blocks inline `<script>` (CSP) | no | a few seconds |
| 4 | **e2e** | the control plane through **real Kafka + the real backend** with 12 virtual workers | no | ~2–3 minutes |
| 5 | **golden** | the model on **real images** through the **exact production pipeline** + negative controls | yes | a few tens of seconds (engine cached) |

### 1.1 Unit layer (C++)

| Suite | What it checks |
|---|---|
| `app_tests` | scheduler (966/96, N+1, cap, sticky, the invariant "no card exceeds the cap with 1–15 workers"), cluster (debounce, reap, resend), alert store (cooldown, escalation, resolved, **de-duplication per (camera, type)**), SSE hub, JSON protocol (rejects invalid values) |
| `core_tests` | `Confirmer` (≥3 frames/3 seconds, cooldown, escalation, forgetting a camera), severity levels, URI mapping, template rendering (unknown variable = error, comments copied verbatim), label counting, **engine fingerprint**, **adopting/discarding the default engine** |
| `parser_tests` | D-FINE and YOLOv8 parsers on **synthetic tensors**: decode maths, per-class threshold, edge clipping, dropping degenerate boxes, top-K limit, with/without batch dimension, transposed layout; **rejects** class-count mismatch / missing output / scores that are logits |

### 1.2 e2e layer (`backend/app/tools/e2e.cpp` → `fs_e2e`)

The program plays the role of **12 virtual workers**: it sends heartbeats to `fs.heartbeats`, **reads `fs.assignments` independently of the API**, sends detections to `fs.detections`, then checks through HTTP/SSE and through Kafka. 12 scenarios, 67 checks:

1. 12 workers share all **966** cameras; each camera has exactly **one** owner; nobody exceeds **96**.
2. Losing 1 card ⇒ 11 cards carry all 966; the dead card receives a **tombstone**.
3. Losing one more ⇒ **exactly 6 cameras have no owner**, every card has **exactly 96**, no overstuffing.
4. Recovery when a card comes back.
5. A worker reports the wrong camera count ⇒ the backend **resends** the assignment.
6. A valid detection ⇒ appears in `/api/alerts` with every field correct.
7. `fire`, `smoke` and `flare` are all accepted.
8. De-duplication per (camera, type): the same type is merged; a different type and escalation pass through; passes again after the cooldown.
9. Corrupt messages and invalid values go to the **DLQ**; the backend stays healthy.
10. SSE: an alert reaches the client within a few seconds; the client is released on disconnect.
11. The API changes state: `200`, `400` (invalid state), `404` (unknown id); an alert after `resolved` passes immediately.
12. `/api/cameras`, `/api/workers` are consistent with the state.

**Preconditions:** the backend has **no other workers** (no sim-worker/core) and uses shortened timings — `run-all.sh` presets `WORKER_TIMEOUT=6 REBALANCE_DEBOUNCE=1 ALERT_COOLDOWN=5`, stops the running stack by itself and brings up a clean one (**the e2e layer stops the running UI stack**).

### 1.3 Golden layer (`backend/core/tools/fs_detect.cpp`)

`fs_detect` feeds **real images** through the **exact production pipeline and configuration**: the same `Config`, the same rendered nvinfer config, the same parser, the same TensorRT engine. The assertion suites are in `tests/golden/*.txt`:

```
# <image> | <assertion> ; <assertion> ; ...
/fixtures/images/coco_cats.jpg | cat>=0.85@12,55,316,471 ; cat>=0.8#2 ; remote>=0.85 ; sofa>=0.75 ; !person>=0.3
```

| Syntax | Meaning |
|---|---|
| `label>=0.8` | at least 1 detection of that label with score ≥ 0.8 |
| `label>=0.8#2` | at least 2 such detections |
| `label>=0.8@l,t,r,b` | a detection with IoU ≥ 0.5 against the box (original image coordinates); `~0.7` changes the IoU threshold |
| `!label>=0.5` | there **must not** be such a detection (negative assertion) |

**Principle: expected values come from an INDEPENDENT reference**, never from the pipeline's own output:

| Suite | Model | Independent reference | Result |
|---|---|---|---|
| `dfine_n_coco` | D-FINE-N (COCO) | original HuggingFace PyTorch | 14/14: 2 cats (IoU against the PyTorch boxes), remote, sofa, + negatives |
| `yolo26s_smoke` | YOLO26s on **real** smoke (test subject) | ONNX Runtime CPU | 3/3: detects smoke in 2 public images; **0 detections** on an image without smoke |

The reference images are sha256-pinned in `tests/fixtures.lock` and downloaded into `tests/fixtures/` (not committed to git) with `docker compose --profile test run --rm test-fixtures`. Sources: COCO val2017 #39769 (CC BY 2.0), two smoke-column images from Wikimedia Commons (public domain).

#### Negative controls — the test suite MUST be able to fail

`run-all.sh` re-runs the D-FINE suite with **deliberately broken preprocessing** and requires the suite to **report a failure**:

| Broken variant | Simulated bug | Observed result |
|---|---|---|
| `net-scale-factor=1.0` | forgot to divide by 255 | caught |
| `maintain-aspect-ratio=1` + `symmetric-padding=1` | wrong letterbox for D-FINE | caught |

A golden suite that never fails is worthless; this step proves it can "bite". The engine is unchanged (preprocessing lives outside the engine), so it is very fast.

## 2. Adding a golden test for a new model (fire/smoke/flare)

1. Pick a few real images: with fire, with smoke, with flares, and **hard negative images** (floodlights, red shirts, glaring sunlight). Add them to `tests/fixtures.lock` (URL + sha256 + size) or place them locally.
2. Get reference boxes/scores **independent of the pipeline** (PyTorch/ONNX Runtime on the same images).
3. Write `tests/golden/<model_name>.txt`.
4. `MODEL_NAME=<name> GOLDEN_SUITE=<name> docker compose --profile test run --rm model-golden`.

## 3. What is NOT tested

- Real RTSP cameras (only tried with video files).
- Detection of real **fire** and **flares** (no model yet; only smoke through the test-subject model).
- Throughput and stability on an **L4** with 96 cameras.
- Multi-broker Kafka / broker loss.
- The frontend in a real browser (only type-check + build; no UI tests).
- Security configuration in a real network environment.

## 4. Pitfalls hit while writing tests (so they are not repeated)

- **Still images** must go through `jpegparse ! nvjpegdec`; software `jpegdec` into `nvstreammux` ⇒ `no valid frames found`.
- `gst_parse_launch` returns a **half-built pipeline** on a syntax error unless `GST_PARSE_FLAG_FATAL_ERRORS` is used — this once caused an infinite wait.
- PowerShell mangles quotes in a one-line `docker run ... bash -c "..."` ⇒ put the script in a file.
- `fetch-model.sh` must tolerate `.lock` files with **CRLF** endings (edited on Windows).
- Writing files with PowerShell `Set-Content -Encoding utf8` adds a **BOM**, which breaks the shebang.
- A laptop **sleeping** in the middle of a long run cuts the background job's time — not a test bug; re-run each layer with `--only`.
