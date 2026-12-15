#!/usr/bin/env bash
# Capture one REAL QNX film take: headless Chromium (CDP screencast) of host/web in film mode fed LIVE by
# the QNX target's dmi (:8080, killable) and the bench relay (:8081), a script(1) recording of a live
# target terminal pane, and host-clock anchor events. The run itself is an ordinary host/bench/run.py run.
#   bash film/tools/qnx_capture.sh CAP_DIR SECONDS COND RUN_ID [URL_EXTRA]
# The page files are served by a host static server (same host/web the dmi serves) so the recorder can be
# rolling before lsrun starts; every data byte on screen comes from the QNX target's streams.
set -euo pipefail
cd "$(dirname "$0")/../.."
CAP="$1"; SECS="$2"; COND="$3"; RUN_ID="$4"; EXTRA="${5:-}"
mkdir -p "$CAP"
python3 -m http.server 8090 --bind 127.0.0.1 --directory host/web >"$CAP/static.log" 2>&1 & WEB=$!
python3 film/tools/bench_late_join.py --listen 8082 ${INJECT_TRACK:+--inject-track "$INJECT_TRACK"} >"$CAP/benchjoin.log" 2>&1 & BJ=$!
SCALE="${SCALE:-1.0}"
PROFILE=$(mktemp -d /tmp/ls-cdp-XXXX)
taskset -c 3 nice -n 5 /snap/bin/chromium --headless=new --disable-gpu --hide-scrollbars --force-device-scale-factor=$SCALE \
  --remote-debugging-port=9222 --window-size=1920,1080 --user-data-dir="$PROFILE" about:blank >"$CAP/chromium.log" 2>&1 & CHR=$!
for i in $(seq 100); do curl -s http://127.0.0.1:9222/json/version >/dev/null && break; sleep 0.1; done
python3 film/tools/film_events.py --out "$CAP/events.ndjson" --speed "$CAP/speed.csv" --seconds $((SECS + 120)) & EV=$!
date +%s%3N >"$CAP/term.start_wall_ms"
script -q -E never --log-timing "$CAP/term.tim" --log-out "$CAP/term.log" \
  -c "bash film/tools/target_pane.sh $((SECS + 100))" </dev/null >/dev/null 2>&1 & TP=$!
( cd host/bench && exec python3 run.py --target 127.0.0.1 --ssh-port 10022 --conditions "$COND" --approaches 1 \
    --cool-below 75 --source qnx-qemu \
    --platform-label 'QNX 8.0 on QEMU/KVM (x86_64, 1 vCPU), secpol secure (target/secpol/lastsignal.policy); film take, recorders active' \
    --run-id "$RUN_ID" ) >"$CAP/run.out" 2>&1 & RUN=$!
# start recording at once: the page shows its connecting state until the dmi and the relay are up
# (the bench stream re-attaches on its own when the relay starts), so the take has the longest pre-roll
date -u +%FT%T.%3NZ >"$CAP/recorder_start_utc"
node film/tools/cdp_record.mjs --port 9222 --out "$CAP/browser" \
  --url "http://127.0.0.1:8090/?film=1&live=http://127.0.0.1:8080/events&bench=http://127.0.0.1:8082/bench-events$EXTRA" \
  --width 1920 --height 1080 --scale "$SCALE" --quality 88 --nth "${NTH:-1}" --seconds "$SECS" --close-browser 2>&1 | tee "$CAP/recorder.log"
wait "$RUN" || echo "run.py exit $?" >>"$CAP/run.out"
kill "$TP" "$EV" "$WEB" "$BJ" "$CHR" 2>/dev/null || true
echo "cond $COND run $RUN_ID url-extra '$EXTRA' secs $SECS" >"$CAP/README.txt"
cat "$CAP/browser/meta.json"; cat "$CAP/events.ndjson"
