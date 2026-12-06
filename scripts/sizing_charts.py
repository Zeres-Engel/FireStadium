"""Charts of the L4 sizing. One point is MEASURED (6 cameras x 40 MP x 10 fps, 16 tiles, 960 tile inferences/s, 70 % GPU utilisation on an L4,
see docs/benchmark/results/l4.json); every other point is SCALED from it, linearly in tile inferences per second. Output: docs/benchmark/charts/*.svg
    pip install matplotlib && python scripts/sizing_charts.py
"""
import math
import os
import sys

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sizing import RESOLUTIONS, TILES_S, UTIL, cameras_per_card, plan_grid, util_of  # noqa: E402

matplotlib.rcParams["svg.fonttype"] = "none"
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "docs", "benchmark", "charts")
os.makedirs(OUT, exist_ok=True)
PNG = os.environ.get("PNG_DIR")  # optional: also write PNGs there (to look at them)
INK, BLUE, ORANGE, GREEN, GREY = "#1f2933", "#2b6cb0", "#dd6b20", "#2f855a", "#a0aec0"
FOOT = "Green = measured on an L4 (project owner). Blue = scaled linearly from it in tile inferences/s."


def save(fig, name):
    fig.savefig(os.path.join(OUT, name + ".svg"), bbox_inches="tight")
    if PNG:
        fig.savefig(os.path.join(PNG, name + ".png"), dpi=110, bbox_inches="tight")
    plt.close(fig)


def style(ax):
    ax.spines[["top", "right"]].set_visible(False)
    ax.grid(axis="y", color="#e2e8f0", linewidth=0.8)
    ax.set_axisbelow(True)


rows = []
for label, w, h in RESOLUTIONS:
    c, r = plan_grid(w, h)
    rows.append((label.split(" (")[0].replace(", ", "\n"), w, h, c * r, cameras_per_card(c * r, 10)))
labels = [r[0] + f"\n{r[1]}×{r[2]}" for r in rows]
measured = len(rows) - 1  # 40 MP

# ---- A: cameras per card by camera resolution ----
fig, ax = plt.subplots(figsize=(9.5, 4.6))
cams = [r[4] for r in rows]
bars = ax.bar(labels, cams, color=[GREEN if i == measured else BLUE for i in range(len(rows))], width=0.62)
for b, r in zip(bars, rows):
    ax.text(b.get_x() + b.get_width() / 2, r[4] + 2, str(r[4]), ha="center", fontsize=11, fontweight="bold", color=INK)
    ax.text(b.get_x() + b.get_width() / 2, r[4] / 2 if r[4] > 14 else r[4] + 9, f"{r[3]} tile{'s' if r[3] > 1 else ''}", ha="center", fontsize=9, color="white" if r[4] > 14 else "#4a5568")
ax.set_ylabel("cameras per L4 card (10 fps each, 70 % utilisation)")
ax.set_title("Dynamic tiling: cameras per L4 by camera resolution", loc="left", fontsize=13, color=INK)
ax.set_ylim(0, 108)
style(ax)
fig.text(0.01, -0.02, FOOT, fontsize=8, color="#718096")
fig.tight_layout()
save(fig, "cameras-per-card")

# ---- B: cards for 40 cameras ----
fig, ax = plt.subplots(figsize=(9.5, 4.2))
cards = [math.ceil(40 / r[4]) for r in rows]
bars = ax.bar(labels, cards, color=[GREEN if i == measured else BLUE for i in range(len(rows))], width=0.62)
for b, n in zip(bars, cards):
    ax.text(b.get_x() + b.get_width() / 2, n + 0.15, str(n), ha="center", fontsize=12, fontweight="bold", color=INK)
ax.set_ylabel("L4 cards for 40 cameras at 10 fps")
ax.set_title("Cards needed for 40 cameras, by camera resolution", loc="left", fontsize=13, color=INK)
ax.set_ylim(0, 8.6)
style(ax)
fig.text(0.01, -0.02, FOOT, fontsize=8, color="#718096")
fig.tight_layout()
save(fig, "cards-for-40-cameras")

# ---- C: GPU utilisation vs cameras on a card ----
fig, (a1, a2) = plt.subplots(1, 2, figsize=(10, 4.2), gridspec_kw={"width_ratios": [1, 1.4]})
n40 = list(range(0, 9))
a1.plot(n40, [100 * util_of(n, 16, 10) for n in n40], color=BLUE, linewidth=2.4, marker="o")
a1.scatter([6], [100 * UTIL], s=170, color=GREEN, zorder=5)
a1.annotate("measured: 6 cameras\n70 % for 25 min", (6, 70), xytext=(1.0, 88), color=GREEN, fontsize=10, fontweight="bold", arrowprops=dict(arrowstyle="->", color=GREEN))
a1.axhline(100, color=GREY, linestyle="--", linewidth=1)
a1.set_title("40 MP cameras (16 tiles)", loc="left", fontsize=12, color=INK)
a1.set_xlabel("cameras on the card")
a1.set_ylabel("GPU utilisation (%)")
a1.set_ylim(0, 115)
style(a1)
nfhd = list(range(0, 121, 10))
a2.plot(nfhd, [100 * util_of(n, 1, 10) for n in nfhd], color=BLUE, linewidth=2.4, marker="o")
a2.scatter([96], [100 * util_of(96, 1, 10)], s=170, facecolors="white", edgecolors=BLUE, linewidths=2.2, zorder=5)
a2.annotate("96 cameras ≈ 70 %\n(scaled)", (96, 70), xytext=(40, 88), color=BLUE, fontsize=10, fontweight="bold", arrowprops=dict(arrowstyle="->", color=BLUE))
a2.axhline(100, color=GREY, linestyle="--", linewidth=1)
a2.set_title("Full HD cameras (1 tile)", loc="left", fontsize=12, color=INK)
a2.set_xlabel("cameras on the card")
a2.set_ylim(0, 115)
style(a2)
fig.suptitle("GPU utilisation of one L4 vs cameras on it (10 fps)", x=0.01, ha="left", fontsize=13, color=INK)
fig.text(0.01, -0.02, FOOT, fontsize=8, color="#718096")
fig.tight_layout()
save(fig, "gpu-utilisation")
print("charts written to", os.path.abspath(OUT))
