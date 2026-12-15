#!/bin/sh
# Host integration test for devsim (DEV ONLY — not QNX evidence).
# Starts devsim on a free port, checks SSE stream, /health, POST /input,
# POST /inject, static files and a stalled SSE client. Usage: test_devsim.sh ./devsim
set -eu
DEVSIM=${1:-./devsim}
PORT=${PORT:-18080}
TMP=$(mktemp -d)
trap 'kill $PID 2>/dev/null || true; kill $STALL 2>/dev/null || true; rm -rf "$TMP"' EXIT
mkdir -p "$TMP/web"
echo '<!doctype html><title>t</title>ok' > "$TMP/web/index.html"
"$DEVSIM" --port "$PORT" --web "$TMP/web" --speed 4 --driver reckless 2>"$TMP/err" &
PID=$!
sleep 0.5
fail() { echo "test_devsim: FAIL: $*"; cat "$TMP/err"; exit 1; }
grep -q "DEV ONLY" "$TMP/err" || fail "banner missing"
# stalled client: connects to /events and never reads
( exec 3<>/dev/tcp/127.0.0.1/$PORT; printf 'GET /events HTTP/1.1\r\nHost: x\r\n\r\n' >&3; sleep 30 ) &
STALL=$!
curl -s "http://127.0.0.1:$PORT/health" | grep -q '"source":"devsim"' || fail "/health"
curl -s "http://127.0.0.1:$PORT/" | grep -q ok || fail "static index"
code=$(curl -s -o /dev/null -w '%{http_code}' "http://127.0.0.1:$PORT/../etc/passwd")
[ "$code" = 403 ] || [ "$code" = 400 ] || [ "$code" = 404 ] || fail "traversal not blocked ($code)"
timeout 3 curl -sN "http://127.0.0.1:$PORT/events" > "$TMP/sse" || true
grep -c '^data: ' "$TMP/sse" > "$TMP/n"
[ "$(cat "$TMP/n")" -ge 20 ] || fail "too few SSE messages ($(cat "$TMP/n"))"
grep -q '^data: {"v":1,"type":"track","source":"devsim"' "$TMP/sse" || fail "track first message"
grep -q '"type":"status","source":"devsim"' "$TMP/sse" || fail "status"
grep -q '"type":"advice","source":"devsim"' "$TMP/sse" || fail "advice"
grep -q '"type":"truth"' "$TMP/sse" && fail "truth leaked into DMI stream"
BP=$((PORT+1))
timeout 3 curl -sN "http://127.0.0.1:$BP/bench-events" > "$TMP/bench" || true
grep -q '^data: {"v":1,"type":"track","source":"devsim"' "$TMP/bench" || fail "bench track first"
grep -q '"type":"truth","source":"devsim"' "$TMP/bench" || fail "bench truth"
grep -q '"type":"cycle","source":"devsim"' "$TMP/bench" || fail "bench cycle"
grep -q '"type":"metrics","source":"devsim"' "$TMP/bench" || fail "bench metrics"
grep -q '"type":"status"' "$TMP/bench" && fail "status leaked into bench stream"
if grep '^data: ' "$TMP/sse" | grep -v '"source":"devsim"' | grep -q .; then fail "payload without source"; fi
curl -s -X POST -d '{"power_notch":0,"acknowledge":1}' "http://127.0.0.1:$PORT/input" | grep -q '"ok":true' || fail "POST /input"
code=$(curl -s -o /dev/null -w '%{http_code}' -X POST -d '{"power_notch":9}' "http://127.0.0.1:$PORT/input")
[ "$code" = 400 ] || fail "bad input accepted ($code)"
( timeout 4 curl -sN "http://127.0.0.1:$BP/bench-events" > "$TMP/bench2" || true ) &
B2=$!
sleep 0.3
curl -s -X POST -d '{"kind":"kill"}' "http://127.0.0.1:$BP/inject" | grep -q '"synthetic":true' || fail "inject kill"
sleep 0.2
code=$(curl -s -o /dev/null -w '%{http_code}' "http://127.0.0.1:$PORT/health" || true)
[ "$code" = 000 ] || fail "DMI still up after synthetic kill ($code)"
sleep 2.5
curl -s "http://127.0.0.1:$PORT/health" | grep -q '"ok":true' || fail "DMI did not restart"
wait $B2
grep -q '"kind":"kill","synthetic":true' "$TMP/bench2" || fail "kill event on bench"
grep -q '"kind":"restart","synthetic":true' "$TMP/bench2" || fail "restart event on bench"
grep -q '"type":"truth"' "$TMP/bench2" || fail "bench kept streaming"
kill -0 $PID || fail "devsim died"
echo "test_devsim (host Linux, DEV ONLY): PASS ($(cat "$TMP/n") SSE messages in 3 s, stalled client tolerated, bench survives DMI kill)"
