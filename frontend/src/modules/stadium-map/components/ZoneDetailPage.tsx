import { useEffect, useMemo, useState } from "react";
import { useNavigate, useParams } from "react-router-dom";
import type { CameraAlert, CameraState, Zone } from "../types";
import { CAMERAS, ZONES, PITCH } from "../data/cameraPositions";
import { buildInitialCameraStates } from "../mock/mockAlerts";
import BronzeLogo from "./BronzeLogo";
import { ChevronLeft, Flame, Cloud, Grid3X3, Play } from "lucide-react";

const ZONE_SUBTITLES: Record<string, string> = {
  "Zone 1": "Mặt trời tỏa sáng",
  "Zone 2": "Vòng chim Lạc",
  "Zone 3": "Hoa văn hình học",
  "Zone 4": "Mặt trời tỏa sáng",
  "Zone 5": "Vòng chim Lạc",
  "Zone 6": "Hoa văn hình học",
  "Zone 7": "Mặt trời tỏa sáng",
  "Zone 8": "Vòng chim Lạc",
  "Zone 9": "Hoa văn hình học",
  "Zone 10": "Mặt trời tỏa sáng",
};

const ALL_ZONES: Zone[] = ZONES.map((z) => z.zone);

function parsePts(points: string): [number, number][] {
  return points
    .trim()
    .split(/\s+/)
    .map((p) => {
      const [x, y] = p.split(",").map(Number);
      return [x, y] as [number, number];
    });
}

/**
 * Màn hình khu vực (Zone Detail / Multi-Cam).
 * - Sidebar trái: mini-map trống đồng thu nhỏ + danh sách 10 zone dọc.
 * - Nội dung: strip cảnh báo + lưới camera (mỗi card hiển thị tất cả zone nó quét).
 * Nhấn vào một Zone trên bản đồ hoặc sidebar -> vào trang khu vực tương ứng.
 */
