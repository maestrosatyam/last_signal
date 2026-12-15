# LAST SIGNAL — engineering contract (authoritative)

Product: an onboard train-protection computer on QNX 8.0. One consolidated
cab computer runs a vital enforcer next to non-vital software (driver display,
driver advisory model). The claim we demonstrate and measure:

> The supervision cycle stays bounded and every wheel pulse is captured while
> the driver display is killed, the advisory model misbehaves and the CPU is
> saturated — so the train still stops before the red signal, and the safety
> margin is not inflated by unbounded jitter.

ETCS SUBSET-041 gives an onboard unit < 1 s to order the emergency brake; we
quote that ourselves. Our point is **bounded error under mixed-criticality
interference on one computer**, not microsecond braking. At 44 m/s
(160 km/h), every 10 ms of unbounded cycle lateness or stale position is
0.44 m of extra margin.

## 1. Process map (all on QNX 8.0 unless marked HOST)

| Process | Role | Sched | Prio | secpol type | Talks to |
|---|---|---|---|---|---|
| `plant` | **SIMULATED** train dynamics + track + signals (HIL test bench, labelled everywhere). 1 kHz physics. Emits one axle-tick pulse per 0.25 m to `/dev/odo` sim backend. Applies brake/traction from actuator messages. Logs ground truth. | FIFO | 60 | `plant_t` | odo (pulses), exporter ring |
| `odo` | Resource manager `/dev/odo`. Counts axle ticks (sim backend: pulses from plant; Pi backend: GPIO edges). Serves position/speed via `devctl(DCMD_LS_ODO_GET)`. Detects sequence gaps. | FIFO | 55 (pulse prio 55) | `odo_t` | enforcer (server), plant (pulse source) |
| `enforcer` | **Vital.** Timer pulse every 50 ms (`timer_create(CLOCK_MONOTONIC, SIGEV_PULSE)`). Each cycle: `devctl` odo → supervision curves vs movement authority → brake command. Status published to a seqlock snapshot in shared memory for the non-vital side. Heartbeat pulse to `vitalwd` every cycle. | FIFO | 50 | `enforcer_t` | odo, brake, vitalwd; status shm (write) |
| `brake` | Resource manager `/dev/brake`. Accepts `DCMD_LS_BRAKE_SET` only from enforcer/vitalwd (secpol). Forwards to actuator: sim → plant; Pi → GPIO line. Latches EB until standstill + release. | FIFO | 52 | `brake_t` | plant (actuator pulse) |
| `vitalwd` | Fail-safe supervisor. Expects enforcer heartbeat pulse each cycle; on 3 missed cycles commands EB directly. | FIFO | 54 | `vitalwd_t` | brake |
| `dmi` | Driver display gateway. Reads status snapshot, serves the web DMI (static assets + Server-Sent Events) on :8080, forwards driver input (power notch, acknowledge) to plant/enforcer input channels. **Killable**; restarted by `lsrun` (waitpid loop; HAM not used). | RR | 12 | `dmi_t` | status shm (read), plant input, enforcer ack |
| `das` | Driver Advisory System: small learned model (MLP, C inference, weights trained offline in `host/das_train/`) recommending power/coast/brake for energy. Sends advice to dmi only. Has a `--misbehave` test mode that tries to open `/dev/brake` and connect to the enforcer → expected EPERM from secpol. | RR | 10 | `das_t` | dmi only |
| `stress` | Load generator (labelled). N spinning threads + IPC storm at prio 11–20 (above dmi/das, below vital). | RR | 11–20 | `stress_t` | none |
| `exporter` | Drains SPSC shared-memory trace rings (enforcer cycles, odo ticks, plant truth, events), streams NDJSON over TCP :9100 to HOST. Counts ring drops. | RR | 22 (instrumentation: above the injected load, below all vital processes) | `exporter_t` | rings (read) |
| `lsrun` | Launcher: starts processes in order with `on -T <type>` and priorities; restarts dmi/das itself via `waitpid` after a fixed, logged delay (HAM is available in 8.0 but not used). | — | 30 | `launcher_t` | — |
| `seqloop` | **Baseline A** — same supervision/odo/plant-feed code in ONE sequential loop that also renders DMI frames and runs DAS inference synchronously (a credible legacy design). Same priority as enforcer (50). | FIFO | 50 | `enforcer_t` | — |
| HOST `host/web` | Browser UI: DMI (product) + TEST BENCH panel (sim track, metrics; labelled). LIVE connects to target :8080; REPLAY loads recorded NDJSON (watermarked REPLAY). | | | | |
| HOST `host/bench` | Orchestrates runs over ssh, collects NDJSON, computes stats, renders charts. | | | | |

Conditions measured (same build, same target, seeded workloads):
- **A** `seqloop` (sequential baseline) with interference.
- **B** isolated processes (above) with interference.
- **C** isolated processes, no interference (control).
Interference script (fixed, seeded): DMI client stall/kill at t1, DAS slow
inference (artificial 400 ms, labelled) + misbehave at t2, stress on at t3.

