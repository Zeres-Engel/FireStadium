export type Zone =
  | "Zone 1"
  | "Zone 2"
  | "Zone 3"
  | "Zone 4"
  | "Zone 5"
  | "Zone 6"
  | "Zone 7"
  | "Zone 8"
  | "Zone 9"
  | "Zone 10";

export interface CameraMeta {
  id: string;
  name: string;
  zones: Zone[];
  x: number;
  y: number;
}

export type CameraStatus = "online" | "offline";

export type AlertType = "fire" | "smoke" | "flare";

export type AlertSeverity = "low" | "medium" | "high" | "critical";

export type AlertState = "unhandled" | "handling" | "resolved";

export interface CameraAlert {
  id: string;
  cameraId: string;
  type: AlertType;
  severity: AlertSeverity;
  confidence: number;
  detectedAt: string;
  state: AlertState;
}

export interface CameraState {
  status: CameraStatus;
  alert?: CameraAlert;
}