import type { CameraMeta, CameraState } from "../types";

interface Props {
  camera: CameraMeta;
  state: CameraState;
  onClick: (id: string) => void;
}

const SEVERITY_COLOR: Record<string, string> = {
  low: "#fbbf24",
  medium: "#f59e0b",
  high: "#f97316",
  critical: "#ef4444",
};

/**
 * Một chấm camera trên map. Màu theo trạng thái:
 *  - xanh: online bình thường
 *  - xám: offline
 *  - đỏ/cam: đang có alert (kèm halo nhấp nháy "sáng lên")
 */
export default function CameraDot({ camera, state, onClick }: Props) {
  const status = state.status;
  const alert = state.alert;

  let dotClass = "cam-dot cam-dot--online";
  if (status === "offline") dotClass = "cam-dot cam-dot--offline";
  if (alert) dotClass = `cam-dot cam-dot--alert`;

  // camera đang xử lý (handling) → màu cam, không giật mạnh như unhandled
  const handling = alert?.state === "handling";
  const dotColor = alert
    ? handling
      ? "#f97316"
      : (alert && SEVERITY_COLOR[alert.severity]) || "#ef4444"
    : status === "offline"
      ? "#4b5563"
      : "#22c55e";

  return (
    <g
      className="cam-dot group-cam"
      transform={`translate(${camera.x}, ${camera.y})`}
      onClick={() => onClick(camera.id)}
      role="button"
    >
      <title>{`${camera.name} · ${camera.zone}\n${alert ? `${alert.type.toUpperCase()} ${Math.round(alert.confidence * 100)}%` : status}`}</title>

      {/* vòng halo nhấp nháy khi có alert */}
      {alert && (
        <circle
          className={handling ? "cam-halo cam-halo--slow" : "cam-halo"}
          r={12}
          fill="none"
          stroke={dotColor}
          strokeWidth={2}
        />
      )}

      {/* chấm chính */}
      <circle
        className={dotClass}
        r={7}
        fill={dotColor}
        stroke="#0f1115"
        strokeWidth={2}
      />

      {/* ngọn nến bên trong khi alert */}
      {alert && (
        <circle className="cam-core" r={3} fill="#ffffff" opacity={0.9} />
      )}

      {/* nhãn id nổi khi hover */}
      <text
        y={-16}
        textAnchor="middle"
        className="cam-label"
        fill="#e2e8f0"
        fontSize={12}
        fontWeight={600}
      >
        {camera.id}
      </text>
    </g>
  );
}