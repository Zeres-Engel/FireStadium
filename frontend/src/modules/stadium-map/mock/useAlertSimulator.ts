import { useEffect, useRef } from "react";
import type { CameraAlert } from "../types";
import { CAMERAS } from "../data/cameraPositions";

const ALERT_TYPES = ["fire", "smoke", "flare"] as const;
const SEVERITIES: CameraAlert["severity"][] = [
  "medium",
  "high",
  "high",
  "critical",
];
const CONFS = [0.72, 0.84, 0.9, 0.97];

function pickRandom<T>(arr: readonly T[]): T {
  return arr[Math.floor(Math.random() * arr.length)];
}

function makeFakeAlert(): CameraAlert {
  const camera = pickRandom(CAMERAS);
  return {
    id: `al-${Date.now()}-${Math.floor(Math.random() * 1000)}`,
    cameraId: camera.id,
    type: pickRandom(ALERT_TYPES),
    severity: pickRandom(SEVERITIES),
    confidence: pickRandom(CONFS),
    detectedAt: new Date().toISOString(),
    state: "unhandled",
  };
}

/**
 * Simulates "real-time" data: periodically fires one fake alert
 * so the matching camera dot lights up red, giving the impression that a stream/backend is sending.
 *
 * @param intervalMs       interval between two fake alerts (ms)
 * @param onAlert          callback that receives the new alert
 */
export function useAlertSimulator(intervalMs = 10000) {
  const started = useRef(false);

  useEffect(() => {
    if (started.current) return;
    started.current = true;

    const t = setInterval(() => {
      const alert = makeFakeAlert();
      window.dispatchEvent(
        new CustomEvent<CameraAlert>("bronze-drum:alert", { detail: alert })
      );
    }, intervalMs);

    return () => clearInterval(t);
  }, [intervalMs]);

  return null;
}