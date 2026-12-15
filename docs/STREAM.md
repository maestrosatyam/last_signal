# LAST SIGNAL — event stream schema (NDJSON / SSE), schema v1

Owner: platform engineer. Producers: `target/dmi` (QNX, the product), `host/devsim`
(HOST-ONLY dev harness, **DEV ONLY — not QNX evidence**), `target/exporter`
(trace records). Consumer: `host/web`, `host/bench`.

Encoders: `target/dmi/ls_json.c` (shared by dmi, devsim and exporter, so the
stream is byte-for-byte the same shape everywhere).

## Two streams (design decision: the TEST BENCH must keep updating while the dmi is killed)

| Stream | Where | Carries | Killable? |
|---|---|---|---|
| **DMI** `GET /events` (SSE) on :8080 | QNX `dmi` / devsim | `track`, `hello`, `dmi_start`, `status`, `advice`, `event` | **yes** — it is the dmi. `EventSource` reconnects (`retry: 1000`). |
| **BENCH** `GET /bench-events` (SSE) | target: `exporter` NDJSON on TCP :9100 → host relay (`host/bench/relay.py`, the only relay; serves :8081) · devsim: :8081 | `track`, `truth`, `cycle`, `tick` (thinned), `event`, `metrics`, `aspects`, `health` (additive) | no — independent of the dmi |

Other endpoints:

| Endpoint | Producer | Format |
|---|---|---|
| `POST /input` on :8080 | dmi / devsim | body `{"power_notch":0..4,"service_brake":0..3,"acknowledge":0|1}`; any subset. 200 `{"ok":true}`, 400 out-of-range, 503 if a peer did not answer within 50 ms (QNX). dmi forwards `LS_MSG_DRIVER_INPUT` (notch/brake → plant, acknowledge → enforcer). |
| `POST /inject` on :8081 (also :8080) | **devsim only** | `{"kind":"kill"|"restart"|"denied"|"das_slow"|"stall"}` → event with `"synthetic":true`. `kill` really closes the devsim DMI listener for `--dmi-restart-ms` (default 2000) then reopens it (synthetic `kill` + `restart` events on the bench stream). Never evidence. |
| `GET /health` | dmi / devsim (both ports) | `{"ok":true,"source":"…","sse_clients":n}` |
| `GET /<file>` | dmi / devsim (both ports) | static files from the web root (`host/web` on host; `/data/lastsignal/web` on target). |
| TCP :9100 | exporter (QNX) | NDJSON, one object per line: decoded `cycle`, `tick`, `truth`, `event`, plus exporter `metrics`. |
| `--record file.ndjson` | devsim | every object of both streams, once, one per line. |

devsim: `host/devsim/devsim --web host/web` (DMI :8080, BENCH :8081).
`--film` runs scenario `approach` with the film timeline (t0 = 10.0 s
dmi kill + restart after 2 s; t0+4.5 s two `denied`; t0+10.5 s `stress_on`) —
all of those events are `"synthetic":true` in devsim (no processes, no secpol,
no load exist there). devsim measured (host, DEV ONLY): SBI 11.75 s, EBI
13.25 s, standstill 43.40 s = t0 + 33.4 s, 215 m before S3.

Recording an SSE stream: `curl -sN http://HOST:8081/bench-events | sed -un 's/^data: //p' > run.ndjson`.

## Common fields (every object)

| Field | Meaning |
|---|---|
| `v` | schema version (1) |
| `type` | `track` `status` `truth` `advice` `event` `metrics` `trace` |
| `source` | `devsim` (host Linux dev harness — **never Live, never evidence**), or the dmi/exporter `--source` label: `qnx-qemu`, `qnx-pi5`. The UI must show a DEV ONLY banner whenever `source=="devsim"` and a REPLAY watermark for recorded files. |
| `t_ns` | producer clock in ns. devsim: simulated time since start. QNX: target monotonic clock (`ls_now_ns`). Never compare with host clocks. |

