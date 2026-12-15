#!/usr/bin/env bash
# LAST SIGNAL — the judge path: build, boot QNX 8.0 on QEMU, run A/B/C, stats, charts.
#
#   host/bench/repro.sh                    full run (needs QNX SDP 8.0 + mkqnximage + KVM)
#   host/bench/repro.sh --replay RUN_DIR   recompute stats + charts from committed raw data only
#                                          (labelled REPLAY; output in RUN_DIR/replay/, nothing on a target)
#
# Env: QNX_SDP_ENV (default ~/qnx800/qnxsdp-env.sh), VM_DIR (default ~/qnxvm/x86_64-secure; built with
#      mkqnximage --secpol=secure --policy=target/secpol/lastsignal.policy if missing),
#      TARGET_IP + SSH_PORT (skip bring-up, use this target), RUN_ID, COOL_BELOW (thermal gate, C),
#      SEED (default 1), CONDITIONS (default A,B,C), APPROACHES (default from scenario),
#      NO_SECPOL=1 (plain image ~/qnxvm/x86_64, processes without secpol types)
# Heavy job: on a shared machine, first run `python3 ops/lock.py acquire <owner> <pid>` first;
# run.py refuses to start unless that lock is HELD.
set -euo pipefail
repo="$(cd "$(dirname "$0")/../.." && pwd)"
py="${PYTHON:-python3}"
bench="$repo/host/bench"

if [ "${1:-}" = "--replay" ]; then
  run="${2:?usage: repro.sh --replay evidence/runs/<run_id>}"
  out="$run/replay"
  echo "== REPLAY: recomputing from committed raw data in $run (no target involved) =="
  dev=(); [ -n "${BENCH_DEV:-}" ] && dev=(--dev)   # DEV ONLY self-test of this path on devsim data under /tmp
  "$py" "$bench/stats.py" "$run" --replay --out "$out" "${dev[@]}"
  "$py" "$bench/charts.py" "$out"
  echo "== REPLAY results: $out/results.md  charts: $out/charts/ =="
  if [ -f "$run/results.json" ]; then
    "$py" - "$run/results.json" "$out/results.json" <<'EOF'
import json, sys
a, b = (json.load(open(p)) for p in sys.argv[1:3])
diff = []
for c in a["conditions"]:
    for k in ("n_cycles", "lateness_us", "missed_cycles_reported", "tick_capture_latency_us",
              "tick_gaps", "position_error_mm", "stop_margin_m", "denied_total", "ring_drops"):
        if a["conditions"][c].get(k) != b["conditions"].get(c, {}).get(k):
            diff.append("%s.%s" % (c, k))
print("REPLAY matches the committed results.json" if not diff else "REPLAY DIFFERS from committed results in: " + ", ".join(diff))
EOF
  fi
  exit 0
fi

export OMP_NUM_THREADS=1 OPENBLAS_NUM_THREADS=1 MKL_NUM_THREADS=1 MAKEFLAGS=-j1
sdp_env="${QNX_SDP_ENV:-$HOME/qnx800/qnxsdp-env.sh}"
[ -f "$sdp_env" ] || { echo "NOT READY: no QNX SDP 8.0 env at $sdp_env (install QNX SDP 8.0; see README)"; exit 2; }
# shellcheck disable=SC1090
source "$sdp_env" >/dev/null

echo "== 1/5 build: make -C target TARGET=qnx ARCH=x86_64 =="
make -C "$repo/target" TARGET=qnx ARCH=x86_64

ip="${TARGET_IP:-}"; port="${SSH_PORT:-22}"
if [ -z "$ip" ]; then
  # The path that worked on the reference laptop: mkqnximage builds the image, tools/qnx/run_qemu.sh
  # boots it with QEMU user-mode networking (no host bridge/sudo): ssh on 127.0.0.1:10022.
  if [ -n "${NO_SECPOL:-}" ]; then vm="${VM_DIR:-$HOME/qnxvm/x86_64}"; secpol=(--secpol=no)
  else vm="${VM_DIR:-$HOME/qnxvm/x86_64-secure}"
       secpol=(--secpol=secure "--policy=$repo/target/secpol/lastsignal.policy"); fi
  echo "== 2/5 QEMU target: $vm (${secpol[*]}) =="
  if [ ! -f "$vm/output/ifs.bin" ]; then
    [ -f "$HOME/.ssh/id_rsa.pub" ] || { echo "NOT READY: need ~/.ssh/id_rsa.pub for the image's root login"; exit 3; }
    mkdir -p "$vm"
    (cd "$vm" && mkqnximage --type=qemu --arch=x86_64 --cpu=2 --ram=1G --ssh-ident="$HOME/.ssh/id_rsa.pub" \
       "${secpol[@]}" --noprompt --build)
  fi
  bash "$repo/tools/qnx/run_qemu.sh" "$vm" start
  for _ in $(seq 1 45); do
    sleep 4; "$repo/tools/qnx/tssh.sh" -o ConnectTimeout=3 true 2>/dev/null && break
  done
  "$repo/tools/qnx/tssh.sh" -o ConnectTimeout=3 'uname -a' || { echo "NOT READY: no ssh to the QEMU target"; exit 3; }
  ip=127.0.0.1; port=10022
fi
echo "target: $ip:$port   (stop the VM afterwards: tools/qnx/run_qemu.sh <vm_dir> stop)"

run_id="${RUN_ID:-repro-$(date -u +%Y%m%dT%H%M%SZ)}"
echo "== 3/5 run conditions ${CONDITIONS:-A,B,C} (seed ${SEED:-1}) -> evidence/runs/$run_id =="
args=(--target "$ip" --ssh-port "$port" --seed "${SEED:-1}" --conditions "${CONDITIONS:-A,B,C}" --no-stats
      --run-id "$run_id")
[ -n "${APPROACHES:-}" ] && args+=(--approaches "$APPROACHES")
[ -n "${NO_SECPOL:-}" ] && args+=(--no-secpol)
[ -n "${COOL_BELOW:-}" ] && args+=(--cool-below "$COOL_BELOW")
set +e
"$py" "$bench/run.py" "${args[@]}"
rc=$?
set -e
run="$repo/evidence/runs/$run_id"
if [ $rc -ne 0 ]; then echo "NOT READY: run.py exit $rc — see $run/run.json and run.log"; exit $rc; fi

echo "== 4/5 stats =="
"$py" "$bench/stats.py" "$run"
echo "== 5/5 charts =="
"$py" "$bench/charts.py" "$run"
echo
echo "== SUMMARY ($run) =="
sed -n '1,60p' "$run/results.md"
echo "charts: $run/charts/  raw: $run/<A|B|C>/raw.ndjson  manifest: $run/run.json"
