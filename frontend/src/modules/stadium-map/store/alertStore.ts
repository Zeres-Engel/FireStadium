/**
 * Single source of truth for alerts in the UI. Every alert comes from the backend, i.e. it travelled
 * simulated core engine -> Kafka (fs.detections) -> fs_api -> SSE (/api/stream); nothing is made up in the browser.
 * One EventSource for the whole app, plus an initial fetch so navigating between pages never loses state.
 */
import { useSyncExternalStore } from "react";
import type { CameraAlert, CameraState } from "../types";
import { LIVE_CAMERAS } from "../data/liveCameras";

/** An alert counts as "active" for 3 minutes (unless resolved earlier); older ones stay in the history. */
export const ACTIVE_WINDOW_MS = 3 * 60 * 1000;

interface Snapshot {
  all: CameraAlert[]; // newest first, everything we know (history)
  active: CameraAlert[]; // newest first, not resolved and recent
  cameraStates: Record<string, CameraState>; // one entry per camera that exists in the demo, latest active alert attached
  connected: boolean;
}

const byId = new Map<string, CameraAlert>();
const listeners = new Set<() => void>();
let connected = false;
let started = false;
let snapshot: Snapshot = { all: [], active: [], cameraStates: {}, connected: false };

function rebuild() {
  const all = [...byId.values()].sort((a, b) => b.detectedAt.localeCompare(a.detectedAt));
  const now = Date.now();
  const active = all.filter((a) => a.state !== "resolved" && now - Date.parse(a.detectedAt) < ACTIVE_WINDOW_MS);
  const cameraStates: Record<string, CameraState> = {};
  for (const c of LIVE_CAMERAS) cameraStates[c.id] = { status: "online" };
  for (const a of active) {
    const s = cameraStates[a.cameraId];
    if (s && !s.alert) s.alert = a; // newest first => keeps the newest
  }
  snapshot = { all, active, cameraStates, connected };
  listeners.forEach((l) => l());
}

function put(a: CameraAlert) {
  byId.set(a.id, a);
  while (byId.size > 600) byId.delete(byId.keys().next().value as string);
}

async function refetch() {
  try {
    const list = (await (await fetch("/api/alerts?limit=300")).json()) as CameraAlert[];
    list.forEach(put);
    rebuild();
  } catch {
    /* backend not reachable yet: SSE reconnect will trigger another fetch */
  }
}

function start() {
  if (started) return;
  started = true;
  void refetch();
  const es = new EventSource("/api/stream");
  es.addEventListener("alert", (e) => {
    put(JSON.parse((e as MessageEvent).data) as CameraAlert);
    rebuild();
  });
  es.onopen = () => {
    connected = true;
    void refetch();
  };
  es.onerror = () => {
    connected = false;
    rebuild();
  };
  window.setInterval(rebuild, 15000); // let alerts age out of the "active" window
}

/** Operator action: "handling" (acknowledge) or "resolved" — persisted by the backend, then reflected here. */
export async function setAlertState(id: string, state: "unhandled" | "handling" | "resolved") {
  const res = await fetch(`/api/alerts/${encodeURIComponent(id)}/state?state=${state}`, { method: "POST" });
  if (res.ok) {
    put((await res.json()) as CameraAlert);
    rebuild();
  }
}

function subscribe(l: () => void) {
  listeners.add(l);
  start();
  return () => listeners.delete(l);
}
const getSnapshot = () => snapshot;

export function useAlerts(): Snapshot {
  return useSyncExternalStore(subscribe, getSnapshot);
}
