#!/usr/bin/env python3
"""LAST SIGNAL: original procedural score and sound design.

Written for this film (numpy only, no samples, no third-party audio), so every
sound is original and cleared. Python 3.8 + numpy:
    OMP_NUM_THREADS=1 /home/shivam/anaconda3/bin/python3 film/score/score.py --from 50 --to 100

Stems (stereo, 48 kHz, 16-bit WAV) go to film/score/stems/ (or stems_preview/ with --from/--to):
  mus_pad      sustained harmony (D minor → D major at the stop)
  mus_motif    felt-piano "signal" motif: D5-A4-F4 falling; resolves F#4-A4-D5 rising
  mus_pulse    low muted pulse (66 bpm) on the approach
  mus_tension  high close-interval tone that swells into the kill and then cuts
  mus_drone    low drone that re-enters after the silence, under the approach
  sfx_amb      designed cab rumble (level follows simulated speed; NOT recorded audio)
  sfx_joints   rail-joint rhythm for the ORIGINAL GRAPHIC opening only
  sfx_brake    a single brake-application cue at the real EB event
  sfx_tick     a soft UI tick (designed; the product UI is silent)
  glass        the high tone on the red point (opening and ending)
plus preview_mix.wav (rough balance, no narration, no loudness normalisation).

Timing comes from film/score/cues.json. Music follows the real events, never the reverse.
"""
import argparse, json, os, wave
import numpy as np

SR = 48000
HERE = os.path.dirname(os.path.abspath(__file__))
rng = np.random.RandomState(20261216)

def midi(m):
    return 440.0 * 2 ** ((m - 69) / 12.0)

NOTE = {n: i for i, n in enumerate("C C# D D# E F F# G G# A A# B".split())}
def m(name):  # "D5", "F#4", "Bb2"
    name = name.replace("Bb", "A#").replace("Eb", "D#")
    return 12 * (int(name[-1]) + 1) + NOTE[name[:-1]]

# ---------------------------------------------------------------- timeline
class Stem:
    def __init__(self, t0, t1):
        self.t0, self.n = t0, int(round((t1 - t0) * SR))
        self.buf = np.zeros((2, self.n), dtype=np.float32)

    def add(self, sig, t, pan=0.0, gain=1.0):
        """Mix mono sig starting at film time t (seconds); equal-power pan -1..1."""
        i = int(round((t - self.t0) * SR))
        a, b = max(0, i), min(self.n, i + len(sig))
        if b <= a:
            return
        s = sig[a - i:b - i] * gain
        self.buf[0, a:b] += (s * np.sqrt((1 - pan) / 2)).astype(np.float32)
        self.buf[1, a:b] += (s * np.sqrt((1 + pan) / 2)).astype(np.float32)

    def gate(self, t_from, t_to, fade=0.008):
        """Hard silence between t_from and t_to (with a click-free micro-fade)."""
        a = int(round((t_from - self.t0) * SR)); b = int(round((t_to - self.t0) * SR))
        f = int(fade * SR)
        a0, b0 = max(0, a), min(self.n, b)
        if b0 > a0:
            self.buf[:, a0:b0] = 0
        if 0 < a <= self.n:
            lo = max(0, a - f); self.buf[:, lo:a] *= np.linspace(1, 0, a - lo, dtype=np.float32)

def tvec(d):
    return np.arange(int(d * SR)) / SR

def env_asr(n, att, rel, total):
    e = np.ones(len(n))
    e = np.minimum(e, n / max(att, 1e-4))
    e = np.minimum(e, np.clip((total - n) / max(rel, 1e-4), 0, 1))
    return e

# ---------------------------------------------------------------- filters (FFT, numpy-only)
def fft_filter(x, lo=None, hi=None, tilt=0.0):
    """Band-limit x with smooth (log-sigmoid) edges; tilt = dB/octave slope above 100 Hz."""
    n = len(x); F = 1 << (n - 1).bit_length()
    X = np.fft.rfft(x, F); f = np.fft.rfftfreq(F, 1 / SR); f[0] = 1e-3
    g = np.ones_like(f)
    if lo: g *= 1 / (1 + (lo / f) ** 4)
    if hi: g *= 1 / (1 + (f / hi) ** 4)
    if tilt: g *= (np.maximum(f, 100) / 100) ** (tilt / 6.02)
    return np.fft.irfft(X * g, F)[:n]

