#!/usr/bin/env bash
# Run all of the project's tests stage by stage and print a summary table. Exit code 0 = everything passed (stages that cannot run are skipped).
#
#   bash tests/run-all.sh                 run everything (the GPU stage is skipped automatically if the machine has no NVIDIA runtime)
#   bash tests/run-all.sh --skip-gpu      skip the stage that needs a GPU (model golden test)
#   bash tests/run-all.sh --skip-e2e      skip the control-plane e2e (takes ~3-4 minutes)
#   bash tests/run-all.sh --only <stage>   only one stage: static | unit | frontend | e2e | golden
#
# Stages:
#   static    valid compose config; syntax of every shell script; lock files in the right format; documentation links
#   unit      build backend/core/model-fetch (ctest runs INSIDE docker build: scheduler, cluster, alert, protocol,
#             D-FINE + YOLOv8 parsers, nvinfer config rendering, engine fingerprint...)
#   frontend  tsc -b + vite build (TypeScript type check, blocks inline scripts for CSP)
#   e2e       control plane over real Kafka + real backend: splitting 966 cameras, failover, cap of 96, dedup, DLQ, SSE, API
#   golden    model on real images through the exact DeepStream/TensorRT pipeline; D-FINE (vs the original PyTorch), real-smoke model,
#             and a NEGATIVE CONTROL (deliberately breaking preprocessing — the test suite MUST report a failure)
set -uo pipefail
cd "$(dirname "$0")/.."

SKIP_GPU=0; SKIP_E2E=0; ONLY=""
while [ $# -gt 0 ]; do
  case "$1" in
    --skip-gpu) SKIP_GPU=1 ;;
    --skip-e2e) SKIP_E2E=1 ;;
    --only) ONLY="${2:-}"; shift ;;
    -h|--help) sed -n '2,20p' "$0"; exit 0 ;;
    *) echo "unknown argument: $1"; exit 2 ;;
  esac
  shift
done

LOGDIR="tests/.logs"; mkdir -p "$LOGDIR"
declare -a NAMES=() RESULTS=() TIMES=()

want() { [ -z "$ONLY" ] || [ "$ONLY" = "$1" ]; }

# stage <name> <command...>: run it, write the log, record the result (PASS/FAIL)
stage() {
  local name="$1"; shift
  local log="$LOGDIR/$(echo "$name" | tr ' /:' '___').log"
  printf '\n\033[1m▶ %s\033[0m\n' "$name"
  local t0=$SECONDS
  if "$@" >"$log" 2>&1; then
    NAMES+=("$name"); RESULTS+=("PASS"); TIMES+=("$((SECONDS - t0))")
    printf '  \033[32mPASS\033[0m (%ss)\n' "$((SECONDS - t0))"
  else
    NAMES+=("$name"); RESULTS+=("FAIL"); TIMES+=("$((SECONDS - t0))")
    printf '  \033[31mFAIL\033[0m (%ss) — last 40 lines of %s:\n' "$((SECONDS - t0))" "$log"
    tail -40 "$log" | sed 's/^/    | /'
  fi
}
skip() { NAMES+=("$1"); RESULTS+=("SKIP"); TIMES+=("-"); printf '\n\033[33m⏭  %s — skipped: %s\033[0m\n' "$1" "$2"; }

have_gpu() { docker info --format '{{json .Runtimes}}' 2>/dev/null | grep -q nvidia; }
c() { docker compose "$@"; }

