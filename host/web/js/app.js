/* Wiring: source selection, render loop, keyboard and touch controls. */
(function () {
  'use strict';
  const LS = window.LS;
  const $ = (id) => document.getElementById(id);
  const params = new URLSearchParams(location.search);

  /* Two independent states: S feeds the cab display (from the dmi's /events),
     SB feeds the test bench (from a stream that does not pass through dmi). */
  let S = LS.fresh();
  let SB = LS.fresh();
  let live = null, liveBench = null, benchShared = false, replay = null;
  /* bench stream default: same host, display port + 1, /bench-events (host/devsim and the host relay) */
  const BENCH_URL = params.get('bench') ||
    `${location.protocol}//${location.hostname}:${(Number(location.port) || (location.protocol === 'https:' ? 443 : 80)) + 1}/bench-events`;
  let mode = 'none';          /* none | live | replay | fixture */
  let notch = 0, notchLocalAt = -1e9, inputOk = null;
  let lastAnnounce = null;

  /* ---------------- source badge ---------------- */
  function streamSource() { return (S.run.source || SB.run.source || (replay && replay.source) || '').toLowerCase(); }
  /* where the data comes from, said inside the badge itself (legible at phone size) */
  function whereOf(src) {
    if (src === 'qnx-qemu') return 'QNX 8.0 · QEMU x86_64';
    if (src === 'qnx-pi5') return 'QNX 8.0 · Raspberry Pi 5';
    if (/^qnx/.test(src)) return 'QNX 8.0 · ' + src.replace(/^qnx-?/, '');
    if (src === 'devsim') return 'host devsim';
    return '';
  }
  function badgeKind() {
    const src = streamSource();
    const where = whereOf(src);
    if (mode === 'fixture') return { kind: 'fixture', text: 'DEV FIXTURE · layout sample', detail: 'Hand-made layout sample — not measured data', wm: 'DEV FIXTURE', data: 'fixture', sub: 'layout fixture, not measured' };
    if (mode === 'replay') {
      const name = replay ? replay.name : '';
      if (src === 'devsim') return { kind: 'dev', text: 'DEV ONLY · REPLAY · host devsim', detail: `${name} · recording, not evidence`, wm: 'REPLAY', data: 'replay', sub: 'host Linux (devsim) recording' };
      return { kind: 'replay', text: 'REPLAY' + (where ? ' · ' + where : ''), detail: `${name} · recorded, not live`, wm: 'REPLAY', data: 'replay', sub: where ? where + ' · recorded' : 'recorded run' };
    }
    if (mode === 'live') {
      const dev = src === 'devsim' || String(SB.run.source || '').toLowerCase() === 'devsim';
      if (S.linkDown) return dev
        ? { kind: 'dev', text: 'DEV ONLY · host devsim · display link lost', detail: 'display stream reconnecting; bench stream unaffected', data: 'dev', wm: 'DEV ONLY', sub: 'host Linux (devsim)' }
        : { kind: 'lost', text: 'DISPLAY LINK LOST' + (where ? ' · ' + where : ''), detail: 'Display stream reconnecting — bench stream unaffected', data: 'live', wm: '', sub: where };
      if (S.stale) return dev
        ? { kind: 'dev', text: 'DEV ONLY · host devsim · display data stale', detail: 'connected, but no status for over 1 s', data: 'dev', wm: 'DEV ONLY', sub: 'host Linux (devsim)' }
        : { kind: 'unknown', text: 'LIVE · STALE' + (where ? ' · ' + where : ''), detail: 'connected, but no status for over 1 s — values frozen', data: 'live', wm: '', sub: where };
      if (!live || !live.opened) return { kind: 'lost', text: 'CONNECTING', detail: live ? live.url : '', data: 'none', sub: '' };
      if (dev) return { kind: 'dev', text: 'DEV ONLY · host devsim', detail: 'host Linux harness · not the QNX target', wm: 'DEV ONLY', data: 'dev', sub: 'host Linux (devsim)' };
      if (/^qnx/.test(src)) return { kind: 'live', text: 'LIVE · ' + where, detail: S.run.target || '', data: 'live', sub: where };
      return { kind: 'unknown', text: 'SOURCE UNVERIFIED', detail: src ? 'stream source "' + src + '"' : 'stream did not state its source', data: 'none', sub: '' };
    }
    return { kind: 'none', text: 'NO DATA', detail: '', data: 'none', sub: '' };
  }
  let badgeSig = '';
  function renderBadge() {
    const b = badgeKind();
    const sig = JSON.stringify(b);
    if (sig === badgeSig) return;
    badgeSig = sig;
    const el = $('sourceBadge');
    el.dataset.kind = b.kind;
    el.querySelector('.srcbadge-text').textContent = b.text;
    LS.setText($('sourceDetail'), b.detail || '');
    $('sourceDetail').title = b.detail || '';
    document.body.dataset.source = b.data;
    document.querySelectorAll('.wm-text').forEach((n) => { n.textContent = b.wm || ''; });
    document.querySelectorAll('.frametag').forEach((n) => { n.textContent = b.wm || ''; });
    /* the header never claims QNX unless the stream does */
    LS.setText($('brandSub'), 'Onboard train protection' + (b.sub ? ' · ' + b.sub : ''));
    LS.setText($('tpTag'), b.text);
  }

  /* ---------------- render ---------------- */
  function interactive() {
    return mode === 'live' && !S.linkDown && !S.stale && live && live.opened;
  }
  function currentNotch() {
    if (interactive() && performance.now() - notchLocalAt < 1500) return notch;
    if (S.driver) return (S.driver.power_notch || 0) - (S.driver.service_brake || 0);
    return interactive() ? notch : null;
  }

  let ageTimer = null;
  function overlay(now) {
    const ov = $('linkOverlay');
    let show = false, title = '', body = '', age = 0;
    let base = null;
    if (S.linkDown) {
      show = true;
      title = 'Display offline — train protection running';
      body = 'Supervision runs in the vital processes, not in this display. The cab values behind this notice are frozen and greyed; this screen reconnects by itself.';
      age = (now - S.linkDown.wall) / 1000;
      base = S.linkDown.bench;
    } else if (S.stale) {
      show = true;
      title = 'Display data stale — train protection running';
      body = 'The display stream is connected but has delivered no status for over 1 s (the display process may be starved of CPU). Supervision runs in the vital processes; the cab values behind this notice are frozen.';
      const nowRef = mode === 'live' ? now : (S.replayT != null ? S.replayT / 1e6 : now);
      age = (nowRef - S.stale.lastRx) / 1000;
      base = S.stale.bench;
    } else if (S.dmiDown && mode !== 'live') {
      show = true;
      title = 'Display offline — train protection running' + (mode === 'replay' ? ' (recorded)' : '');
      body = 'The driver display process was stopped. Supervision continued in the vital processes; the cab values behind this notice are frozen at the moment it stopped.';
      const t = mode === 'replay' ? S.replayT : S.t;
      age = S.dmiDown.t != null && t != null ? (t - S.dmiDown.t) / 1e9 : 0;
      base = { cycle: S.dmiDown.cycle, missed: S.dmiDown.missed };
    }
    /* live proof from the independent bench stream: cycles since the display went away */
    let proof = '';
    const bst = SB.status;
    const benchUp = !SB.linkDown && !(benchShared && S.linkDown);
    if (show && base && bst && benchUp && isFinite(base.cycle) && isFinite(bst.cycle) && bst.cycle >= base.cycle) {
      const missed = isFinite(bst.missed_cycles) && isFinite(base.missed) ? bst.missed_cycles - base.missed : null;
      proof = `Since display ${S.stale && !S.linkDown ? 'stalled' : 'loss'}: ${LS.fint(bst.cycle - base.cycle)} supervision cycles · ${missed === null ? '—' : LS.fint(missed)} missed`;
    }
    const lp = $('linkProof');
    if (lp.hidden === !!proof) lp.hidden = !proof;
    LS.setText(lp, proof ? proof + ' (bench stream)' : '');
    const bl = $('benchLive');
    if (bl.hidden === !!proof) bl.hidden = !proof;
    LS.setText(bl, proof);
    $('pfCycles').classList.toggle('watch', !!proof);
    if (ov.hidden === show) ov.hidden = !show;
    /* the outage timer ticks at 4 Hz only while the notice is visible */
    if (show && !ageTimer) ageTimer = setInterval(() => overlay(performance.now()), 250);
    if (!show && !SB.stale && !SB.linkDown && ageTimer) { clearInterval(ageTimer); ageTimer = null; }
    const benchDown = !!SB.linkDown || (benchShared && !!S.linkDown);
    const benchStale = !benchDown && !!SB.stale;
    const bs = $('benchStale');
    const showB = benchDown || benchStale;
    if (bs.hidden === showB) bs.hidden = !showB;
    LS.setText(bs, benchStale ? `Bench data stale — no records for ${LS.ffix(((mode === 'live' ? now : (SB.replayT || 0) / 1e6) - SB.stale.lastRx) / 1000, 1)} s · figures frozen` : 'Bench stream interrupted — figures frozen');
    document.body.classList.toggle('benchstale', showB);
    if (showB && !ageTimer) ageTimer = setInterval(() => overlay(performance.now()), 250);
    document.body.classList.toggle('stale', show);
    if (show) {
      LS.setText($('linkTitle'), title);
      LS.setText($('linkBody'), body);
      LS.setText($('linkAge'), LS.ffix(Math.max(0, age), 1));
      const ago = S.linkDown || S.stale;
      LS.setText($('linkAgeLbl'), ago ? 'Last status update' : 'Display down for');
      LS.setText($('linkAgeSfx'), ago ? ' ago' : '');
    }
  }

  /* Redraw only when new data arrived, at most 10 Hz for the cab display and 20 Hz for
     the bench. No continuous animation loop: an idle page costs nothing. */
  const DMI_MIN_MS = 100, BENCH_MIN_MS = 100;
  let framePending = false, lastDmi = -1e9, lastBench = -1e9, laterTimer = null;
  function schedule() {
    if (framePending) return;
    framePending = true;
    requestAnimationFrame(frame);
  }
  function frame(now) {
    framePending = false;
    const D = LS.DMI, B = LS.BENCH;
    if (S.catchup) LS.tickCatchup(S, performance.now());
    if (SB.catchup) SB.catchup = null;
    renderBadge();
    overlay(now);
    /* one run clock for both panels (same target monotonic clock) */
    if (S.t0 != null && SB.t0 != null && S.t0 !== SB.t0 && S.bootNonce === SB.bootNonce) S.t0 = SB.t0 = Math.min(S.t0, SB.t0);
    let wait = Infinity;
    if (S.dirty) {
      if (now - lastDmi >= DMI_MIN_MS) {
        S.dirty = false; lastDmi = now;
        /* a recorded display outage freezes the cab display, exactly as the driver saw it */
        const frozen = S.dmiDown && mode !== 'live';
        if (!frozen) renderDmi(D, S);
        else if (!S.dmiDown.drawn) { S.dmiDown.drawn = true; renderDmi(D, Object.assign({}, S, S.dmiDown.snap || {})); }
      } else wait = Math.min(wait, DMI_MIN_MS - (now - lastDmi));
    }
    if (SB.dirty && document.body.dataset.view !== 'dmi') {
      if (now - lastBench >= BENCH_MIN_MS) {
        SB.dirty = false; lastBench = now;
        B.renderRun(SB);
        B.renderTrackAll(SB);
        B.renderTrackZoom(SB);
        B.renderMetrics(SB);
        B.renderSpark(SB);
        B.renderProcs(SB);
        B.renderEvents(SB);
        renderBenchSource();
      } else wait = Math.min(wait, BENCH_MIN_MS - (now - lastBench));
    }
    if (replay) renderTransport();
    if (wait < Infinity) { clearTimeout(laterTimer); laterTimer = setTimeout(schedule, Math.ceil(wait)); }
  }

  let benchSrcSig = '';
  function renderBenchSource() {
    let txt = '';
    if (mode === 'live') txt = benchShared ? 'Bench data: shared with the display stream (no independent bench stream found)' : (liveBench && liveBench.opened ? 'Bench data: independent stream, not via the display process' : 'Bench data: connecting…');
    else if (mode === 'replay' || mode === 'fixture') txt = 'Bench data: recorded file';
    if (txt === benchSrcSig) return;
    benchSrcSig = txt;
    LS.setText($('benchSrc'), txt);
  }

  function renderDmi(D, V) {
    D.renderDial(V);
    D.renderTarget(V);
    D.renderPlanning(V);
    D.renderStatus(V);
    D.renderMessages(V);
    D.renderAdvice(V);
    D.renderNotch(V, currentNotch(), interactive());
    const ack = $('ackBtn');
    const req = LS.needsAck(V);
    ack.disabled = !(interactive() && req);
    ack.classList.toggle('req', req);
    LS.setText($('ackHint'), mode === 'live' ? 'Space' : (req ? 'replay · no input' : 'Space'));
    LS.setText($('msgClock'), V.t != null && V.t0 != null ? 'T+' + LS.ftime((V.t - V.t0) / 1e9, 1) : '');
    if (V.lastAnnounce && V.lastAnnounce !== lastAnnounce) {
      lastAnnounce = V.lastAnnounce;
      LS.setText($('intervLive'), lastAnnounce);
    }
  }

  /* replay clock: a 20 Hz timer only while playing */
  let playTimer = null, playLast = 0;
  function setPlaying(on) {
    if (!replay) return;
    replay.playing = on;
    clearInterval(playTimer); playTimer = null;
    if (on) {
      playLast = performance.now();
      playTimer = setInterval(() => {
        const now = performance.now();
        const dt = Math.min(250, now - playLast); playLast = now;
        replay.advanceTo(sinkReplay, replay.pos + dt * 1e6 * replay.speed);
        S.replayT = SB.replayT = replay.lim;
        LS.checkStale(S, replay.lim / 1e6, 1000, SB); LS.checkStale(SB, replay.lim / 1e6, 1500, null);
        if (replay.ended()) setPlaying(false);
        S.dirty = SB.dirty = true; schedule();
      }, 50);
    }
    S.dirty = SB.dirty = true; schedule();
  }

  /* ---------------- transport ---------------- */
  function renderTransport() {
    const r = replay;
    const f = r.duration ? r.pos / r.duration : 0;
    const sc = $('tpScrub');
    if (document.activeElement !== sc || !sc._drag) sc.value = Math.round(f * 1000);
    LS.setText($('tpTime'), `${LS.ftime(r.pos / 1e9, 1)} / ${LS.ftime(r.duration / 1e9, 1)}`);
    const ic = $('tpPlayIcon');
    const want = r.playing ? 'pause' : 'play';
    if (ic.dataset.k !== want) {
      LS.clear(ic);
      if (r.playing) { LS.el('rect', { x: 6, y: 5, width: 4, height: 14, rx: 1 }, ic); LS.el('rect', { x: 14, y: 5, width: 4, height: 14, rx: 1 }, ic); }
      else LS.el('path', { d: 'M8 5l11 7-11 7z' }, ic);
      ic.dataset.k = want;
      $('tpPlay').setAttribute('aria-label', r.playing ? 'Pause replay' : 'Play replay');
    }
  }
  function seek(frac) {
    const target = Math.max(0, Math.min(1, frac)) * replay.duration;
    if (target < replay.pos) {
      S = LS.fresh(); SB = LS.fresh();
      replay.reset(sinkReplay);
    }
    replay.advanceTo(sinkReplay, target);
    S.replayT = SB.replayT = replay.lim;
    S.dirty = SB.dirty = true; schedule(); schedule();
  }
  function buildMarks() {
    const svg = $('tpMarks');
    LS.clear(svg);
    for (const m of replay.marks) LS.el('rect', { x: m.p * 1000 - 1, y: 0, width: 2, height: 10, fill: m.kind === 'int' ? '#ff7272' : '#b4c0cb' }, svg);
    for (const p of replay.interventions) LS.el('path', { d: `M${p * 1000 - 5} 0 h10 l-5 8 z`, fill: '#ff7272' }, svg);
  }
  function bindTransport() {
    $('tpPlay').addEventListener('click', () => {
      if (!replay) return;
      if (replay.ended()) seek(0);
      setPlaying(!replay.playing);
    });
    $('tpSpeed').addEventListener('change', (e) => { if (replay) replay.speed = Number(e.target.value) || 1; });
    const sc = $('tpScrub');
    sc.addEventListener('pointerdown', () => { sc._drag = true; });
    sc.addEventListener('pointerup', () => { sc._drag = false; });
    sc.addEventListener('input', () => { if (replay) seek(Number(sc.value) / 1000); });
  }

  /* ---------------- sources ---------------- */
  /* replay records: an optional "stream" tag ("dmi" | "bench") routes them; untagged go to both */
  function sinkReplay(r) {
    const tag = String(r.stream || r.channel || '').toLowerCase();
    const ty = LS.typeOf(r), t = LS.tOf(r);
    if (tag !== 'bench') { LS.apply(S, r); if (ty === 'status' && t != null) LS.noteRx(S, t / 1e6); }
    if (tag !== 'dmi') { LS.apply(SB, r); if ((ty === 'status' || ty === 'cycle') && t != null) LS.noteRx(SB, t / 1e6); }
  }
  let freshTimer = null;
  function stop() {
    clearInterval(freshTimer); freshTimer = null;
    if (replay) setPlaying(false);
    if (live) { live.close(); live = null; }
    if (liveBench) { liveBench.close(); liveBench = null; }
    replay = null;
    S = LS.fresh(); SB = LS.fresh();
    $('transport').hidden = true;
  }
  function startLive(url) {
    stop();
    mode = 'live';
    live = new LS.LiveSource(url, {
      onRecord: (r) => {
        LS.apply(S, r);
        if (LS.typeOf(r) === 'status') LS.noteRx(S, performance.now());
        if (benchShared) { LS.apply(SB, r); if (/^(status|cycle)$/.test(LS.typeOf(r))) LS.noteRx(SB, performance.now()); }
        schedule();
      },
      onOpen: () => { LS.linkRestored(S, performance.now()); LS.noteDisplayLink(SB, true); S.dirty = true; schedule(); setTimeout(schedule, 2700); },
      onDrop: () => {
        if (live && live.opened) {
          LS.linkLost(S, performance.now());
          if (S.linkDown && !S.linkDown.bench && SB.status) S.linkDown.bench = { cycle: SB.status.cycle, missed: SB.status.missed_cycles };
          LS.noteDisplayLink(SB, false);
        }
        S.dirty = true; schedule();
      },
      onError: () => {},
    });
    /* independent bench stream; if it never opens, fall back to sharing the display stream (labelled) */
    liveBench = new LS.LiveSource(BENCH_URL, {
      onRecord: (r) => {
        if (benchShared) return;
        LS.apply(SB, r);
        if (/^(status|cycle)$/.test(LS.typeOf(r))) LS.noteRx(SB, performance.now());
        schedule();
      },
      onOpen: () => {
        if (benchShared) { benchShared = false; SB = LS.fresh(); }
        LS.linkRestored(SB, performance.now(), true);
        SB.dirty = true; schedule();
      },
      onDrop: () => { if (liveBench && liveBench.opened && !benchShared) LS.linkLost(SB, performance.now(), true); SB.dirty = true; schedule(); },
      onError: () => {},
    });
    setTimeout(() => {
      if (liveBench && !liveBench.opened && mode === 'live') { benchShared = true; SB.dirty = true; schedule(); }
    }, 3000);
    /* freshness watchdog, 4 Hz: cab stale after 1.0 s without status, bench after 1.5 s */
    clearInterval(freshTimer);
    freshTimer = setInterval(() => {
      const now = performance.now();
      const a = LS.checkStale(S, now, 1000, SB), b = LS.checkStale(SB, now, 1500, null);
      if (a || b) schedule();
    }, 250);
  }
  function startReplay(text, name, asFixture) {
    const { records, bad } = LS.parseNdjson(text);
    if (!records.length) throw new Error(`No JSON records found in ${name}`);
    stop();
    mode = asFixture ? 'fixture' : 'replay';
    replay = new LS.ReplaySource(records, name);
    replay.reset(sinkReplay);
    replay.speed = Number($('tpSpeed').value) || 1;
    $('transport').hidden = false;
    buildMarks();
    $('startSheet').hidden = true;
    /* deep link: ?at=<seconds since run start>&paused=1 (for reproducible captures) */
    const at = Number(params.get('at'));
    if (isFinite(at) && at > 0 && replay.duration) seek((at * 1e9) / replay.duration);
    setPlaying(params.get('paused') !== '1');
    if (bad) console.warn(`${bad} malformed line(s) skipped in ${name}`);
    S.dirty = true; schedule();
  }
  function loadUrl(path, asFixture) {
    return fetch(path, { cache: 'no-store' })
      .then((r) => { if (!r.ok) throw new Error(`${path}: HTTP ${r.status}`); return r.text(); })
      .then((t) => startReplay(t, path.split('/').pop(), asFixture));
  }
  function showSheet(err) {
    $('startSheet').hidden = false;
    LS.setText($('sheetErr'), err || '');
  }
  function bindFile() {
    const fp = $('filePicker');
    const open = () => fp.click();
    $('openBtn').addEventListener('click', open);
    $('sheetOpen').addEventListener('click', open);
    fp.addEventListener('change', () => {
      const f = fp.files && fp.files[0];
      if (!f) return;
      f.text().then((t) => startReplay(t, f.name, /^dev-sample/i.test(f.name)))
        .catch((e) => showSheet(String(e.message || e)));
      fp.value = '';
    });
    $('sheetFixture').addEventListener('click', () => {
      loadUrl('fixtures/dev-sample.ndjson', true).catch(() => showSheet('The fixture can only be fetched when this page is served over HTTP (for example by host/devsim). Use “Open recorded run…” and pick host/web/fixtures/dev-sample.ndjson instead.'));
    });
  }

  /* ---------------- driver input ---------------- */
  function setNotch(v) {
    if (!interactive()) return;
    const n = Math.max(-3, Math.min(4, v));
    if (n === notch && performance.now() - notchLocalAt < 1500) return;
    notch = n; notchLocalAt = performance.now();
    S.dirty = true; schedule();
    LS.sendInput({ power_notch: Math.max(0, n), service_brake: Math.max(0, -n), acknowledge: 0 }).then((ok) => { inputOk = ok; });
  }
  function acknowledge() {
    if (!interactive() || !LS.needsAck(S)) return;
    const n = currentNotch() ?? 0;
    LS.sendInput({ power_notch: Math.max(0, n), service_brake: Math.max(0, -n), acknowledge: 1 }).then((ok) => { inputOk = ok; });
    LS.acknowledge(S);
  }
  function bindInput() {
    $('notchUp').addEventListener('click', () => setNotch((currentNotch() ?? 0) + 1));
    $('notchDown').addEventListener('click', () => setNotch((currentNotch() ?? 0) - 1));
    $('ackBtn').addEventListener('click', acknowledge);
    document.addEventListener('keydown', (e) => {
      if (e.altKey || e.ctrlKey || e.metaKey) return;
      const tag = (e.target && e.target.tagName) || '';
      const inField = tag === 'INPUT' || tag === 'SELECT' || tag === 'TEXTAREA';
      const onButton = tag === 'BUTTON';
      if (inField) return;
      const k = e.key;
      if (k === 'ArrowUp' || k === 'w' || k === 'W') { e.preventDefault(); setNotch((currentNotch() ?? 0) + 1); }
      else if (k === 'ArrowDown' || k === 's' || k === 'S') { e.preventDefault(); setNotch((currentNotch() ?? 0) - 1); }
      else if (k === ' ' && !onButton) { e.preventDefault(); acknowledge(); }
      else if ((k === 'k' || k === 'K') && replay) setPlaying(!replay.playing);
      else if (k === '1') setView('dmi');
      else if (k === '2') setView('both');
      else if (k === '3') setView('bench');
    });
  }

  /* ---------------- view switch ---------------- */
  function setView(v) {
    document.body.dataset.view = v;
    document.querySelectorAll('[data-view-btn]').forEach((b) => b.setAttribute('aria-pressed', String(b.dataset.viewBtn === v)));
    S.dirty = SB.dirty = true; schedule(); schedule();
  }
  function bindView() {
    document.querySelectorAll('[data-view-btn]').forEach((b) => b.addEventListener('click', () => setView(b.dataset.viewBtn)));
    const v = params.get('view');
    if (v === 'dmi' || v === 'bench' || v === 'both') setView(v);
    else if (window.matchMedia('(max-width: 760px)').matches) setView('dmi');
  }

  /* ---------------- boot ---------------- */
  function boot() {
    /* ?film=1: kiosk/film mode — chrome hidden, larger type, three proof numbers */
    if (params.get('film') === '1') document.body.classList.add('film');
    const dial = Number(params.get('dial'));
    if ([140, 180, 250, 400].includes(dial)) LS.dialOverride = dial;
    LS.DMI.buildNotches();
    LS.BENCH.bindSpark();
    bindView(); bindTransport(); bindFile(); bindInput();
    window.addEventListener('resize', () => { S.dirty = SB.dirty = true; schedule(); schedule(); });
    const rp = params.get('replay');
    const fx = params.get('fixture');
    const lv = params.get('live');
    if (rp) loadUrl(rp, /(^|\/)dev-sample[^/]*$/i.test(rp)).catch((e) => showSheet(String(e.message || e)));
    else if (fx !== null) loadUrl('fixtures/dev-sample.ndjson', true).catch((e) => showSheet(String(e.message || e)));
    else if (lv) startLive(lv);
    else if (location.protocol === 'http:' || location.protocol === 'https:') startLive('events');
    else showSheet();
    if (params.get('speed') && $('tpSpeed').querySelector(`option[value="${params.get('speed')}"]`)) $('tpSpeed').value = params.get('speed');
    schedule();
    /* expose for debugging in the console only */
    LS.BENCH.dmiState = () => S;
    LS.onResize = () => { S.dirty = SB.dirty = true; schedule(); };
    LS.BENCH.markDirty = () => { SB.dirty = true; schedule(); };
    window.__ls = { get bench() { return SB; }, get state() { return S; }, get replay() { return replay; }, seek: (f) => replay && seek(f) };
  }
  void inputOk;
  boot();
})();
