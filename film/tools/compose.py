#!/usr/bin/env python3
"""LAST SIGNAL edit pipeline: reproducible ffmpeg compositor driven by edit_project.json.

Run from the repo root with Python 3.8+ (stdlib only; PIL only for --cards):

  compose.py --wordcount                 narration word count for the opening in use
  compose.py --check [--final]           validate the project (types, continuity guard, facts, runtime)
  compose.py --srt OUT.srt               captions from lines.json (+ real VO durations if synthesized)
  compose.py --build-browser CAP_DIR OUT recorded CDP frames -> constant-frame-rate video (wall-clock timed)
  compose.py --build-take                split-screen take: browser | terminal, aligned on host wall clock
  compose.py --sync-events               write real event times (film timeline) into cues.json
  compose.py --cards                     draw the data card from evidence summary.json files (PIL)
  compose.py --manifest                  hash every asset into edit_project.json "assets"
  compose.py --rehearsal ...             apply the project's "rehearsal" block (DEV footage swap, watermark,
                                         placeholder cards for unmeasured lines; see film/REHEARSAL-NOTES.md)
  compose.py --held-lock ...             run encodes under an already-held heavy-job lock
  compose.py --render [--preview] [--dry-run]
                                         per-shot clips -> joined picture -> mix (ducked, 2-pass
                                         loudnorm to -14 LUFS / -1 dBTP) -> captions burned -> MP4 + .srt

Every ffmpeg call runs under nice -n 10 with -threads 2 and filter_threads 1 (ops/RUNBOOK.md).
Every encode acquires the shared heavy-job lock (ops/lock.py); until the lock is free,
only tiny previews (<= 10 s, <= 640x360) are allowed.
--dry-run prints the ffmpeg commands without running them. --preview renders 640x360 ultrafast.
"""
import argparse, hashlib, json, math, os, re, subprocess, sys, wave

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
P = lambda *a: os.path.join(ROOT, *a)
SLOT = re.compile(r"\[([A-Z0-9_ ]+)\]")
EST_WORDS = {"IMPACT LINE 1": 10, "IMPACT LINE 2": 10, "BASELINE_RESULT_LINE": 14}
WPS = 2.6  # planning estimate (words/s) until real Polly durations exist

def load(path):
    with open(P(path) if not os.path.isabs(path) else path) as f:
        return json.load(f)

# ------------------------------------------------------------------ narration
def apply_rehearsal(proj):
    """Overlay proj["rehearsal"] onto the project: same timeline, DEV sources, watermark, placeholders."""
    r = proj["rehearsal"]; proj["_rehearsal"] = True
    for k in ("build_dir", "cues", "stems_dir", "voice", "s4_variant"):
        if k in r:
            proj[k] = r[k]
    proj["take"].update(r.get("take", {}))
    for s in proj["shots"]:
        for a, b in r.get("path_remap", {}).items():
            if s["source"].startswith(a):
                s["source"] = b + s["source"][len(a):]
        s.update(r.get("shots", {}).get(s["id"], {}))
    return proj

def lines_in_use(proj, pi=False):
    doc = load(proj["lines"]); r = proj.get("rehearsal", {}) if proj.get("_rehearsal") else proj
    out = []
    for ln in doc["lines"]:
        if "opening" in ln and ln["opening"] != proj["opening"]:
            continue
        if ln.get("pi_only") and not pi:
            continue
        if ln.get("s4_variant") and ln["s4_variant"] != proj.get("s4_variant", "a"):
            continue
        if ln["id"] in r.get("drop_lines", []):
            continue
        if ln["id"] in r.get("line_at", {}):
            ln = dict(ln, at=r["line_at"][ln["id"]])
        out.append(ln)
    return out

def fill(text, facts):
    for k, v in facts.items():
        if isinstance(v, dict) and v.get("value") is not None:
            text = text.replace("[%s]" % k, str(v["value"]))
    return text

def words(text):
    n = len(re.findall(r"[A-Za-z0-9][A-Za-z0-9.'-]*", SLOT.sub("", text)))
    return n + sum(EST_WORDS.get(s, 1) for s in SLOT.findall(text))

def resolve_at(at, cues):
    if isinstance(at, (int, float)):
        return float(at)
    m = re.match(r"event:(\w+)\+([0-9.]+)", at or "")
    if not m:
        return None
    return cues["events"][m.group(1)]["t"] + float(m.group(2))

def vo_path(proj, line_id):
    return P(proj["narration_dir"], proj["voice"], line_id + ".wav")

def wav_dur(path):
    with wave.open(path) as w:
        return w.getnframes() / float(w.getframerate())

