# Scaling a detection model to many cameras

A detector is cheap per image. A fleet is not: the work that reaches the GPUs is **cameras × frames per second × tiles per frame**, and every one of those three
factors is a design decision. This page explains how the system keeps that product serviceable on a known number of GPUs, and where it stops scaling.

```mermaid
flowchart LR
  subgraph per-camera cost
    R["resolution<br/>→ tiles per frame<br/>(dynamic tiling, ≤ 16)"] --> C["tile inferences / s<br/>= tiles × fps"]
    F["analysed fps<br/>(DROP_FRAME_INTERVAL)"] --> C
  end
  C --> B["÷ budget of one card<br/>960 tile inferences/s at 70 % (L4)"]
  B --> N["cameras per card"]
  N --> S["scheduler: sticky assignment,<br/>hard cap, failover"]
  S --> G["cards = ⌈cameras ÷ cameras per card⌉"]
```

## 1. The unit of work is the tile inference

Counting cameras per card only works when all cameras are alike. Counting **tile inferences per second** works for any mix:

| Quantity | Value | Basis |
|---|---|---|
| Budget of one NVIDIA L4 | **960 tile inferences/s** at **70 % GPU utilisation** | measured by the project owner, 25 min sustained (6 cameras × 40 MP × 10 fps × 16 tiles) |
| Cost of one camera | `tiles per frame × fps` | by definition |
| GPU time per tile, all in | 0.73 ms (70 % ÷ 960) | derived |
| Saturation | ≈ 1 370 tile inferences/s | extrapolated |

Everything that follows is that budget divided by the cost of a camera ([results and charts](demo/l4-sizing.md)). The L4 point is the only measured one; the rest is scaled linearly from it and labelled so.

| Camera | Tiles | Cameras per L4 | Cards for 40 cameras |
|---|---:|---:|---:|
| 2 MP Full HD | 1 | 96 | 1 |
| 5–12 MP | 6 | 16 | 3 |
| 20 MP | 12 | 8 | 5 |
| 33 MP (8K) | 15 | 6 | 7 |
| **40 MP** | **16** | **6** | **7** |

## 2. Make one camera cheaper without making it blind

| Lever | What it does | Where |
|---|---|---|
| **Dynamic tiling** | Splits a large frame into the number of overlapping tiles its resolution needs (1 for Full HD, 16 for 40 MP), so small flames keep their pixels instead of being squashed into 640×640. A small camera pays nothing. | [model/dynamic-tiling.md](model/dynamic-tiling.md) |
| **Decode on the GPU** | NVDEC decodes, the frame stays in GPU memory, tiles are cropped and resized there: a 40 MP frame never crosses the CPU. | [ARCHITECTURE.md](ARCHITECTURE.md) |
| **Sample, don't process every frame** | `DROP_FRAME_INTERVAL` drops frames at the decoder, `INFER_INTERVAL` skips batches. Fire and smoke change over seconds, not milliseconds. | [config/configuration.md](config/configuration.md) |
| **Measure pixels only where something was detected** | CUDA kernels compute fire area, flicker and smoke drift inside the detected boxes, in one launch for all boxes. | [model/analytics.md](model/analytics.md) |
| **Accumulate evidence instead of raising thresholds** | A per-track HMM integrates 1–2 s of confidence, flicker/drift and growth, so a lamp that scores 0.9 on every frame never alerts and a flame does within about a second. Fewer false alarms means less downstream load and a guard who still trusts the alerts. | [model/analytics.md](model/analytics.md) |

## 3. Spread the cameras over the cards

One `fs_core` process owns one GPU. `fs_api` decides which cameras each process runs:

- **Sticky assignment.** A camera moves only when a worker joins or leaves, so a stream is not restarted for balancing.
- **Hard cap per card** (`CAMERAS_PER_GPU`). A card is never overfilled; if capacity is short, cameras are left *unassigned* and reported (`/api/status`) instead of degrading every stream.
- **Liveness through Kafka.** Workers send heartbeats (`fs.heartbeats`: cameras held, GPU utilisation, offline cameras). 15 s without one declares a worker dead; a 2 s debounce batches rebalances.
- **Assignments are state, not commands.** `fs.assignments` is a single-partition **compacted** topic: the value is the full camera list of a worker, a tombstone means "declared dead".
  Workers read it from the beginning, keep only the last value for their own key, and apply it after a short quiet period. A restarted worker therefore recovers its cameras without asking anyone.
- **Self-healing.** If a heartbeat reports a different camera count than the scheduler expects, the assignment is re-sent.

The end-to-end test (`fs_e2e`, 12 virtual workers, real Kafka, real API) checks the invariants at the original 966-camera size: every camera owned exactly once, no card above its cap, losing one card
still covers everything, losing two leaves exactly the cameras that no longer fit unowned (never an overfilled card), recovery restores them.

**Failover headroom.** For the 40 MP fleet, 7 cards hold 42 camera slots. If one card is lost, its 6 cameras move to the other 6 cards (7 each), which is 82 % utilisation: above the measured 70 %, below saturation.
That is derived, not measured, and the per-card cap must be set to 7 for it to be allowed.

## 4. Only events cross the network

Video never goes through Kafka; each core process pulls its cameras directly. What Kafka carries is tiny:

| Topic | Key | Purpose | Volume |
|---|---|---|---|
| `fs.detections` | camera id | confirmed alerts with incident metrics and the evidence key | ~340 B per alert |
| `fs.heartbeats` | worker id | liveness and load | 93 B / 5 s / worker |
| `fs.assignments` | worker id | camera lists (compacted) | on rebalance only |
| `fs.boxes` | camera id | per-frame boxes for live view (lossy, 1 min) | ~80 KB/s while a view is open |

Keying by camera id keeps one camera's alerts ordered within a partition. Producers are idempotent with `acks=all`; consumers commit after handling (at-least-once); malformed messages go to a dead-letter topic
instead of blocking the stream. Evidence images go to MinIO *before* the alert is published, so a key in Kafka always points to an object. Sizes: [benchmark/sizing.md](benchmark/sizing.md).

## 5. A checklist for a new site

1. Count tiles: `python scripts/sizing.py --cameras N --mp M --fps F` gives tiles per frame, cameras per card, cards and utilisation per card.
2. Set `CAMERAS_PER_GPU` to the per-card figure (plus one if you want the failover case above), `TOTAL_CAMERAS`, and the number of core replicas.
3. Run the real cameras on **one** card of the target type and compare its tile inferences/s and utilisation with the 960/s at 70 % point; if they differ, put your own measurement in
   `docs/benchmark/results/l4.json` and regenerate the tables and charts.
4. Decide the analysed frame rate and the evidence resolution on purpose; both change the load and the storage.
5. Watch `/api/status` (unassigned cameras, capacity deficit) and the Kafka page while you add cameras.

## 6. What does not scale yet

| Limit | Consequence | Direction |
|---|---|---|
| Scheduler caps a card by **camera count** | Mixed-resolution fleets need a hand-computed cap | a cap in tile inferences per second makes the table in section 1 automatic |
| Tiling and analytics libraries are implemented and tested, but not yet wired into the live DeepStream probe of `fs_core` | the demo runs them in the simulated core | tile ROIs for the preprocessing stage, merge in the bbox probe |
| `fs_api` is a single instance with in-memory state | restart loses alert history; no horizontal scale-out | external store, several API replicas |
| Kafka and MinIO are single-node in the compose file | fine for the volumes above, no durability story | replication 3, bucket lifecycle |
| No authentication or TLS | reference implementation | gateway in front |
