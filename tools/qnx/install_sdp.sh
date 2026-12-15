#!/usr/bin/env bash
# Install QNX SDP 8.0 + quick-start packages with the QNX Software Center CLI.
# You type the myQNX password once at the hidden prompt; it is passed
# only to qnxsoftwarecenter_clt and never written to disk or the repo.
# Tries every documented route in one session and logs what the account can see.
#
# Usage: bash tools/qnx/install_sdp.sh <myqnx-email>
set -uo pipefail
user="${1:?usage: install_sdp.sh <myqnx-email>}"
clt="$HOME/qnx/qnxsoftwarecenter/qnxsoftwarecenter_clt"
dest="$HOME/qnx800"
log="$HOME/qnx/install_sdp.log"
[ -x "$clt" ] || { echo "Software Center CLI not found at $clt"; exit 2; }

read -r -s -p "myQNX password for $user (hidden): " pw; echo
run() { echo "+ qnxsoftwarecenter_clt $*" | tee -a "$log"; "$clt" -myqnx.user "$user" -myqnx.password "$pw" "$@" 2>&1 | tee -a "$log"; return "${PIPESTATUS[0]}"; }
ok() { [ -f "$dest/qnxsdp-env.sh" ]; }

echo "== $(date -u +%FT%TZ) install start (v2)" | tee -a "$log"
run -syncLicenseKeys
key=$(grep -o 'License key check failed: [A-Z0-9-]*' "$log" | tail -1 | awk '{print $NF}')
[ -n "$key" ] && run -addLicenseKey "$key"
unset key
run -activateAll
run -testConnections
run -mirror
run -listAccessible > "$HOME/qnx/accessible.txt" 2>&1
echo "accessible lines: $(grep -c . "$HOME/qnx/accessible.txt")"
grep -E "^com\.qnx\.qnx800\.(target|host|quickstart)" "$HOME/qnx/accessible.txt" | head -20

ok || run -installBaseline com.qnx.qnx800 -destination "$dest"
ok || run -installBaseline com.qnx.qnx800.patchset806 -destination "$dest"
ok || run -cleanInstall -installBaseline com.qnx.qnx800 -destination "$dest"

if ok; then
  qs=$(grep -o -E "^com\.qnx\.qnx800\.quickstart\.(qemu|rpi5)" "$HOME/qnx/accessible.txt" | sort -u | paste -sd, -)
  [ -n "$qs" ] && run -destination "$dest" -installPackage "$qs"
  run -destination "$dest" -listInstalledRoots
fi
unset pw
echo "== $(date -u +%FT%TZ) install done" | tee -a "$log"
ok && echo "SDP READY" || echo "SDP NOT INSTALLED - see $log"
