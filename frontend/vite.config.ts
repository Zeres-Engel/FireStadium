import { defineConfig } from "vite";
import react from "@vitejs/plugin-react";

// When running dev (including in a container), /api is proxied to the backend.
// Dev container: VITE_API_PROXY=http://backend:8000 (set in docker-compose.yml).
const apiTarget = process.env.VITE_API_PROXY ?? "http://localhost:8000";

export default defineConfig({
  plugins: [react()],
  server: {
    host: true,
    port: 5173,
    proxy: {
      "/api": { target: apiTarget, changeOrigin: true },
    },
  },
});
