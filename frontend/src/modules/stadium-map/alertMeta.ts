import type { AlertType, CameraAlert } from "./types";

/**
 * Display metadata for each alert type — the single source of truth, so adding a new type only requires editing here
 * (plus `AlertType` in types.ts and the `--<type>` CSS class in global.css).
 *   fire  : flames
 *   smoke : smoke
 *   flare : flare / smoke flare (prohibited in the stadium)
 */
export const ALERT_META: Record<AlertType, { emoji: string; label: string }> = {
  fire: { emoji: "🔥", label: "FIRE" },
  smoke: { emoji: "☁️", label: "SMOKE" },
  flare: { emoji: "🎇", label: "FLARE" },
};

/** The backend may send an unknown type (new model): fall back to a generic display instead of breaking the UI. */
export function alertMeta(type: string): { emoji: string; label: string } {
  return ALERT_META[type as AlertType] ?? { emoji: "⚠️", label: type.toUpperCase() };
}

const SEV_RANK: Record<string, number> = { low: 0, medium: 1, high: 2, critical: 3 };
export const severityRank = (s: string) => SEV_RANK[s] ?? -1;

/** A fire spreading at 40 %/s or more (or smoke at 25 %/s) is the case where seconds matter. */
export function isSpreadingFast(a: CameraAlert): boolean {
  const g = a.metrics?.growthPctS ?? 0;
  return a.type === "fire" ? g >= 40 : g >= 25;
}

/** One line for the guard: what it is, how big, how fast it grows, for how long. */
export function incidentLine(a: CameraAlert): string {
  const m = a.metrics;
  if (!m) return `${alertMeta(a.type).label} detected`;
  const pct = m.areaFrac * 100;
  const parts = [`covers ${pct < 0.1 ? "<0.1" : pct.toFixed(pct < 1 ? 2 : 1)}% of the view`];
  if (Math.abs(m.growthPctS) >= 1) parts.push(`${m.growthPctS > 0 ? "growing" : "shrinking"} ${m.growthPctS > 0 ? "+" : ""}${Math.round(m.growthPctS)}%/s`);
  parts.push(`tracked ${m.durationS.toFixed(1)} s`);
  return parts.join(" · ");
}

/** Alerts sorted the way a guard needs them: most dangerous first, then fastest spreading, then newest. */
export function byPriority(a: CameraAlert, b: CameraAlert): number {
  return (
    severityRank(b.severity) - severityRank(a.severity) ||
    Number(isSpreadingFast(b)) - Number(isSpreadingFast(a)) ||
    b.detectedAt.localeCompare(a.detectedAt)
  );
}
