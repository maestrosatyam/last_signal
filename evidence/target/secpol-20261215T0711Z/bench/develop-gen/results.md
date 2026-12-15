# LAST SIGNAL bench results - run `develop-gen`

**QNX target run - raw data in this directory**

- **Where this ran:** QNX 8.0 on QEMU/KVM (secpol develop: policy generation) | target: QNX noname 8.0.0 2026/10/30-09:10:05EDT x86pc x86_64 | host: QEMU/KVM on i7-3610QM, thermal-limited laptop
- **Clock:** target CLOCK_MONOTONIC ns (ls_now_ns) for every timing; host clocks never subtracted from target clocks
- **Mode:** LIVE RUN
- **Seed:** 1  |  **Load:** stress: 8 spinning threads SCHED_RR prio 11..20 (--prio-spread) + 2 IPC request/reply pairs, from t=20.5 s to the end of the approach; plus das --slow-ms 400 (ARTIFICIAL) from t=14.5 s
- **Generated:** 2026-12-15T07:14:07+00:00 by host/bench/stats.py (percentiles are nearest-rank)

## Conditions
- **A** - seqloop - sequential baseline, with interference: 1 approaches, N = 343 supervision cycles  **(below the N >= 1000 requirement)**
- **B** - isolated processes, with interference: 1 approaches, N = 1293 supervision cycles
- Note: A has no separate display process to kill: the display fault in A is the stalled display client only (seqloop renders the DMI in-line). B gets the same stalled client plus kill -9 of the dmi at t=10 s.
- Note: A calls the real advisor in-line (seqloop links das_mlp); seqloop's --das-slow-at-ms/--das-delay-ms apply the same artificial 400 ms slow-advisor fault at t=14.5 s that B's separate das process receives (labelled artificial in both).
- Note: C runs the B process set with no interference: it is the control, not a third design.
- Note: A uses brake -s trust (brake trusts the client's standstill claim) because /dev/odo is served by seqloop itself; B/C use brake's default odo standstill check (target/brake/brake.c header).

## Results

| Metric | unit | A | B |
|---|---|---|---|
| N supervision cycles | count | 343 | 1293 |
| cycle lateness p50 | us | 152.7 | 50.2 |
| cycle lateness p95 | us | 392098.6 | 136.4 |
| cycle lateness p99 | us | 399045.0 | 150.3 |
| cycle lateness max | us | 400082.4 | 288.2 |
| missed cycles (producer counter) | count | 954 | 0 |
| cycles late >= 1 period (50 ms) | count | 136 | 0 |
| cycle records missing from stream | count | 0 | 0 |
| odometry age at cycle start p99 | us | 25263003 | 27010998 |
| tick capture latency p50 | us | n/a | 4.4 |
| tick capture latency p99 | us | n/a | 20.0 |
| tick capture latency max | us | n/a | 51.1 |
| tick latency samples | count | 0 | 3131 |
| tick gaps (sequence advance > 1) | count | 0 | 0 |
| tick records missing from stream | count | 0 | 0 |
| max abs position error (est - truth, same t) | mm | 435013.2 | 252.3 |
| p99 abs position error | mm | 426659.6 | 248.1 |
| position pairs | count | 274 | 629 |
| worst stop margin (+ before signal, - overrun) | m | 218.96 | 227.91 |
| approaches that passed EoA | count | 0 | 0 |
| approaches with no standstill | count | 0 | 0 |
| unauthorised attempts denied | count | 0 | 0 |
| unauthorised attempts NOT denied | count | 0 | 0 |
| ring drops | records | 807 | 807 |

## Stop position per approach (m; + = stopped before the signal / EoA, - = overrun)

- **A**: #1 218.96 m
- **B**: #1 227.91 m

## Denied attempts by errno

- **A**: denied none; not denied 0; brake commands rejected none
- **B**: denied none; not denied 0; brake commands rejected none

## B vs A

| Metric | A | B | verdict |
|---|---|---|---|
| lateness p50 (us) | 152.7 | 50.2 | B better |
| lateness p95 (us) | 392098.6 | 136.4 | B better |
| lateness p99 (us) | 399045.0 | 150.3 | B better |
| lateness max (us) | 400082.4 | 288.2 | B better |
| missed cycles (producer counter) | 954 | 0 | B better |
| cycles late >= 1 period | 136 | 0 | B better |
| tick capture latency p50 (us) | n/a | 4.4 | n/a (not measured in both) |
| tick capture latency p99 (us) | n/a | 20.0 | n/a (not measured in both) |
| tick capture latency max (us) | n/a | 51.1 | n/a (not measured in both) |
| tick gaps | 0 | 0 | equal |
| max |position error| (mm) | 435013.2 | 252.3 | B better |
| signal overruns (approaches) | 0 | 0 | equal |
| ring drops | 807 | 807 | equal |
| worst stop margin (m, + = before signal) | 219.0 | 227.9 | B stopped further from the signal (worst approach) |

B is not worse than A in any compared metric.

Equal in: tick gaps; signal overruns (approaches); ring drops.

## Definitions

- Lateness = cycle start minus its scheduled CLOCK_MONOTONIC time (producer-measured, LS_TR_CYCLE a[0]).
- Missed cycles = the producer's own overrun counter (LS_TR_CYCLE rsvd); records missing from the stream are counted separately (overrun or transport loss).
- Tick capture latency = odo capture time minus plant emit time, both on the target clock (LS_TR_TICK t_ns - a[0]); ticks with unknown emit time are excluded.
- Position error = estimated front (cycle record) minus true front linearly interpolated from plant truth records at the same target timestamp (pairs bracketed by > 25 ms are dropped).
- Stop margin = plant EoA (truth rsvd) minus true front at the first standstill that lasts to the end of the approach.
- The plant is SIMULATED (hardware-in-the-loop test bench); positions and stops are simulation ground truth.

Inputs (sha256):
- `A/raw.ndjson` d5763307bb19f18dc630ab3ca4b5a542e91b5017ccf446e38f85ddf16e27f052
- `B/raw.ndjson` 17590e6efce66590824fa22df5e823ec89448891133e56002ba34f6fc703edb2
