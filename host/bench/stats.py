#!/usr/bin/env python3
"""LAST SIGNAL bench - statistics from raw NDJSON (Python 3.8+, stdlib only).

  stats.py RUN_DIR [--out DIR] [--replay]
      RUN_DIR/<A|B|C>/raw.ndjson (+ markers.ndjson, condition.json), RUN_DIR/run.json
      -> OUT/results.json, OUT/results.md, OUT/csv/<cond>_{cycles,ticks,truth,events}.csv
  stats.py --dev --raw B=/tmp/devsim.ndjson [--raw A=...] --out /tmp/dir
      DEV ONLY: accepts a devsim stream; refuses to write anywhere under evidence/.

Honesty rules enforced here (SPEC section 4):
  * A stream whose records carry source "devsim" is refused unless --dev is
    given, and --dev output is refused inside the repository's evidence/ tree.
  * Producer timestamps (t_ns) are only compared with t_ns from the same
    producer machine. Host clocks are never subtracted from target clocks.
  * Every output names where it ran, the clock, N and units, and lists the
    metrics where condition B is NOT better than A.

Percentiles: nearest-rank (value at rank ceil(q*N), 1-based) - no interpolation,
so every reported percentile is a value that was actually measured.
"""
import argparse
import bisect
import csv
import hashlib
import json
import re
import math
import os
import sys
from datetime import datetime, timezone

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import lsstream as L  # noqa: E402

REPO = os.path.abspath(os.path.join(HERE, "..", ".."))
EVIDENCE = os.path.join(REPO, "evidence")
CONDITIONS = {"A": "seqloop - sequential baseline, with interference",
              "B": "isolated processes, with interference",
              "C": "isolated processes, no interference (control)"}
PAIR_MAX_GAP_NS = 25000000      # truth samples are 10 ms apart; refuse to interpolate across > 25 ms
RESULTS_SCHEMA = "lastsignal-bench-results/1"


class Refused(Exception):
    pass


# ---- small numeric helpers ----------------------------------------------------
def pctl(sorted_vals, q):
    """Nearest-rank percentile of an ascending list; None if empty."""
    if not sorted_vals:
        return None
    k = max(1, int(math.ceil(q * len(sorted_vals))))
    return sorted_vals[min(k, len(sorted_vals)) - 1]


def dist(vals):
    v = sorted(x for x in vals if x is not None)
    if not v:
        return {"n": 0, "p50": None, "p95": None, "p99": None, "max": None, "min": None, "mean": None}
    return {"n": len(v), "min": v[0], "p50": pctl(v, 0.50), "p95": pctl(v, 0.95), "p99": pctl(v, 0.99),
            "max": v[-1], "mean": sum(v) / len(v)}


