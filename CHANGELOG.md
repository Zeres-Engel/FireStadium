# Changelog

All notable changes to this project are documented here. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and the project follows [Semantic Versioning](https://semver.org/).

## [1.0.0] - 2026-12-06

First public release: a serving stack that scales a fire/smoke detection model to a fleet of high-resolution cameras.

### Added
- **TensorRT FP16 with DeepStream**: documented conversion chain (HF → ONNX → FP16 engine), engine caching rules and a measured FP32-vs-FP16 parity run on the production pipeline ([docs/model/tensorrt-fp16.md](docs/model/tensorrt-fp16.md)).
- **Scaling model for multi-camera detection**: capacity expressed as a budget of tile inferences per second per GPU; a camera costs `tiles per frame × fps`.
  One NVIDIA L4 carries 960 tile inferences/s at 70 % utilisation (measured by the project owner), i.e. 6 cameras of 40 MP or 96 Full HD cameras; 40 cameras × 40 MP × 10 fps need 7 cards ([docs/SCALING.md](docs/SCALING.md), [docs/demo/l4-sizing.md](docs/demo/l4-sizing.md)).
- **Dynamic tiling** (`backend/analytics`): a frame is cut into 1 to 16 overlapping near-square tiles by its resolution (16 for 40 MP), detections merged back across tile borders.
- **Fire and smoke analytics**: separate trackers (Kalman) with different motion models, a per-track HMM that accumulates 1–2 s of evidence before alerting, incident metrics
  (area, duration, growth, spread speed), severity with escalation.
- **CUDA pixel-metrics kernels** with a bit-exact CPU reference, a self-test and a benchmark tool (`fs_cuda_check`), and `fs_analyze` for recorded clips.
- **Control plane `fs_api` (C++)**: sticky camera scheduler with hard per-card cap and failover, alert store with per-(camera, type) dedup, SSE, HTTP API; split into
  `cluster`, `alerting`, `storage`, `telemetry` and `http`.
- **Kafka protocol**: `fs.detections`, `fs.heartbeats`, `fs.assignments` (compacted), `fs.boxes`, DLQ; idempotent producers, commit-after-handle consumers.
- **Evidence in MinIO**: a dependency-free C++ S3 client (AWS Signature V4); the snapshot is stored before the alert is published; served through the API.
- **Core engine `fs_core`** (DeepStream 7.1 / TensorRT 10.3, D-FINE nano parser) and a **simulated core** (`fs_replay_worker`) for demos.
- **Dashboard** (React + TypeScript): drum map, camera grid with live tags, player with detection timeline, Kafka page, evidence viewer, alerts ordered by danger and spread speed.
- **Tests**: unit tests inside `docker build`, 16 analytics/pixel/tiling tests, CUDA GPU-vs-CPU self-test, end-to-end over real Kafka with 12 virtual workers, golden tests with a negative control, documentation link check.
- Documentation, benchmark/sizing charts, two demo GIFs, `LICENSE` (Apache-2.0) and `NOTICE`.

### Known limitations
- The dashboard demo replays recorded feeds through the simulated core; the live `fs_core` does not yet run the tiling and analytics libraries or store evidence.
- The L4 figures are one operating point measured by the project owner; other configurations are scaled linearly from it. Nothing was run against real RTSP cameras from this repository.
- `fs_api` keeps its state in memory in a single instance; no authentication or TLS (see [docs/test/limitations.md](docs/test/limitations.md)).
- The shipped detector weights are the original COCO model, which has no fire/smoke/flare classes.

[1.0.0]: https://github.com/Zeres-Engel/FireStadium/releases/tag/v1.0.0
