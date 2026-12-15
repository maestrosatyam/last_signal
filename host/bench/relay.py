#!/usr/bin/env python3
"""LAST SIGNAL bench relay (HOST, Python 3.8+, stdlib only).

Connects to the target exporter (TCP :9100, NDJSON), writes every line it
receives VERBATIM to OUT/raw.ndjson, and serves the bench stream to the browser
as Server-Sent Events, independent of the target dmi process - so the TEST
BENCH panel keeps updating while the dmi is killed.

  relay.py --exporter 192.168.x.y:9100 --out evidence/runs/<run>/B \
           [--dmi 192.168.x.y:8080] [--port 8081] [--bind 127.0.0.1] [--web host/web]
           [--run-id ID --condition B] [--tick-every 20] [--duration S] [--dev]

HTTP (per docs/STREAM.md, BENCH row):
  GET  /bench-events , /bench/events   SSE: track (cached), hello, then every exporter
                                       record (ticks thinned to 1 in --tick-every for the
                                       browser only; raw.ndjson keeps all of them)
  GET  /health                         relay + exporter link status (JSON)
  POST /mark   {"label": "..."}        append {"line": <next raw line index>, ...} to
                                       OUT/markers.ndjson (run.py uses this to tag
                                       approaches / faults - no clock correlation needed)
  GET  /events , POST /input           proxied to --dmi (the cab display; drops when dmi dies)
  GET  /<file>                         static files from --web
  The same handler also listens on --ui-port (default 8080 = --port - 1): open
  http://127.0.0.1:8080/ and the web UI finds the bench stream on :8081 by itself
  (host/web/js/app.js convention: bench = display port + 1).

Files written in OUT:
  raw.ndjson        exporter bytes, one record per line, unmodified (partial lines at a
                    disconnect are discarded and counted)
  markers.ndjson    run.py markers (raw line index + host UTC time, host clock only)
  relay.log.ndjson  link up/down, counts - HOST clock, never compared with t_ns
Honesty: if any record carries source "devsim" and --dev was not given, the relay
stops recording, deletes nothing, and exits with status 3 (devsim is DEV ONLY).
"""
import argparse
import json
import os
import queue
import signal
import socket
import sys
import threading
import time
from datetime import datetime, timezone
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", ".."))
EVIDENCE = os.path.join(REPO, "evidence")


def utc():
    return datetime.now(timezone.utc).isoformat(timespec="milliseconds")


def inside(path, root):
    p, r = os.path.realpath(path), os.path.realpath(root)
    return p == r or p.startswith(r + os.sep)


def hostport(s, default_port):
    if not s:
        return None
    h, _, p = s.rpartition(":")
    if not h:
        return (s, default_port)
    return (h, int(p))


