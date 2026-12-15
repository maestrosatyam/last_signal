/* Formatting, units and small SVG helpers. Classic script (works from file://). */
(function () {
  'use strict';
  const LS = (window.LS = window.LS || {});

  const SVGNS = 'http://www.w3.org/2000/svg';

  function el(tag, attrs, parent) {
    const n = document.createElementNS(SVGNS, tag);
    if (attrs) for (const k in attrs) {
      const v = attrs[k];
      /* CSS custom properties are not honoured in SVG presentation attributes */
      if (typeof v === 'string' && v.indexOf('var(') >= 0) n.style.setProperty(k, v);
      else n.setAttribute(k, v);
    }
    if (parent) parent.appendChild(n);
    return n;
  }
  function h(tag, attrs, text) {
    const n = document.createElement(tag);
    if (attrs) for (const k in attrs) {
      if (k === 'class') n.className = attrs[k];
      else n.setAttribute(k, attrs[k]);
    }
    if (text != null) n.textContent = text;
    return n;
  }
  function clear(n) { while (n.firstChild) n.removeChild(n.firstChild); }
  /* write text only when it changed: unchanged writes still invalidate layout */
  function setText(n, v) { const t = v == null ? '' : String(v); if (n.textContent !== t) n.textContent = t; }

  const isNum = (v) => typeof v === 'number' && isFinite(v);
  const kmh = (mm_s) => (isNum(mm_s) ? mm_s * 0.0036 : null);
  const m = (mm) => (isNum(mm) ? mm / 1000 : null);

  /* thin non-breaking space thousands separator, as used on cab displays */
  function group(n) {
    const s = String(Math.abs(n));
    const out = s.replace(/\B(?=(\d{3})+(?!\d))/g, ' ');
    return (n < 0 ? '−' : '') + out;
  }
  function fint(v) { return isNum(v) ? group(Math.round(v)) : '—'; }
  function ffix(v, d) {
    if (!isNum(v)) return '—';
    const neg = v < 0;
    const s = Math.abs(v).toFixed(d);
    const [i, f] = s.split('.');
    return (neg ? '−' : '') + group(Number(i)) + (f ? '.' + f : '');
  }
  /* distance in metres: integers above 10 m, one decimal below */
  function fdist(mtr) {
    if (!isNum(mtr)) return '—';
    return Math.abs(mtr) >= 10 ? fint(mtr) : ffix(mtr, 1);
  }
  /* run-relative time "1:02.35" */
  function ftime(sec, dp) {
    if (!isNum(sec)) return '—';
    const neg = sec < 0; sec = Math.abs(sec);
    const mm = Math.floor(sec / 60);
    const ss = sec - mm * 60;
    const d = dp == null ? 2 : dp;
    const sStr = ss.toFixed(d).padStart(d ? 3 + d : 2, '0');
    return (neg ? '−' : '') + mm + ':' + sStr;
  }
  function hex(v) {
    if (v == null) return '—';
    if (typeof v === 'string') {
      if (/^\d+$/.test(v) && typeof BigInt === 'function') return '0x' + BigInt(v).toString(16).padStart(16, '0');
      return v;
    }
    if (typeof v === 'number') return '0x' + v.toString(16).padStart(8, '0');
    return String(v);
  }
  function esc(s) {
    return String(s).replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
  }

  /* Supervision state table. Every state carries a shape and words, never colour alone. */
  const MODES = {
    0: { key: 'STANDSTILL', state: 'normal', label: 'Standstill', sub: 'Train stopped · supervised' },
    1: { key: 'FS', state: 'normal', label: 'Full supervision', sub: 'Within permitted speed' },
    2: { key: 'IND', state: 'ind', label: 'Indication', sub: 'Braking curve ahead — prepare to slow' },
    3: { key: 'OVS', state: 'ovs', label: 'Overspeed', sub: 'Above permitted speed — reduce speed' },
    4: { key: 'WRN', state: 'wrn', label: 'Warning', sub: 'Brake now to avoid intervention' },
    5: { key: 'INT_SB', state: 'int', label: 'Service brake', sub: 'Intervention by train protection' },
    6: { key: 'INT_EB', state: 'int', label: 'Emergency brake', sub: 'Intervention by train protection' },
    7: { key: 'TRIP', state: 'int', label: 'Trip', sub: 'End of authority passed — emergency brake' },
  };
  const MODE_BY_KEY = {};
  for (const k in MODES) MODE_BY_KEY[MODES[k].key] = Number(k);

  const REASONS = {
    0: null,
    1: 'speed above service-brake curve',
    2: 'speed above emergency-brake curve',
    3: 'end of authority passed',
    4: 'vital watchdog: supervision heartbeat missed',
    5: 'odometry fault',
  };
  const REASON_BY_KEY = { NONE: 0, SBI: 1, EBI: 2, EOA_PASSED: 3, WATCHDOG: 4, ODO_FAULT: 5 };

  /* literal values: these are also written into SVG attributes */
  const STATE_COLOR = {
    normal: '#dfe6ec', ind: '#f6d04d', ovs: '#ff9d42', wrn: '#ff9d42', int: '#ef3340', none: '#93a4b8'
  };

  /* Shapes drawn into a 48x48 box. normal=circle, ind=triangle, ovs=diamond, wrn=filled diamond, int=octagon */
  function stateShape(g, state, mode) {
    clear(g);
    const c = STATE_COLOR[state] || STATE_COLOR.none;
    const ink = state === 'int' ? 'var(--st-ink)' : c;
    if (state === 'normal') {
      el('circle', { cx: 24, cy: 24, r: 19, fill: 'none', stroke: c, 'stroke-width': 3 }, g);
      el('path', { d: 'M15 24.5l6 6 12-13', fill: 'none', stroke: c, 'stroke-width': 3.2, 'stroke-linecap': 'round', 'stroke-linejoin': 'round' }, g);
    } else if (state === 'ind') {
      el('path', { d: 'M24 5 L44 41 H4 Z', fill: 'none', stroke: c, 'stroke-width': 3, 'stroke-linejoin': 'round' }, g);
      el('path', { d: 'M24 18v11', stroke: c, 'stroke-width': 3.4, 'stroke-linecap': 'round' }, g);
      el('circle', { cx: 24, cy: 35, r: 2.2, fill: c }, g);
    } else if (state === 'ovs' || state === 'wrn') {
      el('path', { d: 'M24 3 L45 24 L24 45 L3 24 Z', fill: state === 'wrn' ? c : 'none', stroke: c, 'stroke-width': 3, 'stroke-linejoin': 'round' }, g);
      const ic = state === 'wrn' ? 'var(--st-ink)' : c;
      el('path', { d: 'M24 14v13', stroke: ic, 'stroke-width': 3.6, 'stroke-linecap': 'round' }, g);
      el('circle', { cx: 24, cy: 33.5, r: 2.4, fill: ic }, g);
    } else if (state === 'int') {
      el('path', { d: 'M16 3 H32 L45 16 V32 L32 45 H16 L3 32 V16 Z', fill: c, stroke: '#ffffff', 'stroke-width': 2.5, 'stroke-linejoin': 'round' }, g);
      const t = el('text', { x: 24, y: 30, 'text-anchor': 'middle', 'font-size': mode === 7 ? 20 : 15, 'font-weight': 900, fill: '#ffffff', 'font-family': 'system-ui, sans-serif', 'letter-spacing': '.5' }, g);
      t.textContent = mode === 5 ? 'SB' : mode === 7 ? '✕' : 'EB';
      void ink;
    } else if (state === 'stopped') {
      /* a lit red signal head with the train held short of it */
      el('rect', { x: 25, y: 2, width: 18, height: 32, rx: 9, fill: '#061528', stroke: '#eef3f7', 'stroke-width': 2.5 }, g);
      el('rect', { x: 28.5, y: 7.5, width: 11, height: 11, rx: 1.5, fill: STATE_COLOR.int }, g);
      el('path', { d: 'M34 34v12', stroke: '#eef3f7', 'stroke-width': 2.5 }, g);
      el('path', { d: 'M3 40h17M20 34v12M3 34v12', stroke: '#eef3f7', 'stroke-width': 2.5, 'stroke-linecap': 'round' }, g);
    } else {
      el('circle', { cx: 24, cy: 24, r: 19, fill: 'none', stroke: c, 'stroke-width': 2.5, 'stroke-dasharray': '5 5' }, g);
    }
  }

  /* Small inline icons for message and event rows (16..20px). */
  function icon(kind) {
    const s = el('svg', { viewBox: '0 0 20 20', 'aria-hidden': 'true' });
    const S = (d, a) => el('path', Object.assign({ d, fill: 'none', 'stroke-width': 2, 'stroke-linecap': 'round', 'stroke-linejoin': 'round' }, a), s);
    switch (kind) {
      case 'int': el('path', { d: 'M7 1.5h6l5.5 5.5v6L13 18.5H7L1.5 13V7z', fill: 'var(--st-int)' }, s);
        el('path', { d: 'M6 10h8', stroke: 'var(--st-ink)', 'stroke-width': 2.4, 'stroke-linecap': 'round' }, s); break;
      case 'wrn': el('path', { d: 'M10 1.5 18.5 10 10 18.5 1.5 10z', fill: 'none', stroke: 'var(--st-ovs)', 'stroke-width': 2 }, s);
        S('M10 6v5', { stroke: 'var(--st-ovs)' }); el('circle', { cx: 10, cy: 14, r: 1.2, fill: 'var(--st-ovs)' }, s); break;
      case 'ind': el('path', { d: 'M10 2 18.5 17.5h-17z', fill: 'none', stroke: 'var(--st-ind)', 'stroke-width': 2, 'stroke-linejoin': 'round' }, s);
        S('M10 8v4', { stroke: 'var(--st-ind)' }); break;
      case 'ok': S('M4 10.5l4 4 8-9', { stroke: 'var(--clear)' }); break;
      case 'deny': el('circle', { cx: 10, cy: 10, r: 8, fill: 'none', stroke: 'var(--adv)', 'stroke-width': 2 }, s);
        S('M4.5 15.5l11-11', { stroke: 'var(--adv)' }); break;
      case 'kill': S('M5 5l10 10M15 5 5 15', { stroke: 'var(--st-int)', 'stroke-width': 2.4 }); break;
      case 'killnv': S('M5 5l10 10M15 5 5 15', { stroke: 'var(--ink-2)', 'stroke-width': 2 }); break;
      case 'safe': el('rect', { x: 9, y: 1, width: 9, height: 15, rx: 4.5, fill: 'none', stroke: 'var(--ink)', 'stroke-width': 1.6 }, s);
        el('rect', { x: 11, y: 3.5, width: 5, height: 5, rx: 1, fill: 'var(--st-int)' }, s); S('M1 17h6M1 13v6M7 13v6', { stroke: 'var(--ink)', 'stroke-width': 1.6 }); break;
      case 'restart': S('M15.5 7A6 6 0 1 0 16 12', { stroke: 'var(--st-ind)' }); S('M16 3v4.5h-4.5', { stroke: 'var(--st-ind)' }); break;
      case 'link': S('M3 10h4M13 10h4', { stroke: 'var(--ink-2)' }); el('circle', { cx: 10, cy: 10, r: 2, fill: 'var(--ink-2)' }, s); break;
      case 'stop': el('rect', { x: 3, y: 3, width: 14, height: 14, rx: 2, fill: 'none', stroke: 'var(--ink)', 'stroke-width': 2 }, s);
        S('M7 10h6', { stroke: 'var(--ink)' }); break;
      case 'signal': el('rect', { x: 6, y: 1.5, width: 8, height: 17, rx: 4, fill: 'none', stroke: 'var(--ink-2)', 'stroke-width': 1.8 }, s);
        el('circle', { cx: 10, cy: 6.5, r: 2, fill: 'var(--ink-2)' }, s); break;
      case 'load': S('M2 15l4-6 3 3 4-7 5 10', { stroke: 'var(--ink-2)' }); break;
      default: el('circle', { cx: 10, cy: 10, r: 3, fill: 'var(--ink-3)' }, s);
    }
    return s;
  }

  Object.assign(LS, { setText, el, h, clear, isNum, kmh, m, fint, ffix, fdist, ftime, hex, esc, MODES, MODE_BY_KEY, REASONS, REASON_BY_KEY, STATE_COLOR, stateShape, icon });
})();