Units everywhere: mm, mm/s, mm/s², ns/us as named in the key.

## `track` (once per connection, first message)

`label` ("SIMULATED TRACK / TEST BENCH"), `length_mm`, `line_speed_mm_s`,
`overlap_mm`, `signals[] {id,pos_mm}`, `speed_restrictions[] {start_mm,end_mm,v_max_mm_s}`,
`gradients[] {start_mm,end_mm,permille}` (+ = uphill). Source of truth:
`target/plant/track.json` = `LSP_TRACK_DEFAULT` (unit-tested to agree).

## `status` (DMI, every supervision cycle, 20 Hz) — the onboard unit's view

All fields of `ls_status_t` (`target/common/ls_proto.h`) except `seqlock`:
`version, boot_nonce, cycle, t_cycle_ns, mode, brake_level, reason, traction_cut,
speed_mm_s, pos_mm, eoa_mm, svl_mm, v_permitted_mm_s, v_warning_mm_s, v_sbi_mm_s,
v_ebi_mm_s, target_dist_mm, target_speed_mm_s, missed_cycles, tick_gaps,
lateness_p99_us, lateness_max_us, odo_age_ns`, plus decoded `mode_name`
(`STANDSTILL FS IND OVS WRN INT_SB INT_EB TRIP`) and `reason_name`
(`NONE SBI EBI EOA_PASSED WATCHDOG ODO_FAULT`). `brake_level`: 0 none, 1 service,
2 emergency. `speed_mm_s`/`pos_mm` are **estimates** from odometry. A change
of `boot_nonce` means the enforcer restarted. On QNX the dmi reads this from
`/dev/shmem/ls_status` (seqlock) and only forwards a snapshot when `cycle`
changed; devsim lateness numbers are host-Linux wall-clock and meaningless.

## `cycle` (BENCH, 20 Hz) — one supervision cycle (decoded LS_TR_CYCLE)

`src` (1 enforcer, 2 seqloop), `cycle`, `t_ns` (= t_start), `lateness_ns`,
`pos_est_mm`, `t_end_ns`, `speed_est_mm_s`, `mode`, `mode_name`, `brake_level`,
`reason`, `reason_name`, `traction_cut`, `odo_age_us` (-1 = no tick yet),
`missed_cycles`. devsim: `lateness_ns` is host wall-clock (meaningless), `odo_age_us` 0.

## `tick` (exporter NDJSON; relay thins for the browser) — decoded LS_TR_TICK

`seq`, `t_ns` (capture), `t_emit_ns` (plant stamp, 0 unknown), `latency_ns`
(-1 unknown), `pos_mm`, `received`, `speed_mm_s`, `advance` (1 = no gap),
`tick_gaps`, `dups`. Not produced by devsim.

## `truth` (BENCH) — SIMULATED plant ground truth, decoded LS_TR_TRUTH

Bench stream fields (identical from exporter and devsim): `label`, `sim_ms`,
`pos_true_mm`, `ticks_emitted`, `energy_j`, `speed_true_mm_s`, `accel_mm_s2`,
`brake_decel_mm_s2`, `notch`, `brake_applied`, `traction_cut`,
`driver_service_brake`, `eoa_mm`. Signal aspects are NOT in the record: draw
the signal at `eoa_mm` red, the one before it yellow (caution), the rest green.
Plant publishes every 10 ms on target; devsim every 50 ms.

## `truth` (legacy, richer form from `ls_json_truth`, not currently streamed)

`label`, `scenario`, `seed`, `sim_ms`, `pos_true_mm`, `speed_true_mm_s`,
`accel_mm_s2`, `brake_decel_mm_s2` (applied, after build-up), `gradient_permille`,
`notch` (0..4), `driver_service_brake` (0..3), `brake_applied` (level from
/dev/brake: 0/1/2), `traction_cut`, `static_limit_mm_s`, `ticks_emitted`,
`energy_j` (traction energy at the wheel), `eoa_mm` (lineside authority),
`spad_signal_id` (0 = none), `signals[] {id,pos_mm,aspect}` with aspect
`danger|caution|clear`. Must always be drawn inside the labelled
SIMULATED TRACK / TEST BENCH panel, never in the DMI.

