# 02 — Setup and run

## 1. Requirements

| | For the dashboard + simulated workers | For real AI (`gpu` profile) |
|---|---|---|
| Docker | Docker Desktop / Docker Engine + Compose v2 | same as left |
| Windows | WSL2 enabled (used by Docker Desktop) | same as left |
| GPU | not needed | NVIDIA, driver recent enough for **CUDA 12.6** (DeepStream 7.1). Tried: driver 576.52 |
| NVIDIA Container Toolkit | no | yes (Docker Desktop on WSL2 ships the `nvidia` runtime) |
| Disk | ~6 GB | plus ~10 GB (the DeepStream image is very large) |
| Network | pull images on first run | pull the DeepStream image (several GB) + download the model |

Check the GPU inside Docker: `docker run --rm --gpus all ubuntu nvidia-smi` (the toolkit injects `nvidia-smi` into the container automatically), or `docker info` must list the `nvidia` runtime.

## 2. docker-compose profiles

| Command | What runs | Use when |
|---|---|---|
| `docker compose --profile sim up --build -d` | kafka, kafka-init, **backend**, **12 sim-workers**, **frontend** | Viewing the dashboard / trying orchestration, **no GPU needed** |
| `docker compose --profile gpu up --build -d` | + model-fetch → model-export → model-prepare → **core** | Real AI on the GPU |
| `docker compose --profile models run --rm model-fetch` | download the original weights (sha256 check) | preparing the model |
| `docker compose --profile models run --rm model-export` | export ONNX + verification | preparing the model |
| `docker compose --profile dev up --build frontend-dev` | Vite + HMR on port 5173 | editing the UI |
| `docker compose --profile test ...` | test-fixtures, model-golden, e2e | testing (use `tests/run-all.sh`) |

The simulated worker (`fs_sim_worker`) uses exactly the same Kafka client + protocol as the real core but emits **random** alerts, with no GPU. Not for production use.

## 3. Ports

| Host port | Service | Notes |
|---|---|---|
| **8080** | nginx → dashboard + `/api/` | main port for users |
| 8000 | `fs_api` directly | convenient for calling the API during development |
| 5173 | Vite dev (`dev` profile) | |
| — | Kafka | **not** published to the host (inside the compose network only) |

## 4. First run — expected timing

| Step | Time (dev machine) |
|---|---|
| Build the C++ image (runs tests) | a few minutes; later runs use the cache |
| Pull the DeepStream image | depends on the network (several GB) |
| `model-fetch` (~30 MB) | a few seconds |
| `model-export` (CPU) | a few tens of seconds (Python libraries are baked into the image) |
| **`model-prepare` — build the TensorRT engine** | **~6 minutes** (FP16, D-FINE nano, RTX 3070 Laptop). First time only for each model/batch/GPU |
| Later runs | the engine loads in ~2 seconds; the whole chain is up in ~45 seconds |

## 5. Trial run on a single-GPU machine (laptop)

By default `BATCH_SIZE=96` and 12 workers — too large for a laptop. Run a small configuration:

```bash
# 4 cameras, 1 core, batch 8, sample video instead of RTSP
TOTAL_CAMERAS=4 CAMERAS_PER_GPU=8 BATCH_SIZE=8 CORE_REPLICAS=1 \
RTSP_URI_TEMPLATE=file:///opt/nvidia/deepstream/deepstream/samples/streams/sample_720p.h264 \
docker compose --profile gpu up -d
```

Note: `BATCH_SIZE` must not exceed `CAMERAS_PER_GPU` (the core clamps it). With a video **file**, set `MUX_LIVE=0`; with **real RTSP**, leave the default `1`.

To see alerts with the original COCO model (only to watch the pipeline work, **not real fire detection**), temporarily map COCO labels to alert types:
`FIRE_LABELS=car SMOKE_LABELS=person FLARE_LABELS=bus`.

## 6. Using real cameras

The core derives the URI from `camera_id`:

1. `RTSP_URI_TEMPLATE`, for example `rtsp://nvr.local:554/{id}` (`{id}` is replaced with `cam-001`…), or
2. `CAMERA_URI_FILE` — a JSON file `{"cam-001": "rtsp://...", ...}` (takes precedence over the template).

RTSP parameters: `RTSP_TCP` (TCP by default), `RTSP_LATENCY_MS`, `RTSP_RECONNECT_S` (sources reconnect indefinitely on their own). A camera with no frames for more than `OFFLINE_AFTER_S` seconds is reported in `cameras_offline` in the heartbeat.

> Not verified with real RTSP cameras in this repo.

## 7. Common commands

```bash
docker compose ps                                  # status + health
docker compose logs -f backend                     # API log
docker compose logs -f --no-log-prefix core        # core log (includes the [stats] line with FPS, gpu_util)
curl http://localhost:8000/api/status              # orchestration health
docker stop firestadium-sim-worker-1               # simulate losing a card (to see failover)
docker compose --profile sim down                  # stop (keeps Kafka data)
docker compose --profile sim down -v               # stop + DELETE Kafka data
```

Manual failover test: `docker stop firestadium-sim-worker-1`, wait ~20 seconds, `curl .../api/status` → `workers: 11`, still `cameras_assigned: 966`.

## 8. Frontend dev (HMR)

```bash
docker compose --profile dev up --build frontend-dev   # http://localhost:5173
```
Vite proxies `/api` to the backend (`VITE_API_PROXY`, preset to `http://backend:8000` in compose). To run outside Docker: `cd frontend && npm install && npm run dev` (the proxy defaults to `http://localhost:8000`).
