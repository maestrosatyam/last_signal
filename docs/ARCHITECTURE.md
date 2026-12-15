# LAST SIGNAL: architecture

This is how the protection computer is put together, what each process may talk to, what happens in one supervision cycle, what happens when parts fail, and how we measure it. The engineering contract is [`SPEC.md`](SPEC.md) and the wire format is [`target/common/ls_proto.h`](../target/common/ls_proto.h). If this page disagrees with either, they win.

> **The train, track and signals are simulated** (`target/plant/`). They are a hardware-in-the-loop test bench, labelled SIMULATED TRACK / TEST BENCH wherever they appear. Measured values are not written here; they live in `evidence/runs/<run_id>/results.md` and in the README results table.

Diagrams (original SVG, dark theme to match the cab display):

| Diagram | File |
|---|---|
| Processes, priorities and secpol zones | [`diagrams/processes.svg`](diagrams/processes.svg) |
| One supervision cycle | [`diagrams/cycle-dataflow.svg`](diagrams/cycle-dataflow.svg) |
| Failure-injection timeline | [`diagrams/failure-timeline.svg`](diagrams/failure-timeline.svg) |
| A/B/C measurement setup | [`diagrams/measurement-setup.svg`](diagrams/measurement-setup.svg) |

---

## 1. The idea in one paragraph

A modern cab computer runs vital software (train protection) next to non-vital software (the driver display, an energy advisor). Once they share one computer, the safety question is **freedom from interference**: can a crashing display, a slow or misbehaving advisor, or a CPU hog delay the supervision loop or make it lose wheel pulses? LAST SIGNAL puts the vital path into small QNX processes with fixed FIFO priorities. They talk only through resource managers, pulses and messages that the security policy allows. The non-vital side can read a shared-memory snapshot but cannot reach anything vital. Then we break the non-vital side on purpose and measure the vital side.

## 2. Processes, priorities and zones

![Processes, priorities and secpol zones](diagrams/processes.svg)

| Process | Zone | Sched / prio | secpol type | Role | Source |
|---|---|---|---|---|---|
| `plant` | Test bench (SIMULATED) | FIFO 60 | `plant_t` | Train dynamics at 1 kHz; one tick pulse per 0.25 m to `/dev/odo`; applies brake/traction from actuator pulses; lineside movement-authority updates; ground truth | [`target/plant/plant.c`](../target/plant/plant.c), [`plant_model.c`](../target/plant/plant_model.c) |
| `odo` | Vital | FIFO 55 | `odo_t` | Resource manager `/dev/odo`: counts ticks, detects sequence gaps, serves `DCMD_LS_ODO_GET` | [`target/odo/odo.c`](../target/odo/odo.c) |
| `vitalwd` | Vital | FIFO 54 | `vitalwd_t` | Heartbeat watchdog: 3 missed cycles → emergency brake on two independent paths | [`target/vitalwd/vitalwd.c`](../target/vitalwd/vitalwd.c) |
| `brake` | Vital | FIFO 52 | `brake_t` | Resource manager `/dev/brake`: arbitration, EB latch, actuator pulses and refresh | [`target/brake/brake.c`](../target/brake/brake.c), [`common/brake_logic.c`](../target/common/brake_logic.c) |
| `enforcer` | Vital | FIFO 50 (cycle thread) | `enforcer_t` | 50 ms timer-pulse supervision cycle | [`target/enforcer/enforcer.c`](../target/enforcer/enforcer.c), [`common/ls_vital.c`](../target/common/ls_vital.c), [`common/supervision.c`](../target/common/supervision.c) |
| `lsrun` | Launcher | RR 30 | `launcher_t` | Starts each process with `on -T <type> -p <prio>`; restarts `dmi` and `das` only | [`target/lsrun/lsrun.c`](../target/lsrun/lsrun.c) |
| `stress` | Load (labelled) | RR 11–18 | `stress_t` | 8 spinning threads that saturate the CPU, above the display and below vital | [`target/stress/stress.c`](../target/stress/stress.c) |
| `dmi` | Non-vital | RR 12 | `dmi_t` | Cab display gateway: HTTP + Server-Sent Events on :8080, driver input; killable | [`target/dmi/dmi.c`](../target/dmi/dmi.c) |
| `das` | Non-vital | RR 10 | `das_t` | Driver advisory model (MLP); advice to the display only | [`target/das/das.c`](../target/das/das.c), [`das_mlp.c`](../target/das/das_mlp.c) |
| `exporter` | Instrumentation | RR 22 | `exporter_t` | Drains the trace rings to NDJSON over TCP :9100. It sits above the injected load so the measurement keeps up, and below every vital process | [`target/exporter/exporter.c`](../target/exporter/exporter.c) |
| `seqloop` | Baseline A only | FIFO 50 | `enforcer_t` | Same supervision, odometry, display and advisor code in one sequential loop | [`target/seqloop/seqloop.c`](../target/seqloop/seqloop.c) |

