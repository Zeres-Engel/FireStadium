"""Sizing of the camera fleet on NVIDIA L4 cards, from the one operating point that was measured on an L4.

  python scripts/sizing.py                          # 40 cameras x 40 MP x 10 fps
  python scripts/sizing.py --cameras 40 --mp 2      # the same 40 cameras as Full HD
  python scripts/sizing.py --cameras 966 --mp 2     # the original 966-camera layout (Full HD class)

Measured operating point (docs/benchmark/results/l4.json, measured by the project owner on an L4): 6 cameras of 40 MP at 10 fps, 16 tiles per frame,
960 tile inferences/s on one card, 70 % GPU utilisation, 25 minutes sustained. Everything else is SCALED from it, linearly in tile inferences per second:
a camera costs (tiles per frame) x (fps) tile inferences per second, and one card carries 960 of them at the measured 70 % utilisation.
"""
import argparse
import json
import math
import os

HERE = os.path.dirname(os.path.abspath(__file__))
L4_FILE = os.path.join(HERE, "..", "docs", "benchmark", "results", "l4.json")
m = json.load(open(L4_FILE))
TILES_S = m["tile_inferences_per_s"]   # 960
UTIL = m["gpu_util"]                   # 0.70


def plan_grid(w, h, tile_mp=2.5, max_tiles=16):
    """Mirror of planTiles() in backend/analytics/src/tiling.cpp: near-square grid, at most max_tiles cells, no tiles that are not needed."""
    n = min(max_tiles, max(1, math.ceil(w * h / 1e6 / tile_mp)))
    if n == 1:
        return 1, 1
    best = None
    for c in range(1, max_tiles + 1):
        for r in range(1, max_tiles + 1):
            if c * r < n or c * r > max_tiles:
                continue
            sc = abs(math.log((w / c) / (h / r))) + 0.4 * math.log(c * r / n)
            if best is None or sc < best[0]:
                best = (sc, c, r)
    return best[1], best[2]


RESOLUTIONS = [("2 MP, Full HD (1920x1080)", 1920, 1080), ("5 MP (2592x1944)", 2592, 1944), ("8 MP, 4K (3840x2160)", 3840, 2160), ("12 MP (4000x3000)", 4000, 3000),
               ("20 MP (5164x3873)", 5164, 3873), ("33 MP, 8K (7680x4320)", 7680, 4320), ("40 MP (7296x5472)", 7296, 5472)]


def cameras_per_card(tiles, fps):
    return int(TILES_S // (fps * tiles))


def util_of(cameras, tiles, fps):
    return UTIL * cameras * tiles * fps / TILES_S


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--cameras", type=int, default=40)
    ap.add_argument("--mp", type=float, default=40.0, help="megapixels per camera")
    ap.add_argument("--fps", type=float, default=10.0)
    a = ap.parse_args()

    w = int(round(math.sqrt(a.mp * 1e6 * 4 / 3)))
    h = int(round(a.mp * 1e6 / w))
    c, r = plan_grid(w, h)
    tiles = c * r
    per_card = cameras_per_card(tiles, a.fps)
    cards = math.ceil(a.cameras / per_card)

    print(f"measured on an L4 (project owner): 6 cameras x 40 MP x 10 fps x 16 tiles = {TILES_S:g} tile inferences/s at {UTIL:.0%} GPU utilisation, {m['duration_min']} min sustained")
    print(f"  GPU time per tile inference, all in : {UTIL * 1000 / TILES_S:.2f} ms   ->  per 40 MP frame (16 tiles): {UTIL * 1000 / TILES_S * 16:.1f} ms")
    print(f"  saturation (extrapolated)           : {TILES_S / UTIL:.0f} tile inferences/s per card\n")
    print(f"workload: {a.cameras} cameras x {a.mp:g} MP x {a.fps:g} fps -> {tiles} tiles per frame ({c}x{r}), {a.fps * tiles:g} tile inferences/s per camera")
    print(f"  cameras per card at the measured operating point : {per_card}")
    print(f"  cards                                            : {cards}   ({cards * per_card} camera slots)")
    full = [per_card] * (cards - 1) + [a.cameras - per_card * (cards - 1)]
    print(f"  GPU utilisation per card                         : " + ", ".join(f"{util_of(n, tiles, a.fps):.0%}" for n in sorted(set(full), reverse=True)))
    if cards > 1:
        worst = math.ceil(a.cameras / (cards - 1))
        print(f"  one card lost: {worst} cameras on each of the {cards - 1} left = {util_of(worst, tiles, a.fps):.0%} utilisation (above the measured point, below saturation: {'yes' if util_of(worst, tiles, a.fps) < 1 else 'NO'})")
    print("\ncameras per card by camera resolution (scaled from the measured point, 10 fps):")
    print(f"{'camera':>28} {'tiles':>6} {'grid':>5} {'cameras/card':>13} {'cards for ' + str(a.cameras):>15}")
    for label, rw, rh in RESOLUTIONS:
        cc, rr = plan_grid(rw, rh)
        pc = cameras_per_card(cc * rr, 10)
        print(f"{label:>28} {cc * rr:6d} {cc}x{rr:<3} {pc:13d} {math.ceil(a.cameras / pc):15d}")
    det_b, hb_b, ev_kb = 340, 93, 100
    print("\nKafka / MinIO (message sizes measured on this stack, rates are planning figures):")
    print(f"  fs.detections : 1000 alerts/day x {det_b} B = {1000 * det_b / 1e6:.2f} MB/day (7 days: {1000 * det_b * 7 / 1e6:.1f} MB)")
    print(f"  fs.heartbeats : {cards} workers every 5 s x {hb_b} B = {cards * hb_b / 5 * 86400 / 1e6:.1f} MB/day")
    print(f"  MinIO evidence: 1000 alerts/day x {ev_kb} KB = {1000 * ev_kb / 1e3:.0f} MB/day; 30 days = {1000 * ev_kb * 30 / 1e6:.1f} GB")
