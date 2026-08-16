import { useEffect, useRef } from "react";
import type { CameraAlert } from "../types";
import { CAMERAS } from "../data/cameraPositions";

const ALERT_TYPES = ["fire", "smoke"] as const;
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
 * Giả lập dữ liệu "thời gian thực": định kỳ bắn ra 1 alert giả
 * để chấm camera tương ứng sáng đỏ lên, tạo cảm giác stream/backend đang gửi.
 *
 * @param intervalMs       khoảng thời gian giữa 2 alert giả (ms)
 * @param onAlert          callback nhận alert mới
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