# — System architecture

## Problem and goals

- Monitor **966 cameras** in a stadium and detect **fire, smoke and flares** early (flares and smoke bombs are banned from the stadium but often show up in the stands).
- Detect with AI on GPUs and deliver alerts to the dashboard within seconds.
- Tolerate failures: losing one GPU card must **not** leave any camera unmonitored (N+1).
- Each **NVIDIA L4** card runs **96 cameras at ~70% utilization** stably (figure provided by the project owner; treated as the hardware ceiling).

## Big picture

```mermaid
flowchart LR
    CAM["RTSP cameras<br/>966 streams"]

    subgraph GPU["GPU machine (12 L4 cards = 12 fs_core processes)"]
        CORE["fs_core × 12<br/>DeepStream: nvurisrcbin → nvstreammux → nvinfer(D-FINE)<br/>+ temporal confirmation"]
    end

    subgraph KAFKA["Apache Kafka"]
        T1[("fs.detections")]
        T2[("fs.heartbeats")]
        T3[("fs.assignments<br/>(compacted)")]
        T4[("fs.detections.dlq")]
    end

    subgraph CP["Control plane"]
        API["fs_api (C++)<br/>scheduler · worker management<br/>alert store · HTTP + SSE"]
    end

    NGINX["nginx<br/>(unprivileged)"]
    UI["React dashboard<br/>bronze drum map"]

    CAM -- "RTSP (decoded on the GPU by NVDEC)" --> CORE
    CORE -- "confirmed alert" --> T1
    CORE -- "alive / load / camera count" --> T2
    T3 -- "assigned camera list" --> CORE
    T1 --> API
    T2 --> API
    API -- "assign / revoke cameras" --> T3
    API -- "bad message" --> T4
    API -- "/api/*  +  SSE /api/stream" --> NGINX --> UI
```

**Core principle:** *video does not go through Kafka*. Each `fs_core` pulls the RTSP streams of its assigned cameras itself and decodes them with NVDEC on its own card. Kafka only carries **small events** (alerts, heartbeats, camera-assignment commands) — tens to a few hundred bytes, at low frequency.

## Components

| Component | Technology | Role | Source |
|---|---|---|---|
| **fs_core** | C++20, DeepStream 7.1, TensorRT 10.3 | One process = one GPU card. Receives a camera list, runs inference, confirms alerts, sends them to Kafka | `backend/core/` |
| **fs_api** | C++20, cpp-httplib, librdkafka | Assigns cameras to workers (scheduler), detects dead workers, stores alerts, serves the API + SSE | `backend/app/` |
| **Kafka** | Apache Kafka 3.9 (KRaft) | The only event bus between core and API | `docker-compose.yml`, `backend/docker/kafka/` |
| **nginx** | nginx-unprivileged 1.27 | Serves the static dashboard, proxies `/api/` (including SSE), security headers, connection limits | `frontend/docker/nginx/` |
| **Dashboard** | React 18, TypeScript, Vite | 2D/3D bronze-drum map, alert list, zone detail page | `frontend/src/` |
| **common** | C++ | Kafka client, JSON protocol, utilities — shared by core and API | `backend/common/` |
| **Model tools** | shell + Python (isolated) | `model-fetch` (download, sha256 check), `model-export` (verified ONNX export) | `backend/docker/model-*` |

## Main data flows

### From frame to alert

```mermaid
sequenceDiagram
    autonumber
    participant Cam as Camera (RTSP)
    participant Core as fs_core
    participant K as Kafka
    participant API as fs_api
    participant UI as Dashboard

    Cam->>Core: H.264/H.265 stream
    Note over Core: NVDEC decode → nvstreammux batches<br/>→ nvinfer (D-FINE, FP16) → C++ parser
    Core->>Core: merge per frame: each (camera, type) yields at most 1 "hit" per frame
    Core->>Core: confirm: ≥3 positive frames within 3 seconds
    Core->>K: fs.detections (key = camera_id)
    K->>API: consume (commit after processing)
    API->>API: valid? → dedupe by (camera, type) → store
    API-->>K: (bad message) fs.detections.dlq
    API->>UI: SSE "event: alert"
    UI->>UI: red light on the map + alert list
```

**Two layers against duplicate/false alerts**, each with its own purpose:

| Layer | Where | Default rule | Purpose |
|---|---|---|---|
| Temporal confirmation | `fs_core` (`confirm.cpp`) | Needs **≥3 positive frames within 3 seconds** (per camera × type), then rests for **10 seconds**; a severity escalation alerts immediately | Reduce false alarms from single-frame noise |
| Deduplication | `fs_api` (`alerts.cpp`) | The same **(camera, type)** within **30 seconds** is merged, unless severity **increases** or the previous alert is already `resolved` | Avoid flooding the dashboard; a different type (e.g. `flare` after `smoke`) still passes |

