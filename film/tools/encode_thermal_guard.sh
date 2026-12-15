#!/usr/bin/env bash
# Encode guard: SIGSTOP our ffmpeg/x264 children at >= 82 C (acpitz or x86_pkg_temp), SIGCONT below 74 C.
# The laptop powered off once during an encode (15 Dec, ~86 C); this keeps encodes well under that.
#   bash film/tools/encode_thermal_guard.sh "compose.py" LOGFILE &      (exits when the watched command is gone)
pat="$1"; log="$2"; paused=0
while pgrep -f "$pat" >/dev/null; do
  hi=0; for z in /sys/class/thermal/thermal_zone*; do t=$(( $(cat $z/temp)/1000 )); case "$(cat $z/type)" in acpitz|x86_pkg_temp) (( t>hi )) && hi=$t;; esac; done
  if (( paused==0 && hi>=82 )); then pkill -STOP -x ffmpeg; paused=1; echo "$(date -u +%T) PAUSE at ${hi}C" >>"$log"; fi
  if (( paused==1 && hi<74 )); then pkill -CONT -x ffmpeg; paused=0; echo "$(date -u +%T) RESUME at ${hi}C" >>"$log"; fi
  sleep 2
done
(( paused==1 )) && pkill -CONT -x ffmpeg; echo "$(date -u +%T) guard exit" >>"$log"