def placed_lines(proj):
    cues = load(proj["cues"]); res = []
    for ln in lines_in_use(proj):
        t = resolve_at(ln.get("at"), cues)
        if t is None:
            continue
        text = fill(ln["text"], proj["facts"])
        vp = vo_path(proj, ln["id"])
        unfilled = bool(SLOT.findall(text))
        has_vo = os.path.exists(vp) and not unfilled
        dur = wav_dur(vp) if has_vo else words(text) / proj.get("wps", WPS)
        res.append({"id": ln["id"], "t": t, "dur": dur, "text": text, "vo": vp if has_vo else None,
                    "placeholder": unfilled})
    return sorted(res, key=lambda r: r["t"])

# ------------------------------------------------------------------ captions
def wrap(text, width):
    out, cur = [], ""
    for w in text.split():
        if len(cur) + len(w) + (1 if cur else 0) > width:
            out.append(cur); cur = w
        else:
            cur = (cur + " " + w).strip()
    return out + ([cur] if cur else [])

def ts(t):
    ms = int(round(t * 1000)); h, ms = divmod(ms, 3600000); m, ms = divmod(ms, 60000); s, ms = divmod(ms, 1000)
    return "%02d:%02d:%02d,%03d" % (h, m, s, ms)

PLACEHOLDER_CAPTION = "\u27e6measured line\u27e7"

def write_srt(proj, out, burn=False):
    """Clean .srt (shipped) or, with burn=True, the burn-in variant: lines inside a shot that sets
    caption_pos get an ASS position override (libass honours it in .srt) so they avoid the terminal pane."""
    width = proj["captions"]["max_chars_per_line"]; n = 0; blocks = []
    zones = [(s["tl_in"], s["tl_out"], s["caption_pos"]) for s in proj["shots"] if s.get("caption_pos")]
    for ln in placed_lines(proj):
        text = PLACEHOLDER_CAPTION if ln["placeholder"] else ln["text"]
        rows = wrap(text, width)
        groups = [rows[i:i + 2] for i in range(0, len(rows), 2)]
        total = sum(len(" ".join(g)) for g in groups) or 1; t = ln["t"]
        for g in groups:  # split long lines into ≤2-row captions, time ∝ characters
            d = ln["dur"] * len(" ".join(g)) / total
            pos = next((z[2] for z in zones if z[0] <= t < z[1]), None) if burn else None
            body = ("{%s}" % pos if pos else "") + "\n".join(g)
            n += 1; blocks.append("%d\n%s --> %s\n%s\n" % (n, ts(t), ts(t + d - 0.04), body)); t += d
    with open(out, "w") as f:
        f.write("\n".join(blocks))
    return n