## `advice` (DMI, DAS ~2 Hz)

`action` (`power|coast|brake|suspended`), `action_id` (0/1/2/3), `confidence_pct`.
`suspended` (3, additive) means the DAS holds its advice while the protection
intervenes: status `brake_level` >= 1 or mode INT_SB/INT_EB/TRIP. In that case
`confidence_pct` is 0 and `model_out` is kept for the record.
`model_out[3]` (softmax), `inference_us` (measured; if `slow_ms` > 0 it
includes an **artificial, labelled** delay), `slow_ms`, `model` (e.g.
`das-mlp-v1 …` or `rule-fallback (no trained weights)`).

## `event`

`kind`, `synthetic` (true only for devsim `/inject`), `detail` (object). Kinds:

| kind | detail | producer |
|---|---|---|
| `devsim_start` / `hello` | `note`, `scenario`, `seed`, `driver` | devsim |
| `dmi_start` | `boot_nonce`, `restart` (true if a previous dmi instance existed) | dmi |
| `ma_update` | `signal_id`, `aspect`, `eoa_mm` | devsim / dmi (from status `eoa_mm` change) |
| `intervention` | `mode`, `reason`, `brake_level`, `speed_mm_s`, `pos_mm`, `eoa_mm` | devsim / dmi (status mode transition into INT_SB, INT_EB, TRIP) |
| `eb_release` | `{}` | devsim / dmi |
| `stopped` | `pos_true_mm`, `eoa_mm`, `margin_mm` (EoA − true front; negative = overrun) | devsim / dmi (from truth) |
| `spad` | `signal_id` (signal passed at danger, ground truth) | devsim / dmi |
| `driver_input` | `power_notch`, `service_brake`, `acknowledge` | devsim / dmi |
| `denied` | `who`, `what` (`open /dev/brake`, `name_open lastsignal/enforcer`), `errno`, `errno_name` | das `--misbehave` → dmi |
| `kill` / `restart` | `proc`, `pid`, `status` / `signal`, `restarts` | lsrun → event board → dmi |
| `das_slow` | `slow_ms` | das |
| `stall`, `stress_on` | (devsim synthetic only; on target the bench orchestrator logs stress) | devsim |
| `start`, `mode`, `brake_cmd`, `wd_trip`, `ack`, `ma`, `io_error`, `tick_gap`, `overrun` | vital LS_TR_EVENT decoded by the exporter: `detail` = `{ring, code, src, seq, a1, a2, b[4]}` (meaning per `ls_proto.h`) | exporter (BENCH) |
| `not_denied`, `misbehave_error` | das `--misbehave` attempt that was NOT refused with EPERM/EACCES (reported honestly) | das → dmi |

## `metrics` (BENCH, 1 Hz)

`cycles, missed_cycles, lateness_p99_us, lateness_max_us, ticks_emitted,
ticks_counted, tick_gaps, pos_err_mm, pos_err_max_mm, ring_drops, sse_clients,
sse_dropped, denied, advice_count, uptime_ms`. `pos_err_mm` = estimated − true
front at the same instant on the same clock (devsim: exact; QNX: dmi pairs the
status and plant snapshots by timestamp, accuracy ≤ one plant publish period, 10 ms).

## `aspects` (BENCH, 1 Hz and once on every bench connection) — additive, schema v1