def noise(d, lo=None, hi=None, tilt=0.0):
    return fft_filter(rng.standard_normal(int(d * SR)), lo, hi, tilt)

def make_ir(d=2.6, decay=2.4):
    n = tvec(d)
    ir = rng.standard_normal(len(n)) * np.exp(-n * decay)
    ir = fft_filter(ir, lo=120, hi=5000, tilt=-1.5)
    ir[: int(0.012 * SR)] = 0  # pre-delay
    return ir / np.sqrt((ir ** 2).sum())

IR = None
def reverb(stem, wet):
    global IR
    if IR is None:
        IR = make_ir()
    for c in range(2):
        x = stem.buf[c].astype(np.float64); n = len(x) + len(IR)
        F = 1 << (n - 1).bit_length()
        y = np.fft.irfft(np.fft.rfft(x, F) * np.fft.rfft(IR, F), F)[: len(x)]
        stem.buf[c] = (x + wet * y).astype(np.float32)

# ---------------------------------------------------------------- instruments
def pad_note(mm, d, att=2.0, rel=2.5):
    n = tvec(d + rel); out = np.zeros(len(n)); f0 = midi(mm)
    lfo = 1 + 0.25 * np.sin(2 * np.pi * 0.11 * n + rng.uniform(0, 6))
    for det in (-0.07, 0.0, 0.08):
        f = f0 * 2 ** (det / 12)
        for k in range(1, 7):
            amp = 1.0 / k ** 2.1 * (lfo if k > 2 else 1)
            out += amp * np.sin(2 * np.pi * f * k * n + rng.uniform(0, 6))
    return out * env_asr(n, att, rel, d + rel) / 3.0

def pad(stem, notes, t, d, gain=0.05, pan=0.0):
    for i, nm in enumerate(notes):
        stem.add(pad_note(m(nm), d), t, pan=pan + (-0.3 + 0.6 * i / max(1, len(notes) - 1)) * 0.5, gain=gain)

def felt(mm, d=3.5, vel=1.0):
    """Soft felt-piano: slightly inharmonic partials, faster decay up the series, soft hammer."""
    n = tvec(d); f0 = midi(mm); B = 0.00035; out = np.zeros(len(n))
    for k in range(1, 10):
        fk = f0 * k * np.sqrt(1 + B * k * k)
        if fk > 9000:
            break
        out += (1.0 / k ** 1.6) * np.exp(-n * (0.9 + 0.55 * k * (0.6 + 0.4 * vel))) * np.sin(2 * np.pi * fk * n)
    ham = fft_filter(rng.standard_normal(int(0.03 * SR)), lo=200, hi=1800) * np.exp(-tvec(0.03) * 120)
    out[: len(ham)] += 0.08 * ham
    return out * np.minimum(1, n / 0.006) * vel

def glass(mm, d, att=0.9):
    n = tvec(d); f = midi(mm)
    s = np.sin(2 * np.pi * f * n) + 0.18 * np.sin(2 * np.pi * 2.756 * f * n) * np.exp(-n * 1.5)
    return s * env_asr(n, att, min(1.6, d / 2), d)

def thump(d=0.45, f_hi=78, f_lo=44):
    n = tvec(d); f = f_lo + (f_hi - f_lo) * np.exp(-n * 22)
    ph = 2 * np.pi * np.cumsum(f) / SR
    return np.sin(ph) * np.exp(-n * 7.5) * np.minimum(1, n / 0.003)

def tension(notes, d):
    n = tvec(d); out = np.zeros(len(n))
    for nm in notes:
        f = midi(m(nm)); vib = 0.0025 * np.sin(2 * np.pi * 4.6 * n + rng.uniform(0, 6)) * np.minimum(1, n / 3)
        ph = 2 * np.pi * np.cumsum(f * (1 + vib)) / SR
        out += np.sin(ph) + 0.12 * np.sin(2 * ph)
    rise = (np.clip(n / d, 0, 1)) ** 2.2  # swells into the cut
    return out * rise / len(notes)

