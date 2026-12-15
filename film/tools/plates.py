#!/usr/bin/env python3
"""ORIGINAL GRAPHIC plates and cards for LAST SIGNAL (numpy-free; PIL + ffmpeg).

    python3 film/tools/plates.py --out film/out/rehearsal/build [--rehearsal]

Draft quality: flat illustration, no photoreal, no faces, no logos (CREATIVE-REVIEW-1 §1).
Opening B with the review's fixes: windows on screen from frame 0, red point >= 24 px across
with a halo, "LAST SIGNAL" title fading in under the red point at film 9-11 s.
Cards quote only docs/IMPACT.md §7 text. Nothing here imitates product UI.
With --rehearsal, every evidence-driven graphic is drawn as an explicit placeholder (no numbers).
Encodes run under nice -n 10, ffmpeg -threads 2 -filter_threads 1 (laptop thermal policy).
"""
import argparse, math, os, subprocess
from PIL import Image, ImageDraw, ImageFilter, ImageFont

W, H, FPS = 1920, 1080, 30
FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans%s.ttf"
F = lambda px, b=False: ImageFont.truetype(FONT % ("-Bold" if b else ""), px)
BG = (8, 11, 18); WARM = (255, 196, 120); RED = (235, 40, 40)

def encode(frames_fn, n, out):
    cmd = ["taskset", "-c", "0", "nice", "-n", "10", "ffmpeg", "-nostdin", "-y", "-loglevel", "error", "-filter_threads", "1",
           "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", "%dx%d" % (W, H), "-r", str(FPS), "-i", "-",
           "-threads", "1", "-c:v", "libx264", "-x264-params", "threads=1", "-preset", "veryfast", "-crf", "16", "-pix_fmt", "yuv420p", out]
    p = subprocess.Popen(cmd, stdin=subprocess.PIPE)
    for i in range(n):
        p.stdin.write(frames_fn(i / FPS).tobytes())
    p.stdin.close(); p.wait()
    if p.returncode:
        raise SystemExit("ffmpeg failed: " + out)

def spaced(d, xy, text, font, fill, spacing=0.18, anchor_center=True):
    widths = [d.textlength(c, font=font) for c in text]
    total = sum(widths) + spacing * font.size * (len(text) - 1)
    x = xy[0] - total / 2 if anchor_center else xy[0]
    for c, w in zip(text, widths):
        d.text((x, xy[1]), c, font=font, fill=fill); x += w + spacing * font.size

