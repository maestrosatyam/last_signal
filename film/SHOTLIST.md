# LAST SIGNAL: shot list (pre-production v1, Opening B)

> v2 timeline (2026-12-15): the machine-readable timeline in `film/tools/edit_project.json` supersedes the TC column below (runtime 2:40.5, SH06 split into SH06a/b, SH16 folded into SH15, SH19 split into SH19a diagram rhyme + SH19b red point). See `film/REHEARSAL-NOTES.md`.

Timecodes are the **film** timeline at the planned 2:43.5 runtime. S3 and S4
(SH11–SH12) take their length from the real take. Everything after them
slides, and the section budgets in SCRIPT.md absorb the difference.
Capture IDs (`CAP-xx`) refer to `film/CAPTURE-PLAN.md`. The machine-readable
version of this table is `film/tools/edit_project.json`.

**Types.** Every shot has exactly one.
- **REAL CAPTURE**: frames recorded from the running product or target. Motion is only programmatic crop, scale or pan over those frames. Nothing is redrawn, retimed, sped up or slowed down.
- **ORIGINAL GRAPHIC**: a plate generated for this film (title, abstract light plates, diagrams, data cards). Data cards are drawn *by code from `evidence/runs/*/summary.json`*, and the file path is printed on the card. An original graphic never imitates product UI or shows product behaviour that did not happen.

**Global picture rules**
- The master is 1920×1080. Export is 30 fps (60 fps if encoded on an authorised remote runner).
- Real-capture frames are recorded at 1.5× device scale (2880×1620), so push-ins up to 1.5× stay sharp. Beyond 1.5× the shot is softer, so cap it at 1.8×.
- Every REAL CAPTURE frame of the bench keeps the product's own `SIMULATED TRACK` label legible at phone size. Where the crop would hide it, the compositor adds a persistent corner tag: `TEST BENCH · SIMULATED TRACK AND TRAIN · QNX 8.0 on QEMU · RUN <id>`.
- Captions: narration only, bottom-centre, two lines of at most 42 characters, burned in and also shipped as `.srt`.
- Easing: in-out sine on every move. No move starts or ends on a narrated key word.

