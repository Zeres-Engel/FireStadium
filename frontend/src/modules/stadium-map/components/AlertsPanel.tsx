import type { CameraAlert } from "../types";
import { cameraById } from "../data/cameraPositions";
import { alertMeta } from "../alertMeta";

const SEVERITY_BADGE: Record<string, { label: string; cls: string }> = {
  low: { label: "LOW", cls: "sev-badge sev-badge--low" },
  medium: { label: "MEDIUM", cls: "sev-badge sev-badge--medium" },
  high: { label: "HIGH", cls: "sev-badge sev-badge--high" },
  critical: { label: "CRITICAL", cls: "sev-badge sev-badge--critical" },
};

interface Props {
  alerts: CameraAlert[];
  onGoToCamera: (id: string) => void;
  className?: string;
}

/** Panel listing active alerts, anchored to the right side of the screen in Hologram style */
export default function AlertsPanel({ alerts, onGoToCamera, className = "" }: Props) {
  const sorted = [...alerts].sort((a, b) =>
    b.detectedAt.localeCompare(a.detectedAt)
  );

  return (
    <aside className={`alerts-panel ${className}`}>
      <div className="alerts-panel__header">
        <span>Active Alerts</span>
        <span className="alerts-panel__count">{alerts.length}</span>
      </div>

      {sorted.length === 0 ? (
        <div className="alerts-panel__empty">
          <span className="alerts-panel__empty-icon">🟢</span>
          <p>All clear — no alerts</p>
        </div>
      ) : (
        <ul className="alerts-list">
          {sorted.map((a) => {
            const cam = cameraById(a.cameraId);
            const sev = SEVERITY_BADGE[a.severity];
            const time = new Date(a.detectedAt).toLocaleTimeString([], {
              hour: "2-digit",
              minute: "2-digit",
              second: "2-digit",
            });
            return (
              <li key={a.id} className={`alert-item alert-item--${a.severity}`}>
                <div className="alert-item__top">
                  <span className="alert-item__type">
                    {alertMeta(a.type).emoji} {alertMeta(a.type).label}
                  </span>
                  <span className={sev.cls}>{sev.label}</span>
                </div>
                <div className="alert-item__cam">
                  {cam?.name ?? a.cameraId}
                  <span className="alert-item__zone">
                    {" "}· {(cam?.zones ?? []).join(", ")}
                  </span>
                </div>
                <div className="alert-item__meta">
                  <span className="alert-item__conf">
                    {Math.round(a.confidence * 100)}% conf
                  </span>
                  <span>·</span>
                  <span className="alert-item__time">Time: {time}</span>
                </div>

                <div className="alert-item__actions">
                  <button
                    className="alert-btn-stream"
                    onClick={() => onGoToCamera(a.cameraId)}
                  >
                    [OPEN STREAM]
                  </button>
                </div>
              </li>
            );
          })}
        </ul>
      )}
    </aside>
  );
}
