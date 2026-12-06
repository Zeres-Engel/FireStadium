# — Configuration reference

All configuration is via **environment variables**. With `docker compose`, set them before the command or in a `.env` file at the repository root; compose passes them down to the containers. The defaults below are the **code** defaults (unless noted otherwise).

## Shared / sizing

| Variable | Default | Used in | Meaning |
|---|---|---|---|
| `KAFKA_BROKERS` | `kafka:9092` | api, core, sim, e2e | comma-separated broker list |
| `TOTAL_CAMERAS` | `966` | api, e2e | total number of cameras (ids `cam-001`…) |
| `CAMERAS_PER_GPU` | `96` | api, core, sim, e2e | **hard cap** of cameras per card (96 = the level validated at 70% utilisation). The core trims itself if assigned more |
| `CORE_REPLICAS` | `12` | compose | number of core processes (= 11 minimum + 1 N+1 spare) |
| `SIM_REPLICAS` | `12` | compose | number of simulator workers |

## Control plane — `fs_api`

| Variable | Default | Meaning |
|---|---|---|
| `PORT` | `8000` | HTTP port |
| `WORKER_TIMEOUT` | `15` (seconds) | no heartbeat for longer than this ⇒ the worker is considered dead |
| `REBALANCE_DEBOUNCE` | `2` (seconds) | wait to batch several changes before rebalancing |
| `ALERT_COOLDOWN` | `30` (seconds) | alert de-duplication per (camera, type) |
| `MAX_SSE_CLIENTS` | `64` | maximum number of SSE clients (beyond that ⇒ `503`) |
| `HTTP_THREADS` | `96` | HTTP threads; **each SSE client holds one thread**, so this must be ≥ `MAX_SSE_CLIENTS` + room for regular requests |

## Core — `fs_core`

### Identity, network, camera sources

| Variable | Default | Meaning |
|---|---|---|
| `WORKER_ID` | hostname | worker identifier (the key in Kafka). Each Docker replica has its own hostname |
| `GPU_ID` | `0` | GPU card to use (several cards on one host: one `GPU_ID` per process) |
| `HEARTBEAT_INTERVAL` | `5` (seconds) | heartbeat period |
| `RTSP_URI_TEMPLATE` | — | URI template, `{id}` is replaced by `cam-001`… (e.g. `rtsp://nvr:554/{id}`) |
| `CAMERA_URI_FILE` | — | JSON file `{"cam-001":"rtsp://..."}`; **takes precedence over** the template |
| `RTSP_TCP` | `1` | `1`: RTP over TCP (more stable than UDP) |
| `RTSP_LATENCY_MS` | `200` | jitter buffer size |
| `RTSP_RECONNECT_S` | `10` | no data for longer than this ⇒ reconnect (retries indefinitely) |
| `OFFLINE_AFTER_S` | `10` | no frame for longer than this ⇒ the camera counts as offline (reported in the heartbeat) |
| `HEALTH_FILE` | `/tmp/fs_core.alive` | "still alive" file for the Docker healthcheck |

### DeepStream pipeline

| Variable | Default | Meaning |
|---|---|---|
| `BATCH_SIZE` | = `CAMERAS_PER_GPU` (at most equal to it) | engine/nvstreammux batch. Changing it ⇒ **engine rebuild** |
| `MUX_WIDTH` × `MUX_HEIGHT` | `1280` × `720` | nvstreammux resolution |
| `MUX_TIMEOUT_US` | `40000` | `batched-push-timeout`: a batch that is not full is pushed after this long. Cameras run at 30 fps so it should be ≤ 33000; at 40000 the ceiling is ≈ ~25 frames/second/camera |
| `MUX_LIVE` | `1` | `live-source`. `1` for real RTSP; `0` only when testing with **files** (decoding faster than real time) |
| `DROP_FRAME_INTERVAL` | `0` | the decoder drops N frames between two forwarded frames; a lever to reduce GPU load |
| `INFER_INTERVAL` | `0` | nvinfer skips N batches between two inferences |

### Model

| Variable | Default | Meaning |
|---|---|---|
| `MODELS_DIR` | `/models` | root of the model directory (compose mounts `./models`) |
| `MODEL_NAME` | `dfine_n_coco` | subdirectory: `<MODELS_DIR>/<MODEL_NAME>/{model.onnx,labels.txt}` |
| `MODEL_ARCH` | `dfine` | `dfine` (main) or `yolov8` (test subject). Selects the template + parser |
| `INPUT_SIZE` | `640` | side length of the square image fed to the model |
| `NETWORK_MODE` | `2` | `0`=FP32 `1`=INT8 `2`=FP16 |
| `DETECT_THRESHOLD` | `0.30` | score threshold in the parser (per class) |
| `PGIE_TEMPLATE` | `/opt/core/config/pgie_<arch>.txt.in` | nvinfer template |
| `PGIE_CONFIG` | — | if set ⇒ use **this file as-is** instead of rendering the template |
| `PARSER_LIB` | `/opt/core/lib/libnvdsinfer_parsers.so` | parser library |

