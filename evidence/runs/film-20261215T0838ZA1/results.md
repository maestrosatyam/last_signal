# LAST SIGNAL bench results - run `film-20261215T0838ZA1`

**QNX target run - raw data in this directory**

- **Where this ran:** QNX 8.0 on QEMU/KVM (x86_64, 1 vCPU), secpol secure (target/secpol/lastsignal.policy); film take, recorders active | target: QNX noname 8.0.0 2026/10/30-09:10:05EDT x86pc x86_64 | host: QEMU/KVM on i7-3610QM, thermal-limited laptop
- **Clock:** target CLOCK_MONOTONIC ns (ls_now_ns) for every timing; host clocks never subtracted from target clocks
- **Mode:** LIVE RUN
- **Seed:** 1  |  **Load:** stress: 8 spinning threads SCHED_RR prio 11..20 (--prio-spread) + 2 IPC request/reply pairs, from t=10 s to the end of the approach; plus das --slow-ms 400 (ARTIFICIAL) --misbehave (RR 21) from t=8 s
- **Generated:** 2026-12-15T08:40:27+00:00 by host/bench/stats.py (percentiles are nearest-rank)

## Conditions
- **A** - seqloop - sequential baseline, with interference: 1 approaches, N = 264 supervision cycles  **(below the N >= 1000 requirement)**
- Note: A has no separate display process to kill: the display fault in A is the stalled display client only (seqloop renders the DMI in-line). B gets the same stalled client plus kill -9 of the dmi at t=6 s.
- Note: A calls the real advisor in-line (seqloop links das_mlp); seqloop's --das-slow-at-ms/--das-delay-ms apply the same artificial 400 ms slow-advisor fault at t=8 s that B's separate das process receives (labelled artificial in both).
- Note: C runs the B process set with no interference: it is the control, not a third design.
- Note: A uses brake -s trust (brake trusts the client's standstill claim) because /dev/odo is served by seqloop itself; B/C use brake's default odo standstill check (target/brake/brake.c header).

## Results

| Metric | unit | A |
|---|---|---|
| N supervision cycles | count | 264 |
| cycle lateness p50 | us | 368059.0 |
| cycle lateness p95 | us | 400150.9 |
| cycle lateness p99 | us | 415526.1 |
| cycle lateness max | us | 421767.6 |
| cycles under full interference (after last interference start) | count | 185 |
| cycle lateness p99 under full interference | us | 420348.3 |
| cycle lateness max under full interference | us | 421767.6 |
| approaches whose intervention began under full interference | count | 0 |
| missed cycles (producer counter) | count | 1331 |
| cycles late >= 1 period (50 ms) | count | 188 |
| cycle records missing from stream | count | 0 |
| odometry age at cycle start p99 | us | 40793925 |
| tick capture latency p50 | us | n/a |
| tick capture latency p99 | us | n/a |
| tick capture latency max | us | n/a |
| tick latency samples | count | 0 |
| tick gaps (sequence advance > 1) | count | 0 |
| tick records missing from stream | count | 0 |
| max abs position error (est - truth, same t) | mm | 734277.6 |
| p99 abs position error | mm | 725673.3 |
| position pairs | count | 264 |
| worst stop margin (+ before signal, - overrun) | m | 1373.08 |
| approaches that passed EoA | count | 0 |
| approaches with no standstill | count | 0 |
| unauthorised attempts denied | count | 15 |
| unauthorised attempts NOT denied | count | 0 |
| ring drops | records | 0 |

## Stop position per approach (m; + = stopped before the signal / EoA, - = overrun)

- **A**: #1 1373.08 m

## Denied attempts by errno

- **A**: denied {"EPERM": 15}; not denied 0; brake commands rejected none; counted from: stream (exporter event boards)

## Definitions

- Lateness = cycle start minus its scheduled CLOCK_MONOTONIC time (producer-measured, LS_TR_CYCLE a[0]).
- Missed cycles = the producer's own overrun counter (LS_TR_CYCLE rsvd); records missing from the stream are counted separately (overrun or transport loss).
- Tick capture latency = odo capture time minus plant emit time, both on the target clock (LS_TR_TICK t_ns - a[0]); ticks with unknown emit time are excluded.
- Position error = estimated front (cycle record) minus true front linearly interpolated from plant truth records at the same target timestamp (pairs bracketed by > 25 ms are dropped).
- Stop margin = plant EoA (truth rsvd) minus true front at the first standstill that lasts to the end of the approach.
- The plant is SIMULATED (hardware-in-the-loop test bench); positions and stops are simulation ground truth.

Inputs (sha256):
- `A/raw.ndjson` e4c97f1495c54611e16d21d87bd6160a8750de751c0bf1ab0977e7c41e10e8b8
