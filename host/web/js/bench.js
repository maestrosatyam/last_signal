/* TEST BENCH rendering — the simulated track, vital timing, processes, events.
   Everything here is labelled as simulation / measurement, never as the product. */
(function () {
  'use strict';
  const LS = window.LS;
  const { el, clear, isNum, kmh } = LS;
  const $ = (id) => document.getElementById(id);
  const fit = (s) => LS.DMI.fit(s);

  const dmiS = () => (LS.BENCH.dmiState ? LS.BENCH.dmiState() : null);
  const srcOf = (S) => String(S.run.source || '').toLowerCase();

  /* ---------------- provenance: one line ---------------- */
  let runSig = '';
  function renderRun(S) {
    const r = S.run;
    const Dn = dmiS();
    const nonce = r.boot_nonce != null ? r.boot_nonce : (S.status && S.status.boot_nonce != null ? S.status.boot_nonce : (Dn && Dn.status ? Dn.status.boot_nonce : null));
    const sig = JSON.stringify(r) + nonce;
    if (sig === runSig) return;
    runSig = sig;
    const src = srcOf(S);
    LS.setText($('provRun'), r.run_id ? 'run ' + r.run_id : (r.scenario ? `scenario ${r.scenario} · seed ${r.seed}` : 'run id not in stream'));
    LS.setText($('provNonce'), nonce != null ? LS.hex(nonce) : '—');
    LS.setText($('provCond'), r.condition ? `condition ${r.condition}${r.conditionText ? ' — ' + r.conditionText : ''}` : 'condition not in stream');
    LS.setText($('provTarget'), r.target || (src === 'devsim' ? 'host Linux devsim — no QNX target' : src ? 'source ' + src : 'target not in stream'));
    /* never claim a /dev/odo path on the host dev harness */
    LS.setText($('benchSub'), src === 'devsim' ? 'Not a real train. Host devsim simulation — DEV ONLY.'
      : 'Not a real train. Hardware-in-the-loop style simulation feeding /dev/odo.');
  }

  function sigName(s) { return s.name || ('S' + s.id); }
  /* aspects: bench ground truth first, then movement-authority updates, then the cab's MA */
  function aspectOf(S, s) {
    const D = dmiS();
    return S.aspects[s.id] || S.maAspects[s.id] || (D && D.maAspects[s.id]) || s.aspect || 'unknown';
  }
  /* distance from the true train front to the first signal at danger ahead (or the stop margin) */
  function redAhead(S) {
    const T = S.track, tr = S.truth;
    if (!T || !tr || !isNum(tr.pos_mm)) return null;
    let best = null;
    for (const s of T.signals) {
      if (aspectOf(S, s) !== 'danger') continue;
      if (s.pos_mm >= tr.pos_mm - 1000 && (!best || s.pos_mm < best.pos_mm)) best = s;
    }
    return best ? { sig: best, mm: best.pos_mm - tr.pos_mm } : null;
  }

  /* standstill (true speed 0) with the brake applied or after a reported stop */
  function benchStopped(S) {
    const tr = S.truth, st = S.status;
    if (!tr || !isNum(tr.speed_mm_s) || tr.speed_mm_s !== 0) return false;
    return !!(S.stop || (st && st.brake_level > 0) || (tr.brake && tr.brake > 0));
  }

  /* ---------------- hero rail: whole route, lit signals, stop margin ---------------- */
  function renderTrackAll(S) {
    const svg = $('trkAll');
    const { w, h } = fit(svg);
    clear(svg);
    const T = S.track, st = S.status, tr = S.truth;
    const F = document.body.classList.contains('film') ? 1.3 : 1;
    const pad = 18;
    const railY = h - 30 * F;
    if (!T) {
      const t = el('text', { x: w / 2, y: h / 2, 'text-anchor': 'middle', 'font-size': 14 * F, fill: '#93a4b8' }, svg);
      t.textContent = 'Track description not received';
      return;
    }
    const L = T.length_mm;
    const x = (mm) => pad + (w - 2 * pad) * (mm / L);
    for (const r of T.restrictions) {
      const x0 = x(r.start_mm), x1 = x(r.end_mm);
      el('rect', { x: x0, y: railY - 12, width: Math.max(2, x1 - x0), height: 7, rx: 2, fill: 'rgba(246,208,77,.18)', stroke: 'rgba(246,208,77,.6)', 'stroke-width': 1 }, svg);
      const t = el('text', { x: (x0 + x1) / 2, y: railY + 23 * F, 'text-anchor': 'middle', 'font-size': 12 * F, 'font-weight': 700, fill: '#f6d04d' }, svg);
      t.textContent = LS.fint(kmh(r.v_mm_s)) + ' km/h';
    }
    el('line', { x1: pad, x2: w - pad, y1: railY, y2: railY, stroke: '#5a6672', 'stroke-width': 4, 'stroke-linecap': 'round' }, svg);
    const km = L / 1e6;
    const stepKm = km > 20 ? 5 : km > 8 ? 2 : km > 3 ? 1 : 0.5;
    for (let k = 0; k <= km + 1e-6; k += stepKm) {
      const xx = x(k * 1e6);
      el('line', { x1: xx, x2: xx, y1: railY + 4, y2: railY + 9, stroke: '#5a6672', 'stroke-width': 1 }, svg);
      if (T.restrictions.some((r) => Math.abs((x(r.start_mm) + x(r.end_mm)) / 2 - xx) < 70 * F)) continue;
      const t = el('text', { x: xx, y: railY + 23 * F, 'text-anchor': 'middle', 'font-size': 12 * F, fill: '#93a4b8' }, svg);
      t.textContent = (Number.isInteger(k) ? k : k.toFixed(1)) + ' km';
    }
    /* end of authority and supervised location (from the onboard status / lineside truth) */
    const eoa = st && isNum(st.eoa_mm) ? st.eoa_mm : (tr && isNum(tr.eoa_mm) ? tr.eoa_mm : null);
    if (eoa !== null) {
      const xx = x(eoa);
      el('path', { d: `M${xx} ${railY - 14} v28`, stroke: '#ef3340', 'stroke-width': 4 }, svg);
      const svl = st && isNum(st.svl_mm) ? st.svl_mm : null;
      if (svl !== null) el('path', { d: `M${x(svl)} ${railY - 9} v18`, stroke: '#ef3340', 'stroke-width': 2, 'stroke-dasharray': '3 3' }, svg);
    }
    /* signals, lit; the red one gets a halo */
    const head = 1.15 * F;
    for (const s of T.signals) {
      const xx = x(s.pos_mm);
      const asp = aspectOf(S, s);
      const hy = 30 * F;
      el('line', { x1: xx, x2: xx, y1: railY - 2, y2: hy + 18 * head, stroke: '#93a4b8', 'stroke-width': 2 }, svg);
      if (asp === 'danger') el('circle', { cx: xx, cy: hy - 2, r: 22 * head, fill: 'rgba(239,51,64,.22)' }, svg);
      LS.DMI.aspectGlyph(svg, xx, hy, asp, head);
      const t = el('text', { x: xx + 14 * head, y: hy - 6 * F, 'font-size': 14 * F, 'font-weight': 800, fill: '#eef3f7' }, svg);
      t.textContent = sigName(s);
    }
    /* train: true front (solid) and the onboard estimate (blue caret) */
    if (tr && isNum(tr.pos_mm)) {
      const xx = x(tr.pos_mm);
      el('rect', { x: xx - 40 * F, y: railY - 11 * F, width: 40 * F, height: 14 * F, rx: 4, fill: '#eef3f7' }, svg);
      el('path', { d: `M${xx} ${railY - 11 * F} l${9 * F} ${7 * F} -${9 * F} ${7 * F} z`, fill: '#eef3f7' }, svg);
    }
    if (st && isNum(st.pos_mm)) {
      const xx = x(st.pos_mm);
      el('path', { d: `M${xx} ${railY + 5} v12 M${xx - 5} ${railY + 17} h10`, stroke: '#82c8ff', 'stroke-width': 2, fill: 'none' }, svg);
    }
    /* stop margin / distance to the red signal: a dimension bracket, big enough for a phone */
    const ra = redAhead(S);
    const stopped = benchStopped(S);
    const mm = stopped && S.stop && isNum(S.stop.truth_mm) ? S.stop.truth_mm : ra ? ra.mm : null;
    if (ra && mm !== null && tr && isNum(tr.pos_mm)) {
      const a = x(tr.pos_mm) + 10 * F, b = x(ra.sig.pos_mm), yy = railY - 16 * F;
      if (b - a <= 6) {
        /* margin too small for the route scale: label it at the signal */
        const t = el('text', { x: Math.min(b, w - pad - 10), y: railY - 22 * F, 'text-anchor': 'end', 'font-size': (stopped ? 26 : 18) * F, 'font-weight': 800, fill: stopped ? '#62dc93' : '#eef3f7', stroke: '#0c0f13', 'stroke-width': 5, 'paint-order': 'stroke' }, svg);
        t.textContent = stopped ? `stopped ${LS.fdist(mm / 1000)} m before red signal ${sigName(ra.sig)} ▸` : `${LS.fdist(mm / 1000)} m to red signal ${sigName(ra.sig)} ▸`;
        t.setAttribute('x', Math.max(pad + 300 * F, Math.min(b - 26 * F, w - pad)));
      } else {
        el('path', { d: `M${a} ${yy - 8} v16 M${a} ${yy} H${b} M${b} ${yy - 8} v16`, stroke: stopped ? '#62dc93' : '#eef3f7', 'stroke-width': 2.5, fill: 'none' }, svg);
        const label = stopped ? `stopped ${LS.fdist(mm / 1000)} m before red signal ${sigName(ra.sig)}` : `${LS.fdist(mm / 1000)} m to red signal ${sigName(ra.sig)}`;
        const fs = (stopped ? 30 : 20) * F;
        /* label to the left of the train, clear of the signal heads above */
        const leftRoom = a - pad > 480 * F;
        const t = el('text', { x: leftRoom ? a - 6 : b + 30 * F, y: railY - 26 * F, 'text-anchor': leftRoom ? 'end' : 'start', 'font-size': fs, 'font-weight': 800, fill: stopped ? '#62dc93' : '#eef3f7', stroke: '#0c0f13', 'stroke-width': 5, 'paint-order': 'stroke' }, svg);
        t.textContent = label;
      }
    }
  }

  /* ---------------- track: error lens around the train front ---------------- */
  const NICE = [0.5, 1, 2, 5, 10, 20, 50, 100, 200, 500];
  let lensHalf = 1;
  function renderTrackZoom(S) {
    const svg = $('trkZoom');
    const { w, h } = fit(svg);
    clear(svg);
    const st = S.status;
    const tRef = st && st.t != null ? st.t - (isNum(st.odo_age_ns) ? st.odo_age_ns : 0) : null;
    const truePos = LS.truthAt(S, tRef);
    let estPos = st ? st.pos_mm : undefined;
    const rd = (id, v) => { LS.setText($(id), v); };
    if (!isNum(truePos) && !isNum(estPos)) {
      const t = el('text', { x: w / 2, y: h / 2 + 4, 'text-anchor': 'middle', 'font-size': 12.5, fill: '#8795a3' }, svg);
      t.textContent = 'Waiting for position data';
      ['posTrue', 'posEst', 'posErr', 'spdTrue'].forEach((id) => rd(id, '—'));
      return;
    }
    const centre = isNum(truePos) ? truePos : estPos;
    /* prefer the stream's own same-instant error (metrics.pos_err_mm) when it is fresh */
    const M = S.metrics;
    const fresh = isNum(M.pos_err_mm) && (M.pos_err_t == null || S.t == null || S.t - M.pos_err_t < 2e9);
    let err = isNum(truePos) && isNum(estPos) ? estPos - truePos : null;
    if (fresh && isNum(truePos)) { err = M.pos_err_mm; estPos = truePos + err; }
    /* choose a scale that keeps the error readable, with hysteresis */
    const need = Math.max(0.5, err !== null ? Math.abs(err) / 1000 * 3 : 0.5);
    const want = NICE.find((n) => n >= need) || 500;
    if (want > lensHalf || want < lensHalf / 4) lensHalf = want;
    const half = lensHalf * 1000;
    const x = (mm) => w / 2 + (w / 2 - 20) * ((mm - centre) / half);
    const railY = h - 36;

    /* axle-tick grid: one tick per 0.25 m (LS_TICK_MM) */
    const tick = 250;
    const pxPerTick = (w / 2 - 20) * (tick / half);
    if (pxPerTick >= 5) {
      const first = Math.ceil((centre - half) / tick) * tick;
      for (let p = first; p <= centre + half; p += tick) {
        const xx = x(p);
        el('line', { x1: xx, x2: xx, y1: railY - 4, y2: railY + 4, stroke: '#2b3540', 'stroke-width': 2 }, svg);
      }
    }
    el('line', { x1: 8, x2: w - 8, y1: railY, y2: railY, stroke: '#46525e', 'stroke-width': 3 }, svg);
    const sc = el('text', { x: 10, y: 16, 'font-size': 11, fill: '#8795a3' }, svg);
    sc.textContent = w < 560 ? `±${lensHalf} m` : `Train front ±${lensHalf} m` + (pxPerTick >= 5 ? ' · tick marks = 0.25 m axle pulses' : '');
    if (err !== null && w >= 560) {
      const cap = el('text', { x: w - 10, y: 16, 'text-anchor': 'end', 'font-size': 12, 'font-weight': 700, fill: '#dfe6ec' }, svg);
      cap.textContent = `computer vs real: ${LS.fint(Math.abs(err))} mm ${err < 0 ? 'behind' : 'ahead'}`;
    }

    /* signals / EoA inside the window */
    if (S.track) for (const s of S.track.signals) {
      if (Math.abs(s.pos_mm - centre) < half) {
        const xx = x(s.pos_mm);
        el('line', { x1: xx, x2: xx, y1: railY, y2: railY - 52, stroke: '#8795a3', 'stroke-width': 1.5 }, svg);
        LS.DMI.aspectGlyph(svg, xx, railY - 62, S.aspects[s.id] || S.maAspects[s.id] || s.aspect || 'unknown', 0.7);
      }
    }
    if (isNum(truePos)) {
      const xx = x(truePos);
      el('path', { d: `M${Math.min(xx - 4, -10)} ${railY - 22} H${xx - 12} Q${xx} ${railY - 22} ${xx} ${railY - 10} V${railY - 4} H${Math.min(xx - 4, -10)} Z`, fill: 'rgba(223,230,236,.16)', stroke: '#dfe6ec', 'stroke-width': 1.5 }, svg);
      el('line', { x1: xx, x2: xx, y1: railY - 34, y2: railY + 10, stroke: '#eef3f7', 'stroke-width': 1.5 }, svg);
      const t = el('text', { x: xx - 6, y: railY + 22, 'text-anchor': 'end', 'font-size': 11.5, 'font-weight': 700, fill: '#eef3f7' }, svg);
      t.textContent = 'true';
    }
    if (isNum(estPos)) {
      const xx = x(estPos);
      el('line', { x1: xx, x2: xx, y1: railY - 50, y2: railY + 16, stroke: '#82c8ff', 'stroke-width': 2, 'stroke-dasharray': '5 3' }, svg);
      const t = el('text', { x: xx + 6, y: railY - 40, 'font-size': 11.5, 'font-weight': 700, fill: '#82c8ff' }, svg);
      t.textContent = 'estimated';
    }
    if (err !== null) {
      const a = x(truePos), b = x(estPos), yy = railY + 18;
      el('path', { d: `M${a} ${yy - 4} v8 M${a} ${yy} H${b} M${b} ${yy - 4} v8`, stroke: '#b4c0cb', 'stroke-width': 1.2, fill: 'none' }, svg);
      const t = el('text', { x: Math.max(a, b) + 8, y: yy + 4, 'font-size': 11.5, fill: '#b4c0cb' }, svg);
      t.textContent = `Δ ${LS.fint(err)} mm`;
    }
    rd('posTrue', isNum(truePos) ? LS.ffix(truePos / 1000, 2) : '—');
    rd('posEst', isNum(estPos) ? LS.ffix(estPos / 1000, 2) : '—');
    rd('posErr', err !== null ? (err > 0 ? '+' : '') + LS.fint(err) : '—');
    rd('spdTrue', S.truth && isNum(S.truth.speed_mm_s) ? LS.ffix(kmh(S.truth.speed_mm_s), 1) : '—');
  }

  /* ---------------- metrics ---------------- */
  function pickM(S, k) {
    const st = S.status || {};
    return isNum(st[k]) ? st[k] : S.metrics[k];
  }
  function renderMetrics(S) {
    const set = (id, v) => { LS.setText($(id), isNum(v) ? LS.fint(v) : '—'); };
    const M = S.metrics, st = S.status || {};
    const src = srcOf(S);
    set('mP99', pickM(S, 'lateness_p99_us'));
    set('mMax', pickM(S, 'lateness_max_us'));
    /* tick capture: only from odo trace records; say why when there are none */
    const tick = $('mTick');
    if (isNum(M.tick_p99_us)) { LS.setText(tick, `${LS.fint(M.tick_p99_us)} / ${LS.fint(M.tick_max_us)}`); LS.setText($('mTickUnit'), 'µs'); }
    else { LS.setText(tick, src === 'devsim' ? 'n/a on host devsim — no pulse path' : 'awaiting odo tick trace'); LS.setText($('mTickUnit'), ''); tick.className = 'na'; }
    if (isNum(M.tick_p99_us)) tick.className = 'num';

    /* tier 1: the three proof facts */
    const cycles = isNum(M.cycles) ? Math.max(M.cycles, st.cycle || 0) : st.cycle;
    const missed = pickM(S, 'missed_cycles');
    set('pCycles', cycles);
    const cs = $('pCyclesSub');
    const csk = isNum(missed) ? missed : 'x';
    if (cs._k !== csk) { cs._k = csk; clear(cs); if (isNum(missed)) { const b = LS.h('b', null, `${LS.fint(missed)} missed`); if (missed > 0) b.style.color = 'var(--st-int-text)'; cs.appendChild(b); cs.appendChild(document.createTextNode(' at a 50 ms period')); } }
    const pp = $('pPulses');
    LS.setText(pp, isNum(M.ticks_counted) && isNum(M.ticks_emitted) ? `${LS.fint(M.ticks_counted)} of ${LS.fint(M.ticks_emitted)}` : '—');
    const gaps = pickM(S, 'tick_gaps');
    LS.setText($('pPulsesSub'), (isNum(gaps) ? `${LS.fint(gaps)} sequence gaps` : '') + (src === 'devsim' ? ' · devsim counts in-process' : ''));
    const ra = redAhead(S);
    const stopped = benchStopped(S);
    if (stopped && (S.stop || ra)) {
      const mm = S.stop && isNum(S.stop.truth_mm) ? S.stop.truth_mm : ra ? ra.mm : S.stop.est_mm;
      const sg = ra ? ra.sig : S.stop.signal;
      LS.setText($('pMarginLbl'), 'Stopped short of the red signal');
      LS.setText($('pMargin'), isNum(mm) ? `${LS.fdist(mm / 1000)} m` : '—');
      LS.setText($('pMarginSub'), `before signal ${sg ? sigName(sg) : ''} · true front (simulated)`);
    } else {
      LS.setText($('pMarginLbl'), 'Distance to red signal');
      LS.setText($('pMargin'), ra ? `${LS.fdist(ra.mm / 1000)} m` : '—');
      LS.setText($('pMarginSub'), ra ? `signal ${sigName(ra.sig)} · true position (simulated)` : '');
    }
  }

  /* ---------------- sparkline (single series; title names it) ---------------- */
  let hoverX = null;
  function niceCeil(v) {
    if (!(v > 0)) return 1;
    const p = Math.pow(10, Math.floor(Math.log10(v)));
    for (const m of [1, 2, 2.5, 5, 10]) if (m * p >= v) return m * p;
    return 10 * p;
  }
  function renderSpark(S) {
    const svg = $('spark');
    const { w, h } = fit(svg);
    clear(svg);
    const data = S.lateness;
    LS.setText($('sparkN'), LS.fint(data.length));
    const kind = S.latenessKind === 'cycle' ? 'per cycle' : 'rolling p99';
    if (data.length < 2) {
      const t = el('text', { x: w / 2, y: h / 2 + 4, 'text-anchor': 'middle', 'font-size': 12, fill: '#8795a3' }, svg);
      t.textContent = 'Waiting for timing samples';
      LS.setText($('sparkRead'), '');
      return;
    }
    const max = niceCeil(Math.max(...data.map((d) => Math.max(0, d.us))));
    const top = 12, bot = h - 2, left = 0, right = w - 44;
    const xs = (i) => left + (right - left) * (i / (data.length - 1));
    const ys = (v) => bot - (bot - top) * (v / max);
    /* recessive grid */
    [0, max / 2, max].forEach((v) => {
      el('line', { x1: left, x2: right, y1: ys(v), y2: ys(v), stroke: '#1c252f', 'stroke-width': 1 }, svg);
      const t = el('text', { x: right + 6, y: ys(v) + 4, 'font-size': 10.5, fill: '#8795a3' }, svg);
      t.textContent = (max < 10 ? LS.ffix(v, 1) : LS.fint(v)) + ' µs';
    });
    let d = '';
    data.forEach((p, i) => { d += (i ? 'L' : 'M') + xs(i).toFixed(1) + ' ' + ys(Math.max(0, p.us)).toFixed(1); });
    el('path', { d: d + ` L${right} ${bot} L${left} ${bot} Z`, fill: 'rgba(130,200,255,.10)' }, svg);
    el('path', { d, fill: 'none', stroke: '#82c8ff', 'stroke-width': 2, 'stroke-linejoin': 'round' }, svg);
    let idx = data.length - 1;
    if (hoverX !== null) idx = Math.max(0, Math.min(data.length - 1, Math.round(((hoverX * w) - left) / (right - left) * (data.length - 1))));
    const p = data[idx];
    el('line', { x1: xs(idx), x2: xs(idx), y1: top, y2: bot, stroke: '#46525e', 'stroke-width': 1 }, svg);
    el('circle', { cx: xs(idx), cy: ys(Math.max(0, p.us)), r: 4, fill: '#82c8ff', stroke: '#12161b', 'stroke-width': 2 }, svg);
    /* a cycle can start a little before its scheduled instant: say so instead of a minus sign */
    const val = p.us < 0 ? `early by ${LS.fint(-p.us)} µs` : `${LS.fint(p.us)} µs late`;
    LS.setText($('sparkRead'), `${kind} · ${val} at ${LS.DMI.relT(S, p.t)}${p.us < 0 ? ' (early plotted at 0)' : ''}`);
  }
  function bindSpark() {
    const svg = $('spark');
    const poke = () => { if (LS.BENCH.markDirty) LS.BENCH.markDirty(); };
    svg.addEventListener('pointermove', (e) => { const r = svg.getBoundingClientRect(); hoverX = (e.clientX - r.left) / r.width; poke(); });
    svg.addEventListener('pointerleave', () => { hoverX = null; poke(); });
  }

  /* ---------------- processes ---------------- */
  /* Without an explicit kill/restart event, a process is shown as running only when
     the stream itself proves it (its output is arriving); otherwise "no report". */
  function inferred(S, n) {
    const st = S.status, now = S.t;
    const recent = (t, ns) => t != null && now != null && now - t <= ns;
    if (n === 'enforcer' && st && recent(st.t, 1e9)) return { state: 'alive', text: 'cycling', why: 'status records with advancing cycle numbers are arriving' };
    if (n === 'odo' && st && recent(st.t, 1e9) && isNum(st.odo_age_ns) && st.odo_age_ns < 2e9) return { state: 'alive', text: 'counting', why: 'odometry age in the status record is under 2 s' };
    if (n === 'dmi') {
      const D = LS.BENCH.dmiState ? LS.BENCH.dmiState() : S;
      if (D.stale) return { state: 'unknown', text: 'stalled — no status', why: 'the display stream is connected but silent' };
      if (D.status && !D.linkDown && D.t != null && D.status.t != null && D.t - D.status.t <= 1e9 && !D.dmiDown) return { state: 'alive', text: 'streaming', why: 'the cab display is receiving the dmi stream' };
      return null;
    }
    if (n === 'das') {
      const D = dmiS();
      const a = (S.advice) || (D && D.advice);
      const ref = S.advice ? now : D && D.t;
      if (a && a.t != null && ref != null && ref - a.t <= 3e9) return { state: 'alive', text: 'advising', why: 'advice records are arriving on the display stream' };
      return null;
    }
    const hl = S.health && S.health[n];
    if (hl && recent(hl.t, 3e9) && hl.alive !== false) {
      let text = 'alive';
      if (n === 'brake') text = hl.level === 2 ? 'applying EB' : hl.level === 1 ? 'applying SB' : 'released';
      if (n === 'vitalwd') text = hl.armed ? (hl.in_process ? 'armed' : `armed · ${LS.fint(hl.missed_heartbeats || 0)} missed`) : 'not armed';
      return { state: hl.in_process ? 'inproc' : 'alive', text: hl.in_process ? text + ' (in-process)' : text, why: hl.in_process ? 'devsim runs this role as a function inside one process' : 'health record from the bench stream' };
    }
    return null;
  }
  let procSig = '';
  function renderProcs(S) {
    const names = LS.PROC_ORDER.slice();
    for (const n in S.procs) if (!names.includes(n)) names.push(n);
    const sig = names.map((n) => { const p = S.procs[n]; const i = inferred(S, n); return (p ? n + p.state + p.restarts + p.pid : n) + (i ? i.text + i.state : '-'); }).join('|');
    if (sig === procSig) return;
    procSig = sig;
    const ul = $('procList');
    clear(ul);
    for (const n of names) {
      const p = S.procs[n];
      const inf = (!p || p.state !== 'killed') ? inferred(S, n) : null;
      const state = p ? p.state : inf ? inf.state : 'unknown';
      const vital = LS.PROC_ROLE[n] === 'vital';
      const li = LS.h('li', { 'data-state': state, 'data-vital': vital ? '1' : '0' });
      if (inf) li.title = inf.why;
      li.appendChild(LS.icon(state === 'alive' || state === 'inproc' || state === 'loading' ? 'ok' : state === 'killed' ? (vital ? 'kill' : 'killnv') : state === 'restarted' ? 'restart' : 'dot'));
      const nm = LS.h('span', { class: 'pn' }, n);
      nm.appendChild(LS.h('span', { class: 'pr' }, LS.PROC_ROLE[n] || 'process'));
      li.appendChild(nm);
      let txt = state === 'unknown' ? (inf ? inf.text : 'no data') : (inf && (!p || p.state === 'alive')) ? inf.text : state === 'killed' ? 'stopped' : state;
      if (p && p.restarts > 0 && state !== 'killed') txt = 'restarted ×' + p.restarts;
      if (n === 'stress' && state === 'loading') txt = srcOf(S) === 'devsim' ? 'load on (simulated)' : 'load on';
      li.appendChild(LS.h('span', { class: 'ps' }, txt));
      ul.appendChild(li);
    }
  }

  /* ---------------- event log ---------------- */
  let evSig = '';
  function renderEvents(S) {
    const last = S.events[S.events.length - 1];
    const sig = S.events.length + ':' + (last ? last.seq : 0) + ':' + (S.evRev || 0);
    if (sig === evSig) return;
    evSig = sig;
    const ol = $('evList');
    clear(ol);
    if (!S.events.length) { ol.appendChild(LS.h('li', { class: 'empty' }, 'No events yet')); return; }
    const evs = S.events.slice(-80).reverse();
    for (const e of evs) {
      const li = LS.h('li', { 'data-sev': e.sev });
      li.appendChild(LS.h('span', { class: 'et' }, e.oldBoot ? 'prev. boot' : e.t != null ? LS.DMI.relT(S, e.t) : 'display'));
      const ik = { kill: e.sev === 'nv' ? 'killnv' : 'kill', restart: 'restart', deny: 'deny', intervention: 'int', stop: 'stop', signal: 'signal', load: 'load', link: 'link', release: 'ok', ack: 'ok', gap: 'wrn', spad: 'int', boot: 'restart' }[e.kind] || 'dot';
      li.appendChild(LS.icon(ik));
      const x = LS.h('span', { class: 'ex' });
      x.innerHTML = e.html; /* html is built from escaped stream values in model.js */
      li.appendChild(x);
      ol.appendChild(li);
    }
  }

  LS.BENCH = { renderRun, renderTrackAll, renderTrackZoom, renderMetrics, renderSpark, bindSpark, renderProcs, renderEvents };
})();
