#!/bin/sh
# scenario.sh iso|seq - the same interference, applied to either loop design.
# Run on the QNX target, as root, from the directory holding the binaries.
#   t=5 s  stall the display for 3 s (SIGSTOP / SIGCONT)
#   t=12 s kill the display (SIGKILL)
#   t=15 s CPU hog at FIFO 40 on every CPU for 10 s
# The loop runs 600 cycles (30 s); the wheel stops at 25 s so the final count is complete.
# Verified on QNX 8.0 on QEMU x86_64, 2026-12-15 (see ../index.md).
MODE=${1:-iso}
cd "$(dirname "$0")" || exit 1
for p in odo wheel loop display hog; do slay $p >/dev/null 2>&1; done
rm -f /dev/shmem/cl_status

./odo &
sleep 1
if [ "$MODE" = seq ]; then ./display -m server > /tmp/cl_display.log & else ./display > /tmp/cl_display.log & fi
DPID=$!
sleep 1
./wheel -t 25 &
./loop -m "$MODE" -n 600 &
LPID=$!

sleep 5;  echo "scenario[$MODE]: t=5  stall display (SIGSTOP)";  kill -STOP $DPID
sleep 3;  echo "scenario[$MODE]: t=8  resume display (SIGCONT)"; kill -CONT $DPID
sleep 4;  echo "scenario[$MODE]: t=12 kill display (SIGKILL)";   kill -KILL $DPID
sleep 3;  echo "scenario[$MODE]: t=15 CPU hog for 10 s";         ./hog -p 40 -t 10
wait $LPID
slay odo >/dev/null 2>&1
echo "scenario[$MODE]: done"