Added 2026-12-15 by the UX engineer (co-owner of this file; additive only). Lets the bench draw lit signal
heads without the DMI stream. `signals[] {id, pos_mm, aspect}`, aspect `danger|caution|clear` as
shown at the lineside (devsim: `lsp_shown_aspect`). **Target exporter / relay: please emit the same
record** (from the plant's lineside state) at 1 Hz and on connect. Target exporter: DONE
(2026-12-15), read from the plant snapshot `/ls_plant`, with a `label` field. Ground truth of the simulation → TEST BENCH only.

## `health` (BENCH, 1 Hz per process) — additive, schema v1

Added 2026-12-15 by the UX engineer. Liveness of processes that otherwise produce no bench records.
Common: `proc` (`brake` | `vitalwd` | any process name), `alive` (bool), optional `pid`, `restarts`,
`in_process` (true when the role is a function inside one process, as in devsim — never a real
process claim), `note`.
- `proc:"brake"`: `level` (0/1/2), `traction_cut`, `latched` (EB latched), `actuator_latch`
  (`LSP_ACT_LATCH_*`), optional `commands_accepted`, `commands_rejected` (from `DCMD_LS_BRAKE_GET`).
- `proc:"vitalwd"`: `armed` (bool), `last_heartbeat_cycle`, `missed_heartbeats`.
**Target exporter: DONE (2026-12-15).** The data comes from read-only seqlock snapshots that
brake (`/ls_brake`, refreshed at least every 200 ms) and vitalwd (`/ls_vitalwd`, every check)
publish. It does not use `DCMD_LS_BRAKE_GET`, so the exporter needs no channel to the brake.
`alive` = snapshot younger than 1 s. Extra fields: brake `pid`, `reason`, `age_ns`
(`actuator_latch` comes from the plant snapshot, -1 if absent); vitalwd `pid`, `tripped`,
`brake_rc`, `age_ns`. No `in_process`. The UI shows "no report" for a process with no `health`, `kill` or
`restart` record, and "in-process (devsim)" when `in_process` is true.

## `run` (optional, first line of a recording or sent by the relay) — additive

`run_id`, `condition` (`A|B|C`), `target` (identity string, e.g. `uname -a` of the QNX guest). The UI
shows these in the bench provenance line; without it the line says "not in stream".
Target exporter (2026-12-15): this is the first line of `--out` and of every
:9100 connection, followed by `aspects`. It also carries `boot_nonce` (the
exporter's) and `vital_boot_nonce` (from `ls_status`, 0 if absent). Use
`exporter --run-id ID --condition C [--target-id S]`; the default target is
`uname()`. devsim sends `run` on bench connect with `run_id` `devsim-s<seed>`.

## `trace` (exporter :9100 only)

`ring` (`cycles|ticks|truth|events|…`), `kind` (`cycle|tick|truth|event`),
`kind_id`, `src`, `seq`, `t_ns`, `a[3]`, `b[4]`, `rsvd` — the raw 64-byte
`ls_trace_t`. Field meaning per kind is defined by the producer:

- `truth` (plant, src 6 = `LS_SRC_PLANT`): `a=[pos_true_mm, ticks_emitted, energy_j]`,
  `b=[speed_mm_s, accel_mm_s2, brake_decel_mm_s2, notch | brake_level<<8 | traction_cut<<16 | driver_service<<24]`,
  `rsvd = eoa_mm`. Logged every 10 ms.
- `event` from platform processes (src 10 das, 11 lsrun, 12 dmi):
  `a[0]=event code` (1 denied, 2 kill, 3 restart, 4 das_slow, 5 dmi_start),
  `a[1]=pid`, `a[2]=errno or signal`, `b[0]=restarts`.
- `cycle`, `tick`, vital `event`: defined in `target/common/ls_proto.h` ("Trace field
  meanings"); src 1 enforcer, 2 seqloop, 3 odo, 4 brake, 5 vitalwd (`LS_SRC_*`).

Exporter also emits `{"type":"metrics","source":…,"ring_drops":n,"rings":{"cycles":{"records":…,"drops":…,"attached":true},…}}`
once per second.
