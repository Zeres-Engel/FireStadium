import { Camera, Flame } from "lucide-react";
import type { CameraAlert } from "../types";

interface Props {
  totalCams: number;
  onlineCams: number;
  alerts: CameraAlert[];
  className?: string;
}

export default function LeftPanel({ totalCams, onlineCams, alerts, className = "" }: Props) {
  const activeAlertsCount = alerts.filter((a) => a.state !== "resolved").length;
  const criticalCount = alerts.filter((a) => a.severity === "critical").length;
  const smokeCount = alerts.filter((a) => a.type === "smoke").length;
  const flareCount = alerts.filter((a) => a.type === "flare").length;

  return (
    <aside className={`left-panel ${className}`}>
      {/* ===== SECTION 1: CAMERAS STATS ===== */}
      <div className="left-panel__sec glass-panel">
        <div className="sec-header">
          <div className="sec-header__title">
            <Camera className="icon-blue" size={16} />
            <span>CAMERAS</span>
          </div>
          <span className="sec-header__action">LIVE</span>
        </div>

        <div className="stats-display">
          <div className="stats-number">
            <span className="stat-val">{onlineCams}</span>
            <span className="stat-sep">/</span>
            <span className="stat-total">{totalCams}</span>
            <span className="stat-unit">Online</span>
          </div>
        </div>

        {/* Mini bar chart */}
        <div className="mini-chart bar-chart">
          {Array.from({ length: 15 }).map((_, i) => {
            const heights = [30, 45, 60, 50, 40, 55, 75, 90, 80, 65, 70, 85, 90, 75, 60];
            return (
              <div
                key={i}
                className="bar-chart__col"
                style={{ height: `${heights[i % heights.length]}%` }}
              />
            );
          })}
        </div>

        {/* Wave chart (smooth line chart) */}
        <div className="mini-line-chart">
          <svg viewBox="0 0 100 24" className="sparkline">
            <path
              d="M0,15 Q15,5 30,12 T60,8 T90,16 L100,10 L100,24 L0,24 Z"
              fill="rgba(233, 196, 106, 0.1)"
            />
            <path
              d="M0,15 Q15,5 30,12 T60,8 T90,16 L100,10"
              fill="none"
              stroke="#e9c46a"
              strokeWidth="1.5"
            />
          </svg>
          <div className="mini-chart__labels">
            <span>Sioo</span>
            <span>02:07</span>
          </div>
        </div>
      </div>

      {/* ===== SECTION 2: ACTIVE ALERTS STATS ===== */}
      <div className="left-panel__sec glass-panel alert-sec">
        <div className="sec-header">
          <div className="sec-header__title">
            <Flame className="icon-red" size={16} />
            <span>ACTIVE ALERTS</span>
          </div>
        </div>

        <div className="stats-display">
          <div className="stats-number text-red">
            <span className="stat-val">{activeAlertsCount}</span>
            <span className="stat-desc">
              - Critical: {criticalCount}, Smoke: {smokeCount}, Flare: {flareCount}
            </span>
          </div>
        </div>

        {/* Red wave chart */}
        <div className="mini-line-chart">
          <svg viewBox="0 0 100 24" className="sparkline sparkline--red">
            <path
              d="M0,18 Q15,8 30,15 T60,5 T90,18 L100,14 L100,24 L0,24 Z"
              fill="rgba(214, 69, 65, 0.12)"
            />
            <path
              d="M0,18 Q15,8 30,15 T60,5 T90,18 L100,14"
              fill="none"
              stroke="#d64541"
              strokeWidth="1.5"
            />
          </svg>
          <div className="mini-chart__labels">
            <span>Ron</span>
            <span>18:28</span>
          </div>
          <span className="live-data-label">Live data updated</span>
        </div>
      </div>
    </aside>
  );
}