# ------------------------------------------------------------------------------------------ static
static_checks() {
  set -e
  c --profile gpu --profile models --profile sim --profile dev --profile test config --quiet
  for f in tests/run-all.sh backend/docker/kafka/create-topics.sh backend/docker/model-fetch/fetch-model.sh; do
    bash -n "$f" || sh -n "$f"
  done
  # every relative link and #anchor in every markdown file must resolve
  python3 tests/check-docs-links.py || python tests/check-docs-links.py
  # lock files: every data row has exactly 5 fields, a valid sha256 (or '-' for inline)
  for lock in backend/docker/model-fetch/models.lock tests/fixtures.lock; do
    tr -d '\r' <"$lock" | grep -v '^[[:space:]]*#' | grep -v '^[[:space:]]*$' | while IFS='|' read -r g rel url sha size extra; do
      [ -z "${extra:-}" ] && [ -n "$size" ] || { echo "$lock: wrong number of fields: $g|$rel"; exit 1; }
      case "$url" in inline:*) continue ;; esac
      echo "$sha" | grep -Eq '^[0-9a-f]{64}$' || { echo "$lock: invalid sha256: $rel"; exit 1; }
      echo "$size" | grep -Eq '^[0-9]+$' || { echo "$lock: invalid size: $rel"; exit 1; }
    done
  done
  # no file may have CRLF where it runs in a Linux container
  ! grep -lU $'\r' backend/docker/kafka/create-topics.sh backend/docker/model-fetch/fetch-model.sh \
      backend/docker/*.Dockerfile frontend/docker/Dockerfile frontend/docker/nginx/nginx.conf \
      frontend/docker/nginx/templates/default.conf.template 2>/dev/null
}

# ------------------------------------------------------------------------------------------ unit
unit_tests() {
  # ctest runs inside `docker build`: a failing test fails the build
  c --profile gpu --profile test build backend core model-fetch e2e
}

frontend_tests() { c build frontend; }

# ------------------------------------------------------------------------------------------ e2e
e2e_tests() {
  set -e
  # every profile that can start a worker (sim, gpu, replay, demo) must be down: e2e needs a backend that sees NO other worker
  c --profile sim --profile gpu --profile replay --profile demo --profile test down --remove-orphans
  # backend with shortened timings so it runs fast; NO real/simulated worker
  WORKER_TIMEOUT=6 REBALANCE_DEBOUNCE=1 ALERT_COOLDOWN=5 \
    c up -d --force-recreate --no-deps kafka
  WORKER_TIMEOUT=6 REBALANCE_DEBOUNCE=1 ALERT_COOLDOWN=5 \
    c up -d --force-recreate kafka-init backend
  set +e
  WORKER_TIMEOUT=6 REBALANCE_DEBOUNCE=1 ALERT_COOLDOWN=5 \
    c --profile test run --rm e2e
  local rc=$?
  c down --remove-orphans >/dev/null 2>&1
  return $rc
}

# ------------------------------------------------------------------------------------------ cuda
# The CUDA pixel-metrics engine must give EXACTLY the CPU reference's counters (random frames, edge ROIs, odd sizes).
cuda_selftest() {
  docker run --rm --gpus all --entrypoint /opt/core/bin/fs_cuda_check bronze-drum-stadium-core:latest --selftest
}

# ------------------------------------------------------------------------------------------ golden
golden_prepare() {
  set -e
  c --profile test run --rm test-fixtures
  # D-FINE: download the original checkpoint + export a verified ONNX (skipped if already present)
  c --profile models run --rm model-fetch
  c --profile models run --rm --no-deps model-export
  # real-smoke model (test subject)
  MODEL_NAME=yolo26s_smoke c --profile models run --rm model-fetch
}

# $1 = suite, other environment variables are passed through the caller's env
golden_suite() { c --profile test run --rm model-golden; }

golden_dfine() {
  BATCH_SIZE=8 CAMERAS_PER_GPU=8 MODEL_NAME=dfine_n_coco MODEL_ARCH=dfine GOLDEN_SUITE=dfine_n_coco golden_suite
}
golden_smoke() {
  BATCH_SIZE=8 CAMERAS_PER_GPU=8 MODEL_NAME=yolo26s_smoke MODEL_ARCH=yolov8 DETECT_THRESHOLD=0.25 GOLDEN_SUITE=yolo26s_smoke golden_suite
}

# Negative control: a test suite that NEVER fails is worthless. Deliberately break preprocessing (exactly the kind of bug we hit:
# the model "sees" wrongly) and require the golden suite to REPORT a failure. The engine is unchanged (preprocessing lives outside the engine) so it is very fast.
negative_control() {
  mkdir -p tests/mutants
  rm -f tests/mutants/*.txt.in
  local base=backend/core/config/pgie_dfine.txt.in
  # Preprocessing bugs the golden suite MUST notice. Each changes only the input scaling, the engine is unchanged (very fast).
  sed 's|^net-scale-factor=.*|net-scale-factor=1.0|' "$base"                    > tests/mutants/dfine_no_scale.txt.in       # forgot to divide by 255
  sed 's|^net-scale-factor=.*|net-scale-factor=0.0156862745098039|' "$base"      > tests/mutants/dfine_scale_x4.txt.in       # inputs 4x too large
  sed 's|^net-scale-factor=.*|net-scale-factor=0.00098039215686|' "$base"        > tests/mutants/dfine_scale_quarter.txt.in  # inputs 4x too small
  # NOT in this list on purpose (measured: the 3-image suite does not notice them, see docs/test/limitations.md): scale x2, BGR order, ImageNet mean
  # subtraction, and letterbox (which is a valid pipeline: nvinfer maps the boxes back itself).
  local ok=0 out
  for m in dfine_no_scale dfine_scale_x4 dfine_scale_quarter; do
    cmp -s "$base" "tests/mutants/$m.txt.in" && { echo "mutant $m is IDENTICAL to the original — sed had no effect"; return 1; }
    out=$(BATCH_SIZE=8 CAMERAS_PER_GPU=8 MODEL_NAME=dfine_n_coco MODEL_ARCH=dfine GOLDEN_SUITE=dfine_n_coco \
            PGIE_TEMPLATE=/tests/mutants/$m.txt.in c --profile test run --rm model-golden 2>&1); echo "$out"
    # "caught" means the suite RAN and an assertion FAILED; a setup error (bad path, pipeline crash) must not count as a catch
    if echo "$out" | grep -Eq "result: [0-9]+ assertions, [1-9][0-9]* failed"; then
      echo ">> mutant '$m' was caught (an assertion failed) — as expected"
    else
      echo "!! mutant '$m' was NOT caught by an assertion => the suite is not sensitive enough to this bug (or the run failed to start)"
      ok=1
    fi
  done
  return $ok
}

# ------------------------------------------------------------------------------------------ run
want static   && stage "static: compose, shell, lock files, CRLF" static_checks
want unit     && stage "unit: C++ ctest inside docker build (backend, core, parser, tools)" unit_tests
want frontend && stage "frontend: tsc + vite build + inline script blocking" frontend_tests

if want e2e; then
  if [ "$SKIP_E2E" = 1 ]; then skip "e2e: control plane over Kafka" "--skip-e2e"
  else stage "e2e: control plane over real Kafka (scheduler, failover, dedup, DLQ, SSE, API)" e2e_tests; fi
fi

if want golden; then
  if [ "$SKIP_GPU" = 1 ]; then skip "golden: model on real images" "--skip-gpu"
  elif ! have_gpu; then skip "golden: model on real images" "NVIDIA container runtime not found"
  else
    stage "cuda: pixel-metrics kernels == CPU reference (bit-exact)" cuda_selftest
    stage "golden: prepare (reference images, D-FINE model, smoke model)" golden_prepare
    stage "golden: D-FINE-N on COCO images (vs the original PyTorch)" golden_dfine
    stage "golden: real-smoke model (YOLO26s) on smoke images + negative images" golden_smoke
    stage "golden: negative control (breaking preprocessing => must be caught)" negative_control
  fi
fi

# ------------------------------------------------------------------------------------------ summary
printf '\n\033[1m================ SUMMARY ================\033[0m\n'
fail=0
for i in "${!NAMES[@]}"; do
  case "${RESULTS[$i]}" in
    PASS) col=32 ;; FAIL) col=31; fail=1 ;; *) col=33 ;;
  esac
  printf '  \033[%sm%-5s\033[0m %6ss  %s\n' "$col" "${RESULTS[$i]}" "${TIMES[$i]}" "${NAMES[$i]}"
done
echo "  detailed logs: $LOGDIR/"
[ "$fail" = 0 ] && echo "  => ALL PASSED" || echo "  => FAILURES"
exit "$fail"
