# 08 — Troubleshooting

Every entry below is an incident that was **actually encountered** while building the system (not speculation), with its root cause and fix.

## Quick lookup by symptom

| Symptom | See section |
|---|---|
| `wsl --update` reports `REGDB_E_CLASSNOTREG` / Docker will not start | [1](#1-wsl-broken-regdb_e_classnotreg) |
| nginx returns `502 Bad Gateway` on `/api/` | [2](#2-nginx-502-after-the-backend-restarts) |
| Core is `PLAYING` but only ~5 frames pass, then it stalls, FPS = 0 | [3](#3-pipeline-stalls-after-a-few-frames) |
| Core dies with `SIGSEGV` (code 139) inside `librdkafka++` | [4](#4-core-segfault-in-librdkafka) |
| Every core start rebuilds the engine for minutes | [5](#5-tensorrt-engine-rebuilt-every-time) |
| Model "sees" wrongly: misses large objects, mislabels | [6](#6-model-gives-abnormally-wrong-detections) |
| Engine build fails with `unknown or legacy key 'network-input-shape'` | [7](#7-engine-build-fails-with-explicit-config-dims-is-invalid) |
| Core exits with code 2: `model not ready: ...` | [8](#8-core-exits-immediately-model-not-ready) |
| Parser logs `model has N classes but the config declares M classes ...` | [9](#9-class-count-mismatch-between-the-model-and-labelstxt) |
| Core runs but no alerts appear | [10](#10-no-alerts-appear) |
| Backend reports cameras with "no owner" | [11](#11-cameras-with-no-owner-cameras_unassigned--0) |
| `Permission denied` writing to `./models` | [12](#12-permission-denied-in-models) |
| e2e test fails immediately / "backend already has other workers" | [13](#13-e2e-reports-backend-already-has-other-workers) |
| `no valid frames found` with a still image | [14](#14-still-images-fail-in-the-pipeline) |
| Shell script fails oddly in a container (`^M`, `not found`) | [15](#15-crlf--bom-break-scripts) |
| UI missing fonts / demo video does not play | [16](#16-ui-blocked-by-csp) |
| Background task is "stopped for exceeding the time limit" although it did not hang | [17](#17-machine-sleep-interrupts-long-tasks) |

---

## 1. WSL broken (`REGDB_E_CLASSNOTREG`)

- **Symptom:** `wsl --update` → `WSL installation appears to be corrupted (REGDB_E_CLASSNOTREG)`; Docker Desktop will not start.
- **Cause:** the COM components of the WSL installer are corrupted/unregistered.
- **Fix (PowerShell **Admin**):**
  ```powershell
  dism /online /enable-feature /featurename:Microsoft-Windows-Subsystem-Linux /all /norestart
  dism /online /enable-feature /featurename:VirtualMachinePlatform /all /norestart
  # restart the machine, then:
  msiexec /unregister ; msiexec /regserver ; sfc /scannow
  Get-AppxPackage *WindowsSubsystemForLinux* | Remove-AppxPackage
  # download the latest .msi from github.com/microsoft/WSL/releases, install it, then:
  wsl --version
  ```
  This was resolved successfully with exactly this procedure (WSL 3.0.5.0). Then open Docker Desktop.

## 2. nginx `502` after the backend restarts

- **Cause:** nginx resolves the name `backend` **once** at startup and keeps the old IP.
- **Already fixed:** `resolver ${NGINX_LOCAL_RESOLVERS} valid=10s` + `set $api_upstream ...` in `frontend/docker/nginx/templates/default.conf.template`, so nginx re-resolves through Docker DNS (TTL 10 seconds) and the frontend comes up even when the backend is not ready yet.
- If you still see 502: `docker compose ps` — is the backend `healthy`? `curl localhost:8000/api/health`?

## 3. Pipeline stalls after a few frames

- **Symptom:** log `[stats] pipeline=PLAYING camera=4 offline=4 fps_total=0.0`; only ~5 frames/camera pass, then it stalls.
- **Cause:** sources added **dynamically** after the pipeline is already `PLAYING`: the internal `fakesink`s of `nvurisrcbin` get stuck in the preroll state, and the decoder runs out of buffer pool.
- **Diagnosis (done):** `gdb` showed the threads in `gst_base_sink_wait_preroll` and the decoder in `gst_buffer_pool_acquire_buffer`.
- **Fix (already in the code):** the source's outer bin must set **`async-handling=TRUE`** (`deepstream_engine.cpp::createSource`). Without it the bug reproduces.
- **Note:** the pipeline *still reports `PLAYING`* when stuck like this — do not trust the state; look at `fps_total` and `camera offline`.

## 4. Core segfault in `librdkafka++`

- **Symptom:** exit code 139; gdb: `SIGSEGV` in `__dynamic_cast` ← `librdkafka++.so.1`.
- **Cause:** the DeepStream (Triton) image ships **librdkafka 2.2.0** in `/usr/local`, and the binary is compiled against that version. Additionally installing `librdkafka++1` via `apt` (version 1.8.0 in `/usr/lib`) created **two versions side by side**; at runtime the loader picked the wrong one (the NVIDIA runtime rebuilds the ld cache, so a plain `ldd` in a container without a GPU disagrees with the real process).
- **Safeguards (in the repo):** no `apt install librdkafka` in the core image; `RUNPATH=/usr/local/lib:<DS>/lib`; the runtime stage copies exactly the right libraries at build time; `core.Dockerfile` **fails the build if there are ≠ 2 librdkafka files** (`ERROR: found $n librdkafka files (expected exactly 2: core + C++):`).
- **If you change the base image:** re-check these safeguards.

## 5. TensorRT engine rebuilt every time

- **Cause:** nvinfer **ignores** `model-engine-file` when the file does not exist yet and writes the engine under the **default name** `model.onnx_b<batch>_gpu<id>_<prec>.engine`. The next time it does not find the file at the configured path ⇒ it rebuilds.
- **Fixed:** `fs_core` deletes the old default file before building and **renames** the new engine to the hashed name after building (`discardStaleDefaultEngine`/`adoptDefaultEngine`, with tests).
- **Do not "fix" it by pointing the config at the default name:** that would bring back the bug of using a stale engine when `model.onnx` changes.
- Check: `ls models/<name>/engine_*.engine`; re-running `model-prepare` should take ~2 seconds.

## 6. Model gives abnormally wrong detections

- **Symptom:** misses large objects (a bus, a person standing close), mislabels, many duplicate predictions; the maximum score is only ~0.6.
- **Actually encountered:** the prebuilt ONNX `onnx-community/dfine_n_coco-ONNX` is **broken** (logits off by 8.8 compared with PyTorch).
- **Correct way to diagnose (follow in order):**
  1. Run **ONNX Runtime CPU** (and PyTorch if available) on the **same image**. If ORT gives results identical to TensorRT ⇒ the bug is not in DeepStream/TensorRT/the parser but in the **model file or in how the image is fed in**.
  2. Try preprocessing variants (RGB/BGR, ÷255, mean/std, letterbox/squash) on ORT.
  3. Compare the ONNX logits with PyTorch on the same input (the deviation should be ~1e-4).
- It is **not** caused by FP16 (FP32 was compared against FP16 and they match).
- **Prevention:** always use `model-export` (self-verifying) for a new model; run the golden suite.

## 7. Engine build fails with `Explicit config dims is invalid`

- **Cause:** the ONNX has dynamic H/W axes; the key `network-input-shape` was used by mistake (that key belongs to the `nvdspreprocess` plugin; nvinfer reports "unknown or legacy key").
- **Fix:** use `infer-dims=3;H;W` (already in the template).

## 8. Core exits immediately: `model not ready`

The log line is `model not ready: <reason>` (exit code 2); the reason states exactly what is missing. Common cases:
- `models/<MODEL_NAME>/model.onnx` is missing (`missing .../model.onnx — run ...`) → run `model-fetch` + `model-export` (or the `gpu` profile does it automatically).
- `labels.txt` is missing.
- Wrong `MODEL_ARCH` (`invalid MODEL_ARCH: '...' (supported only: dfine, yolov8)`).
- `PGIE_CONFIG` points to a file that does not exist (`PGIE_CONFIG does not exist: ...`).

## 9. Class count mismatch between the model and `labels.txt`

- **Symptom:** parser log `[dfine-parser] ERROR: model has N classes but the config declares M classes — labels.txt must match the training order and class count` (the YOLOv8 parser uses the `[yolov8-parser]` prefix); the pipeline fails.
- **Cause:** `labels.txt` does not have the same number of lines as the ONNX has classes (common when you change the model but forget to change the labels).
- **Fix:** `labels.txt` has one class per line, in **exactly the same order** as the ids at training time. The parser deliberately refuses rather than emitting wrong labels.

## 10. No alerts appear

Check in this order:
1. Does the model have fire/smoke/flare classes? **The stock COCO model does not** ⇒ there will never be an alert (see [04](04-model-d-fine.md)).
2. Do `FIRE_LABELS`/`SMOKE_LABELS`/`FLARE_LABELS` match the **class names in `labels.txt`** (case-insensitive)?
3. Do scores pass `DETECT_THRESHOLD` (0.30) and `MIN_CONF` (0.5)? A lightweight model may give scores of ~0.5–0.6.
4. Are there enough **3 positive frames within 3 seconds** (`CONFIRM_HITS`/`CONFIRM_WINDOW_MS`)?
5. Did core receive cameras? `docker compose logs core` and look for `assign: N camera` and the line `[stats] pipeline=PLAYING camera=N offline=0 fps_total=… gpu_util=…`.
6. Was the alert merged by the API (`alerts_suppressed` increasing)?

## 11. Cameras with no owner (`cameras_unassigned > 0`)

- **Cause:** insufficient capacity: `workers × 96 < total cameras` (a card was lost). The system **deliberately does not overload a card beyond 96**.
- **Fix:** bring the card/worker back; check `docker compose ps` and whether the `gpu` is still visible. With 12 cards, losing 2 leaves 6 cameras short.
- If `workers` is right but cameras are still short: check that `CAMERAS_PER_GPU` has the **same value** in the API and in core.

## 12. `Permission denied` in `./models`

- **Cause:** the file was created by root (or another user), while core runs as `fscore` (uid 10001) and nvinfer needs to write the engine into the model directory.
- **Fix:** `chown -R 10001:10001 models/` (usually not needed on Windows/Docker Desktop). The `model-fetch`/`model-export` jobs already run as uid 10001.

## 13. e2e reports "backend already has other workers"

The e2e test needs a backend with **no other workers**; it prints `ERROR: backend already has other workers (N). Stop sim-worker/core before running e2e.` Stop `sim-worker`/`core` first, or just let `bash tests/run-all.sh --only e2e` stop and rebuild a clean stack itself (**the running UI is shut down** during the test; bring it back with `docker compose --profile sim up -d`).

## 14. Still images fail in the pipeline

- **Symptom:** `no valid frames found`, `pipeline doesn't want to preroll`.
- **Cause:** software `jpegdec` + `videoconvert` feeding `nvstreammux` does not work.
- **Fix:** `jpegparse ! nvjpegdec ! nvvideoconvert ! video/x-raw(memory:NVMM),format=NV12` (already used in `fs_detect`).
- Caps in `gst_parse_launch` must **not** be wrapped in quotes; and use `GST_PARSE_FLAG_FATAL_ERRORS`, otherwise a syntax error returns a half-built pipeline and waits forever.

## 15. CRLF / BOM break scripts

- **Symptom:** `bash: ^M: bad interpreter`, `#!/bin/bash: No such file`, wrong string comparisons because of `\r`.
- **Cause:** editing on Windows (CRLF) or writing a file with PowerShell `Set-Content -Encoding utf8` (adds a BOM).
- **Safeguards:** `.gitattributes` forces LF for `*.sh`, `Dockerfile*`, `*.conf`, `*.template`, `*.lock`, `*.cpp`, `*.h`, `*.txt`; the model download script tolerates CRLF; the Dockerfile strips CR and syntax-checks at build time.
- Write scripts with an editor that saves **UTF-8 without BOM, LF**.

## 16. UI blocked by CSP

- **Symptom:** the Inter font is missing, the demo video on the camera page does not play, the console reports `Refused to ...`.
- **Non-blocking way to test:** `CSP_HEADER_NAME=Content-Security-Policy-Report-Only docker compose up -d frontend`, then watch the console.
- The CSP currently allows Google Fonts and `www.w3schools.com`. New sources (HLS/WebRTC, CDN, ...) must be added to `default.conf.template` (`connect-src`, `media-src`, `img-src`).
- **The UI has not been viewed in a real browser** during development (only headers, type-check and build were checked) — if you see display errors, check this section first.

## 17. Machine sleep interrupts long tasks

A laptop going to sleep midway makes a background task "time out" although it did not hang (the log has gaps of tens of minutes). Re-run layer by layer: `bash tests/run-all.sh --only <layer>`; disable sleep when running the full suite.

---

## Diagnostic tools used (reusable)

| Task | How |
|---|---|
| See where the pipeline is stuck | attach `gdb -p 1` to the container (needs `cap_add: SYS_PTRACE`, `seccomp=unconfined`), `thread apply all bt` |
| See which libraries are actually loaded | `gdb ... info sharedlibrary` at crash time; compare with `ldd` **with** `--gpus all` |
| Verify the model independently | ONNX Runtime CPU / PyTorch on the same image (see [04 §2](04-model-d-fine.md#2-the-model-processing-chain)) |
| Draw detection boxes on an image | pipeline `nvinfer ! nvdsosd ! jpegenc`, then view the image |
| Measure pure GPU performance | `trtexec --onnx=... --fp16 ...` |
| See which nvinfer keys are supported | `strings libnvdsgst_infer.so \| grep ...` |
