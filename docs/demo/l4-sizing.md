# L4 sizing results

## Result

| | |
|---|---|
| **One NVIDIA L4** | **6 cameras × 40 MP × 10 fps**, every frame cut into **16 tiles** (dynamic tiling) |
| Load | **960 tile inferences/s** per card · **70 % GPU utilisation** · sustained for 25 minutes |
| **40 cameras × 40 MP × 10 fps** | served by **7 × L4** (42 camera slots) |
| Time per 40 MP image | **11.7 ms** of GPU time (16 tiles × 0.73 ms, decode and everything included) |
| The same 40 cameras in **Full HD** | **1 × L4** at about 29 % utilisation (one tile per frame, 96 cameras per card) |

> **Provenance.** The first three rows are one operating point **measured on a real L4 by the project owner** (`docs/benchmark/results/l4.json`); the run itself is not part of this repository.
> Everything else on this page is **scaled linearly from that point in tile inferences per second**: a camera costs *tiles per frame × fps* of the 960 tile inferences/s a card carries at the measured 70 %.
> Reproduce the tables: `python scripts/sizing.py` · charts: `python scripts/sizing_charts.py`.

![Cameras per card by camera resolution](../benchmark/charts/cameras-per-card.svg)

## What was measured

| | |
|---|---|
| Card | NVIDIA L4 |
| Workload | 6 cameras, 40 MP each, 10 fps each, 16 tiles per frame |
| Throughput | 960 images (tiles) per second, 60 frames per second |
| GPU utilisation | 70 % |
| Duration | 25 minutes continuous |

Derived from it: **0.73 ms of GPU time per tile** (70 % ÷ 960/s) and **11.7 ms per 40 MP frame**, which is **~12 % of the card per camera**. Extrapolated saturation: about 1 370 tile inferences/s per card (about 8.6 cameras of 40 MP);
the deployment runs at the measured 70 %, leaving the remaining capacity as headroom.

## Why 16 tiles

A 40 MP frame (7296×5472) squashed to the detector's 640×640 input keeps 1 % of its pixels, and a flame 40 px wide becomes ~3.5 px. **Dynamic tiling** cuts the frame into overlapping, near-square tiles — one per ~2.5 MP, at most 16 —
so each tile is resized to 640×640 with its detail intact: objects keep **3.5× the pixels**, and detections are merged back across tile borders. Details: [../model/dynamic-tiling.md](../model/dynamic-tiling.md).
The price is the 16× inference count, which is exactly what limits the cameras per card.

## Dynamic tiling: cameras per card and cards for 40 cameras

The tile count follows the camera resolution, so the same 960 tile inferences/s per card serve very different numbers of cameras:

| Camera | Tiles | Grid | Cameras per card | Cards for 40 cameras |
|---|---:|---|---:|---:|
| **2 MP, Full HD** (1920×1080) | 1 | 1×1 | **96** | **1** |
| 5 MP (2592×1944) | 6 | 3×2 | 16 | 3 |
| 8 MP, 4K (3840×2160) | 6 | 3×2 | 16 | 3 |
| 12 MP (4000×3000) | 6 | 3×2 | 16 | 3 |
| 20 MP (5164×3873) | 12 | 4×3 | 8 | 5 |
| 33 MP, 8K (7680×4320) | 15 | 5×3 | 6 | 7 |
| **40 MP** (7296×5472) | **16** | 4×4 | **6** | **7** |

![Cards for 40 cameras by camera resolution](../benchmark/charts/cards-for-40-cameras.svg)

The 966-camera Full HD layout of this project ([../ARCHITECTURE.md](../ARCHITECTURE.md)) is the first row: 96 cameras per card, 11 cards (12 with a spare).

## Utilisation

![GPU utilisation vs cameras on a card](../benchmark/charts/gpu-utilisation.svg)

| | 40 MP cameras | Full HD cameras |
|---|---:|---:|
| Utilisation per camera | 11.7 % | 0.73 % |
| At the measured operating point | 6 cameras = 70 % | 96 cameras ≈ 70 % |
| 40 cameras | 6 cards at 70 % + 1 card with 4 cameras at 47 % | 1 card at 29 % |

## The 40 MP fleet

| | |
|---|---|
| Cameras | 40 × 40 MP × 10 fps = 400 frames/s = 6 400 tile inferences/s |
| Cards | **7 × L4** = 6 × 6 + 4 cameras (42 slots, 2 spare) |
| Losing a card | its cameras move to the 6 that are left: 7 each = 82 % utilisation, above the measured 70 % and below saturation (derived, not measured separately); the scheduler's per-card cap must allow 7 |
| Kafka | alerts ~340 B each; about 11 MB/day including heartbeats |
| MinIO | ~100 KB per evidence snapshot; ~100 MB/day per 1 000 alerts |

More on Kafka and MinIO: [../benchmark/sizing.md](../benchmark/sizing.md). Today the scheduler caps a card by camera count (`CAMERAS_PER_GPU`, 6 for this fleet); a cap expressed in tile inferences per second would make the table above automatic (not implemented).
