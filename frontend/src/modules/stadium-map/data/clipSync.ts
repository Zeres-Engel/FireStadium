/**
 * The demo clips loop on the WALL CLOCK: the position in a clip is (now + phase) mod clip length. The simulated core engine
 * (backend/app/tools/replay_worker.cpp) uses the very same rule, so the alert it publishes for a frame is what a tile shows
 * at that moment. Keep `phaseOffsetMs` identical on both sides.
 */
import { boxesSrc } from "./demoVideo";

export interface Box { t: string; c: number; x: number; y: number; w: number; h: number }
export interface Track { fps: number; width: number; height: number; frames: Box[][] }

const cache = new Map<string, Promise<Track | null>>();

export function loadTrack(cameraId: string): Promise<Track | null> {
  const url = boxesSrc(cameraId);
  if (!url) return Promise.resolve(null);
  let p = cache.get(cameraId);
  if (!p) {
    p = fetch(url).then((r) => (r.ok ? (r.json() as Promise<Track>) : null)).catch(() => null);
    cache.set(cameraId, p);
  }
  return p;
}

export const clipDurationMs = (t: Track) => Math.round((t.frames.length * 1000) / t.fps);

/** Each camera runs at its own phase so alerts are spread over time instead of firing in lockstep. */
export function phaseOffsetMs(cameraId: string, durationMs: number): number {
  const n = parseInt(cameraId.replace(/\D+/g, ""), 10) || 0;
  return (n * 2711) % durationMs;
}

export function clipPositionMs(cameraId: string, t: Track, nowMs = Date.now()): number {
  const d = clipDurationMs(t);
  return (nowMs + phaseOffsetMs(cameraId, d)) % d;
}
