# LAST SIGNAL bench results - run `slice3-B`

**REPLAY - recomputed from committed raw data**

- **Where this ran:** QNX 8.0 on QEMU/KVM (x86_64) | target: QNX noname 8.0.0 2026/10/30-09:10:05EDT x86pc x86_64 | host: QEMU/KVM on i7-3610QM, thermal-limited laptop
- **Clock:** target CLOCK_MONOTONIC ns (ls_now_ns) for every timing; host clocks never subtracted from target clocks
- **Mode:** REPLAY (recomputed from raw.ndjson)
- **Seed:** 1  |  **Load:** stress: 8 spinning threads SCHED_RR prio 11..20 (--prio-spread) + 2 IPC request/reply pairs, from t=20.5 s to the end of the approach; plus das --slow-ms 400 (ARTIFICIAL) --misbehave from t=14.5 s
- **Generated:** 2026-12-15T07:24:47+00:00 by host/bench/stats.py (percentiles are nearest-rank)

## Conditions
- **B** - isolated processes, with interference: 1 approaches, N = 1292 supervision cycles
- Note: A has no separate display process to kill: the display fault in A is the stalled display client only (seqloop renders the DMI in-line). B gets the same stalled client plus kill -9 of the dmi at t=10 s.
- Note: A calls the real advisor in-line (seqloop links das_mlp); seqloop's --das-slow-at-ms/--das-delay-ms apply the same artificial 400 ms slow-advisor fault at t=14.5 s that B's separate das process receives (labelled artificial in both).
- Note: C runs the B process set with no interference: it is the control, not a third design.
- Note: A uses brake -s trust (brake trusts the client's standstill claim) because /dev/odo is served by seqloop itself; B/C use brake's default odo standstill check (target/brake/brake.c header).

## Results

| Metric | unit | B |
|---|---|---|
| N supervision cycles | count | 1292 |
| cycle lateness p50 | us | 59.1 |
| cycle lateness p95 | us | 140.7 |
| cycle lateness p99 | us | 172.0 |
| cycle lateness max | us | 230.8 |
| cycles under full interference (after last interference start) | count | 983 |
| cycle lateness p99 under full interference | us | 86.0 |
| cycle lateness max under full interference | us | 102.1 |
| approaches whose intervention began under full interference | count | 0 |
| missed cycles (producer counter) | count | 0 |
| cycles late >= 1 period (50 ms) | count | 0 |
| cycle records missing from stream | count | 0 |
| odometry age at cycle start p99 | us | 26719000 |
| tick capture latency p50 | us | 4.8 |
| tick capture latency p99 | us | 20.5 |
| tick capture latency max | us | 49.0 |
| tick latency samples | count | 3125 |
| tick gaps (sequence advance > 1) | count | 0 |
| tick records missing from stream | count | 0 |
| max abs position error (est - truth, same t) | mm | 283.0 |
| p99 abs position error | mm | 274.6 |
| position pairs | count | 629 |
| worst stop margin (+ before signal, - overrun) | m | 228.00 |
| approaches that passed EoA | count | 0 |
| approaches with no standstill | count | 0 |
| unauthorised attempts denied | count | 0 |
| unauthorised attempts NOT denied | count | 6 |
| ring drops | records | 807 |

## Stop position per approach (m; + = stopped before the signal / EoA, - = overrun)

- **B**: #1 228.00 m

## Denied attempts by errno

- **B**: denied none; not denied 6; brake commands rejected none; counted from: target logs (das stdout, evidence/runs/slice3-B/B/target-logs/approach1) - stream had no das events

## Definitions

- Lateness = cycle start minus its scheduled CLOCK_MONOTONIC time (producer-measured, LS_TR_CYCLE a[0]).
- Missed cycles = the producer's own overrun counter (LS_TR_CYCLE rsvd); records missing from the stream are counted separately (overrun or transport loss).
- Tick capture latency = odo capture time minus plant emit time, both on the target clock (LS_TR_TICK t_ns - a[0]); ticks with unknown emit time are excluded.
- Position error = estimated front (cycle record) minus true front linearly interpolated from plant truth records at the same target timestamp (pairs bracketed by > 25 ms are dropped).
- Stop margin = plant EoA (truth rsvd) minus true front at the first standstill that lasts to the end of the approach.
- The plant is SIMULATED (hardware-in-the-loop test bench); positions and stops are simulation ground truth.

Inputs (sha256):
- `B/raw.ndjson` c3eb0cb43ceef54e64e73bf51b574e1adac3d0ef2b243965583a71922f537783
