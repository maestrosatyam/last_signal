#!/usr/bin/env python3
"""LAST SIGNAL bench - hand-written SVG charts (Python 3.8+, stdlib only; no matplotlib).

  charts.py RESULTS_DIR [--out DIR] [--approach N]
      reads RESULTS_DIR/results.json and RESULTS_DIR/csv/<cond>_{cycles,truth}.csv
      writes OUT/lateness_ccdf.svg, OUT/position_error.svg, OUT/stop_position.svg

Style matches the product (host/web/css/app.css): dark cab surface, high-contrast
ink, categorical colours validated for colour-vision deficiency on the dark
surface (dataviz validate_palette.js, all-pairs: PASS), plus a second encoding
(line dash + direct labels) so identity never depends on colour alone.
Every chart carries the run label (LIVE RUN / REPLAY / DEV ONLY) and where it ran.
"""
import argparse
import csv
import json
import math
import os
import sys
from xml.sax.saxutils import escape

W, H = 1200, 675
BG, PANEL, GRID, AXIS = "#0a0d12", "#0f141a", "#1c252f", "#29343f"
INK, INK2, INK3 = "#eef3f7", "#b4c0cb", "#8795a3"
SIGNAL_RED = "#ff7b7b"
BADGE = {"DEV": "#ff86dc", "REPLAY": "#c9adff", "LIVE": "#43e3b4"}
COND_STYLE = {  # fixed order, never cycled
    "A": {"color": "#c87800", "dash": "10 6", "name": "A  sequential baseline (seqloop)"},
    "B": {"color": "#3a8ed3", "dash": "", "name": "B  isolated processes"},
    "C": {"color": "#00967a", "dash": "2 5", "name": "C  isolated, no interference"},
}
FONT = 'system-ui, -apple-system, "Segoe UI", Roboto, "Noto Sans", Arial, sans-serif'
MONO = 'ui-monospace, "JetBrains Mono", Menlo, Consolas, "Liberation Mono", monospace'


# ---- svg helpers --------------------------------------------------------------
def t(x, y, s, size=14, fill=INK2, anchor="start", weight=400, family=FONT, extra=""):
    return ('<text x="%.1f" y="%.1f" font-size="%d" fill="%s" text-anchor="%s" font-weight="%d" '
            'font-family=\'%s\' %s>%s</text>' % (x, y, size, fill, anchor, weight, family, extra, escape(str(s))))


def line(x1, y1, x2, y2, stroke=GRID, w=1, dash="", extra=""):
    d = ' stroke-dasharray="%s"' % dash if dash else ""
    return '<line x1="%.1f" y1="%.1f" x2="%.1f" y2="%.1f" stroke="%s" stroke-width="%s"%s %s/>' % (
        x1, y1, x2, y2, stroke, w, d, extra)


def path(pts, stroke, w=2, dash="", fill="none"):
    if not pts:
        return ""
    d = "M" + " L".join("%.1f,%.1f" % p for p in pts)
    da = ' stroke-dasharray="%s"' % dash if dash else ""
    return ('<path d="%s" fill="%s" stroke="%s" stroke-width="%s"%s stroke-linejoin="round" '
            'stroke-linecap="round"/>' % (d, fill, stroke, w, da))


def nice_ticks(lo, hi, n=6):
    if hi <= lo:
        hi = lo + 1
    span = hi - lo
    step = 10 ** math.floor(math.log10(span / n))
    for m in (1, 2, 2.5, 5, 10):
        if span / (step * m) <= n:
            step *= m
            break
    start = math.floor(lo / step) * step
    out = []
    v = start
    while v <= hi + step * 1e-9:
        if v >= lo - step * 1e-9:
            out.append(round(v, 10))
        v += step
    return out


def fmtnum(v):
    if v is None:
        return "n/a"
    if abs(v) >= 100 or v == int(v):
        return "%d" % round(v)
    if abs(v) >= 10:
        return "%.1f" % v
    return "%.2f" % v


def mode_of(res):
    lab = res.get("label", "")
    if lab.startswith("DEV"):
        return "DEV", "DEV ONLY - host devsim, NOT QNX evidence"
    if lab.startswith("REPLAY"):
        return "REPLAY", "REPLAY - recomputed from recorded raw data"
    return "LIVE", "Measured run"