def sha256_file(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def inside(path, root):
    p = os.path.realpath(path)
    r = os.path.realpath(root)
    return p == r or p.startswith(r + os.sep)


# ---- segmentation ---------------------------------------------------------------
def load_markers(path):
    out = []
    if path and os.path.exists(path):
        with open(path, encoding="utf-8") as f:
            for ln in f:
                try:
                    m = json.loads(ln)
                except ValueError:
                    continue
                if isinstance(m, dict) and "line" in m:
                    out.append(m)
    return out


def segment(records, markers):
    """Split one condition's records into approaches.

    Preferred: relay markers {"label":"approach_start","line":N} (line index into
    raw.ndjson - no clock involved). Fallback: a producer restart, seen as the
    truth sim_ms or the cycle counter going backwards."""
    starts = sorted(int(m["line"]) for m in markers if str(m.get("label", "")).startswith("approach_start"))
    segs = []
    if starts:
        cur = [[] for _ in starts]
        pre = []
        for r in records:
            ln = r["line"]
            k = bisect.bisect_right(starts, ln) - 1
            (pre if k < 0 else cur[k]).append(r)
        segs = [s for s in cur if s]
        if pre and any(r["kind"] in ("cycle", "truth") for r in pre):
            segs.insert(0, pre)
        return segs, "relay markers"
    cur = []
    last_sim = None
    last_cyc = None
    for r in records:
        k = r["kind"]
        reset = False
        if k == "truth" and r.get("sim_ms") is not None:
            if last_sim is not None and r["sim_ms"] + 1000 < last_sim:
                reset = True
            last_sim = r["sim_ms"]
        elif k == "cycle" and r.get("cycle") is not None:
            if last_cyc is not None and r["cycle"] + 20 < last_cyc:
                reset = True
            last_cyc = r["cycle"]
        if reset and any(x["kind"] in ("cycle", "truth") for x in cur):
            segs.append(cur)
            cur = []
            if k == "truth":
                last_cyc = None
            else:
                last_sim = None
        cur.append(r)
    if cur:
        segs.append(cur)
    return segs, "producer counter reset"


# ---- per-segment analysis -------------------------------------------------------
def truth_index(truth):
    tt = [r for r in truth if r.get("t_ns") is not None and r.get("pos_true_mm") is not None]
    tt.sort(key=lambda r: r["t_ns"])
    return tt, [r["t_ns"] for r in tt]


def truth_at(tt, ts, t):
    """Linear interpolation of true position at producer time t; None if not bracketed."""
    i = bisect.bisect_left(ts, t)
    if i < len(ts) and ts[i] == t:
        return float(tt[i]["pos_true_mm"])
    if i == 0 or i >= len(ts):
        return None
    t0, t1 = ts[i - 1], ts[i]
    if t1 - t0 > PAIR_MAX_GAP_NS:
        return None
    p0, p1 = tt[i - 1]["pos_true_mm"], tt[i]["pos_true_mm"]
    return p0 + (p1 - p0) * (t - t0) / float(t1 - t0)


def find_stop(tt):
    """First standstill after motion that lasts to the end of the segment."""
    if not tt:
        return None
    moved = False
    stop_i = None
    for i, r in enumerate(tt):
        v = r.get("speed_true_mm_s") or 0
        if v > 0:
            moved = True
            stop_i = None
        elif moved and stop_i is None:
            stop_i = i
    last = tt[-1]
    eoa_last = last.get("eoa_mm")
    passed = any(r.get("eoa_mm") and r["pos_true_mm"] > r["eoa_mm"] for r in tt)
    if stop_i is None:
        return {"stopped": False, "t_ns": None, "pos_true_mm": last["pos_true_mm"], "eoa_mm": eoa_last,
                "margin_mm": (eoa_last - last["pos_true_mm"]) if eoa_last else None,
                "passed_eoa": passed, "note": "no standstill within the recorded segment"}
    r = tt[stop_i]
    eoa = r.get("eoa_mm")
    return {"stopped": True, "t_ns": r["t_ns"], "pos_true_mm": r["pos_true_mm"], "eoa_mm": eoa,
            "margin_mm": (eoa - r["pos_true_mm"]) if eoa else None, "passed_eoa": passed}


def analyse_segment(seg, markers, period_ns):
    cycles, ticks, truth, events, metrics = [], [], [], [], []
    seen_cyc = set()
    dup_cycles = 0
    for r in seg:
        k = r["kind"]
        if k == "cycle":
            if r.get("cycle") in seen_cyc:
                dup_cycles += 1
                continue
            seen_cyc.add(r.get("cycle"))
            cycles.append(r)
        elif k == "tick":
            ticks.append(r)
        elif k == "truth":
            truth.append(r)
        elif k == "event":
            events.append(r)
        elif k == "metrics":
            metrics.append(r)
    tt, ts = truth_index(truth)
    # stream-level time origin for charts: first producer timestamp in the segment
    t0 = None
    for r in seg:
        if r.get("t_ns") is not None and r["kind"] in ("cycle", "truth", "tick"):
            t0 = r["t_ns"] if t0 is None else min(t0, r["t_ns"])
    # position error at equal producer timestamps
    for c in cycles:
        c["pos_true_interp_mm"] = None
        c["pos_err_mm"] = None
        if c.get("t_ns") is not None and c.get("pos_est_mm") is not None and tt:
            p = truth_at(tt, ts, c["t_ns"])
            if p is not None:
                c["pos_true_interp_mm"] = p
                c["pos_err_mm"] = c["pos_est_mm"] - p
    # cycle accounting
    seqs = sorted(c["cycle"] for c in cycles if c.get("cycle") is not None)
    stream_missing = (seqs[-1] - seqs[0] + 1 - len(seqs)) if seqs else 0
    missed_ctr = [c["missed_cycles"] for c in cycles if c.get("missed_cycles") is not None]
    missed_reported = max(missed_ctr) if missed_ctr else None   # counter starts at 0 per producer start
    late = [c["lateness_ns"] for c in cycles if c.get("lateness_ns") is not None]
    late_ge_period = sum(1 for x in late if x >= period_ns)
    # ticks
    lat = []
    for t in ticks:
        te, tc = t.get("t_emit_ns"), t.get("t_capture_ns")
        if te and tc is not None and te > 0:
            t["latency_ns"] = tc - te
            lat.append(tc - te)
        else:
            t["latency_ns"] = t.get("latency_ns_reported")
            if t["latency_ns"] is not None:
                lat.append(t["latency_ns"])
    gaps_adv = sum(max(0, int(t["advance"]) - 1) for t in ticks if t.get("advance") is not None)
    gap_ctr = [t["tick_gaps"] for t in ticks if t.get("tick_gaps") is not None]
    tseq = sorted(t["tick_seq"] for t in ticks if t.get("tick_seq") is not None)
    tick_stream_missing = (tseq[-1] - tseq[0] + 1 - len(set(tseq))) - gaps_adv if tseq else 0
    ticks_emitted = max((r["ticks_emitted"] for r in truth if r.get("ticks_emitted") is not None), default=None)
    ticks_rx = max((t["ticks_received"] for t in ticks if t.get("ticks_received") is not None), default=None)
    # events
    denied = {}
    not_denied = 0
    brake_rejected = {}
    faults = []
    stopped_events = []
    synthetic = 0
    for e in events:
        name = e.get("event")
        if e.get("synthetic"):
            synthetic += 1          # devsim /inject or film timeline: never counted as a measurement
            if e.get("t_ns") is not None and name not in ("ma_update",):
                faults.append({"what": name + " (SYNTHETIC)", "who": e.get("who"), "t_ns": e["t_ns"],
                               "clock": "producer", "synthetic": True})
            continue
        if name == "denied":
            k2 = L.errno_name(e.get("errno"))
            denied[k2] = denied.get(k2, 0) + 1
        elif name == "not_denied":
            not_denied += 1
        elif name == "brake_cmd" and e.get("errno"):
            k2 = L.errno_name(e.get("errno"))
            brake_rejected[k2] = brake_rejected.get(k2, 0) + 1
        elif name == "stopped":
            stopped_events.append({"margin_mm": e.get("margin_mm"), "eoa_mm": e.get("eoa_mm"),
                                   "pos_true_mm": e.get("pos_true_mm"), "t_ns": e.get("t_ns")})
        if name in ("kill", "restart", "das_slow", "dmi_start", "stress_on", "stress_off", "stall",
                    "wd_trip", "overrun") or (name == "denied" and not any(f["what"] == "denied" for f in faults)):
            if e.get("t_ns") is not None:
                faults.append({"what": name, "who": e.get("who"), "t_ns": e["t_ns"],
                               "clock": "producer", "synthetic": bool(e.get("synthetic"))})
    # intervention (first cycle in an intervention mode)
    interv = None
    for c in cycles:
        if c.get("mode") in L.INTERVENTION_MODES:
            interv = {"t_ns": c.get("t_ns"), "mode": L.MODE_NAMES[int(c["mode"])], "cycle": c.get("cycle"),
                      "pos_est_mm": c.get("pos_est_mm")}
            break
    if interv and interv["t_ns"] is not None:
        faults.append({"what": "intervention " + interv["mode"], "who": "supervision", "t_ns": interv["t_ns"],
                       "clock": "producer", "synthetic": False})
    # relay markers inside this segment -> approximate producer time (next record's t_ns)
    if seg:
        lo, hi = seg[0]["line"], seg[-1]["line"]
        for m in markers:
            ln = int(m["line"])
            lab = str(m.get("label", ""))
            if lo <= ln <= hi and not lab.startswith("approach_"):
                t_m = next((r["t_ns"] for r in seg if r["line"] >= ln and r.get("t_ns") is not None), None)
                if t_m is not None:
                    faults.append({"what": lab, "who": "run.py", "t_ns": t_m,
                                   "clock": "producer (approx: first record after relay marker)",
                                   "synthetic": False})
    # full-interference window: from the LAST interference start (run.py markers, approx producer
    # time) to the end of the approach; lateness is also reported for this window alone.
    INTERF = ("display_stall", "dmi_kill", "das_misbehave", "stress_on")
    fi_starts = [f["t_ns"] for f in faults if f["who"] == "run.py" and f["what"] in INTERF]
    fi_t = max(fi_starts) if fi_starts else None
    late_fi = ([c["lateness_ns"] for c in cycles if c.get("lateness_ns") is not None
                and c.get("t_ns") is not None and c["t_ns"] >= fi_t] if fi_t is not None else [])
    full_interf = {"start_t_ns": fi_t, "n_interference_starts": len(fi_starts),
                   "intervention_after_start": (interv is not None and interv.get("t_ns") is not None
                                                and fi_t is not None and interv["t_ns"] >= fi_t)}
    # ring drops from exporter metrics (counter per exporter instance: take the last value)
    ring_drops = None
    rings_last = {}
    for m in metrics:
        if m.get("ring_drops") is not None:
            ring_drops = m["ring_drops"]
        if m.get("rings"):
            rings_last = m["rings"]
    stop = find_stop(tt)
    errs = [abs(c["pos_err_mm"]) for c in cycles if c.get("pos_err_mm") is not None]
    signed_at_max = None
    if errs:
        cm = max((c for c in cycles if c.get("pos_err_mm") is not None), key=lambda c: abs(c["pos_err_mm"]))
        signed_at_max = {"pos_err_mm": cm["pos_err_mm"], "cycle": cm.get("cycle"), "t_ns": cm.get("t_ns")}
    return {
        "t0_ns": t0,
        "n_cycles": len(cycles), "dup_cycle_records": dup_cycles,
        "lateness_ns": late, "late_ge_period": late_ge_period,
        "lateness_full_interference_ns": late_fi, "full_interference": full_interf,
        "missed_reported": missed_reported, "cycle_stream_missing": stream_missing,
        "odo_age_us": [c["odo_age_us"] for c in cycles if c.get("odo_age_us") is not None and c["odo_age_us"] >= 0],
        "tick_latency_ns": lat, "n_ticks": len(ticks), "tick_gaps_advance": gaps_adv,
        "tick_gaps_counter": (max(gap_ctr) if gap_ctr else None), "tick_stream_missing": max(0, tick_stream_missing),
        "ticks_emitted": ticks_emitted, "ticks_received": ticks_rx,
        "pos_err_abs_mm": errs, "pos_err_at_max": signed_at_max,
        "n_pos_pairs": len(errs),
        "stop": stop, "stopped_events": stopped_events, "intervention": interv,
        "denied": denied, "not_denied": not_denied, "brake_rejected": brake_rejected,
        "faults": sorted(faults, key=lambda f: f["t_ns"]),
        "ring_drops": ring_drops, "rings": rings_last, "n_truth": len(tt), "synthetic_events": synthetic,
        "cycles": cycles, "ticks": ticks, "truth": tt, "events": events,
    }


def summarise_condition(cond, segs, period_ns):
    late = [x for s in segs for x in s["lateness_ns"]]
    lat = [x for s in segs for x in s["tick_latency_ns"]]
    errs = [x for s in segs for x in s["pos_err_abs_mm"]]
    age = [x for s in segs for x in s["odo_age_us"]]

    def tot(key):
        vals = [s[key] for s in segs if s[key] is not None]
        return sum(vals) if vals else None

    def merge(key):
        out = {}
        for s in segs:
            for k, v in s[key].items():
                out[k] = out.get(k, 0) + v
        return out
    stops = []
    for i, s in enumerate(segs):
        st = dict(s["stop"]) if s["stop"] else {"stopped": False, "note": "no truth records"}
        st["approach"] = i + 1
        st["dmi_stopped_event_margin_mm"] = [e["margin_mm"] for e in s["stopped_events"]]
        stops.append(st)
    margins = [s["margin_mm"] for s in stops if s.get("stopped") and s.get("margin_mm") is not None]
    ld = dist(late)
    return {
        "condition": cond, "description": CONDITIONS.get(cond, cond),
        "approaches": len(segs),
        "approach_t0_ns": [s["t0_ns"] for s in segs],
        "n_cycles": sum(s["n_cycles"] for s in segs),
        "meets_n_1000": sum(s["n_cycles"] for s in segs) >= 1000,
        "lateness_us": {k: (v / 1000.0 if isinstance(v, (int, float)) and k != "n" else v) for k, v in ld.items()},
        "late_ge_period": sum(s["late_ge_period"] for s in segs),
        "lateness_full_interference_us": {k: (v / 1000.0 if isinstance(v, (int, float)) and k != "n" else v)
                                          for k, v in dist([x for s in segs
                                                            for x in s["lateness_full_interference_ns"]]).items()},
        "intervention_under_full_interference": sum(1 for s in segs if s["full_interference"]["intervention_after_start"]),
        "full_interference_start_rel_s": [((s["full_interference"]["start_t_ns"] - s["t0_ns"]) / 1e9)
                                          if s["full_interference"]["start_t_ns"] is not None and s["t0_ns"] is not None
                                          else None for s in segs],
        "intervention_rel_s": [((s["intervention"]["t_ns"] - s["t0_ns"]) / 1e9)
                               if s["intervention"] and s["intervention"].get("t_ns") is not None
                               and s["t0_ns"] is not None else None for s in segs],
        "missed_cycles_reported": tot("missed_reported"),
        "cycle_records_missing_from_stream": sum(s["cycle_stream_missing"] for s in segs),
        "duplicate_cycle_records": sum(s["dup_cycle_records"] for s in segs),
        "odo_age_us": dist(age),
        "tick_capture_latency_us": {k: (v / 1000.0 if isinstance(v, (int, float)) and k != "n" else v)
                                    for k, v in dist(lat).items()},
        "n_ticks": sum(s["n_ticks"] for s in segs),
        "tick_gaps": sum(s["tick_gaps_advance"] for s in segs),
        "tick_gaps_counter_last": [s["tick_gaps_counter"] for s in segs],
        "tick_records_missing_from_stream": sum(s["tick_stream_missing"] for s in segs),
        "ticks_emitted": [s["ticks_emitted"] for s in segs],
        "ticks_received": [s["ticks_received"] for s in segs],
        "position_error_mm": {"n_pairs": len(errs), "abs_p50": pctl(sorted(errs), 0.5),
                              "abs_p99": pctl(sorted(errs), 0.99), "abs_max": max(errs) if errs else None,
                              "at_max": [s["pos_err_at_max"] for s in segs]},
        "stops": stops,
        "stop_margin_m": {"min": (min(margins) / 1000.0 if margins else None),
                          "max": (max(margins) / 1000.0 if margins else None),
                          "overruns": sum(1 for s in stops if s.get("passed_eoa")),
                          "no_stop": sum(1 for s in stops if not s.get("stopped"))},
        "denied": merge("denied"), "denied_total": sum(merge("denied").values()),
        "not_denied": sum(s["not_denied"] for s in segs),
        "denied_source": [s.get("denied_source", "stream") for s in segs],
        "synthetic_events_excluded": sum(s["synthetic_events"] for s in segs),
        "brake_commands_rejected": merge("brake_rejected"),
        "ring_drops": tot("ring_drops"),
        "ring_drops_note": ("from exporter metrics (last value per exporter instance, summed over approaches)"
                            if any(s["ring_drops"] is not None for s in segs) else
                            "NOT REPORTED: no exporter metrics records in this stream"),
        "faults": [[{"what": f["what"], "who": f["who"], "t_rel_s": (f["t_ns"] - s["t0_ns"]) / 1e9
                     if s["t0_ns"] is not None else None, "clock": f["clock"], "synthetic": f["synthetic"]}
                    for f in s["faults"]] for s in segs],
    }


# ---- comparison -------------------------------------------------------------------
LOWER_BETTER = [
    ("lateness p50 (us)", lambda c: c["lateness_us"]["p50"]),
    ("lateness p95 (us)", lambda c: c["lateness_us"]["p95"]),
    ("lateness p99 (us)", lambda c: c["lateness_us"]["p99"]),
    ("lateness max (us)", lambda c: c["lateness_us"]["max"]),
    ("missed cycles (producer counter)", lambda c: c["missed_cycles_reported"]),
    ("cycles late >= 1 period", lambda c: c["late_ge_period"]),
    ("tick capture latency p50 (us)", lambda c: c["tick_capture_latency_us"]["p50"]),
    ("tick capture latency p99 (us)", lambda c: c["tick_capture_latency_us"]["p99"]),
    ("tick capture latency max (us)", lambda c: c["tick_capture_latency_us"]["max"]),
    ("tick gaps", lambda c: c["tick_gaps"]),
    ("max |position error| (mm)", lambda c: c["position_error_mm"]["abs_max"]),
    ("signal overruns (approaches)", lambda c: c["stop_margin_m"]["overruns"]),
    ("ring drops", lambda c: c["ring_drops"]),
]


def compare(a, b):
    rows = []
    for name, f in LOWER_BETTER:
        va, vb = f(a), f(b)
        if va is None or vb is None:
            verdict = "n/a (not measured in both)"
        elif vb < va:
            verdict = "B better"
        elif vb == va:
            verdict = "equal"
        else:
            verdict = "B NOT better"
        rows.append({"metric": name, "A": va, "B": vb, "verdict": verdict})
    ma, mb = a["stop_margin_m"]["min"], b["stop_margin_m"]["min"]
    if ma is None or mb is None:
        v = "n/a (not measured in both)"
    elif mb > ma:
        v = "B stopped further from the signal (worst approach)"
    elif mb == ma:
        v = "equal"
    else:
        v = "B NOT better (stopped closer to / further past the signal, worst approach)"
    rows.append({"metric": "worst stop margin (m, + = before signal)", "A": ma, "B": mb, "verdict": v})
    return rows


# ---- outputs --------------------------------------------------------------------------
def write_csvs(out_dir, cond, segs):
    d = os.path.join(out_dir, "csv")
    os.makedirs(d, exist_ok=True)
    specs = {
        "cycles": ("cycles", ["cycle", "t_ns", "lateness_ns", "pos_est_mm", "pos_true_interp_mm", "pos_err_mm",
                              "speed_est_mm_s", "mode", "brake_level", "reason", "odo_age_us", "missed_cycles",
                              "src", "line"]),
        "ticks": ("ticks", ["tick_seq", "t_capture_ns", "t_emit_ns", "latency_ns", "advance", "tick_gaps",
                            "dups", "pos_mm", "ticks_received", "line"]),
        "truth": ("truth", ["sim_ms", "t_ns", "pos_true_mm", "speed_true_mm_s", "brake_applied", "traction_cut",
                            "notch", "ticks_emitted", "eoa_mm", "line"]),
        "events": ("events", ["t_ns", "event", "who", "errno", "pid", "synthetic", "margin_mm", "line"]),
    }
    paths = []
    for name, (key, cols) in specs.items():
        p = os.path.join(d, "%s_%s.csv" % (cond, name))
        with open(p, "w", newline="") as f:
            w = csv.writer(f)
            w.writerow(["approach"] + cols)
            for i, s in enumerate(segs):
                for r in s[key]:
                    w.writerow([i + 1] + [("" if r.get(c) is None else r.get(c)) for c in cols])
        paths.append(os.path.relpath(p, out_dir))
    return paths


def fmt(v, nd=1):
    if v is None:
        return "n/a"
    if isinstance(v, float):
        return ("%." + str(nd) + "f") % v
    return str(v)


def write_md(path, res):
    lines = []
    banner = res["label"]
    lines.append("# LAST SIGNAL bench results - run `%s`" % res["run_id"])
    lines.append("")
    lines.append("**%s**" % banner)
    lines.append("")
    lines.append("- **Where this ran:** %s" % res["where_ran"])
    lines.append("- **Clock:** %s" % res["clock"])
    lines.append("- **Mode:** %s" % res["mode"])
    lines.append("- **Seed:** %s  |  **Load:** %s" % (res.get("seed", "n/a"), res.get("load", "n/a")))
    lines.append("- **Generated:** %s by host/bench/stats.py (percentiles are nearest-rank)" % res["generated_utc"])
    lines.append("")
    lines.append("## Conditions")
    for c, s in res["conditions"].items():
        lines.append("- **%s** - %s: %d approaches, N = %d supervision cycles%s" %
                     (c, s["description"], s["approaches"], s["n_cycles"],
                      "" if s["meets_n_1000"] else "  **(below the N >= 1000 requirement)**"))
    for note in res.get("asymmetries", []):
        lines.append("- Note: %s" % note)
    lines.append("")
    conds = list(res["conditions"].keys())
    lines.append("## Results")
    lines.append("")
    lines.append("| Metric | unit | " + " | ".join(conds) + " |")
    lines.append("|---|---|" + "---|" * len(conds))

    def row(name, unit, f, nd=1):
        lines.append("| %s | %s | %s |" % (name, unit, " | ".join(fmt(f(res["conditions"][c]), nd) for c in conds)))
    row("N supervision cycles", "count", lambda s: s["n_cycles"])
    row("cycle lateness p50", "us", lambda s: s["lateness_us"]["p50"])
    row("cycle lateness p95", "us", lambda s: s["lateness_us"]["p95"])
    row("cycle lateness p99", "us", lambda s: s["lateness_us"]["p99"])
    row("cycle lateness max", "us", lambda s: s["lateness_us"]["max"])
    row("cycles under full interference (after last interference start)", "count",
        lambda s: s["lateness_full_interference_us"]["n"])
    row("cycle lateness p99 under full interference", "us", lambda s: s["lateness_full_interference_us"]["p99"])
    row("cycle lateness max under full interference", "us", lambda s: s["lateness_full_interference_us"]["max"])
    row("approaches whose intervention began under full interference", "count",
        lambda s: s["intervention_under_full_interference"])
    row("missed cycles (producer counter)", "count", lambda s: s["missed_cycles_reported"])
    row("cycles late >= 1 period (50 ms)", "count", lambda s: s["late_ge_period"])
    row("cycle records missing from stream", "count", lambda s: s["cycle_records_missing_from_stream"])
    row("odometry age at cycle start p99", "us", lambda s: s["odo_age_us"]["p99"])
    row("tick capture latency p50", "us", lambda s: s["tick_capture_latency_us"]["p50"])
    row("tick capture latency p99", "us", lambda s: s["tick_capture_latency_us"]["p99"])
    row("tick capture latency max", "us", lambda s: s["tick_capture_latency_us"]["max"])
    row("tick latency samples", "count", lambda s: s["tick_capture_latency_us"]["n"])
    row("tick gaps (sequence advance > 1)", "count", lambda s: s["tick_gaps"])
    row("tick records missing from stream", "count", lambda s: s["tick_records_missing_from_stream"])
    row("max abs position error (est - truth, same t)", "mm", lambda s: s["position_error_mm"]["abs_max"])
    row("p99 abs position error", "mm", lambda s: s["position_error_mm"]["abs_p99"])
    row("position pairs", "count", lambda s: s["position_error_mm"]["n_pairs"])
    row("worst stop margin (+ before signal, - overrun)", "m", lambda s: s["stop_margin_m"]["min"], 2)
    row("approaches that passed EoA", "count", lambda s: s["stop_margin_m"]["overruns"])
    row("approaches with no standstill", "count", lambda s: s["stop_margin_m"]["no_stop"])
    row("unauthorised attempts denied", "count", lambda s: s["denied_total"])
    row("unauthorised attempts NOT denied", "count", lambda s: s["not_denied"])
    row("ring drops", "records", lambda s: s["ring_drops"])
    lines.append("")
    lines.append("## Stop position per approach (m; + = stopped before the signal / EoA, - = overrun)")
    lines.append("")
    for c in conds:
        st = res["conditions"][c]["stops"]
        parts = []
        for s in st:
            if s.get("stopped"):
                parts.append("#%d %s m" % (s["approach"], fmt(s["margin_mm"] / 1000.0 if s.get("margin_mm") is not None else None, 2)))
            else:
                parts.append("#%d no standstill (%s)" % (s["approach"], "passed EoA" if s.get("passed_eoa") else "before EoA"))
        lines.append("- **%s**: %s" % (c, "; ".join(parts) if parts else "no approaches"))
    lines.append("")
    lines.append("## Denied attempts by errno")
    lines.append("")
    for c in conds:
        s = res["conditions"][c]
        lines.append("- **%s**: denied %s; not denied %d; brake commands rejected %s; counted from: %s" %
                     (c, json.dumps(s["denied"]) if s["denied"] else "none", s["not_denied"],
                      json.dumps(s["brake_commands_rejected"]) if s["brake_commands_rejected"] else "none",
                      "; ".join(sorted(set(s.get("denied_source", []))))))
    lines.append("")
    if res.get("comparison"):
        lines.append("## B vs A")
        lines.append("")
        lines.append("| Metric | A | B | verdict |")
        lines.append("|---|---|---|---|")
        for r in res["comparison"]:
            lines.append("| %s | %s | %s | %s |" % (r["metric"], fmt(r["A"]), fmt(r["B"]), r["verdict"]))
        worse = [r["metric"] for r in res["comparison"] if "NOT better" in r["verdict"]]
        eq = [r["metric"] for r in res["comparison"] if r["verdict"] == "equal"]
        lines.append("")
        if worse:
            lines.append("**B is NOT better than A in:** " + "; ".join(worse) + ".")
        else:
            lines.append("B is not worse than A in any compared metric.")
        if eq:
            lines.append("")
            lines.append("Equal in: " + "; ".join(eq) + ".")
        lines.append("")
    lines.append("## Definitions")
    lines.append("")
    lines.append("- Lateness = cycle start minus its scheduled CLOCK_MONOTONIC time (producer-measured, LS_TR_CYCLE a[0]).")
    lines.append("- Missed cycles = the producer's own overrun counter (LS_TR_CYCLE rsvd); records missing from the stream are counted separately (overrun or transport loss).")
    lines.append("- Tick capture latency = odo capture time minus plant emit time, both on the target clock (LS_TR_TICK t_ns - a[0]); ticks with unknown emit time are excluded.")
    lines.append("- Position error = estimated front (cycle record) minus true front linearly interpolated from plant truth records at the same target timestamp (pairs bracketed by > 25 ms are dropped).")
    lines.append("- Stop margin = plant EoA (truth rsvd) minus true front at the first standstill that lasts to the end of the approach.")
    lines.append("- The plant is SIMULATED (hardware-in-the-loop test bench); positions and stops are simulation ground truth.")
    lines.append("")
    lines.append("Inputs (sha256):")
    for k, v in res["inputs"].items():
        lines.append("- `%s` %s" % (k, v))
    lines.append("")
    with open(path, "w") as f:
        f.write("\n".join(lines))


def where_ran(manifest, dev):
    if dev:
        return "HOST Linux devsim (DEV ONLY - not QNX evidence; timing is host wall-clock/simulated and meaningless for QNX)"
    if not manifest:
        return "UNKNOWN (no run.json manifest - treat as unlabelled, not evidence)"
    tgt = manifest.get("target", {})
    host = manifest.get("host", {})
    return "%s | target: %s | host: %s" % (manifest.get("platform_label", "QNX 8.0 on QEMU/KVM"),
                                          (tgt.get("uname") or "?").strip(), host.get("label", "?"))


def build(inputs, out_dir, manifest, dev=False, replay=False, period_ns=L.LS_CYCLE_NS):
    """inputs: {cond: (raw_path, markers_path_or_None)}"""
    if dev and inside(out_dir, EVIDENCE):
        raise Refused("refusing: --dev output must not be written under %s" % EVIDENCE)
    conds = {}
    segs_by = {}
    sources_all = set()
    bad_total = 0
    hashes = {}
    for cond in sorted(inputs):
        raw, mk = inputs[cond]
        recs, bad, sources = L.load(raw)
        bad_total += bad
        sources_all |= sources
        if L.is_dev(sources) and not dev:
            raise Refused("refusing: %s contains source=devsim records (DEV ONLY - never evidence). "
                          "Use --dev with an --out outside evidence/." % raw)
        if dev and not L.is_dev(sources):
            raise Refused("refusing: --dev was given but %s is not a devsim stream (sources=%s)" % (raw, sorted(sources)))
        markers = load_markers(mk)
        segs, how = segment(recs, markers)
        segs_a = [analyse_segment(s, markers, period_ns) for s in segs]
        segs_a = [s for s in segs_a if s["n_cycles"] or s["n_truth"]]
        if not dev:
            for k, sg in enumerate(segs_a):
                ingest_das_logs(sg, os.path.join(os.path.dirname(raw), "target-logs", "approach%d" % (k + 1)))
        segs_by[cond] = segs_a
        c = summarise_condition(cond, segs_a, period_ns)
        c["segmentation"] = how
        c["sources"] = sorted(sources)
        c["bad_lines"] = bad
        c["csv"] = write_csvs(out_dir, cond, segs_a)
        conds[cond] = c
        hashes[os.path.relpath(raw, out_dir) if inside(raw, out_dir) else raw] = sha256_file(raw)
    if len(sources_all) > 1:
        raise Refused("refusing: mixed sources %s across conditions" % sorted(sources_all))
    res = {
        "schema": RESULTS_SCHEMA,
        "run_id": (manifest or {}).get("run_id", "dev-" + datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ")),
        "label": ("DEV ONLY - host devsim stream, NOT QNX evidence" if dev else
                  ("REPLAY - recomputed from committed raw data" if replay else
                   "QNX target run - raw data in this directory")),
        "mode": "REPLAY (recomputed from raw.ndjson)" if replay else ("DEV" if dev else "LIVE RUN"),
        "where_ran": where_ran(manifest, dev),
        "clock": ("devsim simulated time (ns since start); host Linux" if dev else
                  "target CLOCK_MONOTONIC ns (ls_now_ns) for every timing; host clocks never subtracted from target clocks"),
        "seed": (manifest or {}).get("seed"),
        "load": (manifest or {}).get("load"),
        "asymmetries": (manifest or {}).get("asymmetries", []),
        "sources": sorted(sources_all),
        "bad_lines": bad_total,
        "generated_utc": datetime.now(timezone.utc).isoformat(timespec="seconds"),
        "conditions": conds,
        "comparison": compare(conds["A"], conds["B"]) if "A" in conds and "B" in conds else [],
        "inputs": hashes,
    }
    os.makedirs(out_dir, exist_ok=True)
    with open(os.path.join(out_dir, "results.json"), "w") as f:
        json.dump(res, f, indent=1, sort_keys=False, default=str)
    write_md(os.path.join(out_dir, "results.md"), res)
    return res, segs_by


DAS_LOG_RE = re.compile(r"das: event (denied|not_denied|misbehave_error) (\{.*\})\s*$")


def ingest_das_logs(seg, logdir):
    """Fallback for runs recorded before the exporter drained the das event boards
    (slice1/slice3): count das's own stdout lines 'das: event denied|not_denied {...}'
    from the fetched target logs. Used only when the stream carried no such events."""
    if seg["denied"] or seg["not_denied"] or not os.path.isdir(logdir):
        seg["denied_source"] = "stream (exporter event boards)" if (seg["denied"] or seg["not_denied"]) else "none"
        return
    n = 0
    for fn in sorted(os.listdir(logdir)):
        if not fn.endswith(".log"):
            continue
        with open(os.path.join(logdir, fn), errors="replace") as f:
            for line in f:
                m = DAS_LOG_RE.search(line)
                if not m:
                    continue
                try:
                    d = json.loads(m.group(2))
                except ValueError:
                    continue
                n += 1
                if m.group(1) == "denied":
                    k2 = L.errno_name(d.get("errno"))
                    seg["denied"][k2] = seg["denied"].get(k2, 0) + 1
                elif m.group(1) == "not_denied":
                    seg["not_denied"] += 1
    seg["denied_source"] = ("target logs (das stdout, %s) - stream had no das events" % os.path.relpath(logdir)
                            if n else "none")


def discover(run_dir):
    inputs = {}
    for cond in ("A", "B", "C"):
        raw = os.path.join(run_dir, cond, "raw.ndjson")
        if os.path.exists(raw):
            mk = os.path.join(run_dir, cond, "markers.ndjson")
            inputs[cond] = (raw, mk if os.path.exists(mk) else None)
    return inputs


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("run_dir", nargs="?")
    ap.add_argument("--out")
    ap.add_argument("--raw", action="append", default=[], help="COND=path.ndjson (with --dev or explicit runs)")
    ap.add_argument("--dev", action="store_true", help="accept a devsim stream (DEV ONLY, output outside evidence/)")
    ap.add_argument("--replay", action="store_true", help="label outputs REPLAY (recomputed from committed raw)")
    a = ap.parse_args(argv)
    manifest = None
    if a.run_dir:
        inputs = discover(a.run_dir)
        mpath = os.path.join(a.run_dir, "run.json")
        if os.path.exists(mpath):
            with open(mpath) as f:
                manifest = json.load(f)
        out = a.out or a.run_dir
    else:
        inputs = {}
        out = a.out
    for spec in a.raw:
        cond, _, p = spec.partition("=")
        mk = os.path.join(os.path.dirname(p), "markers.ndjson")
        inputs[cond.upper()] = (p, mk if os.path.exists(mk) else None)
    if not inputs or not out:
        ap.error("need RUN_DIR or --raw COND=path with --out")
    try:
        res, _ = build(inputs, out, manifest, dev=a.dev, replay=a.replay)
    except Refused as e:
        print(str(e), file=sys.stderr)
        return 3
    print(res["label"])
    print("where: " + res["where_ran"])
    for c, s in res["conditions"].items():
        print("%s: N=%d cycles, lateness p99=%s us max=%s us, missed=%s, tick p99=%s us, |pos err| max=%s mm, "
              "worst stop margin=%s m, denied=%d, ring drops=%s" %
              (c, s["n_cycles"], fmt(s["lateness_us"]["p99"]), fmt(s["lateness_us"]["max"]),
               fmt(s["missed_cycles_reported"]), fmt(s["tick_capture_latency_us"]["p99"]),
               fmt(s["position_error_mm"]["abs_max"]), fmt(s["stop_margin_m"]["min"], 2),
               s["denied_total"], fmt(s["ring_drops"])))
    worse = [r["metric"] for r in res["comparison"] if "NOT better" in r["verdict"]]
    if worse:
        print("B is NOT better than A in: " + "; ".join(worse))
    print("wrote %s/results.{json,md} and csv/" % out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
