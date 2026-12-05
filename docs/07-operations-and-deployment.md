# 07 — Operations and production deployment

> **Honest scope:** the repo has verified running on **a single machine** (Docker Compose). The "multi-host deployment", "3-broker Kafka" and "network security" sections below are **design recommendations** that have **not been run** in this repo. Items that have been verified are marked explicitly.

## 1. Checklist before going live in a real stadium

| # | Task | Why | Status |
|---|---|---|---|
| 1 | Have a trained, golden-tested **fire/smoke/flare model** | the stock COCO model cannot detect these 3 classes | **not yet** |
| 2 | **Validate the sizing of 96 cameras/card** on a real L4, real RTSP, the real model | the figure is currently a provided number, not reproduced | **not yet** |
| 3 | **Authentication + TLS** for the dashboard/API | none today; the API allows CORS `*` | **not yet** |
| 4 | Kafka with **≥3 brokers**, `REPLICATION=3`, `MIN_ISR=2`, security (TLS/SASL, ACLs) | today: 1 PLAINTEXT broker for dev | **not yet** |
| 5 | **Durable storage** for alerts/state (Redis/DB) | the API keeps them in memory and loses them on restart | **not yet** |
| 6 | **Monitoring + alerting** (metrics, infrastructure dashboard) | today there is only `/api/status` and logs | **not yet** |
| 7 | Test with **real RTSP cameras**, network loss, flaky cameras | only video files have been tried | **not yet** |

## 2. Proposed deployment model

```
┌─ GPU host A (L4 × N) ─┐  ┌─ GPU host B ─┐      ┌─ Control host ─────────────┐
│ fs_core (GPU_ID=0)    │  │ fs_core …    │ ───▶ │ Kafka (3 brokers)           │
│ fs_core (GPU_ID=1) …  │  │              │      │ fs_api · nginx · dashboard  │
└───────────────────────┘  └──────────────┘      └─────────────────────────────┘
        ▲ RTSP from cameras
```

- **1 `fs_core` container = 1 GPU card.** **12** containers in total (11 + 1 spare for N+1) spread across the GPU hosts. Assign GPUs per container with `--gpus device=N` (or `device_ids` in compose).
- Each container needs a **unique `WORKER_ID`** (the default hostname already differs between replicas; set it explicitly when running by hand).
- **Bind-mount `models/`** on every host. A TensorRT engine **depends on the GPU architecture + TensorRT version**: build it with the `model-prepare` job **on the target host itself** (do not copy an engine from an Ampere laptop to an Ada L4).
- `fs_core` needs **network access to the cameras** and to **Kafka**; it does not need access to the API.
- The API (`fs_api`) is currently **a single instance**; put it behind nginx. It does not scale horizontally (see [09](09-limitations-and-roadmap.md)).

### Bandwidth and decoding (back-of-the-envelope; needs real stadium numbers)

966 streams × the bitrate of each stream. Illustrative example, **not a measurement**: 2–4 Mbps/stream ⇒ roughly 1.9–3.9 Gbps in total into the GPU hosts, ~160–320 Mbps per card (96 streams). Check the **NVDEC** limits of the L4 in NVIDIA's documentation and measure in practice; this is one of the potential bottlenecks beyond inference (see section 5).

## 3. Production Kafka

Recommended configuration (not run):

- 3 KRaft brokers, `REPLICATION=3`, `MIN_ISR=2` (the `kafka-init` job already supports this via `KAFKA_REPLICATION`, `KAFKA_MIN_ISR`); the producer already uses `acks=all` + idempotence, so no alert is lost when 1 broker goes down.
- In `docker-compose.yml`, `KAFKA_OFFSETS_TOPIC_REPLICATION_FACTOR` and `KAFKA_TRANSACTION_STATE_LOG_*` are set to 1 — they must be raised when there are 3 brokers.
- `KAFKA_ADVERTISED_LISTENERS` must be an address that a **core on another host** can reach.
- Enable TLS/SASL and ACLs: only `fs_core` may write `fs.detections`/`fs.heartbeats`, only `fs_api` may write `fs.assignments`/`fs.detections.dlq`.
- `fs.assignments` **must have 1 partition and be compacted** (the job checks this itself and fails if not).
- Capacity: alerts are sparse (a few tens to a few hundred bytes per message), heartbeats are 12 workers × 1 message/5 seconds ⇒ small; 7-day retention is negligible.

## 4. Monitoring

### 4.1 Existing observation points

| Source | What to look at |
|---|---|
| `GET /api/status` | `workers`, `cameras_unassigned`, `capacity_deficit`, `tolerates_one_worker_loss`, `kafka_produce_failed`, `alerts_suppressed`, `sse_clients` |
| `GET /api/workers` | per worker: `gpu_util` (real NVML), `cameras`, `cameras_offline`, `last_seen_s` |
| Core log (`[stats]` line, every 10 seconds) | `pipeline=PLAYING`, camera count, `offline`, **total FPS of the card** (`fps_total`), `gpu_util` |
| Docker health | backend (`fs_api --health`), frontend (`/healthz`), core ("alive" file), kafka |
| nginx log (stdout) | `rt=` processing time, `urt=` upstream time |

### 4.2 Recommended alert thresholds