**Severity** (`confirm.cpp`): from the confidence score — ≥0.95 → `critical`, ≥0.85 → `high`, otherwise `medium`; a box covering ≥10% of the frame raises it one level. **Only `fire` can reach `critical`**; `smoke` and `flare` are capped at `high`.

### Assigning cameras to workers (orchestration)

```mermaid
sequenceDiagram
    participant W as fs_core (worker)
    participant K as Kafka
    participant API as fs_api (scheduler)

    W->>K: fs.heartbeats (every 5 seconds): worker_id, camera count, gpu_util, offline cameras
    K->>API: heartbeat
    Note over API: NEW worker → mark as needing rebalance<br/>wait a 2-second debounce (batches workers that join together)
    API->>API: rebalance: cap of 96/card, keep existing assignments (sticky)
    API->>K: fs.assignments key=worker_id → camera list
    K->>W: read partition 0 from the beginning, filter by key = worker_id
    Note over W: apply the latest version after 1 second of quiet<br/>add/remove RTSP sources at run time (pipeline keeps running)
    W->>K: heartbeat reports the exact number of cameras held
```

- A worker **silent for more than 15 seconds** (3 heartbeat intervals) is considered dead: the API sends a **tombstone** (empty value) for its key in the compacted topic, then rebalances — its cameras move to the surviving workers.
- If a heartbeat reports a **camera count that differs** from the scheduler's (the worker just restarted and missed the command), the API **resends** the assignment.
- A restarted worker reads `fs.assignments` **from the beginning** and takes the latest value for its own key — so no separate "control queue" such as RabbitMQ is needed.

### Scheduler algorithm (`backend/app/src/scheduler.cpp`)

1. Remove the cameras of workers that are no longer alive.
2. Balance level `target = min(96, ceil(total_cameras / worker_count))`; any worker holding more than `target` sheds the excess.
3. Unowned cameras are assigned one by one to the **least-loaded** worker still under the cap of 96. When there is no room left, the camera **stays "unowned"** — it **never overfills a card beyond 96** (honoring the verified sizing).
4. **Sticky**: cameras move only when a worker joins or leaves, so RTSP streams are not interrupted needlessly.

## Sizing: why 12 cards

```
966 cameras ÷ 96 cameras/card = 10.06  →  at least 11 cards needed
Lose 1 card out of 11:  10 × 96 = 960 < 966  →  SHORT by 6 cameras
To tolerate one failed card (N+1):  (W − 1) × 96 ≥ 966  →  W = 12
```

Verified by an e2e test: losing 1 of 12 cards still covers all 966; losing one more (10 left) leaves exactly **6 unowned cameras** and **every card at exactly 96, with no overfilling**.

Capacity is really a budget of **tile inferences per second per card**: one L4 carries 960/s at 70 % GPU utilisation (measured by the project owner), and a camera costs *tiles per frame × fps*. Full HD cameras (1 tile) therefore fit **96 per card** (this 966-camera layout: 11 cards, 12 with a spare), while 40 MP cameras (16 tiles) fit **6 per card** (40 cameras: 7 cards). Details: [demo/l4-sizing.md](demo/l4-sizing.md). Two levers reduce the load per camera: `DROP_FRAME_INTERVAL` (drop frames right at the decoder) and `INFER_INTERVAL` (nvinfer skips batches).

## Inside `fs_core`

```mermaid
flowchart LR
    subgraph Pipeline["One DeepStream pipeline shared by all cameras of the card"]
        direction LR
        S1["nvurisrcbin<br/>camera 1"] --> MUX
        S2["nvurisrcbin<br/>camera 2"] --> MUX
        SN["… up to 96"] --> MUX
        MUX["nvstreammux<br/>batching"] --> INF["nvinfer<br/>TensorRT FP16"] --> PROBE["pad probe<br/>reads NvDsBatchMeta"] --> SINK["fakesink"]
    end
    PROBE --> CONF["Confirmer<br/>≥3 frames / 3 seconds"] --> PROD["Kafka producer<br/>idempotent, acks=all"]
    CTRL["Controller<br/>add/remove sources at run time"] -.-> Pipeline
    ASSIGN["fs.assignments consumer"] --> CTRL
```

Points worth noting:

- **Adding/removing cameras at run time** does not stop the pipeline. A mandatory technical note: the source bin must set `async-handling=TRUE`, otherwise the pipeline stalls after a few frames (see [08](deploy/troubleshooting.md)).
- **The cap of 96** is enforced in both the scheduler and the `Controller` (the core refuses to accept more than the cap even if told to).
- **The nvinfer config is rendered at startup** from a template + environment variables + `labels.txt` (the class count comes from the number of lines in labels). See [04](model/d-fine.md).
- **The TensorRT engine** name includes a content hash of `model.onnx` → changing the model always builds a new engine, and a stale engine is never used by mistake.
- **Monitoring**: the heartbeat carries `gpu_util` measured for real via NVML, the camera count, and the number of **offline** cameras (no frames within 10 seconds); a periodic log prints the card's total FPS.
- **Healthcheck**: an "alive" file is refreshed on every heartbeat while the pipeline is `PLAYING` and error-free.