### Labels → alert type, confirmation, de-duplication in the core

| Variable | Default | Meaning |
|---|---|---|
| `FIRE_LABELS` | `fire` | model labels treated as fire (case-insensitive; comma-separated) |
| `SMOKE_LABELS` | `smoke` | labels treated as smoke |
| `FLARE_LABELS` | `flare` | labels treated as flare |
| `MIN_CONF` | `0.5` | minimum score for a frame to be "positive" |
| `CONFIRM_HITS` | `3` | number of positive frames required… |
| `CONFIRM_WINDOW_MS` | `3000` | …within this window |
| `COOLDOWN_MS` | `10000` | pause between two alerts (camera × type), unless severity increases |

## Kafka and the topic-creation job (`kafka-init`)

| Variable | Default | Meaning |
|---|---|---|
| `KAFKA_REPLICATION` (compose) → `REPLICATION` | `1` | replication factor. **Production: 3** |
| `KAFKA_MIN_ISR` (compose) → `MIN_ISR` | `1` | `min.insync.replicas`. **Production: 2** (must be ≤ REPLICATION, the script checks) |
| `DETECTION_PARTITIONS` | `12` | number of `fs.detections` partitions |
| `HEARTBEAT_PARTITIONS` | `3` | number of `fs.heartbeats` partitions |
| `S3_ENDPOINT` / `S3_ACCESS_KEY` / `S3_SECRET_KEY` / `S3_BUCKET` / `S3_REGION` (api, replay worker) | `http://minio:9000` / – / – / `evidence` / `us-east-1` | object storage for alert evidence; without keys the API cannot serve evidence and the replay worker sends alerts without it |
| `MINIO_ROOT_USER` / `MINIO_ROOT_PASSWORD` (compose) | `fsevidence` / `change-me-fs-evidence` | MinIO root credentials, also used by the API and the replay worker in the demo. **Change them** and use per-service accounts for anything shared |
| `CLIPS_DIR` / `SAMPLE_FPS` / `CONFIRM_HITS` / `CONFIRM_WINDOW_MS` / `COOLDOWN_MS` (replay worker) | `/clips` / `6` / `3` / `3000` / `10000` | simulated core engine: clip directory, sampling rate, and the alert-confirmation rule (same defaults as `fs_core`) |
| `BOX_PARTITIONS` / `BOX_RETENTION_MS` | `6` / `60000` | `fs.boxes` partitions and retention (live-view boxes) |
| `BOX_FPS` (core) | `5` | max box messages per camera per second; `0` disables the live-view box stream |
| `DETECTION_RETENTION_MS` | `604800000` | 7 days |
| `HEARTBEAT_RETENTION_MS` | `300000` | 5 minutes |
| `BOOTSTRAP` | `kafka:9092` | broker used to create topics |
| `WAIT_RETRIES` | `60` | waits for the broker (2 seconds each) |

The partition count of a topic that **already exists** is not changed automatically (it can be increased but not decreased): the script warns on a mismatch so that per-key ordering is not broken. `fs.assignments` always has 1 partition, compacted.

## Frontend / nginx

| Variable | Default | Meaning |
|---|---|---|
| `API_UPSTREAM` | `http://backend:8000` | backend address that nginx proxies `/api/` to (re-resolved via DNS, 10-second TTL) |
| `CSP_HEADER_NAME` | `Content-Security-Policy` | set to `Content-Security-Policy-Report-Only` to **try out** the policy without blocking |
| `VITE_API_PROXY` | `http://localhost:8000` | proxy target for `/api` in the Vite dev server |

The CSP currently allows: Google Fonts (`fonts.googleapis.com`, `fonts.gstatic.com`) and the demo video `www.w3schools.com` (a placeholder for the camera page — **remove once real streams exist**).

## Model and testing

| Variable | Default | Meaning |
|---|---|---|
| `FETCH_PRETRAINED` | `0` | `1`: `model-fetch` also downloads the original `.pth` weights for fine-tuning |
| `MODEL` (in `model-fetch`) | = `MODEL_NAME` | group in `models.lock` to download |
| `GOLDEN_SUITE` | `dfine_n_coco` | assertion suite in `tests/golden/<name>.txt` |
| `SIM_EVENTS_PER_MIN` | `1` | simulated alert frequency of each sim-worker |

`model-export` takes command-line arguments: `--source <HF directory or repo id>`, `--out <output directory>`, `--size 640`, `--opset 17`, `--dynamic-hw`, `--force`.

## Formulas worth remembering

```
Minimum number of cards = ceil(TOTAL_CAMERAS / CAMERAS_PER_GPU)           (966/96 → 11)
Cards for N+1           = minimum + 1                                      (→ 12)
Average load / card     = TOTAL_CAMERAS / number_of_cards                  (966/12 ≈ 80.5)
Survives losing 1 card  = (number_of_cards − 1) × CAMERAS_PER_GPU ≥ TOTAL_CAMERAS
```
