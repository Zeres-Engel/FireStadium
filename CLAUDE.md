# CLAUDE.md

> Full human-oriented documentation (architecture, API, operations, troubleshooting): see `README.md` and the `docs/` directory. This file is the condensed version for coding assistants.

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Overview

"Trống Đồng Stadium": a fire/smoke camera-monitoring system whose stadium map is shaped like a Đông Sơn bronze drum. All code comments, log/error messages, tooling output and documentation are in English; only the dashboard's end-user UI copy (e.g. zone pattern names, "TRỐNG ĐỒNG STADIUM", status labels) remains Vietnamese. Language convention: write all new comments, log messages and docs in English; keep end-user UI copy as the product requires.

**Hard constraints from the owner: the backend is 100% C++ and the message bus is Kafka. Don't introduce Python, RabbitMQ, or another inference stack; the inference engine must be DeepStream C++.**

Target scale: **966 cameras**, GPU inference on NVIDIA L4 cards. Validated sizing: one L4 runs **96 cameras stably at ~70% utilization**, so 96 is a hard per-card cap (`CAMERAS_PER_GPU`). 966/96 → 11 cards minimum, but 10×96 = 960 < 966, so surviving one card failure needs **12 cards** (N+1). Don't raise the cap or drop the 12th worker without re-checking this arithmetic.

## Layout

- `frontend/` — React/Vite SPA served by nginx (which also proxies `/api/` to the backend).
- `backend/common/` — C++ library `fs_common` shared by app and core: Kafka producer/consumer wrappers (librdkafka), JSON protocol + topic names (`fs/protocol.h`), util/logging. Namespace is `fs`.
- `backend/app/` — control plane `fs_api`: scheduler, worker registry, alert store, HTTP API + SSE (cpp-httplib). Also `tools/sim_worker.cpp` → `fs_sim_worker`.
- `backend/core/` — the inference engine `fs_core`, **one process = one GPU card**, DeepStream 7.1 C++.
- `backend/*/tests` are plain-assert C++ test executables (no framework) run by ctest.

## Docker layout

All Dockerfiles live next to the code they build; `docker-compose.yml` (repo root) wires them together. Each file's header comment documents its context, targets and args. Every Dockerfile has a sibling `<name>.dockerignore` in **allowlist** form (`*` then `!path`), so editing one component doesn't invalidate another's build cache.