| Condition | Level | Meaning |
|---|---|---|
| `cameras_unassigned > 0` | **urgent** | some cameras are watched by nobody (missing or lost card) |
| `workers < 12` | high | N+1 spare lost (`tolerates_one_worker_loss: false`) |
| `workers < 11` | **urgent** | insufficient capacity |
| a worker with `cameras_offline > 0` for a long time | high | camera lost signal / network |
| `gpu_util` > 0.85 for a long time | medium | close to the ceiling; compare with the validated operating point of 70% |
| `kafka_produce_failed` increasing | high | the API cannot send camera assignment commands |
| no alerts at all for a long time | info | may be normal, but a "canary" is needed to be sure the system is still alive |
| `fps_total` / camera count below the desired rate | medium | pipeline congestion (nvinfer/decoder) |

> Prometheus-style metrics export does not exist yet. Adding a `/metrics` endpoint is a proposed task (see [09](09-limitations-and-roadmap.md)).

## 5. Sizing and bottlenecks

Capacity is set by the **number of cameras per card** (96). Between "96 cameras/card" and the real load there are other factors:

| Factor | Effect | Lever |
|---|---|---|
| Inference rate per camera | GPU load ∝ frames/second actually fed to the model | `DROP_FRAME_INTERVAL`, `INFER_INTERVAL` |
| NVDEC decoding | all 96 streams/card must be decoded | reduce the resolution/bitrate of the secondary stream (sub-stream) |
| `MUX_TIMEOUT_US` | a batch that is not full is pushed after 40 ms ⇒ ceiling of ~25 frames/second/camera | lower to ≤ 33000 for 30 fps cameras |
| `BATCH_SIZE` | a large batch raises throughput, but costs GPU memory and engine build time | default = 96 |
| Mux resolution | `MUX_WIDTH×MUX_HEIGHT` (default 1280×720) | lower it if the copy load needs to be reduced |

Real measurements in the repo (dev machine RTX 3070 Laptop, **GPU only**, TensorRT FP16, D-FINE-N, batch 8): ~10 ms/batch ≈ **600 images/second**. The full pipeline with 4 simulated cameras runs at ~25 frames/second/camera (exactly real-time pace). **This is not an L4 figure** and not yet 96 cameras. Proposed validation procedure: run 96 real RTSP cameras on 1 L4 card with the real model, and record `gpu_util`, FPS, alert latency and offline cameras over ≥24 hours.

## 6. Daily operations

### Stop / start
```bash
docker compose --profile gpu up -d            # start
docker compose --profile gpu down             # stop (keeps Kafka data)
docker compose ps                             # status + health
```
`stop_grace_period`: core 30 seconds (producer flush up to 10 seconds), backend 20 seconds, kafka 60 seconds.

### Replacing the model
See [04 §4](04-model-d-fine.md#4-bringing-in-your-own-firesmokeflare-model). Summary: drop in `models/<name>/`, set `MODEL_NAME=<name>`, run `up` — the `model-prepare` job builds the new engine (a few minutes) **before** core starts; the engine name contains a hash, so an old engine cannot be mistaken for the new one. To reduce disruption in a multi-host deployment: run `model-prepare` on each host first, then restart the cores one by one in a rolling fashion (the system tolerates losing 1 card thanks to N+1).

### Losing one card / one host
Automatic: after ≤15 seconds the API considers the worker dead and its cameras move to a surviving worker; a `tombstone` cleans up the old assignment. With 12 cards down to 11, **losing yet another card** leaves cameras with no owner (`cameras_unassigned`) — that is the moment for an urgent alert.

### Restarting the API
The alert history and the `handling/resolved` state are lost; workers re-register through heartbeats within a few seconds and cameras are reassigned. Core is **not affected** (it keeps running and sending alerts into Kafka; alerts produced while the API was down are read back thanks to the committed offsets).

### Data to back up
- `./models/` (self-trained models — **the most important**, not in git; engines can be rebuilt).
- The `kafka-data` volume (if the 7-day alert history must be kept).
- `tests/fixtures.lock` and `models.lock` are already in git.

## 7. Security: current state and required work

| Item | Current state | Recommendation |
|---|---|---|
| Container | non-root, `cap_drop: ALL`, `no-new-privileges`, read-only rootfs (api/sim/frontend), memory/pid limits, log rotation | keep as is |
| nginx | CSP, `X-Frame-Options: DENY`, `nosniff`, `Referrer-Policy`, `Permissions-Policy`, rate/connection limits, hidden version | add HSTS once TLS exists |
| **Authentication** | **none** | add login/tokens for the dashboard and API (especially `POST .../state`) |
| **TLS** | none (HTTP) | terminate TLS at an outer layer (reverse proxy/ingress) |
| **CORS** | the API returns `Access-Control-Allow-Origin: *` | narrow it to the dashboard origin once authentication exists |
| Kafka | PLAINTEXT, port not published to the host | TLS + SASL + ACLs |
| **Camera credentials** | the RTSP URI may contain user:pass | pass them via a `CAMERA_URI_FILE` mount as a **secret**, **never** in environment variables or git |
| CSP | allows `w3schools.com` for the demo video | remove once real streams exist |
| Model repository | `models.lock` pins commit + sha256 | keep; check the license of each new model |

## 8. Upgrading the system

- **C++ images**: tests run inside `docker build`; if a test fails, no image is produced. Run `bash tests/run-all.sh` before deploying.
- **DeepStream/TensorRT**: upgrading a version ⇒ rebuild **all** engines; re-run the golden suite.
- **Kafka**: the partition count of `fs.detections` can only be **increased**; keep `fs.assignments` at 1 partition.
- Kafka protocol changes: the API and core must be compatible in both directions during a rolling upgrade (adding a field is safe; the JSON parser ignores unknown fields).
