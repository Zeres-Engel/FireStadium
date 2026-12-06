import { useEffect, useState } from "react";
import { useNavigate } from "react-router-dom";
import type { CameraAlert } from "../types";
import { cameraById } from "../data/cameraPositions";
import { alertMeta, incidentLine, isSpreadingFast } from "../alertMeta";
import { setAlertState, useAlerts } from "../store/alertStore";

/** Small evidence picture (served by the API from MinIO), or a placeholder when the alert has none. */
export function EvidenceThumb({ alert, className = "" }: { alert: CameraAlert; className?: string }) {
  if (!alert.evidenceUrl) return <div className={`ev-thumb ev-thumb--none ${className}`}>no evidence</div>;
  return <img className={`ev-thumb ${className}`} src={alert.evidenceUrl} alt={`${alert.type} evidence ${alert.cameraId}`} loading="lazy" />;
}

function EvidenceModal({ alert, onClose }: { alert: CameraAlert; onClose: () => void }) {
  const navigate = useNavigate();
  const cam = cameraById(alert.cameraId);
  useEffect(() => {
    const onKey = (e: KeyboardEvent) => e.key === "Escape" && onClose();
    window.addEventListener("keydown", onKey);
    return () => window.removeEventListener("keydown", onKey);
  }, [onClose]);

  const row = (k: string, v: string | number | undefined) =>
    v === undefined || v === "" ? null : (
      <>
        <dt>{k}</dt>
        <dd>{v}</dd>
      </>
    );
  return (
    <div className="ev-backdrop" onClick={onClose}>
      <div className="ev-modal" onClick={(e) => e.stopPropagation()} role="dialog" aria-label="Alert evidence">
        <div className="ev-modal__head">
          <strong>
            {alertMeta(alert.type).emoji} {alertMeta(alert.type).label} · {cam?.name ?? alert.cameraId}
          </strong>
          <button className="back-btn" onClick={onClose}>
            Close (Esc)
          </button>
        </div>
        <div className={`ev-banner ev-banner--${alert.severity}`}>
          <strong>{alert.event === "escalation" ? "ESCALATED · " : ""}{alertMeta(alert.type).label} · {alert.severity.toUpperCase()}</strong>
          <span>{incidentLine(alert)}</span>
          {isSpreadingFast(alert) && <span className="ev-banner__fast">SPREADING FAST</span>}
        </div>
        <div className="ev-modal__body">
          <div className="ev-modal__img">
            {alert.evidenceUrl ? <img src={alert.evidenceUrl} alt="evidence snapshot" /> : <div className="ev-thumb ev-thumb--none">no evidence stored</div>}
          </div>
          <dl className="info-grid ev-modal__info">
            {row("Alert", alert.id)}
            {row("Camera", `${cam?.name ?? alert.cameraId} · ${(cam?.zones ?? []).join(", ")}`)}
            {row("Type", alertMeta(alert.type).label)}
            {row("Severity", alert.severity.toUpperCase())}
            {row("Confidence", `${Math.round(alert.confidence * 100)}%`)}
            {row("Detected", new Date(alert.detectedAt).toLocaleString())}
            {row("State", alert.state)}
            {alert.metrics && row("Region area", `${(alert.metrics.areaFrac * 100).toFixed(2)}% of the frame (${Math.round(alert.metrics.areaPx).toLocaleString()} px, peak ${(alert.metrics.peakAreaFrac * 100).toFixed(2)}%)`)}
            {alert.metrics && row("Growth", `${alert.metrics.growthPctS >= 0 ? "+" : ""}${alert.metrics.growthPctS.toFixed(0)}% per second`)}
            {alert.metrics && row("Spread speed", `${alert.metrics.spreadPxS >= 0 ? "+" : ""}${alert.metrics.spreadPxS.toFixed(1)} px/s (radius)`)}
            {alert.metrics && row("Tracked for", `${alert.metrics.durationS.toFixed(1)} s (track #${alert.metrics.trackId})`)}
            {alert.metrics && row("HMM P(real)", `${(alert.metrics.posterior * 100).toFixed(1)}%${alert.metrics.motion >= 0 ? ` · ${alert.type === "fire" ? "flicker" : "drift"} ${(alert.metrics.motion * 100).toFixed(0)}%` : ""}`)}
            {row("Engine", alert.workerId)}
            {alert.box &&
              row("Box", `x ${Math.round(alert.box.x * 100)}% · y ${Math.round(alert.box.y * 100)}% · ${Math.round(alert.box.w * 100)}% × ${Math.round(alert.box.h * 100)}%`)}
            {alert.kafka && row("Kafka", `${alert.kafka.topic} · partition ${alert.kafka.partition} · offset ${alert.kafka.offset}`)}
            {row("MinIO object", alert.evidenceKey)}
          </dl>
        </div>
        <div className="ev-modal__actions">
          <button
            className="cd-btn"
            onClick={() => {
              onClose();
              navigate(`/cameras/${alert.cameraId}`);
            }}
          >
            Open camera
          </button>
          <span className="cd-controls__spacer" />
          <button className="cd-btn" disabled={alert.state !== "unhandled"} onClick={() => void setAlertState(alert.id, "handling")}>
            Acknowledge
          </button>
          <button className="cd-btn cd-btn--primary" disabled={alert.state === "resolved"} onClick={() => void setAlertState(alert.id, "resolved")}>
            Resolve
          </button>
        </div>
      </div>
    </div>
  );
}

/** Hook: `open(alert)` shows the evidence viewer; render `modal` once in the page. It always reflects the latest alert state. */
export function useEvidence() {
  const [id, setId] = useState<string | null>(null);
  const { all } = useAlerts();
  const alert = id ? all.find((a) => a.id === id) : undefined;
  return {
    open: (a: CameraAlert) => setId(a.id),
    modal: alert ? <EvidenceModal alert={alert} onClose={() => setId(null)} /> : null,
  };
}
