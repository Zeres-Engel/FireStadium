# syntax=docker/dockerfile:1.7
#
# Frontend production: build React/Vite with Node, serve with UNPRIVILEGED nginx.
#
#   Build context : ./frontend
#   Dockerfile    : frontend/docker/Dockerfile
#   Targets       : runtime (default) — nginx + static build
#                   build               — only to extract /app/dist (CI)
#
#   docker build -f frontend/docker/Dockerfile -t bronze-drum-stadium-frontend ./frontend
#   docker run --rm -p 8080:8080 -e API_UPSTREAM=http://backend:8000 bronze-drum-stadium-frontend
#
# Design:
#   * The `deps` stage depends only on package*.json: editing code does not reinstall node_modules; the npm cache
#     is kept via a BuildKit cache mount.
#   * `npm run build` = `tsc -b && vite build`: TypeScript type errors fail the build (no faulty image is produced).
#   * Runtime = nginxinc/nginx-unprivileged: runs as user `nginx` (uid 101), port 8080, no root needed.
#   * The nginx config is a template: API_UPSTREAM / CSP_HEADER_NAME can be changed at run time, no rebuild needed.
#   * Healthcheck uses wget, which is built into alpine (GET /healthz).

ARG NODE_VERSION=20
ARG NGINX_VERSION=1.27

# ============================================================================ deps
FROM node:${NODE_VERSION}-alpine AS deps
WORKDIR /app
ENV NODE_ENV=development \
    npm_config_update_notifier=false
COPY package.json package-lock.json ./
RUN --mount=type=cache,target=/root/.npm \
    npm ci --no-audit --no-fund

# ============================================================================ build
FROM deps AS build
# COPY only what the build needs (matches the allowlist-style Dockerfile.dockerignore).
COPY tsconfig.json vite.config.ts index.html ./
COPY src src
RUN npm run build

# CSP safeguard: the build must not contain an inline <script> (CSP sets script-src 'self').
RUN if grep -Eq '<script([[:space:]][^>]*)?>[^<]' dist/index.html; then \
        echo "ERROR: dist/index.html contains an inline script, which CSP would block" >&2; exit 1; \
    fi

# ============================================================================ runtime
FROM nginxinc/nginx-unprivileged:${NGINX_VERSION}-alpine AS runtime

ARG BUILD_REVISION=unknown
ARG BUILD_DATE=unknown
LABEL org.opencontainers.image.title="fs-frontend" \
      org.opencontainers.image.description="Bronze Drum Stadium dashboard (React/Vite + nginx)" \
      org.opencontainers.image.vendor="Bronze Drum Stadium" \
      org.opencontainers.image.revision="${BUILD_REVISION}" \
      org.opencontainers.image.created="${BUILD_DATE}"

# Customised nginx.conf (pid/temp in /tmp, gzip, rate limit) + server{} template.
COPY docker/nginx/nginx.conf /etc/nginx/nginx.conf
COPY docker/nginx/templates/ /etc/nginx/templates/
COPY --from=build --chown=root:root /app/dist /usr/share/nginx/html

ENV API_UPSTREAM=http://backend:8000 \
    CSP_HEADER_NAME=Content-Security-Policy \
    # the nginx entrypoint reads /etc/resolv.conf and exports NGINX_LOCAL_RESOLVERS for the template
    NGINX_ENTRYPOINT_LOCAL_RESOLVERS=1

EXPOSE 8080
STOPSIGNAL SIGQUIT

HEALTHCHECK --interval=10s --timeout=3s --start-period=5s --retries=3 \
    CMD wget -q --spider http://127.0.0.1:8080/healthz || exit 1

# Keep the base image's ENTRYPOINT/CMD unchanged (docker-entrypoint.sh processes the template, then runs nginx).