# ------------------------------------------------------------------ checks
def check(proj, final=False):
    errs, warns = [], []
    reh = proj.get("_rehearsal", False)
    shots = sorted(proj["shots"], key=lambda s: s["tl_in"])
    for s in shots:
        if s["type"] not in ("REAL_CAPTURE", "ORIGINAL_GRAPHIC"):
            errs.append("%s: type must be REAL_CAPTURE or ORIGINAL_GRAPHIC" % s["id"])
        if s["type"] == "REAL_CAPTURE":
            if not s.get("capture"):
                errs.append("%s: REAL_CAPTURE needs a capture id" % s["id"])
            if s.get("speed", 1.0) != 1.0:
                errs.append("%s: REAL_CAPTURE speed must be 1.0" % s["id"])
        if not os.path.exists(P(s["source"])):
            (errs if final else warns).append("%s: missing source %s" % (s["id"], s["source"]))
        src = P(s["source"])
        if os.path.exists(src) and not src.lower().endswith((".png", ".jpg")):
            r = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "format=duration", "-of", "csv=p=0", src], capture_output=True, text=True)
            try:
                nxt = [x for x in shots if abs(x["tl_in"] - s["tl_out"]) < 1e-6]
                fade = nxt[0].get("transition_in", {}).get("dur", 0) if nxt and nxt[0].get("transition_in", {}).get("type") == "fade" else 0
                need = s.get("in", 0) + (s["tl_out"] - s["tl_in"]) + fade - 1.0 / proj["fps"]
                if float(r.stdout.strip()) < need:
                    errs.append("%s: source %.2f s is shorter than in + duration + next fade (%.2f s); the join would be truncated" % (s["id"], float(r.stdout), need))
            except ValueError:
                pass
        if s.get("requires") and not os.path.exists(P(s["requires"])):
            (errs if final else warns).append("%s: requires %s (cut the shot if it never arrives)" % (s["id"], s["requires"]))
    for a, b in zip(shots, shots[1:]):
        if abs(a["tl_out"] - b["tl_in"]) > 1e-6:
            errs.append("timeline gap/overlap between %s and %s" % (a["id"], b["id"]))
    take = [s for s in shots if s.get("group") == "take"]
    for a, b in zip(take, take[1:]):
        if a["source"] != b["source"]:
            errs.append("take: %s and %s use different sources" % (a["id"], b["id"]))
        src_out = a["in"] + (a["tl_out"] - a["tl_in"])
        if abs(src_out - b["in"]) > 1.0 / proj["fps"]:
            errs.append("take: source discontinuity %s->%s (%.3f vs %.3f): hidden edit" % (a["id"], b["id"], src_out, b["in"]))
        if b.get("transition_in", {}).get("type", "cut") != "cut":
            errs.append("take: %s has a transition inside the continuous take" % b["id"])
    runtime = shots[-1]["tl_out"] if shots else 0
    if runtime >= 180:
        errs.append("runtime %.1f s is not under 3:00" % runtime)
    elif not 140 <= runtime <= 165:
        warns.append("runtime %.1f s outside the 2:20-2:45 window" % runtime)
    total_words = sum(words(fill(l["text"], proj["facts"])) for l in lines_in_use(proj))
    if total_words > 300:
        warns.append("narration %d words > 300 budget" % total_words)
    pl = placed_lines(proj); gap = proj.get("min_vo_gap_s", 0.35)
    for x, y in zip(pl, pl[1:]):  # V-1: every line starts >= min gap after the previous one ends
        if x["t"] + x["dur"] > y["t"] - gap:
            (errs if final else warns).append("VO gap < %.2f s: %s ends %.2f s, %s starts %.2f s%s" % (
                gap, x["id"], x["t"] + x["dur"], y["id"], y["t"], "" if x["vo"] else " (estimated length)"))
    for l in lines_in_use(proj):
        slots = SLOT.findall(fill(l["text"], proj["facts"]))
        if slots:
            if reh:
                warns.append("%s: PLACEHOLDER (unfilled %s) -> 1 s silence + measured-line card" % (l["id"], ", ".join(slots)))
            else:
                (errs if final else warns).append("%s: unfilled %s" % (l["id"], ", ".join(slots)))
    # protected window of the continuous take: no shot boundary between first fault - 1 s and standstill + 2 s
    cues = load(proj["cues"]); ev = cues["events"]
    if "kill_dmi" in ev and "standstill" in ev:
        w0, w1 = ev["kill_dmi"]["t"] - proj.get("protect_pre_s", 1.0), ev["standstill"]["t"] + 2.0
        for a, b in zip(shots, shots[1:]):
            if w0 < b["tl_in"] < w1 and not (a.get("group") == b.get("group") == "take"):
                errs.append("cut at %.2f s (%s->%s) inside the protected take window [%.2f, %.2f]" % (b["tl_in"], a["id"], b["id"], w0, w1))
        take = [s for s in shots if s.get("group") == "take"]
        if take and not (take[0]["tl_in"] <= w0 and take[-1]["tl_out"] >= w1):
            errs.append("protected window [%.2f, %.2f] not covered by the take group" % (w0, w1))
    for k, v in proj["facts"].items():
        if k.startswith("_") or v.get("value") is None:
            continue
        src = v["source"].split(":")[0]
        if not os.path.exists(P(src)):
            errs.append("fact %s cites missing file %s" % (k, src))
    if final and not reh:
        for l in lines_in_use(proj):
            if not os.path.exists(vo_path(proj, l["id"])):
                errs.append("%s: no Polly narration (final render needs real VO; preview marks TEMP)" % l["id"])
        cues = load(proj["cues"])
        prov = [k for k, v in cues["events"].items() if v.get("provisional")]
        if prov:
            errs.append("cues.json events still provisional: %s (run --sync-events)" % ", ".join(prov))
    return errs, warns, runtime, total_words

# ------------------------------------------------------------------ lock + run
HELD_LOCK = False  # --held-lock: ops/lock.py is already held by the operator for this single heavy job

class Lock:
    def __init__(self, dry):
        self.dry = dry
    def __enter__(self):
        if self.dry:
            return self
        if HELD_LOCK:
            st = subprocess.run([sys.executable, P("ops", "lock.py"), "status"], capture_output=True, text=True).stdout
            if not st.startswith("HELD"):
                sys.exit("--held-lock: lock is not held (%s)" % st.strip())
            print("lock: running under the held heavy-job lock")
            return self
        r = subprocess.run([sys.executable, P("ops", "lock.py"), "acquire", "film-compose", str(os.getpid())],
                           capture_output=True, text=True)
        if r.returncode != 0:
            sys.exit("heavy-job lock busy: %s" % r.stdout.strip())
        return self
    def __exit__(self, *a):
        if not self.dry and not HELD_LOCK:
            subprocess.run([sys.executable, P("ops", "lock.py"), "release", "film-compose", str(os.getpid())])

def run(cmd, dry):
    print(("DRY " if dry else "RUN ") + " ".join(c if re.match(r"^[\w./:=,+-]+$", c) else repr(c) for c in cmd))
    if not dry:
        subprocess.run(cmd, check=True, env=dict(os.environ, OMP_NUM_THREADS="1"))

