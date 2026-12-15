#!/bin/bash
# Host integration test for the exporter (host Linux; POSIX shm + TCP).
set -eu
BIN=${1:?exporter} PROD=${2:?producer}
NAME="t$$"
PORT=${PORT:-19100}
OUT=$(mktemp)
# A fresh brake liveness snapshot (ls_brake_shm_t, LS_SHM_BRAKE) so the health record can be checked.
BRAKE_SHM=/dev/shm/ls_brake
HAD_BRAKE=0; [ -e "$BRAKE_SHM" ] && HAD_BRAKE=1
if [ $HAD_BRAKE = 0 ]; then
python3 - "$BRAKE_SHM" <<'PY' &
import struct, sys, time, os
# refreshed every 200 ms like brake: seqlock, version, pid, rsvd, t_pub_ns, level, cut,
# reason, latched, accepted, rejected, t_last_change (ls_brake_shm_t, host layout)
t_end = time.time() + 5.5
while time.time() < t_end:
    b = struct.pack("<IIIIQBBBBIIQ", 2, 1, os.getpid(), 0, time.monotonic_ns(), 2, 1, 6, 1, 3, 1, 0)
    mode = "r+b" if os.path.exists(sys.argv[1]) else "wb"   # never truncate a mapped object
    with open(sys.argv[1], mode) as f: f.seek(0); f.write(b)
    time.sleep(0.2)
PY
WRITER=$!
fi
"$BIN" --port "$PORT" --rings "$NAME" --source host-test --duration 4 --run-id test-run --condition B 2>/dev/null &
EXP=$!
sleep 0.3
python3 - "$PORT" > "$OUT" <<'PY' &
import socket, sys, time
s = socket.create_connection(("127.0.0.1", int(sys.argv[1])))
s.settimeout(5); data = b""
t = time.time()
while time.time() - t < 4.5:
    try:
        b = s.recv(65536)
    except socket.timeout:
        break
    if not b: break
    data += b
sys.stdout.write(data.decode())
PY
CLI=$!
sleep 0.2
"$PROD" "$NAME" > /tmp/prod.$$ ; wait $EXP; wait $CLI
rm -f "/dev/shm/ls_ring_$NAME"
cyc=$(grep -c '"type":"cycle"' "$OUT" || true); tru=$(grep -c '"type":"truth"' "$OUT" || true)
drops=$(grep -o 'drops=[0-9]*' /tmp/prod.$$ | cut -d= -f2); rm -f /tmp/prod.$$
last=$(grep '"type":"metrics"' "$OUT" | tail -1)
echo "$last" | grep -q "\"ring_drops\":$drops" || { echo "FAIL metrics drops ($drops): $last"; exit 1; }
[ "$cyc" = 20 ] || { echo "FAIL cycles $cyc"; exit 1; }
[ $((tru + drops)) = 100 ] || { echo "FAIL truth $tru + drops $drops != 100"; exit 1; }
grep -q '"lateness_ns":5000' "$OUT" || { echo "FAIL decode"; exit 1; }
head -1 "$OUT" | grep -q '"type":"run".*"run_id":"test-run","condition":"B","target":"' || { echo "FAIL run record first"; exit 1; }
grep -q '"type":"health".*"proc":"vitalwd","alive":false' "$OUT" || { echo "FAIL vitalwd health"; exit 1; }
if [ $HAD_BRAKE = 0 ]; then
  wait $WRITER 2>/dev/null || true
  grep -q '"type":"health".*"proc":"brake","alive":true.*"level":2.*"latched":true,"reason":6' "$OUT" || { echo "FAIL brake health"; exit 1; }
  rm -f "$BRAKE_SHM"
fi
echo "test_exporter (host Linux): PASS (20 cycles, $tru truth, $drops producer drops counted)"
rm -f "$OUT"
