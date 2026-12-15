#!/usr/bin/env python3
"""REHEARSAL ONLY: line-oriented terminal pane for the devsim film take.

Subscribes to devsim's TEST BENCH stream (http://127.0.0.1:8081/bench-events, the stream that
never passes through the killable DMI), prints one line per event plus a 1 Hz status line, and
writes the film anchor events (host wall clock at receipt) to an events.ndjson in the shape
compose.py --sync-events expects. Run inside script(1) so term_render.py can re-typeset it.

This pane stands in for the QNX terminal (scenario runner log + secpolmonitor + pidin) until the
real target exists. Everything it shows comes from devsim (host Linux, DEV ONLY): the kill,
denials and stress events in --film mode are SYNTHETIC, and the pane says so.

  python3 film/tools/rehearsal_pane.py --url http://127.0.0.1:8081/bench-events --events OUT.ndjson
"""
import argparse, json, sys, time, urllib.request

MAP = {"kill": "kill_dmi", "denied": "das_misbehave", "stress_on": "stress_on",
       "stopped": "standstill", "restart": "dmi_reconnect"}

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--url", default="http://127.0.0.1:8081/bench-events")
    ap.add_argument("--events", required=True)
    ap.add_argument("--seconds", type=float, default=60)
    a = ap.parse_args()
    out = open(a.events, "w"); seen = set()
    print("host$ devsim --web host/web --film      # DEV ONLY: host Linux, NOT QNX", flush=True)
    print("host$ follow /bench-events  (kill/denied/stress are SYNTHETIC in devsim)", flush=True)
    t_end = time.time() + a.seconds
    while time.time() < t_end:
        try:
            r = urllib.request.urlopen(a.url, timeout=5)
            break
        except Exception:
            time.sleep(0.05)
    else:
        sys.exit("bench stream never came up")
    last_status = -1
    for raw in r:
        if time.time() > t_end:
            break
        ln = raw.decode("utf-8", "replace").strip()
        if not ln.startswith("data:"):
            continue
        try:
            m = json.loads(ln[5:])
        except ValueError:
            continue
        wall = int(time.time() * 1000)
        t = m.get("t_ns", 0) / 1e9
        if m.get("type") == "event":
            k = m.get("kind"); d = m.get("detail", {})
            name = MAP.get(k)
            if k == "intervention" and d.get("mode") == "INT_EB":
                name = "eb"
            if name and name not in seen:
                seen.add(name)
                out.write(json.dumps({"name": name, "host_wall_ms": wall, "sim_t_s": round(t, 3),
                                      "devsim_kind": k, "synthetic": m.get("synthetic", False)}) + "\n"); out.flush()
            syn = "  (SYNTHETIC)" if m.get("synthetic") else ""
            if k == "kill":
                txt = "kill -9 %s%s" % (d.get("proc", "?"), syn)
            elif k == "denied":
                txt = "DENIED %s: %s -> %s%s" % (d.get("who"), d.get("what"), d.get("errno_name"), syn)
            elif k == "intervention":
                txt = "INTERVENTION %s reason=%s at %.1f m/s" % (d.get("mode"), d.get("reason"), d.get("speed_mm_s", 0) / 1000)
            elif k == "stopped":
                txt = "STOPPED margin=%.1f m before EoA (devsim)" % (d.get("margin_mm", 0) / 1000)
            elif k == "restart":
                txt = "dmi restarted after %.0f ms%s" % (d.get("down_ms", 0), syn)
            elif k == "stress_on":
                txt = "stress_on threads=%s%s  (no load applied in devsim)" % (d.get("threads"), syn)
            else:
                txt = k
            print("[t=%6.2f s] %s" % (t, txt), flush=True)
        elif m.get("type") == "truth" and int(t) != last_status:   # bench stream: lineside ground truth, 1 Hz
            last_status = int(t)
            print("[t=%6.2f s]   v=%5.1f m/s  to signal=%6.1f m  brake=%s  (simulated truth)" % (
                t, m.get("speed_true_mm_s", 0) / 1000, (m.get("eoa_mm", 0) - m.get("pos_true_mm", 0)) / 1000,
                m.get("brake_applied", 0)), flush=True)

if __name__ == "__main__":
    main()
