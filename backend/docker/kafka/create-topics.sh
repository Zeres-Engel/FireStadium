#!/usr/bin/env bash
# Create / converge the configuration of the system's topics. Idempotent: safe to run any number of times.
#
#   fs.detections      key=camera_id   worker -> api   confirmed alerts
#   fs.detections.dlq  key=camera_id   api -> (human)  messages that could not be parsed
#   fs.heartbeats      key=worker_id   worker -> api   liveness/load, only fresh data matters
#   fs.assignments     key=worker_id   api -> worker   camera assignment state (COMPACTED)
#
# Environment variables (all have defaults):
#   BOOTSTRAP           kafka:9092
#   REPLICATION         1   (production: 3)
#   MIN_ISR             1   (production: 2)  — applies only to data topics, not to assignments
#   DETECTION_PARTITIONS 12
#   HEARTBEAT_PARTITIONS 3
#   DETECTION_RETENTION_MS 604800000  (7 days)
#   HEARTBEAT_RETENTION_MS 300000     (5 minutes)
#   WAIT_RETRIES        60  (2 seconds apart)
set -euo pipefail

BOOTSTRAP="${BOOTSTRAP:-kafka:9092}"
REPLICATION="${REPLICATION:-1}"
MIN_ISR="${MIN_ISR:-1}"
DETECTION_PARTITIONS="${DETECTION_PARTITIONS:-12}"
HEARTBEAT_PARTITIONS="${HEARTBEAT_PARTITIONS:-3}"
BOX_PARTITIONS="${BOX_PARTITIONS:-6}"
BOX_RETENTION_MS="${BOX_RETENTION_MS:-60000}"
DETECTION_RETENTION_MS="${DETECTION_RETENTION_MS:-604800000}"
HEARTBEAT_RETENTION_MS="${HEARTBEAT_RETENTION_MS:-300000}"
WAIT_RETRIES="${WAIT_RETRIES:-60}"

K=/opt/kafka/bin
log() { printf '[kafka-init] %s\n' "$*"; }

if (( MIN_ISR > REPLICATION )); then
  log "ERROR: MIN_ISR ($MIN_ISR) must not be greater than REPLICATION ($REPLICATION)"
  exit 2
fi

# ---- 1. Wait for the broker to be ready (depends_on healthy can still be a few seconds early on restart) ----
for ((i = 1; i <= WAIT_RETRIES; i++)); do
  if "$K/kafka-broker-api-versions.sh" --bootstrap-server "$BOOTSTRAP" >/dev/null 2>&1; then
    log "broker $BOOTSTRAP is ready"
    break
  fi
  if (( i == WAIT_RETRIES )); then
    log "ERROR: broker $BOOTSTRAP did not respond after $WAIT_RETRIES attempts"
    exit 1
  fi
  sleep 2
done

# ---- 2. Create the topic if missing, then force its configuration to the desired values ----
# ensure_topic <name> <partition count> <config1=val ...>
ensure_topic() {
  local name="$1" partitions="$2"
  shift 2
  local configs=("$@") args=()
  local c
  for c in "${configs[@]}"; do args+=(--config "$c"); done

  "$K/kafka-topics.sh" --bootstrap-server "$BOOTSTRAP" --create --if-not-exists \
    --topic "$name" --partitions "$partitions" --replication-factor "$REPLICATION" "${args[@]}"

  # --create --if-not-exists does NOT change the configuration of an existing topic -> converge with kafka-configs.
  local add
  add=$(IFS=,; echo "${configs[*]}")
  "$K/kafka-configs.sh" --bootstrap-server "$BOOTSTRAP" --alter \
    --entity-type topics --entity-name "$name" --add-config "$add" >/dev/null

  # The partition count of an existing topic does not change by itself (can be increased, not decreased): warn on mismatch.
  local actual
  actual=$("$K/kafka-topics.sh" --bootstrap-server "$BOOTSTRAP" --describe --topic "$name" \
           | awk '/PartitionCount/ {for (i=1;i<=NF;i++) if ($i=="PartitionCount:") print $(i+1)}')
  if [[ "$actual" != "$partitions" ]]; then
    log "WARNING: $name has $actual partitions, wanted $partitions (not changed automatically to avoid breaking key ordering)"
  fi
}

ensure_topic fs.detections "$DETECTION_PARTITIONS" \
  "retention.ms=$DETECTION_RETENTION_MS" "min.insync.replicas=$MIN_ISR"

ensure_topic fs.detections.dlq 1 \
  "retention.ms=$DETECTION_RETENTION_MS" "min.insync.replicas=$MIN_ISR"

ensure_topic fs.heartbeats "$HEARTBEAT_PARTITIONS" \
  "retention.ms=$HEARTBEAT_RETENTION_MS" "min.insync.replicas=$MIN_ISR"

# fs.boxes: live-view bounding boxes, ~5 msgs/s/camera, only the latest matters => short retention.
ensure_topic fs.boxes "$BOX_PARTITIONS"   "retention.ms=$BOX_RETENTION_MS" "segment.ms=60000" "min.insync.replicas=$MIN_ISR"

# fs.assignments: MUST be 1 partition (workers read partition 0 from the beginning) and compacted.
#  - small segment.ms: the active segment is only compacted after it is closed, so close it often.
#  - delete.retention.ms: how long to keep tombstones (dead workers) before removing them for good.
ensure_topic fs.assignments 1 \
  "cleanup.policy=compact" "min.cleanable.dirty.ratio=0.01" \
  "segment.ms=60000" "delete.retention.ms=60000" "min.insync.replicas=$MIN_ISR"

# ---- 3. Final check: all topics present, assignments has exactly 1 partition + compact ----
log "topic list:"
"$K/kafka-topics.sh" --bootstrap-server "$BOOTSTRAP" --list | sed 's/^/  /'

for t in fs.detections fs.detections.dlq fs.heartbeats fs.boxes fs.assignments; do
  "$K/kafka-topics.sh" --bootstrap-server "$BOOTSTRAP" --describe --topic "$t" >/dev/null \
    || { log "ERROR: missing topic $t"; exit 1; }
done

assign_desc=$("$K/kafka-topics.sh" --bootstrap-server "$BOOTSTRAP" --describe --topic fs.assignments)
grep -q "PartitionCount: 1" <<<"$assign_desc" \
  || { log "ERROR: fs.assignments must have exactly 1 partition"; exit 1; }
grep -q "cleanup.policy=compact" <<<"$assign_desc" \
  || { log "ERROR: fs.assignments must be compacted"; exit 1; }

log "done"
