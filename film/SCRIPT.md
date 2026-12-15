# LAST SIGNAL: film script (pre-production draft v1 + v2 revisions)

> **v3 (2026-12-15, final).** Rendered from real QNX captures; see `film/FINAL-NOTES.md` for which shots are
> LIVE captures, which is the 1x REPLAY (the hero take, run film-20261215T0834ZB3) and which are original
> graphics. Timeline of record: `film/tools/edit_project.json`; text of record: `film/narration/lines.json`
> (S3b/S3e dropped, S3r "This is the recorded run, at real speed." added, measured slots filled from evidence).


> **v2 (2026-12-15), applied after an independent creative review.** The narration text of record is
> `film/narration/lines.json` (SSML is generated from it by `film/tools/make_ssml.py`); where this file's
> quoted lines differ, lines.json wins. Changes: Opening B with windows from frame 0, B1 at 1.0 s, a red
> point >= 24 px with a halo and a `LAST SIGNAL` title at 9-11 s (O-1); B2 "And somewhere ahead, a red
> signal."; S1a/S1b shortened; S2a/S2c tightened; new **S2e** "At 160 kilometres an hour, every ten
> milliseconds late is forty-four centimetres of track." (IMPACT §7 line 5, arithmetic); S3a (G-2);
> S3d "The advisor tries to reach the brakes. QNX security policy refuses."; P3/P5 simplified; P6 cut
> (count goes on the card); L1 "...Functional evidence, not certification."; new ending E1/E2 (G-3);
> Chatsworth credit is the report ID only (G-1); HAM -> `lsrun` (G-4); end card "QNX 8.0 on QEMU" (G-2).
> Voice: **Stephen** (generative, us-east-1). Every `at` is retimed from the Stephen manifest with
> >= 0.35 s gaps, enforced by `compose.py --check` (V-1). Planned runtime now 2:40.5 (rehearsal-measured).
> Not yet applied: the architecture card under S2c/S2d, the `pidin` priority-column push-in (no QNX
> capture yet), and P4's "Every wheel pulse sent was counted." (chosen only if the evidence shows it).

Status: **final (v3, see top)**. Every `[MEASURED …]`,
`[IMPACT LINE n]` and `[RUN_ID]` slot stays empty until its source exists.
No number in this film may be typed by hand. Each one is copied from
`evidence/runs/<run_id>/` or from `docs/IMPACT.md`, and the source path goes
in `film/tools/edit_project.json → facts[]`.

- Runtime target: **2:43.5** (window 2:20–2:45, hard cap < 3:00, measured on the final export with `ffprobe`).
- Audience: an all-QNX engineering judge panel. They know the OS better than we do, and they do not know rail.
- Voice: plain English and short sentences, with no hype words. Silence is used as a tool.
- Narration: **≈ 298 words** with the slots filled at their expected lengths (budget ≤ 300; recount after filling).
- On-screen text: product UI, the bench labels and one caption line. Paragraphs never appear on screen.
- Captions: every narrated line is burned in, and a separate `.srt` is shipped (see `film/tools/`).

## Guardrails (from docs/SPEC.md)

The film never says or implies any of the following:
- SIL 4 for this build.
- ETCS conformance. Say "ETCS-inspired" only if needed.
- APS, ISRs or "deadline monitoring".
- Microsecond braking.
- A real train.
- That this prototype would have prevented any named accident.
- Linux comparisons we did not run.

Every frame of the bench reads **SIMULATED TRACK / TEST BENCH**. Every timing
is labelled with where it ran: *QNX 8.0 on QEMU/KVM, i7-3610QM laptop*. Replay is never shown as Live. The stop itself is not
presented as proof, because the plant is ours. The proof is the timing and the
pulse count, and the film says so out loud (line P1).

---

## Two candidate openings (≤ 12 s each)

### Opening A: "Small light" (driver first, then the train behind)

| t | Picture (ORIGINAL GRAPHIC plates) | Sound | VO |
|---|---|---|---|
| 0.0–1.5 | Black. A single red point fades up, tiny, dead centre. | Cab hush (ambience stem), nothing else. | — |
| 1.5–6.0 | Slow push-in. A rain-softened windscreen forms around the red point, and a wiper passes once. In the foreground, out of focus, a hand-shaped silhouette rests on a lever. | One wiper swish. | **A1** "At night, a red signal is a small light, a long way ahead." |
| 6.0–9.5 | Reverse cut: behind the cab door, a row of warm carriage windows with seated silhouettes. No faces. | Faint carriage murmur, low in the mix. | **A2** "Everyone behind the driver is trusting that it's seen in time." |
| 9.5–11.5 | Back to the red point, slightly larger. Hard cut to black. | Ambience stops on the cut. | — |

