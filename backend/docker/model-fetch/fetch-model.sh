#!/bin/sh
# Download models per models.lock into the models directory. POSIX sh (runs on alpine/busybox).
#
#   MODEL              group name in models.lock (default dfine_n_coco)
#   MODELS_DIR         destination directory (default /models)
#   FETCH_PRETRAINED   1 = also download the original PyTorch weights for fine-tuning (the "pretrained" group)
#   LOCK               path to models.lock (default /etc/models.lock)
#
# Guarantees:
#   - idempotent: a file that already exists with the right sha256 is skipped;
#   - downloads to a .part file, then checks size + sha256 before renaming (never leaves a broken/partial file behind);
#   - a wrong hash is an ERROR (never accepted silently);
#   - a row whose URL has the form inline:CONTENT (the ; character = newline) writes a small text file if it does not exist yet (labels.txt...);
#   - only DOWNLOADS + CHECKS HASHES. Producing model.onnx + labels.txt belongs to the model-export job (it is never
#     overwritten by fetch).
set -eu

MODEL="${MODEL:-dfine_n_coco}"
DEST="${MODELS_DIR:-/models}"
LOCK="${LOCK:-/etc/models.lock}"
FETCH_PRETRAINED="${FETCH_PRETRAINED:-0}"

log() { printf '[model-fetch] %s\n' "$*"; }
die() { log "ERROR: $*"; exit 1; }

[ -r "$LOCK" ] || die "cannot read $LOCK"
[ -d "$DEST" ] && [ -w "$DEST" ] || die "$DEST does not exist or is not writable (uid=$(id -u))"

fetch_one() { # $1=dest-rel $2=url $3=sha256 $4=size
  rel="$1"; url="$2"; want_sha="$3"; want_size="$4"
  out="$DEST/$rel"
  mkdir -p "$(dirname "$out")"

  if [ -f "$out" ] && [ "$(sha256sum "$out" | cut -d' ' -f1)" = "$want_sha" ]; then
    log "already present, hash matches: $rel"
    return 0
  fi

  log "downloading $rel ($want_size bytes)"
  part="$out.part"
  rm -f "$part"
  # http is also allowed (e.g. images.cocodataset.org is http only): integrity is guaranteed by the pinned sha256.
  curl --fail --silent --show-error --location --proto '=http,https' --proto-redir '=http,https' \
       --user-agent 'fs-model-fetch/1.0 (+test fixtures)' \
       --retry 3 --retry-delay 2 --connect-timeout 15 --output "$part" "$url" \
    || { rm -f "$part"; die "download failed: $url"; }

  got_size=$(wc -c < "$part" | tr -d ' ')
  [ "$got_size" = "$want_size" ] || { rm -f "$part"; die "$rel: wrong size ($got_size ≠ $want_size)"; }
  got_sha=$(sha256sum "$part" | cut -d' ' -f1)
  [ "$got_sha" = "$want_sha" ] || { rm -f "$part"; die "$rel: WRONG sha256 ($got_sha ≠ $want_sha)"; }

  mv "$part" "$out"
  log "done: $rel (sha256 matches)"
}

write_inline() { # $1=dest-rel $2=content (the ';' character = newline). Never overwrites an existing file.
  out="$DEST/$1"
  mkdir -p "$(dirname "$out")"
  if [ -f "$out" ]; then
    log "keeping existing file: $1"
    return 0
  fi
  printf '%s\n' "$2" | tr ';' '\n' > "$out.part" && mv "$out.part" "$out"
  log "created: $1"
}

found=0
# drop blank lines / comments; split on '|'
tr -d '\r' < "$LOCK" | grep -v '^[[:space:]]*#' | grep -v '^[[:space:]]*$' > /tmp/lock.rows || true
while IFS='|' read -r group rel url sha size; do
  [ -n "$group" ] || continue
  if [ "$group" = "$MODEL" ]; then
    found=1
    case "$url" in inline:*) write_inline "$rel" "${url#inline:}" ;; *) fetch_one "$rel" "$url" "$sha" "$size" ;; esac
  elif [ "$group" = "pretrained" ] && [ "$FETCH_PRETRAINED" = "1" ]; then
    case "$url" in inline:*) write_inline "$rel" "${url#inline:}" ;; *) fetch_one "$rel" "$url" "$sha" "$size" ;; esac
  fi
done < /tmp/lock.rows
[ "$found" = "1" ] || die "no model '$MODEL' in $LOCK"

log "finished: $DEST/$MODEL"
ls -laR "$DEST/$MODEL" | sed 's/^/  /'
