#!/usr/bin/env bash
# Boot a mkqnximage-built QNX 8.0 x86_64 image with QEMU user-mode networking
# (no host bridge / sudo needed). Same kernel, disk and devices as mkqnximage's
# runimage, except -netdev user with port forwards:
#   localhost:10022 -> target :22 (ssh)    localhost:8080 -> target :8080 (dmi)
#   localhost:9100  -> target :9100 (exporter)
#   localhost:9200  -> target :9200 (seqloop in-line DMI, condition A display-stall fault)
# Usage: tools/qnx/run_qemu.sh [vm_dir] [start|stop|status]
# Env:   QEMU_SMP=N overrides the image's --cpu count (vCPUs) for this boot.
set -euo pipefail
vm="${1:-$HOME/qnxvm/x86_64}"; cmd="${2:-start}"
cd "$vm"
pidf=output/qemu.pid
case "$cmd" in
  stop) [ -f "$pidf" ] && kill "$(cat "$pidf")" 2>/dev/null; rm -f "$pidf"; echo stopped; exit 0 ;;
  status) [ -f "$pidf" ] && kill -0 "$(cat "$pidf")" 2>/dev/null && echo running || echo stopped; exit 0 ;;
esac
cpus=$(sed -n "s/^OPT_CPU='\(.*\)'/\1/p" local/options || true)
ram=$(sed -n "s/^OPT_RAM='\(.*\)'/\1/p" local/options || true)
kvm=(-cpu max); [ -w /dev/kvm ] && kvm=(--enable-kvm -cpu host)
cpus="${QEMU_SMP:-${cpus:-2}}"
nice -n 5 qemu-system-x86_64 -smp "$cpus" "${kvm[@]}" -m "${ram:-1G}" \
  -drive file=output/disk-qemu.vmdk,if=ide,id=drv0 \
  -netdev user,id=net0,hostfwd=tcp:127.0.0.1:10022-:22,hostfwd=tcp:127.0.0.1:8080-:8080,hostfwd=tcp:127.0.0.1:9100-:9100,hostfwd=tcp:127.0.0.1:9200-:9200 \
  -device virtio-net-pci,netdev=net0 \
  -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-pci,rng=rng0 \
  -kernel output/ifs.bin -display none -vga none -serial file:output/qemu.out -monitor none \
  -pidfile "$pidf" -daemonize $(cat output/build/qemu_options 2>/dev/null)
echo "started pid $(cat "$pidf") (-smp $cpus); console log: $vm/output/qemu.out"
