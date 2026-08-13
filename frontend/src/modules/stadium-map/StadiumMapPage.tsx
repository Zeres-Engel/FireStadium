import { useEffect, useMemo, useState } from "react";
import { useNavigate } from "react-router-dom";
import type { CameraAlert, CameraState, Zone } from "./types";
import { CAMERAS, ZONES, cameraById } from "./data/cameraPositions";
import { buildInitialCameraStates } from "./mock/mockAlerts";
import { useAlertSimulator } from "./mock/useAlertSimulator";
import StadiumLayout from "./components/StadiumLayout";
import CameraDot from "./components/CameraDot";
import AlertsPanel from "./components/AlertsPanel";

export default function StadiumMapPage() {
  const navigate = useNavigate();
  const [cameraStates, setCameraStates] = useState<Record<string, CameraState>>(
    buildInitialCameraStates
  );
  const [zoneFilter, setZoneFilter] = useState<Zone | "All">("All");
  const [clock, setClock] = useState(() => new Date());

  useAlertSimulator(10000);

  // đồng hồ hiển thị
  useEffect(() => {
    const t = setInterval(() => setClock(new Date()), 1000);
    return () => clearInterval(t);
  }, []);

  // lắng nghe alert giả từ simulator → làm camera tương ứng "sáng lên"
  useEffect(() => {
    const handler = (e: Event) => {
      const alert = (e as CustomEvent<CameraAlert>).detail;
      setCameraStates((prev) => ({
        ...prev,
        [alert.cameraId]: { status: "online", alert },
      }));
    };
    window.addEventListener("stadium:alert", handler);
    return () => window.removeEventListener("stadium:alert", handler);
  }, []);

  const alerts = useMemo(
    () => Object.values(cameraStates).flatMap((s) => (s.alert ? [s.alert] : [])),
    [cameraStates]
  );

  const alertZones = useMemo(() => {
    const set = new Set<Zone>();
    for (const s of Object.values(cameraStates)) {
      if (s.alert) {
        const cam = cameraById(s.alert.cameraId);
        if (cam) set.add(cam.zone);
      }
    }
    return set;
  }, [cameraStates]);

  const total = CAMERAS.length;
  const offline = CAMERAS.filter((c) => cameraStates[c.id]?.status === "offline")
    .length;
  const activeAlerts = alerts.filter((a) => a.state !== "resolved").length;

  const visibleCameras =
    zoneFilter === "All"
      ? CAMERAS
      : CAMERAS.filter((c) => c.zone === zoneFilter);

  const goToCamera = (id: string) => navigate(`/cameras/${id}`);

  return (
    <div className="page-map">
      {/* ===== Header ===== */}
      <header className="topbar">
        <div className="topbar__left">
          <div className="brand">
            <span className="brand__logo">🏟️</span>
            <span className="brand__name">FireStadium</span>
          </div>
          <span className="topbar__divider" />
          <h1 className="topbar__title">Stadium Map</h1>
        </div>

        <div className="topbar__right">
          <button
            className={`chip ${zoneFilter === "All" ? "chip--active" : ""}`}
            onClick={() => setZoneFilter("All")}
          >
            All
          </button>
          {ZONES.map(({ zone }) => (
            <button
              key={zone}
              className={`chip ${zoneFilter === zone ? "chip--active" : ""}`}
              onClick={() => setZoneFilter(zone)}
            >
              {zone}
            </button>
          ))}
          <div className="topbar__gap" />
          <div className="status-pill status-pill--live">
            <span className="status-pill__dot" />
            LIVE
          </div>
          <span className="topbar__clock">
            {clock.toLocaleTimeString([], {
              hour: "2-digit",
              minute: "2-digit",
              second: "2-digit",
            })}
          </span>
        </div>
      </header>

      {/* ===== Nội dung ===== */}
      <main className="map-body">
        <section className="map-canvas">
          <div className="map-stats">
            <div className="stat">
              <span className="stat__val">{total}</span>
              <span className="stat__label">Cameras</span>
            </div>
            <div className="stat">
              <span className="stat__val stat__val--green">
                {total - offline}
              </span>
              <span className="stat__label">Online</span>
            </div>
            <div className="stat">
              <span className="stat__val stat__val--red">{activeAlerts}</span>
              <span className="stat__label">Alerts</span>
            </div>
          </div>

          <div className="map-canvas__inner">
            <StadiumLayout alertZones={alertZones}>
              {visibleCameras.map((c) => (
                <CameraDot
                  key={c.id}
                  camera={c}
                  state={cameraStates[c.id] ?? { status: "online" }}
                  onClick={goToCamera}
                />
              ))}
            </StadiumLayout>
          </div>

          <p className="map-hint">
            ⟳ Click any camera dot to open live view. Simulated stream alerts fire
            every ~10s.
          </p>
        </section>

        <AlertsPanel alerts={alerts} onGoToCamera={goToCamera} />
      </main>
    </div>
  );
}