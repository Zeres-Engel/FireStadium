import { useState } from "react";
import type { ReactNode } from "react";
import type { Zone, CameraAlert } from "../types";
import {
  INNER_POINTS,
  OCTAGON_POINTS,
  PITCH,
  ZONE_DIVIDERS,
  ZONES,
} from "../data/cameraPositions";

const toPts = (arr: [number, number][]): string =>
  arr.map((p) => `${p[0]},${p[1]}`).join(" ");

/** Tạo path bát giác bo góc mượt (rounded octagon) */
function roundedPath(pts: [number, number][], r: number): string {
  const n = pts.length;
  if (n < 3) return toPts(pts);
  const seg = (a: [number, number], b: [number, number]) =>
    Math.hypot(b[0] - a[0], b[1] - a[1]);
  let d = "";
  for (let i = 0; i < n; i++) {
    const A = pts[i];
    const B = pts[(i + 1) % n];
    const C = pts[(i + 2) % n];
    const t1 = Math.min(r / seg(A, B), 0.5);
    const t2 = Math.min(r / seg(B, C), 0.5);
    const p0 = [A[0] + (B[0] - A[0]) * t1, A[1] + (B[1] - A[1]) * t1];
    const p2 = [B[0] + (C[0] - B[0]) * t2, B[1] + (C[1] - B[1]) * t2];
    if (i === 0) d += `M ${p0[0].toFixed(1)},${p0[1].toFixed(1)}`;
    else d += ` L ${p0[0].toFixed(1)},${p0[1].toFixed(1)}`;
    d += ` Q ${B[0].toFixed(1)},${B[1].toFixed(1)} ${p2[0].toFixed(1)},${p2[1].toFixed(1)}`;
  }
  return d + " Z";
}

interface Props {
  alertZones: Set<Zone>;
  zoneAlerts?: Record<Zone, CameraAlert[]>;
  children?: ReactNode;
  selectedZone?: Zone | null;
  onZoneSelect?: (zone: Zone) => void;
  is2D?: boolean;
  onDrumClick?: () => void;
}

/** Nhãn phụ kiểu Trống Đồng cho các zone */
const ZONE_SUBTITLES: Record<Zone, string> = {
  "Zone 1": "",
  "Zone 2": "",
  "Zone 3": "",
  "Zone 4": "Mặt trời tỏa sáng",
  "Zone 5": "Vòng chim Lạc",
  "Zone 6": "Hoa văn hình học",
  "Zone 7": "Mặt trời tỏa sáng",
  "Zone 8": "",
  "Zone 9": "Vòng chim Lạc",
  "Zone 10": "Mặt trời tỏa sáng",
};

