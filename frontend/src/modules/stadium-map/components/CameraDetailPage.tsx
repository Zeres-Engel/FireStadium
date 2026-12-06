import { useCallback, useEffect, useMemo, useRef, useState } from "react";
import { useNavigate, useParams } from "react-router-dom";
import { Eye, EyeOff, Maximize, Pause, Play, Repeat, SkipBack, SkipForward } from "lucide-react";
import { cameraById } from "../data/cameraPositions";
import { BOXES_BURNED_IN, boxesSrc, clipName, rawSrc } from "../data/demoVideo";
import TopBar from "./TopBar";
import { alertMeta } from "../alertMeta";
import type { Track } from "../data/clipSync";
import { useAlerts } from "../store/alertStore";
import { EvidenceThumb, useEvidence } from "./EvidenceModal";

interface Segment { type: string; start: number; end: number; peak: number } // start/end in frames

const TYPES = ["fire", "smoke", "flare"] as const;
const COLORS: Record<string, string> = { fire: "#ff4d2e", smoke: "#c3ccd6", flare: "#ffd23f" };
const RATES = [0.25, 0.5, 1, 2];

const fmt = (s: number) => {
  const m = Math.floor(s / 60);
  return `${String(m).padStart(2, "0")}:${(s - m * 60).toFixed(1).padStart(4, "0")}`;
};

/** Groups consecutive detections of one class into events (gaps up to 0.6 s are bridged, <3 frames is noise). */
function deriveSegments(track: Track): Segment[] {
  const gap = Math.round(track.fps * 0.6);
  const out: Segment[] = [];
  for (const type of TYPES) {
    let cur: Segment | null = null;
    let last = -1;
    track.frames.forEach((boxes, i) => {
      const hit = boxes.filter((b) => b.t === type);
      if (!hit.length) return;
      const peak = Math.max(...hit.map((b) => b.c));
      if (cur && i - last <= gap) {
        cur.end = i;
        cur.peak = Math.max(cur.peak, peak);
      } else {
        if (cur && cur.end - cur.start >= 2) out.push(cur);
        cur = { type, start: i, end: i, peak };
      }
      last = i;
    });
    if (cur && (cur as Segment).end - (cur as Segment).start >= 2) out.push(cur);
  }
  return out.sort((a, b) => a.start - b.start);
}

/** Detection density along the clip: one row per class, brightness = best confidence in that slice of time. */
function Timeline({ track, duration, time, onSeek }: { track: Track | null; duration: number; time: number; onSeek: (t: number) => void }) {
  const ref = useRef<HTMLDivElement>(null);
  const canvas = useRef<HTMLCanvasElement>(null);
  const [hover, setHover] = useState<number | null>(null);

  useEffect(() => {
    const cv = canvas.current;
    if (!cv || !track) return;
    const dpr = window.devicePixelRatio || 1;
    const draw = () => {
      const w = cv.clientWidth, h = cv.clientHeight;
      cv.width = Math.round(w * dpr);
      cv.height = Math.round(h * dpr);
      const ctx = cv.getContext("2d")!;
      ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
      ctx.clearRect(0, 0, w, h);
      const rows = ["fire", "smoke"];
      const rh = (h - 4) / rows.length;
      const n = track.frames.length;
      rows.forEach((type, r) => {
        for (let x = 0; x < w; x++) {
          const a = Math.floor((x / w) * n), b = Math.max(a + 1, Math.floor(((x + 1) / w) * n));
          let best = 0;
          for (let i = a; i < b && i < n; i++) for (const bx of track.frames[i]) if (bx.t === type && bx.c > best) best = bx.c;
          if (best > 0) {
            ctx.globalAlpha = 0.35 + 0.65 * best;
            ctx.fillStyle = COLORS[type];
            ctx.fillRect(x, 2 + r * rh, 1, rh - 1);
          }
        }
      });
      ctx.globalAlpha = 1;
    };
    draw();
    const ro = new ResizeObserver(draw);
    ro.observe(cv);
    return () => ro.disconnect();
  }, [track]);

  const timeAt = (clientX: number) => {
    const r = ref.current!.getBoundingClientRect();
    return Math.min(1, Math.max(0, (clientX - r.left) / r.width)) * duration;
  };
  const pct = duration ? (time / duration) * 100 : 0;

  return (
    <div
      ref={ref}
      className="cd-timeline"
      onPointerDown={(e) => {
        (e.target as Element).setPointerCapture?.(e.pointerId);
        onSeek(timeAt(e.clientX));
      }}
      onPointerMove={(e) => {
        setHover(timeAt(e.clientX));
        if (e.buttons === 1) onSeek(timeAt(e.clientX));
      }}
      onPointerLeave={() => setHover(null)}
    >
      <canvas ref={canvas} className="cd-timeline__canvas" />
      <div className="cd-timeline__progress" style={{ width: `${pct}%` }} />
      <div className="cd-timeline__head" style={{ left: `${pct}%` }} />
      {hover !== null && (
        <div className="cd-timeline__tip" style={{ left: `${(hover / duration) * 100}%` }}>
          {fmt(hover)}
        </div>
      )}
      <span className="cd-timeline__row-label cd-timeline__row-label--fire">FIRE</span>
      <span className="cd-timeline__row-label cd-timeline__row-label--smoke">SMOKE</span>
    </div>
  );
}