def frame(res, title, subtitle):
    kind, badge = mode_of(res)
    out = ['<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" viewBox="0 0 %d %d" role="img" '
           'aria-label="%s">' % (W, H, W, H, escape(title)),
           '<title>%s</title>' % escape(title),
           '<rect width="%d" height="%d" fill="%s"/>' % (W, H, BG),
           t(48, 56, title, 26, INK, weight=650),
           t(48, 84, subtitle, 15, INK2)]
    bw = 14 + 7.6 * len(badge)
    out.append('<rect x="%.1f" y="34" width="%.1f" height="30" rx="15" fill="none" stroke="%s" stroke-width="1.5"/>'
               % (W - 48 - bw, bw, BADGE[kind]))
    out.append(t(W - 48 - bw / 2, 54, badge, 13, BADGE[kind], "middle", 600))
    foot = "Run %s  |  %s" % (res.get("run_id", "?"), res.get("where_ran", ""))
    if len(foot) > 165:
        foot = foot[:162] + "..."
    out.append(t(48, H - 34, foot, 12, INK3, family=MONO))
    out.append(t(48, H - 16, "Clock: " + res.get("clock", "?") + "  |  LAST SIGNAL test bench - plant is SIMULATED",
                 12, INK3, family=MONO))
    return out


def close(res, o):
    """Watermark on top of everything for DEV output, then close the document."""
    if mode_of(res)[0] == "DEV":
        o.append('<text x="%d" y="%d" font-size="120" fill="%s" fill-opacity="0.10" text-anchor="middle" '
                 'font-weight="800" font-family=\'%s\' transform="rotate(-18 %d %d)" '
                 'pointer-events="none">DEV ONLY</text>' % (W / 2, H / 2 + 40, BADGE["DEV"], FONT, W / 2, H / 2))
    o.append("</svg>")
    return "\n".join(o)


def read_csv(path):
    if not os.path.exists(path):
        return []
    with open(path, newline="") as f:
        return list(csv.DictReader(f))


def fnum(s):
    try:
        return float(s)
    except (TypeError, ValueError):
        return None


