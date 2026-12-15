#!/usr/bin/env python3
"""Log film anchor events from the bench relay's SSE stream (http://127.0.0.1:8081/bench-events) with the
host wall clock at receipt, in the shape compose.py --sync-events expects. Read-only observer.

Mapping (QNX stream kinds, docs/STREAM.md): kill(proc dmi) -> kill_dmi; restart(proc dmi) -> dmi_reconnect;
first denied -> das_misbehave; first cycle/status with mode_name INT_EB -> eb; first truth speed 0 after
motion -> standstill. stress_on has no stream event: take it from the run's markers.ndjson (host clock).
Also writes speed.csv (host_wall_ms, speed_true_mps) at ~10 Hz for the score's cab rumble.

  python3 film/tools/film_events.py --out CAP/events.ndjson --speed CAP/speed.csv --seconds 150
"""
import argparse, json, time, urllib.request

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--url", default="http://127.0.0.1:8081/bench-events")
    ap.add_argument("--out", required=True); ap.add_argument("--speed", required=True)
    ap.add_argument("--seconds", type=float, default=150)
    a = ap.parse_args()
    out, sp = open(a.out, "w"), open(a.speed, "w"); sp.write("host_wall_ms,speed_mps\n")
    seen, moving, last_sp = set(), False, 0
    t_end = time.time() + a.seconds
    while time.time() < t_end:
        try:
            r = urllib.request.urlopen(a.url, timeout=5); break
        except Exception:
            time.sleep(0.1)
    else:
        raise SystemExit("bench stream never came up")
    def mark(name, m, extra=None):
        if name in seen:
            return
        seen.add(name)
        rec = {"name": name, "host_wall_ms": int(time.time() * 1000), "t_ns": m.get("t_ns"), "source": m.get("source")}
        rec.update(extra or {})
        out.write(json.dumps(rec) + "\n"); out.flush()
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
        ty = m.get("type")
        if ty == "event":
            k, d = m.get("kind"), m.get("detail", {})
            if k == "kill" and d.get("proc") == "dmi": mark("kill_dmi", m)
            elif k == "restart" and d.get("proc") == "dmi": mark("dmi_reconnect", m, {"down_ms": d.get("down_ms")})
            elif k == "denied": mark("das_misbehave", m, {"what": d.get("what"), "errno": d.get("errno_name")})
        elif ty in ("cycle", "status") and str(m.get("mode_name", "")).startswith("INT_EB"):
            mark("eb", m)
        elif ty == "truth":
            v = m.get("speed_true_mm_s", 0) / 1000.0
            now = int(time.time() * 1000)
            if now - last_sp >= 100:
                sp.write("%d,%.3f\n" % (now, v)); sp.flush(); last_sp = now
            if v > 5: moving = True
            if moving and v == 0: mark("standstill", m, {"pos_true_mm": m.get("pos_true_mm"), "eoa_mm": m.get("eoa_mm")})

if __name__ == "__main__":
    main()
