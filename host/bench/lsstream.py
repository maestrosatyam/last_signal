"""LAST SIGNAL bench - NDJSON stream parsing and normalisation (Python 3.8+, stdlib only).

One parser for every shape the target / devsim can emit (docs/STREAM.md and
target/common/ls_proto.h), so stats never depend on which encoder produced a
line:

  * raw exporter records   {"type":"trace","kind":"cycle|tick|truth|event","a":[..],"b":[..],"rsvd":..}
  * decoded bench records  {"type":"cycle",...} {"type":"tick",...} {"type":"truth",...}
  * display stream records {"type":"status"|"event"|"metrics"|"track"|"hello"|"advice"}

Every normalised record is a dict with at least
  kind   : cycle | tick | truth | event | metrics | status | track | hello | other
  t_ns   : producer clock (target CLOCK_MONOTONIC on QNX; simulated ns on devsim) or None
  source : the record's "source" label ("qnx-qemu", "qnx-pi5", "devsim", ...) or None
  line   : 0-based line index in the raw file (for marker correlation)

Clock rule (SPEC section 2): t_ns values are only ever compared with other
t_ns values from the same producer machine. Host wall-clock never enters here.
"""
import json

# ---- constants mirrored from target/common/ls_proto.h (checked by tests) -----
LS_CYCLE_NS = 50000000
TR_KINDS = {1: "cycle", 2: "tick", 3: "truth", 4: "event"}
SRC_NAMES = {1: "enforcer", 2: "seqloop", 3: "odo", 4: "brake", 5: "vitalwd", 6: "plant",
             10: "das", 11: "lsrun", 12: "dmi"}
MODE_NAMES = ["STANDSTILL", "FS", "IND", "OVS", "WRN", "INT_SB", "INT_EB", "TRIP"]
INTERVENTION_MODES = {5, 6, 7}
# vital-path event codes (LS_EV_*), src 1..6
VITAL_EV = {1: "start", 2: "mode", 3: "brake_cmd", 4: "wd_trip", 5: "ack", 6: "ma",
            7: "io_error", 8: "tick_gap", 9: "overrun", 10: "das_slow"}
# platform event codes (docs/STREAM.md "trace" section), src 10 das, 11 lsrun, 12 dmi
PLAT_EV = {1: "denied", 2: "kill", 3: "restart", 4: "das_slow", 5: "dmi_start"}
# errno values that are identical on QNX 8.0 and Linux for the cases we name
ERRNO_NAMES = {0: "OK(not denied)", 1: "EPERM", 2: "ENOENT", 13: "EACCES"}

DEV_SOURCES = {"devsim"}



def errno_name(e):
    if e is None:
        return "?"
    return ERRNO_NAMES.get(int(e), "errno %d" % int(e))


def _num(x):
    if isinstance(x, bool):
        return int(x)
    if isinstance(x, (int, float)):
        return x
    if isinstance(x, str):
        try:
            return int(x)
        except ValueError:
            try:
                return float(x)
            except ValueError:
                return None
    return None


def _pick(d, *names):
    for n in names:
        if n in d and d[n] is not None:
            return d[n]
    return None


def _arr(r, key, n):
    v = r.get(key)
    if not isinstance(v, list):
        v = []
    v = [_num(x) for x in v] + [None] * n
    return v[:n]


def parse_line(text):
    """Parse one NDJSON line (or an SSE 'data: ' line). Returns dict or None."""
    s = text.strip()
    if not s or s.startswith(":"):
        return None
    if s.startswith("data:"):
        s = s[5:].strip()
    if not s.startswith("{"):
        return None
    try:
        return json.loads(s)
    except ValueError:
        return None