# ---- chart 1: lateness exceedance (CCDF, log y) ----------------------------------
def chart_lateness(res, rdir):
    conds = [c for c in ("A", "B", "C") if c in res["conditions"]]
    series = {}
    for c in conds:
        rows = read_csv(os.path.join(rdir, "csv", "%s_cycles.csv" % c))
        v = sorted(fnum(r["lateness_ns"]) / 1e6 for r in rows if fnum(r.get("lateness_ns")) is not None)
        series[c] = v
    allv = [x for v in series.values() for x in v]
    nmax = max((len(v) for v in series.values()), default=1)
    # log x so a 0.05 ms isolated tail and a 400 ms sequential tail are both readable;
    # values at or below the 10 us floor (incl. 0 and negatives) are drawn at the floor and said so.
    FLOOR = 0.01
    lx0 = math.log10(FLOOR)
    lx1 = max(math.log10(max(allv)) if allv and max(allv) > FLOOR else 0.0, math.log10(60.0)) + 0.15
    L_, R_, T_, B_ = 110, W - 330, 120, H - 110
    ymin_exp = -math.ceil(math.log10(max(nmax, 10)))

    def X(v):
        lv = math.log10(max(v, FLOOR))
        return L_ + (lv - lx0) / (lx1 - lx0) * (R_ - L_)

    def Y(p):
        p = max(p, 10 ** ymin_exp)
        return T_ + (0 - math.log10(p)) / (0 - ymin_exp) * (B_ - T_)
    o = frame(res, "Supervision cycle lateness - how often is a cycle later than x?",
              "Exceedance (1 - CDF) of cycle start vs its CLOCK_MONOTONIC schedule; log scale; 50 ms cycle")
    o.append('<rect x="%d" y="%d" width="%d" height="%d" fill="%s" rx="10"/>' % (L_, T_, R_ - L_, B_ - T_, PANEL))
    for e in range(0, ymin_exp - 1, -1):
        y = Y(10 ** e)
        o.append(line(L_, y, R_, y, GRID))
        lab = "1" if e == 0 else ("1 in %s" % format(10 ** -e, ","))
        o.append(t(L_ - 10, y + 4, lab, 12, INK3, "end"))
    e = int(math.floor(lx0))
    while e <= lx1:
        v = 10.0 ** e
        x = X(v)
        o.append(line(x, T_, x, B_, GRID))
        o.append(t(x, B_ + 22, ("<= " if e == int(lx0) else "") + ("%g" % v), 12, INK3, "middle"))
        e += 1
    o.append(t((L_ + R_) / 2, B_ + 48, "lateness (ms, log scale; values <= 0.01 ms drawn at 0.01)", 14, INK2, "middle"))
    o.append(t(L_ - 70, (T_ + B_) / 2, "fraction of cycles later than x", 14, INK2, "middle",
               extra='transform="rotate(-90 %d %d)"' % (L_ - 70, (T_ + B_) / 2)))
    if True:
        x = X(50)
        o.append(line(x, T_, x, B_, SIGNAL_RED, 1.5, "4 4"))
        o.append(t(x - 6, T_ + 16, "one full cycle (50 ms) = missed", 12, SIGNAL_RED, "end"))
    ly = T_ + 10
    for c in conds:
        v = series[c]
        st = COND_STYLE[c]
        n = len(v)
        if n:
            pts = []
            # step CCDF: P(X > x) just after each sorted value; thin to <= 1500 vertices
            stepk = max(1, n // 1500)
            prev_p = 1.0
            pts.append((X(FLOOR), Y(1.0)))
            for i in range(0, n, stepk):
                x = X(v[i])
                p = (n - i - 1) / n
                pts.append((x, Y(prev_p)))
                pts.append((x, Y(p if p > 0 else 10 ** ymin_exp)))
                prev_p = p
            pts.append((X(v[-1]), Y(10 ** ymin_exp)))
            o.append(path(pts, st["color"], 2.5, st["dash"]))
            o.append('<circle cx="%.1f" cy="%.1f" r="5" fill="%s" stroke="%s" stroke-width="2"/>'
                     % (X(v[-1]), Y(1.0 / n), st["color"], BG))
        s = res["conditions"][c]["lateness_us"]
        o.append(line(R_ + 24, ly + 8, R_ + 64, ly + 8, st["color"], 3, st["dash"]))
        o.append(t(R_ + 74, ly + 13, st["name"], 14, INK, weight=600))
        o.append(t(R_ + 74, ly + 33, "N = %s cycles" % format(n, ","), 13, INK2, family=MONO))
        o.append(t(R_ + 74, ly + 51, "p50 %s  p99 %s ms" % (fmtnum(us_ms(s["p50"])), fmtnum(us_ms(s["p99"]))),
                   13, INK2, family=MONO))
        o.append(t(R_ + 74, ly + 69, "max %s ms" % fmtnum(us_ms(s["max"])), 13, INK2, family=MONO))
        ly += 110
    o.append(t(R_ + 24, B_ - 4, "dot = worst cycle (max)", 12, INK3))
    return close(res, o)


def us_ms(v):
    return None if v is None else v / 1000.0


# ---- chart 2: position error over time around the faults ----------------------------
def chart_poserr(res, rdir, approach=1):
    conds = [c for c in ("A", "B", "C") if c in res["conditions"]]
    o = frame(res, "Position error around the faults (approach %d)" % approach,
              "Estimated front (odometry, at cycle start) minus true front (plant) at the same target timestamp")
    L_, R_, T_, B_ = 110, W - 60, 128, H - 96
    gap = 34
    ph = (B_ - T_ - gap * (len(conds) - 1)) / max(1, len(conds))
    data = {}
    tmax = 1.0
    for c in conds:
        rows = [r for r in read_csv(os.path.join(rdir, "csv", "%s_cycles.csv" % c)) if r.get("approach") == str(approach)]
        pts = [(fnum(r["t_ns"]), fnum(r["pos_err_mm"])) for r in rows
               if fnum(r.get("t_ns")) is not None and fnum(r.get("pos_err_mm")) is not None]
        segs = res["conditions"][c].get("faults") or []
        faults = segs[approach - 1] if len(segs) >= approach else []
        t0s = res["conditions"][c].get("approach_t0_ns") or []
        t0 = t0s[approach - 1] if len(t0s) >= approach else None   # same origin as fault t_rel_s
        pts = [((a - t0) / 1e9, b / 1000.0) for a, b in pts] if t0 is not None else []
        data[c] = (pts, faults)
        if pts:
            tmax = max(tmax, pts[-1][0])
    emax = max([abs(e) for c in conds for _, e in data[c][0]] + [0.05])
    emax = emax * 1.15

    def X(s):
        return L_ + s / tmax * (R_ - L_)
    for k, c in enumerate(conds):
        top = T_ + k * (ph + gap)
        bot = top + ph
        mid = (top + bot) / 2
        st = COND_STYLE[c]

        def Y(e, top=top, bot=bot):
            return mid - e / emax * (bot - top) / 2
        o.append('<rect x="%d" y="%.1f" width="%d" height="%.1f" fill="%s" rx="8"/>' % (L_, top, R_ - L_, ph, PANEL))
        for v in nice_ticks(-emax, emax, 4):
            y = Y(v)
            if top <= y <= bot:
                o.append(line(L_, y, R_, y, AXIS if v == 0 else GRID))
                o.append(t(L_ - 8, y + 4, fmtnum(v), 11, INK3, "end"))
        pts, faults = data[c]
        row_end = [-1e9] * 4
        seen = set()
        for f in faults:
            if f.get("t_rel_s") is None:
                continue
            x = X(f["t_rel_s"])
            key = (f["what"], round(f["t_rel_s"], 1))
            if not (L_ <= x <= R_) or key in seen:
                continue
            seen.add(key)
            syn = f.get("synthetic")
            lab = f["what"].replace("_", " ")
            o.append(line(x, top, x, bot, INK3, 1, "3 4"))
            row = next((i for i in range(4) if x > row_end[i] + 6), None)
            if row is None:
                continue                      # too crowded: line only, full list is in results.json
            row_end[row] = x + 4 + 6.0 * len(lab)
            right = row_end[row] > R_
            if right:
                row_end[row] = x + 4
            o.append(t(x - 4 if right else x + 4, top + 14 + row * 13, lab, 11, INK3 if syn else INK2,
                       "end" if right else "start"))
        # keep spikes: min/max per pixel bucket
        if pts:
            buckets = {}
            for s, e in pts:
                bx = int(X(s))
                lo, hi = buckets.get(bx, (e, e))
                buckets[bx] = (min(lo, e), max(hi, e))
            poly = []
            for bx in sorted(buckets):
                lo, hi = buckets[bx]
                poly.append((bx, Y(lo)))
                if hi != lo:
                    poly.append((bx, Y(hi)))
            o.append(path(poly, st["color"], 1.5))   # one series per panel: solid line, panel title names it
        o.append(t(L_, top - 8, st["name"], 13, INK, weight=600))
        pe = res["conditions"][c]["position_error_mm"]
        o.append(t(R_, top - 8, "max |error| %s m (all approaches)" % fmtnum(
            None if pe["abs_max"] is None else pe["abs_max"] / 1000.0), 12, INK2, "end", family=MONO))
        if not pts:
            o.append(t((L_ + R_) / 2, mid, "no paired samples", 13, INK3, "middle"))
    for v in nice_ticks(0, tmax):
        o.append(t(X(v), B_ + 20, fmtnum(v), 12, INK3, "middle"))
    o.append(t((L_ + R_) / 2, B_ + 42, "time since approach start (s, target clock)", 14, INK2, "middle"))
    o.append(t(L_ - 70, (T_ + B_) / 2, "position error (m)", 14, INK2, "middle",
               extra='transform="rotate(-90 %d %d)"' % (L_ - 70, (T_ + B_) / 2)))
    return close(res, o)


# ---- chart 3: stop position relative to the signal --------------------------------------
def chart_stop(res):
    conds = [c for c in ("A", "B", "C") if c in res["conditions"]]
    o = frame(res, "Where the train stopped, relative to the red signal",
              "True front of the SIMULATED train at standstill; each dot is one approach; right of the line = overrun")
    pos = []
    for c in conds:
        for s in res["conditions"][c]["stops"]:
            m = s.get("margin_mm")
            if m is not None:
                pos.append(-m / 1000.0)
    lo = min(pos + [-10.0]) * 1.15
    hi = max(pos + [10.0])
    hi = max(hi * 1.15, abs(lo) * 0.12)
    L_, R_, T_, B_ = 260, W - 70, 130, H - 110

    def X(v):
        return L_ + (v - lo) / (hi - lo) * (R_ - L_)
    o.append('<rect x="%d" y="%d" width="%d" height="%d" fill="%s" rx="10"/>' % (L_, T_, R_ - L_, B_ - T_, PANEL))
    x0 = X(0)
    o.append('<defs><pattern id="hatch" width="10" height="10" patternUnits="userSpaceOnUse" '
             'patternTransform="rotate(45)"><line x1="0" y1="0" x2="0" y2="10" stroke="%s" stroke-width="2" '
             'stroke-opacity="0.35"/></pattern></defs>' % SIGNAL_RED)
    o.append('<rect x="%.1f" y="%d" width="%.1f" height="%d" fill="url(#hatch)"/>' % (x0, T_, R_ - x0, B_ - T_))
    for v in nice_ticks(lo, hi):
        x = X(v)
        o.append(line(x, T_, x, B_, GRID))
        o.append(t(x, B_ + 22, fmtnum(v), 12, INK3, "middle"))
    o.append(line(x0, T_ - 8, x0, B_, SIGNAL_RED, 3))
    o.append(t(x0, T_ - 14, "red signal (end of authority)", 13, SIGNAL_RED, "middle", 600))
    o.append(t(x0 + 8, B_ - 10, "OVERRUN", 12, SIGNAL_RED, weight=700))
    o.append(t((L_ + R_) / 2, B_ + 46, "train front relative to the signal at standstill (m; negative = stopped before it)",
               14, INK2, "middle"))
    rh = (B_ - T_) / max(1, len(conds))
    for k, c in enumerate(conds):
        st = COND_STYLE[c]
        y = T_ + rh * (k + 0.5)
        o.append(t(L_ - 16, y + 5, st["name"], 14, INK, "end", 600))
        stops = res["conditions"][c]["stops"]
        n = max(1, len(stops))
        for i, s in enumerate(stops):
            yy = y + (i - (n - 1) / 2) * min(22, rh / (n + 1))
            m = s.get("margin_mm")
            if m is None or not s.get("stopped"):
                o.append(t(L_ + 12, yy + 4, "approach %d: no standstill recorded%s" % (
                    s.get("approach", i + 1), " - passed EoA" if s.get("passed_eoa") else ""), 12, INK2))
                continue
            x = X(-m / 1000.0)
            o.append('<circle cx="%.1f" cy="%.1f" r="7" fill="%s" stroke="%s" stroke-width="2"/>' % (x, yy, st["color"], BG))
            lab = ("%s m before" % fmtnum(m / 1000.0)) if m >= 0 else ("%s m PAST" % fmtnum(-m / 1000.0))
            anchor_right = x > (L_ + R_) / 2
            o.append(t(x + (-12 if anchor_right else 12), yy + 4, lab, 12, INK2, "end" if anchor_right else "start",
                       family=MONO))
    return close(res, o)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("results_dir")
    ap.add_argument("--out")
    ap.add_argument("--approach", type=int, default=1)
    a = ap.parse_args(argv)
    with open(os.path.join(a.results_dir, "results.json")) as f:
        res = json.load(f)
    out = a.out or os.path.join(a.results_dir, "charts")
    os.makedirs(out, exist_ok=True)
    files = {
        "lateness_ccdf.svg": chart_lateness(res, a.results_dir),
        "position_error.svg": chart_poserr(res, a.results_dir, a.approach),
        "stop_position.svg": chart_stop(res),
    }
    for name, svg in files.items():
        with open(os.path.join(out, name), "w") as f:
            f.write(svg)
        print("wrote " + os.path.join(out, name))
    return 0


if __name__ == "__main__":
    sys.exit(main())
