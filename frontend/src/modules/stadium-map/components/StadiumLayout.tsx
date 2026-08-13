import type { ReactNode } from "react";
import type { Zone } from "../types";
import {
  INNER_POINTS,
  OCTAGON_POINTS,
  PITCH,
  RADIAL_EDGES,
  ZONES,
} from "../data/cameraPositions";

const toPts = (arr: [number, number][]): string =>
  arr.map((p) => `${p[0].toFixed(3)},${p[1].toFixed(3)}`).join(" ");

interface Props {
  alertZones: Set<Zone>;
  children?: ReactNode;
}

/**
 * Khán đài: vành đai giữa 2 bát giác đồng dạng, chia 10 hình thang
 * diện tích gần bằng nhau, dùng chung đỉnh → khít tuyệt đối, không khe hở.
 */
export default function StadiumLayout({ alertZones, children }: Props) {
  return (
    <svg
      viewBox="0 0 1000 720"
      className="stadium-svg"
      preserveAspectRatio="xMidYMid meet"
      shapeRendering="geometricPrecision"
    >
      <defs>
        <linearGradient id="octGrad" x1="0" y1="0" x2="0" y2="1">
          <stop offset="0%" stopColor="#232833" />
          <stop offset="100%" stopColor="#161a22" />
        </linearGradient>
        <linearGradient id="pitchGrad" x1="0" y1="0" x2="1" y2="1">
          <stop offset="0%" stopColor="#1f7a3d" />
          <stop offset="100%" stopColor="#175c2e" />
        </linearGradient>
        <clipPath id="octClip">
          <polygon points={toPts(OCTAGON_POINTS)} />
        </clipPath>
      </defs>

      {/* Nền bát giác */}
      <polygon
        points={toPts(OCTAGON_POINTS)}
        fill="url(#octGrad)"
        stroke="#3b4254"
        strokeWidth={2.5}
        strokeLinejoin="round"
      />

      {/* 10 khu hình thang — stroke cùng màu fill để che khe anti-alias */}
      <g clipPath="url(#octClip)">
        {ZONES.map((z) => {
          const active = alertZones.has(z.zone);
          const fill = active ? "#2a1f24" : "#242a37";
          return (
            <g key={z.zone} className={active ? "zone zone--alert" : "zone"}>
              <polygon
                points={z.points}
                fill={fill}
                stroke={active ? "#ef4444" : fill}
                strokeWidth={active ? 2.5 : 1.4}
                strokeLinejoin="round"
              />
            </g>
          );
        })}
      </g>

      {/* Viền trong + đường chia khu (vẽ sau fill để mép sạch) */}
      <polygon
        points={toPts(INNER_POINTS)}
        fill="none"
        stroke="#3a4252"
        strokeWidth={1.5}
        strokeLinejoin="round"
      />
      {RADIAL_EDGES.map(([a, b], i) => (
        <line
          key={`div-${i}`}
          x1={a[0]}
          y1={a[1]}
          x2={b[0]}
          y2={b[1]}
          stroke="#3a4252"
          strokeWidth={1.2}
        />
      ))}

      {/* Nhãn khu */}
      {ZONES.map((z) => {
        const active = alertZones.has(z.zone);
        return (
          <text
            key={`label-${z.zone}`}
            x={z.cx}
            y={z.cy}
            textAnchor="middle"
            dominantBaseline="middle"
            fill={active ? "#f87171" : "#8b94a7"}
            fontSize={11}
            fontWeight={700}
          >
            {z.zone}
          </text>
        );
      })}

      {/* Pitch sân banh hình chữ nhật */}
      <rect
        x={PITCH.x}
        y={PITCH.y}
        width={PITCH.w}
        height={PITCH.h}
        rx={6}
        fill="url(#pitchGrad)"
        stroke="#2f9853"
        strokeWidth={2}
      />
      <line
        x1={PITCH.x + PITCH.w / 2}
        y1={PITCH.y}
        x2={PITCH.x + PITCH.w / 2}
        y2={PITCH.y + PITCH.h}
        stroke="#8fe0ac"
        strokeWidth={2}
        strokeDasharray="6 5"
      />
      <circle
        cx={PITCH.x + PITCH.w / 2}
        cy={PITCH.y + PITCH.h / 2}
        r={24}
        fill="none"
        stroke="#8fe0ac"
        strokeWidth={2}
      />
      <text
        x={PITCH.x + PITCH.w / 2}
        y={PITCH.y + PITCH.h / 2 + 5}
        textAnchor="middle"
        fill="#c9f0d9"
        fontSize={15}
        fontWeight={800}
        letterSpacing={3}
      >
        PITCH
      </text>

      {children}
    </svg>
  );
}
