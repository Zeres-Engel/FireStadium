import { Link } from "react-router-dom";
import { Camera, Flame, Radio } from "lucide-react";
import type { CameraAlert } from "../types";
import type { KafkaSnap } from "../store/kafkaStore";

interface Props {
  totalCams: number;
  onlineCams: number;
  alerts: CameraAlert[]; // active alerts
  kafka: KafkaSnap | null;
  className?: string;
}

/** Left column of the map: real numbers only (cameras, active alerts by type, Kafka/MinIO counters from the API). */
export default function LeftPanel({ totalCams, onlineCams, alerts, kafka, className = "" }: Props) {
  const count = (type: string) => alerts.filter((a) => a.type === type).length;
  const critical = alerts.filter((a) => a.severity === "critical").length;
  const det = kafka?.topics.find((t) => t.name === "fs.detections");
  const withEvidence = alerts.filter((a) => a.evidenceUrl).length;

  return (
    <aside className={`left-panel ${className}`}>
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
      </div>

      <div className="left-panel__sec glass-panel alert-sec">
        <div className="sec-header">
          <div className="sec-header__title">
            <Flame className="icon-red" size={16} />
            <span>ACTIVE ALERTS</span>
          </div>
        </div>
        <div className="stats-display">
          <div className="stats-number text-red">
            <span className="stat-val">{alerts.length}</span>
            <span className="stat-desc">last 3 min, not resolved</span>
          </div>
        </div>
        <ul className="lp-list">
          <li><span>🔥 Fire</span><strong>{count("fire")}</strong></li>
          <li><span>☁️ Smoke</span><strong>{count("smoke")}</strong></li>
          <li><span>🎇 Flare</span><strong>{count("flare")}</strong></li>
          <li><span>Critical</span><strong>{critical}</strong></li>
        </ul>
      </div>

      <div className="left-panel__sec glass-panel">
        <div className="sec-header">
          <div className="sec-header__title">
            <Radio className="icon-blue" size={16} />
            <span>KAFKA</span>
          </div>
          <Link className="sec-header__action" to="/kafka">OPEN</Link>
        </div>
        <ul className="lp-list">
          <li><span>fs.detections</span><strong>{det ? det.count : "…"}</strong></li>
          <li><span>last offset</span><strong>{det ? `p${det.lastPartition} @${det.lastOffset}` : "…"}</strong></li>
          <li><span>evidence in MinIO</span><strong>{withEvidence}</strong></li>
        </ul>
      </div>
    </aside>
  );
}
