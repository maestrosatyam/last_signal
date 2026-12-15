# LAST SIGNAL bench results - run `secure-check3-BA`

**QNX target run - raw data in this directory**

- **Where this ran:** QNX 8.0 on QEMU/KVM (secpol secure, lastsignal.policy) | target: QNX noname 8.0.0 2026/10/30-09:10:05EDT x86pc x86_64 | host: QEMU/KVM on i7-3610QM, thermal-limited laptop
- **Clock:** target CLOCK_MONOTONIC ns (ls_now_ns) for every timing; host clocks never subtracted from target clocks
- **Mode:** LIVE RUN
- **Seed:** 1  |  **Load:** stress: 8 spinning threads SCHED_RR prio 11..20 (--prio-spread) + 2 IPC request/reply pairs, from t=10 s to the end of the approach; plus das --slow-ms 400 (ARTIFICIAL) --misbehave (RR 21) from t=8 s
- **Generated:** 2026-12-15T07:32:33+00:00 by host/bench/stats.py (percentiles are nearest-rank)

## Conditions
- **A** - seqloop - sequential baseline, with interference: 1 approaches, N = 268 supervision cycles  **(below the N >= 1000 requirement)**
- **B** - isolated processes, with interference: 1 approaches, N = 1600 supervision cycles
- Note: A has no separate display process to kill: the display fault in A is the stalled display client only (seqloop renders the DMI in-line). B gets the same stalled client plus kill -9 of the dmi at t=6 s.
- Note: A calls the real advisor in-line (seqloop links das_mlp); seqloop's --das-slow-at-ms/--das-delay-ms apply the same artificial 400 ms slow-advisor fault at t=8 s that B's separate das process receives (labelled artificial in both).
- Note: C runs the B process set with no interference: it is the control, not a third design.
- Note: A uses brake -s trust (brake trusts the client's standstill claim) because /dev/odo is served by seqloop itself; B/C use brake's default odo standstill check (target/brake/brake.c header).

## Results

| Metric | unit | A | B |
|---|---|---|---|
| N supervision cycles | count | 268 | 1600 |
| cycle lateness p50 | us | 364117.8 | 44.8 |
| cycle lateness p95 | us | 396110.8 | 122.0 |
| cycle lateness p99 | us | 400106.0 | 144.4 |
| cycle lateness max | us | 400118.2 | 188.4 |
| cycles under full interference (after last interference start) | count | 186 | 1490 |
| cycle lateness p99 under full interference | us | 400117.1 | 91.4 |
| cycle lateness max under full interference | us | 400118.2 | 188.4 |
| approaches whose intervention began under full interference | count | 0 | 1 |
| missed cycles (producer counter) | count | 1326 | 0 |
| cycles late >= 1 period (50 ms) | count | 189 | 0 |
| cycle records missing from stream | count | 0 | 0 |
| odometry age at cycle start p99 | us | 40901970 | 16937001 |
| tick capture latency p50 | us | n/a | 4.3 |
| tick capture latency p99 | us | n/a | 13.6 |
| tick capture latency max | us | n/a | 37.5 |
| tick latency samples | count | 0 | 7638 |
| tick gaps (sequence advance > 1) | count | 0 | 0 |
| tick records missing from stream | count | 0 | 0 |
| max abs position error (est - truth, same t) | mm | 739504.5 | 250.2 |
| p99 abs position error | mm | 731723.3 | 246.0 |
| position pairs | count | 267 | 1600 |
| worst stop margin (+ before signal, - overrun) | m | 1373.31 | 362.99 |
| approaches that passed EoA | count | 0 | 0 |
| approaches with no standstill | count | 0 | 0 |
| unauthorised attempts denied | count | 15 | 30 |
| unauthorised attempts NOT denied | count | 0 | 0 |
| ring drops | records | 0 | 0 |

## Stop position per approach (m; + = stopped before the signal / EoA, - = overrun)

- **A**: #1 1373.31 m
- **B**: #1 362.99 m

## Denied attempts by errno

- **A**: denied {"EPERM": 15}; not denied 0; brake commands rejected none; counted from: stream (exporter event boards)
- **B**: denied {"EPERM": 30}; not denied 0; brake commands rejected none; counted from: stream (exporter event boards)

## B vs A

| Metric | A | B | verdict |
|---|---|---|---|
| lateness p50 (us) | 364117.8 | 44.8 | B better |
| lateness p95 (us) | 396110.8 | 122.0 | B better |
| lateness p99 (us) | 400106.0 | 144.4 | B better |
| lateness max (us) | 400118.2 | 188.4 | B better |
| missed cycles (producer counter) | 1326 | 0 | B better |
| cycles late >= 1 period | 189 | 0 | B better |
| tick capture latency p50 (us) | n/a | 4.3 | n/a (not measured in both) |
| tick capture latency p99 (us) | n/a | 13.6 | n/a (not measured in both) |
| tick capture latency max (us) | n/a | 37.5 | n/a (not measured in both) |
| tick gaps | 0 | 0 | equal |
| max |position error| (mm) | 739504.5 | 250.2 | B better |
| signal overruns (approaches) | 0 | 0 | equal |
| ring drops | 0 | 0 | equal |
| worst stop margin (m, + = before signal) | 1373.3 | 363.0 | B NOT better (stopped closer to / further past the signal, worst approach) |

**B is NOT better than A in:** worst stop margin (m, + = before signal).

Equal in: tick gaps; signal overruns (approaches); ring drops.

## Definitions

- Lateness = cycle start minus its scheduled CLOCK_MONOTONIC time (producer-measured, LS_TR_CYCLE a[0]).
- Missed cycles = the producer's own overrun counter (LS_TR_CYCLE rsvd); records missing from the stream are counted separately (overrun or transport loss).
- Tick capture latency = odo capture time minus plant emit time, both on the target clock (LS_TR_TICK t_ns - a[0]); ticks with unknown emit time are excluded.
- Position error = estimated front (cycle record) minus true front linearly interpolated from plant truth records at the same target timestamp (pairs bracketed by > 25 ms are dropped).
- Stop margin = plant EoA (truth rsvd) minus true front at the first standstill that lasts to the end of the approach.
- The plant is SIMULATED (hardware-in-the-loop test bench); positions and stops are simulation ground truth.

Inputs (sha256):
- `A/raw.ndjson` e94e8d93aa80ab496f2e0834eee730899f4736a91e2a7585fd16230614c0a69b
- `B/raw.ndjson` 0a258794af20b59e5f91de59968b2adc98cfc53227859d0bfac0a32a6911fe2d
