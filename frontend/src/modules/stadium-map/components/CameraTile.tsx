import { useEffect, useRef, useState } from "react";
import { annotatedSrc } from "../data/demoVideo";
import { clipPositionMs, loadTrack, type Track } from "../data/clipSync";
import { alertMeta } from "../alertMeta";

interface Tag { type: string; conf: number }

/**
 * Grid tile of one camera. The video is locked to the wall clock (the same clock the simulated core engine uses to decide
 * what it "sees"), and the FIRE / SMOKE tags are computed from the detections of the frame being shown right now,
 * so a tag appears and disappears exactly with the flames and the smoke in the picture.
 */
export default function CameraTile({ cameraId }: { cameraId: string }) {
  const ref = useRef<HTMLVideoElement>(null);
  const [tags, setTags] = useState<Tag[]>([]);
  const src = annotatedSrc(cameraId);

  useEffect(() => {
    const v = ref.current;
    if (!v) return;
    let off = false;
    let track: Track | null = null;
    let last = "";

    const sync = (force: boolean) => {
      if (!track) return;
      const want = clipPositionMs(cameraId, track) / 1000;
      const dur = v.duration || want + 1;
      const raw = Math.abs(v.currentTime - want);
      const diff = Math.min(raw, dur - raw);
      if (force || diff > 0.4) v.currentTime = want; // also covers the loop seam
    };
    const tick = () => {
      if (!track) return;
      sync(false);
      const idx = Math.min(track.frames.length - 1, Math.max(0, Math.floor(v.currentTime * track.fps)));
      const best = new Map<string, number>();
      for (const b of track.frames[idx]) best.set(b.t, Math.max(best.get(b.t) ?? 0, b.c));
      const next = [...best].map(([type, conf]) => ({ type, conf })).sort((a, b) => a.type.localeCompare(b.type));
      const key = next.map((t) => `${t.type}${Math.round(t.conf * 100)}`).join("|");
      if (key !== last) {
        last = key;
        setTags(next);
      }
    };

    void loadTrack(cameraId).then((t) => {
      if (off || !t) return;
      track = t;
      sync(true);
    });
    const onMeta = () => sync(true);
    v.addEventListener("loadedmetadata", onMeta);
    const timer = window.setInterval(tick, 120);
    return () => {
      off = true;
      window.clearInterval(timer);
      v.removeEventListener("loadedmetadata", onMeta);
    };
  }, [cameraId]);

  if (!src) return null;
  return (
    <div className="cam-tile">
      <video ref={ref} className="cam-card__video-el" src={src} muted loop autoPlay playsInline />
      <div className="cam-tile__tags">
        {tags.map((t) => (
          <span key={t.type} className={`cd-tag cd-tag--${t.type}`}>
            {alertMeta(t.type).emoji} {alertMeta(t.type).label} {Math.round(t.conf * 100)}%
          </span>
        ))}
      </div>
    </div>
  );
}