class Relay:
    def __init__(self, a):
        self.a = a
        self.out = a.out
        os.makedirs(self.out, exist_ok=True)
        self.raw = open(os.path.join(self.out, "raw.ndjson"), "ab")
        self.markers = open(os.path.join(self.out, "markers.ndjson"), "a")
        self.log = open(os.path.join(self.out, "relay.log.ndjson"), "a")
        # resume line count if appending
        self.lines = 0
        with open(os.path.join(self.out, "raw.ndjson"), "rb") as f:
            for ln in f:
                if ln.strip():
                    self.lines += 1
        self.lock = threading.Lock()
        self.clients = []           # list of queue.Queue
        self.track = None           # cached track record (bytes)
        self.source = None
        self.sources = set()
        self.connected = False
        self.connects = 0
        self.partial_discarded = 0
        self.bytes = 0
        self.sse_dropped = 0
        self.tick_n = 0
        self.types = {}
        self.stop = threading.Event()
        self.refused = None
        self.last_rx = None
        self.logj({"event": "relay_start", "exporter": a.exporter, "dmi": a.dmi, "run_id": a.run_id,
                   "condition": a.condition, "dev": a.dev, "raw_lines_existing": self.lines})

    # ---- logging (host clock only) -------------------------------------------
    def logj(self, d):
        d = dict(d)
        d["host_utc"] = utc()
        d["clock"] = "host"
        self.log.write(json.dumps(d) + "\n")
        self.log.flush()
        if not self.a.quiet:
            print("relay: " + json.dumps(d), file=sys.stderr)

    # ---- SSE fan-out ---------------------------------------------------------------
    def broadcast(self, payload):
        msg = b"data: " + payload + b"\n\n"
        with self.lock:
            for q in self.clients:
                try:
                    q.put_nowait(msg)
                except queue.Full:
                    self.sse_dropped += 1

    def hello(self):
        d = {"v": 1, "type": "hello", "source": self.source, "run_id": self.a.run_id,
             "condition": self.a.condition, "note": "host bench relay (independent of the dmi process)",
             "relay": True}
        if self.source is None:
            d.pop("source")
        return json.dumps(d).encode()

    def link_event(self, state):
        d = {"v": 1, "type": "event", "kind": "bench_link", "source": self.source,
             "detail": {"state": state, "text": "exporter " + state, "note": "host relay status"}}
        return json.dumps(d).encode()

    # ---- exporter link ----------------------------------------------------------------
    def handle_line(self, line):
        s = line.strip()
        if not s:
            return
        try:
            r = json.loads(s.decode("utf-8", "replace"))
        except ValueError:
            r = None
        if isinstance(r, dict):
            src = r.get("source")
            if src:
                if src not in self.sources:
                    self.sources.add(src)
                    self.logj({"event": "source_seen", "source": src})
                self.source = self.source or src
                if str(src).lower() == "devsim" and not self.a.dev:
                    self.refused = "source=devsim on the exporter link (DEV ONLY); recording stopped"
                    self.logj({"event": "REFUSED", "reason": self.refused})
                    self.stop.set()
                    return
            typ = r.get("type")
            self.types[typ] = self.types.get(typ, 0) + 1
            if typ == "track":
                self.track = s
        else:
            typ = None
        self.raw.write(s + b"\n")
        self.lines += 1
        self.bytes += len(s) + 1
        self.last_rx = time.time()
        if typ == "tick":
            self.tick_n += 1
            if self.a.tick_every > 1 and self.tick_n % self.a.tick_every:
                return
        self.broadcast(s)

    def exporter_loop(self):
        hp = hostport(self.a.exporter, 9100)
        backoff = 0.25
        last_flush = time.time()
        while not self.stop.is_set():
            try:
                sock = socket.create_connection(hp, timeout=2.0)
            except OSError as e:
                if self.connected or self.connects == 0:
                    self.logj({"event": "exporter_unreachable", "error": str(e)})
                    self.connects = max(self.connects, 0)
                self.connected = False
                self.stop.wait(backoff)
                backoff = min(2.0, backoff * 2)
                continue
            backoff = 0.25
            self.connected = True
            self.connects += 1
            self.logj({"event": "exporter_connected", "n": self.connects, "raw_line": self.lines})
            self.broadcast(self.link_event("connected"))
            sock.settimeout(0.5)
            buf = b""
            while not self.stop.is_set():
                try:
                    chunk = sock.recv(65536)
                except socket.timeout:
                    chunk = None
                except OSError as e:
                    self.logj({"event": "exporter_error", "error": str(e)})
                    break
                if chunk == b"":
                    break
                if chunk:
                    buf += chunk
                    while b"\n" in buf:
                        line, buf = buf.split(b"\n", 1)
                        self.handle_line(line)
                        if self.stop.is_set():
                            break
                now = time.time()
                if now - last_flush > 0.2:
                    self.raw.flush()
                    last_flush = now
            try:
                sock.close()
            except OSError:
                pass
            self.raw.flush()
            if buf.strip():
                self.partial_discarded += 1
            self.connected = False
            self.logj({"event": "exporter_disconnected", "raw_line": self.lines,
                       "partial_discarded_total": self.partial_discarded})
            self.broadcast(self.link_event("disconnected - reconnecting"))

    def mark(self, d):
        with self.lock:
            self.raw.flush()
            m = {"line": self.lines, "label": str(d.get("label", "mark")), "host_utc": utc(), "clock": "host"}
            for k, v in d.items():
                if k not in m:
                    m[k] = v
            self.markers.write(json.dumps(m) + "\n")
            self.markers.flush()
        return m

    def health(self):
        return {"ok": True, "role": "bench relay", "exporter": self.a.exporter, "exporter_connected": self.connected,
                "connects": self.connects, "raw_lines": self.lines, "bytes": self.bytes, "source": self.source,
                "sources": sorted(self.sources), "types": self.types, "sse_clients": len(self.clients),
                "sse_dropped": self.sse_dropped, "partial_discarded": self.partial_discarded,
                "last_rx_age_s": (time.time() - self.last_rx) if self.last_rx else None,
                "run_id": self.a.run_id, "condition": self.a.condition, "out": self.out,
                "refused": self.refused}

    def fetch_track_from_dmi(self):
        """Best effort: the dmi sends `track` first on every /events connection."""
        hp = hostport(self.a.dmi, 8080)
        while not self.stop.is_set() and self.track is None:
            try:
                s = socket.create_connection(hp, timeout=2.0)
                s.sendall(b"GET /events HTTP/1.1\r\nHost: dmi\r\nAccept: text/event-stream\r\n\r\n")
                s.settimeout(3.0)
                buf = b""
                t_end = time.time() + 5
                while time.time() < t_end and self.track is None:
                    c = s.recv(65536)
                    if not c:
                        break
                    buf += c
                    for ln in buf.split(b"\n"):
                        if ln.startswith(b"data:") and b'"track"' in ln:
                            self.track = ln[5:].strip()
                            self.logj({"event": "track_from_dmi"})
                            break
                s.close()
            except OSError:
                pass
            self.stop.wait(2.0)

    def close(self):
        self.stop.set()
        try:
            self.raw.flush()
            self.raw.close()
        except Exception:
            pass
        self.logj({"event": "relay_stop", "raw_lines": self.lines, "bytes": self.bytes, "types": self.types,
                   "sources": sorted(self.sources), "connects": self.connects,
                   "partial_discarded": self.partial_discarded, "sse_dropped": self.sse_dropped,
                   "refused": self.refused})
        self.markers.close()
        self.log.close()


