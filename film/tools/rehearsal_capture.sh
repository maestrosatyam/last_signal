#!/usr/bin/env bash
# REHEARSAL ONLY: capture one devsim take (browser via CDP + a script(1) terminal pane).
# DEV SIMULATOR FOOTAGE, NOT QNX. Never published; used to prove the edit pipeline.
#
#   bash film/tools/rehearsal_capture.sh CAP_DIR SECONDS "devsim args..." [URL_QUERY]
#   e.g. bash film/tools/rehearsal_capture.sh film/captures/CAP-01-DEV 56 "--film"
#
# One capture at a time. Chromium is headless (no GPU), 1920x1080 @1.5x -> 2880x1620 frames.
set -euo pipefail
cd "$(dirname "$0")/../.."
CAP="$1"; SECS="$2"; DARGS="$3"; Q="${4:-?film=1}"; VW="${VW:-1920}"; VH="${VH:-1080}"
mkdir -p "$CAP"
PROFILE=$(mktemp -d /tmp/ls-cdp-XXXX)
/snap/bin/chromium --headless=new --disable-gpu --hide-scrollbars --force-device-scale-factor=1.5 \
  --remote-debugging-port=9222 --window-size=$VW,$VH --user-data-dir="$PROFILE" about:blank \
  >"$CAP/chromium.log" 2>&1 &
CHR=$!
for i in $(seq 100); do curl -s http://127.0.0.1:9222/json/version >/dev/null && break; sleep 0.1; done
date +%s%3N >"$CAP/devsim.start_wall_ms"
# shellcheck disable=SC2086
nice -n 5 host/devsim/devsim --web host/web $DARGS >"$CAP/devsim.log" 2>&1 &
DEV=$!
date +%s%3N >"$CAP/term.start_wall_ms"
script -q -E never --log-timing "$CAP/term.tim" --log-out "$CAP/term.log" \
  -c "python3 film/tools/rehearsal_pane.py --events $CAP/events.ndjson --seconds $((SECS + 2))" </dev/null >/dev/null 2>&1 &
TERM_PID=$!
node film/tools/cdp_record.mjs --port 9222 --out "$CAP/browser" --url "http://127.0.0.1:8080/$Q" \
  --width "$VW" --height "$VH" --scale 1.5 --quality 92 --seconds "$SECS" --close-browser 2>&1 | tee "$CAP/recorder.log"
sleep 1
kill "$DEV" 2>/dev/null || true
wait "$TERM_PID" 2>/dev/null || true
kill "$CHR" 2>/dev/null || true
echo "devsim args: $DARGS  url query: $Q" >"$CAP/README.txt"
echo "REHEARSAL ONLY - DEV SIMULATOR FOOTAGE, NOT QNX" >>"$CAP/README.txt"
cat "$CAP/browser/meta.json"
