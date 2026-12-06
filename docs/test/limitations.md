# — Current limitations and remaining work

This document lists, **without embellishment**, what the system cannot yet do or has not yet proven, and the order in which to proceed.

## Summary of maturity

| Item | Level | Notes |
|---|---|---|
| Camera orchestration (scheduler, failover, 96 cap, N+1) | **Tested** | e2e over real Kafka: losing 1 card still covers all 966; losing 2 cards leaves exactly 6 cameras with no owner, every card at exactly 96 |
| Kafka bus, protocol, DLQ, SSE | **Tested** | e2e 12 scenarios / 67 checks |
| DeepStream + TensorRT pipeline + D-FINE parser | **Tested** on real images | golden 14/14 vs the original PyTorch; negative control passed |
| Model pipeline (fetch → export → prepare) | **Tested** | export with numerical verification; hashed engines |
| Dashboard | **Runs**, UI not tested | only type-check + build + header checks |
| **Real fire/smoke/flare detection** | **NOT done** | no production-grade fire/smoke model yet. Only smoke through a test-subject model |
| **Sizing of 96 cameras/L4 card at ~70%** | **NOT validated** | figure provided by the project owner |
| **Real RTSP cameras** | **NOT tried** | only video files so far |
| Authentication, TLS, Kafka security | **NOT present** | see [security: current state and required work](../deploy/operations-and-deployment.md) |
| Durable storage, horizontal API scaling | **NOT present** | state is in memory |
| Monitoring (metrics/alerting) | **Minimal** | `/api/status`, logs; no `/metrics` yet |

## Known technical limitations

### Model
- The bundled model is **stock COCO, with no fire/smoke/flare classes** ⇒ it cannot yet detect anything relevant to the business. Everything is ready to drop in a custom model (see [04](../model/d-fine.md)).
- The real accuracy (precision/recall) in the stadium is unknown: the stadium has many easily confused sources (floodlights, red shirts, glare, stage smoke machines, fireworks).
- The path from a checkpoint of the original `Peterande/D-FINE` repo (`.pth`) to the HuggingFace format is **not verified**. The verified path: fine-tuning with HuggingFace transformers.
- `INT8` has not been tried (needs a calibration file); only FP32/FP16 so far.

### Evidence and object storage
- Only the **simulated** core engine (`fs_replay_worker`) stores evidence snapshots. The real `fs_core` does not yet: it would have to grab the frame from the DeepStream buffer, JPEG-encode it and upload it to MinIO before publishing the alert.
- MinIO runs as a single node with root credentials in the demo, no bucket lifecycle (nothing is ever deleted) and no encryption. MinIO also no longer publishes prebuilt images, so we build it from source at a pinned release (`backend/docker/minio`).
- The API is a single instance holding alerts in memory; evidence objects survive an API restart but the alert list pointing to them does not.

### Tests
- The golden suite (3 images) catches large preprocessing errors but **not subtle ones**: inputs 2× too large, BGR order and mean subtraction all still pass ([testing.md](testing.md)). More images and tighter score thresholds are needed.
- The end-to-end test needs a backend that sees no other worker, so it stops the demo stack first.

### Performance
- The L4 sizing is **one operating point measured by the project owner** (6 cameras × 40 MP × 10 fps, 960 tile inferences/s, 70 % utilisation, 25 min); the run is not part of this repository and every other configuration is scaled linearly from it. A TensorRT engine is not reusable across GPU architectures.
- End-to-end latency (from a frame containing fire to the dashboard showing it) has not been measured.
- Decode headroom for other stream mixes (codec, bitrate, resolution) has not been measured separately.
- `MUX_TIMEOUT_US=40000` ⇒ ceiling of ~25 frames/second/camera; 30 fps cameras need it lowered to ≤33000 or must accept dropped frames.

### Backend
- **API state is in memory, single instance**: a restart loses the alert history and the `handling/resolved` state; multiple instances cannot run in parallel.
- The scheduler keeps a camera on its old worker when a worker is added (sticky), so after many failovers the distribution may be off by a few cameras (still ≤96).
- The two de-duplication layers (core: 3 frames/3 seconds + 10-second cooldown; API: 30 seconds) have separate parameters that need to be tuned consistently.
- Core re-reads `fs.assignments` from the beginning at startup; with a very large compacted topic this will be slow (currently only ~12 keys).
- On a severe pipeline failure (`nvinfer`/`nvstreammux`) the process exits with code 3 and relies on the orchestrator to restart it (`restart: unless-stopped`).

