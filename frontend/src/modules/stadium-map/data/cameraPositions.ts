import type { CameraMeta, Zone } from "../types";

/**
 * Octagonal stands:
 * - Outer border = 8 edges (standard)
 * - 10 zone: top3 + right2 + bottom3 + left2
 * - 4 diagonal corners, each split in two into right trapezoids
 * - Split points are optimised so the areas are nearly equal
 */

type Pt = [number, number];

function fmt(p: Pt): string {
  return `${p[0].toFixed(2)},${p[1].toFixed(2)}`;
}

function lerp(a: Pt, b: Pt, t: number): Pt {
  return [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t];
}

function centroid(pts: Pt[]): Pt {
  const n = pts.length;
  return [
    pts.reduce((s, p) => s + p[0], 0) / n,
    pts.reduce((s, p) => s + p[1], 0) / n,
  ];
}

function shoelace(pts: Pt[]): number {
  let a = 0;
  for (let i = 0; i < pts.length; i++) {
    const [x1, y1] = pts[i];
    const [x2, y2] = pts[(i + 1) % pts.length];
    a += x1 * y2 - x2 * y1;
  }
  return Math.abs(a) / 2;
}

// ===== Outer octagon (fixed — the agreed reference design) =====
const O = {
  topL: [280, 90] as Pt,
  topR: [720, 90] as Pt,
  ne: [910, 220] as Pt,
  se: [910, 500] as Pt,
  botR: [720, 630] as Pt,
  botL: [280, 630] as Pt,
  sw: [90, 500] as Pt,
  nw: [90, 220] as Pt,
};

export const OCTAGON_POINTS: Pt[] = [
  O.topL,
  O.topR,
  O.ne,
  O.se,
  O.botR,
  O.botL,
  O.sw,
  O.nw,
];

export const PITCH = { x: 360, y: 290, w: 280, h: 140 };

const I = {
  tl: [340, 270] as Pt,
  tr: [660, 270] as Pt,
  br: [660, 450] as Pt,
  bl: [340, 450] as Pt,
};

export const INNER_POINTS: Pt[] = [I.tl, I.tr, I.br, I.bl];

/** Split parameters (0..1) — optimised for area */
interface SplitParams {
  // top edge: 0=topL … 1=topR  → 2 split points Zone1|2|3
  topA: number;
  topB: number;
  // bottom edge: 0=botR … 1=botL  → Zone6|7|8
  botA: number;
  botB: number;
  // right edge: 0=ne … 1=se → Zone4|5
  right: number;
  // left edge: 0=sw … 1=nw → Zone9|10
  left: number;
  // 4 diagonal corners: split ratio
  nw: number; // 0=nw … 1=topL
  ne: number; // 0=topR … 1=ne
  se: number; // 0=se … 1=botR
  sw: number; // 0=botL … 1=sw
}

const DEFAULT_SPLITS: SplitParams = {
  topA: 0.33,
  topB: 0.67,
  botA: 0.33,
  botB: 0.67,
  right: 0.5,
  left: 0.5,
  nw: 0.5,
  ne: 0.5,
  se: 0.5,
  sw: 0.5,
};

