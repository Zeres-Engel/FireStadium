# Fire and smoke analytics: trackers, HMM accumulation, incident metrics

Code: `backend/analytics/` (library `fs_analytics`, pure C++20, no dependencies) and `backend/analytics/cuda/` (GPU pixel statistics). The same
library is used by the simulated core of the demo (`fs_replay_worker`); wiring it into the live DeepStream probe of `fs_core` is the next step
(see [../test/limitations.md](../test/limitations.md)).

## Why not "detector score above a threshold"

A detector scores single frames. A stadium is full of things that look like fire or smoke in a single frame: floodlights, a screen, a red flag, stage
smoke machines, a camera flash. Raising the threshold trades false alarms for missed fires. What separates a flame from a lamp is **behaviour over
time**: a flame flickers, moves and spreads; a lamp is static and constant. A smoke plume drifts and expands; a grey wall does not. So each
detection is turned into a track, the track accumulates evidence for 1–2 seconds, and only then does it become an alert.

## Pipeline per camera

```
detector boxes ──► CUDA pixel stats ──► FIRE tracker  ─┐
 (fire / smoke)    (area, flicker,      (Kalman + HMM)  ├─► alert / escalation + metrics ─► Kafka
                    drift per box)  ──► SMOKE tracker ─┘
```

### Pixel statistics (CUDA, per detection box)

Per box and per frame: fire-coloured pixels (**true fire area**), the share of them that changed luma since the previous frame (**flicker**), low-saturation
mid-bright pixels (**smoke area**) and the share of those that moved (**drift**). One launch for all boxes; GPU result equals the CPU reference exactly
(`fs_cuda_check --selftest`).

### Two trackers, because the two phenomena move differently

| | Fire | Smoke |
|---|---|---|
| Association gate | tight (1.2 × box size) | wide (3 × box size): plume boxes change a lot |
| Process noise (Kalman) | high: flames jitter | low: smooth motion |
| Motion prior | none | rises (negative image-y velocity) |
| Box size smoothing | fast (0.6) | slow (0.3): fuzzy edges |
| Survives without detection | 0.5 s | 3 s: smoke is easily lost for a moment |
| Fragments | — | overlapping tracks are merged (older absorbs younger) |
| Growth window | 2 s | 4 s |
| Evidence needed before an alert | 1.0 s | 2.0 s |

### HMM evidence accumulation

Each track runs a two-state hidden Markov model, **SPURIOUS** (lamp, reflection, shirt…) vs **REAL**. Per frame the observation has three independent features:
detector confidence (low / mid / high), dynamics (static / dynamic / strongly dynamic, from the flicker or drift share) and growth (shrinking / stable /
growing, from the track's area trend). The forward recursion updates P(real | evidence so far); when a detection is missing the state only decays towards
its prior. The transition is expressed **per second** and converted to the actual frame interval, so 10 fps and 30 fps behave alike (tested).

An alert needs **both** P(real) ≥ 0.90 **and** the configured seconds of observed evidence. A single frame can never alert, however confident the detector is.

### Incident metrics (carried in every alert)

| Field | Meaning |
|---|---|
| `area_frac`, `area_px`, `peak_area_frac` | area of the fire/smoke **region** (mask pixels when measured, else the box), as a fraction of the frame and in pixels |
| `duration_s` | how long the incident has been tracked |
| `growth_pct_s` | relative area growth per second (log-linear least squares over the growth window) |
| `spread_px_s` | growth of the equivalent radius √(A/π), pixels per second; multiply by a meters-per-pixel calibration to get m/s once the camera is calibrated |
| `posterior` | HMM P(real) |
| `motion` | measured flicker (fire) or drift (smoke) share, −1 if not measured |

### Severity and escalation

Only fire can be `critical`; smoke tops out at `high`. Fire is `critical` when it covers ≥ 2 % of the frame, **or** spreads ≥ 40 %/s while already ≥ 0.4 %,
**or** has lasted ≥ 10 s at ≥ 1 %; otherwise `high`. Smoke is `high` at ≥ 10 % of the frame or ≥ 25 %/s (≥ 1 %), else `medium`. When a tracked incident crosses
a threshold an **escalation** alert is emitted once (the API lets escalations through its 30 s dedup). So a small fire that is spreading fast is critical from
the first alert, which is the case where seconds matter.

## Tests (`backend/analytics/tests/test_analytics.cpp`, 16 deterministic test functions (analytics, pixel rules, dynamic tiling))

Static lamp scoring 0.86 for 60 s never alerts and its posterior ends below 5 % · a flickering, growing flame alerts after ~1 s (not before 0.9 s, not after 2 s) ·
a 3-frame burst never alerts · smoke alerts after ~2 s, not earlier · growth (+25 %/s) and spread speed are recovered within tolerance · duration and the
"ended" event · ids stay stable under jitter and two distant flames stay two tracks · fragmented smoke merges · escalation to critical happens once ·
fast spread is critical at the first alert · severity rules · same alert time at 10 and 30 fps · 10⁶ HMM updates stay finite, evidence can be overturned in both directions,
and confidence alone (no pixel statistics) cannot alert within five frames · the pixel rules on hand-made pixels (flame, white core, grey, dark, pure-white lamp, red shirt).

## Honest limits

* The HMM emission tables and the thresholds are **design priors**, not fitted: there is no labelled set of real stadium false alarms to fit them on.
  Tuning them on real footage (lamps, shirts, fireworks shows, smoke machines) is the main open task.
* The pixel colour rules are heuristics checked on pyrotechnics footage only; they will misjudge strongly coloured lighting.
* In the recorded demo the detections come from a model trained on one video, so the demo shows the machinery, not field accuracy.
* The tracker runs per camera on the CPU; the per-frame cost is tiny (a few tracks), the GPU part is the pixel statistics.
