import { useEffect } from "react";
import type { CameraAlert } from "../types";
import { cameraById } from "../data/cameraPositions";

/**
 * Receives real alerts from the backend (SSE /api/stream) and re-dispatches the same
 * "bronze-drum:alert" event the pages already listen to — so nothing else needs to change.
 *
 * The backend manages 966 cameras, while the map currently draws only 40 (cam-001..040),
 * so alerts from cameras not on the map are ignored here.
 * EventSource reconnects automatically when the connection is lost.
 */
export function useBackendAlerts() {
  useEffect(() => {
    const es = new EventSource("/api/stream");
    es.addEventListener("alert", (e) => {
      const alert = JSON.parse((e as MessageEvent).data) as CameraAlert;
      if (!cameraById(alert.cameraId)) return;
      window.dispatchEvent(
        new CustomEvent<CameraAlert>("bronze-drum:alert", { detail: alert })
      );
    });
    return () => es.close();
  }, []);
}
