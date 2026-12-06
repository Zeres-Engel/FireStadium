# — Backend: API and protocol

## HTTP API (`fs_api`, port 8000; via nginx it is `/api/` on port 8080)

Every response is JSON (except SSE). Errors: `{"detail": "<message>"}`. The API sends `Access-Control-Allow-Origin: *` (see the security section in [07](../deploy/operations-and-deployment.md)).

| Method | Path | Description |
|---|---|---|
| GET | `/api/health` | `{"ok": true}` when the Kafka producer is working |
| GET | `/api/status` | orchestration health, capacity, counters |
| GET | `/api/workers` | workers that are alive |
| GET | `/api/cameras` | camera → the worker holding it |
| GET | `/api/alerts?limit=N&active_only=true` | most recent alerts (newest first); `limit` max 5000, default 100 |
| POST | `/api/alerts/{id}/state?state=...` | change an alert's state |
| GET | `/api/stream` | **SSE**: pushes new alerts in real time |
| GET | `/api/boxes?cameras=cam-001,cam-002` | **SSE** (`event: boxes`): per-frame bounding boxes of the listed cameras (max 64) for the live-view overlay. Payload `{camera_id, ts, boxes:[{t,c,x,y,w,h}]}`, coordinates normalised 0..1 (top-left origin); an empty `boxes` clears the overlay |

### `GET /api/status` (real sample)

```json
{
  "cameras_total": 966, "cameras_assigned": 966, "cameras_unassigned": 0,
  "workers": 12, "workers_min": 11, "workers_recommended_n1": 12,
  "capacity_cameras": 1152, "capacity_deficit": 0,
  "tolerates_one_worker_loss": true, "per_gpu_cap": 96,
  "alerts_received": 460, "alerts_suppressed": 0, "rebalances": 1,
  "sse_clients": 1, "kafka_produce_failed": 0, "kafka_queue_full": 0
}
```

| Field | Meaning |
|---|---|
| `cameras_unassigned` | cameras that are **unowned** because of insufficient capacity (`> 0` is an alarm) |
| `capacity_deficit` | `max(0, total_cameras − workers×96)` |
| `tolerates_one_worker_loss` | `(workers−1)×96 ≥ total_cameras` — whether one more card can still be lost |
| `workers_min` / `workers_recommended_n1` | `ceil(966/96)=11` / `11+1=12` |
| `alerts_suppressed` | alerts merged by deduplication |
| `kafka_produce_failed` / `kafka_queue_full` | the API's own Kafka send errors (assignment commands, DLQ) |

### `GET /api/workers`

```json
[{"worker_id":"1309ea0cff03","cameras":81,"gpu_util":0.59,"cameras_offline":0,"last_seen_s":4.7}]
```
`gpu_util` is 0..1 (measured by the core via NVML; `-1` if it cannot be read; simulated workers estimate it from the camera count). `last_seen_s`: seconds since the latest heartbeat.

### `GET /api/cameras`

```json
[{"id":"cam-001","worker":"1309ea0cff03"}, {"id":"cam-966","worker":null}]
```
`worker: null` = not yet owned.

### `GET /api/alerts`

```json
[{"id":"al-43188140ccae","cameraId":"cam-439","type":"smoke","severity":"high",
  "confidence":0.9,"detectedAt":"2026-12-05T14:21:49.500+00:00","state":"unhandled"}]
```
Matches the frontend's `CameraAlert` interface (`frontend/src/modules/stadium-map/types.ts`).

| Field | Values |
|---|---|
| `type` | `fire` · `smoke` · `flare` |
| `severity` | `low` · `medium` · `high` · `critical` |
| `state` | `unhandled` · `handling` · `resolved` |
| `confidence` | 0..1 |
| `workerId` | engine that raised it |
| `box` | optional `{x,y,w,h}`, bounding box of the best detection, normalised 0..1 (top-left origin) |
| `evidenceUrl` / `evidenceKey` | optional: the evidence snapshot (`GET evidenceUrl`) and its object key in MinIO |
| `kafka` | where the message sits: `{topic, partition, offset}` |

### `GET /api/alerts/{id}/evidence`

The evidence snapshot of an alert (a JPEG: the frame with the boxes drawn), streamed from the **private** MinIO bucket.
`404` if the alert has no evidence, `502` if object storage is unreachable or the object is missing. `Cache-Control: private, max-age=3600`.

### `GET /api/kafka?limit=60`

What the API itself consumed and produced, so the dashboard can show the event flow (backing the **Kafka** page):

