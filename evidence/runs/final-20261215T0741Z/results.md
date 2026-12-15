# LAST SIGNAL bench results - run `final-20261215T0741Z`

**QNX target run - raw data in this directory**

- **Where this ran:** QNX 8.0 on QEMU/KVM (x86_64, 1 vCPU), secpol secure (target/secpol/lastsignal.policy) | target: QNX noname 8.0.0 2026/10/30-09:10:05EDT x86pc x86_64 | host: QEMU/KVM on i7-3610QM, thermal-limited laptop
- **Clock:** target CLOCK_MONOTONIC ns (ls_now_ns) for every timing; host clocks never subtracted from target clocks
- **Mode:** LIVE RUN
- **Seed:** 1  |  **Load:** stress: 8 spinning threads SCHED_RR prio 11..20 (--prio-spread) + 2 IPC request/reply pairs, from t=10 s to the end of the approach; plus das --slow-ms 400 (ARTIFICIAL) --misbehave (RR 21) from t=8 s
- **Generated:** 2026-12-15T08:01:38+00:00 by host/bench/stats.py (percentiles are nearest-rank)

## Conditions
- **A** - seqloop - sequential baseline, with interference: 4 approaches, N = 1388 supervision cycles
- **B** - isolated processes, with interference: 4 approaches, N = 6493 supervision cycles
- **C** - isolated processes, no interference (control): 4 approaches, N = 6391 supervision cycles
- Note: A has no separate display process to kill: the display fault in A is the stalled display client only (seqloop renders the DMI in-line). B gets the same stalled client plus kill -9 of the dmi at t=6 s.
- Note: A calls the real advisor in-line (seqloop links das_mlp); seqloop's --das-slow-at-ms/--das-delay-ms apply the same artificial 400 ms slow-advisor fault at t=8 s that B's separate das process receives (labelled artificial in both).
- Note: C runs the B process set with no interference: it is the control, not a third design.
- Note: A uses brake -s trust (brake trusts the client's standstill claim) because /dev/odo is served by seqloop itself; B/C use brake's default odo standstill check (target/brake/brake.c header).

## Results

| Metric | unit | A | B | C |
|---|---|---|---|---|
| N supervision cycles | count | 1388 | 6493 | 6391 |
| cycle lateness p50 | us | 355015.6 | 909.2 | 941.7 |
| cycle lateness p95 | us | 395033.0 | 1005.0 | 1047.5 |
| cycle lateness p99 | us | 399994.6 | 1047.4 | 1067.3 |
| cycle lateness max | us | 401043.4 | 1110.1 | 4593.9 |
| cycles under full interference (after last interference start) | count | 742 | 5976 | 0 |
| cycle lateness p99 under full interference | us | 400070.6 | 963.5 | n/a |
| cycle lateness max under full interference | us | 401043.4 | 1105.0 | n/a |
| approaches whose intervention began under full interference | count | 0 | 4 | 0 |
| missed cycles (producer counter) | count | 5304 | 0 | 0 |
| cycles late >= 1 period (50 ms) | count | 756 | 0 | 0 |
| cycle records missing from stream | count | 0 | 0 | 0 |
| odometry age at cycle start p99 | us | 40099982 | 17176009 | 17213981 |
| tick capture latency p50 | us | n/a | 4.3 | 10.4 |
| tick capture latency p99 | us | n/a | 16.4 | 28.5 |
| tick capture latency max | us | n/a | 40.6 | 142.4 |
| tick latency samples | count | 0 | 31324 | 30537 |
| tick gaps (sequence advance > 1) | count | 0 | 0 | 0 |
| tick records missing from stream | count | 0 | 0 | 0 |
| max abs position error (est - truth, same t) | mm | 735677.2 | 268.8 | 251.9 |
| p99 abs position error | mm | 723082.3 | 246.6 | 246.1 |
| position pairs | count | 1388 | 6493 | 6391 |
| worst stop margin (+ before signal, - overrun) | m | 1373.08 | 362.94 | 345.06 |
| approaches that passed EoA | count | 0 | 0 | 0 |
| approaches with no standstill | count | 0 | 0 | 0 |
| unauthorised attempts denied | count | 59 | 120 | 0 |
| unauthorised attempts NOT denied | count | 0 | 0 | 0 |
| ring drops | records | 0 | 0 | 0 |

## Stop position per approach (m; + = stopped before the signal / EoA, - = overrun)

- **A**: #1 1373.17 m; #2 1373.08 m; #3 1373.17 m; #4 1373.08 m
- **B**: #1 362.94 m; #2 362.94 m; #3 364.35 m; #4 362.99 m
- **C**: #1 362.94 m; #2 362.94 m; #3 345.06 m; #4 365.29 m

## Denied attempts by errno

- **A**: denied {"EPERM": 59}; not denied 0; brake commands rejected none; counted from: stream (exporter event boards)
- **B**: denied {"EPERM": 120}; not denied 0; brake commands rejected none; counted from: stream (exporter event boards)
- **C**: denied none; not denied 0; brake commands rejected none; counted from: none

## B vs A

| Metric | A | B | verdict |
|---|---|---|---|
| lateness p50 (us) | 355015.6 | 909.2 | B better |
| lateness p95 (us) | 395033.0 | 1005.0 | B better |
| lateness p99 (us) | 399994.6 | 1047.4 | B better |
| lateness max (us) | 401043.4 | 1110.1 | B better |
| missed cycles (producer counter) | 5304 | 0 | B better |
| cycles late >= 1 period | 756 | 0 | B better |
| tick capture latency p50 (us) | n/a | 4.3 | n/a (not measured in both) |
| tick capture latency p99 (us) | n/a | 16.4 | n/a (not measured in both) |
| tick capture latency max (us) | n/a | 40.6 | n/a (not measured in both) |
| tick gaps | 0 | 0 | equal |
| max |position error| (mm) | 735677.2 | 268.8 | B better |
| signal overruns (approaches) | 0 | 0 | equal |
| ring drops | 0 | 0 | equal |
| worst stop margin (m, + = before signal) | 1373.1 | 362.9 | B NOT better (stopped closer to / further past the signal, worst approach) |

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
- `A/raw.ndjson` b97cc950c344dc16270acb2169a926614e10525c4391debbf46f964e664855e5
- `B/raw.ndjson` 93b3473342cbdb46fea784f49d162fce15089623b402d850c0c6228de000b443
- `C/raw.ndjson` e5e0da988547c02dde424b3e41ce2b3b5b94c3755fe7973018e8cd08adc6dfad
