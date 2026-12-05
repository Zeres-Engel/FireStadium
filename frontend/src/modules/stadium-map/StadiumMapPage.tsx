import { useEffect, useMemo, useRef, useState } from "react";
import { useNavigate } from "react-router-dom";
import type { CameraAlert, CameraState, Zone } from "./types";
import { CAMERAS, cameraById } from "./data/cameraPositions";
import { buildInitialCameraStates } from "./mock/mockAlerts";
import { useAlertSimulator } from "./mock/useAlertSimulator";
import { useBackendAlerts } from "./mock/useBackendAlerts";
import StadiumLayout from "./components/StadiumLayout";
import LeftPanel from "./components/LeftPanel";
import AlertsPanel from "./components/AlertsPanel";
import BronzeLogo from "./components/BronzeLogo";
import { ChevronLeft, ChevronRight, ZoomIn, ZoomOut, RotateCcw, Box, Grid3X3 } from "lucide-react";

// Default tilt angle before the mouse enters
const DEFAULT_ROT = { x: 55, z: -25 };

export default function StadiumMapPage() {
  const navigate = useNavigate();
  const [cameraStates, setCameraStates] = useState<Record<string, CameraState>>(
    buildInitialCameraStates
  );
  const [clock, setClock] = useState(() => new Date());

  // 3D parallax — track the mouse position inside the map frame
  const wrapperRef = useRef<HTMLDivElement>(null);
  const [rot, setRot] = useState(DEFAULT_ROT);
  const [resetting, setResetting] = useState(false);

  // States for Sidebars and Zoom controls
  const [leftOpen, setLeftOpen] = useState(true);
  const [rightOpen, setRightOpen] = useState(true);
  const [zoom, setZoom] = useState(1.0);

  // Display mode: flat 2D (click the drum body to switch) / tilted 3D
  const [is2D, setIs2D] = useState(false);

  useAlertSimulator(10000);
  useBackendAlerts();

  // displayed clock
  useEffect(() => {
    const t = setInterval(() => setClock(new Date()), 1000);
    return () => clearInterval(t);
  }, []);

  // listen for fake alerts from the simulator → make the matching camera "light up"
  useEffect(() => {
    const handler = (e: Event) => {
      const alert = (e as CustomEvent<CameraAlert>).detail;
      setCameraStates((prev) => ({
        ...prev,
        [alert.cameraId]: { status: "online", alert },
      }));
    };
    window.addEventListener("bronze-drum:alert", handler);
    return () => window.removeEventListener("bronze-drum:alert", handler);
  }, []);

  useEffect(() => {
    const el = wrapperRef.current;
    if (!el) return;

    const handleMove = (e: MouseEvent) => {
      if (is2D) return;
      const rect = el.getBoundingClientRect();
      const nx = (e.clientX - rect.left) / rect.width - 0.5; // -0.5..0.5
      const ny = (e.clientY - rect.top) / rect.height - 0.5;
      const nextX = DEFAULT_ROT.x - ny * 20; // 45..65, mouse down → tilt backward
      const nextZ = DEFAULT_ROT.z + nx * 30; // -40..-10, mouse right → rotate right
      setResetting(false);
      setRot({ x: nextX, z: nextZ });
    };

    const handleLeave = () => {
      setResetting(true);
      setRot(DEFAULT_ROT);
    };

    el.addEventListener("mousemove", handleMove);
    el.addEventListener("mouseleave", handleLeave);
    return () => {
      el.removeEventListener("mousemove", handleMove);
      el.removeEventListener("mouseleave", handleLeave);
    };
  }, [is2D]);

  const mapTransform = {
    transform: is2D
      ? `rotateX(0deg) rotateZ(0deg) scale(${zoom.toFixed(2)})`
      : `rotateX(${rot.x.toFixed(1)}deg) rotateZ(${rot.z.toFixed(1)}deg) scale(${zoom.toFixed(2)})`,
  };

  const alerts = useMemo(
    () => Object.values(cameraStates).flatMap((s) => (s.alert ? [s.alert] : [])),
    [cameraStates]
  );

  // Group active alerts by zone
  const zoneAlerts = useMemo(() => {
    const map = {} as Record<Zone, CameraAlert[]>;
    for (const s of Object.values(cameraStates)) {
      const a = s.alert;
      if (a && a.state !== "resolved") {
        const cam = cameraById(a.cameraId);
        if (cam) {
          cam.zones.forEach((zone) => {
            if (!map[zone]) {
              map[zone] = [];
            }
            map[zone].push(a);
          });
        }
      }
    }
    return map;
  }, [cameraStates]);

  const alertZones = useMemo(() => {
    const set = new Set<Zone>();
    for (const s of Object.values(cameraStates)) {
      if (s.alert) {
        const cam = cameraById(s.alert.cameraId);
        if (cam) cam.zones.forEach((zone) => set.add(zone));
      }
    }
    return set;
  }, [cameraStates]);

  const total = CAMERAS.length;
  const offline = CAMERAS.filter((c) => cameraStates[c.id]?.status === "offline")
    .length;

  const goToCamera = (id: string) => navigate(`/cameras/${id}`);

  // When a Zone on the map is clicked → open the page showing all cameras of that area
  const goToZone = (zone: Zone) => navigate(`/zones/${encodeURIComponent(zone)}`);

  return (
    <div className="page-map">
      {/* ===== Header ===== */}
      <header className="topbar">
        <div className="topbar__left">
          <div className="brand">
            <BronzeLogo size={40} />
            <span className="brand__name">TRỐNG ĐỒNG STADIUM</span>
          </div>
          <span className="topbar__divider" />
          <h1 className="topbar__title">Stadium Dashboard</h1>
        </div>

        <div className="topbar__right">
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

      {/* ===== 3-column content (Left Sidebar | Central 3D Map | Right Sidebar) ===== */}
      <main className="map-body">
        {/* Left column: Camera & Alerts statistics */}
        <LeftPanel
          totalCams={total}
          onlineCams={total - offline}
          alerts={alerts}
          className={leftOpen ? "" : "collapsed"}
        />

        {/* Middle column: dynamically tilting 3D map */}
        <section className="map-canvas">
          <div className="map-canvas__inner" ref={wrapperRef}>
            {/* Toggle button for the left sidebar */}
            <button
              className={`toggle-sidebar-btn toggle-sidebar-btn--left ${leftOpen ? "" : "collapsed"}`}
              onClick={() => setLeftOpen(!leftOpen)}
              title={leftOpen ? "Collapse Left Panel" : "Expand Left Panel"}
            >
              {leftOpen ? <ChevronLeft size={18} /> : <ChevronRight size={18} />}
            </button>

            {/* Toggle button for the right sidebar */}
            <button
              className={`toggle-sidebar-btn toggle-sidebar-btn--right ${rightOpen ? "" : "collapsed"}`}
              onClick={() => setRightOpen(!rightOpen)}
              title={rightOpen ? "Collapse Right Panel" : "Expand Right Panel"}
            >
              {rightOpen ? <ChevronRight size={18} /> : <ChevronLeft size={18} />}
            </button>

            {/* Zoom control panel */}
            <div className="zoom-controls">
              <button
                className={`zoom-btn map-mode-btn ${is2D ? "map-mode-btn--active" : ""}`}
                onClick={() => setIs2D((v) => !v)}
                title={is2D ? "Chuyển về chế độ 3D" : "Chuyển về chế độ 2D"}
              >
                {is2D ? <Grid3X3 size={16} /> : <Box size={16} />}
              </button>
              <span className="zoom-value map-mode-label">
                {is2D ? "2D" : "3D"}
              </span>
              <button
                className="zoom-btn"
                onClick={() => setZoom((z) => Math.min(1.8, z + 0.1))}
                title="Zoom In"
              >
                <ZoomIn size={16} />
              </button>
              <span className="zoom-value">{Math.round(zoom * 100)}%</span>
              <button
                className="zoom-btn"
                onClick={() => setZoom((z) => Math.max(0.6, z - 0.1))}
                title="Zoom Out"
              >
                <ZoomOut size={16} />
              </button>
              <button
                className="zoom-btn reset-btn"
                onClick={() => setZoom(1.0)}
                title="Reset Zoom"
              >
                <RotateCcw size={14} />
              </button>
            </div>

            <div
              className={`iso-map-wrapper ${resetting ? "resetting" : ""} ${is2D ? "iso-map-wrapper--2d" : ""}`}
              style={mapTransform}
            >
              <StadiumLayout
                alertZones={alertZones}
                zoneAlerts={zoneAlerts}
                onZoneSelect={goToZone}
                is2D={is2D}
                onDrumClick={() => setIs2D((v) => !v)}
              />
            </div>
          </div>

          <p className="map-hint">
            ⟳ Hover to rotate map in 3D. Click [OPEN STREAM] on sidebar to view camera.
          </p>
        </section>

        {/* Right column: real-time incident statistics */}
        <AlertsPanel
          alerts={alerts}
          onGoToCamera={goToCamera}
          className={rightOpen ? "" : "collapsed"}
        />
      </main>
    </div>
  );
}
