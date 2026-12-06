# syntax=docker/dockerfile:1.7
#
# Core engine: DeepStream 7.1 C++ (backend/core). 1 container = 1 GPU card (NVIDIA L4 / Ada).
#
#   Build context : ./backend            (needs both common/ and core/)
#   Dockerfile    : backend/docker/core.Dockerfile
#
#   docker build -f backend/docker/core.Dockerfile -t bronze-drum-stadium-core ./backend
#
# Running requires the NVIDIA Container Toolkit:
#   docker run --gpus device=0 --init -v ./models:/models bronze-drum-stadium-core
#
# Design:
#   * `build` is the dev stage (g++, cmake, DeepStream/GStreamer headers). C++ tests run during the build.
#   * `runtime` only receives the built fs_core + config; no cmake/ninja/dev packages from the build stage.
#   * Runs as an unprivileged user (uid 10001, group `video`). /models is the only writable location
#     (the TensorRT engine is built/cached there).
#   * The healthcheck relies on an "alive" file that fs_core refreshes on every heartbeat while the pipeline is PLAYING.
#
# Choosing the base:
#   DS_IMAGE          image used to BUILD (needs the dev toolchain) — defaults to triton-multiarch (has g++, headers).
#   DS_RUNTIME_IMAGE  image used to RUN. Defaults to the same as DS_IMAGE (already in the cache, nothing extra to pull).
#                     For a smaller image: --build-arg DS_RUNTIME_IMAGE=nvcr.io/nvidia/deepstream:7.1-samples-multiarch
#                     (the runtime has no compiler; re-check on a GPU machine before using it).
#
# DeepStream 7.1 requires NVIDIA driver >= 550 and CUDA 12.6 on the host.

ARG DS_IMAGE=nvcr.io/nvidia/deepstream:7.1-triton-multiarch
ARG DS_RUNTIME_IMAGE=nvcr.io/nvidia/deepstream:7.1-triton-multiarch

# ============================================================================ build
FROM ${DS_IMAGE} AS build

ENV DEBIAN_FRONTEND=noninteractive

# Do NOT install librdkafka-dev via apt: the DeepStream (Triton) image already ships librdkafka 2.2.0 in /usr/local
# (headers + .so). Installing the apt 1.8.0 build as well would create 2 versions side by side; if at run time the loader
# picks up a different build from the one compiled against, it crashes (SIGSEGV in __dynamic_cast) because the C++ class layouts differ.
RUN --mount=type=cache,target=/var/cache/apt,sharing=locked \
    --mount=type=cache,target=/var/lib/apt,sharing=locked \
    rm -f /etc/apt/apt.conf.d/docker-clean \
 && apt-get update \
 && apt-get install -y --no-install-recommends \
        cmake ninja-build pkg-config nlohmann-json3-dev \
 && test -f /usr/local/include/librdkafka/rdkafkacpp.h \
 && test -f /usr/local/lib/librdkafka++.so.1

WORKDIR /src
COPY common common
COPY analytics analytics
COPY core core

# core/CMakeLists.txt only builds fs_core when it finds the DeepStream SDK; it is always present here -> the
# binary is mandatory, and if it is missing `cmake --install` fails (avoids a silently "empty" image).
RUN cmake -S core -B build -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/opt/core \
 && cmake --build build \
 && ctest --test-dir build --output-on-failure \
 && cmake --install build --strip

# ============================================================================ runtime
FROM ${DS_RUNTIME_IMAGE} AS runtime

ARG CORE_UID=10001
ARG CORE_GID=10001
ARG BUILD_REVISION=unknown
ARG BUILD_DATE=unknown
ENV DEBIAN_FRONTEND=noninteractive

# Unprivileged user.
#  - `video` group: access to NVIDIA devices (NVDEC) when the runtime does not set 666 permissions.
#  - Dedicated HOME: GStreamer writes the plugin registry/cache in $HOME/.cache.
# (librdkafka is NOT installed via apt here — see the note in the build stage; the libraries are copied from the build stage.)
RUN groupadd --gid "${CORE_GID}" fscore \
 && useradd --uid "${CORE_UID}" --gid "${CORE_GID}" --groups video \
            --create-home --home-dir /home/fscore --shell /usr/sbin/nologin fscore \
 && install -d -o fscore -g fscore /models \
 # nvinfer stores a freshly built engine next to the ONNX file; allow writing to the sample model directory itself (that directory only, not recursive)
 && if [ -d /opt/nvidia/deepstream/deepstream/samples/models/Primary_Detector ]; then \
        chown fscore /opt/nvidia/deepstream/deepstream/samples/models/Primary_Detector; \
    fi

