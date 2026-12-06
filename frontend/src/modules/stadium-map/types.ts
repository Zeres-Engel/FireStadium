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
  workerId?: string;
  /** "alert" = first confirmation of the incident, "escalation" = its severity went up. */
  event?: "alert" | "escalation";
  /** What the trackers know about the incident: size, duration, how fast it spreads, HMM confidence. */
  metrics?: {
    trackId: number;
    areaFrac: number; // fraction of the frame covered by the fire / smoke region
    areaPx: number;
    peakAreaFrac: number;
    durationS: number;
    growthPctS: number; // relative area growth per second
    spreadPxS: number; // growth of the equivalent radius, pixels per second
    posterior: number; // P(real | evidence) from the HMM
    motion: number; // flicker / drift ratio, -1 = not measured
  };
  /** Evidence snapshot stored in object storage (MinIO); the API streams it from this URL. */
  evidenceUrl?: string;
  evidenceKey?: string;
  /** Bounding box of the best detection, normalised 0..1 (top-left origin). */
  box?: { x: number; y: number; w: number; h: number };
  /** Where the message sits in Kafka. */
  kafka?: { topic: string; partition: number; offset: number };
}

export interface CameraState {
  status: CameraStatus;
  alert?: CameraAlert;
}