### Opening B: "The length of the train" (passengers first, ending on the red)

| t | Picture (ORIGINAL GRAPHIC plates) | Sound | VO |
|---|---|---|---|
| 0.0–2.0 | Darkness, then warm rectangles slide past right to left. They are lit carriage windows from outside. | Rail-joint rhythm, soft and slowing. | — |
| 2.0–6.5 | The camera drifts *forward* along the train. Inside the windows, simple silhouettes read, sleep or lean on a shoulder. No faces, no logos. | Rhythm continues. One low pad note enters. | **B1** "A full train. One driver." |
| 6.5–9.0 | The windows end at the cab. Through the windscreen, one red point, far off. | The rhythm drops out and only the cab hush remains. | **B2** "And somewhere ahead, a signal that is red." |
| 9.0–11.0 | Hold on the red point while the plate's focus pulls from the glass to the light. Then hard cut. | Silence for 0.5 s before the cut. | — |

### Which is stronger: **B**, with reasons

1. **Stakes before the hazard.** B shows *who* is at risk (the passengers)
   before *what* the risk is (the red light). The film's argument is that the
   person at the front carries everyone behind them, and B builds that in one
   camera move. A shows the light first and then has to explain who cares.
2. **Fewer words, more silence.** B uses 13 words to A's 22. That leaves room
   for the score, and it trains the viewer early that silence in this film
   means something. We rely on that at the moment of failure.
3. **It works on mute.** The forward drift along the windows, ending on red,
   reads without sound or captions. A depends on its line to link the light to
   the people.
4. **Motif continuity.** B ends on the red point. The next shot is the real DMI,
   whose target-distance bar counts down to that same red signal, so the
   transition can be a match on the red.