The enforcer has two helper threads below vital priority: a **connector** (FIFO 21) that does every blocking open and reconnect, and an **input** thread (FIFO 20) that receives driver acknowledgements and movement-authority updates and hands them over through lock-free mailboxes. These helpers run below the exporter (RR 22). They do no timed work, but a slow reconnect or movement-authority update is possible while the exporter is busy. `brake` (helper FIFO 21) and `vitalwd` (actor FIFO 53) are split the same way. The thread that must be on time never does the blocking work.

### Who may connect to whom (secpol)

From [`target/secpol/lastsignal.policy`](../target/secpol/lastsignal.policy) (our fragment and notes: [`ls.policy`](../target/secpol/ls.policy)). According to the QNX 8.0 secpol documentation, a type may not connect to a channel of another non-default type unless the policy allows it. So every line below is an explicit grant and everything else is refused. On the enforcing image this held in the final run: `das_t` was refused 120 of 120 times in B with `EPERM`, and `secpolmonitor` printed `type das_t lacks ability CHANNEL_CONNECT(6) (brake_t)` ([`evidence/runs/final-20261215T0741Z/secpolmonitor-apvO.txt`](../evidence/runs/final-20261215T0741Z/secpolmonitor-apvO.txt)).

| From → to | Allowed? | Why |
|---|---|---|
| `enforcer_t` → `odo_t`, `brake_t`, `vitalwd_t` | yes | the vital cycle |
| `vitalwd_t` → `brake_t`, `plant_act_t` | yes | two independent paths to the safe state |
| `brake_t` → `plant_act_t` | yes | actuator pulses (simulated actuator) |
| `plant_t` → `odo_t`, `enforcer_t` | yes | test bench: tick pulses, lineside movement authority |
| `dmi_t` → `plant_t`, `enforcer_t` | yes | driver power/brake notch (to the plant) and acknowledge (to the enforcer) |
| `das_t` → `dmi_t` | yes | advice to the display |
| `das_t` → `brake_t`, `enforcer_t` | **no** | the advisor can never command anything. `das --misbehave` tries both and records the errno |
| `dmi_t` → `brake_t`, `plant_act_t` | **no** | a display cannot forge a brake release or an actuation |
| `stress_t` → anything but itself | **no** | |

The display and the advisor read the enforcer's status through **read-only shared memory** (`/ls_status`), not through a channel to the enforcer. The vital side publishes and never waits for them.

The image is built with `mkqnximage --type=qemu --arch=x86_64 --cpu=2 --ram=1G --ssh-ident=… --secpol=secure --policy=target/secpol/lastsignal.policy --noprompt --build`. `lastsignal.policy` keeps the base-system rules that `secpolgenerate` recorded and rewrites our types to the matrix above. The steps are in [`evidence/target/secpol-20261215T0711Z/README.md`](../evidence/target/secpol-20261215T0711Z/README.md). On that image the root shell cannot start anything as a vital type: `on -T brake_t id` fails with "Operation not permitted". The earlier runs `slice1-B` and `slice3-B` ran **without** secpol, and in slice3-B the advisor's attempts succeeded.

## 3. One supervision cycle

![One supervision cycle](diagrams/cycle-dataflow.svg)

