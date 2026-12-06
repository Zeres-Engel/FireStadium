import { useMemo, useState } from "react";
import { useNavigate, useParams } from "react-router-dom";
import type { CameraAlert, Zone } from "../types";
import { ZONES, PITCH } from "../data/cameraPositions";
import { LIVE_CAMERAS } from "../data/liveCameras";
import { useAlerts } from "../store/alertStore";
import { EvidenceThumb, useEvidence } from "./EvidenceModal";
import { Flame, Cloud, Sparkles, Grid3X3, Play } from "lucide-react";
import { alertMeta } from "../alertMeta";
import TopBar from "./TopBar";
import CameraTile from "./CameraTile";

const ZONE_SUBTITLES: Record<string, string> = {
  "Zone 1": "Radiant Sun",
  "Zone 2": "Lạc Bird Ring",
  "Zone 3": "Geometric Pattern",
  "Zone 4": "Radiant Sun",
  "Zone 5": "Lạc Bird Ring",
  "Zone 6": "Geometric Pattern",
  "Zone 7": "Radiant Sun",
  "Zone 8": "Lạc Bird Ring",
  "Zone 9": "Geometric Pattern",
  "Zone 10": "Radiant Sun",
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
 * Zone screen (Zone Detail / Multi-Cam).
 * - Left sidebar: shrunken bronze-drum mini-map + vertical list of the 10 zones.
 * - Content: alert strip + camera grid (each card shows every zone it scans).
 * Clicking a Zone on the map or sidebar -> opens the corresponding zone page.
 */
export default function ZoneDetailPage() {
  const { zoneId } = useParams<{ zoneId: string }>();
  const navigate = useNavigate();

  const current = decodeURIComponent(zoneId ?? "") as string;
  const isAllZone = current.toLowerCase().startsWith("all");

  const activeZone: Zone = !isAllZone && ALL_ZONES.includes(current as Zone) ? (current as Zone) : "Zone 1";

  // Cameras of the current zone (or all of them in overview mode)
  const cameras = useMemo(() => {
    if (isAllZone) return LIVE_CAMERAS;
    return LIVE_CAMERAS.filter((c) => c.zones.includes(activeZone));
  }, [isAllZone, activeZone]);

  // Alerts come from the backend (Kafka -> API -> SSE) through the shared store
  const { cameraStates } = useAlerts();
  const { open, modal } = useEvidence();
  const [showAllAlerts, setShowAllAlerts] = useState(false);

  // Active alerts of the current zone (by the area the cameras scan)
  const zoneAlerts = useMemo(() => {
    const set = new Set<CameraAlert>();
    for (const active of Object.values(cameraStates)) {
      if (active.alert && active.alert.state !== "resolved") {
        const cam = LIVE_CAMERAS.find((c) => c.id === active.alert!.cameraId);
        if (cam && (isAllZone || cam.zones.includes(activeZone))) {
          set.add(active.alert);
        }
      }
    }
    return Array.from(set);
  }, [cameraStates, isAllZone, activeZone]);

  // List of all zones with an incident across the whole stadium (to show red on the mini-map and sidebar)
  const alertZoneSet = useMemo(() => {
    const set = new Set<Zone>();
    for (const active of Object.values(cameraStates)) {
      if (active.alert && active.alert.state !== "resolved") {
        const cam = LIVE_CAMERAS.find((c) => c.id === active.alert!.cameraId);
        if (cam) {
          cam.zones.forEach((z) => set.add(z));
        }
      }
    }
    return set;
  }, [cameraStates]);

  return (
    <div className="page-detail">
      <TopBar back title={isAllZone ? "Whole Stadium Overview" : `${activeZone}`} />

      <main className="zone-page">
        {/* ===== Left sidebar: mini-map + vertical zone list ===== */}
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
                    <title>{z.zone}{isAlert ? " — INCIDENT IN PROGRESS" : ""}</title>
                  </polygon>
                );
              })}
              {/* Pitch */}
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
              {isAllZone ? "Whole stadium" : activeZone}
            </span>
          </div>

          <nav className="zone-nav">
            <button
              className={`zone-nav-item ${isAllZone ? "zone-nav-item--active" : ""}`}
              onClick={() => navigate(`/zones/${encodeURIComponent("all")}`)}
            >
              <Grid3X3 size={16} />
              <span className="zone-nav-item__name">All Cameras</span>
              <span className="zone-nav-item__count">{LIVE_CAMERAS.length}</span>
            </button>
            {ALL_ZONES.map((z) => {
              const isActive = !isAllZone && z === activeZone;
              const isAlert = alertZoneSet.has(z);
              const count = LIVE_CAMERAS.filter((c) => c.zones.includes(z)).length;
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

        {/* ===== Main content ===== */}
        <section className="zone-content">
          <div className="zone-detail__header">
            <div>
              <h2 className="zone-detail__title">
                {isAllZone ? (
                  <>Whole Stadium Overview</>
                ) : (
                  <>
                    Zone: <em>{activeZone}</em>
                    {ZONE_SUBTITLES[activeZone] && (
                      <small> · {ZONE_SUBTITLES[activeZone]}</small>
                    )}
                  </>
                )}
              </h2>
              <p className="zone-detail__sub">
                {cameras.length} {cameras.length === 1 ? "camera" : "cameras"} · click a camera to open the player with its detection timeline
              </p>
            </div>
          </div>

          <div className="zone-summary">
            <span className="zone-summary__chip"><strong>{cameras.length}</strong>{cameras.length === 1 ? "camera" : "cameras"}</span>
            <span className={`zone-summary__chip ${zoneAlerts.length ? "zone-summary__chip--alert" : ""}`}>
              <strong>{zoneAlerts.length}</strong>active {zoneAlerts.length === 1 ? "incident" : "incidents"}
            </span>
          </div>

          {/* Incident alert strip */}
          <div className="alert-strip">
            <span className="alert-strip__title">Incident alerts</span>
            {zoneAlerts.length === 0 ? (
              <span className="alert-strip__empty">No incidents in progress.</span>
            ) : (
              <div className="alert-strip__list">
                {(showAllAlerts ? zoneAlerts : zoneAlerts.slice(0, 3)).map((a) => {
                  const cam = LIVE_CAMERAS.find((c) => c.id === a.cameraId);
                  return (
                    <div key={a.id} className={`alert-strip__item alert-strip__item--${a.type}`}>
                      {a.type === "fire" ? <Flame size={15} /> : a.type === "flare" ? <Sparkles size={15} /> : <Cloud size={15} />}
                      <strong>{alertMeta(a.type).label}</strong>
                      <span>{Math.round(a.confidence * 100)}%</span>
                      <span>·</span>
                      <span>{cam?.name}</span>
                      <span className="alert-strip__zone">({cam?.zones.join(", ")})</span>
                      <button className="alert-strip__thumb" onClick={() => open(a)} title="Open evidence">
                        <EvidenceThumb alert={a} />
                      </button>
                      <span className="alert-strip__state">{a.state === "handling" ? "Handling" : "Unhandled"}</span>
                      <button
                        className="alert-strip__open"
                        onClick={() => navigate(`/cameras/${a.cameraId}`)}
                        title="Open live view"
                      >
                        <Play size={13} /> View
                      </button>
                    </div>
                  );
                })}
                {zoneAlerts.length > 3 && (
                  <button className="alert-strip__more" onClick={() => setShowAllAlerts((v) => !v)}>
                    {showAllAlerts ? "Show fewer" : `Show all ${zoneAlerts.length} incidents`}
                  </button>
                )}
              </div>
            )}
          </div>

          {/* Camera grid */}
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
                    <CameraTile cameraId={cam.id} />
                    {alert && (
                      <span className={`cam-card__incident cam-card__incident--${alert.type}`}>
                        ⚠ INCIDENT · {alertMeta(alert.type).label}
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
      {modal}
    </div>
  );
}