## 2. Wire contract (`target/common/ls_proto.h` is the single source)

- Every message starts with `ls_hdr_t { uint16 version=1; uint16 type; uint32 len; uint64 boot_nonce; uint32 seq; uint32 rsvd; uint64 t_mono_ns; }`.
- Reject wrong version or len with `EBADMSG`, no state mutation.
- Pulses: `LS_PULSE_TICK` (plant→odo, value = tick seq low 32 bits), `LS_PULSE_CYCLE` (timer→enforcer), `LS_PULSE_HEARTBEAT` (enforcer→vitalwd, value = cycle low 32), `LS_PULSE_ACTUATE` (brake→plant, value = brake level | traction cut << 8).
- `devctl` commands: `DCMD_LS_ODO_GET` → `ls_odo_t`; `DCMD_LS_BRAKE_SET` ← `ls_brake_cmd_t`; `DCMD_LS_BRAKE_GET` → `ls_brake_state_t`.
- Status snapshot (`/dev/shmem/ls_status`, seqlock): `ls_status_t` (mode, cycle, speed, position, permitted speed, EBI/SBI/warning speeds at current position, target distance, target speed, brake level, intervention reason, cycle lateness p99 over the last 200 cycles, missed cycles, tick gaps).
- Trace rings (`/dev/shmem/ls_ring_<name>`): fixed 64-byte records, SPSC, producer never blocks; overflow increments `drops`.
- All timestamps `ClockCycles()`-derived ns on the target monotonic clock. Never subtract host and target clocks.

## 3. Supervision model (ETCS-inspired, simplified — state the omissions)

- Track: static description `target/plant/track.json` (signals, speed restrictions, gradients) shared by plant and enforcer (enforcer gets only what an onboard unit would know: MA end + restrictions; it never reads plant truth).
- Movement Authority: End of Authority (EoA) = next signal at danger; Supervised Location = EoA + overlap 50 m.
- Curves from constant emergency deceleration `A_eb` (train data) to SvL: EBD; EBI = EBD shifted by reaction (`T_traction` + `T_be`) and speed-dependent distance; SBI = EBI − service margin; Warning = SBI − 2 s × v; Permitted = Warning − 2 s × v; Indication = Permitted − 5 s × v.
- Modes: `FS` (full supervision), `IND`, `OVS` (overspeed), `WRN`, `INT_SB`, `INT_EB`, `TRIP` (passed EoA), `STANDSTILL`. EB intervention latches until standstill and driver acknowledge.
- Omitted vs SUBSET-026: gradient-compensated deceleration models, Kv/Kr correction factors, release speed calculation, balise linking, odometry confidence interval (we report position error instead). Documented in README and film.

## 4. Measurement

Per cycle (enforcer/seqloop): `cycle, t_expected, t_start, t_end, lateness_ns, odo_age_ns, pos_est_mm, speed_est, brake_level, mode`.
Per tick (odo): `seq, t_emit (plant), t_capture, latency_ns`.
Plant truth: `t, pos_true_mm, speed_true, brake_applied, traction`.
Report per condition: N cycles (≥ 1000), lateness p50/p95/p99/max, missed cycles, tick capture latency p50/p99/max, tick gaps, max position error (truth vs estimate at same t), stop position vs signal (m; negative = overrun), unauthorized brake/traction attempts denied (count), drops. Raw CSV + seed + exact load + clock + host/target identity in `evidence/runs/<run_id>/`.

## 5. Repository layout

```
target/common/   ls_proto.h, ls_ring.h, ls_time.h, supervision.[ch], track.[ch]   (portable C11; host-testable)
target/odo/ target/brake/ target/enforcer/ target/vitalwd/ target/plant/
target/dmi/ target/das/ target/stress/ target/exporter/ target/lsrun/ target/seqloop/
target/secpol/   ls.policy (secpol source), build notes
target/image/    mkqnximage snippets / startup script (no SDK files committed)
host/web/        DMI + test-bench UI (static, no build step required)
host/bench/      run orchestration + stats + charts (Python 3, stdlib + matplotlib optional)
host/das_train/  offline training of the advisory MLP (Python), exported weights header
host/devsim/     HOST-ONLY dev harness: links target/common + plant physics into one Linux process that emits the same NDJSON. DEV ONLY — never shown as Live, never used for evidence.
tests/           host unit tests (supervision, track, ring, proto, MLP inference) + target test scripts
docs/            SPEC (this), ARCHITECTURE, codelab/, IMPACT
evidence/        target/, runs/, pi/, screenshots/ — real artifacts only
film/            script, storyboard, SSML, score, stems, captures, edit project
```

Build: `make -C target TARGET=qnx ARCH=x86_64` (qcc `-Vgcc_ntox86_64`), `ARCH=aarch64le` for Pi; `make -C target TARGET=host test` builds portable modules with cc and runs `tests/`.

