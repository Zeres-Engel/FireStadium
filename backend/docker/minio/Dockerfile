# syntax=docker/dockerfile:1.7
#
# MinIO (S3-compatible object storage) for the alert evidence snapshots, built from the official source at a pinned release.
# Why from source: MinIO no longer publishes its prebuilt images on Docker Hub / Quay.
#
#   docker build -t bronze-drum-stadium-minio ./backend/docker/minio
#   docker run --rm -p 9000:9000 -e MINIO_ROOT_USER=... -e MINIO_ROOT_PASSWORD=... -v minio-data:/data bronze-drum-stadium-minio
#
# Licence note: MinIO is AGPL-3.0; we run the unmodified upstream binary as a separate service.
ARG GO_VERSION=1.24
ARG MINIO_VERSION=RELEASE.2025-04-22T22-12-26Z

FROM golang:${GO_VERSION}-bookworm AS build
ARG MINIO_VERSION
ENV CGO_ENABLED=0 GOFLAGS=-trimpath
RUN go install -ldflags "-s -w" github.com/minio/minio@${MINIO_VERSION}

FROM debian:bookworm-slim
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update \
 && apt-get install -y --no-install-recommends ca-certificates curl \
 && rm -rf /var/lib/apt/lists/* \
 && useradd --uid 10001 --no-create-home --home-dir /nonexistent --shell /usr/sbin/nologin minio \
 && mkdir /data && chown 10001:10001 /data
COPY --from=build /go/bin/minio /usr/local/bin/minio
USER 10001
VOLUME /data
EXPOSE 9000 9001
HEALTHCHECK --interval=5s --timeout=3s --start-period=10s --retries=10 \
    CMD curl -fsS http://localhost:9000/minio/health/live || exit 1
ENTRYPOINT ["/usr/local/bin/minio"]
CMD ["server", "/data", "--console-address", ":9001"]
