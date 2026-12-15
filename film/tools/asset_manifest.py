#!/usr/bin/env python3
"""Write film/ASSET-MANIFEST.md: every asset used by the final edit, its origin, licence and sha256.
    python3 film/tools/asset_manifest.py"""
import hashlib, json, os
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
P = lambda *a: os.path.join(ROOT, *a)
def h(p):
    if not os.path.exists(P(p)): return "MISSING"
    x = hashlib.sha256()
    with open(P(p), "rb") as f:
        for c in iter(lambda: f.read(1 << 20), b""): x.update(c)
    return x.hexdigest()[:16]
proj = json.load(open(P("film/tools/edit_project.json")))
rows = []
ORIGIN = {
 "plates/": ("ORIGINAL GRAPHIC", "film/tools/plates.py (PIL + ffmpeg), drawn for this film", "original (this project, repo licence)"),
 "cards/": ("ORIGINAL GRAPHIC", "film/tools/plates.py; text quoted from docs/IMPACT.md §7 / evidence run ids", "original (this project, repo licence)"),
 "CAP-03R": ("REPLAY", "host/web REPLAY at 1x (commit 60bd465) of evidence/runs/film-20261215T0830ZC1/C/raw.ndjson + static track record (film/captures/CAP-01R/replay-film-20261215T0830ZC1.ndjson), CDP screencast", "our capture"),
 "CAP-02R": ("REPLAY", "host/web REPLAY at 1x (commit 60bd465), bench view, of evidence/runs/film-20261215T0838ZA1/A/raw.ndjson + static track record, CDP screencast", "our capture"),
 "CAP-03": ("LIVE CAPTURE", "CDP screencast of host/web, live QNX run film-20261215T0830ZC1 (condition C)", "our capture"),
 "CAP-02": ("LIVE CAPTURE", "CDP screencast of host/web bench view, live QNX run film-20261215T0838ZA1 (baseline A)", "our capture"),
 "take_CAP-01": ("REPLAY + LIVE TERMINAL", "left: host/web REPLAY 1x of film-20261215T0834ZB3 raw.ndjson (film/captures/CAP-01R/take1); right: target pane script(1) recorded live in that run (film/captures/CAP-01/take3)", "our capture"),
 "CAP-05": ("LIVE TERMINAL", "script(1) of an ssh session on the QNX target, re-typeset by term_render.py", "our capture"),
 "CAP-06": ("LIVE TERMINAL (host)", "script(1) of host commands over evidence/runs/final-20261215T0741Z, re-typeset", "our capture"),
}
for s in proj["shots"]:
    k = next((k for k in ORIGIN if k in s["source"]), None)
    kind, origin, lic = ORIGIN.get(k, ("?", "?", "?"))
    rows.append("| %s | %.1f–%.1f | %s | `%s` | %s | %s | %s |" % (s["id"], s["tl_in"], s["tl_out"], kind, s["source"], h(s["source"]), origin, lic))
vo = json.load(open(P("film/narration/out/v2_stephen_us_generative/manifest.json")))
lines = json.load(open(P("film/narration/lines.json")))["lines"]
used = [l["id"] for l in lines if l.get("opening", proj["opening"]) == proj["opening"] and not l.get("pi_only")
        and (not l.get("s4_variant") or l["s4_variant"] == proj.get("s4_variant")) and l["id"] not in proj.get("drop_lines", [])]
vrows = ["| %s | `film/narration/out/v2_stephen_us_generative/%s.wav` | %s | %.2f s | Amazon Polly Stephen (generative, us-east-1); SSML `film/narration/v2_stephen_us_generative/%s.ssml` | Polly output, used under the AWS Service Terms |"
         % (e["id"], e["id"], h("film/narration/out/v2_stephen_us_generative/%s.wav" % e["id"]), e["duration_s"], e["id"]) for e in vo if e["id"] in used]
stems = sorted(f for f in os.listdir(P(proj["stems_dir"])) if f.endswith(".wav"))
srows = ["| `%s/%s` | %s | film/score/score.py (numpy synthesis, fixed seed, no samples) | original (this project) |" % (proj["stems_dir"], f, h(os.path.join(proj["stems_dir"], f))) for f in stems]
out = ["# LAST SIGNAL: asset manifest (final film)", "",
 "Every picture, voice and sound asset in `film/out/last-signal-final.mp4`. sha256 is truncated to 16 hex digits.",
 "Large files are gitignored (`film/out/`, `film/captures/`) and ship with the release bundle. No third-party music, stock footage, logos or fonts other than DejaVu (Bitstream Vera licence) are used.",
 "", "## Picture (per shot)", "", "| Shot | Film s | Kind | File | sha256 | Origin | Licence |", "|---|---|---|---|---|---|---|"] + rows + \
 ["", "## Narration", "", "| Line | File | sha256 | Length | Origin | Licence |", "|---|---|---|---|---|---|"] + vrows + \
 ["", "## Score and sound design", "", "| File | sha256 | Origin | Licence |", "|---|---|---|---|"] + srows + \
 ["", "## Captions", "", "`film/out/final/build/final/lastsignal.en.srt` (%s), generated from film/narration/lines.json by compose.py." % h("film/out/final/build/final/lastsignal.en.srt"),
  "", "## Fonts", "", "DejaVu Sans / Sans Mono (system package; Bitstream Vera + public-domain changes licence), used by plates, captions and the terminal re-typesetting. The product UI's own fonts appear inside captured frames only."]
open(P("film/ASSET-MANIFEST.md"), "w").write("\n".join(out) + "\n")
print("wrote film/ASSET-MANIFEST.md:", len(rows), "shots,", len(vrows), "VO lines,", len(srows), "stems")
