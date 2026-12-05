# Trống Đồng Stadium — Fire / smoke / flare monitoring system

A monitoring system for **966 cameras** that detects **fire, smoke and flares** in real time for a stadium. Detection is AI running on **NVIDIA L4** GPUs (DeepStream + TensorRT, **D-FINE nano** model), and alerts are pushed instantly to a map dashboard shaped like a **Đông Sơn bronze drum**.

```
RTSP cameras ─▶ fs_core (DeepStream C++, 1 process / 1 GPU card) ─▶ Kafka ─▶ fs_api (C++) ─▶ nginx ─▶ React dashboard
```

> **Honest project status** (read before use):
> - The infrastructure runs and has been tested end to end: Kafka, the camera-assignment scheduler, failover, DeepStream + TensorRT, the D-FINE parser, the dashboard.
> - **The installed model is the original D-FINE nano (COCO, 80 classes). COCO has no fire, smoke or flare class, so this model does NOT yet detect any of the three.** A dedicated model must be fine-tuned (see [docs/04](docs/04-model-d-fine.md)); dropping it in is enough to run, with no code changes.
> - The figure "**96 cameras per L4 card at ~70% utilization**" was provided by the project owner and has **not been re-verified** in this repo (the dev machine is an RTX 3070 Laptop).
> - Not yet tried with real RTSP cameras; there is no model that detects real fire or flares yet.

## Quick start

Requirements: Docker Desktop (Windows: WSL2). A GPU is only needed for the real AI part.

```bash
# See the dashboard RIGHT NOW, no GPU needed (12 simulated workers, 966 cameras)
docker compose --profile sim up --build -d
#   → http://localhost:8080        (dashboard)
#   → http://localhost:8000/api/status

# Run the real AI on the GPU (download the model, export ONNX, build the TensorRT engine, then start the core)
docker compose --profile gpu up --build -d

# Run all tests
bash tests/run-all.sh
```

For installation details, the profiles and first-run timing, see [docs/02-setup-and-run.md](docs/02-setup-and-run.md).

## Documentation

| | Contents |
|---|---|
| [docs/01-architecture.md](docs/01-architecture.md) | **System architecture**: components, data flow, Kafka, scheduler, 966/96 sizing, design decisions |
| [docs/02-setup-and-run.md](docs/02-setup-and-run.md) | Installation, compose profiles, ports, common commands |
| [docs/03-backend-api.md](docs/03-backend-api.md) | HTTP/SSE API, Kafka message protocol, scheduler behavior |
| [docs/04-model-d-fine.md](docs/04-model-d-fine.md) | The D-FINE model, the model contract, how to bring in a self-trained model, the TensorRT engine |
| [docs/05-configuration.md](docs/05-configuration.md) | Full table of environment variables |
| [docs/06-testing.md](docs/06-testing.md) | The 5-layer testing strategy and how to run it |
| [docs/07-operations-and-deployment.md](docs/07-operations-and-deployment.md) | Production deployment, monitoring, security, sizing |
| [docs/08-troubleshooting.md](docs/08-troubleshooting.md) | Problems encountered and how to fix them |
| [docs/09-limitations-and-roadmap.md](docs/09-limitations-and-roadmap.md) | Current limitations, remaining work, risks |
| [CLAUDE.md](CLAUDE.md) | Notes for the coding assistant (condensed, technical) |
| [models/README.md](models/README.md) | Model directory conventions |

## Directory layout

```
backend/
  common/     shared C++ library: Kafka client, JSON protocol, utilities
  app/        fs_api control plane: scheduler, worker management, alert store, HTTP + SSE
              tools/: fs_sim_worker (simulated worker), fs_e2e (end-to-end test)
  core/       fs_core inference engine: DeepStream pipeline, D-FINE/YOLOv8 parser, fs_detect
  docker/     Dockerfiles + scripts: app, core, kafka (topic creation), model-fetch, model-export
frontend/     React + Vite; docker/ holds the Dockerfile + nginx config
models/       models (not committed to git) — downloaded/exported by compose jobs
tests/        run-all.sh, golden test suite, reference images (downloaded), end-to-end tests
docs/         this documentation
docker-compose.yml
```

## Technology

C++20 (backend), Apache Kafka (KRaft), NVIDIA DeepStream 7.1 + TensorRT 10.3, D-FINE (real-time DETR), React 18 + TypeScript + Vite, nginx (unprivileged), Docker Compose.

## Design constraints set by the project owner

- Backend is **100% C++**, the message bus is **Kafka**, the inference engine is **DeepStream C++**.
- A deliberate, isolated exception: the **model export** tool (`backend/docker/model-export`) uses Python/PyTorch because converting from PyTorch has no C++ path. It runs once; at run time only C++ reads `model.onnx`.

## License & credits

- D-FINE: Apache-2.0 (Peterande/D-FINE; `ustc-community/dfine-nano-coco`). COCO data: CC BY 4.0.
- Test smoke model `kenantabak/yolo26s-wildfire-smoke-early-detection-tr`: CC BY 4.0 (used for testing only).
- Test smoke images: Wikimedia Commons, public domain. COCO images: Flickr CC BY 2.0.
