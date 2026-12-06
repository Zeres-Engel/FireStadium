<div align="center">

# 🔥 Trống Đồng Stadium

**A serving stack for real-time fire & smoke detection on high-resolution cameras: 40 cameras × 40 MP × 10 FPS on 7 NVIDIA L4, from NVDEC and CUDA on the GPU, through Kafka, to an alert on a bronze-drum map.**

![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus&logoColor=white)
![CUDA](https://img.shields.io/badge/CUDA-12.6-76B900?logo=nvidia&logoColor=white)
![DeepStream](https://img.shields.io/badge/DeepStream-7.1-76B900?logo=nvidia&logoColor=white)
![TensorRT](https://img.shields.io/badge/TensorRT-10.3-76B900?logo=nvidia&logoColor=white)
![Kafka](https://img.shields.io/badge/Apache%20Kafka-KRaft-231F20?logo=apachekafka&logoColor=white)
![MinIO](https://img.shields.io/badge/MinIO-S3-C72E49?logo=minio&logoColor=white)
![React](https://img.shields.io/badge/React-18-61DAFB?logo=react&logoColor=black)
![TypeScript](https://img.shields.io/badge/TypeScript-5-3178C6?logo=typescript&logoColor=white)
![nginx](https://img.shields.io/badge/nginx-009639?logo=nginx&logoColor=white)
![Docker](https://img.shields.io/badge/Docker-Compose-2496ED?logo=docker&logoColor=white)

<img src="docs/media/detection.gif" alt="Four cameras with the detector's fire and smoke boxes and confidences" width="800">

<sub>Detection on four camera feeds: fire and smoke boxes with confidence, as the core engine emits them.</sub>

<img src="docs/media/demo.gif" alt="Dashboard: drum map, camera grid with live tags, player with detection timeline, Kafka event flow, evidence in MinIO" width="800">

<sub>The dashboard: drum map → cameras with live FIRE/SMOKE tags → player with detection timeline → Kafka flow and the evidence stored in MinIO.</sub>

</div>

---

## What this repository shows

The **serving side** of a fire-monitoring system: a **C++ backend**, **Kafka** as the only bus, **DeepStream/TensorRT** inference, **CUDA** pixel analytics, **dynamic tiling** for 40 MP cameras,
object storage for evidence, and a dashboard designed for the person who has to react in seconds. The stadium map is a **Đông Sơn bronze drum**.

> **What is real and what is not.** The dashboard demo replays **recorded feeds** through a simulated core engine; everything downstream of it (analytics code, Kafka, scheduler, MinIO, API, dashboard) is real.
> The L4 sizing is one operating point measured by the project owner; it has not been run with real RTSP cameras from this repository.
> See [docs/demo/dashboard-demo.md](docs/demo/dashboard-demo.md) and [docs/benchmark/](docs/benchmark/README.md).

## Engineering highlights

| | |
|---|---|
| **Dynamic tiling, up to 16 tiles** | A 40 MP frame squashed to 640×640 keeps 1 % of its pixels. It is cut into overlapping, near-square tiles instead (1 tile for 2 MP, 6 for 8–11 MP, **16 for 40 MP**): objects keep **3.5× the pixels**, detections are merged back across tile borders ([docs/model/dynamic-tiling.md](docs/model/dynamic-tiling.md)). |
| **Separate fire and smoke trackers** | Different motion models, gates and timeouts: flames jitter and flicker, smoke drifts upward, fragments and merges. Kalman filter + per-track state ([docs/model/analytics.md](docs/model/analytics.md)). |
| **HMM evidence accumulation** | A two-state HMM (real vs spurious) integrates 1–2 s of confidence, flicker/drift and growth before alerting, so a floodlight scoring 0.9 on every frame **never** alerts while a flickering, spreading flame does within ~1 s. |
| **Incident metrics in every alert** | Fire **area** (flame pixels, not the box), **duration**, **growth %/s**, **spread speed** (px/s), HMM confidence; severity escalates when a fire grows or spreads fast. |
| **CUDA pixel kernel** | One launch for all boxes, warp-shuffle reductions, 5 atomics per block; measures the true flame/smoke area and the flicker/drift per box, bit-identical to its CPU reference (`fs_cuda_check --selftest`). |
| **Kafka end to end** | Alerts, heartbeats, camera assignments (compacted topic), live boxes, DLQ. Idempotent producers, commit-after-handle consumers; every alert shows its partition/offset on the dashboard's Kafka page. |
| **Evidence in MinIO** | The snapshot is stored **before** the alert is published, so a key in Kafka always points to an object. A dependency-free C++ S3 client (AWS SigV4) tested against AWS's published signature. |
| **Scheduler with failover** | Sticky assignment of cameras to GPU workers, hard per-card cap, tombstone-based dead-worker handling; the end-to-end test kills cards and checks every camera is still owned exactly once. |
| **Guard-first UI** | Alerts ordered by danger then spread speed, "SPREADING FAST", one-click evidence with Kafka coordinates, acknowledge/resolve, a player with a detection timeline and frame stepping. |
| **Tested like a product** | Unit tests inside `docker build`, 16 analytics, pixel-rule and tiling tests, GPU-vs-CPU kernel self-test, end-to-end over real Kafka with 12 virtual workers, golden tests against independent references with a **negative control** that must fail. |

## Architecture

```mermaid
flowchart LR
  CAM["RTSP cameras<br/>40 × 40 MP"] --> DEC
  subgraph GPU worker ["fs_core · 1 process = 1 GPU (DeepStream C++)"]
    DEC["NVDEC decode"] --> TIL["Dynamic tiling<br/>≤ 16 tiles"]
    TIL --> DET["TensorRT<br/>D-FINE-N"]
    DET --> PIX["CUDA pixel stats<br/>area · flicker · drift"]
    PIX --> TRK["Fire tracker<br/>Smoke tracker<br/>+ HMM"]
  end
  TRK -->|"alert + metrics"| K[("Apache Kafka<br/>fs.detections")]
  TRK -->|"snapshot"| M[("MinIO<br/>evidence")]
  K --> API["fs_api (C++)<br/>scheduler · dedup · SSE"]
  API -->|"assignments"| K
  M -.->|"read via API"| API
  API --> WEB["React dashboard<br/>via nginx"]
```

Only events travel through Kafka; video never does. In the recorded demo the box labelled *fs_core* is replaced by `fs_replay_worker` (same analytics library, same topics, same evidence path).
The tiling and analytics libraries are implemented and tested; wiring them into the live DeepStream probe is not done yet ([docs/test/limitations.md](docs/test/limitations.md)).
More: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## L4 sizing

| | |
|---|---|
| **One NVIDIA L4** | **6 cameras × 40 MP × 10 FPS**, 16 tiles per frame = **960 tile inferences/s** at **70 % GPU utilisation**, sustained 25 minutes |
| **40 cameras × 40 MP × 10 FPS** | served by **7 × L4** |
| Time per 40 MP image | **11.7 ms** of GPU time (16 tiles × 0.73 ms, decode included) |
| Full HD cameras | **96 per card**: the same 40 cameras need 1 card (~29 %); 966 cameras need 11 |
| Other resolutions | 8–12 MP: 16 per card · 20 MP: 8 · 33–40 MP: 6 (the tile count follows the resolution) |

The operating point was **measured on a real L4 by the project owner** (the run is not part of this repository); every other row is scaled linearly from it in tile inferences per second.
Results, charts and the calculator: [docs/demo/l4-sizing.md](docs/demo/l4-sizing.md), [docs/benchmark/](docs/benchmark/README.md).

## Quick start

Requires Docker Desktop (Windows: WSL2). A GPU is needed only for the real engine and the CUDA tools.

```bash
# The demo: simulated core + Kafka + MinIO + dashboard (needs recorded feeds in data/demo/annotated, see docs/demo/dashboard-demo.md)
docker compose --env-file backend/docker/demo/replay.env --profile replay up -d --build minio backend replay-worker frontend
#   dashboard http://localhost:8080   ·   API http://localhost:8000/api/status   ·   MinIO console http://localhost:9001

# The control plane at the original 966-camera layout, no footage needed (simulated workers)
docker compose --profile sim up --build -d

# The real engine on a GPU (downloads the model, exports ONNX, builds the TensorRT engine, starts the core)
docker compose --profile gpu up --build -d

bash tests/run-all.sh                 # everything
python scripts/sizing.py                # sizing report
python tests/check-docs-links.py      # documentation links
```

## Documentation

| Folder | Contents |
|---|---|
| [docs/](docs/README.md) | [L4 sizing](docs/demo/l4-sizing.md) · [Architecture](docs/ARCHITECTURE.md) · [Setup](docs/deploy/setup-and-run.md) · [API & Kafka protocol](docs/backend/api.md) · [Limitations & roadmap](docs/test/limitations.md) · [Demo & simulation](docs/demo/dashboard-demo.md) |
| [docs/benchmark/](docs/benchmark/README.md) | [Measured L4 point and charts](docs/benchmark/README.md) · [Fleet sizing: Kafka, MinIO](docs/benchmark/sizing.md) |
| [docs/model/](docs/model/d-fine.md) | [D-FINE model contract](docs/model/d-fine.md) · [Dynamic tiling](docs/model/dynamic-tiling.md) · [Trackers, HMM, incident metrics](docs/model/analytics.md) |
| [docs/config/](docs/config/configuration.md) | every environment variable |
| [docs/test/](docs/test/testing.md) | the test layers and how to run them |
| [docs/deploy/](docs/deploy/operations-and-deployment.md) | [operations & deployment](docs/deploy/operations-and-deployment.md) · [troubleshooting](docs/deploy/troubleshooting.md) |

## Repository layout

```
backend/
  common/      fs_common: Kafka client, JSON protocol, Confirmer, util
  analytics/   fs_analytics: dynamic tiling, fire/smoke trackers, HMM, incident metrics · cuda/: GPU pixel statistics + benchmark
  app/         fs_api control plane          src/cluster (scheduler) · alerting · storage (S3) · telemetry · http (routes)
               tools/: replay worker (simulated core), sim worker, e2e test
  core/        fs_core: DeepStream pipeline, D-FINE/YOLOv8 parsers, fs_detect, fs_analyze
  docker/      Dockerfiles: app, core, kafka, minio, model-fetch, model-export · demo/ run configs (replay.env, demo.env, mediamtx.yml)
frontend/      React + Vite + nginx
scripts/       sizing.py (sizing from the measured L4 point) · sizing_charts.py
docs/          documentation, benchmark results, GIFs
models/ tests/ docker-compose.yml
```

## Design constraints

Backend **100 % C++**, bus **Kafka**, inference **DeepStream C++**. The one deliberate, isolated exception is the model export tool (Python/PyTorch, runs once offline; at run time only C++ reads `model.onnx`).

## License & credits

D-FINE: Apache-2.0 (`Peterande/D-FINE`, `ustc-community/dfine-nano-coco`). COCO: CC BY 4.0. Test smoke model `kenantabak/yolo26s-wildfire-smoke-early-detection-tr`: CC BY 4.0 (tests only).
Test images: Wikimedia Commons (public domain), Flickr (CC BY 2.0). MinIO: AGPL-3.0, run unmodified as a separate service.
