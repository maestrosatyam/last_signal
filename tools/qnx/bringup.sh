#!/usr/bin/env bash
# One-shot QNX 8.0 bring-up on this host: verify the SDP, build the starter
# pulse probe for x86_64 and aarch64le, create + boot a headless QEMU x86_64
# target with mkqnximage, deploy, run, and save evidence.
#
# Usage: tools/qnx/bringup.sh [vm_dir]
#   vm_dir defaults to ~/qnxvm/x86_64 (outside the repo: images are never committed).
# Env:   QNX_SDP_ENV (default ~/qnx800/qnxsdp-env.sh)
#
# Heavy job: acquire ops/lock.py first and keep ops/thermal.sh running.
set -euo pipefail

repo="$(cd "$(dirname "$0")/../.." && pwd)"
vm_dir="${1:-$HOME/qnxvm/x86_64}"
sdp_env="${QNX_SDP_ENV:-$HOME/qnx800/qnxsdp-env.sh}"
run_id="bringup-$(date -u +%Y%m%dT%H%M%SZ)"
out="$repo/evidence/target/$run_id"
mkdir -p "$out"
log() { echo "[$(date -u +%T)] $*" | tee -a "$out/bringup.log"; }

[ -f "$sdp_env" ] || { log "FAIL: no SDP env at $sdp_env (install QNX SDP 8.0 first)"; exit 2; }
# shellcheck disable=SC1090
source "$sdp_env" >/dev/null
export OMP_NUM_THREADS=1 MAKEFLAGS=-j1

log "host: $(uname -srm); QNX_HOST=$QNX_HOST QNX_TARGET=$QNX_TARGET"
{ qcc -V 2>&1 || true; } > "$out/qcc-variants.txt"
log "qcc variants saved ($(wc -l < "$out/qcc-variants.txt") lines)"

# Build the starter probe for both architectures we may target.
for variant in gcc_ntox86_64 gcc_ntoaarch64le; do
  bin="$out/pulse_probe.$variant"
  cmd="qcc -V$variant -Wall -Wextra -O2 -o $bin $repo/tools/qnx/pulse_probe.c"
  log "build: $cmd"
  if $cmd >"$out/build.$variant.txt" 2>&1; then
    sha256sum "$bin" | tee -a "$out/bringup.log"
    file "$bin" >> "$out/bringup.log"
  else
    log "build FAILED for $variant (see build.$variant.txt)"
  fi
done

# Create the QEMU target once; reuse it on later runs.
mkdir -p "$vm_dir"
cd "$vm_dir"
if [ ! -d output ]; then
  log "mkqnximage --type=qemu --arch=x86_64 in $vm_dir"
  mkqnximage --type=qemu --arch=x86_64 --cpu=2 --ram=1G --ssh-ident="${SSH_IDENT:-$HOME/.ssh/id_rsa.pub}" --noprompt >"$out/mkqnximage.txt" 2>&1
fi
mkqnximage --options > "$out/mkqnximage-options.txt" 2>&1 || true
mkqnximage --help=brief > "$out/mkqnximage-help.txt" 2>&1 || true
log "booting headless"
mkqnximage --run=-h >"$out/run.txt" 2>&1 &
for _ in $(seq 1 60); do
  ip="$(mkqnximage --getip 2>/dev/null | tr -d '[:space:]' || true)"
  [ -n "$ip" ] && ssh -o BatchMode=yes -o StrictHostKeyChecking=no -o ConnectTimeout=3 \
      root@"$ip" true 2>/dev/null && break
  sleep 5
done
[ -n "${ip:-}" ] || { log "FAIL: target never reported an IP (see output/qemu.out)"; exit 3; }
log "target ip: $ip"
echo "$ip" > "$out/target-ip.txt"

ssh_t() { ssh -o StrictHostKeyChecking=no root@"$ip" "$@"; }
ssh_t 'uname -a; pidin info | head -5' > "$out/target-identity.txt" 2>&1 || true
scp -o StrictHostKeyChecking=no "$out/pulse_probe.gcc_ntox86_64" root@"$ip":/tmp/pulse_probe
set +e
ssh_t /tmp/pulse_probe > "$out/pulse_probe.stdout" 2>&1
rc=$?
set -e
echo "exit=$rc" >> "$out/pulse_probe.stdout"
log "pulse probe exit=$rc: $(head -1 "$out/pulse_probe.stdout")"
log "evidence in ${out#$repo/}"