def drone(d, base="D2"):
    n = tvec(d); f = midi(m(base))
    s = np.sin(2 * np.pi * f * n) + 0.5 * np.sin(2 * np.pi * 1.5 * f * n + 1) + 0.25 * np.sin(2 * np.pi * 2 * f * n)
    s += 0.6 * noise(d, lo=70, hi=260) * (1 + 0.4 * np.sin(2 * np.pi * 0.07 * n))
    return s * env_asr(n, 3.0, 2.5, d)

def joint_clack(vel=1.0):
    d = 0.16; n = tvec(d)
    c = noise(d, lo=600, hi=3200) * np.exp(-n * 55) * 0.5 + thump(d, 120, 70) * 0.8
    return c * vel

def brake_cue():
    """Single application: valve 'tsch' (shaped noise), a low mechanical set, then a falling hiss."""
    d = 3.2; n = tvec(d)
    hiss = noise(d, lo=1400, hi=7500, tilt=-1.0)
    env = np.minimum(1, n / 0.025) * (0.35 + 0.65 * np.exp(-n * 3.0)) * np.clip((d - n) / 2.0, 0, 1) ** 1.5
    set_ = thump(0.6, 95, 52) * 1.4
    out = 0.55 * hiss * env
    out[: len(set_)] += set_
    return out

def ui_tick():
    n = tvec(0.03)
    return (np.sin(2 * np.pi * 1850 * n) + 0.35 * np.sin(2 * np.pi * 3700 * n)) * np.exp(-n * 160) * np.minimum(1, n / 0.0008)