1. **Between cycles**, the simulated plant sends one `LS_PULSE_TICK` per 0.25 m to `/dev/odo` with `MsgSendPulse()` at priority 55. The connection is just the fd from `open("/dev/odo")`. `odo` counts the tick, checks the sequence number for gaps, writes a trace record and updates its own seqlock snapshot (`count_tick()`, `on_tick()`).
2. **A timer pulse wakes the enforcer.** The timer is `timer_create(CLOCK_MONOTONIC, SIGEV_PULSE)` on a private channel (`_NTO_CHF_PRIVATE`), armed with `TIMER_ABSTIME` on a start that `ls_rt_aligned_start()` aligns to the clock resolution. Lateness is `t_start − t_expected` on the target clock (`ls_vital_schedule()`).
3. **`devctl(DCMD_LS_ODO_GET)`** to `/dev/odo` returns position, speed and the age of the last tick. `odo` is single-threaded and its handler never blocks. This is designed so that QNX's receive-side priority inheritance serves the enforcer's request at the enforcer's priority. We have not traced the inheritance itself; the `pidin` snapshots we captured list system processes only.
4. **`ls_vital_step()`** computes the supervision curves against the movement authority and decides the mode and the brake demand (`ls_sup_curves()`, `ls_sup_step()`). An implausible or failed odometry read counts as an odometry fault.
5. **`devctl(DCMD_LS_BRAKE_SET)`** to `/dev/brake`, **every cycle**, not just on change. `brake` arbitrates, applies the latch (`ls_brake_apply()`) and sends an actuator pulse without blocking.
6. **Heartbeat pulse** to `vitalwd`, **only while the brake path works**. After `LS_VITAL_HB_FAIL_LIMIT` failed brake commands the enforcer withholds the heartbeat, so a dead brake manager also trips the watchdog.
7. **Seqlock publish** of `ls_status_t` to `/ls_status` (`ls_status_publish()`). Readers retry; the writer never waits.
8. **One 64-byte trace record** into the cycles ring (`ls_ring_push()`). If the ring is full, the record is dropped and counted. The loop never waits.

There is no allocation, no path resolution and no stderr output in the cycle. Its only blocking calls go to `odo` (55) and `brake` (52), and both handlers are non-blocking.

## 4. What happens when something fails

![Failure-injection timeline](diagrams/failure-timeline.svg)

| Failure | Detected by | Reaction | Where |
|---|---|---|---|
| Display client stops reading | `dmi`'s HTTP layer (non-blocking sockets) | Updates to that client are dropped and counted; the vital side never sees it | `target/dmi/lshttp.c` |
| `dmi` killed (`kill -9`) | `lsrun` (`waitpid`) | Restarted after a fixed, logged 2000 ms delay (a configured delay, not a recovery speed). The display reconnects (`EventSource` retry) and shows the current state from `/ls_status` | `lsrun.c` `main()` |
| `das` slow (artificial +400 ms per inference) | — | Advice arrives late; nothing vital depends on it | `das.c` `--slow-ms` |
| `das` tries `/dev/brake` or the enforcer | secpol (enforcing image only) | Connect refused with `EPERM`. `das` logs it and the exporter streams it (final run: B 120 denied, A 59 denied, 0 not denied). Without secpol the attempt succeeds and is logged as "not denied" | `das.c` `misbehave()` |
| CPU saturated by 8 spinning threads at RR 11–18 (1 vCPU in the final run) | — | Vital threads at FIFO 50–60 preempt the load by design. That alone is not a finding; condition A is the comparison | `stress.c` |
| `enforcer` dies or stalls | `vitalwd` (3 missed heartbeats) | Emergency brake via a direct actuator pulse **and** via `/dev/brake`. Drill [`vitalwd-drill-20261215T0804Z`](../evidence/target/vitalwd-drill-20261215T0804Z/README.md): enforcer SIGSTOP at +7.36 s, `wd_trip` at +7.49 s, EB latched with traction cut, stop 1,197.9 m before the signal. It also tripped in condition A of the final run | `vitalwd.c` `direct_eb()`, `actor_thread()` |
| `brake` dies or its commands fail | enforcer (`_PULSE_CODE_COIDDEATH`, devctl error) and the actuator dead-man | Enforcer withholds its heartbeat → `vitalwd` trips. The actuator latches EB if it gets no refresh for 600 ms (`LS_ACT_DEADMAN_NS`) | `enforcer.c` `input_thread()`, `ls_proto.h` |
| `odo` read fails or is implausible | `ls_vital_step()` | Odometry fault → supervision intervenes | `ls_vital.c` |
| `brake` restarted | `brake` start-up | Starts **latched in EB**; a restart can never release the brake | `brake.c` header |

Vital processes are never restarted by the launcher. Restarting a safety function silently is the wrong default, so the watchdog takes the train to the safe state instead.

