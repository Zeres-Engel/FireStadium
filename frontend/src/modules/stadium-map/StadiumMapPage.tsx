import { useEffect, useMemo, useRef, useState } from "react";
import { useNavigate } from "react-router-dom";
import type { CameraAlert, CameraState, Zone } from "./types";
import { CAMERAS, cameraById } from "./data/cameraPositions";
import { buildInitialCameraStates } from "./mock/mockAlerts";
import { useAlertSimulator } from "./mock/useAlertSimulator";
import StadiumLayout from "./components/StadiumLayout";
import CameraDot from "./components/CameraDot";
import LeftPanel from "./components/LeftPanel";
import AlertsPanel from "./components/AlertsPanel";
import BronzeLogo from "./components/BronzeLogo";
import { ChevronLeft, ChevronRight, ZoomIn, ZoomOut, RotateCcw } from "lucide-react";

// Góc nghiêng mặc định khi chưa di chuột vào
const DEFAULT_ROT = { x: 55, z: -25 };

export default function StadiumMapPage() {
  const navigate = useNavigate();
  const [cameraStates, setCameraStates] = useState<Record<string, CameraState>>(
    buildInitialCameraStates
  );
  const [clock, setClock] = useState(() => new Date());

  // Parallax 3D — theo dõi vị trí chuột trong khung map
  const wrapperRef = useRef<HTMLDivElement>(null);
  const [rot, setRot] = useState(DEFAULT_ROT);
  const [resetting, setResetting] = useState(false);

  // States for Sidebars and Zoom controls
  const [leftOpen, setLeftOpen] = useState(true);
  const [rightOpen, setRightOpen] = useState(true);
  const [zoom, setZoom] = useState(1.0);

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
    window.addEventListener("bronze-drum:alert", handler);
    return () => window.removeEventListener("bronze-drum:alert", handler);
  }, []);

  useEffect(() => {
    const el = wrapperRef.current;
    if (!el) return;

    const handleMove = (e: MouseEvent) => {
      const rect = el.getBoundingClientRect();
      const nx = (e.clientX - rect.left) / rect.width - 0.5; // -0.5..0.5
      const ny = (e.clientY - rect.top) / rect.height - 0.5;
      const nextX = DEFAULT_ROT.x - ny * 20; // 45..65, chuột xuống → nghiêng ra sau
      const nextZ = DEFAULT_ROT.z + nx * 30; // -40..-10, chuột qua phải → xoay phải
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
  }, []);

  const mapTransform = {
    transform: `rotateX(${rot.x.toFixed(1)}deg) rotateZ(${rot.z.toFixed(1)}deg) scale(${zoom.toFixed(2)})`,
  };

  const alerts = useMemo(
    () => Object.values(cameraStates).flatMap((s) => (s.alert ? [s.alert] : [])),
    [cameraStates]
  );

  // Gom các alert hoạt động theo từng zone
  const zoneAlerts = useMemo(() => {
    const map = {} as Record<Zone, CameraAlert[]>;
    for (const s of Object.values(cameraStates)) {
      if (s.alert && s.alert.state !== "resolved") {
        const cam = cameraById(s.alert.cameraId);
        if (cam) {
          if (!map[cam.zone]) {
            map[cam.zone] = [];
          }
          map[cam.zone].push(s.alert);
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
        if (cam) set.add(cam.zone);
      }
    }
    return set;
  }, [cameraStates]);

  const total = CAMERAS.length;
  const offline = CAMERAS.filter((c) => cameraStates[c.id]?.status === "offline")
    .length;

  const visibleCameras = CAMERAS;

  const goToCamera = (id: string) => navigate(`/cameras/${id}`);

  return (
    <div className="page-map">
      {/* ===== Header ===== */}
      <header className="topbar">
        <div className="topbar__left">
          <div className="brand">
            <BronzeLogo size={40} />
            <span className="brand__name">TRỐNG ĐỒNG SECURITY</span>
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

      {/* ===== Nội dung 3 Cột (Left Sidebar | Central 3D Map | Right Sidebar) ===== */}
      <main className="map-body">
        {/* Cột bên trái: Thống kê Camera & Alerts */}
        <LeftPanel
          totalCams={total}
          onlineCams={total - offline}
          alerts={alerts}
          className={leftOpen ? "" : "collapsed"}
        />

        {/* Cột giữa: Bản đồ 3D nghiêng động */}
        <section className="map-canvas">
          <div className="map-canvas__inner" ref={wrapperRef}>
            {/* Nút đóng/mở sidebar trái */}
            <button
              className={`toggle-sidebar-btn toggle-sidebar-btn--left ${leftOpen ? "" : "collapsed"}`}
              onClick={() => setLeftOpen(!leftOpen)}
              title={leftOpen ? "Collapse Left Panel" : "Expand Left Panel"}
            >
              {leftOpen ? <ChevronLeft size={18} /> : <ChevronRight size={18} />}
            </button>

            {/* Nút đóng/mở sidebar phải */}
            <button
              className={`toggle-sidebar-btn toggle-sidebar-btn--right ${rightOpen ? "" : "collapsed"}`}
              onClick={() => setRightOpen(!rightOpen)}
              title={rightOpen ? "Collapse Right Panel" : "Expand Right Panel"}
            >
              {rightOpen ? <ChevronRight size={18} /> : <ChevronLeft size={18} />}
            </button>

            {/* Bảng điều khiển Zoom */}
            <div className="zoom-controls">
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
              className={`iso-map-wrapper ${resetting ? "resetting" : ""}`}
              style={mapTransform}
            >
              <StadiumLayout alertZones={alertZones} zoneAlerts={zoneAlerts}>
                {visibleCameras.map((c) => (
                  <CameraDot
                    key={c.id}
                    camera={c}
                    state={cameraStates[c.id] ?? { status: "online" }}
                    layerZ={10}
                    onClick={goToCamera}
                  />
                ))}
              </StadiumLayout>
            </div>
          </div>

          <p className="map-hint">
            ⟳ Hover to rotate map in 3D. Click any camera dot to open live view.
          </p>
        </section>

        {/* Cột bên phải: Thống kê sự cố thời gian thực */}
        <AlertsPanel
          alerts={alerts}
          onGoToCamera={goToCamera}
          className={rightOpen ? "" : "collapsed"}
        />
      </main>
    </div>
  );
}