**A's strongest argument:** it is simpler to make well. It needs one plate plus
one reverse, against B's parallax plate. The line "a small light, a long way
ahead" is also the more vivid sentence. If the B plate cannot reach premium
quality in the time available, use A. **Both are kept** so that an independent
creative reviewer can judge them blind (directive: "Compare two openings with
an independent creative reviewer"). The reviewer's verdict overrides this pick.

---

## The script (with Opening B)

Timecodes are provisional. Section S3 is timed by the **real** run, and the
others flex around it. Line IDs match `film/narration/lines.json`.

### S0 · Opening (0:00–0:11)
See Opening B above. VO **B1**, **B2**.

### S1 · The human stakes (0:11–0:36)
Picture: the red point becomes a clean, original diagram. A line of track, a
signal at danger, and a train-shaped bar that drifts past the signal and keeps
going. It is drawn flat and neutral, with no crash imagery. Each impact line
gets one caption-sized fact with its source credit in small type, quoted from
`docs/IMPACT.md` (cards below).

- **S1a** "Railways call it a signal passed at danger: a train runs past a red light."
- **S1b** "Across the EU, trains pass a signal at danger about 2,300 times a year."
  Card: **≈ 2,300 a year**, "signals passed at danger, EU railways, 2020–2024 average". Credit: *ERA, Railway Safety and Interoperability in the EU 2026*. (`docs/IMPACT.md` §7 line 1: 2,314/yr.)
- **S1c** "In 2008, a driver passed a red signal at Chatsworth. Twenty-five people died."
  Card: **Chatsworth, California, 2008 · 25 killed**. Credit: *NTSB RAR-10/01*. (`docs/IMPACT.md` §7 line 2.)
- **S1d** "When a driver misses one, the train-protection computer is the last thing that can still stop the train."

Both impact lines are quoted from `docs/IMPACT.md` §7 ("each verified at the source shown").

**Guardrails from IMPACT.md:**
- Never use Balasore as a signal passed at danger. The signal there showed green.
- Never imply that LAST SIGNAL would have prevented Chatsworth or any other accident. S1c states what happened. S1d states what train protection is for, and it does not mention our product.
- The credit line reads **"NTSB RAR-10/01" only** (CREATIVE-REVIEW-1 G-1). The NTSB's PTC finding is not shown or narrated: next to the product reveal it would read as an implied-prevention claim.

**Alternates, also verified** (IMPACT §7), for the creative reviewer:
- "Britain recorded 305 signals passed at danger in 2024-25." (DfT)
- "India has fitted automatic train protection to six thousand locomotives so far." (PIB/Lok Sabha, 6,045)

### S2 · The product (0:36–0:56)
Picture: **REAL CAPTURE** of the web DMI (LIVE, connected to the QNX target).
The shot pushes in on the speed dial, then focus-pulls (blur shift) to the
target-distance bar, and the advisory chip ("COAST") comes into view. The
shot then widens to reveal the TEST BENCH panel beside it, labelled SIMULATED
TRACK.

- **S2a** "LAST SIGNAL is a prototype of that computer, running on QNX 8.0."
- **S2b** "One computer runs the driver's display, a learned advisor that suggests when to coast,"
- **S2c** "and a small supervisor that checks speed against the next red signal, twenty times a second."
- **S2d** "Only the supervisor can reach the brakes."

(The 50 ms supervision cycle in SPEC §1 is 20 Hz. If the cycle changes, this line changes.)

### S3 · The failure (0:56–1:42): one continuous real-time take
Picture: **REAL CAPTURE**, a split screen recorded simultaneously and never cut.
On the left (≈ 62 %), the DMI and the test bench. On the right (≈ 38 %), the
QNX terminal: `pidin`-style process list and `secpolmonitor`. A persistent
corner label reads `TEST BENCH · SIMULATED TRACK AND TRAIN · QNX 8.0 on QEMU · RUN [RUN_ID]`.
The camera may push in and pan *inside* the take. Speed changes and hidden cuts
are not allowed between the first fault and standstill (see `film/tools/compose.py`
continuity guard). If the real take from the first fault to standstill is longer
than 46 s, the film gets longer or S1 and S2 get shorter. **The take is never
sped up.**

- **S3a** (take start) "The train is simulated. The QNX software is real." (v2, G-2: the target is a QEMU guest, so never "the computer is real QNX".)
- **S3b** (approach visible) "In this test, the driver never brakes."
- **S3c** (exactly at `kill -9 dmi`) "Now we kill the display."
  → **Score drops to silence on the kill frame.** The DMI half goes dark. The test bench keeps moving.
- **S3d** (at advisor fault) "We make the advisor try to take the controls. The operating system refuses."
  → `secpolmonitor` row enlarges. Hold it for 2 s.
- **S3e** (at stress on) "Then we saturate the processor."
  → The process list shows the stress threads. Then nothing is said for as long as the take needs. The ambience and one low pulse return.
- (EB intervention) No line. One brake-application cue, synchronised to the real `INT_EB` event row in the trace.
- **S3f** (standstill) "Stopped. `[MEASURED_STOP_M]` metres before the signal."

> If the measured stop is not before the signal, S3f becomes "Stopped
> `[MEASURED_STOP_M]` metres past the signal." The film is re-cut around the
> real result and still ships. Honest failure beats a staged pass.

### S4 · Recovery (1:42–1:49)
Picture: **REAL CAPTURE**, the same take continuing. The DMI comes back and shows
the intervention reason.
- **S4a** "The display restarts by itself and shows why the train stopped."

(`[RESTART_MECHANISM]` is `lsrun` (HAM is not used) and must be verified on target
before lock. The narration does not name the mechanism. The proof card does.)

**The restart timing decides where S4 goes, and the film follows the evidence run:**
- **(a) Restarted by stand-still.** The DMI is still down at standstill, for example because the scenario declares a crash-looping display fault and logs it. S4 plays as written, after the stop.
- **(b) Restarted within seconds.** `lsrun` brings the DMI back mid-approach. S4a moves into the take at `event:dmi_reconnect` and becomes **S4a-alt**: "The display is back in `[MEASURED_RESTART_S]` seconds. The supervisor never waited for it." That line is 15 words, so cut S3b to keep within 300. S4 (1:42–1:49) then holds on the stopped train and the intervention reason, with no VO.

Both are honest. Which one we use depends on what the measured scenario does. We do not choose it for the film.

### S5 · The proof (1:49–2:19)
Picture: **REAL CAPTURE** throughout. The match cut runs from the run ID in
the DMI corner label to the same run ID in the target's evidence header
(`uname -a` → `QNX … 8.0.0 … x86_64`). Then one trace row from the cycle
trace is enlarged, with its field names visible. Then the comparison card: an
ORIGINAL GRAPHIC built only from `evidence/runs/<id>/summary.json`, showing
units and N.

- **P1** "A simulator can always be made to stop. Here's what we measured."
- *(P2 cut for time. The match cut itself says "same run, QNX target": the same RUN ID, then `uname -a`. No narration is needed.)*
- **P3** "Across `[N_CYCLES_B]` cycles under all three faults, the latest cycle started `[LATE_MAX_B_MS]` milliseconds late. `[MISSED_B]` were missed."
- **P4** "`[PULSES_SENT_B]` wheel pulses sent. `[PULSES_COUNTED_B]` counted."
- **P5** "The same code as one sequential loop, under the same faults: `[BASELINE_RESULT_LINE]`."
- **P6** "Every attempt by the advisor was denied by security policy." (`[DENIED_COUNT]` of `[DENIED_COUNT]` shown on the card.)

`[BASELINE_RESULT_LINE]` is written *after* condition A runs, in the form "the
latest cycle started X milliseconds late, and the train stopped Y metres
past/before the signal". It is reported whatever it shows. If A also passes,
say so: "it also stopped, but its latest cycle was X milliseconds late."

### S6 · The limitation (2:19–2:30)
Picture: **REAL CAPTURE**, a slow pull-back from the bench to the whole
browser window, with the SIMULATED TRACK label legible.
- **L1** "What this doesn't show: the train is simulated, and these timings come from a virtual machine on a 2012 laptop. Functional evidence, not a certified figure."

### S7 · Ending (2:30–2:39.5) + end card (2:39.5–2:43.5)
Picture: back to the ORIGINAL GRAPHIC red point from the opening. This time it
stays red (G-6: a dark signal head reads as a failed signal) while the frame fades,
then black.
- **E1** "The display is allowed to fail. The advisor is allowed to be wrong."
- *(1 s of silence)*
- **E2** "The supervisor is not allowed to be late."

(v2 ending, CREATIVE-REVIEW-1 §5/G-3: it names the measured property, not the stop that P1 disowns, and stays true if the stop comes out past the signal. Picture: the SH05 diagram returns and the train bar stops short at the measured distance, drawn by code from `summary.json`; then the red point, still red.)

End card (ORIGINAL GRAPHIC, 4 s, no VO, the score's resolving chord rings out):
```
LAST SIGNAL
Onboard train protection on QNX 8.0
github.com/maestrosatyam/Last-Signal
Simulated track and train · QNX software real · QNX 8.0 on QEMU · Run [RUN_ID]
```

---

## Line list and word budget

| ID | Words (est., slots filled) | Section |
|---|---|---|
| B1, B2 | 13 | S0 |
| S1a–S1d | 15 + 14 + 13 + 18 = 60 | S1 |
| S2a–S2d | 12 + 14 + 16 + 7 = 49 | S2 |
| S3a–S3f | 12 + 7 + 5 + 13 + 5 + 6 = 48 | S3 |
| S4a | 11 | S4 |
| P1, P3–P6 | 12 + 17 + 6 + 25 + 10 = 70 | S5 |
| L1 | 26 | S6 |
| E1, E2 | 20 | S7 |
| **Total** | **≈ 298** (budget ≤ 300; `compose.py --wordcount` counts slots at their estimated filled length) | |

`film/narration/lines.json` is the single source of the text. Running
`/home/shivam/anaconda3/bin/python3 film/tools/compose.py --wordcount`
prints the live count. Optional P7 (Pi) costs 17 words: if it is used, cut
S3b and the second sentence of P1.

## Approvals and open questions
- An independent creative reviewer judges Opening A vs B blind, on mute and at phone size.
- The UX engineer confirms that the test-bench panel keeps updating while `dmi` is dead (it must be fed by `exporter`, not `dmi`). Without this, S3 does not work. See CAPTURE-PLAN §0.
- The platform engineer confirms what `das --misbehave` actually attempts. S3d says "take the controls", which is true for opening `/dev/brake` and connecting to the enforcer. If it also tries the plant's traction input, S3d can say "apply power".
