import type { CameraMeta, Zone } from "../types";

// ===================== HÌNH HỌC KHÁN ĐÀI =====================
// Hai bát giác ĐỒNG DẠNG (cùng tâm, cùng hướng, chỉ khác bán kính).
// 10 khu = 10 lát hình thang cắt từ vành đai, dùng CHUNG đỉnh → khít tuyệt đối.
const CX = 500;
const CY = 360;
const NUM_ZONES = 10;
const START_ANGLE = -Math.PI / 2; // Zone 1 bắt đầu từ đỉnh trên, đi theo chiều kim đồng hồ (SVG)

// Bán kính đỉnh (circumradius). RY < RX để ôm pitch chữ nhật nằm ngang.
const OUTER_RX = 400;
const OUTER_RY = 300;
const INNER_RX = 218;
const INNER_RY = (INNER_RX * OUTER_RY) / OUTER_RX; // giữ tỉ lệ → đồng dạng

export const PITCH = { x: 350, y: 285, w: 300, h: 150 };

function octagonVertices(rx: number, ry: number): [number, number][] {
  const pts: [number, number][] = [];
  for (let k = 0; k < 8; k++) {
    const a = Math.PI / 8 + (k * Math.PI) / 4; // 22.5° + 45k → cạnh trên/dưới nằm ngang
    pts.push([CX + rx * Math.cos(a), CY + ry * Math.sin(a)]);
  }
  return pts;
}

export const OCTAGON_POINTS = octagonVertices(OUTER_RX, OUTER_RY);
export const INNER_POINTS = octagonVertices(INNER_RX, INNER_RY);

/** Giao điểm tia từ tâm theo góc `angle` với đa giác lồi. */
function rayHit(
  verts: [number, number][],
  angle: number
): [number, number] {
  const dx = Math.cos(angle);
  const dy = Math.sin(angle);
  let bestT = Infinity;
  let best: [number, number] = [CX, CY];

  for (let i = 0; i < verts.length; i++) {
    const [x1, y1] = verts[i];
    const [x2, y2] = verts[(i + 1) % verts.length];
    const ex = x2 - x1;
    const ey = y2 - y1;
    const det = dx * -ey - dy * -ex; // dx*(-ey) - dy*(-ex)
    if (Math.abs(det) < 1e-9) continue;

    const t = ((x1 - CX) * -ey - (y1 - CY) * -ex) / det;
    const u = (dx * (y1 - CY) - dy * (x1 - CX)) / det;
    if (t > 1e-9 && u >= -1e-6 && u <= 1 + 1e-6 && t < bestT) {
      bestT = t;
      best = [CX + t * dx, CY + t * dy];
    }
  }
  return best;
}

function shoelace(pts: [number, number][]): number {
  let a = 0;
  for (let i = 0; i < pts.length; i++) {
    const [x1, y1] = pts[i];
    const [x2, y2] = pts[(i + 1) % pts.length];
    a += x1 * y2 - x2 * y1;
  }
  return Math.abs(a) / 2;
}

/** Diện tích vành đai từ góc a0 → a1 (chia nhỏ để tính chính xác). */
function ringArea(a0: number, a1: number, steps = 80): number {
  let area = 0;
  const span = a1 - a0;
  for (let i = 0; i < steps; i++) {
    const t0 = a0 + (span * i) / steps;
    const t1 = a0 + (span * (i + 1)) / steps;
    const o0 = rayHit(OCTAGON_POINTS, t0);
    const o1 = rayHit(OCTAGON_POINTS, t1);
    const i0 = rayHit(INNER_POINTS, t0);
    const i1 = rayHit(INNER_POINTS, t1);
    area += shoelace([o0, o1, i1, i0]);
  }
  return area;
}

/** 11 góc (10 ranh giới + khép vòng) sao cho 10 lát có diện tích gần bằng nhau. */
function equalAreaAngles(): number[] {
  const end = START_ANGLE + Math.PI * 2;
  const total = ringArea(START_ANGLE, end, 400);
  const angles = [START_ANGLE];

  for (let k = 1; k < NUM_ZONES; k++) {
    const target = (k / NUM_ZONES) * total;
    let lo = START_ANGLE;
    let hi = end;
    for (let it = 0; it < 48; it++) {
      const mid = (lo + hi) / 2;
      if (ringArea(START_ANGLE, mid, 200) < target) lo = mid;
      else hi = mid;
    }
    angles.push((lo + hi) / 2);
  }
  angles.push(end);
  return angles;
}

function fmt(p: [number, number]): string {
  return `${p[0].toFixed(3)},${p[1].toFixed(3)}`;
}

function lerp(
  a: [number, number],
  b: [number, number],
  t: number
): [number, number] {
  return [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t];
}

export interface ZoneShape {
  zone: Zone;
  cx: number;
  cy: number;
  quad: [number, number][]; // o0, o1, i1, i0
  points: string;
}

function buildZones(): ZoneShape[] {
  const angles = equalAreaAngles();
  const outer = angles.map((a) => rayHit(OCTAGON_POINTS, a));
  const inner = angles.map((a) => rayHit(INNER_POINTS, a));
  // điểm cuối = điểm đầu (cùng tia) để khép vòng khít
  outer[NUM_ZONES] = outer[0];
  inner[NUM_ZONES] = inner[0];

  const zones: ZoneShape[] = [];
  for (let i = 0; i < NUM_ZONES; i++) {
    const o0 = outer[i];
    const o1 = outer[i + 1];
    const i1 = inner[i + 1];
    const i0 = inner[i];
    const quad: [number, number][] = [o0, o1, i1, i0];
    const cx = (o0[0] + o1[0] + i1[0] + i0[0]) / 4;
    const cy = (o0[1] + o1[1] + i1[1] + i0[1]) / 4;
    zones.push({
      zone: `Zone ${i + 1}` as Zone,
      cx,
      cy,
      quad,
      points: quad.map(fmt).join(" "),
    });
  }
  return zones;
}

export const ZONES: ZoneShape[] = buildZones();

export const RADIAL_EDGES: [[number, number], [number, number]][] = ZONES.map(
  (z) => [z.quad[0], z.quad[3]]
);

// ===================== 40 CAMERA =====================
// 4 camera / khu, nội suy bilinear bên trong hình thang (không dùng bbox).
const pad = (n: number) => String(n).padStart(3, "0");

export const CAMERAS: CameraMeta[] = [];

ZONES.forEach((z, zi) => {
  const [o0, o1, i1, i0] = z.quad;
  const uv: [number, number][] = [
    [0.32, 0.28],
    [0.68, 0.28],
    [0.32, 0.72],
    [0.68, 0.72],
  ];
  uv.forEach(([u, v], oi) => {
    const alongOuter = lerp(o0, o1, u);
    const alongInner = lerp(i0, i1, u);
    const [x, y] = lerp(alongOuter, alongInner, v);
    const num = zi * 4 + oi + 1;
    CAMERAS.push({
      id: `cam-${pad(num)}`,
      name: `cam-${pad(num)}`,
      zone: z.zone,
      x,
      y,
    });
  });
});

export const ZONE_NAMES: Zone[] = ZONES.map((z) => z.zone);

export const cameraById = (id: string): CameraMeta | undefined =>
  CAMERAS.find((c) => c.id === id);
