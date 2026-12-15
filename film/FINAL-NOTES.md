# LAST SIGNAL: final film notes

Output: `film/out/last-signal-final.mp4` (gitignored, delivered with the release bundle). Rendered
2026-12-15 by `film/tools/compose.py --held-lock --render` from `film/tools/edit_project.json`.
Measured values for the export are in the "Export" section below. Nothing has been published.

## What every shot is

Three kinds of picture. **LIVE**: browser frames recorded while QNX was running, fed by the target.
**REPLAY**: the recorded stream played back at 1×. **ORIGINAL GRAPHIC**: drawn for the film by
`film/tools/plates.py`, never imitating product UI.

| Shot | Film time | Kind | Source |
|---|---|---|---|
| SH01–SH04 | 0:00–0:11 | ORIGINAL GRAPHIC | `plates.py`: carriage plate, cab plate with the red point and the `LAST SIGNAL` title |
| SH05, SH07 | 0:11–0:15, 0:27–0:34 | ORIGINAL GRAPHIC | "Signal passed at danger" diagram; train-protection-computer diagram |
| SH06a/b | 0:15–0:27 | ORIGINAL GRAPHIC | Impact cards quoting `docs/IMPACT.md` §7: ERA 2026 (≈ 2,300 a year); Chatsworth 2008 (credit "NTSB RAR-10/01" only, per review G-1) |
| SH08–SH09 | 0:34–0:46 | **LIVE** | Condition C (control, no faults), run `film-20261215T0830ZC1`. host/web in film mode, fed live by the QNX dmi (:8080) and the bench relay (:8081). SH08 pushes in on the dial (event log still empty). SH09 is framed tight on the advisor's real COAST→BRAKE change; the replay cannot show it. Label: "QNX 8.0 on QEMU · simulated track test bench · RUN … (control: no faults)". |
| SH10 | 0:46–0:57 | **REPLAY** | Run `film-20261215T0830ZC1` (C), same moment as the live take (in-point mapped on the run's target clock). REPLAY at 1× through host/web 60bd465 of the run's recorded `raw.ndjson` (static track record prepended), recorded with headless Chromium without the VM; two lines at the top edge on every frame: "REPLAY at 1x · recorded run …" and "QNX 8.0 on QEMU x86_64 · secpol secure · … · replay of the recorded stream". The replayed cab view is rebuilt from the recorded vital-chain records, not from the dmi; the stream has no advisor records, so the advice panel is empty. |
| SH11–SH12 | 0:57–2:05 | **REPLAY** (left) + **LIVE** (right) | Left: host/web (commit 60bd465: freshness watchdog + readable mode/brake events) REPLAY at 1× (bench view) of run `film-20261215T0834ZB3`, recorded from headless Chromium without the VM (`film/captures/CAP-01R/take2`), built from its recorded `B/raw.ndjson` (the run's exporter stream, verbatim) with the static track record prepended (see below). The REPLAY badge and watermark are visible, and every frame carries two lines at the top edge: "REPLAY at 1x · recorded run film-20261215T0834ZB3" and "QNX 8.0 on QEMU x86_64 · secpol secure · left: replay of the recorded stream · right: target terminal recorded live in that run"; while P1–P4 speak numbers, a third line says they come from run final-20261215T0741Z. Right: the target terminal pane (`secpolmonitor` failures + `pidin -f anp` priorities) recorded live with `script(1)` during that same run, re-typeset with its timing preserved. The two halves are aligned on the run's target clock through the dmi-kill event. Narration S3r says "This is the recorded run, at real speed." One continuous take: speed 1.0, no cuts from 0.35 s before the first fault to standstill + 2 s (`compose.py --check --final`). |
| SH14 | 2:05–2:10.5 (5.5 s) | **LIVE** (terminal) | Target ssh session recorded with `script(1)`: `uname -a`, `pidin info`, `ls -l /proc/boot/secpol.bin`, `on -T brake_t id` → "Operation not permitted". Re-typeset, label says so. |
| SH15 | 2:10.5–2:14.4 | **LIVE** (host terminal) | `script(1)` of host commands printing the evidence files of `final-20261215T0741Z` (WHERE-THIS-RAN, the results.md rows A/B/C, two secpolmonitor lines). Re-typeset, label says so. |
| SH16A | 2:14.4–2:21.7 | **REPLAY** | Baseline A (sequential loop, same faults), run `film-20261215T0838ZA1`, bench view: missed cycles and the emergency stop 1,373 m before the signal. REPLAY at 1× through host/web 60bd465 of the run's recorded `raw.ndjson` (static track record prepended), recorded with headless Chromium without the VM; two lines at the top edge on every frame: "REPLAY at 1x · recorded run …" and "QNX 8.0 on QEMU x86_64 · secpol secure · … · replay of the recorded stream". The replayed cab view is rebuilt from the recorded vital-chain records, not from the dmi; the stream has no advisor records, so the advice panel is empty. |
| SH18 | 2:21.7–2:33.3 | **REPLAY** | Run `film-20261215T0830ZC1` after standstill ("stopped 363 m before red signal S3"), pulling back to the whole UI. REPLAY at 1× through host/web 60bd465 of the run's recorded `raw.ndjson` (static track record prepended), recorded with headless Chromium without the VM; two lines at the top edge on every frame: "REPLAY at 1x · recorded run …" and "QNX 8.0 on QEMU x86_64 · secpol secure · … · replay of the recorded stream". The replayed cab view is rebuilt from the recorded vital-chain records, not from the dmi; the stream has no advisor records, so the advice panel is empty. |
| SH19b, SH20 | 2:33.3–2:45.6 | ORIGINAL GRAPHIC | Red point (still red, G-6); end card "Simulated track and train · QNX software real · QNX 8.0 on QEMU · Run film-20261215T0834ZB3" |

**Why the hero take is a replay (decision, 15 Dec 16:00 IST).** In every live condition-B take, lsrun
restarts the killed dmi after 2.0 s. The restarted dmi (RR 10–12) then stops sending once the RR 11–20
CPU load starts. The cab display therefore froze while still showing the LIVE badge (takes B1–B3; the
dial stops updating 0.2 s after `stress_on` in B3). The UI then gained a freshness watchdog (`9be3af7`).
Two live re-takes with it, B4 and B5, were stopped by the thermal guard at 84 °C before standstill.
The laptop had powered off once at about 86 °C during an encode. We ruled out further live hero
takes and chose a 1× replay of B3's recorded stream. The replay shows only what the exporter recorded: the
bench and its event log. The cab display's real fate is in that event log ("dmi stopped — SIGKILL",
"dmi restarted by lsrun … after 2.0 s down") and in the live terminal pane. No frozen-as-live frame
appears anywhere in the film.

**Film shims (disclosed, `film/tools/bench_late_join.py`).**
1. For the live B and C takes, the recorder starts before lsrun. relay.py sends its cached track record only
   to clients that connect after it has the record. The shim keeps the page's bench connection open and
   attaches it to the relay once the relay has the track. After that it forwards bytes verbatim.
2. Condition A has no dmi, so no track record exists in that run. The shim sends the static track
   description once: the record the dmi builds from `LSP_TRACK_DEFAULT`, which is unit-tested to equal
   `target/plant/tracks/approach.txt`. Its `source` field names the shim. The same record is prepended
   to the B3 replay file (`film/captures/CAP-01R/replay-film-20261215T0834ZB3.ndjson`). It is static
   configuration, not run data.

The page files for the live takes were served by a host static server, `python3 -m http.server` on
host/web at the same commit. That let the recorder roll before the dmi was up. All data on screen came
from the target's streams.

## Takes and run ids (all QNX 8.0 on QEMU/KVM, 1 vCPU, secpol secure, `~/qnxvm/x86_64-secure`)

| Take | Run id | Used | Result (stats.py, film take, recorders active) |
|---|---|---|---|
| B1 | film-20261215T0812ZB1 | no (pane starved, secpolmonitor busy) | N 1599, 0 missed, stop 362.94 m, 30 denied |
| B2 | film-20261215T0816ZB2 | no (bench lacked track; display frozen as LIVE) | N 1609, 0 missed, stop 362.99 m |
| **B3** | **film-20261215T0834ZB3** | **hero take, as 1× REPLAY + its live terminal pane** | N 1597, 0 missed, lateness p99 1.12 ms, max 1.24 ms, stop 362.94 m, 30 denied (EPERM), 0 ring drops |
| B4, B5 | film-20261215T0957ZB4, …1007ZB5 | no (VM stopped by the 84 °C guard before standstill) | incomplete |
| C (aborted) | film-20261215T0821ZC1 | no (84 °C guard) | incomplete |
| **C** | **film-20261215T0830ZC1** | SH08–SH10, SH18 | N 1595, 0 missed, stop 362.99 m |
| **A** | **film-20261215T0838ZA1** | SH16A | N 264, 1331 missed, lateness p99 416 ms, watchdog EB, stop 1373.08 m before the signal, 15 denied |

Raw captures: `film/captures/CAP-01/take1..5`, `CAP-01R/take1` (replay recording), `CAP-02/take1`,
`CAP-03/take1`, `CAP-05`, `CAP-06`. Each has frames + `frames.jsonl` (host wall clock), `meta.json`,
`events.ndjson`, the `script(1)` log/timing and `run.out`.

## Narration (Amazon Polly, Stephen, generative, us-east-1, SSML rate 94 %)

All lines were synthesized from SSML generated by `film/tools/make_ssml.py` from `film/narration/lines.json`.
Measured slots were filled from `film/narration/facts-final.json` (each value cites its file):
S3f "363 metres" (B3 stop margin 362.94 m), S4b "two seconds" (B3 restart 2.0 s), P3 6,493 cycles / none missed /
1.1 ms (final-20261215T0741Z B), P4 34,186 of 34,186 (B ticks emitted = received), P5 baseline A (400 ms
at worst, watchdog stop 1.4 km early: "Safe, but not working"). 293 words (over the 280 budget after the final review asked for the accurate S4b and the S3e beat). S3b is dropped (`drop_lines`, reason in the project). S3r "This is the recorded run, at real speed." discloses the replay. S4b (final review M3): "The display process is restarted in two seconds, but under full CPU load it gets no time. Supervision never waited for it." S3e: "Then we saturate the CPU."
An on-screen line during P1–P4 says the narrated numbers come from run final-20261215T0741Z, not this take.

## Render settings

- Master 1920×1080, 30 fps. The hero take canvas is 1920×1080 (browser fitted into the left 62 %, terminal on
  the right 38 %). Push-ins use `zoompan` on source pixels.
- Video: per-shot clips libx264 veryfast crf 14; final pass libx264 **veryfast** crf 18, yuv420p, faststart
  (thermal). Final render: every ffmpeg `taskset -c 0 nice -n 10 … -threads 1 -x264-params threads=1`. Audio: AAC 192 kb/s, 48 kHz. Two-pass loudnorm target −14 LUFS, −1.5 dBTP, LRA 11. Music bus
  −4 dB, side-chain ducked under the VO.
- Captions: `film/out/final/build/final/lastsignal.en.srt` (shipped) and `lastsignal.burn.srt` (burned;
  take captions positioned under the browser half so they don't cover the terminal), DejaVu Sans on a 60 %-opaque box (BorderStyle 3).
- Every ffmpeg call runs at nice 10, -threads 2, filter_threads 1. Encodes ran under
  `film/tools/encode_thermal_guard.sh`: SIGSTOP at ≥ 82 °C, SIGCONT < 74 °C. Captures ran under
  `film/tools/vm_thermal_guard.sh`, which stops the VM at 84 °C. The QEMU VM was never running during an encode.
- Score: `film/score/score.py` (original, numpy) against `film/score/cues.json`, which `--sync-events` filled
  from the replay's events. Cab rumble follows B3's recorded true speed (`speed.csv`).

## Export

- `film/out/last-signal-final.mp4`: **2:45.6** (165.6 s, ffprobe; 4,968 frames), 1920×1080, 30 fps, H.264 + AAC 48 kHz.
  sha256 `5e7e1a0978b341e895062e68e536946fdb6052f0294dbb8702d6d9afad9ca2b8` (render #6: the C and A shots that showed "[object Object]" are now 1× replays through host/web 60bd465).
- Loudness (ffmpeg ebur128 on the export): **−14.0 LUFS integrated**, LRA 2.4 LU, true peak **−1.4 dBTP**.
- Captions: `film/out/final/build/final/lastsignal.en.srt`, burned in from `lastsignal.burn.srt`.
- Review images: `film/out/last-signal-contact-phone390.jpg` and `film/out/last-signal-contact-mute.jpg` (a frame every 5 s),
  plus `film/out/last-signal-thumbnail-1280x720.jpg` (a frame of the C-run replay, "stopped 363 m before red signal S3", REPLAY badge visible, with a title band).
- Runtime is 0.6 s over the 2:45 target window and under the 3:00 cap. Narration is 293 words, over the 280 budget,
  because of the review's longer S4b and the restored S3e.
- Render times are in `film/out/final/render_times.log`. Render #6 took 570 s on one core with thermal pauses; it re-encoded SH09/SH10/SH16A/SH18, the join, the mix and the final pass.
  A follow-up fix (SH14 in-point; its source was 1.1 s short and truncated the join) re-encoded only SH14, the join and the final pass.
  `compose.py --check` now fails when a source is too short for its shot.
- Not verified: no person has listened to the mix or watched the export at normal speed.
  The 60 %-opaque caption box (BorderStyle 3) is not clearly visible in the contact sheets.

## Known defects visible in the film (product, reported, not edited out)

- The remaining live C shots (SH08, SH09) predate host/web 60bd465 but show no "[object Object]" rows in frame; every shot that did is now a 1× replay through the fixed UI.
  ("brake cmd", "mode", "wd trip"); the hero replay was re-recorded with the fixed UI.
- "Wheel pulses counted" shows "—" on the bench for QNX streams (the panel expects a field the exporter does not send).
- Condition A's page shows "CONNECTING" for the cab display: seqloop has no web display (its display is in-line TCP text).