## Kafka topics

Declared by the `kafka-init` job (`backend/docker/kafka/create-topics.sh`), which is idempotent and converges the configuration on its own.

| Topic | Key | Partitions | Retention | Direction | Contents |
|---|---|---|---|---|---|
| `fs.detections` | `camera_id` | 12 | 7 days | core → API | confirmed alerts |
| `fs.detections.dlq` | `camera_id` | 1 | 7 days | API → (human) | messages that failed to parse / had invalid values |
| `fs.heartbeats` | `worker_id` | 3 | 5 minutes | core → API | alive, load, camera count, offline cameras |
| `fs.boxes` | `camera_id` | 6 | 1 minute | core → API | live-view bounding boxes of each processed frame (≤ `BOX_FPS` per camera, default 5), relayed to SSE, never stored; loss-tolerant |
| `fs.assignments` | `worker_id` | **1** | **compacted** | API → core | the worker's camera list; empty value = worker is dead |

- Key = `camera_id` ⇒ all alerts of one camera land in the same partition and **keep their order**.
- `fs.assignments` **must have 1 partition and be compacted** (workers `assign()` partition 0 from the beginning); the kafka-init job **fails** otherwise.
- Producer: **idempotent, `acks=all`**. Consumer: **commits the offset after processing completes** (at-least-once).
- Detailed JSON formats: [03](backend/api.md).

## Design decisions and rationale

| Decision | Rationale | Trade-off |
|---|---|---|
| Video does **not** go through Kafka | Pushing 966 video streams through a broker is absurd; decoding directly on the card with NVDEC is far cheaper | Every worker needs network access to the cameras |
| One DeepStream pipeline **shared** by all cameras of the card | Efficient batching; 96 cameras share one engine | A severe pipeline failure stops the whole card (the process exits, the orchestrator restarts it) |
| `fs.assignments` **compacted + read from the beginning** | A restarted worker recovers its state by itself, no separate control queue needed | A 1-second debounce is needed when replaying history |
| **Sticky** scheduler + hard cap | No pointless RTSP interruptions; protects the 70% operating point | Distribution can drift by a few cameras after many failovers |
| **Two layers** of deduplication | The core reduces noise at the source; the API protects the dashboard | Two parameter sets that must be tuned consistently |
| API state **in memory**, 1 instance | Simple, enough for the early phase | A restart loses alert history; cannot scale horizontally (see [09](test/limitations.md)) |
| Custom C++ parser + **raw** model (logits, boxes) | Full control over post-processing, verifiable | Models exported with built-in post-processing are incompatible |
| ONNX is exported in-house and **numerically verified** | A prebuilt ONNX was once found **broken** (logits off by 8.8) | Needs a one-off Python job |
| TensorRT engine **keyed by the ONNX content hash** | Swapping the model never runs a stale engine | Every new model rebuilds the engine (a few minutes) |
| Docker: non-root, capabilities dropped, read-only rootfs | Smaller attack surface | `tmpfs` is needed for a few paths (nginx) |

## Deployment model

```
┌──────────────── GPU machine/cluster ────────┐   ┌────── Control machine ─────┐
│ fs_core #1 … #12  (1 container / 1 L4 card) │   │ fs_api · nginx · dashboard │
│ bind mount ./models (model + engine cache)  │◀─▶│ Kafka (≥3 brokers)         │
└─────────────────────────────────────────────┘   └────────────────────────────┘
        ▲ RTSP from 966 cameras
```

In the repo, `docker-compose.yml` runs everything on **one machine** for development and testing. For a real deployment (multiple GPU hosts, a 3-broker Kafka), see [07](deploy/operations-and-deployment.md).

## Security (current state)

- Non-root containers (`fsapp`/`fscore`/`nginx`, uid 10001/101), `cap_drop: ALL`, `no-new-privileges`, read-only rootfs for API/sim/frontend.
- nginx: CSP, `X-Frame-Options: DENY`, `nosniff`, `Referrer-Policy`, `Permissions-Policy`, per-IP connection/rate limits.
- **Not yet in place**: authentication/authorization for the API and dashboard, TLS (TLS is assumed to terminate at an outer layer), Kafka encryption/ACLs (currently PLAINTEXT; the Kafka port is not published to the host). This must be done before exposing the system to a real network — see [09](test/limitations.md).