# ---------------------------------------------------------------- opening B plates
def carriage_frame(t):
    img = Image.new("RGB", (W, H), BG); d = ImageDraw.Draw(img)
    # pan distance: decelerating (joints slow from 30 to 18 m/s in the score)
    x = 520 * t - 28 * t * t
    for i in range(40):                       # far lights, slow layer
        lx = (i * 157 - x * 0.15) % (W + 200) - 100
        d.ellipse([lx, 300 + (i * 37) % 60, lx + 4, 304 + (i * 37) % 60], fill=(70, 80, 110))
    d.rectangle([0, 360, W, 730], fill=(24, 28, 38))           # carriage body
    d.rectangle([0, 730, W, 760], fill=(14, 16, 22))
    pitch, cw = 230, 7                                          # window pitch, windows per carriage
    first = int(x // pitch) - 2
    for k in range(first, first + W // pitch + 4):
        wx = k * pitch - x + 120
        if k % cw == cw - 1:                                    # carriage gap
            d.rectangle([wx - 10, 360, wx + 70, 760], fill=BG); continue
        d.rounded_rectangle([wx, 440, wx + 160, 580], 14, fill=WARM)
        seat = (k * 7919) % 5                                   # flat silhouettes, no faces
        sil = (150, 98, 52)
        if seat in (0, 1, 3):
            cx = wx + 50 + (k % 3) * 30
            lean = 10 if seat == 3 else 0
            d.ellipse([cx - 16 + lean, 478, cx + 16 + lean, 512], fill=sil)
            d.rounded_rectangle([cx - 34, 512, cx + 34, 580], 18, fill=sil)
        if seat == 1:
            d.rectangle([wx + 96, 520, wx + 140, 548], fill=sil)     # a book
    for i in range(6):                        # near posts, fast layer
        px = (i * 420 - x * 1.8) % (W + 400) - 200
        d.rectangle([px, 0, px + 26, H], fill=(4, 5, 9))
    return img

def cab_frame(t, title=True):
    z = 1.0 + 0.016 * t                                          # slow push
    img = Image.new("RGB", (W, H), (6, 8, 14)); d = ImageDraw.Draw(img)
    vx, vy = W / 2, 470
    d.rectangle([0, vy, W, H], fill=(10, 12, 16))
    for s in (-1, 1):                                           # rails converge on the signal
        d.line([(vx + s * 6, vy + 8), (vx + s * 520 * z, H)], fill=(60, 64, 74), width=5)
    for i in range(1, 14):
        yy = vy + 8 + (H - vy) * (i / 14) ** 2.2
        hw = 6 + 514 * z * ((yy - vy) / (H - vy))
        d.line([(vx - hw * 1.2, yy), (vx + hw * 1.2, yy)], fill=(26, 28, 34), width=3)
    halo = Image.new("RGB", (W, H), (0, 0, 0)); hd = ImageDraw.Draw(halo)
    r = 15 * z                                                   # core >= 30 px across
    hd.ellipse([vx - 4 * r, vy - 60 - 4 * r, vx + 4 * r, vy - 60 + 4 * r], fill=(120, 14, 14))
    halo = halo.filter(ImageFilter.GaussianBlur(28))
    img = ImageChops_add(img, halo)
    d = ImageDraw.Draw(img)
    d.ellipse([vx - r, vy - 60 - r, vx + r, vy - 60 + r], fill=RED)
    d.polygon([(0, 0), (260, 0), (120, H), (0, H)], fill=(2, 3, 6))      # cab pillars
    d.polygon([(W, 0), (W - 260, 0), (W - 120, H), (W, H)], fill=(2, 3, 6))
    d.rectangle([0, 0, W, 60], fill=(2, 3, 6)); d.rectangle([0, H - 110, W, H], fill=(2, 3, 6))
    if title and t >= 2.5:                                       # film 9.0 s: product name for mute viewers
        a = min(1.0, (t - 2.5) / 0.6)
        spaced(d, (W / 2, 610), "LAST SIGNAL", F(58, True), tuple(int(230 * a) for _ in range(3)), 0.32)
    return img

def ImageChops_add(a, b):
    from PIL import ImageChops
    return ImageChops.add(a, b)

# ---------------------------------------------------------------- diagrams and cards
def track_base(label=None):
    img = Image.new("RGB", (W, H), BG); d = ImageDraw.Draw(img)
    d.line([(120, 640), (W - 120, 640)], fill=(90, 96, 110), width=6)
    sx = 1240                                                    # signal head position
    d.line([(sx, 640), (sx, 470)], fill=(150, 155, 165), width=6)
    d.rounded_rectangle([sx - 34, 380, sx + 34, 480], 16, fill=(20, 22, 28), outline=(150, 155, 165), width=4)
    d.ellipse([sx - 20, 408, sx + 20, 448], fill=RED)
    if label:
        spaced(d, (W / 2, 160), label, F(46, True), (235, 235, 240), 0.14)
    return img, d, sx

def diagram_spad():
    img, d, sx = track_base("SIGNAL PASSED AT DANGER")
    d.rounded_rectangle([sx + 60, 600, sx + 380, 628], 10, fill=(225, 225, 230))   # train already past
    d.polygon([(sx + 380, 600), (sx + 420, 614), (sx + 380, 628)], fill=(225, 225, 230))
    d.text((sx + 60, 660), "train", font=F(30), fill=(160, 165, 175))
    return img

def diagram_box():
    img, d, sx = track_base()
    d.rounded_rectangle([sx - 700, 600, sx - 380, 628], 10, fill=(225, 225, 230))
    d.polygon([(sx - 380, 600), (sx - 340, 614), (sx - 380, 628)], fill=(225, 225, 230))
    d.rounded_rectangle([sx - 640, 470, sx - 360, 560], 12, outline=(120, 200, 255), width=4)
    d.text((sx - 625, 488), "train-protection", font=F(28, True), fill=(160, 215, 255))
    d.text((sx - 625, 522), "computer", font=F(28, True), fill=(160, 215, 255))
    return img

def diagram_stop(rehearsal):
    img, d, sx = track_base()
    if rehearsal:   # the bar's position must come from evidence; never invented
        d.rounded_rectangle([sx - 620, 596, sx - 60, 632], 10, outline=(255, 210, 90), width=3)
        d.text((sx - 600, 600), "⟦stop position from evidence⟧", font=F(26, True), fill=(255, 210, 90))
        d.text((120, 700), "PLACEHOLDER: drawn by code from evidence/runs/<film take>/summary.json:stop_margin_m",
               font=F(24), fill=(200, 170, 90))
    d.text((120, 960), "SIMULATED · RUN ⟦RUN_ID⟧", font=F(26), fill=(150, 155, 165))
    return img

def card(lines, credit):
    img = Image.new("RGB", (W, H), BG); d = ImageDraw.Draw(img)
    y = 380
    for txt, px, b, col in lines:
        w = d.textlength(txt, font=F(px, b)); d.text(((W - w) / 2, y), txt, font=F(px, b), fill=col); y += px * 1.45
    w = d.textlength(credit, font=F(26)); d.text(((W - w) / 2, y + 40), credit, font=F(26), fill=(130, 135, 145))
    return img

def slate(title, sub):
    img = Image.new("RGB", (W, H), (16, 14, 6)); d = ImageDraw.Draw(img)
    d.rectangle([60, 60, W - 60, H - 60], outline=(255, 210, 90), width=4)
    for i, (t, px, b) in enumerate([(title, 54, True)] + [(s, 32, False) for s in sub]):
        w = d.textlength(t, font=F(px, b)); d.text(((W - w) / 2, 380 + i * 80 + (30 if i else 0)), t, font=F(px, b),
                                                   fill=(255, 220, 120) if i == 0 else (220, 210, 180))
    return img

def end_card(run_id="⟦RUN_ID⟧"):
    img = Image.new("RGB", (W, H), (4, 5, 8)); d = ImageDraw.Draw(img)
    spaced(d, (W / 2, 360), "LAST SIGNAL", F(84, True), (240, 240, 245), 0.3)
    for i, (t, px, col) in enumerate([("Onboard train protection on QNX 8.0", 40, (210, 214, 222)),
                                      ("github.com/maestrosatyam/DevPost-QNXGlobal-2026", 32, (160, 200, 255)),
                                      ("Simulated track and train · QNX software real · QNX 8.0 on QEMU · Run " + run_id, 26, (140, 145, 155))]):
        w = d.textlength(t, font=F(px)); d.text(((W - w) / 2, 520 + i * 75), t, font=F(px), fill=col)
    return img

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True); ap.add_argument("--rehearsal", action="store_true"); ap.add_argument("--run-id", default="⟦RUN_ID⟧")
    a = ap.parse_args()
    pl, cd = os.path.join(a.out, "plates"), os.path.join(a.out, "cards")
    os.makedirs(pl, exist_ok=True); os.makedirs(cd, exist_ok=True)
    diagram_spad().save(os.path.join(pl, "diagram_spad.png"))
    diagram_box().save(os.path.join(pl, "diagram_spad_box.png"))
    diagram_stop(a.rehearsal).save(os.path.join(pl, "diagram_stop.png"))
    cab_frame(4.6, title=False).save(os.path.join(pl, "red_point_end.png"))
    # IMPACT §7 lines 1-2. G-1: the Chatsworth credit names the report only (no PTC sentence).
    card([("≈ 2,300 a year", 96, True, (245, 245, 250)),
          ("signals passed at danger · EU railways · 2020–2024 average", 34, False, (200, 205, 215))],
         "Source: ERA, Report on Railway Safety and Interoperability in the EU 2026").save(os.path.join(cd, "card_impact_1.png"))
    card([("Chatsworth, California · 2008", 70, True, (245, 245, 250)),
          ("25 killed", 70, True, (245, 245, 250))],
         "Source: NTSB RAR-10/01").save(os.path.join(cd, "card_impact_2.png"))
    end_card(a.run_id).save(os.path.join(cd, "end_card.png"))
    if a.rehearsal:
        slate("⟦CAP-05 · QNX target identity⟧", ["lsrun banner with RUN ID, then uname -a (QNX 8.0.0 x86_64)",
              "awaiting QNX SDP 8.0 install · placeholder holds the slot length"]).save(os.path.join(pl, "slate_CAP-05.png"))
        slate("⟦CAP-06 · evidence terminal⟧", ["head of cycles.csv, jq of summary.json (run B)",
              "awaiting evidence/runs/<B> · placeholder holds the slot length"]).save(os.path.join(pl, "slate_CAP-06.png"))
        slate("⟦ARCHITECTURE CARD⟧", []).save(os.path.join(pl, "slate_arch.png"))
    encode(carriage_frame, int(7.0 * FPS), os.path.join(pl, "plate_carriage.mp4"))
    encode(cab_frame, int(5.0 * FPS), os.path.join(pl, "plate_cab.mp4"))
    print("plates ->", a.out)

if __name__ == "__main__":
    main()