export default function StadiumLayout({
  alertZones,
  zoneAlerts = {} as Record<Zone, CameraAlert[]>,
  children,
  selectedZone,
  onZoneSelect,
  is2D = false,
  onDrumClick,
}: Props) {
  const centerX = 500;
  const centerY = 360;

  // Zone đang được trỏ chuột (hover) — hiển thị tooltip tên zone
  const [hoverZone, setHoverZone] = useState<Zone | null>(null);

  // ===== THÔNG SỐ TRỐNG ĐỒNG ĐÔNG SƠN (hình dáng 5 tầng cổ trống) =====
  // Mô phỏng dáng trống cổ: miệng → cổ thắt nhẹ → tang phình bầu → eo thon → chân loe
  const DRUM = { cx: 500, cy: 360, segs: 36 };
  const RINGS = [
    // [y, rx, ry] — từ miệng (trên) xuống chân (dưới)
    // Tọa độ rx, ry được hiệu chỉnh toán học theo tỉ lệ phối cảnh (perspective) 
    // để bù trừ độ phóng đại góc nghiêng 3D, giúp trống thon gọn, thẳng dáng, không lồi cánh ở hai hông.
    { y: 330, rx: 460, ry: 320 }, // 0: Miệng trống (Top Hoop)
    { y: 362, rx: 440, ry: 306 }, // 1: Cổ trống (Neck) — thắt nhẹ, bù phối cảnh
    { y: 412, rx: 430, ry: 298 }, // 2: Tang trống (Chest) — phình bầu nhẹ, bù phối cảnh
    { y: 486, rx: 394, ry: 274 }, // 3: Eo trống (Waist) — thon gọn, bù phối cảnh
    { y: 548, rx: 385, ry: 268 }, // 4: Chân trống (Base) — chân đế loe thẳng đứng, bù phối cảnh
  ];
  const ringPoints = RINGS.map((r) =>
    Array.from({ length: DRUM.segs + 1 }, (_, i) => {
      const ang = (i / DRUM.segs) * Math.PI; // nửa mặt trước
      return {
        x: DRUM.cx + r.rx * Math.cos(ang),
        y: r.y + r.ry * Math.sin(ang),
        sug: r.y, // vẻ họa tiết dựa theo độ cao
      };
    })
  );
  // Dựng các dải hông nối giữa hai vành kế tiếp (5 tầng → 4 dải bên)
  const drumBands = RINGS.slice(0, -1).map((_, i) => {
    const topRing = ringPoints[i];
    const botRing = ringPoints[i + 1];
    return [
      ...topRing.map((p) => `${p.x.toFixed(1)},${p.y.toFixed(1)}`),
      ...botRing.map((p) => `${p.x.toFixed(1)},${p.y.toFixed(1)}`).reverse(),
    ].join(" ");
  });

  // Vành miệng trống ở trên cao (Z = 40px)
  const outerHoop = { rx: 442, ry: 308 };
  const innerHoop = { rx: 406, ry: 282 };

  // ===== SCALE KHÁN ĐÀI NHỎ LẠI ĐỂ LỌT SÂU HẲN VÀO LÒNG TRỐNG =====
  // Nhân hệ số 0.82 để tạo khoảng hở làm vách dốc sâu hoắm xuống dưới
  const scaleRatio = 0.82;
  const scalePt = (pt: [number, number]): [number, number] => [
    centerX + (pt[0] - centerX) * scaleRatio,
    centerY + (pt[1] - centerY) * scaleRatio,
  ];

  const SCALED_OCTAGON_POINTS = OCTAGON_POINTS.map(scalePt);
  const SCALED_INNER_POINTS = INNER_POINTS.map(scalePt);
  const SCALED_PITCH = {
    x: centerX + (PITCH.x - centerX) * scaleRatio,
    y: centerY + (PITCH.y - centerY) * scaleRatio,
    w: PITCH.w * scaleRatio,
    h: PITCH.h * scaleRatio,
  };

  // Tạo path bát giác bo góc mượt của khán đài sâu
  const clipOctPath = roundedPath(SCALED_OCTAGON_POINTS, 28);

  // Tạo vách dốc giếng sâu (Sloped inner walls) từ đường tròn miệng trống (Z=40px) xuống bát giác khán đài (Z=-80px)
  const slopedWallPolygons = SCALED_OCTAGON_POINTS.map((octPt, i) => {
    const nextIdx = (i + 1) % SCALED_OCTAGON_POINTS.length;
    const octPtNext = SCALED_OCTAGON_POINTS[nextIdx];

    const getCirclePt = (pt: [number, number]) => {
      const dx = pt[0] - DRUM.cx;
      const dy = pt[1] - RINGS[0].y;
      const ang = Math.atan2(dy, dx);
      return [
        DRUM.cx + innerHoop.rx * Math.cos(ang),
        RINGS[0].y + innerHoop.ry * Math.sin(ang),
      ] as [number, number];
    };

    const circPt1 = getCirclePt(octPt);
    const circPt2 = getCirclePt(octPtNext);

    return [circPt1, circPt2, octPtNext, octPt] as [number, number][];
  });

  // Tạo các nét ngôi sao mặt trời 12 cánh quanh tâm sân đấu dốc
  const sunRays = Array.from({ length: 12 }).map((_, i) => {
    const angle = (i * 30 * Math.PI) / 180;
    const x1 = SCALED_PITCH.x + SCALED_PITCH.w / 2 + Math.cos(angle) * 26;
    const y1 = SCALED_PITCH.y + SCALED_PITCH.h / 2 + Math.sin(angle) * 26;
    const x2 = SCALED_PITCH.x + SCALED_PITCH.w / 2 + Math.cos(angle) * 46;
    const y2 = SCALED_PITCH.y + SCALED_PITCH.h / 2 + Math.sin(angle) * 46;
    return { x1, y1, x2, y2 };
  });

  // Tia lửa bay vút lên từ dưới lòng chảo cực sâu
  const sparks = Array.from({ length: 8 }).map((_, i) => {
    const a = (i / 8) * Math.PI * 2;
    return { dx: Math.cos(a) * 20, dy: Math.sin(a) * 16 - 60, ra: i };
  });

  // 4 quai xách kép (twisted rope handles) bằng đồng nối từ tang xuống eo trống
  // Vị trí ở sườn trái và phải (góc góc của tang phình bầu)
  const HANDLE_SPECS = [
    { x: 102, y: 426, dir: -1 }, // sát sườn trái (hiệu chỉnh theo tang trống mới)
    { x: 898, y: 426, dir: 1 },  // sát sườn phải (hiệu chỉnh theo tang trống mới)
  ];
  const handles = HANDLE_SPECS.map((h, hi) => {
    // Mỗi móc quai gồm 2 sợi xoắn song song
    return {
      id: hi,
      x: h.x,
      y: h.y,
      dir: h.dir,
      topY: h.y - 26,
      botY: h.y + 30,
      offsetX: h.dir * 14,
    };
  });

  return (
    <svg
      viewBox="0 0 1000 900"
      className="stadium-svg"
      preserveAspectRatio="xMidYMid meet"
      shapeRendering="geometricPrecision"
    >
      <defs>
        {/* Gradient bóng kim loại đồng cổ cho các dải hông của thân trống */}
        <linearGradient id="drumSideGrad" x1="0" y1="0" x2="1" y2="0">
          <stop offset="0%" stopColor="#0c0806" />
          <stop offset="22%" stopColor="#3d2c1d" />
          <stop offset="50%" stopColor="#6b4e31" />
          <stop offset="78%" stopColor="#3d2c1d" />
          <stop offset="100%" stopColor="#0c0806" />
        </linearGradient>

        {/* Phân vùng sáng tối cho tang phình bầu (chest highlight) */}
        <linearGradient id="chestShade" x1="0" y1="0" x2="1" y2="0">
          <stop offset="0%" stopColor="#5e462e" />
          <stop offset="50%" stopColor="#8a6a35" />
          <stop offset="100%" stopColor="#5e462e" />
        </linearGradient>

        {/* Gradient của vách lòng giếng sâu (tối dần từ miệng đi lún sâu xuống lòng) */}
        <linearGradient id="slopeGrad" x1="0" y1="0" x2="0" y2="1">
          <stop offset="0%" stopColor="#4a341f" />
          <stop offset="30%" stopColor="#26190d" />
          <stop offset="100%" stopColor="#050302" />
        </linearGradient>

        {/* Lớp phủ shadow tối đen cho lòng giếng chìm sâu */}
        <radialGradient id="innerShadowGlow" cx="50%" cy="50%" r="50%">
          <stop offset="0%" stopColor="rgba(0,0,0,0)" />
          <stop offset="65%" stopColor="rgba(0,0,0,0.65)" />
          <stop offset="100%" stopColor="rgba(0,0,0,0.92)" />
        </radialGradient>

        {/* Mat na bong do chieu sau (Deep Well Ambient Occlusion) - toi dam tu mep khan dai vao den Pitch */}
        <radialGradient id="deepWellShadow" cx="50%" cy="50%" r="50%" fx="50%" fy="35%">
          <stop offset="0%" stopColor="rgba(8,5,2,0)" />
          <stop offset="45%" stopColor="rgba(8,5,2,0.42)" />
          <stop offset="72%" stopColor="rgba(4,3,1,0.72)" />
          <stop offset="100%" stopColor="rgba(0,0,0,0.96)" />
        </radialGradient>

        {/* Bat hinh chieu sau (Chasm Slope Shadow) - toi dan ve phia Pitch de tao cam giac khan dai doc xuong */}
        <radialGradient id="chasmSlopeShadow" cx="50%" cy="50%" r="50%" fx="50%" fy="42%">
          <stop offset="0%" stopColor="rgba(5,3,1,0.95)" />
          <stop offset="35%" stopColor="rgba(8,5,2,0.88)" />
          <stop offset="55%" stopColor="rgba(16,10,5,0.6)" />
          <stop offset="78%" stopColor="rgba(24,16,9,0.22)" />
          <stop offset="100%" stopColor="rgba(30,20,12,0)" />
        </radialGradient>

        {/* Gradient phan chieu kim loai cho vanh mieng trong - sang mep tren, toi mep duoi */}
        <linearGradient id="rimMetal" x1="0" y1="0" x2="0" y2="1">
          <stop offset="0%" stopColor="#c9a14d" />
          <stop offset="45%" stopColor="#8a6a35" />
          <stop offset="78%" stopColor="#4a2e15" />
          <stop offset="100%" stopColor="#1c0f07" />
        </linearGradient>

        {/* Tuong phan cho tung cap bac ghe ngoi - sang mep ngoai giam dan ve trong */}
        <radialGradient id="tierTread" cx="50%" cy="30%" r="75%">
          <stop offset="0%" stopColor="#6b4e31" />
          <stop offset="55%" stopColor="#3a2a18" />
          <stop offset="100%" stopColor="#191007" />
        </radialGradient>

        <linearGradient id="pitchGrad" x1="0" y1="0" x2="1" y2="1">
          <stop offset="0%" stopColor="#38491f" />
          <stop offset="100%" stopColor="#222f12" />
        </linearGradient>

        <radialGradient id="bronzeGlow" cx="50%" cy="50%" r="50%">
          <stop offset="0%" stopColor="rgba(233,196,106,0.18)" />
          <stop offset="100%" stopColor="rgba(233,196,106,0)" />
        </radialGradient>

        <radialGradient id="drumGlow" cx="50%" cy="50%" r="60%">
          <stop offset="0%" stopColor="rgba(233,196,106,0.30)" />
          <stop offset="70%" stopColor="rgba(233,196,106,0.05)" />
          <stop offset="100%" stopColor="rgba(233,196,106,0)" />
        </radialGradient>

        {/* Gradient kim loại cho quai xách trống đồng */}
        <linearGradient id="handleGrad" x1="0" y1="0" x2="1" y2="1">
          <stop offset="0%" stopColor="#8a6a35" />
          <stop offset="45%" stopColor="#c9a14d" />
          <stop offset="100%" stopColor="#6b4e31" />
        </linearGradient>

        {/* Clip khán đài bát giác thu nhỏ */}
        <clipPath id="octClipR">
          <path d={clipOctPath} />
        </clipPath>

        {/* Clip miệng trống - cắt gọn vách lòng chảo & bậc thang bên trong vành miệng trống */}
        <clipPath id="mouthInnerClip">
          <ellipse
            cx={DRUM.cx}
            cy={RINGS[0].y}
            rx={innerHoop.rx}
            ry={innerHoop.ry}
          />
        </clipPath>

        {/* Clip cho từng zone khán đài để vẽ bậc thang cách đều riêng cho từng vùng */}
        {ZONES.map(({ zone, points }) => {
          const scaledPoints = points
            .split(" ")
            .map((p) => {
              const [x, y] = p.split(",").map(Number);
              const sp = scalePt([x, y]);
              return `${sp[0].toFixed(1)},${sp[1].toFixed(1)}`;
            })
            .join(" ");
          return (
            <clipPath key={`clip-zone-${zone}`} id={`clip-zone-${zone}`}>
              <polygon points={scaledPoints} />
            </clipPath>
          );
        })}

        {/* Gradients cho Ngọn Lửa bập bùng */}
        <linearGradient id="fireGrad" x1="0" y1="1" x2="0" y2="0">
          <stop offset="0%" stopColor="#d64541" stopOpacity="0.95" />
          <stop offset="50%" stopColor="#e07b39" stopOpacity="0.85" />
          <stop offset="100%" stopColor="#e9c46a" stopOpacity="0" />
        </linearGradient>
        <radialGradient id="fireGlow" cx="50%" cy="50%" r="50%">
          <stop offset="0%" stopColor="rgba(230,123,57,0.58)" />
          <stop offset="100%" stopColor="rgba(230,123,57,0)" />
        </radialGradient>
        <radialGradient id="emberGlow" cx="50%" cy="50%" r="50%">
          <stop offset="0%" stopColor="rgba(214,69,65,0.6)" />
          <stop offset="60%" stopColor="rgba(194,52,40,0.25)" />
          <stop offset="100%" stopColor="rgba(194,52,40,0)" />
        </radialGradient>

        {/* Gradients cho Khói cuộn */}
        <radialGradient id="smokeGrad" cx="50%" cy="50%" r="50%">
          <stop offset="0%" stopColor="#a5a29e" stopOpacity="0.82" />
          <stop offset="55%" stopColor="#73706b" stopOpacity="0.58" />
          <stop offset="100%" stopColor="#44413e" stopOpacity="0" />
        </radialGradient>

        {/* Drop-shadow cho Pitch - tao hieu ung ho dat sau nguoi so voi lop khan dai */}
        <filter id="pitchDropShadow" x="-20%" y="-30%" width="140%" height="160%">
          <feDropShadow
            dx="0"
            dy="10"
            stdDeviation="12"
            floodColor="rgba(0,0,0,0.85)"
            floodOpacity="1"
          />
        </filter>

        {/* Drop-shadow nhe cho xe cuu hoa noI bat sau trong long toi */}
        <filter id="unitGlowDrop" x="-60%" y="-60%" width="220%" height="220%">
          <feDropShadow
            dx="0"
            dy="4"
            stdDeviation="5"
            floodColor="rgba(233,196,106,0.55)"
            floodOpacity="0.8"
          />
        </filter>
      </defs>

      {/* ============================================================
          LAYER A: THÂN TRỐNG ĐỒNG 5 TẦNG (miệng → cổ → tang bầu → eo → chân)
          ============================================================ */}
      {/* ============================================================
          NHÓM LIÊN KẾT 3D TOÀN BỘ CƠ THỂ TRỐNG (Mouth, Body, Stands, Pitch)
          Để chung một transform duy nhất ở cấp cha để tránh tuyệt đối việc lệch vị trí
          ============================================================ */}
      <g style={{ transform: `translateZ(-60px)`, transformOrigin: "50% 40%", transformBox: "view-box" }} className="drum-3d-structure">
        {/* Vùng click đổi chế độ 2D/3D — phủ lên thân trống, trong suốt */}
        {onDrumClick && (
          <g
            style={{ pointerEvents: "all", cursor: "pointer" }}
            onClick={onDrumClick}
            className="drum-mode-hit"
          >
            <path
              d={`M ${DRUM.cx - RINGS[0].rx - 10},${RINGS[0].y} A ${RINGS[0].rx + 10},${RINGS[0].ry + 10} 0 0,1 ${DRUM.cx + RINGS[0].rx + 10},${RINGS[0].y} L ${DRUM.cx + RINGS[4].rx},${RINGS[4].y + RINGS[4].ry} A ${RINGS[4].rx},${RINGS[4].ry} 0 0,1 ${DRUM.cx - RINGS[4].rx},${RINGS[4].y + RINGS[4].ry} Z`}
              fill="rgba(0,0,0,0)"
            />
            <title>{is2D ? "Click để quay lại chế độ 3D" : "Click để xoay trống về mặt 2D"}</title>
          </g>
        )}
        <g className="drum-3d-body">
        {/* Bóng đổ lớn dưới chân trống - chỉ vẽ nửa dưới (bottom half) để tránh bóng loang ngược lên eo */}
        <path
          d={`M ${DRUM.cx - RINGS[4].rx},${RINGS[4].y + 20} A ${RINGS[4].rx},${RINGS[4].ry - 6} 0 0,1 ${DRUM.cx + RINGS[4].rx},${RINGS[4].y + 20} Z`}
          fill="rgba(0,0,0,0.72)"
          filter="blur(20px)"
        />

        {/* Vành chân đế loe dưới cùng - chỉ vẽ nửa dưới để triệt tiêu tai lòi ở hông */}
        <path
          d={`M ${DRUM.cx - RINGS[4].rx},${RINGS[4].y} A ${RINGS[4].rx},${RINGS[4].ry} 0 0,1 ${DRUM.cx + RINGS[4].rx},${RINGS[4].y} Z`}
          fill="#0e0a07"
          stroke="#7a5b34"
          strokeWidth={3}
        />

        {/* Dựng các dải hông cong tạo hình trống cổ (4 dải nối 5 tầng) */}
        {drumBands.map((band, i) => {
          const bandFill =
            i === 0
              ? "url(#drumSideGrad)"
              : i === 1
                ? "url(#chestShade)"
                : i === 2
                  ? "url(#drumSideGrad)"
                  : "url(#chestShade)";
          return (
            <polygon
              key={`band-${i}`}
              points={band}
              fill={bandFill}
              stroke="#170f09"
              strokeWidth={1}
            />
          );
        })}

        {/* Đường phân cách các tầng & hoa văn vòng quanh thân trống */}
        {RINGS.slice(1).map((_r, i) => {
          const pts = ringPoints[i + 1]
            .map((p) => `${p.x.toFixed(1)},${p.y.toFixed(1)}`)
            .join(" ");
          return (
            <polyline
              key={`tier-${i}`}
              points={pts}
              fill="none"
              stroke="#4a3520"
              strokeWidth={1.4}
              opacity={0.8}
            />
          );
        })}

        {/* Hoa văn răng cưa Đông Sơn chạy vòng quanh eo trống (tầng 2-3) */}
        <g fill="none" stroke="#5c3f25" opacity={0.5}>
          {[0, 1, 2, 3].map((t) => {
            const a = ringPoints[2];
            const b = ringPoints[3];
            const pts = a
              .map((p, idx) => {
                const bb = b[idx];
                const f = 0.3 + t * 0.18;
                return `${(p.x + (bb.x - p.x) * f).toFixed(1)},${(p.y + (bb.y - p.y) * f).toFixed(1)}`;
              })
              .join(" ");
            return (
              <polyline
                key={`zigzag-${t}`}
                points={pts}
                strokeWidth={1}
                strokeDasharray="5 4"
                opacity={0.6}
              />
            );
          })}
        </g>

        {/* 4 quai xách kép (twisted rope handles) */}
        {handles.map((h) => {
          const off = h.offsetX;
          return (
            <g key={`handle-${h.id}`} stroke="url(#handleGrad)" fill="none">
              <path
                d={`M ${h.x - off},${h.topY} C ${h.x - off + h.dir * 10},${h.y - 8} ${h.x + off * 0.2},${h.y - 4} ${h.x + off * 0.5},${h.y + 24} C ${h.x + off * 0.5},${h.y + 26} ${h.x - off * 0.5},${h.y + 26} ${h.x - off * 0.5},${h.y + 24} C ${h.x - off * 0.5},${h.y - 4} ${h.x - off - h.dir * 6},${h.y - 8} ${h.x + off},${h.topY} Z`}
                strokeWidth={4}
                strokeLinecap="round"
                fill="none"
              />
              <path
                d={`M ${h.x - off + h.dir * 6},${h.topY + 8} C ${h.x - off + h.dir * 12},${h.y - 2} ${h.x - off * 0.6},${h.y + 2} ${h.x - off * 0.6},${h.y + 22} M ${h.x + off * 0.6},${h.y + 22} C ${h.x + off * 0.6},${h.y + 24} ${h.x - off * 0.6},${h.y + 24} ${h.x - off * 0.6},${h.y + 22} M ${h.x + off * 0.6},${h.y + 22} C ${h.x + off - h.dir * 12},${h.y - 2} ${h.x - off - h.dir * 6},${h.y - 8} ${h.x + off},${h.topY + 6}`}
                strokeWidth={1.5}
                strokeDasharray="4 3"
                opacity={0.85}
                fill="none"
              />
              <circle cx={h.x - off} cy={h.topY} r={4} fill="#8a6a35" stroke="#4a3520" strokeWidth={1} />
              <circle cx={h.x + off} cy={h.topY} r={4} fill="#8a6a35" stroke="#4a3520" strokeWidth={1} />
              <circle cx={h.x} cy={h.y + 26} r={4} fill="#8a6a35" stroke="#4a3520" strokeWidth={1} />
            </g>
          );
        })}
      </g>

      {/* ============================================================
          LAYER C: VÁCH GIẾNG SÂU + KHÁN ĐÀI BẬC THANG (stepped tiers)
          ============================================================ */}
      <g className="drum-inner-slope" clipPath="url(#mouthInnerClip)">
        {/* Dải vách dốc nghiêng nối từ miệng xuống đáy lòng chảo */}
        {slopedWallPolygons.map((pts, i) => {
          const wallShades = [
            "rgba(40, 27, 16, 0.97)", // top
            "rgba(56, 39, 23, 0.97)",  // top-right
            "rgba(66, 45, 27, 0.97)",  // right
            "rgba(56, 39, 23, 0.97)",  // bottom-right
            "rgba(38, 25, 15, 0.97)",  // bottom
            "rgba(26, 17, 10, 0.97)",  // bottom-left
            "rgba(20, 13, 8, 0.97)",   // left
            "rgba(26, 17, 10, 0.97)",  // top-left
          ];

          return (
            <g key={`slope-${i}`}>
              <polygon
                points={toPts(pts)}
                fill={wallShades[i]}
                stroke="#140c06"
                strokeWidth={1}
              />
              {/* Lop bong toi gradient phu len de giam dan xuong day gieng */}
              <polygon
                points={toPts(pts)}
                fill="url(#slopeGrad)"
                opacity={0.55}
              />
            </g>
          );
        })}

        {/* Hệ thống bậc thang khán đài đồng tâm giật cấp sâu xuống đáy giếng */}
        {[0, 1, 2, 3, 4].map((tier) => {
          const f = (tier + 1) / 6; // 0.166 → 0.833
          const nextF = (tier + 2) / 6;
          const rx = innerHoop.rx - (innerHoop.rx - 340) * f;
          const ry = innerHoop.ry - (innerHoop.ry - 240) * f;
          const rNext = innerHoop.rx - (innerHoop.rx - 340) * nextF;
          const rnY = innerHoop.ry - (innerHoop.ry - 240) * nextF;
          // Tâm y tịnh tiến dần từ miệng trống (RINGS[0].y) xuống tâm khán đài (centerY) theo độ sâu
          const cyTread = RINGS[0].y + (centerY - RINGS[0].y) * f;
          const cyRiser = RINGS[0].y + (centerY - RINGS[0].y) * nextF + 5;
          // Giảm dần độ sáng theo độ sâu của bậc (ambient occlusion)
          const depthFade = 1 - (tier + 1) * 0.13;
          // Màu mặt ngồi: càng sâu càng tối gấp nhiều lần
          const treadColors = [
            "#493322",
            "#3a2819",
            "#2c1d11",
            "#1f140b",
            "#150d07",
          ];
          // Vành bậc phía dưới (mặt ngồi của bậc) — hơi lệch xuống Y tạo độ dày
          return (
            <g key={`tier-${tier}`}>
              {/* bóng đổ mà mặt bậc tung lên cho vách bập dưới */}
              <polygon
                points={[
                  [DRUM.cx - rx, cyRiser],
                  [DRUM.cx + rx, cyRiser],
                  [DRUM.cx + rNext, cyRiser + 8],
                  [DRUM.cx - rNext, cyRiser + 8],
                ]
                  .map((pt) => pt.map((n) => n.toFixed(1)).join(","))
                  .join(" ")}
                fill="rgba(0,0,0,0.55)"
                opacity={0.8 * depthFade}
              />
              {/* mặt ngồi của bậc thang (sáng hơn một chút ở mép ngoài, chìm tối dần vào trong) */}
              <ellipse
                cx={DRUM.cx}
                cy={cyTread}
                rx={rx}
                ry={ry}
                fill={treadColors[tier]}
                stroke="#5a3d22"
                strokeWidth={1.4}
                opacity={Math.max(0.45, depthFade)}
              />
              {/* lớp overlay gradient làm mờ dần khuất tối về phía trong lòng */}
              <ellipse
                cx={DRUM.cx}
                cy={cyTread}
                rx={rx}
                ry={ry}
                fill="url(#tierTread)"
                opacity={0.5 * depthFade}
                pointerEvents="none"
              />
              {/* Vẽ thêm các hàng ghế ngồi phụ (seating rows) trên mặt bậc thang để tạo hiệu ứng cầu thang khán đài thực tế */}
              {[1, 2].map((rowIdx) => {
                const rf = rowIdx / 3;
                const rowRx = rx - (rx - rNext) * rf;
                const rowRy = ry - (ry - rnY) * rf;
                const rowCy = cyTread + (cyRiser - cyTread) * rf;
                return (
                  <ellipse
                    key={`tier-${tier}-row-${rowIdx}`}
                    cx={DRUM.cx}
                    cy={rowCy}
                    rx={rowRx}
                    ry={rowRy}
                    fill="none"
                    stroke="#e9c46a"
                    strokeWidth={0.75}
                    strokeDasharray="3 5"
                    opacity={0.35 * depthFade}
                    pointerEvents="none"
                  />
                );
              })}
              {/* mặt vách đứng dưới bậc (bóng tối) */}
              <ellipse
                cx={DRUM.cx}
                cy={cyRiser}
                rx={rNext}
                ry={rnY}
                fill={tier === 0 ? "#0f0a06" : "#070503"}
                stroke="#2a1c10"
                strokeWidth={1}
                opacity={0.85 * depthFade}
              />
            </g>
          );
        })}
      </g>

      {/* ============================================================
          LAYER B (REORDERED): MẶT MIỆNG TRỐNG (Mặt trên, vành tròn vững chãi)
          Vẽ sau Layer A & Layer C để mặt miệng trống đè lên cả hông trống và lòng chảo vách dốc,
          triệt tiêu hoàn toàn hiện tượng khuyết miệng hay lòi râu ria.
          ============================================================ */}
      <g className="drum-mouth-rim">
        {/* Mặt vành miệng trống hình ellipse ngoài cùng */}
        <ellipse
          cx={DRUM.cx}
          cy={RINGS[0].y}
          rx={RINGS[0].rx}
          ry={RINGS[0].ry}
          fill="#26170d"
          stroke="#b8860b"
          strokeWidth={4}
        />

        {/* Hào quang hoa văn Đông Sơn quanh miệng */}
        <ellipse
          cx={DRUM.cx}
          cy={RINGS[0].y}
          rx={outerHoop.rx}
          ry={outerHoop.ry}
          fill="none"
          stroke="#e9c46a"
          strokeWidth={2}
          strokeDasharray="24 10"
          opacity={0.75}
        />
        <ellipse
          cx={DRUM.cx}
          cy={RINGS[0].y}
          rx={outerHoop.rx - 14}
          ry={outerHoop.ry - 10}
          fill="none"
          stroke="#e9c46a"
          strokeWidth={1}
          strokeDasharray="5 5"
          opacity={0.65}
        />

        {/* Mép trong của miệng trống - điểm bắt đầu sụt lòng chảo */}
        <ellipse
          cx={DRUM.cx}
          cy={RINGS[0].y}
          rx={innerHoop.rx}
          ry={innerHoop.ry}
          fill="url(#rimMetal)"
          stroke="#c9a14d"
          strokeWidth={2.5}
          opacity={0.95}
        />
      </g>

      {/* ============================================================
          LAYER D: KHÁN ĐÀI BÁT GIÁC - CHÌM SÂU HOẮM GIỮA LÒNG TRỐNG (Z = -80px)
          Cắt gọn bằng clipPath miệng trống để triệt tiêu việc trượt lún lòi ra ngoài khi nghiêng 3D
          ============================================================ */}
      <g clipPath="url(#mouthInnerClip)">
        {/* Nền khán đài bát giác bo tròn lún sâu */}
        <path
          d={clipOctPath}
          fill="#130c07"
          stroke="#6e4f2b"
          strokeWidth={2}
        />

        {/* 10 Zone khán đài chìm */}
        <g clipPath="url(#octClipR)">
          {ZONES.map(({ zone, points }) => {
            const active = alertZones.has(zone);
            const scaledPoints = points
              .split(" ")
              .map((p) => {
                const [x, y] = p.split(",").map(Number);
                const sp = scalePt([x, y]);
                return `${sp[0].toFixed(1)},${sp[1].toFixed(1)}`;
              })
              .join(" ");

            const isSelected = zone === selectedZone;
            // Vẽ khán đài của từng zone có hiệu ứng bậc thang (staircase tiers) bằng cách clip các hình bát giác đồng tâm
            return (
              <g key={zone} className={`${active ? "zone zone--alert" : "zone"} ${isSelected ? "zone--selected" : ""}`}>
                {/* Nội dung trang trí (fill + bậc thang) — bị clip để khớp viền zone, không nhận sự kiện chuột */}
                <g clipPath={`url(#clip-zone-${zone})`} pointerEvents="none">
                  {/* Lớp nền của cả zone */}
                  <polygon
                    points={scaledPoints}
                    fill={active ? "#341712" : "#1b120c"}
                    stroke="none"
                  />

                  {/* Vẽ 6 bậc khán đài chìm dần từ ngoài vào trong */}
                  {[0, 1, 2, 3, 4, 5].map((stepIdx) => {
                    const stepRatio = scaleRatio - (scaleRatio - 0.42) * (stepIdx / 6);
                    const pts = OCTAGON_POINTS.map((p) => {
                      const x = centerX + (p[0] - centerX) * stepRatio;
                      const y = centerY + (p[1] - centerY) * stepRatio;
                      return [x, y] as [number, number];
                    });
                    const pathStr = roundedPath(pts, 28 * (stepRatio / scaleRatio));

                    const stepFill = active
                      ? `rgba(214, 69, 65, ${0.15 + (stepIdx / 6) * 0.22})`
                      : `rgba(233, 196, 106, ${0.03 + (stepIdx / 6) * 0.12})`;

                    return (
                      <g key={`zone-${zone}-step-${stepIdx}`}>
                        <path
                          d={pathStr}
                          fill={stepFill}
                          stroke={active ? "rgba(214, 69, 65, 0.45)" : "rgba(110, 79, 43, 0.35)"}
                          strokeWidth={0.8}
                        />
                        <path
                          d={pathStr}
                          fill="none"
                          stroke={active ? "#ff7675" : "#e9c46a"}
                          strokeWidth={0.6}
                          opacity={active ? 0.7 : 0.25 - stepIdx * 0.03}
                        />
                      </g>
                    );
                  })}
                </g>

                {/* Hit-box viền ngoài — KHÔNG bị clip, để viền sáng nguyên vẹn khi hover/chọn */}
                <polygon
                  points={scaledPoints}
                  fill="transparent"
                  stroke={active ? "#d64541" : "#2f1f14"}
                  strokeWidth={active ? 2.5 : 1}
                  strokeLinejoin="round"
                  className="zone-hit"
                  onClick={onZoneSelect ? () => onZoneSelect(zone) : undefined}
                  onMouseEnter={() => setHoverZone(zone)}
                  onMouseLeave={() => setHoverZone(null)}
                  style={{ cursor: onZoneSelect ? "pointer" : "crosshair" }}
                >
                  <title>{zone}</title>
                </polygon>
              </g>
            );
          })}

          {/* Hoa văn chìm trong lòng chảo */}
          <g opacity={0.16} fill="none" stroke="#e9c46a">
            <ellipse cx={centerX} cy={centerY} rx={250} ry={176} strokeWidth={1} strokeDasharray="3 4" />
            <ellipse cx={centerX} cy={centerY} rx={180} ry={126} strokeWidth={1.2} />

            {/* Đàn chim lạc bay xoay quanh trong lòng giếng */}
            {[0, 90, 180, 270].map((deg, i) => {
              const a = (deg * Math.PI) / 180;
              const ox = Math.cos(a) * 145;
              const oy = Math.sin(a) * 102;
              const flip = deg === 180 || deg === 270 ? -1 : 1;
              const x = centerX + ox;
              const y = centerY + oy;
              return (
                <g key={`bird-${i}`} transform={`translate(${x}, ${y}) scale(${flip * 0.85}) rotate(${deg > 90 && deg < 270 ? 180 : 0})`}>
                  <path
                    d="M -26,2 C -11,-6 4,-4 16,-12 C 22,-16 28,-18 32,-14 C 28,-10 22,-8 12,-4 C 0,4 -11,8 -26,2 Z"
                    strokeWidth={1.5}
                  />
                  <path d="M -16,-6 C -6,-14 -1,-18 7,-22" strokeWidth={1} />
                </g>
              );
            })}
          </g>
        </g>

        {/* Lớp phủ bóng tối lòng giếng sâu - ambient occlusion mạnh ở ria khán đài */}
        <path
          d={clipOctPath}
          fill="url(#innerShadowGlow)"
          pointerEvents="none"
          opacity={0.82}
        />
        {/* Mặt nạ bóng tối sâu thêm từ ria ngoài khán đài chảy xuống Pitch */}
        <path
          d={clipOctPath}
          fill="url(#deepWellShadow)"
          pointerEvents="none"
          opacity={0.9}
        />
        {/* Hiệu ứng khán đài dốc đổ sâu về phía Pitch - tối dần gần sân để nhấn chiều sâu lòng chảo */}
        <path
          d={clipOctPath}
          fill="url(#chasmSlopeShadow)"
          pointerEvents="none"
          opacity={0.78}
        />

        {/* Vành trong ôm pitch */}
        <polygon
          points={toPts(SCALED_INNER_POINTS)}
          fill="none"
          stroke="#6e4f2b"
          strokeWidth={1.5}
          strokeLinejoin="round"
          opacity={0.8}
        />

        {/* Đường chia các zone */}
        {ZONE_DIVIDERS.map(([a, b], i) => {
          const sa = scalePt(a);
          const sb = scalePt(b);
          return (
            <line
              key={`div-${i}`}
              x1={sa[0]}
              y1={sa[1]}
              x2={sb[0]}
              y2={sb[1]}
              stroke="#593b22"
              strokeWidth={1}
              opacity={0.7}
            />
          );
        })}

        {/* Nhãn zone chìm nằm sâu lòng giếng */}
        {ZONES.map(({ zone, cx, cy }) => {
          const active = alertZones.has(zone);
          const sub = ZONE_SUBTITLES[zone];
          const sc = scalePt([cx, cy]);
          return (
            <g key={`label-${zone}`}>
              <text
                x={sc[0]}
                y={sub ? sc[1] - 4 : sc[1]}
                textAnchor="middle"
                dominantBaseline="middle"
                fill={active ? "#ffaaa0" : "#d1954b"}
                fontSize={10.5}
                fontWeight={800}
                opacity={0.95}
                style={{ textShadow: "1px 1px 2px rgba(0,0,0,0.9)" }}
              >
                {zone}
              </text>
              {sub && (
                <text
                  x={sc[0]}
                  y={sc[1] + 10}
                  textAnchor="middle"
                  dominantBaseline="middle"
                  fill={active ? "#f5b8b0" : "#a88e73"}
                  fontSize={8}
                  fontWeight={600}
                  opacity={0.8}
                >
                  {sub}
                </text>
              )}
            </g>
          );
        })}
      </g>

      {/* ============================================================
          LAYER E: CẢNH BÁO LỬA & KHÓI 3D BỐC CAO VÚT TỪ LÒNG GIẾNG (Z = -50px)
          ============================================================ */}
      <g style={{ transform: "translateZ(10px)" }}>
        {ZONES.map(({ zone, cx, cy }) => {
          const alerts = zoneAlerts[zone] || [];
          const activeAlerts = alerts.filter((a) => a.state !== "resolved");
          if (activeAlerts.length === 0) return null;

          const isFire = activeAlerts.some((a) => a.type === "fire");
          const isSmoke = activeAlerts.some((a) => a.type === "smoke");
          const isHandling = activeAlerts.some((a) => a.state === "handling");

          const sc = scalePt([cx, cy]);

          return (
            <g key={`effects-${zone}`}>
              {/* Định vị sự cố nằm sâu dưới lòng */}
              <circle
                cx={sc[0]}
                cy={sc[1]}
                r={22}
                fill="none"
                stroke="#d64541"
                strokeWidth={1.5}
                opacity={0.8}
                strokeDasharray="4 2"
                style={{ transform: "translateZ(-15px)" }}
              />

              {/* Ngọn lửa 3D nhiều tầng bập bùng bốc cao vượt miệng giếng */}
              {isFire && (
                <g className="flame-container" transform={`translate(${sc[0]}, ${sc[1]})`}>
                  {/* Quầng than hồng (ember glow) dưới đáy */}
                  <ellipse cx={0} cy={2} rx={22} ry={10} fill="url(#emberGlow)" className="ember-glow" style={{ transform: "translateZ(-4px)" }} />
                  {/* Quầng nhiệt */}
                  <circle cx={0} cy={0} r={30} fill="url(#fireGlow)" style={{ transform: "translateZ(-8px)" }} />

                  {/* Lớp lửa 1 (Đỏ rộng bập bùng bốc cao) */}
                  <g style={{ transform: "translateZ(8px)" }} className="flame-layer flame-layer-1">
                    <path
                      d="M 0,8 C -24,-16 -36,-55 0,-115 C 36,-55 24,-16 0,8 Z"
                      fill="url(#fireGrad)"
                      opacity={0.65}
                    />
                  </g>
                  {/* Lớp lửa 2 (Cam bốc cao) */}
                  <g style={{ transform: "translateZ(24px)" }} className="flame-layer flame-layer-2">
                    <path
                      d="M 0,8 C -16,-8 -26,-46 0,-96 C 26,-46 16,-8 0,8 Z"
                      fill="#e07b39"
                      opacity={0.9}
                    />
                  </g>
                  {/* Lớp lửa 3 (Vàng rực) */}
                  <g style={{ transform: "translateZ(40px)" }} className="flame-layer flame-layer-3">
                    <path
                      d="M 0,6 C -10,-2 -18,-34 0,-76 C 18,-34 10,-2 0,6 Z"
                      fill="#e9c46a"
                      opacity={0.95}
                    />
                  </g>
                  {/* Lớp lửa 4 (Nhân trắng rực cháy) */}
                  <g style={{ transform: "translateZ(54px)" }} className="flame-layer flame-layer-4">
                    <path
                      d="M 0,4 C -6,0 -10,-20 0,-48 C 10,-20 6,0 0,4 Z"
                      fill="#ffffff"
                      opacity={0.95}
                    />
                  </g>

                  {/* Tia lửa bắn tung toé ra ngoài thành giếng */}
                  {sparks.map((s) => (
                    <circle
                      key={`sp-${s.ra}`}
                      className={`spark spark-${(s.ra % 3) + 1}`}
                      cx={s.dx}
                      cy={s.dy - 10}
                      r={2.4}
                      fill="#ffd166"
                    />
                  ))}
                </g>
              )}

              {/* Cột khói 3D cuộn bốc cao cuồn cuộn ra ngoài miệng giếng, nghiêng theo hướng gió */}
              {isSmoke && (
                <g className="smoke-container" transform={`translate(${sc[0]}, ${sc[1]})`}>
                  {[
                    { z: -15, x: -8, y: -10, r: 14 },
                    { z: 12, x: 9 + 2, y: -22, r: 19 },
                    { z: 42, x: -12 + 6, y: -34, r: 24 },
                    { z: 75, x: 6 + 12, y: -48, r: 29 },
                    { z: 110, x: -5 + 18, y: -62, r: 33 },
                    { z: 148, x: 9 + 26, y: -78, r: 36 },
                    { z: 188, x: -4 + 34, y: -94, r: 38 },
                    { z: 230, x: 5 + 42, y: -112, r: 38 },
                    { z: 275, x: -2 + 50, y: -130, r: 36 },
                  ].map((p, k) => (
                    <g
                      key={`sm-${k}`}
                      className={`smoke-puff smoke-puff-${(k % 6) + 1}`}
                      style={{ transform: `translateZ(${p.z}px)` }}
                    >
                      <circle
                        cx={p.x}
                        cy={p.y}
                        r={p.r}
                        fill="url(#smokeGrad)"
                        opacity={k >= 6 ? 0.4 : 0.75}
                      />
                    </g>
                  ))}
                </g>
              )}

              {/* Xe cứu hỏa đỗ chìm trong lòng chảo */}
              <g style={{ transform: `translate3d(${sc[0] + 16}px, ${sc[1] + 12}px, -10px)` }} filter="url(#unitGlowDrop)">
                <rect
                  x={-7}
                  y={-3.5}
                  width={14}
                  height={7}
                  rx={2}
                  fill={isHandling ? "#d64541" : "#e07b39"}
                  stroke="#120c08"
                  strokeWidth={1}
                />
                <circle
                  cx={-2}
                  cy={-3.5}
                  r={2}
                  fill={isHandling ? "#3b82f6" : "#d64541"}
                  className="cam-core"
                />
                <circle cx={-3} cy={3.5} r={1.6} fill="#111" />
                <circle cx={3} cy={3.5} r={1.6} fill="#111" />
              </g>
            </g>
          );
        })}
      </g>

      {/* ============================================================
          LAYER F: PITCH SÂN CỎ - CHÌM SÂU GIỮA LÒNG CHẢO (Z = -40px)
          ============================================================ */}
      <g className="glow-pitch">
        <rect
          x={SCALED_PITCH.x}
          y={SCALED_PITCH.y}
          width={SCALED_PITCH.w}
          height={SCALED_PITCH.h}
          rx={6}
          fill="url(#pitchGrad)"
          stroke="#556325"
          strokeWidth={2}
          filter="url(#pitchDropShadow)"
        />
        {/* Ngôi sao mặt trời Đông Sơn 12 cánh giữa sân đấu */}
        <g opacity={0.45}>
          {sunRays.map((r, i) => (
            <line
              key={`ray-${i}`}
              x1={r.x1}
              y1={r.y1}
              x2={r.x2}
              y2={r.y2}
              stroke="#e9c46a"
              strokeWidth={1.5}
            />
          ))}
          <circle
            cx={SCALED_PITCH.x + SCALED_PITCH.w / 2}
            cy={SCALED_PITCH.y + SCALED_PITCH.h / 2}
            r={24}
            fill="none"
            stroke="#e9c46a"
            strokeWidth={1.5}
          />
          <circle
            cx={SCALED_PITCH.x + SCALED_PITCH.w / 2}
            cy={SCALED_PITCH.y + SCALED_PITCH.h / 2}
            r={16}
            fill="none"
            stroke="#e9c46a"
            strokeWidth={1}
            opacity={0.6}
          />
        </g>
        <line
          x1={SCALED_PITCH.x + SCALED_PITCH.w / 2}
          y1={SCALED_PITCH.y}
          x2={SCALED_PITCH.x + SCALED_PITCH.w / 2}
          y2={SCALED_PITCH.y + SCALED_PITCH.h}
          stroke="#9cb246"
          strokeWidth={2.2}
          strokeDasharray="5 4"
          opacity={0.5}
        />
        <text
          x={SCALED_PITCH.x + SCALED_PITCH.w / 2}
          y={SCALED_PITCH.y + SCALED_PITCH.h / 2 - 16}
          textAnchor="middle"
          fill="#e9c46a"
          fontSize={9.5}
          fontWeight={800}
          letterSpacing={3}
          opacity={0.9}
        >
          TRỐNG ĐỒNG
        </text>
      </g>

      {/* ===== Tooltip hover: hiển thị tên zone khi trỏ chuột vào ===== */}
      {(() => {
        const hoverZoneInfo = hoverZone ? ZONES.find((z) => z.zone === hoverZone) : null;
        const hoverSc = hoverZoneInfo ? scalePt([hoverZoneInfo.cx, hoverZoneInfo.cy]) : null;
        if (!hoverSc) return null;
        return (
          <g style={{ pointerEvents: "none" }} transform={`translate(${hoverSc[0]}, ${hoverSc[1]})`}>
            <g transform="translate(0, -18)">
              <rect
                x={-52}
                y={-14}
                width={104}
                height={26}
                rx={6}
                fill="rgba(20, 14, 8, 0.92)"
                stroke="#e9c46a"
                strokeWidth={1}
              />
              <text
                textAnchor="middle"
                dominantBaseline="middle"
                fill="#f5e9c8"
                fontSize={12}
                fontWeight={800}
              >
                {hoverZone}
              </text>
            </g>
            <text y={10} textAnchor="middle" fill="#e9c46a" fontSize={8.5}>
              ◈ Nhấn để xem camera
            </text>
          </g>
        );
      })()}

      {/* ===== Layer G: Camera dots (Nổi lên từ lòng giếng sâu) ===== */}
      <g style={{ transform: "translateZ(10px)" }}>{children}</g>
    </g>
  </svg>
  );
}