```json
{"brokers":"kafka:9092",
 "topics":[{"name":"fs.detections","count":309,"lastPartition":8,"lastOffset":231,"lastTs":1796554423123}],
 "events":[{"ts":1796554423123,"direction":"consume","topic":"fs.detections","partition":8,"offset":231,
            "key":"cam-025","bytes":342,"summary":"fire critical 91% cam-025 +evidence"}]}
```
`events` is newest first (a ring buffer of 300). Topics named `… (out)` are messages the API produced (assignments).

### `POST /api/alerts/{id}/state?state=handling|resolved|unhandled`

- `200` + the alert after the change; `400` if `state` is invalid; `404` if there is no such `id`.
- Once an alert is `resolved`, the next alert of the **same (camera, type)** **passes immediately** even if still within the cooldown.
- State lives only in API memory (lost when the API restarts).

### `GET /api/stream` — Server-Sent Events

```
event: alert
data: {"cameraId":"cam-439","confidence":0.9,"detectedAt":"...","id":"al-...","severity":"high","state":"unhandled","type":"smoke"}

: keepalive
```
- Emits only **newly received alerts** (history is not replayed — fetch history with `/api/alerts`).
- A `: keepalive` line every 15 seconds when idle.
- Limited by `MAX_SSE_CLIENTS` (default 64): beyond that it returns `503`. A client that reads too slowly (queue full at 500) is disconnected — the browser's `EventSource` reconnects on its own.
- Via nginx: buffering and compression are off, `proxy_read_timeout 1h`; at most 20 concurrent connections per IP.

## Kafka protocol (`backend/common/include/fs/protocol.h`)

All messages are UTF-8 JSON.

### `fs.detections` — core → API (key = `camera_id`)

```json
{"id":"al-1cd33949d44a","camera_id":"cam-784","type":"fire","severity":"critical",
 "confidence":0.96,"detected_at":"2026-12-05T09:07:13.541+00:00","worker_id":"abc123",
 "evidence_key":"evidence/cam-784/1796554423123-fire.jpg","box":{"x":0.27,"y":0.0,"w":0.59,"h":0.94}}
```
`evidence_key` (object key in the MinIO bucket) and `box` (normalised, top-left origin) are **optional**; the worker uploads the
snapshot first and only then publishes the message, so a key in Kafka always points to an existing object. An out-of-frame `box` is dropped, the alert stays valid.
The API accepts a message when: `id` and `camera_id` are non-empty; `type ∈ {fire,smoke,flare}`; `severity ∈ {low,medium,high,critical}`; `confidence ∈ [0,1]`; `detected_at` is present. If invalid ⇒ it is forwarded verbatim to `fs.detections.dlq` (without blocking the stream).

### `fs.heartbeats` — core → API (key = `worker_id`), every 5 seconds

```json
{"worker_id":"abc123","ts":1764925633.5,"cameras":81,"gpu_util":0.59,"cameras_offline":0}
```
`cameras` = the number of cameras **assigned** (matching the scheduler), **not** the number currently producing video. A mismatch ⇒ the API resends the assignment.

### `fs.assignments` — API → core (key = `worker_id`, compacted, 1 partition)

```json
{"worker_id":"abc123","cameras":["cam-001","cam-002","..."]}
```
An **empty value (tombstone)** = the worker has been considered dead (empty list). A worker reads partition 0 from the beginning, filters by its own key, and applies the latest value after 1 second of quiet.

## Orchestration behavior — summary of constants

| Behavior | Default | Variable |
|---|---|---|
| Heartbeat interval | 5 seconds | `HEARTBEAT_INTERVAL` |
| Worker considered dead after | 15 seconds | `WORKER_TIMEOUT` |
| Rebalance batching (debounce) | 2 seconds | `REBALANCE_DEBOUNCE` |
| Alert deduplication (camera, type) | 30 seconds | `ALERT_COOLDOWN` |
| Camera cap / card | 96 | `CAMERAS_PER_GPU` |
| SSE capacity | 64 clients | `MAX_SSE_CLIENTS` |
| HTTP thread count | 96 (each SSE holds 1 thread) | `HTTP_THREADS` |

Algorithm details: [the scheduler algorithm](../ARCHITECTURE.md#scheduler-algorithm-backendappsrcschedulercpp).

## `fs_api` concurrency model

Threads: the `fs.detections` consumer, the `fs.heartbeats` consumer, the reaper (every 1 second: removes dead workers, rebalances), and HTTP (a pool). `Cluster` and `AlertStore` are thread-safe through internal mutexes. Alerts flow through the `Hub`: each SSE client has its own queue.

**Known limitation:** all state (workers, alerts, camera → worker) lives **in memory, in a single instance**. Restarting the API loses alert history (workers re-register themselves through heartbeats within a few seconds); multiple instances cannot run in parallel unless state is moved out (Redis/DB). See [09](../test/limitations.md).