- `backend/docker/app.Dockerfile` (context `./backend`) — targets `api` (default, `fs_api`) and `sim` (`fs_sim_worker`). Builds + runs ctest in the `build` stage, runtime image has only shared libs (~138 MB), user `fsapp` (10001), `HEALTHCHECK` = `fs_api --health` (no curl in the image).
- `backend/docker/core.Dockerfile` (context `./backend`) — DeepStream 7.1 image for `fs_core`, user `fscore` (10001, group `video`), `/models` volume is the only writable place, `HEALTHCHECK` = a heartbeat file (`HEALTH_FILE`, default `/tmp/fs_core.alive`) that `fs_core` rewrites every heartbeat while the pipeline is PLAYING. `start-period` is 600 s because the first start builds a TensorRT engine. Run with `init: true`.
- `backend/docker/kafka/` — `Dockerfile` + `create-topics.sh` (the `kafka-init` job): waits for the broker, creates topics, then **converges** topic configs with `kafka-configs --alter` (so changing retention in the script takes effect on existing topics), warns if a partition count drifted, and fails if `fs.assignments` isn't 1 partition + compacted. Env: `REPLICATION`, `MIN_ISR`, `*_PARTITIONS`, `*_RETENTION_MS`.
- `backend/docker/model-fetch/` — POSIX-sh downloader driven by `models.lock` (sha256 + size verified, atomic `.part` rename, idempotent, uid 10001). `backend/docker/model-export/` — pinned CPU PyTorch image for the one-shot ONNX export + numeric verification (see Model pipeline). Both write into the bind-mounted `./models` (not a named volume, so the owner can drop a trained model there).
- `frontend/docker/Dockerfile` — Node build (fails on TS errors and on any inline `<script>` in `dist/index.html`) → `nginxinc/nginx-unprivileged` (user `nginx` 101, **listens on 8080**). `frontend/docker/nginx/nginx.conf` + `templates/default.conf.template` (envsubst'ed at start: `API_UPSTREAM`, `CSP_HEADER_NAME`, resolver auto from `/etc/resolv.conf`).
- `frontend/docker/Dockerfile.dev` — Vite + HMR container for `docker compose --profile dev up frontend-dev` (polling file watch, `/api` proxied via `VITE_API_PROXY`, see `frontend/vite.config.ts`).
- Compose hardening: `cap_drop: [ALL]`, `no-new-privileges`, `read_only` (backend, sim, frontend), log rotation, mem/pid limits, `depends_on: service_healthy`. `.gitattributes` forces LF on shell scripts/Dockerfiles/templates (CRLF breaks shebangs in Linux containers).

## Commands

- Tests: `bash tests/run-all.sh` (see Testing).
- Whole stack, no GPU needed (simulated workers): `docker compose --profile sim up --build -d` → UI http://localhost:8080, API http://localhost:8000. Builds run the C++ unit tests (`ctest`) inside `docker build`; a failing test fails the image build.
- Real engine on GPU: `docker compose --profile gpu up --build -d` (needs NVIDIA container runtime; first start builds a TensorRT engine, minutes). Local single-GPU dev: `CORE_REPLICAS=1 TOTAL_CAMERAS=4 CAMERAS_PER_GPU=4 BATCH_SIZE=4 docker compose --profile gpu up -d` — all of `TOTAL_CAMERAS`, `CAMERAS_PER_GPU`, `CORE_REPLICAS`, `SIM_REPLICAS`, `RTSP_URI_TEMPLATE`, `PGIE_CONFIG`, `FIRE_LABELS`, `SMOKE_LABELS`, `MUX_LIVE` are overridable env vars in `docker-compose.yml`.
- Checks: `GET /api/status` (capacity, N+1 flag, unassigned cameras, kafka failures), `/api/workers`, `/api/cameras`, `/api/alerts`, SSE `/api/stream`. Failover test: `docker stop firestadium-sim-worker-1`, wait ~20 s, re-read `/api/status`.
- Frontend (from `frontend/`): `npm run dev` (Vite :5173), `npm run build` (`tsc -b && vite build`, the only static check). No linter/formatter.
- There is no C++ toolchain on the Windows host: compile and run the C++ tests via `docker compose build backend` / `docker compose build core`.
- Kafka topics are created by the `kafka-init` service; inspect with `docker exec bronze-drum-kafka /opt/kafka/bin/kafka-console-consumer.sh --bootstrap-server kafka:9092 --topic <t> --from-beginning`.

## Testing

One command runs everything: `bash tests/run-all.sh` (flags: `--skip-gpu`, `--skip-e2e`, `--only static|unit|frontend|e2e|golden`). Logs go to `tests/.logs/`. Run it from Git Bash/WSL/Linux; GPU stages auto-skip without the NVIDIA runtime.

1. **static** — `docker compose config`, shell syntax, `*.lock` format (5 fields, valid sha256), no CRLF in container-side scripts.
2. **unit** — C++ `ctest` runs *inside* `docker build` (a failing test fails the image): scheduler/cluster/alert-store/protocol (`backend/app/tests`), confirmer, config render, engine fingerprint/adopt, **D-FINE and YOLOv8 parser decoding on synthetic tensors** (`backend/core/tests`).
3. **frontend** — `tsc -b` + `vite build` + the inline-`<script>` CSP guard.
4. **e2e** (`backend/app/tools/e2e.cpp` → `fs_e2e`, ~3 min) — control plane over **real Kafka + real backend**, no GPU: 12 virtual workers heartbeat and read `fs.assignments` independently of the API. Checks: 966 cameras split, each owned once, ≤96/card; lose 1 card (tombstone, still 966); lose 2 (exactly 6 unassigned, every card exactly 96); recovery; resend on count mismatch; detections reach `/api/alerts`; fire/smoke/flare all accepted; dedup per (camera,type) incl. escalation and post-cooldown; bad messages land in `fs.detections.dlq`; SSE delivery; alert state API (200/400/404). It needs a backend with **no other workers** and short timers (`run-all.sh` sets `WORKER_TIMEOUT=6 REBALANCE_DEBOUNCE=1 ALERT_COOLDOWN=5`).
5. **golden** (GPU; `backend/core/tools/fs_detect.cpp`) — runs real images through the *production* pipeline (same rendered nvinfer config, parser, TensorRT engine). Suites in `tests/golden/*.txt` (syntax at the top of `fs_detect.cpp`: `label>=score`, `#count`, `@l,t,r,b` IoU box, `!label` negative). **Expectations come from independent references** (original PyTorch for D-FINE, ONNX Runtime for the smoke model), never from the pipeline's own output. Fixtures are pinned by sha256 in `tests/fixtures.lock` (`docker compose --profile test run --rm test-fixtures` → `tests/fixtures/`).
   - `dfine_n_coco`: COCO cats image → cat 0.96/0.93, remote, sofa with IoU vs PyTorch boxes, plus negatives.
   - `yolo26s_smoke`: a **real smoke detector** (YOLO26s, 1 class, CC BY 4.0, pinned in `models.lock`) on two public-domain wildfire-smoke photos + a no-smoke negative. It exists only as a test vehicle (`MODEL_ARCH=yolov8`); it is not the project's model.
   - **Negative control**: the D-FINE suite is re-run with deliberately broken preprocessing (no ÷255; letterbox instead of squash) and **must fail**. A golden suite that can't fail is worthless; this proves it bites.
- Test pitfalls found while building this: (a) still images must go through `jpegparse ! nvjpegdec` — software `jpegdec` into `nvstreammux` yields "no valid frames found"; (b) `gst_parse_launch` returns a half-built pipeline on a syntax error unless you use `GST_PARSE_FLAG_FATAL_ERRORS` (we waited forever on one); (c) PowerShell strips quotes/escapes in one-line `docker run ... bash -c`, so put test scripts in files; (d) `fetch-model.sh` must tolerate CRLF (lock files edited on Windows) and allows http because every file is sha256-pinned.
- Not covered by tests: real RTSP cameras, real fire/flare detection (no such model exists yet), L4 throughput, multi-node Kafka, the frontend in a real browser (only type-check/build).

## Backend architecture

Only events travel through Kafka; video frames never do (each core process pulls RTSP and decodes with NVDEC on its own card). Topics (`fs/protocol.h`, created in `docker-compose.yml`):

- `fs.detections` — key `camera_id`, 12 partitions, 7 d. core → api. Invalid messages are forwarded by the api to `fs.detections.dlq`.
- `fs.heartbeats` — key `worker_id`, 5 min. core → api. Carries `cameras` (= cameras *assigned*, must equal what the scheduler thinks), measured `gpu_util` (NVML, -1 if unreadable), `cameras_offline`.
- `fs.assignments` — key `worker_id`, 1 partition, **compacted**. api → core. A value is the full camera list for that worker; a **tombstone (null value) means the worker was declared dead**. Workers read this partition from the beginning with `assign()` (no consumer group), filter by their own key, and apply only the last value after a 1 s quiet period (so replaying history doesn't churn streams).

Control loop (`app/src/main.cpp`, `cluster.cpp`, `scheduler.cpp`): heartbeat from an unknown worker → mark dirty; a reaper thread rebalances after a 2 s debounce and declares a worker dead after 15 s without heartbeat; if a heartbeat's camera count disagrees with the scheduler, `assign` is re-sent. The scheduler is sticky (moves cameras only on worker join/leave), enforces the 96 cap, and leaves overflow cameras *unassigned* instead of overloading a card. Alerts: the same **(camera, type)** within 30 s is suppressed unless severity escalates (keyed by type too, otherwise a `flare` right after a `smoke` on one camera would be silently dropped). All api state (workers, alerts, assignments) is **in memory, single instance**; restarting the api loses alert history and it can't scale out without an external store.

Producers are idempotent with `acks=all`; consumers commit offsets *after* the handler finishes (at-least-once). `fs_core` (`backend/core/src`): `deepstream_engine.cpp` builds one pipeline `nvurisrcbin ×N → nvstreammux → nvinfer → fakesink` with a probe on nvinfer's src pad; sources are added/removed at runtime on the GLib main-loop thread. `confirm.cpp` requires ≥3 positive frames in 3 s (per camera+class) before emitting an alert; `Controller` in `main.cpp` refuses to exceed the 96 cap even if told to.

The map frontend subscribes to `/api/stream` via `frontend/src/modules/stadium-map/mock/useBackendAlerts.ts` and re-dispatches the existing `bronze-drum:alert` event. The map only draws 40 cameras (`cam-001..040`), so alerts for cam-041..966 are dropped client-side. The frontend's own simulator still runs alongside the real stream. Camera ids are `cam-%03d` in both the backend and `cameraPositions.ts`; keep the format identical.

## Model pipeline (D-FINE)

Detection model: **D-FINE nano** (DETR, no NMS), run through DeepStream `nvinfer` with a C++ bbox parser. Alert types are `fire`, `smoke`, `flare` (a signal flare; severity capped at `high`, only `fire` can be `critical`) — end to end: `fs/types.cpp::validAlertType`, `core/src/confirm.cpp`, `deepstream_engine.cpp::classify`, frontend `AlertType` + `alertMeta.ts`.

- **The shipped weights are the original COCO model (80 classes). COCO has no fire/smoke/flare, so it cannot detect them.** It exists to exercise the pipeline and as the fine-tuning starting point. The owner will train the real 3-class model later (class order `fire, smoke, flare`); everything is built so it can be dropped in: `models/<name>/{model.onnx,labels.txt}` + `MODEL_NAME=<name>`. Contract and training notes: `models/README.md`.
- Model chain (compose, in order): `model-fetch` → `model-export` → `model-prepare` → `core`. `model-fetch` downloads + sha256-verifies the **original HuggingFace checkpoint** (`ustc-community/dfine-nano-coco`) listed in `backend/docker/model-fetch/models.lock` (URLs pinned to commit; `FETCH_PRETRAINED=1` also pulls the repo-format `.pth`). `model-export` (`backend/docker/model-export/export_dfine.py`, Python/PyTorch, CPU, **isolated one-shot converter, not part of the C++ runtime**) turns an HF checkpoint into `model.onnx` + `labels.txt` in the core contract and **fails if ONNX Runtime vs PyTorch disagree** beyond tolerance (measured ~3e-4). It is also how a fine-tuned HF checkpoint gets in: `model-export --source /models/<name>/hf --out /models/<name>`.
- **Do not use `onnx-community/dfine_n_coco-ONNX`.** Its ONNX diverges hugely from the original weights (max|Δlogits| ≈ 8.8; the COCO two-cats image: PyTorch gives cat 0.96/0.93, that ONNX misses both and large objects in general) — diagnosed by showing ONNX Runtime CPU reproduces the same wrong output as TensorRT (so not a DeepStream/TensorRT/parser bug). FP32 vs FP16 made no difference. When detections look weak, first compare against an independent ONNX Runtime/PyTorch run on the same frame before suspecting the pipeline.
- `fs_core` renders the nvinfer config at startup from `core/config/pgie_dfine.txt.in` (`core/src/pgie.cpp`): batch, precision, engine path and `num-detected-classes` (= line count of `labels.txt`) all derive from env/files. `PGIE_CONFIG` set ⇒ that file is used verbatim instead. The renderer is strict: an undefined `${VAR}` is an error (comment lines starting with `#` are copied verbatim).
- `fs_core --prepare` (compose job `model-prepare`, runs before `core`) validates the model and **builds the TensorRT engine once**, then exits. The engine path is `<model dir>/engine_<fnv1a-of-model.onnx>_b<batch>_gpu<id>_<fp32|int8|fp16>.engine`: the content hash is in the name so **replacing `model.onnx` can never reuse a stale engine** (a silent wrong-model failure otherwise); changing `BATCH_SIZE`/`NETWORK_MODE`/GPU also rebuilds (≈6 min FP16 on an RTX 3070 Laptop; a cached engine loads in ~1.5 s).
- Parsers: `core/parser/dfine_parser.cpp` (main) and `core/parser/yolov8_parser.cpp` (YOLOv8-format test vehicle, `MODEL_ARCH=yolov8`: letterbox, `output0 [B,4+C,A]`, NMS done by nvinfer) are built into one `libnvdsinfer_parsers.so`; `MODEL_ARCH` picks `pgie_<arch>.txt.in`. D-FINE parser: Input `pixel_values [B,3,H,W]` (RGB, ÷255, no mean/std, squash-resize ⇒ `maintain-aspect-ratio=0`), outputs `logits [B,Q,C]` (pre-sigmoid) and `pred_boxes [B,Q,4]` (cx,cy,w,h normalised). Score = sigmoid per (query,class) like D-FINE's PostProcessor, `cluster-mode=4`. It **rejects** a model whose class count ≠ `labels.txt` count. ONNX exports with the post-processor baked in (`images`+`orig_target_sizes` → `labels/boxes/scores`) are incompatible. Unit-tested without a GPU (`tests/test_parser.cpp`).
- nvinfer keys: use `infer-dims=3;H;W` for the dynamic H/W of the ONNX. `network-input-shape` is an **nvdspreprocess** key, not nvinfer's (it's rejected as "unknown or legacy key" and the engine build then fails with "Explicit config dims is invalid").
- Measured on the dev GPU (RTX 3070 Laptop, TensorRT 10.3, FP16, trtexec, GPU-only, batch 8): ~10 ms per batch of 8 (≈600 img/s). That excludes decode/preprocess/parse and is **not** an L4 number. Per-camera sampling rate (`DROP_FRAME_INTERVAL`, `INFER_INTERVAL`) is the main sizing lever, so re-validate the "96 cameras per L4 at ~70%" figure on L4 with real RTSP and the real model.

## Backend pitfalls (learned the hard way)

- **nvinfer ignores `model-engine-file` when that file does not exist yet**: it saves a freshly built engine under its own default name `<dir>/model.onnx_b<batch>_gpu<id>_<prec>.engine`. Left alone, the next start finds nothing at the configured (hash-named) path and rebuilds for minutes every time. `fs_core` therefore calls `discardStaleDefaultEngine` before building and `adoptDefaultEngine` (rename) after (`core/src/pgie.cpp`, covered by `testEngineAdopt`). Don't "fix" it by pointing the config at the default name: that reintroduces the stale-engine-after-model-swap bug.

- **Dynamically added sources must have `async-handling=TRUE` on the wrapper bin** (`createSource`). Without it the internal fakesinks of `nvurisrcbin` stay in preroll, the decoders run out of buffer-pool, and the whole pipeline freezes after ~5 frames per camera while still reporting `PLAYING`. Diagnosed with gdb: threads blocked in `gst_base_sink_wait_preroll` and decoders in `gst_buffer_pool_acquire_buffer`.
- Engine caching is handled by `fs_core` itself (see "nvinfer ignores `model-engine-file`..." above): engines live next to the ONNX in the bind-mounted `./models/<name>/`.
- `core/config/pgie_fire_smoke.txt` is a **template**: it needs a real fire/smoke ONNX plus a matching bbox parser (assumes the community DeepStream-Yolo library). No such model is in the repo. `FIRE_LABELS`/`SMOKE_LABELS` map model labels to `fire`/`smoke` (case-insensitive).
- Throughput numbers from file sources are meaningless for sizing: files decode far faster than real time. With `live-source=1` and partial batches the mux emits a batch every `batched-push-timeout` (40 ms ⇒ max ~25 fps per camera); lower `MUX_TIMEOUT_US` for 30 fps cameras. The "96 cameras at ~70% on an L4" figure was supplied by the owner and has NOT been reproduced here (dev GPU is an RTX 3070 Laptop under WSL2).
- **Never `apt install` librdkafka in the core image.** The DeepStream Triton base ships librdkafka 2.2.0 in `/usr/local` (headers + libs) and `fs_core` is compiled against it. An apt copy (1.8.0 in `/usr/lib`) makes the loader pick the wrong one at runtime (the NVIDIA container runtime rebuilds the ld cache, so plain `ldd` in a CPU-only `docker run` can disagree with the real process) and `fs_core` dies with SIGSEGV in `__dynamic_cast` inside `librdkafka++`. Defences now in place: `INSTALL_RPATH=/usr/local/lib:<DS>/lib` in `core/CMakeLists.txt`, the build stage copies the exact libs into runtime, and `core.Dockerfile` fails the build if more than one librdkafka pair exists. If you change the base image, re-check this.
- `cmake --install` strips the build-tree RPATH; `fs_core` needs `INSTALL_RPATH` or it can't find `libnvds*.so` (the `ldd | grep "not found"` guard in the Dockerfile catches it).
- Non-root core: files in `./models` created by root (e.g. by hand or an old container) may not be writable by `fscore` (uid 10001), and nvinfer needs write access to the model directory to save a freshly built engine → `chown 10001:10001` them (the fetch/export jobs already run as 10001).
- The compose frontend publishes `8080:8080` (container port is 8080, not 80, because nginx is unprivileged).
- Dev containers need `NVIDIA_DRIVER_CAPABILITIES=compute,video,utility` (video = NVDEC, utility = NVML); the compose file and Dockerfile already set it.
- RabbitMQ is gone; the old `rabbitmq-data` docker volume may still exist and can be deleted.

## Frontend architecture

Routes (`src/App.tsx`): `/` and `/map` → `StadiumMapPage`; `/zones/:zoneId` → `ZoneDetailPage` (`all` shows every camera; an unknown id silently falls back to Zone 1); `/cameras/:id` → placeholder. Everything lives in `src/modules/stadium-map/`.

- **Geometry is the source of truth** (`data/cameraPositions.ts`): an outer octagon is split into 10 zones by `lerp`-based split parameters, and `ZONES`, `ZONE_DIVIDERS` and `CAMERAS` are all *computed at import time*. The 40 map cameras are generated (4 per zone, ids `cam-001`…`cam-040`). The outer corner cameras (`oi` 0 and 3) scan the next zone as well, so `CameraMeta.zones` is an array, and one alert can light up several zones.
- **Coordinate space**: the SVG is designed in a ~1000×720 viewBox centred at (500, 360). `StadiumLayout` shrinks the stadium by `scaleRatio = 0.82` toward that centre so it sits inside the drum; camera positions are pre-scaled by the same 0.82 in `cameraPositions.ts`. Keep the two in sync when changing either.
- **3D is faked with CSS**: `StadiumLayout` draws the drum as stacked SVG rings (`RINGS` radii are deliberately perspective-compensated for the tilt, so don't "normalise" them). `StadiumMapPage` applies `rotateX/rotateZ` to `.iso-map-wrapper` from the mouse position; 2D mode zeroes the rotation. Most of the visual work is in `StadiumLayout.tsx` and `src/styles/global.css`.
- **Alert flow**: `mock/mockAlerts.ts` builds the initial `Record<cameraId, CameraState>` with preset alerts; `mock/useAlertSimulator.ts` fires a random alert every 10 s as a `window` CustomEvent `bronze-drum:alert`; `mock/useBackendAlerts.ts` feeds the same event from the real backend. Each page keeps its own `cameraStates` and its own listener for that event.

## Frontend pitfalls

- State is **per page, not shared**: navigating map ↔ zone resets `cameraStates` to the mock initial state, and the simulator/SSE hooks only run on `StadiumMapPage`.
- `useAlertSimulator` guards with a `started` ref; under `React.StrictMode` in dev the effect cleanup clears the interval and the remount then returns early, so simulated alerts may never fire in `npm run dev`.
- `ZONE_SUBTITLES` is duplicated in `StadiumLayout.tsx` and `ZoneDetailPage.tsx` with different contents. "Active alert" logic is duplicated across both pages too (the map's `alertZones` doesn't exclude `resolved`, but `zoneAlerts` does).
