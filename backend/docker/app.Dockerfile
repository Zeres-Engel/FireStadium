# syntax=docker/dockerfile:1.7
#
# Control-plane (API + scheduler) in C++ — backend/app, plus the simulated worker (fs_sim_worker).
#
#   Build context : ./backend            (needs both common/ and app/)
#   Dockerfile    : backend/docker/app.Dockerfile
#   Targets       : api (default)   — fs_api
#                   sim             — fs_sim_worker (no GPU, only for trying out scheduler/failover/load)
#
#   docker build -f backend/docker/app.Dockerfile --target api -t bronze-drum-stadium-backend ./backend
#
# Design:
#   * 3 stages: `build` (toolchain + dev libs + runs ctest) -> `runtime-base` (runtime libraries only) -> target.
#     The final image does NOT contain the compiler, headers, source code or cmake.
#   * C++ tests run during the build: if a test fails, the image is not produced.
#   * Runs as an unprivileged user (uid 10001), no capabilities needed.
#   * Self-contained healthcheck (`fs_api --health`), no curl needed in the image.
#   * apt cache via a BuildKit cache mount; the COPY layer comes after the package-install layer so code changes do not reinstall packages.

ARG UBUNTU_VERSION=24.04

# ============================================================================ build
FROM ubuntu:${UBUNTU_VERSION} AS build

ENV DEBIAN_FRONTEND=noninteractive

# Keep downloaded packages in the cache mount (Ubuntu deletes them after every apt-get by default).
RUN --mount=type=cache,target=/var/cache/apt,sharing=locked \
    --mount=type=cache,target=/var/lib/apt,sharing=locked \
    rm -f /etc/apt/apt.conf.d/docker-clean \
 && echo 'Binary::apt::APT::Keep-Downloaded-Packages "true";' > /etc/apt/apt.conf.d/keep-cache \
 && apt-get update \
 && apt-get install -y --no-install-recommends \
        build-essential cmake ninja-build pkg-config ca-certificates \
        librdkafka-dev nlohmann-json3-dev libcpp-httplib-dev libssl-dev zlib1g-dev

WORKDIR /src
# common/ changes less often than app/, so COPY it first to make use of the cache.
COPY common common
COPY analytics analytics
COPY app app

RUN cmake -S app -B build -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/opt/app \
 && cmake --build build \
 && ctest --test-dir build --output-on-failure \
 && cmake --install build --strip

# ============================================================================ runtime-base
FROM ubuntu:${UBUNTU_VERSION} AS runtime-base

ARG APP_UID=10001
ARG APP_GID=10001
ENV DEBIAN_FRONTEND=noninteractive

# Runtime libraries only (apt pulls in libssl3t64, libbrotli1, zlib1g, ... automatically).
RUN --mount=type=cache,target=/var/cache/apt,sharing=locked \
    --mount=type=cache,target=/var/lib/apt,sharing=locked \
    rm -f /etc/apt/apt.conf.d/docker-clean \
 && apt-get update \
 && apt-get install -y --no-install-recommends \
        ca-certificates librdkafka++1 libcpp-httplib0.14t64 \
 && groupadd --gid "${APP_GID}" fsapp \
 && useradd --uid "${APP_UID}" --gid "${APP_GID}" --no-create-home \
            --home-dir /nonexistent --shell /usr/sbin/nologin fsapp

COPY --from=build /opt/app /opt/app

# Safeguard: a missing shared library fails right at build time, not at run time.
RUN if ldd /opt/app/bin/fs_api /opt/app/bin/fs_sim_worker /opt/app/bin/fs_replay_worker /opt/app/bin/fs_e2e | grep -q "not found"; then \
        ldd /opt/app/bin/fs_api /opt/app/bin/fs_sim_worker /opt/app/bin/fs_replay_worker /opt/app/bin/fs_e2e | grep "not found"; exit 1; \
    fi

ARG BUILD_REVISION=unknown
ARG BUILD_DATE=unknown
LABEL org.opencontainers.image.vendor="Bronze Drum Stadium" \
      org.opencontainers.image.revision="${BUILD_REVISION}" \
      org.opencontainers.image.created="${BUILD_DATE}"

USER fsapp
STOPSIGNAL SIGTERM

# ============================================================================ sim
# Simulated worker. Uses exactly the same Kafka client + protocol as the real core; not for production use.
FROM runtime-base AS sim
LABEL org.opencontainers.image.title="fs-sim-worker" \
      org.opencontainers.image.description="Simulated worker (no GPU) for trying out the control-plane"
ENTRYPOINT ["/opt/app/bin/fs_sim_worker"]

# ============================================================================ replay
# Simulated core engine for the demo: replays recorded detections, stores evidence snapshots in MinIO, publishes to Kafka.
FROM runtime-base AS replay
LABEL org.opencontainers.image.title="fs-replay-worker"       org.opencontainers.image.description="Simulated core engine: replays recorded detections (demo)"
ENTRYPOINT ["/opt/app/bin/fs_replay_worker"]

# ============================================================================ e2e
# End-to-end test of the control plane (fs_e2e): virtual worker + real Kafka + real backend. Not for production use.
FROM runtime-base AS e2e
LABEL org.opencontainers.image.title="fs-e2e" \
      org.opencontainers.image.description="End-to-end test of the control plane over Kafka"
ENTRYPOINT ["/opt/app/bin/fs_e2e"]

# ============================================================================ api (default)
FROM runtime-base AS api
LABEL org.opencontainers.image.title="fs-api" \
      org.opencontainers.image.description="Control-plane: scheduler + HTTP/SSE API"

ENV KAFKA_BROKERS=kafka:9092 \
    TOTAL_CAMERAS=966 \
    CAMERAS_PER_GPU=96 \
    PORT=8000

EXPOSE 8000
HEALTHCHECK --interval=10s --timeout=3s --start-period=10s --retries=3 \
    CMD ["/opt/app/bin/fs_api", "--health"]
ENTRYPOINT ["/opt/app/bin/fs_api"]