COPY --from=build /opt/core/bin/fs_core /opt/core/bin/fs_core
# Bbox parser (main D-FINE + YOLOv8-format test model); nvinfer loads it via custom-lib-path in the rendered config.
COPY --from=build /opt/core/lib/libnvdsinfer_parsers.so /opt/core/lib/libnvdsinfer_parsers.so
# fs_detect: golden model test on real images (docker compose --profile test run --rm model-golden)
COPY --from=build /opt/core/bin/fs_detect /opt/core/bin/fs_detect
# CUDA metrics engine tools: fs_analyze (fire/smoke pixel statistics of a clip) and fs_cuda_check (self-test + benchmark)
COPY --from=build /opt/core/bin/fs_analyze /opt/core/bin/fs_cuda_check /opt/core/bin/
# The exact Kafka libraries used at compile time (needed when DS_RUNTIME_IMAGE differs from DS_IMAGE and does not have them).
COPY --from=build /usr/local/lib/librdkafka.so.1 /usr/local/lib/librdkafka++.so.1 /usr/local/lib/
COPY --chown=root:root core/config /opt/core/config

# Safeguard 1: a missing shared library fails right at build time.
# Safeguard 2: there may be only ONE version of librdkafka in the image (except Triton's source copy in /opt).
RUN ldconfig \
 && if ldd /opt/core/bin/fs_core /opt/core/bin/fs_detect /opt/core/bin/fs_analyze /opt/core/bin/fs_cuda_check /opt/core/lib/libnvdsinfer_parsers.so | grep -q "not found"; then \
        ldd /opt/core/bin/fs_core /opt/core/bin/fs_detect /opt/core/bin/fs_analyze /opt/core/bin/fs_cuda_check /opt/core/lib/libnvdsinfer_parsers.so | grep "not found"; exit 1; \
    fi \
 && n=$(find / -xdev \( -name 'librdkafka.so.1' -o -name 'librdkafka++.so.1' \) \
          -not -path '/proc/*' -not -path '/opt/tritonserver/*' | wc -l) \
 && if [ "$n" != "2" ]; then \
        echo "ERROR: found $n librdkafka files (expected exactly 2: core + C++):" >&2; \
        find / -xdev \( -name 'librdkafka.so.1' -o -name 'librdkafka++.so.1' \) \
             -not -path '/proc/*' -not -path '/opt/tritonserver/*' >&2; exit 1; \
    fi

LABEL org.opencontainers.image.title="fs-core" \
      org.opencontainers.image.description="DeepStream C++ core engine (1 container = 1 GPU)" \
      org.opencontainers.image.vendor="Bronze Drum Stadium" \
      org.opencontainers.image.revision="${BUILD_REVISION}" \
      org.opencontainers.image.created="${BUILD_DATE}"

# Legacy mux: the code sets width/height/batched-push-timeout for the old mux.
ENV USE_NEW_NVSTREAMMUX=no \
    # compute: CUDA/TensorRT · video: NVDEC (RTSP decoding) · utility: NVML (measures real GPU util).
    # Which GPU is visible is decided by the runtime (--gpus / device reservation), not set here.
    NVIDIA_DRIVER_CAPABILITIES=compute,video,utility \
    HOME=/home/fscore \
    HEALTH_FILE=/tmp/fs_core.alive \
    KAFKA_BROKERS=kafka:9092 \
    CAMERAS_PER_GPU=96 \
    # Model: <MODELS_DIR>/<MODEL_NAME>/{model.onnx,labels.txt}. The nvinfer config is rendered from
    # /opt/core/config/pgie_dfine.txt.in; set PGIE_CONFIG (optional) to use your own config file.
    MODELS_DIR=/models \
    MODEL_NAME=dfine_n_coco

VOLUME ["/models"]
USER fscore
WORKDIR /home/fscore
STOPSIGNAL SIGTERM

# Long start-period: if `--prepare` (the model-prepare job) has not been run, on the first run nvinfer builds the
# D-FINE TensorRT engine (~6 minutes on an RTX 3070 Laptop). The alive file must have been written within the last 30 seconds.
HEALTHCHECK --interval=15s --timeout=3s --start-period=900s --retries=3 \
    CMD ["/bin/sh", "-c", "test -f \"$HEALTH_FILE\" && test $(( $(date +%s) - $(stat -c %Y \"$HEALTH_FILE\") )) -lt 30"]

ENTRYPOINT ["/opt/core/bin/fs_core"]
