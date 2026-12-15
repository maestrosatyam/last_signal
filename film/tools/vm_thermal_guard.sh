#!/usr/bin/env bash
# Film capture guard: stop the QNX VM if acpitz or x86_pkg_temp >= 84 C on two samples 3 s apart.
#   bash film/tools/vm_thermal_guard.sh ~/qnxvm/x86_64-secure LOGFILE &
vm="$1"; log="$2"; hot=0; cd "$(dirname "$0")/../.."
while [ -f "$vm/output/qemu.pid" ]; do
  hi=0; for z in /sys/class/thermal/thermal_zone*; do t=$(( $(cat $z/temp)/1000 )); case "$(cat $z/type)" in acpitz|x86_pkg_temp) (( t>hi )) && hi=$t;; esac; done
  if (( hi>=84 )); then hot=$((hot+1)); echo "$(date -u +%T) ${hi}C hot=$hot" >>"$log"; else hot=0; fi
  if (( hot>=2 )); then echo "$(date -u +%T) STOP VM at ${hi}C" >>"$log"; bash tools/qnx/run_qemu.sh "$vm" stop; fi
  sleep 3
done