# Laptop policy (ops/RUNBOOK.md): every ffmpeg call is niced, -threads 2, filter_threads 1.
NICE = ["taskset", "-c", "0", "nice", "-n", "10"]  # x264 ignores -threads for lookahead: pin to 2 cores as well
FF = NICE + ["ffmpeg", "-nostdin", "-y", "-loglevel", "error", "-filter_threads", "1", "-filter_complex_threads", "1"]

# ------------------------------------------------------------------ picture
def _eased(keys, idx, tv="t"):
    """Piecewise in-out-sine expression over keys [[t, cx, cy, z], ...] for component idx (1..3); tv = time variable."""
    expr = "%.4f" % keys[-1][idx]
    for (ta, *va), (tb, *vb) in reversed(list(zip(keys, keys[1:]))):
        a, b = va[idx - 1], vb[idx - 1]
        seg = "(%.4f+(%.4f)*((1-cos(PI*min(max((TV-%.4f)/%.4f,0),1)))/2))" % (a, b - a, ta, max(tb - ta, 1e-3))
        expr = "if(lt(TV,%.4f),%s,%s)" % (tb, seg, expr)
    return ("if(lt(TV,%.4f),%.4f,%s)" % (keys[0][0], keys[0][idx], expr)).replace("TV", tv)

def motion_filter(m, dur, W, H, fps=30):
    """Ken Burns / push / pan. m: {"from": [cx, cy, z], "to": [...]} or {"keys": [[t_rel, cx, cy, z], ...]}
    (in-out sine per segment; cx, cy normalised source coordinates of the view centre; z = 1 fits the frame).
    Uses zoompan on the source's native pixels (no pre-downscale), so push-ins on 1.5x captures stay sharp.
    (The earlier scale(eval=frame)+crop chain mis-placed the crop: crop does not track a per-frame input size.)"""
    if not m:
        return "scale=%d:%d:flags=lanczos" % (W, H)
    keys = m.get("keys") or [[0.0] + list(m["from"]), [dur] + list(m["to"])]
    tv = "(in/%d)" % fps
    z, cx, cy = _eased(keys, 3, tv), _eased(keys, 1, tv), _eased(keys, 2, tv)
    return ("zoompan=z='%s':x='max(0,min(iw-iw/zoom,iw*%s-iw/zoom/2))':y='max(0,min(ih-ih/zoom,ih*%s-ih/zoom/2))'"
            ":d=1:s=%dx%d:fps=%d" % (z, cx, cy, W, H, fps))

