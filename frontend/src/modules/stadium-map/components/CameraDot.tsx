import type { CameraMeta, CameraState } from "../types";

interface Props {
  camera: CameraMeta;
  state: CameraState;
  layerZ?: number;
  onClick: (id: string) => void;
}

const SEVERITY_COLOR: Record<string, string> = {
  low: "#e9c46a",
  medium: "#e07b39",
  high: "#d64541",
  critical: "#d64541",
};

/**
 * A single camera dot on the 3D bronze drum map.
 * Color by state:
 *  - golden bronze: online, normal
 *  - gray: offline
 *  - red/orange: has an alert (with a blinking "lit up" halo)
 * Also includes:
 *  - a vertical dashed connector line from the floating dot down to the floor
 *  - a ping-ring that spreads out when there is an alert
 */
export default function CameraDot({ camera, state, layerZ = 0, onClick }: Props) {
  const status = state.status;
  const alert = state.alert;

  let dotClass = "cam-dot cam-dot--online";
  if (status === "offline") dotClass = "cam-dot cam-dot--offline";
  if (alert) dotClass = `cam-dot cam-dot--alert`;

  // camera being handled → orange, less jarring than unhandled
  const handling = alert?.state === "handling";
  const dotColor = alert
    ? handling
      ? "#e07b39"
      : (alert && SEVERITY_COLOR[alert.severity]) || "#d64541"
    : status === "offline"
      ? "#5a5a5a"
      : "#e9c46a";

  return (
    <g
      className="cam-dot group-cam"
      style={{ transform: `translate3d(${camera.x}px, ${camera.y}px, ${layerZ}px)` }}
      onClick={() => onClick(camera.id)}
      role="button"
    >
      <title>{`${camera.name} · ${camera.zones.join(", ")}\n${alert ? `${alert.type.toUpperCase()} ${Math.round(alert.confidence * 100)}%` : status}`}</title>

      {/* vertical line down to the floor */}
      <line
        className="cam-connector"
        x1={0}
        y1={layerZ ? 0 : 14}
        x2={0}
        y2={0}
        stroke={dotColor}
        strokeWidth={1}
        strokeDasharray="2 3"
        opacity={0.5}
      />

      {/* blinking halo ring when there is an alert */}
      {alert && (
        <circle
          className={handling ? "cam-halo cam-halo--slow" : "cam-halo"}
          r={12}
          fill="none"
          stroke={dotColor}
          strokeWidth={2}
        />
      )}

      {/* 3D spreading ping-ring on alert */}
      {alert && (
        <circle
          className="ping-ring"
          r={8}
          fill="none"
          stroke={dotColor}
          strokeWidth={2.5}
          opacity={0.7}
        />
      )}

      {/* main dot */}
      <circle
        className={dotClass}
        r={7}
        fill={dotColor}
        stroke="#0f1115"
        strokeWidth={2}
      />

      {/* inner flame on alert */}
      {alert && (
        <circle className="cam-core" r={3} fill="#ffffff" opacity={0.9} />
      )}

      {/* floating id label on hover */}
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