def normalise(r, line=None):
    """Map one raw JSON object to a normalised record (see module doc)."""
    typ = str(r.get("type", "")).lower()
    out = {"source": r.get("source"), "line": line, "raw_type": typ}
    t = _num(r.get("t_ns"))
    out["t_ns"] = t
    if typ == "trace":
        kind = str(r.get("kind") or TR_KINDS.get(_num(r.get("kind_id")), "")).lower()
        a = _arr(r, "a", 3)
        b = _arr(r, "b", 4)
        rsvd = _num(r.get("rsvd"))
        src = _num(r.get("src"))
        seq = _num(r.get("seq"))
        out.update(src=src, seq=seq, ring=r.get("ring"))
        if kind == "cycle":
            bl = int(b[2] or 0)
            out.update(kind="cycle", cycle=seq, lateness_ns=a[0], pos_est_mm=a[1], t_end_ns=a[2],
                       speed_est_mm_s=b[0], mode=b[1], brake_level=bl & 0xFF,
                       reason=(bl >> 8) & 0xFF, traction_cut=(bl >> 16) & 0xFF,
                       odo_age_us=b[3], missed_cycles=rsvd)
        elif kind == "tick":
            out.update(kind="tick", tick_seq=seq, t_capture_ns=t, t_emit_ns=a[0], pos_mm=a[1],
                       ticks_received=a[2], speed_mm_s=b[0], advance=b[1], tick_gaps=b[2], dups=b[3])
        elif kind == "truth":
            w = int(b[3] or 0)
            out.update(kind="truth", sim_ms=seq, pos_true_mm=a[0], ticks_emitted=a[1], energy_j=a[2],
                       speed_true_mm_s=b[0], accel_mm_s2=b[1], brake_decel_mm_s2=b[2],
                       notch=w & 0xFF, brake_applied=(w >> 8) & 0xFF, traction_cut=(w >> 16) & 0xFF,
                       eoa_mm=rsvd)
        elif kind == "event":
            code = a[0]
            if src is not None and src >= 10:
                name = PLAT_EV.get(code, "plat_%s" % code)
                out.update(kind="event", event=name, pid=a[1], errno=a[2], arg=a[2], restarts=b[0],
                           who=SRC_NAMES.get(src, str(src)))
                if name == "denied" and a[2] == 0:
                    out["event"] = "not_denied"
            else:
                name = VITAL_EV.get(code, "vital_%s" % code)
                out.update(kind="event", event=name, a1=a[1], a2=a[2], b0=b[0], b1=b[1],
                           who=SRC_NAMES.get(src, str(src)))
                if name == "brake_cmd":
                    out["errno"] = a[2]
        else:
            out["kind"] = "other"
        return out
    if typ == "cycle":
        out.update(kind="cycle", src=_num(r.get("src")),
                   cycle=_num(_pick(r, "cycle", "seq")), lateness_ns=_num(r.get("lateness_ns")),
                   pos_est_mm=_num(_pick(r, "pos_est_mm", "pos_mm")), t_end_ns=_num(r.get("t_end_ns")),
                   speed_est_mm_s=_num(_pick(r, "speed_est_mm_s", "speed_mm_s")), mode=_num(r.get("mode")),
                   brake_level=_num(r.get("brake_level")), reason=_num(r.get("reason")),
                   odo_age_us=_num(r.get("odo_age_us")), missed_cycles=_num(r.get("missed_cycles")))
        if out["lateness_ns"] is None and r.get("lateness_us") is not None:
            out["lateness_ns"] = _num(r["lateness_us"]) * 1000
        return out
    if typ == "tick":
        tc = _num(_pick(r, "t_capture_ns", "t_ns"))
        out.update(kind="tick", src=_num(r.get("src")), tick_seq=_num(_pick(r, "seq", "tick_seq")),
                   t_capture_ns=tc, t_emit_ns=_num(r.get("t_emit_ns")), pos_mm=_num(r.get("pos_mm")),
                   ticks_received=_num(_pick(r, "received", "ticks_received", "ticks")),
                   advance=_num(_pick(r, "advance", "seq_advance")),
                   tick_gaps=_num(r.get("tick_gaps")), dups=_num(r.get("dups")))
        lr = _num(r.get("latency_ns"))
        if lr is not None and lr >= 0:          # -1 = unknown (STREAM.md)
            out["latency_ns_reported"] = lr
        return out
    if typ in ("truth", "plant"):
        out.update(kind="truth", sim_ms=_num(r.get("sim_ms")), pos_true_mm=_num(_pick(r, "pos_true_mm", "pos_mm")),
                   speed_true_mm_s=_num(_pick(r, "speed_true_mm_s", "speed_mm_s")),
                   brake_applied=_num(r.get("brake_applied")), traction_cut=_num(r.get("traction_cut")),
                   ticks_emitted=_num(r.get("ticks_emitted")), eoa_mm=_num(r.get("eoa_mm")),
                   notch=_num(r.get("notch")), scenario=r.get("scenario"), seed=r.get("seed"),
                   spad_signal_id=_num(r.get("spad_signal_id")))
        return out
    if typ == "status":
        out.update(kind="status", cycle=_num(r.get("cycle")), t_cycle_ns=_num(r.get("t_cycle_ns")),
                   pos_mm=_num(r.get("pos_mm")), mode=_num(r.get("mode")), eoa_mm=_num(r.get("eoa_mm")),
                   missed_cycles=_num(r.get("missed_cycles")), tick_gaps=_num(r.get("tick_gaps")),
                   brake_level=_num(r.get("brake_level")), boot_nonce=r.get("boot_nonce"))
        return out
    if typ == "event":
        d = r.get("detail") if isinstance(r.get("detail"), dict) else {}
        kind = str(r.get("kind", "")).lower()
        out.update(kind="event", event=kind, synthetic=bool(r.get("synthetic")), detail=d,
                   errno=_num(d.get("errno")), who=d.get("who") or d.get("proc"), pid=_num(d.get("pid")))
        if "code" in d and "a2" in d:            # vital LS_TR_EVENT decoded by the exporter
            src = _num(d.get("src"))
            out["who"] = SRC_NAMES.get(src, str(src))
            out["a1"], out["a2"] = _num(d.get("a1")), _num(d.get("a2"))
            if kind == "brake_cmd":
                out["errno"] = out["a2"]
        if kind == "stopped":
            out["margin_mm"] = _num(d.get("margin_mm"))
            out["eoa_mm"] = _num(d.get("eoa_mm"))
            out["pos_true_mm"] = _num(d.get("pos_true_mm"))
        return out
    if typ == "metrics":
        rings = r.get("rings") if isinstance(r.get("rings"), dict) else {}
        out.update(kind="metrics", ring_drops=_num(r.get("ring_drops")), rings=rings,
                   ticks_emitted=_num(r.get("ticks_emitted")), ticks_counted=_num(r.get("ticks_counted")),
                   denied=_num(r.get("denied")), cycles=_num(r.get("cycles")),
                   sse_dropped=_num(r.get("sse_dropped")))
        return out
    if typ in ("track", "hello", "run", "header", "meta"):
        out["kind"] = "track" if typ == "track" else "hello"
        out["body"] = r
        return out
    out["kind"] = "other"
    return out


def read_ndjson(path):
    """Yield (line_index, raw_dict) for every parseable line; counts bad lines."""
    bad = 0
    recs = []
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        for i, ln in enumerate(f):
            s = ln.strip()
            if not s:
                continue
            r = parse_line(s)  # Python ints are unbounded: 64-bit nonces stay exact
            if r is None:
                bad += 1
                continue
            recs.append((i, r))
    return recs, bad


def load(path):
    """Return (normalised_records, bad_line_count, sources_set)."""
    recs, bad = read_ndjson(path)
    out = []
    sources = set()
    for i, r in recs:
        n = normalise(r, i)
        if n.get("source"):
            sources.add(str(n["source"]))
        out.append(n)
    return out, bad, sources


def is_dev(sources):
    return bool(set(s.lower() for s in sources) & DEV_SOURCES)
