#!/usr/bin/env python3
"""Render Amazon Polly SSML for each audition voice from film/narration/lines.json.

Usage:  python3 film/tools/make_ssml.py [--opening A|B] [--pi] [--facts film/tools/facts.json]

- Writes film/narration/<voice_key>/<line_id>.ssml for every line in use.
- Only uses tags the Polly generative engine fully supports (speak, p, s, break, sub);
  <prosody rate> is wrapped around whole sentences only (generative restriction,
  https://docs.aws.amazon.com/polly/latest/dg/prosody-tag.html).
- If --facts is given, [SLOT] markers are filled from that JSON ({"SLOT": "value"});
  facts.json must itself cite the evidence path for every value (see compose.py).
  Unfilled slots are left in place; polly.sh refuses to synthesize such files.
"""
import argparse, json, os, re

HERE = os.path.dirname(os.path.abspath(__file__))
FILM = os.path.dirname(HERE)

# Audition voices. Both generative, both available in us-east-1 (checked against
# https://docs.aws.amazon.com/polly/latest/dg/generative-voices.html on 2026-12-14).
VOICES = {
    "v1_amy_gb_generative":     {"VoiceId": "Amy",     "Engine": "generative", "LanguageCode": "en-GB", "rate": "96%"},
    "v2_stephen_us_generative": {"VoiceId": "Stephen", "Engine": "generative", "LanguageCode": "en-US", "rate": "94%"},
}

# Pronunciation substitutions (applied to text outside SSML tags).
SUBS = [
    (r"\bQNX 8\.0\b", '<sub alias="Q N X eight">QNX 8.0</sub>'),
    (r"\bQNX\b(?![^<]*</sub>)", '<sub alias="Q N X">QNX</sub>'),
    (r"\bLAST SIGNAL\b", "Last Signal"),
    (r"\b2012\b", '<sub alias="twenty twelve">2012</sub>'),
    (r"\bRaspberry Pi 5\b", '<sub alias="Raspberry Pie five">Raspberry Pi 5</sub>'),
]

def esc(t):
    return t.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")

def to_ssml(text, rate):
    t = esc(text)
    for pat, rep in SUBS:
        t = re.sub(pat, rep, t)
    # Colon = a held beat; sentence ends become <s> with a short gap.
    t = t.replace(": ", ': <break time="350ms"/>')
    sentences = [x.strip() for x in re.split(r"(?<=[.!?])\s+", t) if x.strip()]
    body = '<break time="250ms"/>'.join(f"<s>{s}</s>" for s in sentences)
    return f'<speak><prosody rate="{rate}">{body}</prosody></speak>\n'

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--opening", choices=["A", "B"])
    ap.add_argument("--pi", action="store_true", help="include the Pi-only line P7")
    ap.add_argument("--all-openings", action="store_true", help="render A and B (for the blind review)")
    ap.add_argument("--facts", help="JSON of SLOT -> value (values must come from evidence/ or docs/IMPACT.md)")
    a = ap.parse_args()
    doc = json.load(open(os.path.join(FILM, "narration", "lines.json")))
    opening = a.opening or doc["opening_in_use"]
    facts = {}
    if a.facts:
        facts = {k: v["value"] if isinstance(v, dict) else v for k, v in json.load(open(a.facts)).items()}
    n_files, unfilled = 0, set()
    for key, v in VOICES.items():
        out = os.path.join(FILM, "narration", key)
        os.makedirs(out, exist_ok=True)
        for ln in doc["lines"]:
            if "opening" in ln and not a.all_openings and ln["opening"] != opening:
                continue
            if ln.get("pi_only") and not a.pi:
                continue
            text = ln["text"]
            for k, val in facts.items():
                text = text.replace(f"[{k}]", str(val))
            unfilled.update(re.findall(r"\[([A-Z0-9_ ]+)\]", text))
            with open(os.path.join(out, ln["id"] + ".ssml"), "w") as f:
                f.write(to_ssml(text, v["rate"]))
            n_files += 1
        with open(os.path.join(out, "voice.json"), "w") as f:
            json.dump({"VoiceId": v["VoiceId"], "Engine": v["Engine"], "LanguageCode": v["LanguageCode"],
                       "Region": "us-east-1", "rate": v["rate"]}, f, indent=1)
    print(f"wrote {n_files} SSML files for {len(VOICES)} voices (opening {opening if not a.all_openings else 'A+B'})")
    if unfilled:
        print("UNFILLED SLOTS (polly.sh will refuse these lines):", ", ".join(sorted(unfilled)))

if __name__ == "__main__":
    main()
