import type { AlertType } from "./types";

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