def make_handler(relay):
    web_root = os.path.realpath(relay.a.web) if relay.a.web else None

    class H(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, fmt, *args):
            if relay.a.verbose:
                sys.stderr.write("http: " + fmt % args + "\n")

        def _json(self, code, obj):
            b = json.dumps(obj).encode()
            self.send_response(code)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(b)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(b)

        def do_GET(self):
            path = self.path.split("?", 1)[0]
            if path in ("/bench-events", "/bench/events"):
                return self.sse()
            if path == "/health":
                return self._json(200, relay.health())
            if path == "/events":
                return self.proxy_stream()
            return self.static(path)

        def do_POST(self):
            path = self.path.split("?", 1)[0]
            n = int(self.headers.get("Content-Length") or 0)
            body = self.rfile.read(n) if n > 0 else b""
            if path == "/mark":
                try:
                    d = json.loads(body.decode() or "{}")
                    if not isinstance(d, dict):
                        raise ValueError
                except ValueError:
                    return self._json(400, {"ok": False, "error": "JSON object expected"})
                return self._json(200, {"ok": True, "marker": relay.mark(d)})
            if path == "/input":
                return self.proxy_post(path, body)
            self._json(404, {"ok": False})

        def sse(self):
            q = queue.Queue(maxsize=relay.a.sse_queue)
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Connection", "keep-alive")
            self.send_header("Access-Control-Allow-Origin", "*")
            self.end_headers()
            try:
                self.wfile.write(b"retry: 1000\n\n")
                if relay.track:
                    self.wfile.write(b"data: " + relay.track + b"\n\n")
                self.wfile.write(b"data: " + relay.hello() + b"\n\n")
                self.wfile.flush()
            except OSError:
                return
            with relay.lock:
                relay.clients.append(q)
            try:
                while not relay.stop.is_set():
                    try:
                        msg = q.get(timeout=1.0)
                    except queue.Empty:
                        msg = b": ping\n\n"
                    self.wfile.write(msg)
                    # drain what is queued in one write burst
                    try:
                        while True:
                            self.wfile.write(q.get_nowait())
                    except queue.Empty:
                        pass
                    self.wfile.flush()
            except OSError:
                pass
            finally:
                with relay.lock:
                    if q in relay.clients:
                        relay.clients.remove(q)

        def proxy_stream(self):
            if not relay.a.dmi:
                return self._json(503, {"ok": False, "error": "no --dmi configured"})
            try:
                up = socket.create_connection(hostport(relay.a.dmi, 8080), timeout=2.0)
            except OSError as e:
                return self._json(502, {"ok": False, "error": "dmi unreachable: %s" % e})
            try:
                up.sendall(("GET %s HTTP/1.1\r\nHost: dmi\r\nAccept: text/event-stream\r\n"
                            "Connection: close\r\n\r\n" % self.path).encode())
                up.settimeout(None)
                self.close_connection = True
                while not relay.stop.is_set():
                    c = up.recv(65536)
                    if not c:
                        break
                    self.connection.sendall(c)
            except OSError:
                pass
            finally:
                up.close()

        def proxy_post(self, path, body):
            if not relay.a.dmi:
                return self._json(503, {"ok": False, "error": "no --dmi configured"})
            import http.client
            h, p = hostport(relay.a.dmi, 8080)
            try:
                c = http.client.HTTPConnection(h, p, timeout=2.0)
                c.request("POST", path, body=body, headers={"Content-Type": "application/json"})
                r = c.getresponse()
                data = r.read()
                self.send_response(r.status)
                self.send_header("Content-Type", r.getheader("Content-Type", "application/json"))
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)
            except OSError as e:
                self._json(502, {"ok": False, "error": "dmi unreachable: %s" % e})

        def static(self, path):
            if not web_root:
                return self._json(404, {"ok": False})
            if path.endswith("/"):
                path += "index.html"
            full = os.path.realpath(os.path.join(web_root, path.lstrip("/")))
            if not inside(full, web_root) or not os.path.isfile(full):
                return self._json(404, {"ok": False, "error": "not found"})
            ext = os.path.splitext(full)[1].lower()
            ctype = {".html": "text/html; charset=utf-8", ".js": "text/javascript", ".css": "text/css",
                     ".json": "application/json", ".svg": "image/svg+xml", ".png": "image/png",
                     ".ndjson": "application/x-ndjson", ".woff2": "font/woff2"}.get(ext, "application/octet-stream")
            with open(full, "rb") as f:
                b = f.read()
            self.send_response(200)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(b)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(b)

    return H


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exporter", required=True, help="HOST:PORT of the target exporter (NDJSON over TCP)")
    ap.add_argument("--out", required=True, help="directory for raw.ndjson, markers.ndjson, relay.log.ndjson")
    ap.add_argument("--dmi", help="HOST:PORT of the target dmi, for /events and /input proxying + track")
    ap.add_argument("--port", type=int, default=8081, help="bench SSE port (STREAM.md: 8081)")
    ap.add_argument("--ui-port", type=int, default=-1,
                    help="second listener for the page + proxied display stream; the web UI looks for the bench "
                         "stream on ui-port + 1, so open http://127.0.0.1:<ui-port>/ (default: --port - 1; 0 = off)")
    ap.add_argument("--bind", default="127.0.0.1")
    ap.add_argument("--web", default=os.path.join(REPO, "host", "web"))
    ap.add_argument("--run-id")
    ap.add_argument("--condition")
    ap.add_argument("--tick-every", type=int, default=20, help="browser thinning of tick records (raw keeps all)")
    ap.add_argument("--sse-queue", type=int, default=4000)
    ap.add_argument("--duration", type=float, default=0, help="exit after S seconds (0 = until SIGTERM)")
    ap.add_argument("--dev", action="store_true", help="accept devsim streams (DEV ONLY; --out outside evidence/)")
    ap.add_argument("--quiet", action="store_true")
    ap.add_argument("--verbose", action="store_true")
    a = ap.parse_args(argv)
    if a.dev and inside(a.out, EVIDENCE):
        print("relay: refusing --dev output under %s" % EVIDENCE, file=sys.stderr)
        return 3
    relay = Relay(a)
    srv = ThreadingHTTPServer((a.bind, a.port), make_handler(relay))
    srv.daemon_threads = True
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    ui_port = a.port - 1 if a.ui_port < 0 else a.ui_port
    ui = None
    if ui_port > 0:
        try:
            ui = ThreadingHTTPServer((a.bind, ui_port), make_handler(relay))
            ui.daemon_threads = True
            threading.Thread(target=ui.serve_forever, daemon=True).start()
            relay.logj({"event": "ui_listening", "url": "http://%s:%d/" % (a.bind, ui_port),
                        "note": "page + /events,/input proxied to --dmi; bench stream on :%d" % a.port})
        except OSError as e:
            relay.logj({"event": "ui_port_unavailable", "port": ui_port, "error": str(e)})
    threading.Thread(target=relay.exporter_loop, daemon=True).start()
    if a.dmi:
        threading.Thread(target=relay.fetch_track_from_dmi, daemon=True).start()
    relay.logj({"event": "listening", "url": "http://%s:%d/" % (a.bind, srv.server_address[1]),
                "sse": "/bench-events"})

    def on_sig(*_):
        relay.stop.set()
    signal.signal(signal.SIGTERM, on_sig)
    signal.signal(signal.SIGINT, on_sig)
    t_end = time.time() + a.duration if a.duration > 0 else None
    while not relay.stop.is_set():
        relay.stop.wait(0.5)
        if t_end and time.time() >= t_end:
            relay.stop.set()
    srv.shutdown()
    if ui:
        ui.shutdown()
    relay.close()
    if relay.refused:
        print("relay: REFUSED - " + relay.refused, file=sys.stderr)
        return 3
    return 0


if __name__ == "__main__":
    sys.exit(main())