## 5. How we measure

![A/B/C measurement setup](diagrams/measurement-setup.svg)

- **Condition A** runs `seqloop`: the same supervision, odometry, display rendering and advisor inference in one loop at FIFO 50. This is a plausible legacy design, not a straw man: it uses the same vital core (`ls_vital.c`) and the same timer pulse.
- **Condition B** runs the isolated processes above.
- **Condition C** runs B with no interference. It is the control.
- **Final run:** [`evidence/runs/final-20261215T0741Z`](../evidence/runs/final-20261215T0741Z/results.md), 4 approaches per condition on QNX 8.0 under QEMU with 1 vCPU and secpol enforcing. Results are in the README. In short: B kept lateness p99 at 1,047.4 µs with 0 missed cycles. A missed 5,304 cycles, and its fail-safe paths stopped the train early on every approach.
- The interference script is fixed and seeded ([`host/bench/scenarios/approach.json`](../host/bench/scenarios/approach.json)). Where A cannot receive exactly the same fault (it has no separate display process to kill), the difference is written into the run manifest and `results.md`.
- **Clocks.** Every timing value is the target's `CLOCK_MONOTONIC`, derived from `ClockCycles()` (`ls_now_ns()` in [`target/common/ls_time.h`](../target/common/ls_time.h)). Host and target clocks are never subtracted from each other. Host times appear only in markers and logs.
- **Data path.** Trace rings → `exporter` → TCP :9100 → `host/bench/relay.py` → `raw.ndjson` (kept verbatim) → `stats.py` → `results.json` / `results.md` / CSV → `charts.py`. `repro.sh --replay` recomputes everything from `raw.ndjson`.
- **Honesty guards.** The relay and `stats.py` refuse any record whose source is `devsim`. The UI shows DEV ONLY for devsim and a REPLAY watermark for recorded files.

Metrics per condition: N cycles; lateness p50/p95/p99/max; missed cycles; tick capture latency p50/p99/max; ticks emitted vs counted and gaps; maximum position error (estimate vs ground truth at the same target time); stop position vs the signal; denied connection attempts by errno; ring drops.

## 6. Design choices and why

- **Resource managers as the I/O seam.** The enforcer reads odometry and commands the brake through `/dev/odo` and `/dev/brake`, never through plant internals. A hardware backend (for example GPIO edges) could replace the simulated pulse source without touching the enforcer. No hardware backend is implemented in this entry; the aarch64le binaries build, but there is no Raspberry Pi run.
- **Pulses for ticks.** A pulse never blocks the sender, carries a 32-bit sequence number and a priority, and queues in the kernel. Gaps are detectable because the plant numbers every tick.
- **`devctl` for queries and commands.** A synchronous send gives a typed reply and lets the server inherit the client's priority. The servers keep their handlers non-blocking so that inheritance can bound the wait.
- **Seqlock for the display.** The non-vital side gets data without any channel into the vital side and without any way to make the writer wait.
- **Separate threads for blocking work.** Connects, reconnects and `shm_open` happen in helper threads below vital priority. The timed thread only does bounded work.
- **Brake latched at start-up and on restart.** Fail-safe by construction. The `-u` flag exists only for the test-bench launch where the simulated train is already moving at t = 0.
- **Not used or claimed:** adaptive partitioning (discontinued in QNX 8.0), ISRs, "thread deadline monitoring", HAM (described in `build_notes.txt` as a variant, not implemented). Shared-memory seqlocks, rings and `ClockCycles()` timestamps are plumbing, not QNX-specific claims.

## 7. Supervision model (ETCS-inspired, simplified)

[`target/common/supervision.c`](../target/common/supervision.c): a constant guaranteed emergency deceleration down to the Supervised Location (end of authority + 50 m overlap); EBI placed before the EB deceleration curve by the reaction time (traction cut-off + brake build-up); SBI, warning, permitted and indication limits derived from it; modes FS, IND, OVS, WRN, INT_SB, INT_EB, TRIP and STANDSTILL; an EB latch held until standstill and driver acknowledgement.

**Omitted versus SUBSET-026:** gradient-compensated deceleration, Kv/Kr correction factors, release speed, balise linking, and the odometry confidence interval (we report position error against ground truth instead). This is not ETCS-conformant and not certified.