# ---------------------------------------------------------------- the cue plan
def compose(c, t0, t1, speed_csv=None):
    E = {k: v["t"] for k, v in c["events"].items()}
    S = c["sections"]; end = c["end"]
    st = {k: Stem(t0, t1) for k in
          ["mus_pad", "mus_motif", "mus_pulse", "mus_tension", "mus_drone", "glass",
           "sfx_amb", "sfx_joints", "sfx_brake", "sfx_tick"]}

    # --- S0 opening B: joints slowing, one low fifth, the red point's glass tone, 0.5 s silence before the cut
    t, v = 0.3, 30.0
    while t < 8.6:
        st["sfx_joints"].add(joint_clack(0.8), t, pan=-0.1, gain=0.10)
        st["sfx_joints"].add(joint_clack(0.6), t + 2.6 / v, pan=0.1, gain=0.08)
        t += 25.0 / v; v = max(18.0, v - 1.4)
    pad(st["mus_pad"], ["D2", "A2"], 3.0, 6.6, gain=0.06)
    st["glass"].add(glass(m("A5"), 4.0), 6.6, pan=0.0, gain=0.035)
    for k in st.values():
        k.gate(10.5, 11.0)

    # --- S1 stakes: sparse minor harmony under the VO
    prog1 = [["D3", "F3", "A3", "E4"], ["Bb2", "D3", "F3", "A3"], ["G2", "Bb2", "D3", "A3"], ["A2", "D3", "E3", "A3"]]
    for i, ch in enumerate(prog1):
        pad(st["mus_pad"], ch, S["S1"][0] + 0.2 + 6.0 * i, 6.0, gain=0.045)

    # --- S2 product: the signal motif (falling) in the gaps; the pulse starts on "twenty times a second"
    for i, ch in enumerate([["D3", "F3", "A3", "E4"], ["Bb2", "F3", "A3", "D4"], ["G2", "D3", "A3", "Bb3"]]):
        pad(st["mus_pad"], ch, S["S2"][0] + 6.5 * i, 6.5, gain=0.045)
    for t, seq in [(S["S2"][0] + 0.4, ["D5", "A4", "F4"]), (S["S2"][0] + 13.0, ["D5", "A4", "F4", "E4"])]:
        for j, nm in enumerate(seq):
            st["mus_motif"].add(felt(m(nm), vel=0.8), t + 0.62 * j, pan=0.15 * (j - 1), gain=0.07)
    beat = 60.0 / 66
    t = S["S2"][0] + 9.6
    while t < E["kill_dmi"] - 0.05:
        g = 0.10 + 0.10 * np.clip((t - E["take_start"]) / max(1.0, E["kill_dmi"] - E["take_start"]), 0, 1)
        st["mus_pulse"].add(thump(), t, gain=g)
        t += beat

    # --- S3 take: tension swells into the kill, then EVERYTHING musical cuts on the kill frame
    pad(st["mus_pad"], ["A2", "E3", "Bb3", "D4"], E["take_start"], E["kill_dmi"] - E["take_start"] + 2.0, gain=0.05)
    st["mus_tension"].add(tension(["E5", "F5"], E["kill_dmi"] - E["take_start"] + 0.5), E["take_start"], gain=0.03)
    for k in ["mus_pad", "mus_motif", "mus_pulse", "mus_tension", "mus_drone", "glass"]:
        st[k].gate(E["kill_dmi"], E["stress_on"])
    # after the stress starts: a low drone and a soft, slower pulse on the approach, stopping at EB
    st["mus_drone"].add(drone(E["standstill"] - E["stress_on"] + 2.0), E["stress_on"], gain=0.05)
    t = E["stress_on"] + 1.5
    while t < E["eb"] - 0.1:
        st["mus_pulse"].add(thump(), t, gain=0.12)
        t += 60.0 / 60
    st["sfx_brake"].add(brake_cue(), E["eb"], gain=0.30)
    # the stop resolves: rising motif into D major
    st["mus_motif"].add(felt(m("F#4"), 4.0, 0.7), E["standstill"] + 0.05, pan=-0.15, gain=0.07)
    st["mus_motif"].add(felt(m("A4"), 4.0, 0.7), E["standstill"] + 0.70, gain=0.07)
    st["mus_motif"].add(felt(m("D5"), 5.0, 0.8), E["standstill"] + 1.40, pan=0.15, gain=0.075)
    # D-major pad from the stop to 4 s after the DMI is back; if the DMI came back mid-approach (restart
    # variant b), hold it to the end of S4 instead (a negative length would silently drop the pad).
    pad_end = max(E["dmi_reconnect"] + 4.0, S["S4"][1])
    pad(st["mus_pad"], ["D3", "F#3", "A3", "E4"], E["standstill"] + 0.05, pad_end - E["standstill"], gain=0.05)

    # designed cab rumble: level follows simulated speed (provisional linear brake unless --speed-csv)
    a0, a1 = max(t0, 11.0 if c.get("opening") == "B" else 0.0), min(t1, S["S4"][1])
    if a1 > a0:
        dur = a1 - a0; n = tvec(dur); tt = a0 + n
        if speed_csv:
            arr = np.loadtxt(speed_csv, delimiter=",", skiprows=1)  # film_time_s, speed_mps
            spd = np.interp(tt, arr[:, 0], arr[:, 1])
        else:
            v0 = c["speed_profile"]["v0_mps"]
            spd = np.where(tt < E["eb"], v0, v0 * np.clip(1 - (tt - E["eb"]) / (E["standstill"] - E["eb"]), 0, 1))
            spd = np.where(tt < E["take_start"], v0 * 0.6, spd)
        lvl = 0.25 + 0.75 * (spd / max(1e-3, spd.max()))
        rum = noise(dur, lo=28, hi=320, tilt=-3) + 0.15 * noise(dur, lo=1500, hi=6000)
        st["sfx_amb"].add(rum * lvl * env_asr(n, 1.5, 1.5, dur), a0, gain=0.08)

    # --- S5 proof: steady, light; S6 thins; S7 last motif and the resolving chord through the card
    prog5 = [["D3", "F#3", "A3", "E4"], ["B2", "D3", "F#3", "A3"], ["G2", "B2", "D3", "F#3"], ["A2", "D3", "E3", "A3"]]
    for i, ch in enumerate(prog5):
        pad(st["mus_pad"], ch, S["S5"][0] + 7.5 * i, 7.5, gain=0.04)
    pad(st["mus_pad"], ["D3", "A3"], S["S6"][0], S["S6"][1] - S["S6"][0], gain=0.04)
    for i, ch in enumerate([["Bb2", "D3", "F3", "A3"], ["D3", "F#3", "A3", "E4"]]):
        pad(st["mus_pad"], ch, S["S7"][0] + 4.5 * i, 4.5 if i == 0 else end - S["S7"][0] - 4.5, gain=0.045)
    tlast = S["S7"][1] - 0.6
    for j, nm in enumerate(["F#4", "A4", "D5"]):
        st["mus_motif"].add(felt(m(nm), 5.0, 0.75), tlast + 0.7 * j, pan=0.15 * (j - 1), gain=0.075)
    st["glass"].add(glass(m("A5"), 5.0, att=1.5), S["S7"][0], gain=0.025)

    for t in c["ui_ticks"]:
        st["sfx_tick"].add(ui_tick(), t, gain=0.05)

    for k, w in [("mus_pad", 0.35), ("mus_motif", 0.45), ("glass", 0.5), ("mus_pulse", 0.12), ("mus_tension", 0.3)]:
        reverb(st[k], w)
    # The silence must survive the reverb tails: re-gate after reverb.
    for k in ["mus_pad", "mus_motif", "mus_pulse", "mus_tension", "glass"]:
        st[k].gate(E["kill_dmi"], E["stress_on"])
    # final fade over the end card
    for k in st.values():
        a = int(round((end - 2.0 - t0) * SR)); b = int(round((end - t0) * SR))
        if a < k.n:
            a0 = max(0, a); fade = np.linspace(1, 0, b - a) ** 1.5
            k.buf[:, a0:min(k.n, b)] *= fade[a0 - a:min(k.n, b) - a].astype(np.float32)
            k.buf[:, min(k.n, b):] = 0
    return st