function buildQuads(p: SplitParams): { zone: Zone; quad: Pt[] }[] {
  const top1 = lerp(O.topL, O.topR, p.topA);
  const top2 = lerp(O.topL, O.topR, p.topB);
  const bot1 = lerp(O.botR, O.botL, p.botA); // from right to left
  const bot2 = lerp(O.botR, O.botL, p.botB);
  const rightMid = lerp(O.ne, O.se, p.right);
  const leftMid = lerp(O.sw, O.nw, p.left);

  const iTop1 = lerp(I.tl, I.tr, p.topA);
  const iTop2 = lerp(I.tl, I.tr, p.topB);
  const iBot1 = lerp(I.br, I.bl, p.botA);
  const iBot2 = lerp(I.br, I.bl, p.botB);
  const iRightMid = lerp(I.tr, I.br, p.right);
  const iLeftMid = lerp(I.bl, I.tl, p.left);

  const nwMid = lerp(O.nw, O.topL, p.nw);
  const neMid = lerp(O.topR, O.ne, p.ne);
  const seMid = lerp(O.se, O.botR, p.se);
  const swMid = lerp(O.botL, O.sw, p.sw);

  return [
    // Zone 1 — top-left + half of NW
    {
      zone: "Zone 1",
      quad: [nwMid, O.topL, top1, iTop1, I.tl],
    },
    // Zone 2 — top-mid
    {
      zone: "Zone 2",
      quad: [top1, top2, iTop2, iTop1],
    },
    // Zone 3 — top-right + half of NE
    {
      zone: "Zone 3",
      quad: [top2, O.topR, neMid, I.tr, iTop2],
    },
    // Zone 4 — right-upper + remaining half of NE
    {
      zone: "Zone 4",
      quad: [neMid, O.ne, rightMid, iRightMid, I.tr],
    },
    // Zone 5 — right-lower + half of SE
    {
      zone: "Zone 5",
      quad: [rightMid, O.se, seMid, I.br, iRightMid],
    },
    // Zone 6 — bottom-right + remaining half of SE
    {
      zone: "Zone 6",
      quad: [seMid, O.botR, bot1, iBot1, I.br],
    },
    // Zone 7 — bottom-mid
    {
      zone: "Zone 7",
      quad: [bot1, bot2, iBot2, iBot1],
    },
    // Zone 8 — bottom-left + half of SW
    {
      zone: "Zone 8",
      quad: [bot2, O.botL, swMid, I.bl, iBot2],
    },
    // Zone 9 — left-lower + remaining half of SW
    {
      zone: "Zone 9",
      quad: [swMid, O.sw, leftMid, iLeftMid, I.bl],
    },
    // Zone 10 — left-upper + remaining half of NW
    {
      zone: "Zone 10",
      quad: [leftMid, O.nw, nwMid, I.tl, iLeftMid],
    },
  ];
}

function zoneAreas(p: SplitParams): number[] {
  return buildQuads(p).map((z) => shoelace(z.quad));
}

function areaScore(p: SplitParams): number {
  const areas = zoneAreas(p);
  const avg = areas.reduce((s, a) => s + a, 0) / areas.length;
  // sum of squared deviations from the mean → the smaller, the more even
  return areas.reduce((s, a) => s + (a - avg) ** 2, 0);
}

/** Optimise the split parameters with a simple hill-climb (keeps the octagon topology). */
function optimizeSplits(): SplitParams {
  let best: SplitParams = { ...DEFAULT_SPLITS };
  let bestScore = areaScore(best);

  const keys = Object.keys(best) as (keyof SplitParams)[];
  const clamp = (v: number, lo: number, hi: number) =>
    Math.min(hi, Math.max(lo, v));

  // Multiple rounds, with a shrinking step
  for (const step of [0.08, 0.04, 0.02, 0.01, 0.005]) {
    let improved = true;
    while (improved) {
      improved = false;
      for (const key of keys) {
        for (const dir of [-1, 1]) {
          const next = { ...best };
          let v = next[key] + dir * step;

          // ordering constraint for the top/bottom splits
          if (key === "topA") v = clamp(v, 0.12, next.topB - 0.12);
          else if (key === "topB") v = clamp(v, next.topA + 0.12, 0.88);
          else if (key === "botA") v = clamp(v, 0.12, next.botB - 0.12);
          else if (key === "botB") v = clamp(v, next.botA + 0.12, 0.88);
          else v = clamp(v, 0.15, 0.85);

          next[key] = v;
          const score = areaScore(next);
          if (score < bestScore - 1e-6) {
            best = next;
            bestScore = score;
            improved = true;
          }
        }
      }
    }
  }

  return best;
}

export interface ZoneShape {
  zone: Zone;
  cx: number;
  cy: number;
  quad: Pt[];
  points: string;
  area: number;
}