| Shot | TC in–out | Type | Picture | Camera motion | Sound | Capture / source |
|---|---|---|---|---|---|---|
| SH01 | 00:00.0–00:02.0 | ORIGINAL GRAPHIC | `plate_carriage`: darkness, then warm lit window rectangles sliding right→left | Lateral pan, 3 parallax layers (near window frames fast, far lights slow) | `sfx_joints` rhythm, `sfx_amb` low | Generated (`film/tools/plates.py`, to write; numpy+PIL) |
| SH02 | 00:02.0–00:06.5 | ORIGINAL GRAPHIC | Same plate. Inside the windows, flat silhouettes read, sleep, lean. No faces, no logos | Drift *forward* along the train (pan speed slowing with the joints) | Joints slowing; `mus_pad` D2+A2 enters at 3.0. VO **B1** | Generated |
| SH03 | 00:06.5–00:09.0 | ORIGINAL GRAPHIC | `plate_cab`: the windows end at the cab. Through the windscreen, one red point far ahead | Continuing drift, decelerating to rest centred on the red point | Joints stop; `glass` A5 enters at 6.6. VO **B2** | Generated |
| SH04 | 00:09.0–00:11.0 | ORIGINAL GRAPHIC | Hold on the red point | Focus pull: glass texture sharp → red point sharp (blur crossfade) | 0.5 s total silence (10.5–11.0), then hard cut | Generated |
| SH05 | 00:11.0–00:18.0 | ORIGINAL GRAPHIC | `diagram_spad`: the red point becomes a signal head on a flat track line. A train-shaped bar passes the signal and keeps going | Very slow push (1.00→1.06) | `mus_pad` minor. VO **S1a** | Generated |
| SH06 | 00:18.0–00:29.2 | ORIGINAL GRAPHIC | `card_impact_1`: **≈ 2,300 a year**, "signals passed at danger · EU railways · 2020–2024 average", credit *ERA 2026*. Then `card_impact_2`: **Chatsworth, California · 2008 · 25 killed**, credit *NTSB RAR-10/01* | Static. Soft crossfade between the cards at the start of S1c | VO **S1b**, **S1c** | Text quoted from `docs/IMPACT.md` §7 lines 1–2 |
| SH07 | 00:29.2–00:36.4 | ORIGINAL GRAPHIC | `diagram_spad` returns. The train bar is replaced by a small box labelled "train-protection computer" sitting before the signal | Slow push toward the signal head, which ends the shot frame-matched to the bench's red signal icon in SH08 | VO **S1d**. Cut on the red: **match cut** to SH08 | Generated, with the red-signal position matched to CAP-03's bench icon position |
| SH08 | 00:36.4–00:42.0 | REAL CAPTURE | Web DMI, LIVE, normal running (condition C) | Push-in 1.00→1.35 on the speed dial | `mus_motif` (D5-A4-F4) at 36.8. VO **S2a**, **S2b** | **CAP-03** DMI hero, 1920×1080 viewport @1.5×, ≥ 60 s, condition C |
| SH09 | 00:42.0–00:47.0 | REAL CAPTURE | The advisory chip changes (e.g. to COAST) | Pan from the dial to the advisory chip, with a focus-pull crossfade | `sfx_tick` placed on the **real** frame where the chip changes. VO **S2b** end | **CAP-03** (pick a real chip change; the tick moves to it) |
| SH10 | 00:47.0–00:56.0 | REAL CAPTURE | Pull back to show DMI + TEST BENCH panel (`SIMULATED TRACK — test bench`), with the red signal ahead | Pull 1.35→1.00 | `mus_pulse` starts at 46.0 ("twenty times a second"). VO **S2c**, **S2d** | **CAP-03** |
| SH11 | 00:56.0–01:42.0 | REAL CAPTURE **· CONTINUOUS TAKE** | Split: left ≈62 % browser (DMI + bench), right ≈38 % QNX terminal (scenario log + `secpolmonitor` + process list). Corner tag with RUN ID | All moves are crops on the take's own frames, at speed 1.0, with no cuts from the first fault to standstill. See the beat table below | Music swells into the kill, then **silence** (music stems gated to 0) until stress-on. Then drone and soft pulse, the brake cue at real EB, and the resolving motif at standstill. VO **S3a–S3f** | **CAP-01** hero take, condition B. Browser and terminal recorded simultaneously, synced on host wall clock |
| SH12 | 01:42.0–01:49.0 | REAL CAPTURE **· same take** | The DMI comes back and shows the intervention reason | Gentle push 1.0→1.15 on the DMI half | `sfx_tick` on the real reconnect frame. Pad D major. VO **S4a** | **CAP-01** (continuous with SH11) |
| SH13 | 01:49.0–01:54.5 | REAL CAPTURE | Corner run-ID text in the UI | Push-in to the RUN ID until it fills ⅓ of the frame | Pad continues. VO **P1** | **CAP-01** last frames (or CAP-03 if it shows the same run) |
| SH14 | 01:54.5–01:58.0 | REAL CAPTURE | **Match cut**: the same RUN ID in the target terminal banner, then `uname -a` showing QNX 8.0.0 x86_64 | Match position and scale of the run-ID text across the cut, then a slow pull out to reveal `uname` | `sfx_tick` at 1:54.5. VO **P2** | **CAP-05** target identity (re-typeset terminal from `script(1)` log, timing preserved) |
| SH15 | 01:58.0–02:04.5 | REAL CAPTURE | Cycle trace rows (header + ~8 rows). One row enlarges: `cycle, t_expected, t_start, lateness_ns, odo_age_ns, …` | Push to one row (1.0→1.6), then the other rows dim (overlay dim, not a redraw). A small ORIGINAL GRAPHIC overlay shows the calculation `160 km/h = 44.4 m/s → 10 ms late = 0.44 m` (IMPACT §7 line 5: arithmetic, shown as a calculation) | VO **P3** | **CAP-06** evidence terminal (`head` of the run's cycle CSV, file path visible) |
| SH16 | 02:04.5–02:08.5 | REAL CAPTURE | Pulse counts (`ticks emitted`, `ticks counted`, `tick_gaps`) from the run summary | Static, slight push | VO **P4** | **CAP-06** (`jq` of `summary.json`) |
| SH17 | 02:08.5–02:19.0 | ORIGINAL GRAPHIC (data) | `card_compare`: A sequential vs B isolated (+ C control, small). Rows: cycles N, lateness p99 / max (ms), missed cycles, ticks sent/counted, stop margin (m), denied attempts. The source file path is printed at the bottom | Static. Rows reveal one at a time on VO beats | `sfx_tick` at 2:08.5. VO **P5**, **P6** | Drawn by `compose.py --cards` from `evidence/runs/{A,B,C}/summary.json`. No hand-typed numbers |
| SH18 | 02:19.0–02:30.0 | REAL CAPTURE | Slow pull-back from the bench to the full browser window. `SIMULATED TRACK` label legible | Pull 1.4→1.0 | Pad thins to an open fifth. VO **L1** | **CAP-03** tail or CAP-01 tail |
| SH19 | 02:30.0–02:39.5 | ORIGINAL GRAPHIC | `plate_cab` red point from the opening. It stays red (G-6); the frame fades. v2: preceded by the SH05 diagram rhyme, the bar stopping short at the measured distance | Very slow push | `glass` returns, last motif F#4-A4-D5 at 2:38.9. VO **E1**, **E2** | Generated |
| SH20 | 02:39.5–02:43.5 | ORIGINAL GRAPHIC | End card: LAST SIGNAL / Onboard train protection on QNX 8.0 / repo URL / "Simulated track and train · QNX software real · QNX 8.0 on QEMU · Run <id>" | Static. Fade to black over the last 1.5 s | Resolving chord rings out | Generated |

## SH11 beat table (the continuous take)

Times are *take-relative* and come from the run's event log. The film times
above assume the provisional events in `film/score/cues.json`.

| Take t | Event (from run log) | Crop / move (programmatic, speed 1.0) | VO | Score |
|---|---|---|---|---|
| 0.0 | Take in-point, 9 s before the first fault | Wide split, full frame | S3a at +1.0 | Pad tension chord, `mus_tension` swelling |
| +5.8 | — | Slow push 1.0→1.1 on the bench (speed, distance to signal) | S3b | Pulse louder |
| **kill_dmi** | `kill -9 dmi`, logged by the scenario runner on target | **No move on the kill.** Hold wide so the DMI going dark is unmistakable | S3c on the kill frame | **All music cut to 0** on this frame. Ambience only |
| kill +4.5 | das_misbehave: EPERM in `secpolmonitor` | Push to the terminal half 1.0→1.8 on the denial row. Hold 2 s | S3d | Silence |
| kill +10.5 | stress_on | Pull back to the terminal + process list showing the stress threads | S3e | Drone + slow pulse enter |
| stress_on → eb | Supervision under load | Slow push on the bench speed and target distance | — | Pulse |
| **eb** | `INT_EB` cycle row | Hold. No move on the event frame | — | `sfx_brake` on the event frame. Pulse stops |
| eb → standstill | Braking | Very slow push 1.1→1.25 on the bench train/signal | — | Drone only |
| **standstill** | Speed = 0 row | Hold on the distance-to-signal readout | S3f | Resolving motif F#4-A4-D5, D major pad |
| → dmi_reconnect | DMI restarted by `lsrun` (verified on target; HAM is not used) | Becomes SH12 | S4a | Tick |

**Continuity guard.** `compose.py --check` fails the edit when any of these
happen inside group `take`:
- A gap or overlap in source time.
- A speed other than 1.0.
- A cut inside the protected window `[first fault − 1 s, standstill + 2 s]`.

The source in- and out-points and the protected window are printed in the
edit's asset manifest.
