# LAST SIGNAL bench results - run `film-20261215T0821ZC1`

**QNX target run - raw data in this directory**

- **Where this ran:** QNX 8.0 on QEMU/KVM (x86_64, 1 vCPU), secpol secure (target/secpol/lastsignal.policy); film take, recorders active | target: QNX noname 8.0.0 2026/10/30-09:10:05EDT x86pc x86_64 | host: QEMU/KVM on i7-3610QM, thermal-limited laptop
- **Clock:** target CLOCK_MONOTONIC ns (ls_now_ns) for every timing; host clocks never subtracted from target clocks
- **Mode:** LIVE RUN
- **Seed:** 1  |  **Load:** stress: 8 spinning threads SCHED_RR prio 11..20 (--prio-spread) + 2 IPC request/reply pairs, from t=10 s to the end of the approach; plus das --slow-ms 400 (ARTIFICIAL) --misbehave (RR 21) from t=8 s
- **Generated:** 2026-12-15T08:22:36+00:00 by host/bench/stats.py (percentiles are nearest-rank)

## Conditions
- **C** - isolated processes, no interference (control): 1 approaches, N = 321 supervision cycles  **(below the N >= 1000 requirement)**
- Note: A has no separate display process to kill: the display fault in A is the stalled display client only (seqloop renders the DMI in-line). B gets the same stalled client plus kill -9 of the dmi at t=6 s.
- Note: A calls the real advisor in-line (seqloop links das_mlp); seqloop's --das-slow-at-ms/--das-delay-ms apply the same artificial 400 ms slow-advisor fault at t=8 s that B's separate das process receives (labelled artificial in both).
- Note: C runs the B process set with no interference: it is the control, not a third design.
- Note: A uses brake -s trust (brake trusts the client's standstill claim) because /dev/odo is served by seqloop itself; B/C use brake's default odo standstill check (target/brake/brake.c header).

## Results

| Metric | unit | C |
|---|---|---|
| N supervision cycles | count | 321 |
| cycle lateness p50 | us | 75.2 |
| cycle lateness p95 | us | 584.0 |
| cycle lateness p99 | us | 2450.9 |
| cycle lateness max | us | 6661.0 |
| cycles under full interference (after last interference start) | count | 0 |
| cycle lateness p99 under full interference | us | n/a |
| cycle lateness max under full interference | us | n/a |
| approaches whose intervention began under full interference | count | 0 |
| missed cycles (producer counter) | count | 0 |
| cycles late >= 1 period (50 ms) | count | 0 |
| cycle records missing from stream | count | 0 |
| odometry age at cycle start p99 | us | 5040 |
| tick capture latency p50 | us | 10.6 |
| tick capture latency p99 | us | 17.3 |
| tick capture latency max | us | 149.2 |
| tick latency samples | count | 2797 |
| tick gaps (sequence advance > 1) | count | 0 |
| tick records missing from stream | count | 0 |
| max abs position error (est - truth, same t) | mm | 251.2 |
| p99 abs position error | mm | 246.0 |
| position pairs | count | 321 |
| worst stop margin (+ before signal, - overrun) | m | n/a |
| approaches that passed EoA | count | 0 |
| approaches with no standstill | count | 1 |
| unauthorised attempts denied | count | 0 |
| unauthorised attempts NOT denied | count | 0 |
| ring drops | records | 0 |

## Stop position per approach (m; + = stopped before the signal / EoA, - = overrun)

- **C**: #1 no standstill (before EoA)

## Denied attempts by errno

- **C**: denied none; not denied 0; brake commands rejected none; counted from: none

## Definitions

- Lateness = cycle start minus its scheduled CLOCK_MONOTONIC time (producer-measured, LS_TR_CYCLE a[0]).
- Missed cycles = the producer's own overrun counter (LS_TR_CYCLE rsvd); records missing from the stream are counted separately (overrun or transport loss).
- Tick capture latency = odo capture time minus plant emit time, both on the target clock (LS_TR_TICK t_ns - a[0]); ticks with unknown emit time are excluded.
- Position error = estimated front (cycle record) minus true front linearly interpolated from plant truth records at the same target timestamp (pairs bracketed by > 25 ms are dropped).
- Stop margin = plant EoA (truth rsvd) minus true front at the first standstill that lasts to the end of the approach.
- The plant is SIMULATED (hardware-in-the-loop test bench); positions and stops are simulation ground truth.

Inputs (sha256):
- `C/raw.ndjson` 2facd6eac2c83488d3c5913fda4fada048d921c1fd31f3c1722c1cc20483600d