const SPLITS = optimizeSplits();
const RAW_ZONES = buildQuads(SPLITS);

export const ZONES: ZoneShape[] = RAW_ZONES.map(({ zone, quad }) => {
  const [cx, cy] = centroid(quad);
  return {
    zone,
    cx,
    cy,
    quad,
    points: quad.map(fmt).join(" "),
    area: shoelace(quad),
  };
});

// Divider lines (from the optimised SPLITS)
const top1 = lerp(O.topL, O.topR, SPLITS.topA);
const top2 = lerp(O.topL, O.topR, SPLITS.topB);
const bot1 = lerp(O.botR, O.botL, SPLITS.botA);
const bot2 = lerp(O.botR, O.botL, SPLITS.botB);
const rightMid = lerp(O.ne, O.se, SPLITS.right);
const leftMid = lerp(O.sw, O.nw, SPLITS.left);
const iTop1 = lerp(I.tl, I.tr, SPLITS.topA);
const iTop2 = lerp(I.tl, I.tr, SPLITS.topB);
const iBot1 = lerp(I.br, I.bl, SPLITS.botA);
const iBot2 = lerp(I.br, I.bl, SPLITS.botB);
const iRightMid = lerp(I.tr, I.br, SPLITS.right);
const iLeftMid = lerp(I.bl, I.tl, SPLITS.left);
const nwMid = lerp(O.nw, O.topL, SPLITS.nw);
const neMid = lerp(O.topR, O.ne, SPLITS.ne);
const seMid = lerp(O.se, O.botR, SPLITS.se);
const swMid = lerp(O.botL, O.sw, SPLITS.sw);

export const ZONE_DIVIDERS: [Pt, Pt][] = [
  [nwMid, I.tl],
  [top1, iTop1],
  [top2, iTop2],
  [neMid, I.tr],
  [rightMid, iRightMid],
  [seMid, I.br],
  [bot1, iBot1],
  [bot2, iBot2],
  [swMid, I.bl],
  [leftMid, iLeftMid],
];

// ===================== 40 CAMERA =====================
const pad = (n: number) => String(n).padStart(3, "0");

// Zone order closed around the stands' circle: top(1,2,3) right(4,5) bottom(6,7,8) left(9,10)
const ZONE_ORDER: Zone[] = [
  "Zone 1",
  "Zone 2",
  "Zone 3",
  "Zone 4",
  "Zone 5",
  "Zone 6",
  "Zone 7",
  "Zone 8",
  "Zone 9",
  "Zone 10",
];

export const CAMERAS: CameraMeta[] = [];

ZONES.forEach((z, zi) => {
  const [cx, cy] = [z.cx, z.cy];
  const spread = 26;
  const spots: Pt[] = [
    [cx - spread, cy - spread],
    [cx + spread, cy - spread],
    [cx - spread, cy + spread],
    [cx + spread, cy + spread],
  ];

  spots.forEach((raw, oi) => {
    const [rawX, rawY] = lerp(raw, [cx, cy], 0.12);
    // Scale camera coordinates down by 0.82 toward the centre [500, 360] so they fit inside the deeply sunken bowl
    const x = 500 + (rawX - 500) * 0.82;
    const y = 360 + (rawY - 360) * 0.82;

    // The outermost cameras (oi 0 or 3) also scan 1 adjacent zone to demonstrate multi-zone
    const primary = z.zone;
    const adjacent = ZONE_ORDER[(zi + 1) % ZONE_ORDER.length];
    const zones: Zone[] =
      oi === 0 || oi === 3 ? [primary, adjacent] : [primary];

    CAMERAS.push({
      id: `cam-${pad(zi * 4 + oi + 1)}`,
      name: `cam-${pad(zi * 4 + oi + 1)}`,
      zones,
      x,
      y,
    });
  });
});

export const cameraById = (id: string): CameraMeta | undefined =>
  CAMERAS.find((c) => c.id === id);