/**
 * Camera detail: large player with a detection timeline, frame stepping, speed control, a toggleable box overlay
 * (boxes come from the per-frame JSON, drawn on a canvas in sync with the picture) and the list of detection events.
 */
export default function CameraDetailPage() {
  const { id = "" } = useParams<{ id: string }>();
  const navigate = useNavigate();
  const cam = cameraById(id);
  const src = rawSrc(id);

  const videoRef = useRef<HTMLVideoElement>(null);
  const overlayRef = useRef<HTMLCanvasElement>(null);
  const stageRef = useRef<HTMLDivElement>(null);
  const [track, setTrack] = useState<Track | null>(null);
  const [time, setTime] = useState(0);
  const [duration, setDuration] = useState(0);
  const [playing, setPlaying] = useState(true);
  const [rate, setRate] = useState(1);
  const [loop, setLoop] = useState(true);
  const [showBoxes, setShowBoxes] = useState(true);

  const fps = track?.fps ?? 30;
  const frameIdx = track ? Math.min(track.frames.length - 1, Math.max(0, Math.floor(time * fps + 1e-3))) : 0;
  const current = track?.frames[frameIdx] ?? [];
  const segments = useMemo(() => (track ? deriveSegments(track) : []), [track]);

  useEffect(() => {
    const url = boxesSrc(id);
    if (!url) return;
    let off = false;
    fetch(url).then((r) => r.json()).then((j: Track) => !off && setTrack(j)).catch(() => undefined);
    return () => { off = true; };
  }, [id]);

  // follow the picture: the callback fires once per presented frame (falls back to rAF)
  useEffect(() => {
    const v = videoRef.current;
    if (!v) return;
    let stop = false;
    let h = 0;
    const tick = (_now?: number, meta?: { mediaTime: number }) => {
      if (stop) return;
      setTime(meta ? meta.mediaTime : v.currentTime);
      h = v.requestVideoFrameCallback ? v.requestVideoFrameCallback(tick) : requestAnimationFrame(() => tick());
    };
    tick();
    return () => {
      stop = true;
      if (v.cancelVideoFrameCallback) v.cancelVideoFrameCallback(h); else cancelAnimationFrame(h);
    };
  }, [src]);

  // paint the boxes of the current frame (object-fit: contain => the picture rect is computed from the video size)
  useEffect(() => {
    const cv = overlayRef.current, v = videoRef.current;
    if (!cv || !v) return;
    const dpr = window.devicePixelRatio || 1;
    const cw = cv.clientWidth, ch = cv.clientHeight;
    if (cv.width !== Math.round(cw * dpr) || cv.height !== Math.round(ch * dpr)) {
      cv.width = Math.round(cw * dpr);
      cv.height = Math.round(ch * dpr);
    }
    const ctx = cv.getContext("2d")!;
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.clearRect(0, 0, cw, ch);
    if (!showBoxes || BOXES_BURNED_IN || !v.videoWidth) return;  // burned-in boxes: nothing to draw
    const s = Math.min(cw / v.videoWidth, ch / v.videoHeight);
    const dw = v.videoWidth * s, dh = v.videoHeight * s, ox = (cw - dw) / 2, oy = (ch - dh) / 2;
    ctx.lineWidth = 2.5;
    ctx.font = "700 13px system-ui, sans-serif";
    for (const b of current) {
      const col = COLORS[b.t] ?? "#fff";
      const x = ox + b.x * dw, y = oy + b.y * dh, w = b.w * dw, h = b.h * dh;
      ctx.strokeStyle = col;
      ctx.strokeRect(x, y, w, h);
      const label = `${alertMeta(b.t).label} ${Math.round(b.c * 100)}%`;
      const tw = ctx.measureText(label).width + 10, ly = y >= 20 ? y - 20 : y;
      ctx.fillStyle = col;
      ctx.fillRect(x, ly, tw, 20);
      ctx.fillStyle = "#111";
      ctx.fillText(label, x + 5, ly + 14);
    }
  }, [current, showBoxes, time]);

  const seek = useCallback((t: number) => {
    const v = videoRef.current;
    if (!v || !duration) return;
    v.currentTime = Math.min(duration - 0.001, Math.max(0, t));
    setTime(v.currentTime);
  }, [duration]);
  const toggle = useCallback(() => {
    const v = videoRef.current;
    if (!v) return;
    if (v.paused) void v.play(); else v.pause();
  }, []);
  const step = useCallback((frames: number) => {
    const v = videoRef.current;
    if (!v) return;
    v.pause();
    seek(v.currentTime + frames / fps);
  }, [seek, fps]);

  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      if ((e.target as HTMLElement).tagName === "SELECT") return;
      const k = e.key.toLowerCase();
      if (k === " ") { e.preventDefault(); toggle(); }
      else if (k === "arrowleft") seek((videoRef.current?.currentTime ?? 0) - (e.shiftKey ? 5 : 1));
      else if (k === "arrowright") seek((videoRef.current?.currentTime ?? 0) + (e.shiftKey ? 5 : 1));
      else if (k === ",") step(-1);
      else if (k === ".") step(1);
      else if (k === "b") setShowBoxes((s) => !s);
      else if (k === "f") void stageRef.current?.requestFullscreen?.();
    };
    window.addEventListener("keydown", onKey);
    return () => window.removeEventListener("keydown", onKey);
  }, [toggle, seek, step]);

  useEffect(() => { if (videoRef.current) videoRef.current.playbackRate = rate; }, [rate]);

  // alerts the backend raised for this camera (Kafka -> API), with their evidence snapshots from MinIO
  const { all } = useAlerts();
  const { open, modal } = useEvidence();
  const camAlerts = all.filter((a) => a.cameraId === id).slice(0, 8);

  const activeSegment = segments.find((s) => frameIdx >= s.start && frameIdx <= s.end);

  return (
    <div className="page-detail">
      <TopBar back title={cam ? `${cam.name} · ${cam.zones.join(", ")}` : "Unknown camera"} />

      {!src ? (
        <main className="cd-empty">
          <h2>No footage for this camera</h2>
          <p>{id || "This camera"} is not part of the demo footage. Open one of the zone pages to see the cameras that have video.</p>
          <button className="back-btn" onClick={() => navigate("/zones/all")}>View all cameras</button>
        </main>
      ) : (
        <main className="cd-body">
          <section className="cd-main">
            <div ref={stageRef} className="cd-stage">
              <video
                ref={videoRef}
                className="cd-video"
                src={src}
                muted
                autoPlay
                playsInline
                loop={loop}
                onLoadedMetadata={(e) => setDuration(e.currentTarget.duration)}
                onPlay={() => setPlaying(true)}
                onPause={() => setPlaying(false)}
                onClick={toggle}
              />
              <canvas ref={overlayRef} className="cd-overlay" />
              <div className="cd-chip cd-chip--replay"><span className="status-pill__dot" /> REPLAY</div>
              <div className="cd-chip cd-chip--time">{fmt(time)} / {fmt(duration)}</div>
              {current.length > 0 && (
                <div className="cd-chip cd-chip--now">
                  {[...new Set(current.map((b) => b.t))].map((t) => (
                    <span key={t} className={`cd-tag cd-tag--${t}`}>
                      {alertMeta(t).emoji} {alertMeta(t).label} {Math.round(Math.max(...current.filter((b) => b.t === t).map((b) => b.c)) * 100)}%
                    </span>
                  ))}
                </div>
              )}
            </div>

            <Timeline track={track} duration={duration} time={time} onSeek={seek} />

            <div className="cd-controls">
              <button className="cd-btn" onClick={() => step(-1)} title="Previous frame ( , )"><SkipBack size={16} /></button>
              <button className="cd-btn cd-btn--primary" onClick={toggle} title="Play / pause (Space)">
                {playing ? <Pause size={18} /> : <Play size={18} />}
              </button>
              <button className="cd-btn" onClick={() => step(1)} title="Next frame ( . )"><SkipForward size={16} /></button>
              <span className="cd-controls__time">{fmt(time)} · frame {frameIdx}</span>
              <span className="cd-controls__spacer" />
              <select className="cd-select" value={rate} onChange={(e) => setRate(Number(e.target.value))} title="Playback speed">
                {RATES.map((r) => <option key={r} value={r}>{r}×</option>)}
              </select>
              <button className={`cd-btn ${loop ? "cd-btn--on" : ""}`} onClick={() => setLoop((l) => !l)} title="Loop">
                <Repeat size={16} />
              </button>
              {!BOXES_BURNED_IN && (
              <button className={`cd-btn ${showBoxes ? "cd-btn--on" : ""}`} onClick={() => setShowBoxes((s) => !s)} title="Show / hide detection boxes (B)">
                {showBoxes ? <Eye size={16} /> : <EyeOff size={16} />} <span>Boxes</span>
              </button>
              )}
              <button className="cd-btn" onClick={() => void stageRef.current?.requestFullscreen?.()} title="Fullscreen (F)">
                <Maximize size={16} />
              </button>
            </div>
          </section>

          <aside className="cd-side">
            <div className="cd-card">
              <h3>Camera</h3>
              <dl className="info-grid">
                <dt>ID</dt><dd>{cam?.name ?? id}</dd>
                <dt>Zones</dt><dd>{cam ? cam.zones.join(", ") : "—"}</dd>
                <dt>Status</dt><dd><span style={{ color: "#22c55e" }}>●</span> Online</dd>
                <dt>Resolution</dt><dd>{videoRef.current?.videoWidth ? `${videoRef.current.videoWidth} × ${videoRef.current.videoHeight}` : "—"}</dd>
                <dt>Frame rate</dt><dd>{track ? `${track.fps.toFixed(2)} fps` : "—"}</dd>
                <dt>Model</dt><dd>D-FINE-N · fire, smoke</dd>
                <dt>Source</dt><dd>{clipName(id)}</dd>
              </dl>
            </div>

            <div className="cd-card">
              <h3>This frame</h3>
              {current.length === 0 ? (
                <p className="cd-muted">Nothing detected.</p>
              ) : (
                <ul className="cd-list">
                  {[...current].sort((a, b) => b.c - a.c).map((b, i) => (
                    <li key={i}>
                      <span className={`cd-dot cd-dot--${b.t}`} />
                      <strong>{alertMeta(b.t).label}</strong>
                      <span className="cd-muted">{Math.round(b.w * 100)}% × {Math.round(b.h * 100)}% of frame</span>
                      <span className="cd-list__end">{Math.round(b.c * 100)}%</span>
                    </li>
                  ))}
                </ul>
              )}
            </div>

            <div className="cd-card cd-card--grow">
              <h3>Detection events <span className="cd-count">{segments.length}</span></h3>
              {segments.length === 0 ? (
                <p className="cd-muted">{track ? "No detections in this clip." : "Loading…"}</p>
              ) : (
                <ul className="cd-list cd-list--events">
                  {segments.map((s, i) => (
                    <li key={i} className={s === activeSegment ? "cd-active" : ""} onClick={() => seek(s.start / fps)}>
                      <span className={`cd-dot cd-dot--${s.type}`} />
                      <strong>{alertMeta(s.type).label}</strong>
                      <span className="cd-muted">{fmt(s.start / fps)} – {fmt((s.end + 1) / fps)}</span>
                      <span className="cd-list__end">peak {Math.round(s.peak * 100)}%</span>
                    </li>
                  ))}
                </ul>
              )}
            </div>

            <div className="cd-card">
              <h3>
                Alerts via Kafka <span className="cd-count">{camAlerts.length}</span>
              </h3>
              {camAlerts.length === 0 ? (
                <p className="cd-muted">No alert raised for this camera yet.</p>
              ) : (
                <ul className="cd-list cd-list--events">
                  {camAlerts.map((a) => (
                    <li key={a.id} onClick={() => open(a)}>
                      <EvidenceThumb alert={a} className="ev-thumb--tiny" />
                      <span>
                        <strong>
                          {alertMeta(a.type).label} {Math.round(a.confidence * 100)}%
                        </strong>
                        <br />
                        <span className="cd-muted">
                          {new Date(a.detectedAt).toLocaleTimeString([], { hour12: false })}
                          {a.kafka ? ` · p${a.kafka.partition} @${a.kafka.offset}` : ""}
                        </span>
                      </span>
                      <span className="cd-list__end">{a.state}</span>
                    </li>
                  ))}
                </ul>
              )}
            </div>

            <p className="cd-keys">
              <kbd>Space</kbd> play · <kbd>←</kbd><kbd>→</kbd> ±1 s (<kbd>Shift</kbd> ±5 s) · <kbd>,</kbd><kbd>.</kbd> frame · <kbd>B</kbd> boxes · <kbd>F</kbd> fullscreen
            </p>
          </aside>
        </main>
      )}
      {modal}
    </div>
  );
}
