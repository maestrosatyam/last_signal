#!/usr/bin/env python3
"""Film-capture shim: let a browser that is already open attach to the bench relay only once the relay
can send the track description.

host/bench/relay.py caches the dmi's `track` record and sends it to a bench client *only when that client
connects*. The film recorder must be rolling before lsrun starts, so its bench client connects before the
relay has the track, and the bench panel then shows "Track description not received" for the whole run
(seen in take film-20261215T0816ZB2). This shim accepts the browser's SSE request at once, keeps it open
(SSE comments only), and opens the upstream /bench-events connection when a probe shows the relay has the
track; from then on it forwards the relay's bytes verbatim. Nothing is generated, reordered or edited.
Condition A has no dmi, so the relay never has a track: --inject-track sends the static track description
(the record the dmi would send, built from LSP_TRACK_DEFAULT == target/plant/tracks/approach.txt, with its
source field saying so) once, first. It is static configuration, not run data.

  python3 film/tools/bench_late_join.py --listen 8082 --relay http://127.0.0.1:8081/bench-events
"""
import argparse, http.server, socketserver, threading, time, urllib.request

A = None

def has_track():
    try:
        with urllib.request.urlopen(A.relay, timeout=2) as r:
            for _ in range(6):
                ln = r.readline()
                if ln.startswith(b"data:"):
                    return b'"track"' in ln
    except Exception:
        return False
    return False

class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream"); self.send_header("Cache-Control", "no-store")
        self.send_header("Access-Control-Allow-Origin", "*"); self.end_headers()
        try:
            if A.inject_track:   # condition A has no dmi, so the relay never gets a track record
                self.wfile.write(b"data: " + open(A.inject_track, "rb").read().strip() + b"\n\n"); self.wfile.flush()
            while not A.inject_track and not has_track():
                self.wfile.write(b": waiting for relay track\n\n"); self.wfile.flush(); time.sleep(0.25)
            with urllib.request.urlopen(A.relay, timeout=10) as r:
                while True:
                    ln = r.readline()
                    if not ln:
                        break
                    self.wfile.write(ln)
                    if ln == b"\n":
                        self.wfile.flush()
        except Exception:
            pass

class S(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True

if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--listen", type=int, default=8082)
    ap.add_argument("--relay", default="http://127.0.0.1:8081/bench-events")
    ap.add_argument("--inject-track", help="condition A only: send this static track record (JSON line) first; labelled film-shim")
    A = ap.parse_args()
    S(("127.0.0.1", A.listen), H).serve_forever()
