<div align="center">

<img src="docs/media/banner.svg" alt="Trống Đồng Stadium: scaling detection models to multi-camera fleets" width="1000">

**Scaling a detection model to multi-camera fleets: 40 cameras × 40 MP × 10 FPS on 7 NVIDIA L4.**<br>
Dynamic tiling, GPU-side analytics, a camera scheduler with failover, Kafka as the only bus and MinIO for evidence: from NVDEC pixels to an alert on a bronze-drum map.

[![Release](https://img.shields.io/github/v/release/Zeres-Engel/FireStadium?color=e9c46a&label=release&logo=github)](https://github.com/Zeres-Engel/FireStadium/releases)
[![License](https://img.shields.io/github/license/Zeres-Engel/FireStadium?color=2b6cb0)](LICENSE)
[![Last commit](https://img.shields.io/github/last-commit/Zeres-Engel/FireStadium?color=2f855a)](https://github.com/Zeres-Engel/FireStadium/commits/main)
[![Stars](https://img.shields.io/github/stars/Zeres-Engel/FireStadium?style=flat&color=dd6b20)](https://github.com/Zeres-Engel/FireStadium/stargazers)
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

**[Scaling guide](docs/SCALING.md)** · **[L4 sizing](docs/demo/l4-sizing.md)** · **[Architecture](docs/ARCHITECTURE.md)** · **[Dynamic tiling](docs/model/dynamic-tiling.md)** · **[TensorRT FP16](docs/model/tensorrt-fp16.md)** · **[Docs](docs/README.md)** · **[Changelog](CHANGELOG.md)**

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

## Scaling detection to many cameras

One detector pass is cheap. A fleet multiplies it: **cameras × frames per second × tiles per frame**. This project is built around keeping that product serviceable:

| Question | Answer in this system |
|---|---|
| What is the unit of work? | A **tile inference**. A camera costs `tiles per frame × fps`; one L4 carries **960 per second** at 70 % GPU utilisation (measured by the project owner). |
| How does a 40 MP camera keep small flames visible? | **Dynamic tiling**: 1 tile for Full HD, up to **16** for 40 MP, near-square, overlapping, merged back across borders. |
| How many cameras per card? | 2 MP: **96** · 8–12 MP: 16 · 20 MP: 8 · 33–40 MP: **6**. Forty 40 MP cameras need **7 cards**. |
| Who decides which card runs which camera? | A sticky scheduler with a hard per-card cap, liveness over Kafka and a compacted assignment topic; a lost card's cameras move to the survivors. |
| What crosses the network? | Only events (a few hundred bytes per alert). Video never goes through Kafka; evidence goes to MinIO. |
| How do false alarms not scale with the fleet? | Per-track **HMM evidence accumulation** with separate fire and smoke trackers instead of ever-higher thresholds. |

Details, the formulas and a checklist for a new site: **[docs/SCALING.md](docs/SCALING.md)**.

## Engineering highlights

| | |
|---|---|
| **Dynamic tiling, up to 16 tiles** | A 40 MP frame squashed to 640×640 keeps 1 % of its pixels. It is cut into overlapping, near-square tiles instead (1 tile for 2 MP, 6 for 8–11 MP, **16 for 40 MP**): objects keep **3.5× the pixels**, detections are merged back across tile borders ([docs/model/dynamic-tiling.md](docs/model/dynamic-tiling.md)). |
| **DeepStream + TensorRT FP16** | The detector is converted to an **FP16 TensorRT engine** and served through DeepStream 7.1 `nvinfer`. Chain: HF checkpoint → ONNX (ONNX Runtime vs PyTorch checked) → FP16 engine, hash-named so a model swap never reuses a stale engine. FP16 and FP32 engines were compared on the production pipeline: same scores, boxes within 1 px ([docs/model/tensorrt-fp16.md](docs/model/tensorrt-fp16.md)). |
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
| [docs/model/](docs/model/d-fine.md) | [D-FINE model contract](docs/model/d-fine.md) · [Dynamic tiling](docs/model/dynamic-tiling.md) · [TensorRT FP16 with DeepStream](docs/model/tensorrt-fp16.md) · [Trackers, HMM, incident metrics](docs/model/analytics.md) |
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
docs/          documentation (scaling guide, architecture, sizing, model, tests), benchmark results, banner and GIFs
models/ tests/ docker-compose.yml
```

## Design constraints

Backend **100 % C++**, bus **Kafka**, inference **DeepStream C++**. The one deliberate, isolated exception is the model export tool (Python/PyTorch, runs once offline; at run time only C++ reads `model.onnx`).

## Author

**Nguyễn Phước Thành** ([@Zeres-Engel](https://github.com/Zeres-Engel)): design and implementation of the whole stack, from the C++ backend and CUDA kernels to the dashboard.

## License

Released under the **[Apache License 2.0](LICENSE)**. Third-party components keep their own licences, listed in **[NOTICE](NOTICE)**; the two to know about:

- **MinIO is AGPL-3.0.** It runs unmodified as a separate container built from the upstream source and is not linked into any binary here; modifying MinIO itself would oblige you to publish those changes.
- **NVIDIA DeepStream, TensorRT and CUDA** are under NVIDIA's licences and are used through the container base image; they are not redistributed in this repository.

**Free to use, with credit.** Apache-2.0 lets you use, modify and ship this, for free, including commercially. It asks you to keep the `LICENSE` and the `NOTICE` file, which names the author; if you build on the ideas
(dynamic tiling for multi-camera detection, the tile-budget capacity model, HMM evidence accumulation), a link back to this repository and a mention of **Nguyễn Phước Thành** is appreciated.

Model, dataset and test-asset licences (D-FINE Apache-2.0, COCO CC BY 4.0, test images from Wikimedia Commons and Flickr) are also in [NOTICE](NOTICE).

## Work with me

This is a personal project, built end to end by one engineer: C++ backend, CUDA kernels, DeepStream/TensorRT serving, Kafka, MinIO and the dashboard.
If you need detection scaled to many cameras, high-resolution video analytics on GPUs, or a C++ serving backend, find me on GitHub: **[@Zeres-Engel](https://github.com/Zeres-Engel)**.

## Citing

```bibtex
@software{nguyen_trong_dong_stadium_2026,
  author  = {Nguyễn, Phước Thành},
  title   = {Trống Đồng Stadium: scaling fire and smoke detection to multi-camera fleets},
  version = {1.0.0},
  year    = {2026},
  url     = {https://github.com/Zeres-Engel/FireStadium}
}
```

GitHub's *Cite this repository* button reads [CITATION.cff](CITATION.cff). Contributions: [CONTRIBUTING.md](CONTRIBUTING.md) · security reports: [SECURITY.md](SECURITY.md).

<details>
<summary>Keywords</summary>

multi-camera object detection · scaling detection models · dynamic tiling · sliced inference (SAHI-style) in C++ for DeepStream · small object detection on 40 MP frames ·
NVIDIA L4 sizing · tile inference budget · DeepStream 7.1 · TensorRT · CUDA kernels · D-FINE · fire and smoke detection · HMM evidence accumulation · multi-object tracking ·
Kafka event streaming · MinIO evidence storage · GPU camera scheduler · inference serving · video analytics

</details>
