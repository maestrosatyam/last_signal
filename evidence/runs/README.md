# evidence/runs — how to read a run directory

Each subdirectory is one benchmark run produced by `host/bench/run.py` (or
`host/bench/repro.sh`) on a QNX 8.0 target. Nothing here comes from `host/devsim`:
the relay and `stats.py` refuse any stream whose records say `"source":"devsim"`,
and devsim self-tests write only under `/tmp`.

```
evidence/runs/<run_id>/            run_id = <UTC start>-<source>-s<seed>, e.g. 20261215T101500Z-qnx-qemu-s1
  run.json                         manifest: status, seed, scenario (full copy), exact load, asymmetries,
                                   target identity (uname -a, pidin info), qcc variant, binary sha256,
                                   host identity + label, thermal readings, every interference step with
                                   the exact command and planned time, relay health per approach
  run.log                          orchestrator log (host UTC)
  <A|B|C>/raw.ndjson               the exporter stream exactly as received over TCP :9100 — the primary data
  <A|B|C>/markers.ndjson           run.py markers: {"line": N, "label": ...} = "before raw line N";
                                   host UTC only (approach_start, plant_start_approx, display_stall,
                                   dmi_kill, das_misbehave, stress_on, approach_end)
  <A|B|C>/relay.log.ndjson         relay link up/down, partial lines discarded, SSE drops (host clock)
  <A|B|C>/plan_<cond>.txt          the exact lsrun plan used (generated from target/lsrun/plan_*.txt)
  <A|B|C>/target-logs/approachK/   stdout/stderr of every target process, pidin snapshot, and
                                   exporter-target.ndjson (the exporter's own on-target copy, for cross-checking raw.ndjson)
  results.json / results.md        computed by host/bench/stats.py
  csv/<cond>_{cycles,ticks,truth,events}.csv   one row per record, with approach number
  charts/*.svg                     host/bench/charts.py (lateness exceedance, position error, stop position)
  replay/                          only if someone ran `repro.sh --replay`: recomputed, labelled REPLAY
```

## Conditions

| | process set | interference |
|---|---|---|
| **A** | `seqloop` sequential baseline (supervision + odometry + in-line DMI + in-line DAS in one loop) | yes |
| **B** | isolated processes: odo, brake, vitalwd, enforcer, dmi, das (+ plant, exporter) | yes |
| **C** | same as B | none (control) |

The interference timeline, seed and load are in `run.json` → `scenario.interference`
and `load`. Where A and B cannot receive identical faults (A has no separate display
process to kill; seqloop's in-line DAS has no runtime slow switch), the difference is
written in `run.json` → `asymmetries` and repeated in `results.md`.

## Clocks

- Every `t_ns` in `raw.ndjson` is the **target** `CLOCK_MONOTONIC` (`ls_now_ns`).
  Lateness, tick latency and position pairing only subtract target times from target times.
- Host times appear only in `markers.ndjson`, `relay.log.ndjson`, `run.log` and `run.json`.
  A marker is placed in the stream by **line index**, never by clock: fault times derived
  from markers are "first target timestamp after the marker" and are labelled approximate.

## Metrics (see `results.md` → Definitions)

N cycles; lateness p50/p95/p99/max (nearest-rank, µs); missed cycles (producer counter)
and cycle records missing from the stream (separately); tick capture latency
p50/p99/max (plant emit → odo capture, target clock); tick gaps; max |position error|
(estimate − interpolated truth at the same target timestamp); stop position relative to
the signal/EoA (m; negative = overrun); denied attempts by errno (and attempts NOT
denied); ring drops from exporter metrics. `results.md` lists every metric where B is
**not** better than A.

## Where it ran

Every `results.md` starts with a "Where this ran" line built from `run.json`
(e.g. *QNX 8.0 on QEMU/KVM (x86_64) | target: QNX … | host: QEMU/KVM on i7-3610QM,
thermal-limited laptop*). QEMU numbers are functional evidence on a 2012 laptop that
throttles under load, not a statement about QNX on real hardware. Pi 5 runs, if any,
are separate run directories with source `qnx-pi5`.

## Recompute (REPLAY)

```sh
host/bench/repro.sh --replay evidence/runs/<run_id>
```
recomputes `stats` and `charts` from the committed `raw.ndjson` into `<run_id>/replay/`
(labelled REPLAY) and reports whether the numbers match the committed `results.json`.
No target is involved; a replay is never presented as a live run.
