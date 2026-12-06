# Fleet sizing: core engine, Kafka, MinIO

The core engine sizing is in [../demo/l4-sizing.md](../demo/l4-sizing.md): **7 × L4 for 40 cameras × 40 MP × 10 fps** (6 cameras per card, 16 tiles per frame, 960 tile inferences/s and 70 % utilisation per card, measured on an L4),
and **1 × L4 for the same 40 cameras in Full HD**. This page covers the other components. Reproduce: `python scripts/sizing.py`.

## Core engine (summary)

| | 40 cameras × 40 MP | 40 cameras, Full HD |
|---|---:|---:|
| Frames per second | 400 | 400 |
| Tiles per frame | 16 | 1 |
| Tile inferences per second (whole fleet) | 6 400 | 400 |
| Cards | **7** (6 + 6 + 6 + 6 + 6 + 6 + 4 cameras) | **1** (29 % utilisation) |
| Utilisation per card | 70 % (47 % on the last) | 29 % |

## Kafka

Message sizes were measured on this stack; rates are planning figures.

| Topic | Size | Volume | Note |
|---|---:|---|---|
| `fs.detections` | 340 B (alert with incident metrics and evidence key) | 1 000 alerts/day = **0.34 MB/day** (7 days: 2.4 MB) | Negligible. 12 partitions give per-camera ordering, not throughput. |
| `fs.heartbeats` | 93 B | 7 workers / 5 s = 11 MB/day | 5 min retention. |
| `fs.boxes` | ~400 B (4 boxes) | 40 cameras × 5/s = 80 KB/s while a live view is open | 1 min retention = 4.8 MB; lossy by design. |
| `fs.assignments` | tiny | on rebalance only | 1 partition, compacted. |

One broker is far more than enough for the volume; replication 3 is about availability, not capacity ([../deploy/operations-and-deployment.md](../deploy/operations-and-deployment.md)).

## MinIO (evidence)

One JPEG per alert or escalation, ~100 KB at 1280×720 (measured: 99 786 B): **100 MB/day, 3.0 GB for 30 days** at 1 000 alerts/day. Keeping the full 40 MP frame instead
(~10–20 MB as JPEG) would be 10–20 GB/day at the same rate, so choose the evidence resolution on purpose. No bucket lifecycle rule is configured yet.

## Not sized

Network ingest of the camera streams (depends on the cameras' encoder settings), CPU for demux/RTP, NVMe for continuous recording, the API (single instance, alerts in memory).
