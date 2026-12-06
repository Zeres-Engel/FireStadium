# Dynamic tiling

Code: `backend/analytics/include/an/tiling.h`, `src/tiling.cpp` (pure C++, unit-tested in `backend/analytics/tests`).

## The problem

The detector takes a square 640×640 input. A 40 MP frame (7296×5472) squashed into it keeps **1 % of its pixels** and every object shrinks by a factor of ~11:
a flame 40 px wide in the camera becomes about **3.5 px**, too small to detect. Early fire detection is exactly the small-object case.

## The technique

This is a form of **sliced (tiled) inference**, the idea popularised for small objects by SAHI (Slicing Aided Hyper Inference); the difference here is that the tile count is chosen from the camera resolution, the planner and the merge are C++ with no Python runtime, and the result feeds a per-camera GPU budget.

The frame is cut into overlapping **tiles**; each tile is resized to the detector input on its own, so the object keeps its detail.

* **Dynamic:** the number of tiles follows the frame size, about one tile per 2.5 MP, clamped to **[1, 16]**.
  A 2 MP camera uses **1 tile** (no extra cost), an 8–11 MP camera 6 (3×2), **a 40 MP camera 16** (a 4×4 grid), and nothing ever exceeds 16.
* **Near-square tiles:** the grid (columns × rows, at most 16 cells) is chosen so each tile's aspect ratio is close to 1:1, because the detector input is square,
  while not paying for tiles that are not needed (a 7680×4320 frame gets 5×3 = 15 tiles of ~1.07:1, not a 4×4 grid of 1.8:1 tiles).
* **Overlap:** every tile is extended by 10 % of its size on each edge it shares with a neighbour, so an object on a border is whole in at least one tile.
* **Merge:** tile detections are mapped back to frame coordinates, duplicates in the overlap are removed (per-class NMS), and an object cut by a border —
  a sliver in one tile, the whole thing in the next — is re-joined into its union box.

| Frame | Tiles | Grid | Pixel scale vs squashing |
|---|---:|---|---:|
| 1920×1080 (2 MP) | 1 | 1×1 | 1.0× |
| 3840×2160 (8 MP) | 6 | 3×2 | — |
| 3840×2880 (11 MP) | 6 | 3×2 | — |
| 7680×4320 (33 MP) | 15 | 5×3 | — |
| **7296×5472 (40 MP)** | **16** | 4×4 | **3.5×** (tile ≈ 2100×1570 px → 640) |

(The 3.5× for 40 MP is the plan's own figure: squash scale 0.0877 vs average tile scale 0.305. The tile counts are the planner's output.)

## What it costs

The detector now runs **frames/s × tiles** times per second. For 40 cameras × 10 fps × 16 tiles that is **6 400 inferences/s** for the fleet, 16× the squashed approach.
One L4 carries 960 tile inferences/s at 70 % GPU utilisation (measured by the project owner), so a card serves **6 cameras of 40 MP** and the fleet needs **7 cards**
([../demo/l4-sizing.md](../demo/l4-sizing.md)); the same card serves 96 Full HD cameras because those are a single tile. Cropping and resizing the tiles adds a memory-bound pass
(about 1.2× the frame bytes, from the overlap), small next to the inference.

Levers when that is too much: fewer analysed frames per second, a larger `tile_mp` (fewer, coarser tiles), or running the full tile set only where something moves and a
coarse pass elsewhere (not implemented).

## Parameters (`TilingParams`)

| Parameter | Default | Meaning |
|---|---:|---|
| `tile_mp` | 2.5 | target megapixels per tile |
| `max_tiles` | 16 | hard cap |
| `overlap` | 0.10 | fraction of the tile size shared with each neighbour |
| `model_input` | 640 | detector input side (only used to report the pixel scale) |

## Status

The planner and the merge are implemented and tested (tile counts, full coverage of the frame, overlap, aspect, the 16 cap, duplicate removal, re-joining of a cut object).
Feeding the tiles into the live DeepStream pipeline of `fs_core` (one ROI per tile for the preprocessing stage, merging in the bbox probe) is **not done yet**.
