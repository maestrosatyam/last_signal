#!/usr/bin/env bash
# Synthesize every SSML line for the audition voices with Amazon Polly.
#
# Needs an AWS session with Polly access (profile from $AWS_PROFILE, default "default").
# This script only calls polly:SynthesizeSpeech and
# sts:GetCallerIdentity; it never handles credentials itself.
#
# Usage:
#   bash film/tools/polly.sh              # dry run: prints the exact commands
#   bash film/tools/polly.sh --go         # synthesize (needs a valid session)
#   bash film/tools/polly.sh --go --voice v1_amy_gb_generative --line S3c
#
# Output: film/narration/out/<voice_key>/<line_id>.wav (mono, 24 kHz, 16-bit)
#         film/narration/out/<voice_key>/manifest.json (voice, engine, region, duration per line)
set -euo pipefail

PROFILE="${AWS_PROFILE:-default}"
REGION=us-east-1
FILM="$(cd "$(dirname "$0")/.." && pwd)"
GO=0; ONLY_VOICE=""; ONLY_LINE=""
while [[ $# -gt 0 ]]; do
  case "$1" in
    --go) GO=1 ;;
    --voice) ONLY_VOICE="$2"; shift ;;
    --line) ONLY_LINE="$2"; shift ;;
    *) echo "unknown arg $1" >&2; exit 2 ;;
  esac; shift
done

if [[ $GO -eq 1 ]]; then
  if ! aws sts get-caller-identity --profile "$PROFILE" --region "$REGION" >/dev/null 2>&1; then
    echo "NOT READY: no valid AWS session for profile '$PROFILE'. aws login --profile $PROFILE" >&2
    exit 3
  fi
fi

shopt -s nullglob
for vdir in "$FILM"/narration/v*_*/; do
  key="$(basename "$vdir")"
  [[ -n "$ONLY_VOICE" && "$key" != "$ONLY_VOICE" ]] && continue
  voice=$(python3 -c "import json,sys;print(json.load(open(sys.argv[1]))['VoiceId'])" "$vdir/voice.json")
  engine=$(python3 -c "import json,sys;print(json.load(open(sys.argv[1]))['Engine'])" "$vdir/voice.json")
  out="$FILM/narration/out/$key"; mkdir -p "$out"
  echo "== $key  VoiceId=$voice Engine=$engine Region=$REGION"
  manifest="["
  for ssml in "$vdir"/*.ssml; do
    id="$(basename "$ssml" .ssml)"
    [[ -n "$ONLY_LINE" && "$id" != "$ONLY_LINE" ]] && continue
    if grep -q '\[[A-Z0-9_ ]*\]' "$ssml"; then
      echo "   SKIP $id: unfilled slot $(grep -o '\[[A-Z0-9_ ]*\]' "$ssml" | tr '\n' ' ')"
      continue
    fi
    cmd=(aws polly synthesize-speech --profile "$PROFILE" --region "$REGION"
         --engine "$engine" --voice-id "$voice" --text-type ssml
         --text "file://$ssml" --output-format mp3 --sample-rate 24000
         "$out/$id.mp3")
    if [[ $GO -eq 0 ]]; then
      printf '   %q ' "${cmd[@]}"; echo
      continue
    fi
    "${cmd[@]}" >/dev/null
    nice -n 10 ffmpeg -nostdin -y -loglevel error -threads 2 -filter_threads 1 -i "$out/$id.mp3" -ac 1 -ar 24000 "$out/$id.wav"
    rm -f "$out/$id.mp3"
    dur=$(ffprobe -v error -show_entries format=duration -of csv=p=0 "$out/$id.wav")
    echo "   $id  ${dur}s"
    manifest+="{\"id\":\"$id\",\"voice\":\"$voice\",\"engine\":\"$engine\",\"region\":\"$REGION\",\"duration_s\":$dur,\"ssml\":\"narration/$key/$id.ssml\"},"
  done
  if [[ $GO -eq 1 ]]; then
    # Merge into the existing manifest by line id (a --line run must not drop the other lines).
    python3 - "$out/manifest.json" "${manifest%,}]" <<'PY'
import json, os, sys
path, new = sys.argv[1], json.loads(sys.argv[2])
old = json.load(open(path)) if os.path.exists(path) else []
by = {e["id"]: e for e in old}
by.update({e["id"]: e for e in new})
json.dump(sorted(by.values(), key=lambda e: e["id"]), open(path, "w"))
PY
  fi
done
[[ $GO -eq 0 ]] && echo "(dry run: nothing was sent to AWS; add --go after 'aws login --profile $PROFILE')"
