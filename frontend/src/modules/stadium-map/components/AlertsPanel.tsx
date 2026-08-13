import type { CameraAlert } from "../types";
import { cameraById } from "../data/cameraPositions";

const SEVERITY_BADGE: Record<string, { label: string; cls: string }> = {
  low: { label: "LOW", cls: "sev-badge sev-badge--low" },
  medium: { label: "MEDIUM", cls: "sev-badge sev-badge--medium" },
  high: { label: "HIGH", cls: "sev-badge sev-badge--high" },
  critical: { label: "CRITICAL", cls: "sev-badge sev-badge--critical" },
};

interface Props {
  alerts: CameraAlert[];
  onGoToCamera: (id: string) => void;
}

/** Panel danh sách alert đang hoạt động, neo bên phải màn hình. */
export default function AlertsPanel({ alerts, onGoToCamera }: Props) {
  const sorted = [...alerts].sort((a, b) =>
    b.detectedAt.localeCompare(a.detectedAt)
  );

  return (
    <aside className="alerts-panel">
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
            });
            return (
              <li key={a.id} className="alert-item">
                <div className="alert-item__top">
                  <span className="alert-item__type">
                    {a.type === "fire" ? "🔥" : "☁️"} {a.type.toUpperCase()}
                  </span>
                  <span className={sev.cls}>{sev.label}</span>
                </div>
                <div className="alert-item__cam">
                  {cam?.name ?? a.cameraId}
                  <span className="alert-item__zone"> · {cam?.zone}</span>
                </div>
                <div className="alert-item__meta">
                  <span>{Math.round(a.confidence * 100)}% conf</span>
                  <span>·</span>
                  <span>{time}</span>
                  <span
                    className={
                      a.state === "handling"
                        ? "alert-item__state alert-item__state--handling"
                        : "alert-item__state"
                    }
                  >
                    {a.state === "handling" ? "handling" : "unhandled"}
                  </span>
                </div>
                <button
                  className="alert-item__btn"
                  onClick={() => onGoToCamera(a.cameraId)}
                >
                  Open Camera →
                </button>
              </li>
            );
          })}
        </ul>
      )}
    </aside>
  );
}