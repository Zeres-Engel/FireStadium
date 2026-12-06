# Documentation — Trống Đồng Stadium

| Folder / file | What is in it |
|---|---|
| [SCALING.md](SCALING.md) | **scaling a detection model to many cameras**: the tile budget, per-camera cost, scheduler, Kafka, a checklist for a new site |
| [ARCHITECTURE.md](ARCHITECTURE.md) | system architecture: components, data flow, Kafka topics, scheduler, design decisions |
| [demo/](demo/l4-sizing.md) | **[L4 sizing results](demo/l4-sizing.md)**: 6 cameras of 40 MP per card, 16 tiles per frame, 7 cards for 40 cameras · [the dashboard demo](demo/dashboard-demo.md) |
| [backend/](backend/api.md) | HTTP/SSE API and the Kafka message protocol |
| [model/](model/d-fine.md) | [model contract](model/d-fine.md) · [dynamic tiling](model/dynamic-tiling.md) · [TensorRT FP16](model/tensorrt-fp16.md) · [trackers, HMM, incident metrics](model/analytics.md) |
| [benchmark/](benchmark/README.md) | the measured L4 operating point, charts, Kafka and MinIO sizing |
| [config/](config/configuration.md) | every environment variable |
| [deploy/](deploy/setup-and-run.md) | [setup and run](deploy/setup-and-run.md) · [operations and deployment](deploy/operations-and-deployment.md) · [troubleshooting](deploy/troubleshooting.md) |
| [test/](test/testing.md) | [the test layers](test/testing.md) · [limitations and remaining work](test/limitations.md) |
| [release/](release/v1.0.0.md) | release notes |
| `media/` | the README banner and GIFs |

## Reading order

| You are... | Start with |
|---|---|
| New to the system | [Root README](../README.md) → [ARCHITECTURE.md](ARCHITECTURE.md) → [setup and run](deploy/setup-and-run.md) |
| Interested in scaling | [SCALING.md](SCALING.md) → [L4 sizing](demo/l4-sizing.md) → [benchmarks](benchmark/README.md) → [dynamic tiling](model/dynamic-tiling.md) |
| A backend developer | [ARCHITECTURE.md](ARCHITECTURE.md) → [API and Kafka protocol](backend/api.md) → [testing](test/testing.md) |
| Working on the detection logic | [model contract](model/d-fine.md) → [dynamic tiling](model/dynamic-tiling.md) → [trackers and HMM](model/analytics.md) |
| Deploying / operating | [operations](deploy/operations-and-deployment.md) → [troubleshooting](deploy/troubleshooting.md) → [configuration](config/configuration.md) |
| A decision maker | [Root README](../README.md) → [L4 sizing](demo/l4-sizing.md) → [limitations](test/limitations.md) |

## Conventions

- Figures state their basis: the L4 operating point is measured by the project owner; other configurations are scaled from it.
- "Core" = the `fs_core` process (GPU inference). "API" = `fs_api` (control plane). "Worker" = one core process (one GPU card).
- `docker compose ...` commands run from the repo root; `bash tests/run-all.sh` runs from Git Bash / WSL / Linux.
- Diagrams use [Mermaid](https://mermaid.js.org/) (rendered by GitHub and VS Code).
