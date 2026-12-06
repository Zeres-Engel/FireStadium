/**
 * Demo footage. 10 clips were run through the fire/smoke model offline (tools/demo/annotate_videos.py). Each zone gets
 * one camera with footage (the first camera of the zone), so every zone page has something to show; the other
 * cameras of the layout have no footage in the demo and are not listed anywhere in the UI.
 *
 * Per clip, nginx serves (bind mounts in docker-compose.yml):
 *   /demo/video/<clip>.mp4         detections burned into the picture (used by the grid tiles)
 *   /demo/video/<clip>.boxes.json  the boxes of every frame (curated, see tools/demo/curation.json)
 *   /demo/raw/<clip>.mp4           the same clip without boxes (the detail page draws the boxes itself, so they can be toggled)
 */
/** One feed per zone: the first camera of the zone (cam-001, cam-005, ... cam-037). The files are named after the camera. */
const CAMERAS = Array.from({ length: 10 }, (_, i) => `cam-${String(4 * i + 1).padStart(3, "0")}`);
const FEED: Record<string, string> = Object.fromEntries(CAMERAS.map((id) => [id, id]));

export const hasFootage = (cameraId: string): boolean => cameraId in FEED;
export const annotatedSrc = (id: string): string | null => (FEED[id] ? `/demo/video/${FEED[id]}.mp4` : null);
/**
 * The clean (box-free) footage was lost, so the player uses the clips WITH the detections burned in and does not draw its own overlay.
 * Put the clean clips back in data/demo/video, point this at `/demo/raw/...` and set BOXES_BURNED_IN to false to get the Boxes toggle back.
 */
export const BOXES_BURNED_IN = true;
export const rawSrc = (id: string): string | null => (FEED[id] ? (BOXES_BURNED_IN ? `/demo/video/${FEED[id]}.mp4` : `/demo/raw/${FEED[id]}.mp4`) : null);
export const boxesSrc = (id: string): string | null => (FEED[id] ? `/demo/video/${FEED[id]}.boxes.json` : null);
export const clipName = (id: string): string | null => FEED[id] ?? null;
