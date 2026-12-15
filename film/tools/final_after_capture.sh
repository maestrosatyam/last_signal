#!/usr/bin/env bash
# After a new hero take: re-typeset the target pane, rebuild the take, sync events, regenerate the score.
#   bash film/tools/final_after_capture.sh film/captures/CAP-01/takeN RUN_ID
set -euo pipefail
cd "$(dirname "$0")/../.."
CAP="$1"; RID="$2"; export OMP_NUM_THREADS=1
python3 film/tools/term_render.py --log "$CAP/term.log" --timing "$CAP/term.tim" --out "$CAP/term.mp4" --size 1094x1620 --font-px 22 \
  --label "terminal · QNX 8.0 target on QEMU (ssh, RR 23) · script(1) re-typeset, timing preserved"
python3 - "$CAP" "$RID" <<'PY'
import json, sys, datetime
cap, rid = sys.argv[1:3]
ev = [json.loads(l) for l in open(cap + "/events.ndjson")]
for l in open("evidence/runs/%s/B/markers.ndjson" % rid):
    m = json.loads(l)
    if m["label"] == "stress_on":
        ev.append({"name": "stress_on", "host_wall_ms": int(datetime.datetime.fromisoformat(m["host_utc"]).timestamp() * 1000),
                   "source": "evidence/runs/%s/B/markers.ndjson (host clock at ssh launch)" % rid})
open(cap + "/events_film.ndjson", "w").write("".join(json.dumps(e) + "\n" for e in ev))
f0 = json.load(open(cap + "/browser/meta.json"))["first_frame_wall_ms"]
for e in ev: print("%-14s %7.2f s" % (e["name"], (e["host_wall_ms"] - f0) / 1000))
PY
