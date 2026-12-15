# LAST SIGNAL

[![host-tests](https://github.com/maestrosatyam/last_signal/actions/workflows/host-tests.yml/badge.svg)](https://github.com/maestrosatyam/last_signal/actions/workflows/host-tests.yml)

**An onboard train-protection computer on QNX 8.0, built to keep its supervision loop and wheel-pulse odometry on time while the rest of the cab computer fails. We break everything around it and measure whether it does.**

> **Status:** built with QNX SDP 8.0 and run on QNX 8.0 under QEMU x86_64. Final measured run: [`evidence/runs/final-20261215T0741Z`](evidence/runs/final-20261215T0741Z/), with secpol enforcing, built from commit `cb70934` sources ([`WHERE-THIS-RAN.md`](evidence/runs/final-20261215T0741Z/WHERE-THIS-RAN.md)).
>
> **The train and the track are simulated.** They form a labelled hardware-in-the-loop test bench. No real train is involved.

| | |
|---|---|
| Category | Automotive & Mobility |
| QNX | QNX SDP 8.0 (free non-commercial licence, QNX Everywhere) |
| Target | QNX 8.0 on QEMU/KVM x86_64, image built with `mkqnximage --secpol=secure`. The final run used **1 vCPU**: 2 vCPUs overheated the laptop. This is the only target we ran on |
| Toolchain | `qcc -Vgcc_ntox86_64` (GCC 12.2.0), from QNX SDP 8.0 ([`evidence/target/toolchain/`](evidence/target/toolchain/)) |
| Host | Ubuntu 26.04 on an Intel i7-3610QM laptop (2012, thermal-limited), QEMU 10.2.1 with KVM |
| Demo video | 2:45 film, linked from the Devpost entry (narrated captures of the QNX runs; the key sequence is a labelled 1× replay of a recorded run) |
| Codelab | **https://maestrosatyam.github.io/last_signal/docs/codelab/** (source: [`docs/codelab/codelab.md`](docs/codelab/codelab.md)) |
| Licence | Apache-2.0 ([LICENSE](LICENSE), [NOTICE](NOTICE)) |

**QNX evidence in this repo:**
- [`evidence/runs/final-20261215T0741Z/`](evidence/runs/final-20261215T0741Z/) is the measured A/B/C run: raw target data, `results.md`, charts, `secpolmonitor` output and where it ran.
- [`evidence/target/secpol-20261215T0711Z/README.md`](evidence/target/secpol-20261215T0711Z/README.md) shows how the enforcing policy [`target/secpol/lastsignal.policy`](target/secpol/lastsignal.policy) was generated, merged and checked.
- [`evidence/target/vitalwd-drill-20261215T0804Z/README.md`](evidence/target/vitalwd-drill-20261215T0804Z/README.md) is the watchdog drill: the enforcer frozen with SIGSTOP, the watchdog trips, and the emergency brake latches.
- [`evidence/target/bringup-20261215T0643Z-qemu/`](evidence/target/bringup-20261215T0643Z-qemu/) holds the target identity (`QNX … 8.0.0 … x86_64`) and a native pulse probe built with `qcc -Vgcc_ntox86_64`: "QNX pulse round-trip PASS".
- [`evidence/target/toolchain/`](evidence/target/toolchain/) has the `qcc -V` variants (GCC 12.2.0) and the sha256 of all 11 programs, built with `-Werror`.


**Developer quick start (no QNX licence needed):**

```bash
make test     # every host test: vital core, platform/devsim, bench, UI model (~20 s)
make replay   # recompute the published QNX results from the committed raw target data
make qnx      # with QNX SDP 8.0: source ~/qnx800/qnxsdp-env.sh, then build all 11 target programs
```

---

## What you'll see (20 seconds)

![LAST SIGNAL — 16 s from the film: a 1× REPLAY of recorded QNX run film-20261215T0834ZB3 (QNX 8.0 on QEMU, secpol secure); the advisor is denied by secpol and the simulated train stops 363 m before the red signal](docs/hero-replay.gif)

1. **The driver's cab display.** It shows speed, the permitted speed and the distance to a red signal (S3). The simulated train starts 2.5 km before S3 at 155 km/h and peaks at about 159 km/h.
2. **We break the computer around the safety loop.**
   - A display client stops reading.
   - The display process is killed with `kill -9`.
   - A test instance of the advisory model is slowed down artificially and tries to reach the brake.
   - 8 spinning threads saturate the CPU below the vital priorities.
3. **What the isolated design (B) did, over 4 approaches and N = 6,493 supervision cycles:**
   - Cycle lateness p99 was **1.05 ms**, max 1.11 ms, with **0 missed cycles**.
   - **34,186** wheel pulses were emitted and `/dev/odo` saw **0 sequence gaps**.
   - The emergency-brake curve was reached with all four faults already active, and the train stopped **363–364 m before the signal**.
   - **120 of 120** advisor attempts on the brake and the enforcer were refused with `EPERM` by secpol.
   - The launcher restarted the display after its fixed 2 s delay.
4. **The same faults on a conventional single-loop design (A)** broke it. The artificially slow advisor blocked the loop. Lateness p99 reached **400 ms**, there were **5,304 missed cycles**, and the odometry went stale. The fail-safe paths (odometry fault, then the vital watchdog) applied the emergency brake about 8 s into every approach, and the train stopped **1,373 m before the signal**. A stayed safe, but it made an unplanned emergency stop. **Fail-safe is not the same as working.**

What secpol printed on the target during the run ([`secpolmonitor-apvO.txt`](evidence/runs/final-20261215T0741Z/secpolmonitor-apvO.txt)):

```
error: data/lastsignal/bin/das (pid:3461149) type das_t lacks ability CHANNEL_CONNECT(6) (brake_t) as root
```

---

## Why it matters

- Across the EU, trains pass a signal at danger about **2,314 times a year** (ERA, *Report on Railway Safety and Interoperability in the EU 2026*, average 2020–2024).
- India's Commissioner of Railway Safety counted **208 signals passed at danger in five years** in automatic-signalling territory, **12 of which ended in collision** (CRS Kanchanjunga report, as reported by The Tribune, Jul 2024). India's automatic train protection, Kavach 4.0, was commissioned on **2,490 route km** of a network of about 69,000 km as of 13 Jul 2026 (PIB release of 22 Jul 2026).
- An ETCS onboard unit costs about **€300,000**, around 15 % of the cost of a locomotive (European Court of Auditors, Special Report 13/2017). Railways are now working out how to run vital and non-vital software on shared computers (OCORA, Safe4RAIL). On a shared computer, the question becomes: **can the display or an AI advisor delay the vital loop, or make it lose wheel pulses?**

Sources, with links and confidence labels: [`docs/IMPACT.md`](docs/IMPACT.md). LAST SIGNAL is a prototype on a simulated test bench. It would not have prevented any of these accidents, and we don't claim it would.

**Why a real-time OS, when the brake budget is a whole second?** The European standard gives the onboard unit **under 1 s** to order the emergency brake (UNISIG SUBSET-041 §5.2.1). Any OS meets that on an idle machine. The issue is what happens to a busy, shared machine.

At our run's 155 km/h (43.1 m/s), every 10 ms of lateness is 0.43 m of track (our arithmetic). That distance has to come out of the safety margin. On the same arithmetic:
- B's worst cycle (1.11 ms late) is about 5 cm of track.
- A's p99 (400 ms) is about 17 m.

A wheel pulse that the software silently drops makes the odometer under-read, so the train is further along than the computer thinks. LAST SIGNAL measures both under interference: **cycle lateness**, and **wheel pulses emitted vs sequence gaps at `/dev/odo`**.

---

## What runs where

| Component | QNX 8.0 on QEMU x86_64 | Host Linux |
|---|---|---|
| Vital path: `odo`, `brake`, `enforcer`, `vitalwd` | **Yes**. All measured results come from here | Portable logic only, as unit tests (`tests/`) |
| Non-vital: `dmi`, `das`, `stress`, `exporter`, `lsrun` | Yes | — |
| Simulated train and track (`plant`) | Yes (sends pulses into `/dev/odo`) | Physics unit test only |
| secpol isolation | **Yes**, `mkqnximage --secpol=secure --policy=target/secpol/lastsignal.policy`. Every process is started with `on -T <type>` | — |
| Cab display and test bench UI (`host/web`) | Served by the QNX `dmi` process on :8080, viewed in the host's browser | Browser |
| Bench orchestration, stats, charts (`host/bench`) | — | Yes (talks to the target over ssh and TCP) |
| `host/devsim` | — | **Development harness only.** Never shown as live, never used as evidence. Its UI shows a DEV ONLY banner |
| Advisory model training (`host/das_train`) | — | Yes, offline. The weights are compiled into `das` |

The same code also cross-compiles for aarch64le (Raspberry Pi 5-class targets). All measured results are from QEMU x86_64.

---

## Evidence of QNX use

Each row is a QNX-specific mechanism, the file and function where it is used, and how you can see it working. "Final run" means [`evidence/runs/final-20261215T0741Z`](evidence/runs/final-20261215T0741Z/).

| QNX mechanism | Where in the code | How you see it |
|---|---|---|
| **Resource manager `/dev/odo`** (`dispatch_create`, `iofunc_func_init`, `resmgr_attach`, custom `devctl`) | [`target/odo/odo.c`](target/odo/odo.c): `main()` attaches `/dev/odo`; `io_devctl()` serves `DCMD_LS_ODO_GET`; `on_tick()` handles each axle-tick pulse via `pulse_attach()` | Final run, B: 34,186 ticks emitted, 0 sequence gaps at /dev/odo |
| **Resource manager `/dev/brake`** (custom `devctl`, emergency-brake latch, non-blocking command path) | [`target/brake/brake.c`](target/brake/brake.c): `main()` → `resmgr_attach(LS_PATH_BRAKE)`; `io_devctl()` → `DCMD_LS_BRAKE_SET` / `DCMD_LS_BRAKE_GET`; `actuate()` sends the actuator pulse; `helper_thread()` does all blocking work below vital priority. Latch logic: [`target/common/brake_logic.c`](target/common/brake_logic.c) `ls_brake_apply()` | Brake level and mode per cycle in the final run's `csv/B_cycles.csv`. Watchdog drill: EB latched with traction cut |
| **Native message passing and pulses** (`MsgSendPulse`, `MsgReceive`, `name_attach`/`name_open`, `_PULSE_CODE_COIDDEATH`) | [`target/plant/plant.c`](target/plant/plant.c) `send_tick()`: one `MsgSendPulse()` per 0.25 m, sent on the fd from `open("/dev/odo")`. [`target/enforcer/enforcer.c`](target/enforcer/enforcer.c) `input_thread()`: `name_attach()` server; it detects a dead brake connection via `_PULSE_CODE_COIDDEATH`. [`target/vitalwd/vitalwd.c`](target/vitalwd/vitalwd.c) `main()`: heartbeat pulses; `direct_eb()`: an independent emergency-brake pulse path. [`target/dmi/dmi.c`](target/dmi/dmi.c) `send_bounded()`: `TimerTimeout()` on send, so a busy peer cannot wedge the display | Final run, B: tick capture latency (plant emit → odo capture, target clock) p50 4.3 µs, p99 16.4 µs, max 40.6 µs over 31,324 samples |
| **Timer-pulse supervision cycle** (`timer_create(CLOCK_MONOTONIC, SIGEV_PULSE)`, absolute aligned start, private channel) | [`target/enforcer/enforcer.c`](target/enforcer/enforcer.c) `main()`: `ChannelCreate(_NTO_CHF_PRIVATE)`, `SIGEV_PULSE_INIT`, `timer_create`, `timer_settime(TIMER_ABSTIME)` on a start from `ls_rt_aligned_start()` ([`target/common/ls_rt.c`](target/common/ls_rt.c)). Cycle body: `ls_vital_step()` in [`target/common/ls_vital.c`](target/common/ls_vital.c). Also the watchdog check timer in `vitalwd.c` and the 1 kHz physics timer in `plant.c` | Final run, B: N = 6,493 cycles, 0 missed, lateness p99 1.05 ms |
| **FIFO priorities** and a design for **priority inheritance** | Priorities in [`target/common/ls_proto.h`](target/common/ls_proto.h) (`LS_PRIO_*`: plant 60, odo 55, vitalwd 54, brake 52, enforcer 50); `ls_rt_set_fifo()` and `ls_rt_lock_memory()` (`mlockall`) in [`target/common/ls_rt.c`](target/common/ls_rt.c); launch priorities in [`target/lsrun/plan_isolated.txt`](target/lsrun/plan_isolated.txt). `/dev/odo` and `/dev/brake` are single-threaded servers with non-blocking handlers, so that QNX's receive-side priority inheritance can bound the enforcer's `devctl()` wait | The outcome is visible as B's bounded lateness under load. We did **not** capture the inheritance itself: the `pidin` snapshots in `target-logs/` list system processes only |
| **secpol types and refused connections** (`on -T <type>`, `allow … :channel connect`, `secpolmonitor`) | Policy: [`target/secpol/lastsignal.policy`](target/secpol/lastsignal.policy) (merged from `secpolgenerate` output; isolation matrix in [`ls.policy`](target/secpol/ls.policy)). The advisor type `das_t` may connect to the display only. Launch with types: [`target/lsrun/lsrun.c`](target/lsrun/lsrun.c) `spawn_one()`. The attempt: [`target/das/das.c`](target/das/das.c) `misbehave()` tries `open("/dev/brake")` and `name_open("lastsignal/enforcer")` | Final run: B 120 denied / 0 not denied, A 59 denied / 0 not denied, all `EPERM`. The `secpolmonitor` lines are in `secpolmonitor-apvO.txt`. From the root shell, `on -T brake_t id` also fails with "Operation not permitted" (`evidence/target/secpol-20261215T0711Z/`) |
| **Launcher restarts** | [`target/lsrun/lsrun.c`](target/lsrun/lsrun.c) `main()`: a `waitpid()` loop restarts the display and the advisor after a fixed 2 s delay. It never restarts the vital processes; `vitalwd` owns the safe state | Final run, `B/target-logs/approach1/lsrun.log`: `kill` (signal 9), then `restart` with `down_ms 2002.4`, `restart_delay_ms 2000` |
| **Fail-safe watchdog** | [`target/vitalwd/vitalwd.c`](target/vitalwd/vitalwd.c): 3 missed heartbeats → emergency brake on two independent paths (`direct_eb()` pulse, and `actor_thread()` → `/dev/brake`). The enforcer withholds its heartbeat while brake commands fail | Drill ([`vitalwd-drill-20261215T0804Z`](evidence/target/vitalwd-drill-20261215T0804Z/README.md)): enforcer SIGSTOP at +7.36 s, `wd_trip` at +7.49 s, brake latched in EB with traction cut, train stopped 1,197.9 m before the signal. It also tripped in condition A of the final run |
| **Build for QNX** | [`target/Makefile`](target/Makefile): `qcc -Vgcc_ntox86_64`, `-D_QNX_SOURCE`, `-Werror` | [`evidence/target/toolchain/`](evidence/target/toolchain/): qcc variants (GCC 12.2.0) and binary sha256. The final run's `run.json` has the sha256 of each deployed binary |

Plumbing rather than QNX-specific mechanism: a seqlock status snapshot and lock-free trace rings in POSIX shared memory ([`target/common/ls_seqlock.h`](target/common/ls_seqlock.h), [`ls_ring.h`](target/common/ls_ring.h)), and `ClockCycles()`-based timestamps ([`ls_time.h`](target/common/ls_time.h)).

We don't use or claim APS (discontinued in 8.0), ISRs, HAM or "thread deadline monitoring". Lateness is measured by our own code on the target clock.

---

## Quick start for judges

### 1. No QNX licence needed: replay the recorded run (about 1 minute)

```bash
git clone https://github.com/maestrosatyam/last_signal.git && cd last_signal
bash host/bench/repro.sh --replay evidence/runs/final-20261215T0741Z
```

This recomputes every statistic and chart from the raw target data in the repo (`<cond>/raw.ndjson`, exactly as received from the QNX target) and checks the result against the committed `results.json`. It prints "REPLAY matches the committed results.json" when they agree. The output goes to `evidence/runs/final-20261215T0741Z/replay/` inside your clone, labelled REPLAY. You need Python 3.8 or later and nothing else (the bench scripts use the standard library only).

To watch a recorded run in the cab display: `python3 -m http.server -d host/web 8000`, open http://localhost:8000, click **Open run…** and choose `evidence/runs/final-20261215T0741Z/B/raw.ndjson`. The screen is watermarked **REPLAY**.

### 2. Full run on QNX 8.0 (QEMU x86_64)

Prerequisites:
- A free **QNX Everywhere** non-commercial licence: request it at https://www.qnx.com/getqnx, then deploy it in myQNX License Manager. It can take up to an hour to appear.
- **QNX SDP 8.0** installed under `~/qnx800` (QNX Software Center, or our CLI helper [`tools/qnx/install_sdp.sh`](tools/qnx/install_sdp.sh)).
- A Linux host with `qemu-system-x86_64`, preferably with KVM. QNX documents Ubuntu 22.04 and 24.04; we used Ubuntu 26.04. No sudo and no network bridge are needed.

These are the steps behind the final run (exact commands in its [`WHERE-THIS-RAN.md`](evidence/runs/final-20261215T0741Z/WHERE-THIS-RAN.md)):

```bash
make -C target TARGET=host test               # portable logic + unit tests on the host (plain cc, no SDP needed)

source ~/qnx800/qnxsdp-env.sh
make -C target TARGET=qnx ARCH=x86_64         # all 11 QNX programs, qcc -Vgcc_ntox86_64 -> target/build/x86_64/

# QNX 8.0 QEMU image with our enforcing secpol policy (built outside the repo)
mkdir -p ~/qnxvm/x86_64-secure && cd ~/qnxvm/x86_64-secure
mkqnximage --type=qemu --arch=x86_64 --cpu=2 --ram=1G --ssh-ident=$HOME/.ssh/id_rsa.pub \
           --secpol=secure --policy=<repo>/target/secpol/lastsignal.policy --noprompt --build
cd <repo>
QEMU_SMP=1 bash tools/qnx/run_qemu.sh ~/qnxvm/x86_64-secure start   # user-mode NAT: ssh on 127.0.0.1:10022
tools/qnx/tssh.sh uname -a                                         # ssh to the target through the forward

# Deploy, run A/B/C with the seeded faults, compute stats and charts
cd host/bench && python3 run.py --target 127.0.0.1 --ssh-port 10022 --conditions A,B,C --approaches 4 --no-lock-check
```

`run.py` copies the binaries over ssh, starts each condition through `lsrun` with the seeded interference script ([`host/bench/scenarios/approach.json`](host/bench/scenarios/approach.json)), records the raw exporter stream, and writes everything to `evidence/runs/<run_id>/`, including the target identity in `run.json`. `--no-lock-check` skips a heavy-job lock that only matters on our shared laptop. The skip is recorded. The secpol image (generation, merge, checks) is documented in [`evidence/target/secpol-20261215T0711Z/README.md`](evidence/target/secpol-20261215T0711Z/README.md).

`bash host/bench/repro.sh` wraps the same steps (image build, `run_qemu.sh`, port 10022, run, stats, charts) in one command. It is the documented path, but it has not been run end to end: the final run's bench steps were run individually. (`--no-lock-check` is accepted but no longer needed; the heavy-job lock is opt-in with `--lock-check`.)

### 3. Look at the UI without QNX (development harness, not evidence)

```bash
make -C host/devsim && host/devsim/devsim --web host/web     # open http://127.0.0.1:8080
```

This links the same supervision and physics code into one Linux process. The UI shows **DEV ONLY**. Its timing numbers mean nothing, and its fault events are marked synthetic.

---

## Results

Run [`final-20261215T0741Z`](evidence/runs/final-20261215T0741Z/results.md) · sources from commit `cb70934` · **where:** QNX 8.0 on QEMU/KVM x86_64, **1 vCPU**, secpol secure, host i7-3610QM laptop (2012, thermal-limited) · clock: target `CLOCK_MONOTONIC` via `ClockCycles()` · seed 1 · 4 approaches per condition, 85 s each.

The conditions:
- **A** is the sequential baseline (`seqloop`): supervision, odometry, display rendering and advisor inference in one loop at FIFO 50, **with** interference.
- **B** is the isolated processes **with** interference.
- **C** is the isolated processes with **no** interference (control).

Interference, the same seeded script for A and B ([`host/bench/scenarios/approach.json`](host/bench/scenarios/approach.json)):
- t = 4 s: a display client stalls.
- t = 6 s: the display is killed with `kill -9`. B only, because A has no separate display process.
- t = 8 s: the advisor is slowed by an **artificial** 400 ms per inference, and a test instance at RR 21 tries the brake and the enforcer.
- t = 10 s to the end: 8 spinning threads at RR 11–18 saturate the CPU.

| Metric | A: sequential + faults | B: isolated + faults | C: isolated, quiet |
|---|---|---|---|
| Supervision cycles (N) | 1,388 | 6,493 | 6,391 |
| Cycle lateness p50 / p95 / p99 / max (µs) | 355,015.6 / 395,033.0 / 399,994.6 / 401,043.4 | 909.2 / 1,005.0 / 1,047.4 / 1,110.1 | 941.7 / 1,047.5 / 1,067.3 / 4,593.9 |
| Lateness p99 / max under full interference (µs) | 400,070.6 / 401,043.4 (742 cycles) | 963.5 / 1,105.0 (5,976 cycles) | n/a |
| Missed cycles (producer counter) | 5,304 | 0 | 0 |
| Cycles late by ≥ 1 period (50 ms) | 756 | 0 | 0 |
| Wheel pulses emitted / sequence gaps at /dev/odo | 18,028 / 0 | 34,186 / 0 | 34,253 / 0 |
| Tick capture latency p50 / p99 / max | not measured (no per-tick trace in A) | 4.3 / 16.4 / 40.6 µs | 10.4 / 28.5 / 142.4 µs |
| Max position error (estimate − truth) | 735.7 m (estimate stale) | 0.269 m | 0.252 m |
| Stop position vs signal, per approach | 1,373.1–1,373.2 m before (unplanned EB) | 362.9–364.4 m before | 345.1–365.3 m before |
| Approaches whose intervention began under full interference | 0 (EB at ≈ 8 s from the fail-safe) | 4 of 4 | 0 (no interference) |
| Advisor connects refused by secpol | 59 `EPERM`, 0 not denied | 120 `EPERM`, 0 not denied | n/a (no advisor misbehaviour) |
| Trace ring drops | 0 | 0 | 0 |

<img src="evidence/runs/final-20261215T0741Z/charts/lateness_ccdf.svg" alt="Cycle lateness exceedance, conditions A, B, C" width="560">

How to read it:
- **A failed safe, not well.** A's in-line advisor blocked the loop. The odometry went stale, so supervision raised an odometry fault (reason ODO_FAULT in 756 cycles of `csv/A_cycles.csv`) and the vital watchdog tripped. The emergency brake stopped the train 1.37 km early on every approach. **B is NOT better than A on the "worst stop margin" row** of `results.md`. A's larger margin is that unplanned emergency stop, not better braking. We report it as is. In A, das's `name_open` of the enforcer fails with `ENOENT` (seqloop doesn't register that name), so only its `/dev/brake` attempts count as denials.
- **B's ~0.9 ms lateness floor is not caused by the load.** The p50 of about 0.9 ms also appears in C, which has no interference. On 2 vCPUs an earlier one-approach check measured 45 µs p50 (`evidence/target/secpol-20261215T0711Z/bench/secure-check3-BA`). The likely cause is the simulated plant at FIFO 60 with a 1 kHz physics step sharing the only CPU. That is not verified with a kernel trace. C's single 4.6 ms maximum is also unexplained.
- **Odometry age p99** in `results.md` (17 s in B) is time spent at standstill, when no ticks arrive. It is not an outage.
- **B's estimate lags the truth** (all maximum errors are negative, up to 0.27 m). That is the unsafe direction, discussed under limitations.

QEMU timing on a 2012 laptop is **functional evidence** that the design holds under interference. It is not a figure for rail hardware.

---

## How it works

```
 plant (SIMULATED, FIFO 60) ──tick pulse per 0.25 m──▶ /dev/odo (resmgr, 55)
                                                          ▲ devctl ODO_GET
 timer pulse every 50 ms ──▶ enforcer (FIFO 50) ──────────┘
                               │ devctl BRAKE_SET ──▶ /dev/brake (resmgr, 52) ──actuate pulse──▶ plant
                               │ heartbeat pulse ───▶ vitalwd (54) ──3 misses──▶ emergency brake (2 paths)
                               └ seqlock snapshot ──▶ dmi (RR 12, killable) ◀── advice ── das (RR 10)
                                                       ▲ secpol: das may talk to dmi only
```

<img src="docs/diagrams/processes.svg" alt="Processes, priorities and secpol zones" width="480">

Diagrams and the full process table: [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md). Engineering contract: [`docs/SPEC.md`](docs/SPEC.md). Stream schema: [`docs/STREAM.md`](docs/STREAM.md).

The supervision is **ETCS-inspired and simplified** ([`target/common/supervision.c`](target/common/supervision.c) `ls_sup_curves()`, `ls_sup_step()`):
- a constant emergency deceleration;
- reaction-time terms (traction cut-off plus brake build-up);
- emergency, service, warning, permitted and indication limits;
- supervision modes, and an emergency-brake latch that holds until standstill and driver acknowledgement.

The advisor (`das`) is a small learned model: a 6-24-24-3 multilayer perceptron in C ([`target/das/das_mlp.c`](target/das/das_mlp.c)). It was trained offline on simulated approaches to imitate an energy-optimal policy ([`host/das_train/train_das.py`](host/das_train/train_das.py)). Its held-out imitation accuracy on the host is 97.7 %, as `das` reports in the final run's `das_misbehave.log`. That is not an energy saving. It advises power, coast or brake on the display. It can never command anything.

---

## Honest limitations

- **Simulated test bench.** The train, the track and the signals are a simulation (`target/plant/`), labelled SIMULATED TRACK / TEST BENCH everywhere. The plant obeys the brake because we wrote it to. What we measure is the timing and the pulse accounting of the protection computer, which talks to the plant only through `/dev/odo` and `/dev/brake`. That is the same seam a hardware backend would use.
- **ETCS-inspired, not ETCS.** The model omits:
  - gradient-compensated deceleration;
  - the Kv/Kr correction factors;
  - the release speed;
  - balise linking;
  - the odometry confidence interval.

  The position estimate lags the true position by up to a tick (0.25 m) plus speed × tick age; the final run's B maximum was 0.27 m. That is the unsafe direction, and we do not yet add it to the supervised position. It is **not ETCS-conformant**.
- **Not certified.** We use the free non-commercial QNX SDP 8.0. It is not QNX OS for Safety and carries no safety certificate. This build is **not SIL-certified** and makes no claim toward EN 50128.
- **QEMU timing is functional evidence.** The final run used QNX 8.0 in a KVM virtual machine with **1 vCPU**, on a thermal-limited 2012 laptop. Two vCPUs reached 85 °C and the run was aborted (`WHERE-THIS-RAN.md`). Don't read the numbers as figures for rail hardware.
- **The 1 s budget.** Under 1 s to order the brake is easy for any OS when the machine is idle. Our claim is bounded lateness and loss-free pulse counting *under interference on one shared computer*, not speed.
- **The injected CPU load runs below the vital priorities by design.** A preemptive RTOS should keep a FIFO 50 thread ahead of RR 11–18 load. The isolation result is the comparison with condition A, not B alone. `stress`'s IPC pairs did no round trips (`stress_on.log`), so we don't claim a messaging load.
- **Restarts use our launcher, not HAM.** `lsrun` restarts the display with a `waitpid()` loop after a fixed 2 s delay. That delay is configured; it is not a recovery-speed measurement.
- **Priority inheritance is a design intent here, not a captured observation.**
- **The advisor's "misbehave" and "slow" modes are test switches** that we trigger. The advisor is not a jailbroken AI. The refusal applies to any process of type `das_t`, which is the point.
  - The display's own channel accepts only advice messages, and it only displays them (`dmi.c` `advice_thread()`).
  - Driver inputs reach the plant and the enforcer only from the web UI's `POST /input` (`on_post()`). That HTTP endpoint is not authenticated; this is a test bench, not a cab network.

---

## Repository map

```
target/common/      portable C11: protocol (ls_proto.h), supervision curves, vital core, odometry
                    estimator, brake latch, seqlock, trace rings, RT helpers      (host-tested)
target/odo/         /dev/odo resource manager
target/brake/       /dev/brake resource manager
target/enforcer/    vital supervision loop (timer pulse, 50 ms)
target/vitalwd/     fail-safe heartbeat watchdog
target/seqloop/     condition A: the same logic in one sequential loop (baseline)
target/plant/       SIMULATED train + track test bench, tracks/*.txt
target/dmi/         cab display gateway: HTTP + Server-Sent Events, driver input
target/das/         driver advisory model (MLP inference in C)
target/stress/      labelled CPU load generator
target/exporter/    drains trace rings to NDJSON over TCP :9100
target/lsrun/       launcher (on -T <type>), restart supervisor, run plans
target/secpol/      lastsignal.policy (enforcing, merged), ls.policy (isolation matrix + notes)
target/image/       mkqnximage snippets and build notes (no QNX SDK files)
host/web/           cab display + test bench UI (static, no build step)
host/bench/         run orchestration, relay, stats, charts, repro.sh
host/devsim/        HOST-ONLY development harness (DEV ONLY, never evidence)
host/das_train/     offline training of the advisory model
tests/              host unit tests for target/common
docs/               SPEC, ARCHITECTURE, STREAM, IMPACT, codelab/, diagrams/, pi/ (unexecuted plan)
evidence/           real artifacts only: runs/ (final + slices), target/ (identity, toolchain, secpol, drill), host/
tools/qnx/          SDP install helper, QEMU boot (run_qemu.sh), target ssh (tssh.sh)
Makefile            make test | qnx | replay | codelab
.github/workflows/  CI: host tests + replay of the published run on every push
film/               demo film sources (script, narration SSML, original score)
```

Earlier runs, kept for the record: `evidence/runs/slice1-B` and `slice3-B` were B only, **without secpol**. In slice3-B the advisor's attempts succeeded.

---

## What changed during the submission period

Everything in this repository is new. The project started on **14 December 2026**, inside the submission period (2 Nov – 15 Dec 2026). Development ran from 14 to 15 December 2026; the evidence directories carry UTC timestamps for every run. No earlier code was reused.

---

## Licence and acknowledgements

Apache License 2.0. See [LICENSE](LICENSE) and [NOTICE](NOTICE).

This repository contains no QNX SDK files, target images or licence keys. Building it needs QNX SDP 8.0, which is free for non-commercial use through QNX Everywhere. QNX is a trademark of BlackBerry Limited. This project is not affiliated with or endorsed by BlackBerry or QNX.

Acknowledgements:
- The QNX 8.0 documentation: resource managers, `timer_create`, `MsgSendPulse`, the secpol language, `secpolgenerate`, `secpolmonitor` and `mkqnximage`.
- ERA, UNISIG (SUBSET-026, SUBSET-041), NTSB, the Commissioner of Railway Safety (India), PIB and the European Court of Auditors, for the public documents behind [`docs/IMPACT.md`](docs/IMPACT.md).
