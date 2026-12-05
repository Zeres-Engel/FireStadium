import type { CameraAlert, CameraState } from "../types";
import { CAMERAS } from "../data/cameraPositions";

const now = new Date().toISOString();

// Preset alerts shown as soon as the page loads (2-3 red cameras).
export const PRESET_ALERTS: CameraAlert[] = [
  {
    id: "al-preset-001",
    cameraId: "cam-003",
    type: "fire",
    severity: "critical",
    confidence: 0.96,
    detectedAt: now,
    state: "unhandled",
  },
  {
    id: "al-preset-002",
    cameraId: "cam-020",
    type: "smoke",
    severity: "high",
    confidence: 0.88,
    detectedAt: now,
    state: "handling",
  },
];

// Initial state of the 40 cameras: all online, except cameras with a preset alert.
export function buildInitialCameraStates(): Record<string, CameraState> {
  const states: Record<string, CameraState> = {};
  for (const c of CAMERAS) {
    states[c.id] = { status: "online" };
  }
  for (const a of PRESET_ALERTS) {
    states[a.cameraId] = { ...states[a.cameraId], alert: a };
  }
  return states;
}