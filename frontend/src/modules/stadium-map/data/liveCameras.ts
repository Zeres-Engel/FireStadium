import { CAMERAS } from "./cameraPositions";
import { hasFootage } from "./demoVideo";

/** The cameras that exist in the demo (the ones with footage). The UI never lists a camera that has nothing to show. */
export const LIVE_CAMERAS = CAMERAS.filter((c) => hasFootage(c.id));
