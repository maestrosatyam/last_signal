/* State model: normalises stream records (docs/STREAM.md; ls_status_t in
   target/common/ls_proto.h) into one UI state. No numbers are invented here:
   every figure shown is either a stream field or arithmetic on stream fields. */
(function () {
  'use strict';
  const LS = window.LS;
  const { isNum, MODES, MODE_BY_KEY, REASONS, REASON_BY_KEY } = LS;

  const PROC_ORDER = ['enforcer', 'odo', 'brake', 'vitalwd', 'dmi', 'das', 'stress'];
  const PROC_ROLE = { enforcer: 'vital', odo: 'vital', brake: 'vital', vitalwd: 'vital', dmi: 'display', das: 'advisory', stress: 'load (test)', plant: 'simulated', exporter: 'trace', seqloop: 'baseline A', lsrun: 'launcher' };
  const CONDITIONS = {
    A: 'Sequential baseline (one loop) with interference',
    B: 'Isolated processes with interference',
    C: 'Isolated processes, no interference (control)',
  };
  const SPARK_MAX = 400;

  function fresh() {
    return {
      run: {}, track: null, t0: null, t: null,
      status: null, truth: null, advice: null, driver: null, metrics: {},
      procs: {}, events: [], messages: [], lateness: [], latenessKind: null,
      dmiDown: null, linkDown: null, catchup: null, stop: null,
      aspects: {}, health: {}, maAspects: {}, maSeen: {}, driverFromInput: false, truthHist: [], lastStatusT: null, gapAt: null,
      seq: 0, dirty: true, lastAnnounce: null, bootNonce: null, lastRx: null, stale: null,
    };
  }

  /* ---------- field access helpers (tolerant of naming variants) ---------- */
  function pick(o, names) {
    for (const n of names) if (o[n] !== undefined && o[n] !== null) return o[n];
    return undefined;
  }
  function tOf(r) {
    let v = pick(r, ['t_ns', 't_mono_ns', 't_cycle_ns', 'ts_ns']);
    if (typeof v === 'string' && /^\d+$/.test(v)) v = Number(v);
    if (isNum(v)) return v;
    const s = pick(r, ['t_s', 't']);
    if (isNum(s)) return s * 1e9;
    return null;
  }
  function num(v) {
    if (typeof v === 'string' && v.trim() !== '' && !isNaN(Number(v))) return Number(v);
    return isNum(v) ? v : undefined;
  }
  function modeNum(v) {
    if (isNum(v)) return v;
    if (typeof v === 'string') {
      const k = v.toUpperCase().replace(/^LS_MODE_/, '');
      if (k in MODE_BY_KEY) return MODE_BY_KEY[k];
    }
    return undefined;
  }
  function reasonNum(v) {
    if (isNum(v)) return v;
    if (typeof v === 'string') {
      const k = v.toUpperCase().replace(/^LS_REASON_/, '');
      if (k in REASON_BY_KEY) return REASON_BY_KEY[k];
    }
    return undefined;
  }
  function aspectKey(v) {
    if (isNum(v)) return ['danger', 'caution', 'clear'][v] || 'danger';
    const s = String(v || '').toLowerCase();
    if (s.startsWith('d') || s === 'red' || s === 'stop') return 'danger';
    if (s.startsWith('ca') || s === 'yellow') return 'caution';
    if (s.startsWith('cl') || s === 'green' || s === 'proceed') return 'clear';
    return 'danger';
  }
  function typeOf(r) {
    return String(pick(r, ['type', 'kind', 'rec', 'msg']) || '').toLowerCase();
  }

  /* ---------- message & event helpers ---------- */
  function addEvent(S, t, kind, sev, html, extra) {
    const ev = Object.assign({ t, kind, sev, html, seq: ++S.seq }, extra || {});
    S.events.push(ev);
    if (S.events.length > 400) S.events.shift();
    if (S.catchup && (t == null || t >= S.catchup.since) && kind !== 'link' && kind !== 'gap') {
      S.catchup.items.push(LS.stripTags ? LS.stripTags(html) : html);
    }
    return ev;
  }
  function addMsg(S, t, sev, text, detail, opts) {
    /* supervision states can flicker at a curve boundary: refresh a recent identical
       non-intervention message instead of stacking duplicates */
    if (sev !== 'int' && sev !== 'info') {
      const k = opts && opts.kind;
      const prev = k && S.messages.find((x) => x.kind === k && !x.ack);
      if (prev && t != null && prev.t != null && t - prev.t < 30e9) {
        prev.text = text; prev.detail = detail || ''; prev.t = t;
        return prev;
      }
    }
    const msg = Object.assign({ id: ++S.seq, t, sev, text, detail: detail || '', ack: false, needsAck: false }, opts || {});
    S.messages.unshift(msg);
    if (S.messages.length > 30) S.messages.pop();
    if (sev === 'int') S.lastAnnounce = text + (detail ? '. ' + detail : '');
    return msg;
  }
  const stripTags = (s) => String(s).replace(/<[^>]+>/g, '');
  LS.stripTags = stripTags;

  function signalAt(S, mm) {
    if (!S.track || !S.track.signals || !isNum(mm)) return null;
    let best = null, bd = Infinity;
    for (const s of S.track.signals) {
      const d = Math.abs(s.pos_mm - mm);
      if (d < bd) { bd = d; best = s; }
    }
    return bd <= 60000 ? best : null; /* within 60 m of EoA */
  }
  const cap = (x) => x.charAt(0).toUpperCase() + x.slice(1);
  const sigName = (s) => (s ? 'signal ' + (s.name || ('S' + s.id)) : 'the signal');

  /* ---------- record handlers ---------- */
  function onHello(S, r) {
    const run = S.run;
    const v = (names) => pick(r, names);
    const set = (k, names) => { const x = v(names); if (x !== undefined) run[k] = x; };
    set('run_id', ['run_id', 'run']);
    set('boot_nonce', ['boot_nonce', 'nonce']);
    set('condition', ['condition', 'cond']);
    set('target', ['target', 'target_id', 'identity', 'target_identity']);
    set('source', ['source']);
    set('note', ['note', 'label']);
    set('scenario', ['scenario']);
    set('seed', ['seed']);
    if (run.condition) run.condition = String(run.condition).trim().toUpperCase().slice(0, 1);
    run.conditionText = r.condition_text || CONDITIONS[run.condition] || '';
    if (r.track) onTrack(S, r.track);
  }

  function onTrack(S, r) {
    const signals = (r.signals || []).map((s, i) => ({
      id: pick(s, ['id', 'signal_id']) ?? i,
      name: s.name || s.label || null,
      pos_mm: num(pick(s, ['pos_mm', 'at_mm', 'position_mm'])) ?? (num(pick(s, ['pos_m', 'at_m'])) || 0) * 1000,
      aspect: pick(s, ['aspect', 'state']) !== undefined ? aspectKey(pick(s, ['aspect', 'state'])) : null,
    }));
    const restrictions = (r.restrictions || r.speed_restrictions || []).map((x) => ({
      start_mm: num(pick(x, ['start_mm', 'from_mm'])) ?? (num(pick(x, ['start_m', 'from_m'])) || 0) * 1000,
      end_mm: num(pick(x, ['end_mm', 'to_mm'])) ?? (num(pick(x, ['end_m', 'to_m'])) || 0) * 1000,
      v_mm_s: num(pick(x, ['v_max_mm_s', 'v_mm_s', 'speed_mm_s', 'limit_mm_s'])) ?? (num(pick(x, ['v_kmh', 'limit_kmh'])) || 0) / 0.0036,
    }));
    const lastSig = signals.reduce((a, s) => Math.max(a, s.pos_mm), 0);
    const lastR = restrictions.reduce((a, x) => Math.max(a, x.end_mm), 0);
    S.track = {
      name: r.name || null,
      length_mm: num(pick(r, ['length_mm', 'len_mm'])) ?? Math.max(lastSig, lastR) * 1.05,
      line_speed_mm_s: num(pick(r, ['line_speed_mm_s', 'v_line_mm_s', 'max_speed_mm_s'])),
      signals, restrictions,
    };
    for (const s of signals) if (s.aspect) S.aspects[s.id] = s.aspect;
  }

  /* A different boot nonce means the onboard computer (or devsim) restarted:
     its clock and counters start again, so the timeline restarts too. */
  function newBoot(S, nonce, t) {
    const keepEvents = S.events, keepMsgs = S.messages, run = S.run, track = S.track, aspects = S.aspects, seq = S.seq;
    for (const e of keepEvents) e.oldBoot = true;
    for (const m of keepMsgs) m.oldBoot = true;
    const F = fresh();
    for (const k in F) S[k] = F[k];
    S.events = keepEvents; S.messages = keepMsgs; S.run = run; S.track = track; S.aspects = aspects;
    S.bootNonce = nonce; S.seq = seq;
    S.t0 = t; S.t = t;
    if (S.catchup) S.catchup.cycle = null;
    addEvent(S, t, 'boot', 'wrn', `<b>Onboard computer restarted</b> new boot nonce <code>${LS.esc(LS.hex(nonce))}</code> — timeline restarts`);
    addMsg(S, t, 'info', 'Onboard computer restarted', 'New boot detected; counters and run clock restart from zero.', { kind: 'boot' });
  }

  function onStatus(S, r, t, fromCycle) {
    if (r.boot_nonce != null) {
      const nonce = String(r.boot_nonce);
      if (S.bootNonce != null && S.bootNonce !== nonce) {
        const c = S.catchup;
        newBoot(S, nonce, t);
        if (c) { c.cycle = null; c.missed = null; S.catchup = c; }
      }
      S.bootNonce = nonce;
    }
    if (S.catchup && !S.catchup.end && !fromCycle && r.cycle !== undefined) {
      S.catchup.end = { t, cycle: num(r.cycle), missed: num(r.missed_cycles) };
    }
    const prev = S.status;
    const st = {
      t,
      cycle: num(r.cycle),
      mode: modeNum(r.mode),
      brake_level: num(r.brake_level),
      reason: reasonNum(r.reason),
      traction_cut: num(r.traction_cut),
      speed_mm_s: num(r.speed_mm_s),
      pos_mm: num(r.pos_mm),
      eoa_mm: num(r.eoa_mm),
      svl_mm: num(r.svl_mm),
      v_permitted_mm_s: num(r.v_permitted_mm_s),
      v_warning_mm_s: num(r.v_warning_mm_s),
      v_sbi_mm_s: num(r.v_sbi_mm_s),
      v_ebi_mm_s: num(r.v_ebi_mm_s),
      target_dist_mm: num(r.target_dist_mm),
      target_speed_mm_s: num(r.target_speed_mm_s),
      missed_cycles: num(r.missed_cycles),
      tick_gaps: num(r.tick_gaps),
      lateness_p99_us: num(r.lateness_p99_us),
      lateness_max_us: num(r.lateness_max_us),
      odo_age_ns: num(r.odo_age_ns),
      boot_nonce: r.boot_nonce,
      fromStatus: !fromCycle,
    };
    /* carry forward fields a sparse record omits */
    if (prev) for (const k in st) if (st[k] === undefined) st[k] = prev[k];
    S.status = st;

    /* recording gap (replay): more than 1 s between consecutive status records */
    if (S.lastStatusT != null && t != null && t - S.lastStatusT > 1e9) {
      addEvent(S, S.lastStatusT, 'gap', 'wrn', `<b>Stream gap</b> ${LS.ffix((t - S.lastStatusT) / 1e9, 2)} s without status records`);
    }
    if (t != null) S.lastStatusT = t;

    if (S.latenessKind !== 'cycle' && isNum(st.lateness_p99_us)) {
      S.latenessKind = 'p99';
      pushLate(S, t, st.lateness_p99_us);
    }

    const pm = prev ? prev.mode : undefined;
    const m = st.mode;
    if (m !== undefined && m !== pm) modeChange(S, pm, m, st, t);

    /* standstill after an intervention: report where the train stopped */
    if (S.stop === null && isNum(st.speed_mm_s) && st.speed_mm_s === 0 && prev && prev.speed_mm_s > 0) {
      const iv = S.messages.find((x) => x.sev === 'int' && !x.stopped && x.kind === 'interv');
      if (iv && isNum(st.eoa_mm) && isNum(st.pos_mm)) {
        reportStop(S, t, st.eoa_mm - st.pos_mm, iv, 'status');
      }
    }
  }

  function reportStop(S, t, dist_mm, iv, from) {
    const st = S.status || {};
    const sig = signalAt(S, st.eoa_mm);
    const dm = dist_mm / 1000;
    const where = dm >= 0 ? `stopped ${LS.fdist(dm)} m before ${sigName(sig)}` : `stopped ${LS.fdist(-dm)} m past ${sigName(sig)}`;
    S.stop = { t, dist_mm, est_mm: from === 'status' ? dist_mm : null, truth_mm: from === 'event' ? dist_mm : null, signal: sig, from };
    iv = iv || S.messages.find((x) => x.sev === 'int' && x.kind === 'interv');
    if (iv) {
      iv.text = iv.baseText + ' — ' + where;
      iv.stopped = true;
      iv.needsAck = true;
      S.lastAnnounce = iv.text;
    }
    S.stop.ev = addEvent(S, t, 'stop', dm >= 0 ? 'ok' : 'int', `<b>Standstill</b> ${LS.esc(where)}${from === 'status' ? ' (onboard estimate)' : ' (true front)'}`);
  }

  function modeChange(S, pm, m, st, t) {
    const M = MODES[m] || { key: String(m), state: 'normal', label: 'Mode ' + m };
    const kmhP = LS.kmh(st.v_permitted_mm_s);
    if (M.state === 'ind' && (pm === undefined || pm <= 1)) {
      addMsg(S, t, 'ind', `Target ${LS.fint(LS.kmh(st.target_speed_mm_s))} km/h in ${LS.fdist(LS.m(st.target_dist_mm))} m`, 'Indication — prepare to brake', { kind: 'ind' });
    } else if (M.state === 'ovs' && !(pm >= 3)) {
      addMsg(S, t, 'wrn', 'Overspeed', `Permitted ${LS.fint(kmhP)} km/h`, { kind: 'ovs' });
    } else if (M.state === 'wrn' && !(pm >= 4)) {
      addMsg(S, t, 'wrn', 'Warning — brake now', `Permitted ${LS.fint(kmhP)} km/h`, { kind: 'wrn' });
    } else if (M.state === 'int' && pm === undefined) {
      /* joined the stream while an intervention was already active */
      const reason = REASONS[st.reason] || null;
      const base = m === 5 ? 'Service brake' : m === 7 ? 'Trip — emergency brake' : 'Emergency brake';
      const jm = addMsg(S, t, 'int', base + ' active', reason ? 'Already applied when this display connected: ' + reason : 'Already applied when this display connected', { kind: 'interv-join', baseText: base, needsAck: true, stopped: true });
      /* already at standstill: the outcome is known from the onboard status itself */
      if (isNum(st.speed_mm_s) && st.speed_mm_s === 0 && isNum(st.eoa_mm) && isNum(st.pos_mm)) {
        reportStop(S, t, st.eoa_mm - st.pos_mm, jm, 'status');
      }
      addEvent(S, t, 'intervention', 'int', `<b>${LS.esc(base)} active</b> when the display connected${reason ? ' — ' + LS.esc(reason) : ''}`);
    } else if (M.state === 'int' && !(pm >= 5 && pm <= 7 && m <= pm)) {
      const reason = REASONS[st.reason] || null;
      const base = m === 5 ? 'Service brake' : m === 7 ? 'Trip — emergency brake' : 'Emergency brake';
      const msg = addMsg(S, t, 'int', base, reason ? 'Train protection intervened: ' + reason : 'Train protection intervened', { kind: 'interv', baseText: base, needsAck: true });
      void msg;
      S.stop = null;
      const where = [isNum(st.speed_mm_s) && `at ${LS.fint(LS.kmh(st.speed_mm_s))} km/h`, isNum(st.target_dist_mm) && `${LS.fdist(LS.m(st.target_dist_mm))} m to target`].filter(Boolean).join(', ');
      addEvent(S, t, 'intervention', 'int', `<b>Intervention</b> ${LS.esc(base.toLowerCase())}${reason ? ' — ' + LS.esc(reason) : ''}${where ? ' ' + where : ''}`);
    }
    if (pm !== undefined) {
      const P = MODES[pm];
      if (P && P.state === 'int' && M.state !== 'int') {
        addEvent(S, t, 'release', 'ok', `<b>Brake released</b> mode ${LS.esc(M.key)}`);
        for (const x of S.messages) if (x.sev === 'int') { x.ack = true; x.needsAck = false; }
      }
    }
  }

  function pushLate(S, t, us) {
    S.lateness.push({ t, us });
    if (S.lateness.length > SPARK_MAX) S.lateness.shift();
  }

  function onCycle(S, r, t) {
    /* decoded enforcer cycle record (bench stream): the onboard estimate, without going through dmi */
    if (r.pos_est_mm !== undefined || r.mode !== undefined) {
      const st = {
        cycle: r.cycle, mode: r.mode, brake_level: r.brake_level, reason: r.reason, traction_cut: r.traction_cut,
        pos_mm: r.pos_est_mm, speed_mm_s: r.speed_est_mm_s, missed_cycles: r.missed_cycles,
      };
      const age = num(r.odo_age_us);
      if (age !== undefined && age >= 0) st.odo_age_ns = age * 1000;
      if (S.truth && isNum(S.truth.eoa_mm) && !(S.status && isNum(S.status.eoa_mm) && S.status.fromStatus)) st.eoa_mm = S.truth.eoa_mm;
      onStatus(S, st, t, true);
    }
    const ns = num(pick(r, ['lateness_ns', 'late_ns']));
    const us = ns !== undefined ? ns / 1000 : num(pick(r, ['lateness_us', 'late_us']));
    if (us === undefined) return;
    if (S.latenessKind !== 'cycle') { S.lateness = []; S.latenessKind = 'cycle'; }
    pushLate(S, t, us);
  }

  /* lineside aspects (bench stream, additive record) */
  function onAspects(S, r, t) {
    for (const sg of r.signals || []) {
      const id = pick(sg, ['id', 'signal_id']);
      const asp = aspectKey(pick(sg, ['aspect', 'state']));
      if (S.aspects[id] !== undefined && S.aspects[id] !== asp) {
        const sig = S.track && S.track.signals.find((x) => String(x.id) === String(id));
        addEvent(S, t, 'signal', 'info', `<b>${LS.esc(cap(sig ? sigName(sig) : 'signal S' + id))}</b> aspect now ${asp}`);
      }
      S.aspects[id] = asp;
    }
  }
  /* process liveness (bench stream, additive record) */
  function onHealth(S, r, t) {
    const name = procName(r);
    if (!name) return;
    S.health[name] = Object.assign({ t }, r);
  }

  /* exporter trace-ring records (ls_trace_t as JSON; see ls_proto.h field meanings) */
  const TICKWIN = 2000;
  function onTrace(S, r, t) {
    const kind = String(r.kind || '').toLowerCase();
    const a = r.a || [];
    if (kind === 'truth' && isNum(a[0])) {
      const b = r.b || [];
      return onTruth(S, { pos_true_mm: a[0], speed_true_mm_s: b[0] }, t);
    }
    if (kind === 'cycle' && isNum(a[0])) {
      if (S.latenessKind !== 'cycle') { S.lateness = []; S.latenessKind = 'cycle'; }
      pushLate(S, t, a[0] / 1000);
    } else if (kind === 'tick' && isNum(a[0]) && a[0] > 0 && t != null) {
      const us = (t - a[0]) / 1000;
      const W = S.tickLat || (S.tickLat = []);
      W.push(us);
      if (W.length > TICKWIN) W.shift();
      S.metrics.tick_max_us = Math.max(S.metrics.tick_max_us || 0, us);
      if (W.length % 50 === 0 || W.length < 50) {
        const sorted = W.slice().sort((x, y) => x - y);
        S.metrics.tick_p99_us = sorted[Math.min(sorted.length - 1, Math.floor(sorted.length * 0.99))];
        S.metrics.tick_from = 'trace';
      }
    }
  }

  function onTruth(S, r, t) {
    const prevT = S.truth;
    S.truth = {
      t,
      pos_mm: num(pick(r, ['pos_true_mm', 'pos_mm'])),
      speed_mm_s: num(pick(r, ['speed_true_mm_s', 'speed_mm_s'])),
      brake: num(pick(r, ['brake_applied', 'brake'])),
      traction: num(r.traction),
      seed: r.seed, scenario: r.scenario, label: r.label,
      eoa_mm: num(r.eoa_mm),
    };
    if (Array.isArray(r.signals)) for (const sg of r.signals) {
      const id = pick(sg, ['id', 'signal_id']);
      const asp = aspectKey(pick(sg, ['aspect', 'state']));
      if (S.aspects[id] !== undefined && S.aspects[id] !== asp) {
        const sig = S.track && S.track.signals.find((x) => String(x.id) === String(id));
        addEvent(S, t, 'signal', 'info', `<b>${LS.esc(cap(sig ? sigName(sig) : 'signal S' + id))}</b> aspect now ${asp}`);
      }
      S.aspects[id] = asp;
    }
    if (!S.driverFromInput && (r.notch !== undefined || r.driver_service_brake !== undefined)) {
      S.driver = { t, power_notch: num(r.notch) ?? 0, service_brake: num(r.driver_service_brake) ?? 0 };
    }
    void prevT;
    if (t != null && isNum(S.truth.pos_mm)) {
      S.truthHist.push({ t, pos: S.truth.pos_mm, v: S.truth.speed_mm_s });
      if (S.truthHist.length > 400) S.truthHist.shift();
    }
  }

  /* ground-truth position at time t, interpolated (or extrapolated by speed) */
  function truthAt(S, t) {
    const H = S.truthHist;
    if (!H.length || t == null) return null;
    let lo = 0, hi = H.length - 1;
    if (t <= H[0].t) return H[0].t - t < 2e8 ? H[0].pos - (H[0].v || 0) * (H[0].t - t) / 1e9 : null;
    if (t >= H[hi].t) return t - H[hi].t < 2e8 ? H[hi].pos + (H[hi].v || 0) * (t - H[hi].t) / 1e9 : null;
    while (hi - lo > 1) { const mid = (lo + hi) >> 1; if (H[mid].t <= t) lo = mid; else hi = mid; }
    const a = H[lo], b = H[hi];
    const f = (t - a.t) / (b.t - a.t || 1);
    return a.pos + (b.pos - a.pos) * f;
  }

  function onAdvice(S, r, t) {
    let a = pick(r, ['action', 'advice']);
    if (typeof a === 'string') a = { power: 0, coast: 1, brake: 2 }[a.toLowerCase()];
    S.advice = {
      t, action: a,
      confidence_pct: num(pick(r, ['confidence_pct', 'confidence'])),
      inference_us: num(r.inference_us),
      why: r.why || r.reason_text || null,
      model: r.model || null, slow_ms: num(r.slow_ms),
      state: r.state || null,
    };
  }

  function onDriver(S, r, t) {
    S.driver = {
      t,
      power_notch: num(r.power_notch) ?? 0,
      service_brake: num(r.service_brake) ?? 0,
    };
  }

  function onMetrics(S, r) {
    const M = S.metrics;
    const set = (k, names, scale) => { const v = num(pick(r, names)); if (v !== undefined) M[k] = scale ? v * scale : v; };
    set('tick_p99_us', ['tick_latency_p99_us', 'tick_p99_us']);
    set('tick_max_us', ['tick_latency_max_us', 'tick_max_us']);
    set('tick_p99_us', ['tick_latency_p99_ns', 'tick_p99_ns'], 1e-3);
    set('tick_max_us', ['tick_latency_max_ns', 'tick_max_ns'], 1e-3);
    set('ticks_emitted', ['ticks_emitted', 'pulses_emitted']);
    set('ticks_counted', ['ticks_counted', 'pulses_counted']);
    set('drops', ['ring_drops', 'drops']);
    set('cycles', ['cycles', 'n_cycles']);
    set('denied', ['denied', 'denied_count']);
    set('pos_err_mm', ['pos_err_mm']);
    set('pos_err_max_mm', ['pos_err_max_mm']);
    set('sse_dropped', ['sse_dropped']);
    if (r.pos_err_mm !== undefined) M.pos_err_t = tOf(r);
    set('lateness_p99_us', ['lateness_p99_us']);
    set('lateness_max_us', ['lateness_max_us']);
    set('missed_cycles', ['missed_cycles']);
    set('tick_gaps', ['tick_gaps']);
  }

  function procName(r) { return String(pick(r, ['name', 'proc', 'process']) || '').toLowerCase(); }

  function onProc(S, r, t) {
    const name = procName(r);
    if (!name) return;
    let state = String(pick(r, ['state', 'status']) || 'alive').toLowerCase();
    if (state === 'dead' || state === 'exited' || state === 'down') state = 'killed';
    if (state === 'up' || state === 'running') state = 'alive';
    const p = S.procs[name] || (S.procs[name] = { name, restarts: 0 });
    const before = p.state;
    p.state = state; p.t = t;
    if (r.pid !== undefined) p.pid = r.pid;
    if (isNum(r.restarts)) p.restarts = r.restarts;
    else if (state === 'restarted' && before !== 'restarted') p.restarts += 1;
    if (r.by) p.by = r.by;
    if (before === state && !r.event) return;
    if (state === 'killed') procKilled(S, name, t, r);
    else if (state === 'restarted') procRestarted(S, name, t, r);
  }

  function procKilled(S, name, t, r) {
    let how = r.signal !== undefined ? r.signal : (r.sig || r.how);
    if (isNum(num(how))) how = ({ 9: 'SIGKILL', 15: 'SIGTERM', 11: 'SIGSEGV', 6: 'SIGABRT' }[num(how)] || 'signal ' + how);
    const vital = PROC_ROLE[name] === 'vital';
    /* red is reserved for vital failures and interventions; a stopped display is not an alarm */
    addEvent(S, t, 'kill', vital ? 'int' : 'nv', `<b>${LS.esc(name)} stopped</b>${how ? ' — ' + LS.esc(how) : ''}${vital ? ' (VITAL)' : ' · non-vital'}`);
    if (name === 'dmi' && !S.dmiDown) {
      const st = S.status || {};
      /* what the driver last saw, so a recorded outage can be shown frozen at that moment */
      const snap = { status: S.status, advice: S.advice, driver: S.driver, t: S.t, lastAnnounce: S.lastAnnounce, messages: S.messages.map((x) => Object.assign({}, x)) };
      S.dmiDown = { t, cycle: st.cycle, missed: st.missed_cycles, snap };
    }
  }
  function procRestarted(S, name, t, r) {
    const by = r.by || r.restarted_by;
    const pid = r.pid !== undefined ? ` as pid ${LS.esc(r.pid)}` : '';
    const down = isNum(num(r.down_ms)) ? ` after ${LS.ffix(num(r.down_ms) / 1000, 1)} s down` : '';
    addEvent(S, t, 'restart', 'wrn', `<b>${LS.esc(name)} restarted</b>${by ? ' by ' + LS.esc(by) : ''}${pid}${down}`);
    if (name === 'dmi' && S.dmiDown) {
      const d = S.dmiDown, st = S.status || {};
      const down_s = t != null && d.t != null ? (t - d.t) / 1e9 : null;
      const cycles = isNum(st.cycle) && isNum(d.cycle) ? st.cycle - d.cycle : null;
      const missed = isNum(st.missed_cycles) && isNum(d.missed) ? st.missed_cycles - d.missed : null;
      const parts = [];
      if (cycles !== null) parts.push(`${LS.fint(cycles)} supervision cycles ran`);
      if (missed !== null) parts.push(`${LS.fint(missed)} missed`);
      const iv = S.events.filter((e) => e.kind === 'intervention' && d.t != null && e.t >= d.t && e.t <= t).length;
      if (iv) parts.push(`${iv} intervention${iv > 1 ? 's' : ''}`);
      addMsg(S, t, 'info', `Display restored after ${down_s !== null ? LS.ffix(down_s, 1) + ' s' : 'restart'}`,
        parts.length ? 'While it was down: ' + parts.join(', ') + '.' : 'Protection is independent of this display.', { kind: 'restore' });
      S.dmiDown = null;
    }
  }

  function onEvent(S, r, t) {
    const n0 = S.seq;
    onEvent0(S, r, t);
    if (r.synthetic === true) {
      for (const e of S.events) if (e.seq > n0 && !e.synthetic) { e.synthetic = true; e.html = '<span class="simchip">SIMULATED</span>' + e.html; }
    }
  }
  function onEvent0(S, r, t) {
    const kind = String(pick(r, ['kind', 'event', 'name', 'what', 'ev']) || '').toLowerCase();
    const d = Object.assign({}, r, (r.detail && typeof r.detail === 'object') ? r.detail : {});
    if (r.synthetic === true) d.synthetic = true;
    switch (kind) {
      case 'dmi_killed': case 'proc_killed': case 'killed':
        return onProc(S, Object.assign({}, d, { name: d.proc || d.process || (kind === 'dmi_killed' ? 'dmi' : d.name), state: 'killed', event: true }), t);
      case 'dmi_restarted': case 'proc_restarted': case 'restarted':
        return onProc(S, Object.assign({}, d, { name: d.proc || d.process || (kind === 'dmi_restarted' ? 'dmi' : d.name), state: 'restarted', event: true }), t);
      case 'secpol_denied': case 'denied': case 'eperm': {
        const who = d.who || d.proc || d.from || 'das';
        const what = d.what || d.target || d.path || d.op || 'a vital resource';
        const errno = d.errno_name ? d.errno_name + (d.errno !== undefined ? ` (errno ${d.errno})` : '') : (d.errno !== undefined ? 'errno ' + d.errno : 'EPERM');
        addEvent(S, t, 'deny', 'deny', `<b>Denied by secpol</b> <code>${LS.esc(who)}</code> → <code>${LS.esc(what)}</code> · ${LS.esc(errno)}`);
        if (isNum(S.metrics.denied)) S.metrics.denied += 1; else S.metrics.denied = 1;
        return;
      }
      case 'hello': case 'devsim_start': case 'run_start': {
        onHello(S, d);
        const bits = [d.scenario && 'scenario ' + d.scenario, d.seed !== undefined && 'seed ' + d.seed, d.driver && 'driver ' + d.driver].filter(Boolean).join(' · ');
        if (kind !== 'hello' || !S.events.some((e) => e.kind === 'start')) addEvent(S, t, 'start', 'info', `<b>${kind === 'devsim_start' ? 'devsim started' : 'Run started'}</b>${bits ? ' ' + LS.esc(bits) : ''}${d.note ? ' — ' + LS.esc(d.note) : ''}`);
        return;
      }
      case 'spad': {
        const sig = S.track && S.track.signals.find((x) => String(x.id) === String(d.signal_id));
        addMsg(S, t, 'int', `Signal passed at danger — ${(sig ? sigName(sig) : 'signal S' + d.signal_id)}`, 'Train front passed a signal showing danger', { kind: 'spad', needsAck: true });
        return addEvent(S, t, 'spad', 'int', `<b>Signal passed at danger</b> ${LS.esc((sig ? sigName(sig) : 'signal S' + d.signal_id))}`);
      }
      case 'driver_input': {
        if (d.acknowledge) {
          for (const x of S.messages) if (x.needsAck) { x.ack = true; x.needsAck = false; }
          return addEvent(S, t, 'ack', 'ok', '<b>Driver acknowledged</b>');
        }
        S.driverFromInput = true;
        S.driver = { t, power_notch: num(d.power_notch) || 0, service_brake: num(d.service_brake) || 0 };
        const n = (num(d.power_notch) || 0) - (num(d.service_brake) || 0);
        const label = n > 0 ? 'P' + n : n < 0 ? 'B' + -n : 'C (coast)';
        return addEvent(S, t, 'input', 'info', `<b>Driver input</b> controller ${label}`);
      }
      case 'kill': case 'restart':
        return onProc(S, Object.assign({}, d, { name: d.proc || d.process || 'dmi', state: kind === 'kill' ? 'killed' : 'restarted', event: true }), t);
      case 'stall':
        return addEvent(S, t, 'load', 'wrn', '<b>Display client stalled</b>' + (d.note ? ' — ' + LS.esc(d.note) : ''));
      case 'eb_release': case 'release':
        return; /* derived from status (mode leaves intervention) */
      case 'stop': case 'stopped': case 'standstill': {
        const dist = num(pick(d, ['dist_to_signal_mm', 'stop_before_mm', 'margin_mm', 'dist_mm']));
        if (dist !== undefined) {
          /* the plant's stop report measures the TRUE front; keep the onboard estimate alongside */
          if (S.stop && S.stop.truth_mm == null) {
            S.stop.truth_mm = dist;
            if (S.stop.ev) { S.stop.ev.html += ` · true front ${LS.fdist(dist / 1000)} m before`; S.evRev = (S.evRev || 0) + 1; }
            return;
          }
          if (!S.stop) return reportStop(S, t, dist, null, 'event');
        }
        return;
      }
      case 'signal': case 'aspect': case 'ma_update': {
        const id = pick(d, ['signal_id', 'id']);
        const asp = aspectKey(pick(d, ['aspect', 'state']));
        if (kind === 'ma_update') {
          const eoa = num(d.eoa_mm);
          S.maAspects[id] = asp;
          if (S.maSeen[id] === asp) return;
          S.maSeen[id] = asp;
          const sg = S.track && S.track.signals.find((x) => String(x.id) === String(id));
          return addEvent(S, t, 'signal', 'info', `<b>Movement authority</b> ${LS.esc(sg ? sigName(sg) : 'signal S' + id)} ${asp}${eoa ? ' · end of authority ' + LS.ffix(eoa / 1e6, 3) + ' km' : ''}`);
        }
        if (S.aspects[id] === asp) return;
        S.aspects[id] = asp;
        const sig = S.track && S.track.signals.find((s) => String(s.id) === String(id));
        if (sig) sig.aspect = asp;
        addEvent(S, t, 'signal', 'info', `<b>${LS.esc(cap(sig ? sigName(sig) : 'signal S' + id))}</b> aspect ${asp}`);
        return;
      }
      case 'stress_on': case 'stress_off': case 'load': {
        const bits = [d.threads !== undefined && d.threads + ' threads', d.prio !== undefined && 'prio ' + d.prio].filter(Boolean).join(', ');
        const p = S.procs.stress || (S.procs.stress = { name: 'stress', restarts: 0 });
        p.state = kind === 'stress_off' ? 'idle' : 'loading'; p.t = t;
        return addEvent(S, t, 'load', 'wrn', `<b>CPU load ${kind === 'stress_off' ? 'off' : 'on'}</b>${bits ? ' — ' + LS.esc(bits) : ''}`);
      }
      case 'das_slow':
        return addEvent(S, t, 'load', 'wrn', `<b>Advisor slowed</b> ${isNum(num(d.slow_ms)) ? 'artificial ' + LS.fint(num(d.slow_ms)) + ' ms delay (test injection)' : 'test injection'}`);
      case 'das_misbehave':
        return addEvent(S, t, 'load', 'wrn', '<b>Advisor misbehave mode</b> test injection');
      case 'dmi_start': {
        addEvent(S, t, 'start', 'info', `<b>Display process started</b>${d.restart ? ' (restart)' : ''}`);
        if (d.restart) return onProc(S, Object.assign({}, d, { name: 'dmi', state: 'restarted', event: true }), t);
        return;
      }
      case 'ack': case 'acknowledge':
        for (const x of S.messages) if (x.needsAck) { x.ack = true; x.needsAck = false; }
        return addEvent(S, t, 'ack', 'ok', '<b>Driver acknowledged</b>');
      case 'intervention':
        return; /* derived from status transitions to avoid duplicates */
      case 'mode': { /* LS_EV_MODE: a1 = new mode, a2 = old mode (ls_proto.h) */
        const MN = ['STANDSTILL', 'FS', 'IND', 'OVS', 'WRN', 'INT_SB', 'INT_EB', 'TRIP'];
        const nm = (x) => (MN[x] !== undefined ? MN[x] : String(x));
        if (!isNum(num(d.a1))) return;
        return addEvent(S, t, 'mode', 'info', `<b>Supervision mode</b> ${LS.esc(nm(num(d.a2)))} → ${LS.esc(nm(num(d.a1)))}`);
      }
      case 'brake_cmd': { /* LS_EV_BRAKE_CMD: a1 = level | cut<<8 | release<<16, a2 = errno (0 = accepted) */
        const v = num(d.a1) | 0, lv = v & 0xff, cut = (v >> 8) & 1, rel = (v >> 16) & 1;
        const L = ['brake released', 'service brake', 'emergency brake'][lv] || 'brake level ' + lv;
        const err = num(d.a2) | 0;
        return addEvent(S, t, 'brake', err ? 'wrn' : 'info', `<b>Brake command</b> ${LS.esc(L)}${cut ? ' · traction cut' : ''}${rel ? ' · release requested' : ''}${err ? ' · rejected (errno ' + err + ')' : ''}`);
      }
      default: {
        const text = [d.text, d.message, typeof r.detail === 'string' ? r.detail : '', d.note].find((v) => typeof v === 'string' && v) || '';
        addEvent(S, t, kind || 'event', d.sev || 'info', `<b>${LS.esc(kind.replace(/_/g, ' ') || 'event')}</b>${text ? ' ' + LS.esc(text) : ''}`);
      }
    }
  }

  /* ---------- public API ---------- */
  function apply(S, r) {
    if (!r || typeof r !== 'object') return;
    const ty = typeOf(r);
    /* the track description carries no meaningful time (t_ns 0): keep it off the run clock */
    const t = ty === 'track' ? null : tOf(r);
    if (t != null) {
      if (S.t0 === null || t < S.t0) S.t0 = S.t0 === null ? t : S.t0;
      if (S.t === null || t > S.t) S.t = t;
    }
    if (r.source && !S.run.source) S.run.source = r.source;
    switch (ty) {
      case 'hello': case 'run': case 'header': case 'meta': onHello(S, r); break;
      case 'track': onTrack(S, r); break;
      case 'status': onStatus(S, r, t); break;
      case 'cycle': onCycle(S, r, t); break;
      case 'truth': case 'plant': onTruth(S, r, t); break;
      case 'advice': onAdvice(S, r, t); break;
      case 'driver': case 'input': onDriver(S, r, t); break;
      case 'metrics': case 'stats': onMetrics(S, r, t); break;
      case 'proc': case 'process': onProc(S, r, t); break;
      case 'event': onEvent(S, r, t); break;
      case 'trace': onTrace(S, r, t); break;
      case 'aspects': onAspects(S, r, t); break;
      case 'health': onHealth(S, r, t); break;
      default:
        if (r.cycle !== undefined && r.mode !== undefined) onStatus(S, r, t);
    }
    S.dirty = true;
  }

  function linkLost(S, wallMs, isBench) {
    if (S.linkDown) return;
    const st = S.status || {};
    S.linkDown = { wall: wallMs, t: S.t, cycle: st.cycle, missed: st.missed_cycles };
    if (isBench) addEvent(S, S.t, 'link', 'wrn', '<b>Bench stream lost</b> reconnecting');
    else addEvent(S, S.t, 'link', 'wrn', '<b>Display link lost</b> browser lost the event stream');
    S.dirty = true;
  }
  /* record display-link changes in the bench log (the bench keeps its own stream) */
  function noteDisplayLink(SB, up) {
    if (up === !SB._dispDown) return;
    SB._dispDown = !up;
    addEvent(SB, SB.t, 'link', up ? 'ok' : 'wrn', up ? '<b>Display link restored</b> (browser)' : '<b>Display link lost</b> (browser) — cab display reconnecting');
    SB.dirty = true;
  }
  function linkRestored(S, wallMs, isBench) {
    const d = S.linkDown;
    if (!d) return;
    S.linkDown = null;
    if (isBench) {
      addEvent(S, null, 'link', 'ok', `<b>Bench stream restored</b> after ${LS.ffix((wallMs - d.wall) / 1000, 1)} s`);
      S.dirty = true;
      return;
    }
    const secs = (wallMs - d.wall) / 1000;
    const msg = addMsg(S, null, 'info', 'Display link restored', 'Collecting what happened while the link was down…', { kind: 'catchup' });
    /* the gap is measured on the target clock: last status before the loss to the first after it */
    S.catchup = { since: d.t, items: [], msg, cycle: d.cycle, missed: d.missed, until: wallMs + 2500, end: null };
    addEvent(S, null, 'link', 'ok', `<b>Display link restored</b> after ${LS.ffix(secs, 1)} s (browser clock)`);
    S.dirty = true;
  }
  /* called each frame: finalise the catch-up summary after a short window */
  function tickCatchup(S, wallMs) {
    const c = S.catchup;
    if (!c) return;
    const e = c.end;   /* frozen at the first status record after reconnect */
    let head = '';
    if (e && isNum(e.t) && isNum(c.since)) {
      const parts = [];
      if (isNum(e.cycle) && isNum(c.cycle) && e.cycle >= c.cycle) parts.push(`${LS.fint(e.cycle - c.cycle)} supervision cycles`);
      if (isNum(e.missed) && isNum(c.missed) && e.missed >= c.missed) parts.push(`${LS.fint(e.missed - c.missed)} missed`);
      head = `In the ${LS.ffix((e.t - c.since) / 1e9, 2)} s gap: ` + (parts.length ? parts.join(', ') : 'no cycle data') + '. ';
      c.msg.text = `Display link restored — ${LS.ffix((e.t - c.since) / 1e9, 1)} s gap`;
    }
    const evs = c.items.slice(0, 4);
    const detail = head + (evs.length ? evs.join(' · ') : (wallMs < c.until ? 'Collecting events…' : 'No events recorded in the gap.'));
    if (detail !== c.msg.detail) { c.msg.detail = detail; S.dirty = true; }
    if (wallMs >= c.until) S.catchup = null;
  }

  function acknowledge(S) {
    let any = false;
    for (const x of S.messages) if (x.needsAck && !x.ack) { x.ack = true; x.needsAck = false; any = true; }
    S.dirty = true;
    return any;
  }
  /* Data-freshness watchdog. A connected stream that stops delivering status must never
     look live. noteRx() is called on every status/cycle record; checkStale() on a timer.
     Times are in ms on one caller-chosen clock (browser wall clock live, stream time in replay). */
  function noteRx(S, nowMs) {
    S.lastRx = nowMs;
    if (S.stale) {
      const secs = (nowMs - S.stale.lastRx) / 1000;
      addEvent(S, S.t, 'stale', 'ok', `<b>Data fresh again</b> after ${LS.ffix(secs, 1)} s without status`);
      S.stale = null;
      S.dirty = true;
    }
  }
  function checkStale(S, nowMs, limitMs, bench) {
    if (S.lastRx == null || S.stale || S.linkDown) return false;
    if (nowMs - S.lastRx <= limitMs) return false;
    const st = S.status || {};
    S.stale = { lastRx: S.lastRx, t: S.t, cycle: st.cycle, missed: st.missed_cycles,
                bench: bench && bench.status ? { cycle: bench.status.cycle, missed: bench.status.missed_cycles } : null };
    addEvent(S, S.t, 'stale', 'wrn', `<b>Data stale</b> no status for ${LS.ffix(limitMs / 1000, 1)} s — figures frozen`);
    S.dirty = true;
    return true;
  }

  /* Latched standstill after an intervention: the outcome the product exists for.
     Margin = onboard estimate (EoA - estimated front) on the cab; the bench uses the true front. */
  function safeStop(S, preferTruth) {
    const st = S.status, sp = S.stop;
    if (!st || !sp || !isNum(st.speed_mm_s) || st.speed_mm_s !== 0) return null;
    const M = MODES[st.mode];
    if (!(st.brake_level > 0 || (M && M.state === 'int'))) return null;
    const mm = preferTruth ? (sp.truth_mm ?? sp.est_mm) : (sp.est_mm ?? sp.truth_mm);
    if (!isNum(mm)) return null;
    return { mm, signal: sp.signal, eb: st.brake_level === 2 || st.mode === 6 || st.mode === 7, sb: st.brake_level === 1 || st.mode === 5 };
  }
  function needsAck(S) { return S.messages.some((x) => x.needsAck && !x.ack); }

  Object.assign(LS, { noteRx, checkStale, safeStop, signalAt, noteDisplayLink, truthAt, fresh, apply, linkLost, linkRestored, tickCatchup, acknowledge, needsAck, PROC_ORDER, PROC_ROLE, CONDITIONS, typeOf, tOf });
})();
