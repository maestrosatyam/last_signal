/* Driver machine interface rendering. ETCS-inspired layout, original artwork. */
(function () {
  'use strict';
  const LS = window.LS;
  const { el, clear, isNum, kmh, MODES, STATE_COLOR } = LS;

  const $ = (id) => document.getElementById(id);
  const CX = 300, CY = 300;
  const A0 = -144, A1 = 144;               /* dial sweep, degrees from 12 o'clock */
  const NOTCHES = [
    { v: 4, k: 'P4', g: 'power' }, { v: 3, k: 'P3', g: 'power' }, { v: 2, k: 'P2', g: 'power' }, { v: 1, k: 'P1', g: 'power' },
    { v: 0, k: 'C', g: 'coast', name: 'coast' },
    { v: -1, k: 'B1', g: 'brake' }, { v: -2, k: 'B2', g: 'brake' }, { v: -3, k: 'B3', g: 'brake' },
  ];

  function polar(r, deg) {
    const a = (deg * Math.PI) / 180;
    return [CX + r * Math.sin(a), CY - r * Math.cos(a)];
  }
  function arcPath(r, d0, d1) {
    if (d1 - d0 < 0.05) d1 = d0 + 0.05;
    const [x0, y0] = polar(r, d0), [x1, y1] = polar(r, d1);
    const large = d1 - d0 > 180 ? 1 : 0;
    return `M${x0.toFixed(2)} ${y0.toFixed(2)} A${r} ${r} 0 ${large} 1 ${x1.toFixed(2)} ${y1.toFixed(2)}`;
  }

  /* size an SVG's coordinate system to its rendered pixels so text never stretches */
  /* Sizes come from a ResizeObserver, so drawing never forces a synchronous layout. */
  const ro = typeof ResizeObserver === 'function' ? new ResizeObserver((entries) => {
    for (const e of entries) { e.target._cw = Math.round(e.contentRect.width); e.target._ch = Math.round(e.contentRect.height); }
    if (LS.onResize) LS.onResize();
  }) : null;
  function fit(svg) {
    if (!svg._obs || !ro) {
      const r0 = svg.getBoundingClientRect();
      svg._cw = Math.round(r0.width); svg._ch = Math.round(r0.height);
      if (ro) { ro.observe(svg); svg._obs = true; }
    }
    const w = Math.max(10, svg._cw), hgt = Math.max(10, svg._ch);
    if (svg._w !== w || svg._h !== hgt) {
      svg.setAttribute('viewBox', `0 0 ${w} ${hgt}`);
      svg.setAttribute('preserveAspectRatio', 'xMinYMin meet');
      svg._w = w; svg._h = hgt; svg._resized = true;
    } else svg._resized = false;
    return { w, h: hgt };
  }

  /* log-ish distance scale shared by the target bar and the planning area */
  const LOGK = 50;
  const L = (d) => Math.log10(1 + Math.max(0, d) / LOGK);

  /* ---------------- speedometer ---------------- */
  const D = { vmax: null };

  /* The dial range is fixed by the line/train data (constant for a run and across film
     shots); only without a track description does it fall back to observed speeds. */
  function dialRange(S) {
    if (LS.dialOverride) return LS.dialOverride;
    const ranges = [140, 180, 250, 400];
    let top = null;
    if (S.track && isNum(S.track.line_speed_mm_s)) top = kmh(S.track.line_speed_mm_s);
    else {
      const st = S.status;
      const c = st ? [st.v_permitted_mm_s, st.v_ebi_mm_s, st.speed_mm_s].filter(isNum).map(kmh) : [];
      top = c.length ? Math.max(...c) : 0;
    }
    return ranges.find((x) => x >= top * 1.02) || 400;
  }

  function buildDial(svg, vmax) {
    clear(svg);
    const title = document.createElementNS('http://www.w3.org/2000/svg', 'title');
    title.id = 'speedoTitle'; title.textContent = 'Speed and permitted speed'; svg.appendChild(title);
    const ang = (v) => A0 + (A1 - A0) * Math.max(0, Math.min(1, v / vmax));
    D.ang = ang;
    const defs = el('defs', null, svg);
    const grad = el('radialGradient', { id: 'dialbg', cx: '50%', cy: '42%', r: '60%' }, defs);
    el('stop', { offset: '0%', 'stop-color': '#121a22' }, grad);
    el('stop', { offset: '100%', 'stop-color': '#090c10' }, grad);

    el('circle', { cx: CX, cy: CY, r: 294, fill: 'url(#dialbg)', stroke: '#1c252f', 'stroke-width': 1.5 }, svg);
    el('path', { d: arcPath(279, A0, A1), fill: 'none', stroke: '#18212b', 'stroke-width': 14, 'stroke-linecap': 'butt' }, svg);

    /* ticks + numerals */
    const minor = vmax <= 180 ? 5 : 10, major = vmax <= 180 ? 10 : 50 / (vmax === 250 ? 2 : 1), label = vmax <= 180 ? 20 : 50;
    const gT = el('g', { 'aria-hidden': 'true' }, svg);
    const labels = [];
    for (let v = 0; v <= vmax + 0.01; v += minor) {
      const isLabel = Math.abs(v % label) < 0.01, isMajor = Math.abs(v % major) < 0.01;
      const a = ang(v);
      const [x0, y0] = polar(isLabel ? 232 : isMajor ? 240 : 247, a), [x1, y1] = polar(258, a);
      el('line', { x1: x0, y1: y0, x2: x1, y2: y1, stroke: isLabel ? '#dfe6ec' : isMajor ? '#7f8d9a' : '#46525e', 'stroke-width': isLabel ? 3 : isMajor ? 2 : 1.4, 'stroke-linecap': 'round' }, gT);
      if (isLabel) labels.push([v, a]);
    }
    D.gBand = el('g', null, svg);
    D.bandTarget = el('path', { fill: 'none', stroke: '#3a4652', 'stroke-width': 14 }, D.gBand);
    D.bandPerm = el('path', { fill: 'none', stroke: '#aab6c1', 'stroke-width': 14 }, D.gBand);
    D.bandOver = el('path', { fill: 'none', 'stroke-width': 14, opacity: 0.55 }, D.gBand);
    D.hook = el('path', { fill: 'none', 'stroke-width': 7, 'stroke-linecap': 'butt' }, D.gBand);
    D.ebi = el('path', { fill: 'var(--st-int)' }, D.gBand);

    /* mode text at top inside the dial */
    /* ETCS: the mode (FS) stays the mode; supervision status / brake intervention is a separate symbol */
    D.modeTxt = el('text', { x: CX - 12, y: CY + 122, 'text-anchor': 'end', 'font-size': 17, 'font-weight': 800, 'letter-spacing': 2, fill: '#93a4b8' }, svg);
    D.statG = el('g', { transform: `translate(${CX + 2} ${CY + 104}) scale(0.5)` }, svg);
    D.statTxt = el('text', { x: CX + 34, y: CY + 122, 'text-anchor': 'start', 'font-size': 17, 'font-weight': 850, 'letter-spacing': 1.5, fill: '#93a4b8' }, svg);

    D.needle = el('g', { style: `transform-origin: ${CX}px ${CY}px; transition: transform 120ms linear` }, svg);
    D.needlePath = el('path', { d: `M${CX - 6} ${CY - 70} L${CX - 1.6} ${CY - 246} L${CX + 1.6} ${CY - 246} L${CX + 6} ${CY - 70} Z`, fill: '#eef3f7' }, D.needle);
    /* numerals sit above the needle with a dark halo so the pointer passes beneath them */
    const gN = el('g', { 'aria-hidden': 'true' }, svg);
    for (const [v, a] of labels) {
      const [tx, ty] = polar(203, a);
      const t = el('text', { x: tx, y: ty + 9, 'text-anchor': 'middle', 'font-size': 25, 'font-weight': 600, fill: '#c9d3dc', stroke: '#0b1016', 'stroke-width': 6, 'paint-order': 'stroke', 'stroke-linejoin': 'round' }, gN);
      t.textContent = v;
    }
    el('circle', { cx: CX, cy: CY, r: 82, fill: '#080b0f', stroke: '#1c252f', 'stroke-width': 1 }, svg);
    D.hubRing = el('circle', { cx: CX, cy: CY, r: 74, fill: 'none', stroke: '#dfe6ec', 'stroke-width': 2.5 }, svg);
    D.speedTxt = el('text', { x: CX, y: CY + 20, 'text-anchor': 'middle', 'font-size': 64, 'font-weight': 700, fill: '#eef3f7', style: 'font-variant-numeric: tabular-nums', 'letter-spacing': -1 }, svg);
    const u = el('text', { x: CX, y: CY + 46, 'text-anchor': 'middle', 'font-size': 15, 'font-weight': 600, fill: '#8795a3', 'letter-spacing': 1.5 }, svg);
    u.textContent = 'km/h';

    /* permitted speed readout in the open bottom of the dial */
    D.permLbl = el('text', { x: CX, y: 508, 'text-anchor': 'middle', 'font-size': 13, 'font-weight': 700, 'letter-spacing': 2.4, fill: '#8795a3' }, svg);
    LS.setText(D.permLbl, 'PERMITTED');
    D.permTxt = el('text', { x: CX, y: 546, 'text-anchor': 'middle', 'font-size': 36, 'font-weight': 700, fill: '#eef3f7', style: 'font-variant-numeric: tabular-nums' }, svg);
    D.vmax = vmax;
  }

  function renderDial(S) {
    const svg = $('speedo');
    const vmax = dialRange(S);
    if (D.vmax !== vmax) buildDial(svg, vmax);
    const st = S.status;
    const M = st && MODES[st.mode];
    const state = M ? M.state : 'none';
    const col = STATE_COLOR[state] || STATE_COLOR.none;
    const ang = D.ang;
    if (!st || !isNum(st.speed_mm_s)) {
      D.needle.setAttribute('visibility', 'hidden');
      LS.setText(D.speedTxt, '—');
      LS.setText(D.permTxt, '—');
      [D.bandTarget, D.bandPerm, D.bandOver, D.hook, D.ebi].forEach((p) => p.setAttribute('d', ''));
      LS.setText(D.modeTxt, ''); LS.setText(D.statTxt, ''); clear(D.statG);
      return;
    }
    const stop = LS.safeStop(S);
    const ackPending = LS.needsAck(S);
    const v = kmh(st.speed_mm_s), vp = kmh(st.v_permitted_mm_s), vt = kmh(st.target_speed_mm_s), ve = kmh(st.v_ebi_mm_s);
    D.needle.setAttribute('visibility', 'visible');
    D.needle.style.transform = `rotate(${ang(Math.max(0, v)).toFixed(2)}deg)`;
    /* safe stop: the arc returns to grey; the needle stays red only until acknowledgement */
    const needleCol = stop ? (ackPending ? STATE_COLOR.int : '#eef3f7') : state === 'normal' ? '#eef3f7' : col;
    D.needlePath.setAttribute('fill', needleCol);
    D.hubRing.setAttribute('stroke', needleCol);
    LS.setText(D.speedTxt, LS.fint(Math.max(0, v)));

    if (isNum(vp)) {
      const bandCol = state === 'normal' || stop ? '#aab6c1' : col;
      const vtc = isNum(vt) ? Math.min(vt, vp) : 0;
      D.bandTarget.setAttribute('d', vtc > 0 ? arcPath(279, A0, ang(vtc)) : '');
      D.bandPerm.setAttribute('d', arcPath(279, ang(vtc), ang(vp)));
      D.bandPerm.setAttribute('stroke', bandCol);
      const ha = ang(vp);
      const [hx0, hy0] = polar(262, ha), [hx1, hy1] = polar(298, ha);
      D.hook.setAttribute('d', `M${hx0} ${hy0} L${hx1} ${hy1}`);
      D.hook.setAttribute('stroke', state === 'normal' || stop ? '#ffffff' : col);
      if (v > vp + 0.5) {
        D.bandOver.setAttribute('d', arcPath(279, ha, ang(v)));
        D.bandOver.setAttribute('stroke', col);
      } else D.bandOver.setAttribute('d', '');
      LS.setText(D.permTxt, LS.fint(vp));
    } else {
      [D.bandTarget, D.bandPerm, D.bandOver, D.hook].forEach((p) => p.setAttribute('d', ''));
      LS.setText(D.permTxt, '—');
    }
    if (isNum(ve) && ve <= vmax) {
      const a = ang(ve);
      const [x0, y0] = polar(287, a - 1.6), [x1, y1] = polar(287, a + 1.6), [x2, y2] = polar(272, a);
      D.ebi.setAttribute('d', `M${x0} ${y0} L${x1} ${y1} L${x2} ${y2} Z`);
    } else D.ebi.setAttribute('d', '');
    LS.setText(D.modeTxt, st.mode === 7 ? 'TR' : 'FS');
    /* status word always printed, so overspeed and intervention never differ by colour alone */
    const k = M ? M.key : '';
    const word = stop ? 'APPLIED' : ({ IND: 'IND', OVS: 'OVERSPEED', WRN: 'WARNING', INT_SB: 'INTERVENTION', INT_EB: 'INTERVENTION', TRIP: 'INTERVENTION' }[k] || '');
    const key = state + ':' + word + ':' + st.mode;
    if (D.statKey !== key) {
      D.statKey = key;
      clear(D.statG);
      if (word) LS.stateShape(D.statG, stop ? 'int' : state, stop ? (stop.sb && !stop.eb ? 5 : 6) : st.mode);
      LS.setText(D.statTxt, word);
      D.statTxt.setAttribute('fill', stop || state === 'int' ? STATE_COLOR.int : col);
    }
    LS.setText($('speedSr'), `Speed ${LS.fint(v)} km/h, permitted ${LS.fint(vp)} km/h, ${M ? M.label : ''}`);
  }

  /* ---------------- target distance ---------------- */
  function renderTarget(S) {
    const st = S.status;
    const svg = $('tdBar');
    const { w, h } = fit(svg);
    const top = 8, bot = h - 8, x = w / 2 + 4;
    const MAXD = 1000;
    const y = (d) => bot - (bot - top) * (L(Math.min(d, MAXD)) / L(MAXD));
    if (svg._resized || !svg._built) {
      clear(svg);
      el('rect', { x: x - 8, y: top, width: 16, height: bot - top, rx: 3, fill: '#141b23' }, svg);
      [0, 50, 100, 200, 500, 1000].forEach((d) => {
        const yy = y(d);
        el('line', { x1: x - 14, x2: x - 10, y1: yy, y2: yy, stroke: '#46525e', 'stroke-width': 1.5 }, svg);
        const t = el('text', { x: x - 18, y: yy + 4, 'text-anchor': 'end', 'font-size': 10.5, fill: '#8795a3' }, svg);
        t.textContent = d >= 1000 ? '1k' : d;
      });
      svg._fill = el('rect', { x: x - 8, width: 16, rx: 3 }, svg);
      svg._built = true;
    }
    const stop = LS.safeStop(S);
    LS.setText($('tdLabel'), stop ? 'Stop margin' : 'Target');
    const dmm = stop ? stop.mm : st ? st.target_dist_mm : undefined;
    const M = st && MODES[st.mode];
    const state = M ? M.state : 'none';
    if (isNum(dmm)) {
      const dm = Math.max(0, dmm / 1000);
      const yy = y(dm);
      svg._fill.setAttribute('y', yy);
      svg._fill.setAttribute('height', Math.max(0, bot - yy));
      svg._fill.setAttribute('fill', stop ? '#dfe6ec' : state === 'normal' || state === 'none' ? (dm > MAXD ? '#33465f' : '#c9d3dc') : STATE_COLOR[state]);
      LS.setText($('tdValue'), LS.fdist(dmm / 1000));
    } else {
      svg._fill.setAttribute('height', 0);
      LS.setText($('tdValue'), '—');
    }
    LS.setText($('tsValue'), st && isNum(st.target_speed_mm_s) ? LS.fint(kmh(st.target_speed_mm_s)) : '—');
  }

  /* ---------------- planning area ---------------- */
  const PLAN_MAX = 4000;
  function aspectGlyph(g, x, y, aspect, size) {
    const s = size || 1;
    const col = aspect === 'danger' ? 'var(--st-int)' : aspect === 'caution' ? 'var(--st-ind)' : 'var(--clear)';
    el('rect', { x: x - 9 * s, y: y - 15 * s, width: 18 * s, height: 30 * s, rx: 9 * s, fill: '#0a0d12', stroke: '#8795a3', 'stroke-width': 1.5 }, g);
    if (aspect === 'danger') el('rect', { x: x - 5.5 * s, y: y - 5.5 * s, width: 11 * s, height: 11 * s, rx: 1.5, fill: col }, g);
    else if (aspect === 'caution') el('path', { d: `M${x} ${y - 6.5 * s} L${x + 6.5 * s} ${y + 5 * s} L${x - 6.5 * s} ${y + 5 * s} Z`, fill: col }, g);
    else if (aspect === 'clear') el('circle', { cx: x, cy: y, r: 6 * s, fill: col }, g);
    else el('circle', { cx: x, cy: y, r: 5.5 * s, fill: 'none', stroke: '#b4c0cb', 'stroke-width': 1.6 }, g);
  }

  function renderPlanning(S) {
    const svg = $('planning');
    const { w, h } = fit(svg);
    clear(svg);
    const top = 12, bot = h - 14;
    const y = (d) => bot - (bot - top) * (L(d) / L(PLAN_MAX));
    const xL = 30, xP0 = 36, xP1 = Math.max(76, w * 0.36), xSym = xP1 + 12;
    /* grid */
    [0, 100, 200, 500, 1000, 2000, 4000].forEach((d) => {
      const yy = y(d);
      el('line', { x1: xP0, x2: w - 2, y1: yy, y2: yy, stroke: d === 0 ? '#46525e' : '#1c252f', 'stroke-width': d === 0 ? 1.5 : 1 }, svg);
      const t = el('text', { x: xL, y: yy + 4, 'text-anchor': 'end', 'font-size': 11, fill: '#8795a3', style: 'font-variant-numeric: tabular-nums' }, svg);
      t.textContent = d >= 1000 ? (d / 1000) + 'k' : d;
    });
    const st = S.status;
    const list = $('planList');
    clear(list);
    if (!st || !isNum(st.pos_mm)) return;
    const pos = st.pos_mm;
    const T = S.track;
    const eoaRel = isNum(st.eoa_mm) ? (st.eoa_mm - pos) / 1000 : null;
    const lineV = T && isNum(T.line_speed_mm_s) ? T.line_speed_mm_s : (isNum(st.v_permitted_mm_s) ? st.v_permitted_mm_s : null);

    /* static speed profile: line speed, restrictions, zero beyond the end of authority */
    if (lineV) {
      const rows = [];
      const step = 3;
      for (let yy = bot; yy >= top; yy -= step) {
        const frac = (bot - yy) / (bot - top);
        const d = LOGK * (Math.pow(10, frac * L(PLAN_MAX)) - 1);
        const at = pos + d * 1000;
        let v = lineV;
        if (T) for (const r of T.restrictions) if (at >= r.start_mm && at < r.end_mm) v = Math.min(v, r.v_mm_s);
        if (eoaRel !== null && d > eoaRel) v = 0;
        rows.push([yy, v]);
      }
      let dPath = `M${xP0} ${bot}`;
      for (const [yy, v] of rows) dPath += ` L${(xP0 + (xP1 - xP0) * (v / lineV)).toFixed(1)} ${yy.toFixed(1)}`;
      dPath += ` L${xP0} ${top} Z`;
      el('path', { d: dPath, fill: 'rgba(170,182,193,.13)', stroke: 'rgba(170,182,193,.55)', 'stroke-width': 1.2, 'stroke-linejoin': 'round' }, svg);
    }

    /* speed restrictions ahead */
    const items = [];
    if (T) for (const r of T.restrictions) {
      const d0 = (r.start_mm - pos) / 1000;
      if (d0 > 0 && d0 <= PLAN_MAX && (eoaRel === null || d0 < eoaRel)) items.push({ d: d0, kind: 'vr', v: kmh(r.v_mm_s) });
    }
    /* signals ahead */
    let eoaSig = null;
    if (T) for (const s of T.signals) {
      const d = (s.pos_mm - pos) / 1000;
      const atEoa = eoaRel !== null && Math.abs(d - eoaRel) < 60;
      if (atEoa) eoaSig = s;
      /* Onboard knowledge only: the end-of-authority signal is at danger by definition;
         others show the aspect received in a movement-authority update, if any. */
      const beyond = eoaRel !== null && d > eoaRel + 60;
      if (d >= -5 && d <= PLAN_MAX && !beyond) items.push({ d, kind: 'sig', s, aspect: atEoa ? 'danger' : (S.maAspects[s.id] || 'proceed') });
    }
    if (eoaRel !== null && eoaRel <= PLAN_MAX && !eoaSig) items.push({ d: eoaRel, kind: 'sig', s: { name: 'EoA' }, aspect: 'danger' });

    items.sort((a, b) => a.d - b.d);
    let lastY = Infinity;
    for (const it of items) {
      let yy = y(Math.max(0, it.d));
      if (lastY - yy < 30) yy = lastY - 30;     /* avoid overlaps */
      if (yy < top) break;
      lastY = yy;
      const beyond = eoaRel !== null && it.d > eoaRel + 1;
      const g = el('g', beyond ? { opacity: 0.45 } : null, svg);
      el('line', { x1: xP0, x2: xSym - 4, y1: y(Math.max(0, it.d)), y2: y(Math.max(0, it.d)), stroke: '#46525e', 'stroke-width': 1, 'stroke-dasharray': '2 3' }, g);
      if (it.kind === 'vr') {
        el('rect', { x: xSym, y: yy - 12, width: 40, height: 24, rx: 12, fill: '#0a0d12', stroke: '#dfe6ec', 'stroke-width': 2 }, g);
        const t = el('text', { x: xSym + 20, y: yy + 5, 'text-anchor': 'middle', 'font-size': 14, 'font-weight': 800, fill: '#eef3f7' }, g);
        t.textContent = LS.fint(it.v);
        const t2 = el('text', { x: xSym + 48, y: yy + 4, 'font-size': 11.5, fill: '#b4c0cb' }, g);
        t2.textContent = LS.fdist(it.d) + ' m';
        list.appendChild(LS.h('li', null, `Speed restriction ${LS.fint(it.v)} km/h in ${LS.fdist(it.d)} m`));
      } else {
        const isEoa = eoaSig && it.s === eoaSig;
        if (it.aspect === 'danger') el('circle', { cx: xSym + 10, cy: yy - 4, r: 13, fill: 'rgba(239,51,64,.28)' }, g);
        aspectGlyph(g, xSym + 10, yy, it.aspect, isEoa ? 1 : 0.85);
        const t = el('text', { x: xSym + 26, y: yy - 1, 'font-size': 12.5, 'font-weight': 700, fill: '#eef3f7' }, g);
        t.textContent = (it.s.name || ('S' + it.s.id)) + (isEoa ? ' · EoA' : '');
        const t2 = el('text', { x: xSym + 26, y: yy + 13, 'font-size': 11.5, fill: '#b4c0cb' }, g);
        t2.textContent = `${it.aspect === 'proceed' ? 'in authority' : it.aspect} · ${LS.fdist(it.d)} m`;
        list.appendChild(LS.h('li', null, `Signal ${it.s.name || it.s.id} showing ${it.aspect} in ${LS.fdist(it.d)} m${isEoa ? ', end of authority' : ''}`));
      }
    }
    /* end of authority line */
    if (eoaRel !== null && eoaRel <= PLAN_MAX && eoaRel >= 0) {
      const yy = y(eoaRel);
      el('line', { x1: xP0, x2: xP1, y1: yy, y2: yy, stroke: 'var(--st-int)', 'stroke-width': 4 }, svg);
    }
  }

  /* ---------------- supervision badge + messages ---------------- */
  let lastState = null;
  function sigLabel(sig) { return sig ? (sig.name || 'S' + sig.id) : ''; }
  function renderStatus(S) {
    const st = S.status;
    const M = st && MODES[st.mode];
    const badge = $('supBadge');
    const stop = LS.safeStop(S);
    const state = stop ? 'stopped' : M ? M.state : 'none';
    const key = state + ':' + (st ? st.mode : '');
    if (key !== lastState) {
      badge.dataset.state = state;
      LS.stateShape($('supShape'), state, st && st.mode);
      if (lastState !== null && state === 'int') { badge.classList.remove('flash'); void badge.offsetWidth; badge.classList.add('flash'); }
      lastState = key;
    }
    const sub = $('supSub');
    if (stop) {
      /* the outcome, from data: onboard estimate of the gap to the end of authority */
      const m = stop.mm / 1000;
      const sig = sigLabel(stop.signal);
      LS.setText($('supLabel'), m >= 0 ? `Stopped — ${LS.fdist(m)} m before red signal${sig ? ' ' + sig : ''}` : `Stopped ${LS.fdist(-m)} m past red signal${sig ? ' ' + sig : ''}`);
      const txt = (stop.eb ? 'Emergency' : 'Service') + ' brake applied by train protection' + (LS.needsAck(S) ? ' · acknowledge to release' : '');
      if (sub._k !== txt) { sub._k = txt; clear(sub); sub.appendChild(LS.h('span', { class: 'ebchip' }, stop.eb ? 'EB' : 'SB')); sub.appendChild(document.createTextNode(txt)); }
    } else if (M) {
      LS.setText($('supLabel'), M.label);
      let t = M.sub;
      if (state === 'int' && LS.REASONS[st.reason]) t = 'Reason: ' + LS.REASONS[st.reason];
      if (st.mode === 0 && st.brake_level === 2) t = 'Emergency brake latched — acknowledge to release';
      if (sub._k !== t) { sub._k = t; LS.setText(sub, t); }
    } else {
      LS.setText($('supLabel'), S.status ? 'Unknown mode' : 'Waiting for data');
      const t = S.status ? '' : 'No status received from the onboard computer yet';
      if (sub._k !== t) { sub._k = t; LS.setText(sub, t); }
    }
  }

  function relT(S, t) {
    if (t == null || S.t0 == null) return '';
    return LS.ftime((t - S.t0) / 1e9, 1);
  }

  let msgSig = null;
  const seenMsg = new Set();   /* only newly arrived messages animate in */
  function renderMessages(S) {
    const list = $('msgList');
    const items = S.messages.slice(0, 6);
    /* nothing to report: show the current movement authority instead of an empty box */
    let ma = '';
    const st = S.status;
    if (!items.length && st && isNum(st.eoa_mm) && isNum(st.pos_mm)) {
      const sig = LS.signalAt(S, st.eoa_mm);
      ma = `Authority to ${sig ? 'signal ' + sigLabel(sig) : 'end of authority'} · ${LS.fdist((st.eoa_mm - st.pos_mm) / 1000)} m · signal at danger`;
    }
    const sig = items.map((m) => m.id + ':' + m.text + ':' + m.detail + ':' + m.ack).join('|') + ma;
    if (sig === msgSig) return;
    msgSig = sig;
    clear(list);
    if (!items.length) {
      list.appendChild(LS.h('li', { class: 'empty' }, ma || 'No messages'));
      return;
    }
    for (const m of items) {
      const li = LS.h('li', { 'data-sev': m.sev });
      if (!seenMsg.has(m.id)) { seenMsg.add(m.id); li.classList.add('new'); }
      if (m.ack) li.classList.add('acked');
      li.appendChild(LS.icon(m.sev === 'info' ? (m.kind === 'restore' || m.kind === 'catchup' ? 'link' : 'dot') : m.sev));
      li.appendChild(LS.h('span', { class: 'mt num' }, m.oldBoot ? 'prev. boot' : (relT(S, m.t) || 'now')));
      const tx = LS.h('span', { class: 'mx' }, m.text);
      if (m.detail) tx.appendChild(LS.h('small', null, m.detail));
      li.appendChild(tx);
      list.appendChild(li);
    }
  }

  /* ---------------- advisory ---------------- */
  const ADV = [
    { k: 'power', label: 'Power', why: 'Advisor suggests applying traction' },
    { k: 'coast', label: 'Coast', why: 'Advisor suggests coasting to save energy' },
    { k: 'brake', label: 'Brake', why: 'Advisor suggests gentle braking' },
  ];
  function advIcon(g, k) {
    clear(g);
    const P = (d, a) => el('path', Object.assign({ d, fill: 'none', stroke: 'currentColor', 'stroke-width': 3, 'stroke-linecap': 'round', 'stroke-linejoin': 'round' }, a || {}), g);
    if (k === 'power') { P('M10 24l10-10 10 10'); P('M10 32l10-10 10 10', { opacity: .5 }); }
    else if (k === 'coast') { P('M6 20h24'); P('M24 13l7 7-7 7'); }
    else if (k === 'brake') { P('M10 12l10 10 10-10'); P('M10 20l10 10 10-10', { opacity: .5 }); }
    else el('circle', { cx: 20, cy: 20, r: 12, fill: 'none', stroke: 'currentColor', 'stroke-width': 2, 'stroke-dasharray': '4 4', opacity: .6 }, g);
  }
  let advK = null;
  function confBand(p) { return p >= 85 ? 3 : p >= 60 ? 2 : 1; }
  function renderAdvice(S) {
    const a = S.advice;
    const das = S.procs.das;
    const body = $('advBody');
    const st = S.status;
    const M = st && MODES[st.mode];
    let k = 'none';
    const stale = a && S.t != null && a.t != null && S.t - a.t > 3e9;
    const stub = a && a.model && /fallback|rule|stub/i.test(a.model);
    /* UI rule: while train protection intervenes or holds the brake, advice is withheld */
    const suspended = st && ((M && M.state === 'int') || st.brake_level > 0);
    let foot = '';
    if (das && das.state === 'killed') {
      LS.setText($('advAction'), 'Advisor unavailable');
      LS.setText($('advWhy'), 'Driving is unaffected — protection is separate');
    } else if (suspended) {
      k = 'suspended';
      LS.setText($('advAction'), 'Advice suspended');
      LS.setText($('advWhy'), 'Train protection intervention — advisor output withheld');
      if (a && !stale) foot = 'advisor running';
    } else if (a && ADV[a.action] && !stale) {
      k = ADV[a.action].k;
      LS.setText($('advAction'), ADV[a.action].label);
      LS.setText($('advWhy'), a.why || 'Advisory only — cannot command traction or brakes');
    } else {
      LS.setText($('advAction'), stale ? 'Advice not current' : 'No advice');
      LS.setText($('advWhy'), stale ? `Last advice ${LS.ffix((S.t - a.t) / 1e9, 1)} s ago` : 'Advisory only — cannot command traction or brakes');
    }
    if (k !== advK) { advIcon($('advIcon'), k === 'suspended' ? 'none' : k); body.dataset.action = k; advK = k; }
    const active = a && k !== 'none' && k !== 'suspended';
    const band = active && isNum(a.confidence_pct) ? confBand(a.confidence_pct) : 0;
    const bar = $('advConfBar');
    if (bar.children.length !== 3) { clear(bar); for (let i = 0; i < 3; i++) bar.appendChild(LS.h('span')); }
    for (let i = 0; i < 3; i++) bar.children[i].classList.toggle('on', i < band);
    LS.setText($('advConf'), band ? `Confidence ${['', 'low', 'medium', 'high'][band]}` : foot);
    LS.setText($('advLat'), !active ? '' : stub ? 'devsim stub advisor' : (isNum(a.inference_us) ? `inference ${LS.fint(a.inference_us)} µs` : ''));
    $('advLat').title = a && a.model ? 'Model: ' + a.model : '';
  }

  /* ---------------- master controller ---------------- */
  function buildNotches() {
    const ol = $('notchScale');
    clear(ol);
    for (const n of NOTCHES.slice().reverse()) {
      const li = LS.h('li', { 'data-v': n.v, 'data-group': n.g }, n.k);
      ol.appendChild(li);
    }
  }
  function renderNotch(S, notch, interactive) {
    const ol = $('notchScale');
    for (const li of ol.children) {
      const on = Number(li.dataset.v) === notch;
      li.classList.toggle('on', on);
      if (on) li.setAttribute('aria-current', 'true'); else li.removeAttribute('aria-current');
    }
    $('notchUp').disabled = !interactive || notch >= 4;
    $('notchDown').disabled = !interactive || notch <= -3;
    const note = $('notchNote');
    const st = S.status;
    const cut = st && st.traction_cut === 1;
    LS.setText(note, cut ? 'TRACTION CUT' : interactive ? 'keys ↑ ↓ or W S' : (notch === null ? '' : 'as recorded'));
    const cls = cut ? 'ctl-note cut' : 'ctl-note';
    if (note.className !== cls) note.className = cls;
    const n = NOTCHES.find((x) => x.v === notch);
    ol.setAttribute('aria-label', 'Controller position ' + (n ? n.k : 'unknown'));
  }

  LS.DMI = { renderDial, renderTarget, renderPlanning, renderStatus, renderMessages, renderAdvice, buildNotches, renderNotch, fit, relT, aspectGlyph, NOTCHES };
})();