export default function ZoneDetailPage() {
  const { zoneId } = useParams<{ zoneId: string }>();
  const navigate = useNavigate();

  const current = decodeURIComponent(zoneId ?? "") as string;
  const isAllZone = current.toLowerCase().startsWith("all");

  const activeZone: Zone = !isAllZone && ALL_ZONES.includes(current as Zone) ? (current as Zone) : "Zone 1";

  // Camera của khu vực hiện tại (hoặc tất cả khi ở chế độ xem chung)
  const cameras = useMemo(() => {
    if (isAllZone) return CAMERAS;
    return CAMERAS.filter((c) => c.zones.includes(activeZone));
  }, [isAllZone, activeZone]);

  // --- Trạng thái camera theo thời gian thực (lắng nghe alert giả từ simulator) ---
  const [cameraStates, setCameraStates] = useState<Record<string, CameraState>>(
    buildInitialCameraStates
  );

  useEffect(() => {
    const handler = (e: Event) => {
      const alert = (e as CustomEvent<CameraAlert>).detail;
      if (!alert?.cameraId) return;
      setCameraStates((prev) => ({
        ...prev,
        [alert.cameraId]: { status: "online", alert },
      }));
    };
    window.addEventListener("bronze-drum:alert", handler);
    return () => window.removeEventListener("bronze-drum:alert", handler);
  }, []);

  // Alert active của zone hiện tại (theo vùng camera quét)
  const zoneAlerts = useMemo(() => {
    const set = new Set<CameraAlert>();
    for (const active of Object.values(cameraStates)) {
      if (active.alert && active.alert.state !== "resolved") {
        const cam = CAMERAS.find((c) => c.id === active.alert!.cameraId);
        if (cam && (isAllZone || cam.zones.includes(activeZone))) {
          set.add(active.alert);
        }
      }
    }
    return Array.from(set);
  }, [cameraStates, isAllZone, activeZone]);

  // Danh sách tất cả các zone đang có sự cố trên toàn sân (để hiển thị màu đỏ trên mini-map và sidebar)
  const alertZoneSet = useMemo(() => {
    const set = new Set<Zone>();
    for (const active of Object.values(cameraStates)) {
      if (active.alert && active.alert.state !== "resolved") {
        const cam = CAMERAS.find((c) => c.id === active.alert!.cameraId);
        if (cam) {
          cam.zones.forEach((z) => set.add(z));
        }
      }
    }
    return set;
  }, [cameraStates]);

  return (
    <div className="page-detail">
      <header className="topbar">
        <div className="topbar__left">
          <button className="back-btn" onClick={() => navigate(-1)}>
            <ChevronLeft size={16} /> Back
          </button>
          <div className="brand">
            <BronzeLogo size={34} />
            <span className="brand__name">TRỐNG ĐỒNG STADIUM</span>
          </div>
          <span className="topbar__divider" />
          <h1 className="topbar__title">
            {isAllZone ? "Tổng quan Toàn Sân" : `${activeZone}`}
          </h1>
        </div>
      </header>

      <main className="zone-page">
        {/* ===== Sidebar trái: mini-map + list zone dọc ===== */}
        <aside className="zone-sidebar">
          <div className="zone-minimap">
            <svg viewBox="0 0 1000 720" className="zone-minimap__svg">
              {/* 10 zone */}
              {ZONES.map((z) => {
                const isActive = isAllZone || z.zone === activeZone;
                const isAlert = alertZoneSet.has(z.zone);
                const pts = parsePts(z.points);
                return (
                  <polygon
                    key={z.zone}
                    points={pts.map((p) => p.join(",")).join(" ")}
                    fill={isAlert ? "rgba(214,69,65,0.72)" : isActive ? "rgba(233,196,106,0.5)" : "rgba(27,18,12,0.9)"}
                    stroke={isAlert ? "#ff5a52" : isActive ? "#e9c46a" : "#2f1f14"}
                    strokeWidth={isAlert ? 2.5 : isActive ? 2.5 : 1}
                    className={`zone-minimap__poly ${isAlert ? "zone-minimap__poly--alert" : ""}`}
                    onClick={() => navigate(`/zones/${encodeURIComponent(z.zone)}`)}
                    style={{ cursor: "pointer" }}
                  >
                    <title>{z.zone}{isAlert ? " — ĐANG CÓ SỰ CỐ" : ""}</title>
                  </polygon>
                );
              })}
              {/* Sân cỏ */}
              <rect
                x={PITCH.x}
                y={PITCH.y}
                width={PITCH.w}
                height={PITCH.h}
                rx={12}
                fill="rgba(35,47,18,0.95)"
                stroke="#6e8a3a"
                strokeWidth={2}
                pointerEvents="none"
              />
            </svg>
            <span className="zone-minimap__label">
              {isAllZone ? "Toàn sân" : activeZone}
            </span>
          </div>

          <nav className="zone-nav">
            <button
              className={`zone-nav-item ${isAllZone ? "zone-nav-item--active" : ""}`}
              onClick={() => navigate(`/zones/${encodeURIComponent("all")}`)}
            >
              <Grid3X3 size={16} />
              <span className="zone-nav-item__name">All Cameras</span>
              <span className="zone-nav-item__count">{CAMERAS.length}</span>
            </button>
            {ALL_ZONES.map((z) => {
              const isActive = !isAllZone && z === activeZone;
              const isAlert = alertZoneSet.has(z);
              const count = CAMERAS.filter((c) => c.zones.includes(z)).length;
              return (
                <button
                  key={z}
                  className={`zone-nav-item ${isActive ? "zone-nav-item--active" : ""} ${isAlert ? "zone-nav-item--alert" : ""}`}
                  onClick={() => navigate(`/zones/${encodeURIComponent(z)}`)}
                  title={ZONE_SUBTITLES[z]}
                >
                  <span className={`zone-nav-item__dot ${isAlert ? "zone-nav-item__dot--alert" : ""}`} />
                  <span className="zone-nav-item__name">{z.replace("Zone ", "Zone ")}</span>
                  <span className="zone-nav-item__count">{count}</span>
                </button>
              );
            })}
          </nav>
        </aside>

        {/* ===== Nội dung chính ===== */}
        <section className="zone-content">
          <div className="zone-detail__header">
            <div>
              <h2 className="zone-detail__title">
                {isAllZone ? (
                  <>Tổng quan Toàn Sân</>
                ) : (
                  <>
                    Khu vực: <em>{activeZone}</em>
                    {ZONE_SUBTITLES[activeZone] && (
                      <small> · {ZONE_SUBTITLES[activeZone]}</small>
                    )}
                  </>
                )}
              </h2>
              <p className="zone-detail__sub">
                {cameras.length} camera đang quan sát khu vực này — click để mở live view
              </p>
            </div>
          </div>

          {/* Strip cảnh báo sự cố */}
          <div className="alert-strip">
            <span className="alert-strip__title">Thông báo sự cố</span>
            {zoneAlerts.length === 0 ? (
              <span className="alert-strip__empty">Không có sự cố đang diễn ra.</span>
            ) : (
              <div className="alert-strip__list">
                {zoneAlerts.map((a) => {
                  const cam = CAMERAS.find((c) => c.id === a.cameraId);
                  const fire = a.type === "fire";
                  return (
                    <div key={a.id} className={`alert-strip__item ${fire ? "alert-strip__item--fire" : "alert-strip__item--smoke"}`}>
                      {fire ? <Flame size={15} /> : <Cloud size={15} />}
                      <strong>{a.type.toUpperCase()}</strong>
                      <span>{Math.round(a.confidence * 100)}%</span>
                      <span>·</span>
                      <span>{cam?.name}</span>
                      <span className="alert-strip__zone">({cam?.zones.join(", ")})</span>
                      <span className="alert-strip__state">{a.state === "handling" ? "Đang xử lý" : "Chưa xử lý"}</span>
                      <button
                        className="alert-strip__open"
                        onClick={() => navigate(`/cameras/${a.cameraId}`)}
                        title="Mở live view"
                      >
                        <Play size={13} /> Xem
                      </button>
                    </div>
                  );
                })}
              </div>
            )}
          </div>

          {/* Lưới camera */}
          <div className="zone-grid">
            {cameras.map((cam) => {
              const st = cameraStates[cam.id] ?? { status: "online" };
              const alert = st.alert;
              return (
                <button
                  key={cam.id}
                  className="cam-card"
                  onClick={() => navigate(`/cameras/${cam.id}`)}
                >
                  <div className="cam-card__video">
                    <video className="cam-card__video-el" muted loop autoPlay playsInline>
                      <source src="https://www.w3schools.com/html/mov_bbb.mp4" type="video/mp4" />
                    </video>
                    {(alert?.type === "fire" || alert?.type === "smoke") && (
                      <span className={`cam-card__alert ${alert.type === "fire" ? "cam-card__alert--fire" : "cam-card__alert--smoke"}`}>
                        {alert.type === "fire" ? "🔥" : "☁️"} {alert.type.toUpperCase()}{" "}
                        {Math.round(alert.confidence * 100)}%
                      </span>
                    )}
                    <span className="cam-card__corner">{cam.id}</span>
                  </div>
                  <div className="cam-card__meta">
                    <span className="cam-card__name">{cam.id}</span>
                    <div className="cam-card__zones">
                      {cam.zones.map((z) => (
                        <span key={z} className={`cam-card__zone-tag ${z === activeZone ? "cam-card__zone-tag--active" : ""}`}>
                          {z.replace("Zone ", "Z")}
                        </span>
                      ))}
                    </div>
                    <span className="status-pill status-pill--live">
                      <span className="status-pill__dot" /> LIVE
                    </span>
                  </div>
                </button>
              );
            })}
          </div>
        </section>
      </main>
    </div>
  );
}