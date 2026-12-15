/* Host test for host/web/js/model.js (no browser): node host/web/tests/model_test.js
   Checks the display-loss catch-up arithmetic (review M1) and the safe-stop outcome (B1). */
'use strict';
const fs = require('fs');
const path = require('path');
const vm = require('vm');
const ctx = { window: {}, console };
vm.createContext(ctx);
for (const f of ['format.js', 'model.js']) vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'js', f), 'utf8'), ctx, { filename: f });
const LS = ctx.window.LS;
let fail = 0;
const check = (ok, msg) => { console.log((ok ? 'PASS ' : 'FAIL ') + msg); if (!ok) fail++; };

/* 1. catch-up: 2.0 s gap at a 50 ms cycle must report 40 cycles, even if the summary is
      finalised later while new cycles keep arriving */
{
  const S = LS.fresh();
  const st = (cycle, t_ms) => LS.apply(S, { type: 'status', t_ns: t_ms * 1e6, cycle, mode: 1, speed_mm_s: 30000, pos_mm: 1e6 + cycle * 1500, eoa_mm: 4e6, missed_cycles: 0, boot_nonce: '7' });
  for (let c = 0; c <= 100; c++) st(c, c * 50);          /* last status before loss: cycle 100, t = 5.000 s */
  LS.linkLost(S, 10000);
  LS.linkRestored(S, 12000);
  for (let c = 140; c <= 200; c++) st(c, c * 50);        /* first after reconnect: cycle 140, t = 7.000 s; then 60 more */
  LS.tickCatchup(S, 12000 + 3000);                       /* finalise after the collection window */
  const m = S.messages.find((x) => x.kind === 'catchup');
  check(m && /2\.00 s gap: 40 supervision cycles, 0 missed/.test(m.detail), 'catch-up counts cycles in the gap only: ' + (m && m.detail));
  const gap = 2.0, period = 0.05;
  const n = Number(/(\d+) supervision cycles/.exec(m.detail)[1]);
  check(Math.abs(n - gap / period) <= 1, `cycles (${n}) agree with gap/period (${gap / period}) within ±1`);
}

/* 2. safe stop: EB intervention, then standstill -> outcome from the onboard estimate */
{
  const S = LS.fresh();
  LS.apply(S, { type: 'track', length_mm: 6e6, line_speed_mm_s: 44444, signals: [{ id: 3, pos_mm: 4300000 }], speed_restrictions: [] });
  LS.apply(S, { type: 'status', t_ns: 1e9, cycle: 1, mode: 1, speed_mm_s: 35000, pos_mm: 3500000, eoa_mm: 4300000, brake_level: 0 });
  LS.apply(S, { type: 'status', t_ns: 2e9, cycle: 2, mode: 6, reason: 2, speed_mm_s: 34000, pos_mm: 3535000, eoa_mm: 4300000, brake_level: 2 });
  LS.apply(S, { type: 'status', t_ns: 40e9, cycle: 3, mode: 6, reason: 2, speed_mm_s: 0, pos_mm: 4084500, eoa_mm: 4300000, brake_level: 2 });
  const ss = LS.safeStop(S);
  check(ss && ss.mm === 215500 && ss.eb, 'safe stop margin = EoA - estimated front (215.5 m), EB');
  LS.apply(S, { type: 'event', t_ns: 40.1e9, kind: 'stopped', detail: { margin_mm: 215384 } });
  check(S.stop.truth_mm === 215384 && LS.safeStop(S, true).mm === 215384, 'true-front margin kept alongside the estimate');
}
/* 3. freshness: a connected stream that stops delivering status turns stale after 1.0 s,
      the bench counts cycles since the stall, and fresh status clears it */
{
  const S = LS.fresh(), B = LS.fresh();
  const st = (X, cycle, wall) => { LS.apply(X, { type: 'status', t_ns: cycle * 50e6, cycle, mode: 1, speed_mm_s: 30000, pos_mm: 1e6, eoa_mm: 4e6, missed_cycles: 0 }); LS.noteRx(X, wall); };
  for (let c = 0; c <= 20; c++) { st(S, c, c * 100); st(B, c, c * 100); }   /* ~10 Hz, last at wall 2000 ms */
  check(!LS.checkStale(S, 2900, 1000, B) && !S.stale, 'not stale 0.9 s after the last status');
  for (let c = 21; c <= 31; c++) st(B, c, c * 100);                            /* bench keeps going */
  check(LS.checkStale(S, 3100, 1000, B) && S.stale && S.stale.bench.cycle === 31, 'stale at 1.1 s; bench baseline captured');
  check(!LS.checkStale(S, 3400, 1000, B), 'stale reported once, not repeatedly');
  for (let c = 32; c <= 60; c++) st(B, c, c * 100);
  check(B.status.cycle - S.stale.bench.cycle === 29 && !B.stale, 'bench counts 29 cycles since the stall and stays fresh');
  check(!LS.checkStale(B, 6000 + 1400, 1500, null) && LS.checkStale(B, 6000 + 1600, 1500, null), 'bench stale threshold 1.5 s');
  st(S, 21, 7700);
  check(S.stale === null && S.events.some((e) => e.kind === 'stale' && /fresh again/.test(e.html)), 'fresh status clears stale automatically');
}

/* Real QNX events must render as text, never "[object Object]" (film review): replay the committed
   final run's condition B stream through the model and scan every event-log entry. */
{
  const raw = path.join(__dirname, '..', '..', '..', 'evidence', 'runs', 'final-20261215T0741Z', 'B', 'raw.ndjson');
  if (fs.existsSync(raw)) {
    const S = LS.fresh();
    for (const line of fs.readFileSync(raw, 'utf8').split('\n')) { if (!line) continue; try { LS.apply(S, JSON.parse(line)); } catch (e) { /* skip */ } }
    const bad = S.events.filter((e) => /\[object Object\]/.test(e.html || ''));
    const modes = S.events.filter((e) => e.kind === 'mode').length, brakes = S.events.filter((e) => e.kind === 'brake').length;
    check(bad.length === 0 && modes > 0 && brakes > 0, `QNX run events render as text (${S.events.length} events, ${modes} mode, ${brakes} brake, ${bad.length} "[object Object]")`);
  }
}
process.exitCode = fail ? 1 : 0;
