# · Demo and simulation

The dashboard demo runs the serving side for real and replaces only the camera and the detector with recorded data.

## What is real and what is simulated

| Part | In the demo |
|---|---|
| Kafka, topics, partitions, offsets | **Real** |
| Scheduler, worker liveness, assignments, dedup, SSE, HTTP API | **Real** (`fs_api`) |
| Fire and smoke trackers, HMM evidence accumulation, incident metrics, severity and escalation | **Real** (`backend/analytics`, same library the core uses) |
| Evidence snapshots in MinIO, served through the API | **Real** |
| Dashboard | **Real** |
| Cameras | **Recorded feeds**, played in slow motion, one per zone |
| Detector output | **Recorded detections** replayed by `fs_replay_worker`, the simulated core engine |

The recorded detections come from one short demo video, so the demo shows the serving machinery, not detection accuracy in the field.
RTSP, DeepStream and TensorRT are not involved in the demo; they are the real core engine (`fs_core`, see [backend/architecture.md](../ARCHITECTURE.md)).

## How the replay worker behaves

`fs_replay_worker` (`backend/app/tools/replay_worker.cpp`) is a stand-in for `fs_core` towards the rest of the system: same heartbeats, same `fs.assignments`
protocol, same topics.

1. **Wall-clock locked feeds.** The position in a feed is `(now + phase) mod length`, phase = `camera number × 2711 ms mod length`. The dashboard
   (`frontend/.../data/clipSync.ts`) uses the identical rule, so the frame a tile shows is the frame the worker is looking at, and the FIRE / SMOKE tags
   on each tile come from the detections of the frame on screen. Keep `phaseOffsetMs` identical on both sides.
2. **Sampling** at `SAMPLE_FPS` (default 6), like the core's `DROP_FRAME_INTERVAL`.
3. **Analytics.** Detections go through a separate FIRE tracker and SMOKE tracker per camera with an HMM per track ([model/analytics.md](../model/analytics.md)); a track that
   accumulates enough evidence becomes an alert, and a track that grows past a severity threshold raises an escalation.
4. **Evidence.** The snapshot is stored in MinIO as `evidence/<camera>/<ts>-<type>.jpg` (small C++ S3 client, AWS Signature V4) **before** the alert is published, so a
   key in Kafka always points to an object.
5. **Kafka.** The alert goes to `fs.detections` (key = camera id) with `evidence_key`, `box` and the incident metrics.
6. `fs_api` consumes it (offset committed after handling), dedups per (camera, type), and pushes it over SSE with its Kafka `partition`/`offset`.

## Run it

```bash
docker compose --env-file backend/docker/demo/replay.env --profile replay up -d --build minio backend replay-worker frontend
#   dashboard http://localhost:8080 · API http://localhost:8000/api/status · MinIO console http://localhost:9001
```

The worker reads the recorded feeds from `data/demo/annotated` (bind-mounted at `/clips`; not part of the repository). Layout:

```
cameras.json                  {"snapshot_step": 15, "cameras": {"cam-001": "cam-001", ...}}
<camera>.mp4                  the feed shown on the dashboard
<camera>.boxes.json           {"fps", "width", "height", "frames": [[{"t","c","x","y","w","h"}, ...], ...]}
<camera>.metrics.json         optional: per-detection pixel statistics (fire area, flicker, drift), see [../model/analytics.md](../model/analytics.md)
<camera>.snap/<frame>.jpg     evidence snapshots every `snapshot_step` frames
```

Without `metrics.json` the HMM sees detector confidence and area growth only (no flicker or drift evidence), so alerts are more eager than designed.

Dashboard: the **Kafka** page shows the pipeline, topic counters, the live event log and the evidence stored in MinIO; alert lists show the incident area, growth and spread, ordered by
danger; the player has a detection timeline. An alert counts as "active" in the UI for 3 minutes unless resolved.

## The real engine on RTSP

`backend/docker/demo/mediamtx.yml` serves the feeds as RTSP streams (`cam-001`, `cam-005`, … `cam-037`) and `fs_core` analyses them with the real DeepStream pipeline:

```bash
docker compose --env-file backend/docker/demo/demo.env --profile demo --profile gpu up -d --no-deps rtsp backend core
```

`backend/docker/demo/demo.env` is sized for a small single-GPU machine (batch 8, 10 cameras, `DROP_FRAME_INTERVAL=5`). Per-frame boxes are published on `fs.boxes` and relayed at
`/api/boxes?cameras=…` ([backend/api.md](../backend/api.md)). The real core does not yet store evidence in MinIO or run the analytics library (see
[../test/limitations.md](../test/limitations.md)).
