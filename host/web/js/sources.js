/* Data sources: LIVE (Server-Sent Events from the target dmi / devsim) and
   REPLAY (recorded NDJSON with a playback clock). */
(function () {
  'use strict';
  const LS = window.LS;

  /* 64-bit integers (boot nonces, seeds) exceed IEEE-754 precision: keep them as strings */
  const BIG = /("[A-Za-z_]+"\s*:\s*)(-?\d{16,})(?=\s*[,}\]])/g;
  function parse(text) { return JSON.parse(text.replace(BIG, '$1"$2"')); }
  LS.parseJson = parse;

  const NAMED = ['hello', 'run', 'track', 'status', 'cycle', 'truth', 'advice', 'driver', 'metrics', 'proc', 'event'];

  /* ---------------- LIVE ---------------- */
  function LiveSource(url, handlers) {
    this.url = url;
    this.h = handlers;
    this.es = null;
    this.retryTimer = null;
    this.opened = false;
    this.connect();
  }
  LiveSource.prototype.connect = function () {
    const self = this;
    clearTimeout(this.retryTimer);
    let es;
    try { es = new EventSource(this.url); } catch (e) { this.h.onError(e); return; }
    this.es = es;
    const deliver = (type) => (ev) => {
      let rec;
      try { rec = parse(ev.data); } catch (e) { return; }
      if (Array.isArray(rec)) { rec.forEach((r) => self.h.onRecord(r)); return; }
      if (type && rec && typeof rec === 'object' && !LS.typeOf(rec)) rec.type = type;
      self.h.onRecord(rec);
    };
    es.onmessage = deliver(null);
    NAMED.forEach((n) => es.addEventListener(n, deliver(n)));
    es.onopen = () => { self.opened = true; self.fails = 0; self.h.onOpen(); };
    es.onerror = () => {
      self.h.onDrop();
      if (es.readyState === EventSource.CLOSED) {
        /* server answered with an error status: retry ourselves */
        self.fails = (self.fails || 0) + 1;
        const delay = self.opened ? 1000 : Math.min(10000, 1000 * self.fails);
        self.retryTimer = setTimeout(() => self.connect(), delay);
      }
    };
  };
  LiveSource.prototype.close = function () { clearTimeout(this.retryTimer); if (this.es) this.es.close(); };

  /* POST driver input back to the dmi gateway (same origin). */
  function sendInput(body) {
    return fetch('input', {
      method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body), cache: 'no-store',
    }).then((r) => r.ok).catch(() => false);
  }

  /* ---------------- REPLAY ---------------- */
  function parseNdjson(text) {
    const out = [];
    let bad = 0;
    const lines = text.split(/\r?\n/);
    for (let i = 0; i < lines.length; i++) {
      let line = lines[i].trim();
      if (!line || line.startsWith('#') || line.startsWith('//')) continue;
      if (line.startsWith('data:')) line = line.slice(5).trim(); /* tolerate captured SSE */
      if (!line.startsWith('{')) continue;
      try { out.push(parse(line)); } catch (e) { bad++; }
    }
    return { records: out, bad };
  }

  function ReplaySource(records, name) {
    this.name = name;
    const pre = [], timed = [];
    records.forEach((r, i) => {
      const t = LS.typeOf(r) === 'track' ? null : LS.tOf(r);
      if (t == null) pre.push(r); else timed.push({ t, i, r });
    });
    timed.sort((a, b) => a.t - b.t || a.i - b.i);
    this.pre = pre;
    this.timed = timed;
    this.t0 = timed.length ? timed[0].t : 0;
    this.t1 = timed.length ? timed[timed.length - 1].t : 0;
    this.duration = this.t1 - this.t0;
    this.cursor = 0;
    this.pos = 0;          /* ns since t0 */
    this.speed = 1;
    this.playing = true;
    this.source = (records.find((r) => r.source) || {}).source || null;
    this.marks = timed.filter((x) => {
      const ty = LS.typeOf(x.r);
      const ev = String(x.r.event || x.r.name || '').toLowerCase();
      if (ty === 'event') return /kill|restart|denied|eperm|stop|stress|das_/.test(ev);
      if (ty === 'proc') return /kill|restart|dead/.test(String(x.r.state || ''));
      return false;
    }).map((x) => ({ p: (x.t - this.t0) / (this.duration || 1), kind: /kill|dead|stop/.test(JSON.stringify(x.r)) ? 'int' : 'info' }));
    this.interventions = [];
    let pm = null;
    for (const x of timed) {
      if (LS.typeOf(x.r) === 'status' || (x.r.cycle !== undefined && x.r.mode !== undefined)) {
        const m = typeof x.r.mode === 'string' ? LS.MODE_BY_KEY[x.r.mode.toUpperCase().replace(/^LS_MODE_/, '')] : x.r.mode;
        if (m >= 5 && !(pm >= 5)) this.interventions.push((x.t - this.t0) / (this.duration || 1));
        pm = m;
      }
    }
  }
  /* `sink(record)` routes a record to the DMI and/or bench state */
  ReplaySource.prototype.reset = function (sink) {
    this.cursor = 0;
    this.pre.forEach((r) => sink(r));
  };
  /* apply everything up to pos (ns since t0) */
  ReplaySource.prototype.advanceTo = function (sink, pos) {
    this.pos = Math.max(0, Math.min(this.duration, pos));
    const lim = this.t0 + this.pos;
    const T = this.timed;
    while (this.cursor < T.length && T[this.cursor].t <= lim) {
      sink(T[this.cursor].r);
      this.cursor++;
    }
    this.lim = lim;
  };
  ReplaySource.prototype.ended = function () { return this.pos >= this.duration; };

  LS.LiveSource = LiveSource;
  LS.ReplaySource = ReplaySource;
  LS.parseNdjson = parseNdjson;
  LS.sendInput = sendInput;
})();