def shot_clip(proj, s, extra, W, H, fps, out, dry, preview):
    if s["id"] in os.environ.get("FILM_REUSE_CLIPS", "").split(",") and os.path.exists(out):
        print("REUSE", out); return   # only for shots whose sources and settings did not change since the last render
    dur = s["tl_out"] - s["tl_in"] + extra
    src = P(s["source"]); still = src.lower().endswith((".png", ".jpg"))
    inp = (["-loop", "1", "-framerate", str(fps), "-t", "%.4f" % dur, "-i", src] if still
           else ["-ss", "%.4f" % s["in"], "-t", "%.4f" % dur, "-i", src])
    fit = [] if s.get("motion") and s.get("native_16x9", True) else \
          ["scale=%d:%d:force_original_aspect_ratio=decrease" % (W, H), "pad=%d:%d:(ow-iw)/2:(oh-ih)/2:color=black" % (W, H)]
    vf = ["fps=%d" % fps] + fit + ["setsar=1", motion_filter(s.get("motion"), dur, W, H, fps)]
    if s.get("label"):
        lab = fill(s["label"], proj["facts"]).replace(":", r"\:").replace("'", "")
        x = "%d" % (W // 64) if s.get("label_pos") == "top_left" else "w-tw-%d" % (W // 64)
        vf.append("drawtext=fontfile=/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf:text='%s':fontsize=%d:"
                  "fontcolor=white@0.85:box=1:boxcolor=black@0.55:boxborderw=%d:x=%s:y=%d"
                  % (lab, max(10, H // 54), H // 120, x, H // 36 + (H // 22 if proj.get("_rehearsal") else 0)))
    for ov in s.get("overlays", []):  # honest on-screen notes on a REAL CAPTURE (drawn over, never into, the frames)
        txt = fill(ov["text"], proj["facts"]).replace("\\", "").replace(":", r"\:").replace("'", "").replace(",", r"\,")
        y = {"low": "h-th-%d" % (H // 7), "high": "%d" % (H // 9), "high2": "%d" % (H // 9 + H // 18),
             "top": "%d" % (H // 90), "top2": "%d" % (H // 90 + H // 19), "top3": "%d" % (H // 90 + 2 * H // 19)}[ov.get("pos", "low")]
        vf.append("drawtext=fontfile=/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf:text='%s':fontsize=%d:"
                  "fontcolor=0xFFE08A:box=1:boxcolor=black@0.72:boxborderw=%d:x=(w-tw)/2:y=%s:enable='between(t,%.3f,%.3f)'"
                  % (txt, ov.get("size", H // 34), H // 110, y, ov["t0"], ov["t1"]))
    for t in (s.get("transition_in", {}), s.get("transition_out", {})):
        if t.get("type") == "fade_from_black":
            vf.append("fade=t=in:d=%.3f" % t["dur"])
        if t.get("type") == "fade_to_black":
            vf.append("fade=t=out:st=%.3f:d=%.3f" % (dur - t["dur"], t["dur"]))
    enc = ["-preset", "ultrafast", "-crf", "26"] if preview else ["-preset", "veryfast", "-crf", "14"]
    run(FF + inp + ["-vf", ",".join(vf), "-an", "-threads", "1", "-c:v", "libx264", "-x264-params", "threads=1"] + enc +
        ["-pix_fmt", "yuv420p", "-r", str(fps), out], dry)

def render_picture(proj, bdir, W, H, fps, dry, preview):
    shots = sorted(proj["shots"], key=lambda s: s["tl_in"]); clips = []
    for i, s in enumerate(shots):
        nxt = shots[i + 1] if i + 1 < len(shots) else None
        extra = nxt.get("transition_in", {}).get("dur", 0) if nxt and nxt.get("transition_in", {}).get("type") == "fade" else 0
        out = os.path.join(bdir, "clip_%s.mp4" % s["id"])
        shot_clip(proj, s, extra, W, H, fps, out, dry, preview); clips.append(out)
    # join: hard cuts = concat, "fade" = xfade starting at the shot's tl_in
    inputs, fc, last = [], [], "[c0]"
    for i, c in enumerate(clips):  # common timebase/fps/format, or xfade refuses to link
        inputs += ["-i", c]; fc.append("[%d:v]fps=%d,format=yuv420p,settb=AVTB[c%d]" % (i, fps, i))
    for i, s in enumerate(shots[1:], 1):
        t = s.get("transition_in", {})
        lab = "[v%d]" % i
        if t.get("type") == "fade":
            fc.append("%s[c%d]xfade=transition=fade:duration=%.3f:offset=%.3f,settb=AVTB%s" % (last, i, t["dur"], s["tl_in"], lab))
        else:
            fc.append("%s[c%d]concat=n=2:v=1:a=0,settb=AVTB%s" % (last, i, lab))
        last = lab
    out = os.path.join(bdir, "picture.mp4")
    enc = ["-preset", "ultrafast", "-crf", "26"] if preview else ["-preset", "veryfast", "-crf", "14"]
    run(FF + inputs + ["-filter_complex", ";".join(fc), "-map", last, "-threads", "1", "-c:v", "libx264", "-x264-params", "threads=1"] + enc +
        ["-pix_fmt", "yuv420p", out], dry)
    return out

# ------------------------------------------------------------------ sound
def render_audio(proj, bdir, runtime, dry):
    a = proj["audio"]; lines = placed_lines(proj); inputs, fc = [], []
    vo = [l for l in lines if l["vo"]]
    for l in vo:
        inputs += ["-i", l["vo"]]; ms = int(round(l["t"] * 1000))
        fc.append("[%d:a]aresample=48000,aformat=channel_layouts=stereo,adelay=%d|%d,apad[n%d]" % (len(inputs) // 2 - 1, ms, ms, len(inputs) // 2 - 1))
    k = len(inputs) // 2
    stems = lambda names: [os.path.join(P(proj["stems_dir"]), n + ".wav") for n in names if os.path.exists(os.path.join(P(proj["stems_dir"]), n + ".wav"))]
    mus, sfx = stems(a["music_stems"]), stems(a["sfx_stems"])
    for f in mus + sfx:
        inputs += ["-i", f]
    nm, ns = len(mus), len(sfx)
    if nm:
        fc.append("".join("[%d:a]" % (k + i) for i in range(nm)) + "amix=inputs=%d:normalize=0,volume=%.1fdB[mus]" % (nm, a["music_gain_db"]))
    if ns:
        fc.append("".join("[%d:a]" % (k + nm + i) for i in range(ns)) + "amix=inputs=%d:normalize=0,volume=%.1fdB[sfx]" % (ns, a["sfx_gain_db"]))
    if vo:
        fc.append("".join("[n%d]" % i for i in range(k)) + "amix=inputs=%d:normalize=0,asplit=2[vo][key]" % k)
        if nm:
            d = a["duck"]
            fc.append("[mus][key]sidechaincompress=threshold=%s:ratio=%s:attack=%s:release=%s[mducked]" % (d["threshold"], d["ratio"], d["attack_ms"], d["release_ms"]))
    buses = (["[vo]"] if vo else []) + (["[mducked]"] if vo and nm else (["[mus]"] if nm else [])) + (["[sfx]"] if ns else [])
    if not buses:
        print("no audio inputs yet (no VO, no stems)"); return None
    fc.append("".join(buses) + "amix=inputs=%d:normalize=0,atrim=0:%.3f[pre]" % (len(buses), runtime))
    pre = os.path.join(bdir, "mix_pre.wav")
    run(FF + inputs + ["-filter_complex", ";".join(fc), "-map", "[pre]", "-ar", "48000", pre], dry)
    # two-pass loudness normalisation (EBU R128) to the YouTube-friendly target
    tgt = "I=%s:TP=%s:LRA=%s" % (a["loudness_lufs"], a["true_peak_db"], a["lra"])
    out = os.path.join(bdir, "mix.wav")
    if dry:
        run(NICE + ["ffmpeg", "-nostdin", "-filter_threads", "1", "-i", pre, "-af", "loudnorm=%s:print_format=json" % tgt, "-f", "null", "-"], True)
        run(FF + ["-i", pre, "-af", "loudnorm=%s:measured_I=<I>:measured_TP=<TP>:measured_LRA=<LRA>:measured_thresh=<T>:offset=<O>:linear=true" % tgt, "-ar", "48000", out], True)
        return out
    r = subprocess.run(NICE + ["ffmpeg", "-nostdin", "-hide_banner", "-filter_threads", "1", "-i", pre, "-af", "loudnorm=%s:print_format=json" % tgt, "-f", "null", "-"],
                       capture_output=True, text=True)
    meas = json.loads(r.stderr[r.stderr.rindex("{"):r.stderr.rindex("}") + 1])
    run(FF + ["-i", pre, "-af", "loudnorm=%s:measured_I=%s:measured_TP=%s:measured_LRA=%s:measured_thresh=%s:offset=%s:linear=true"
              % (tgt, meas["input_i"], meas["input_tp"], meas["input_lra"], meas["input_thresh"], meas["target_offset"]),
              "-ar", "48000", out], False)
    return out

def render(proj, dry, preview):
    errs, warns, runtime, _ = check(proj, final=not preview and not proj.get("_draft"))
    for w in warns: print("WARN", w)
    if errs and not dry:
        for e in errs: print("ERROR", e)
        sys.exit("refusing to render: fix errors (or use --preview / --dry-run)")
    W, H = (640, 360) if preview else tuple(proj["size"]); fps = proj["fps"]
    bdir = P(proj["build_dir"], "preview" if preview else "final"); os.makedirs(bdir, exist_ok=True)
    srt = os.path.join(bdir, "lastsignal.en.srt"); write_srt(proj, srt)
    burn = os.path.join(bdir, "lastsignal.burn.srt"); write_srt(proj, burn, burn=True)
    with Lock(dry):
        pic = render_picture(proj, bdir, W, H, fps, dry, preview)
        mix = render_audio(proj, bdir, runtime, dry)
        temp_vo = any(l["vo"] is None for l in placed_lines(proj))
        style = proj["captions"]["style"]
        vf = "subtitles=%s:force_style='%s'" % (burn, style)
        reh = proj.get("rehearsal", {}) if proj.get("_rehearsal") else ({"watermark": "DRAFT — NOT FINAL (placeholders)"} if proj.get("_draft") else None)
        if reh is not None:
            DT = "drawtext=fontfile=/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf:"
            for l in placed_lines(proj):   # skipped [MEASURED] line: silence + an explicit on-screen card
                if l["placeholder"]:
                    vf += (",%stext='\u27e6measured line\u27e7 %s':fontsize=%d:fontcolor=0xFFD25A:box=1:boxcolor=black@0.7:"
                           "boxborderw=%d:x=(w-tw)/2:y=h*0.70:enable='between(t,%.3f,%.3f)'"
                           % (DT, l["id"], H // 22, H // 90, l["t"], l["t"] + l["dur"]))
            temp_vo = False
            vf += (",%stext='%s':fontsize=%d:fontcolor=white:box=1:boxcolor=0xC0102A@0.85:boxborderw=%d:x=(w-tw)/2:y=%d"
                   % (DT, reh["watermark"].replace("'", ""), H // 32, H // 90, H // 90))
        if temp_vo:  # directive: distinguish temporary VO from finished narration
            vf += (",drawtext=fontfile=/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf:text='TEMP - NO POLLY VO':"
                   "fontsize=%d:fontcolor=yellow@0.8:x=20:y=20" % (H // 30))
        out = os.path.join(bdir, "lastsignal%s.mp4" % ("_preview" if preview else ""))
        if proj.get("_rehearsal") and not preview:
            out = P(proj["rehearsal"]["output"])
        elif proj.get("_draft"):
            out = os.path.join(bdir, "draft.mp4")
        elif proj.get("output") and not preview:
            out = P(proj["output"])
        cmd = FF + ["-i", pic] + (["-i", mix] if mix else []) + ["-vf", vf, "-map", "0:v"] + (["-map", "1:a", "-c:a", "aac", "-b:a", "192k"] if mix else []) + \
              ["-threads", "1", "-c:v", "libx264", "-x264-params", "threads=1", "-preset", "ultrafast" if preview else proj.get("final_preset", "slow"), "-crf", "28" if preview else "18",
               "-pix_fmt", "yuv420p", "-movflags", "+faststart", "-t", "%.3f" % runtime, out]
        run(cmd, dry)
    print("output:", out, "| captions:", srt)

# ------------------------------------------------------------------ captures
def build_browser(cap_dir, out, fps, dry):
    """CDP frames (variable rate, host wall-clock stamped) -> ffconcat with true durations -> CFR."""
    frames = [json.loads(l) for l in open(os.path.join(cap_dir, "frames.jsonl"))]
    lst = os.path.join(cap_dir, "frames.ffconcat")
    with open(lst, "w") as f:
        f.write("ffconcat version 1.0\n")
        for a, b in zip(frames, frames[1:]):
            f.write("file '%s'\nduration %.4f\n" % (a["file"], (b["host_wall_ms"] - a["host_wall_ms"]) / 1000.0))
        f.write("file '%s'\nduration %.4f\n" % (frames[-1]["file"], 1.0 / fps))
    with Lock(dry):
        run(FF + ["-f", "concat", "-safe", "0", "-i", lst, "-vf", "fps=%d" % fps, "-threads", "1", "-c:v", "libx264", "-x264-params", "threads=1",
                  "-preset", "veryfast", "-crf", "12", "-pix_fmt", "yuv420p", out], dry)
    meta = {"first_frame_wall_ms": frames[0]["host_wall_ms"], "frames": len(frames), "fps": fps}
    if not dry:
        json.dump(meta, open(os.path.splitext(out)[0] + ".json", "w"), indent=1)
    return meta

def build_take(proj, dry):
    t = proj["take"]; fps = proj["fps"]; W, H = t.get("canvas", proj["size"])
    bvid = P(proj["build_dir"], "take_browser.mkv"); os.makedirs(P(proj["build_dir"]), exist_ok=True)
    meta = build_browser(P(t["browser_dir"]), bvid, fps, dry)
    term_wall = float(open(P(t["terminal_start_wall_ms_file"])).read().strip())
    off = (term_wall - meta["first_frame_wall_ms"]) / 1000.0  # terminal starts this many s after browser
    wl = int(W * t["split"]) // 2 * 2; wr = W - wl
    fc = ("[0:v]scale=%d:%d:force_original_aspect_ratio=decrease,pad=%d:%d:(ow-iw)/2:(oh-ih)/2[l];"
          "[1:v]%sscale=%d:%d:force_original_aspect_ratio=decrease,pad=%d:%d:(ow-iw)/2:(oh-ih)/2[r];[l][r]hstack[v]"
          % (wl, H, wl, H, ("tpad=start_duration=%.4f:start_mode=clone," % off) if off > 0 else "", wr, H, wr, H))
    pre = ["-ss", "%.4f" % -off] if off < 0 else []
    with Lock(dry):
        run(FF + ["-i", bvid] + pre + ["-i", P(t["terminal_video"]), "-filter_complex", fc, "-map", "[v]", "-shortest",
                  "-threads", "1", "-c:v", "libx264", "-x264-params", "threads=1", "-preset", "veryfast", "-crf", "12", "-pix_fmt", "yuv420p", P(t["out"])], dry)
    print("terminal offset vs browser: %+.3f s (host wall clock)" % off)

def sync_events(proj):
    """Map run events (host wall clock) onto the film timeline via the take's first browser frame."""
    t = proj["take"]; ev_path = P(fill(t["events"], proj["facts"]))
    meta = json.load(open(P(proj["build_dir"], "take_browser.json")))
    take = [s for s in proj["shots"] if s.get("group") == "take"][0]
    cues_path = P(proj["cues"]); cues = load(proj["cues"])
    for ln in open(ev_path):
        e = json.loads(ln)
        if e.get("name") in cues["events"]:
            src_t = (e["host_wall_ms"] - meta["first_frame_wall_ms"]) / 1000.0
            cues["events"][e["name"]] = {"t": round(take["tl_in"] + src_t - take["in"], 3), "provisional": False,
                                         "source": os.path.relpath(ev_path, ROOT)}
    cues["events"]["take_start"] = {"t": take["tl_in"], "provisional": False, "source": "take in-point (definition)"}
    json.dump(cues, open(cues_path, "w"), indent=1)
    print("cues.json updated; now re-run film/score/score.py and compose.py --check")

# ------------------------------------------------------------------ cards + manifest
def cards(proj):
    from PIL import Image, ImageDraw, ImageFont
    s = [x for x in proj["shots"] if x["id"] == "SH17"][0]; c = proj["cards"]["compare"]
    paths = [P(fill(p, proj["facts"])) for p in s["data"]]
    data = [json.load(open(p)) if os.path.exists(p) else {} for p in paths]
    W, H = proj["size"]; img = Image.new("RGB", (W, H), (10, 12, 16)); d = ImageDraw.Draw(img)
    F = lambda px, b=False: ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSans%s.ttf" % ("-Bold" if b else ""), px)
    x0, colw, y = 120, 500, 150
    for j, col in enumerate(c["columns"]):
        d.text((x0 + 520 + j * colw * 0.85, y), col, font=F(30, True), fill=(230, 230, 230))
    missing = 0
    for i, r in enumerate(c["rows"]):
        y = 240 + i * 92; d.text((x0, y), r["label"], font=F(34), fill=(200, 205, 215))
        for j, dd in enumerate(data):
            keys = r["key"] if isinstance(r["key"], list) else [r["key"]]
            if all(k in dd for k in keys):
                txt = r["fmt"].format(*[dd[k] for k in keys])
            else:
                txt, missing = "MISSING", missing + 1
            d.text((x0 + 520 + j * colw * 0.85, y), txt, font=F(36, True), fill=(255, 255, 255) if txt != "MISSING" else (255, 80, 80))
    d.text((x0, H - 150), c["footer"], font=F(24), fill=(150, 155, 165))
    d.text((x0, H - 105), "Source: " + "  ".join(os.path.relpath(p, ROOT) for p in paths), font=F(20), fill=(120, 125, 135))
    out = P(s["source"]); os.makedirs(os.path.dirname(out), exist_ok=True); img.save(out)
    print("card:", out, "| missing values:", missing)

def manifest(proj, path):
    if proj.get("_rehearsal"):
        sys.exit("--manifest is for the real edit only (rehearsal sources are DEV footage)")
    assets = []
    for s in proj["shots"]:
        f = P(s["source"])
        if os.path.exists(f):
            h = hashlib.sha256(open(f, "rb").read()).hexdigest()
            assets.append({"shot": s["id"], "type": s["type"], "capture": s.get("capture"), "path": s["source"], "sha256": h,
                           "license": "original (this project)"})
    proj["assets"] = assets
    json.dump(proj, open(path, "w"), indent=1)
    print("%d assets hashed" % len(assets))

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--project", default=P("film", "tools", "edit_project.json"))
    ap.add_argument("--wordcount", action="store_true"); ap.add_argument("--check", action="store_true")
    ap.add_argument("--final", action="store_true"); ap.add_argument("--srt")
    ap.add_argument("--build-browser", nargs=2, metavar=("CAP_DIR", "OUT")); ap.add_argument("--build-take", action="store_true")
    ap.add_argument("--sync-events", action="store_true"); ap.add_argument("--cards", action="store_true")
    ap.add_argument("--manifest", action="store_true"); ap.add_argument("--render", action="store_true")
    ap.add_argument("--preview", action="store_true"); ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--rehearsal", action="store_true"); ap.add_argument("--held-lock", action="store_true")
    ap.add_argument("--draft", action="store_true", help="full-size test render: placeholders allowed, DRAFT mark, build_dir/final/draft.mp4")
    a = ap.parse_args()
    proj = load(a.project)
    if a.rehearsal:
        apply_rehearsal(proj)
    proj["_draft"] = a.draft
    global HELD_LOCK
    HELD_LOCK = a.held_lock
    if a.wordcount:
        tot = 0
        for l in lines_in_use(proj):
            n = words(fill(l["text"], proj["facts"])); tot += n
            print("%-4s %3d  %s" % (l["id"], n, fill(l["text"], proj["facts"])))
        print("TOTAL %d words (slots estimated: %s)" % (tot, EST_WORDS))
    if a.check:
        errs, warns, rt, wc = check(proj, a.final)
        for w in warns: print("WARN ", w)
        for e in errs: print("ERROR", e)
        print("runtime %.1f s (%d:%04.1f), narration %d words -> %s" % (rt, rt // 60, rt % 60, wc, "FAIL" if errs else "OK"))
        if errs: sys.exit(1)
    if a.srt:
        print("%d captions -> %s" % (write_srt(proj, a.srt), a.srt))
    if a.build_browser:
        build_browser(a.build_browser[0], a.build_browser[1], proj["fps"], a.dry_run)
    if a.build_take:
        build_take(proj, a.dry_run)
    if a.sync_events:
        sync_events(proj)
    if a.cards:
        cards(proj)
    if a.manifest:
        manifest(proj, a.project)
    if a.render:
        render(proj, a.dry_run, a.preview)

if __name__ == "__main__":
    main()