### Infrastructure
- Kafka is **1 broker, PLAINTEXT** for dev; multi-broker / broker loss has not been tried.
- There is no CI that runs `tests/run-all.sh` automatically.
- Verified on **Windows 11 + Docker Desktop + WSL2**; not run on plain Linux or Kubernetes.
- The test script `run-all.sh` needs bash (Git Bash/WSL/Linux).

### Frontend
- The map draws only **40 cameras** (`cam-001`…`cam-040`); cameras 041–966 reach the backend but are dropped in the UI. The map geometry generates exactly 40 cameras.
- Camera state is kept **per page** (lost when switching map ↔ zone); the frontend's alert simulator still runs in parallel with real data.
- `useAlertSimulator` has a `started` ref ⇒ under `React.StrictMode` in dev mode, simulated alerts may never fire (affects dev only).
- `ZONE_SUBTITLES` is duplicated in two files with different contents; the "active alert" logic is repeated in two pages and is inconsistent about `resolved`.
- The `/cameras/:id` page is still a placeholder (no real video stream yet; it uses an external demo video).
- `LeftPanel`/`AlertsPanel` have no tests; **not viewed in a real browser** after the `flare` change.
- The `flare` icon/colour (🎇 purple) is a provisional choice.

## Biggest risks (ordered by severity)

1. **No business model** ⇒ the system is currently an "empty pipe". The biggest risk is not technical but the quality of the training data/model.
2. **Sizing not validated**: if 96 cameras/card is not achievable at the desired inference rate, more cards or a lower rate are needed — this affects the budget. Validate **early**.
3. **Too many false alarms** in the stadium environment (lights, flags, show fireworks) ⇒ staff ignore real alerts. A hard negative dataset and real precision/recall curves are needed.
4. **No authentication/TLS** if exposed to a network.
5. **Alert history is lost** when the API restarts.

## Proposed roadmap

### P0 — blocks going into use
1. Collect data and **fine-tune D-FINE** for `fire, smoke, flare` (including hard negative images from the stadium). Export with `model-export`; write `tests/golden/<name>.txt`.
2. **Validate sizing on a real L4**: 96 RTSP cameras, ≥24 hours; record `gpu_util`, FPS, alert latency, offline cameras, false-alarm rate.
3. Test with **real RTSP**: network loss, flaky cameras, bitrate changes.

### P1 — safety and durability
4. Authentication + TLS for the dashboard/API; narrow CORS; ACLs/TLS for Kafka.
5. **Durable storage** for alerts and handling state (Redis/Postgres); allow running multiple API instances.
6. Export **Prometheus metrics** (`/metrics` on the API; FPS, `gpu_util`, offline cameras, latency in core) + a monitoring dashboard and alerts per [monitoring](../deploy/operations-and-deployment.md).
7. 3-broker Kafka and a broker-loss test.

### P2 — experience and quality
8. A map showing all **966 cameras** (search/filter by zone), shared state across pages, and remove the simulator when real data is available.
9. A camera page with a **real video stream** (HLS/WebRTC) + CSP update; review detection boxes on the video.
10. CI running `tests/run-all.sh`; add UI tests (Playwright) and e2e with simulated RTSP cameras.
11. Try **INT8** (needs calibration) if FP16 is not enough for 96 cameras/card.
12. Tune de-duplication/confirmation with real data; possibly add a tracker to reduce repeated alerts.

## Open decisions (the project owner must settle)

| Question | Suggestion |
|---|---|
| Keep `fs_sim_worker` (C++) or delete it? | Keep: useful for testing orchestration when there are fewer than 12 GPUs. Just make sure it does not run in production |
| Remove Python from the model export tooling? | Not feasible yet: converting from PyTorch needs Python; isolation is sufficient |
| Severity of `flare` (currently at most `high`) | Determine with the stadium security team; change in `confirm.cpp::severityFor` |
| Should "flare" and "firework/smoke bomb" be separate classes? | Decide when designing the training dataset |
| Alert retention time | Kafka currently keeps 7 days; business history should be kept longer in a DB |