def write_wav(path, buf, scale):
    x = np.clip(buf * scale, -1, 1)
    inter = np.empty(2 * x.shape[1], dtype=np.int16)
    inter[0::2] = (x[0] * 32767).astype(np.int16); inter[1::2] = (x[1] * 32767).astype(np.int16)
    with wave.open(path, "wb") as w:
        w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR); w.writeframes(inter.tobytes())

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cues", default=os.path.join(HERE, "cues.json"))
    ap.add_argument("--from", dest="t0", type=float, default=None)
    ap.add_argument("--to", dest="t1", type=float, default=None)
    ap.add_argument("--speed-csv", help="film_time_s,speed_mps from the run's truth trace (S3 rumble)")
    ap.add_argument("--out", default=None)
    a = ap.parse_args()
    c = json.load(open(a.cues))
    preview = a.t0 is not None or a.t1 is not None
    t0 = a.t0 if a.t0 is not None else 0.0
    t1 = a.t1 if a.t1 is not None else c["end"]
    out = a.out or os.path.join(HERE, "stems_preview" if preview else "stems")
    os.makedirs(out, exist_ok=True)
    st = compose(c, t0, t1, a.speed_csv)
    mix = sum(s.buf for s in st.values())
    # one global scale for every stem keeps the stems summing exactly to the mix
    scale = 0.7 / max(1e-6, float(np.abs(mix).max()))
    for k, s in st.items():
        write_wav(os.path.join(out, k + ".wav"), s.buf, scale)
    write_wav(os.path.join(out, "preview_mix.wav"), mix, scale)
    E = c["events"]
    meta = {"window_s": [t0, t1], "scale": scale, "cues": a.cues,
            "provisional_events": sorted(k for k, v in E.items() if v.get("provisional")),
            "stems": sorted(st)}
    json.dump(meta, open(os.path.join(out, "render.json"), "w"), indent=1)
    print("rendered %d stems, %.1f-%.1f s -> %s" % (len(st), t0, t1, out))

if __name__ == "__main__":
    main()
