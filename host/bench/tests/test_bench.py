"""Self-tests for host/bench (stdlib unittest; Python 3.8+).

  python3 -m unittest discover -s host/bench/tests -v

Fixtures are synthesised in temp dirs with source "unit-test" and are never
written into evidence/. They exercise parsers and arithmetic only.
"""
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
import unittest
import urllib.request
import xml.etree.ElementTree as ET

HERE = os.path.dirname(os.path.abspath(__file__))
BENCH = os.path.dirname(HERE)
REPO = os.path.abspath(os.path.join(BENCH, "..", ".."))
sys.path.insert(0, BENCH)
import charts  # noqa: E402
import lsstream as L  # noqa: E402
import stats  # noqa: E402

PROTO = os.path.join(REPO, "target", "common", "ls_proto.h")


def trace(kind, kind_id, src, seq, t, a, b, rsvd=0, source="unit-test"):
    return {"v": 1, "type": "trace", "source": source, "t_ns": t, "ring": kind, "kind": kind, "kind_id": kind_id,
            "src": src, "seq": seq, "a": a, "b": b, "rsvd": rsvd}


def write_ndjson(path, recs):
    with open(path, "w") as f:
        for r in recs:
            f.write(json.dumps(r) + "\n")


def approach(t0, cyc0=0, n_cycles=40, late_fn=lambda i: 1000, err_mm=0, stop_at=None, eoa=4300000,
             source="unit-test", extra=None):
    """Truth every 10 ms moving 1 mm/ms from 4000000 mm; cycles every 50 ms; optional stop."""
    recs = []
    pos = 4000000
    v = 1000000  # mm/s
    n_truth = n_cycles * 5 + 10
    for k in range(n_truth):
        t = t0 + k * 10000000
        if stop_at is not None and k >= stop_at:
            v = 0
        recs.append(trace("truth", 3, 6, k * 10, t, [pos, k, 0], [v, 0, 0, 2 << 8], eoa, source))
        pos += v // 100
    p = 4000000
    for i in range(n_cycles):
        t = t0 + i * 50000000
        k = i * 5
        true_pos = 4000000 + min(k, stop_at if stop_at is not None else k) * 10000
        recs.append(trace("cycle", 1, 1, cyc0 + i, t, [late_fn(i), true_pos + err_mm, t + 100000],
                          [33000, 1 if i < 30 else 6, 2 | (2 << 8), 500], 0, source))
        del p
        p = None
    for i in range(1, 21):
        t = t0 + i * 3000000
        adv = 3 if i == 10 else 1
        recs.append(trace("tick", 2, 3, i if i < 10 else i + 2, t + 20000, [t, i * 250, i], [33000, adv, 0, 0], 0, source))
    for r in extra or []:
        recs.append(r)
    recs.sort(key=lambda r: r["t_ns"])
    return recs


class TestProtoMirror(unittest.TestCase):
    """lsstream constants must match target/common/ls_proto.h."""

    def setUp(self):
        with open(PROTO) as f:
            self.h = f.read()

    def test_cycle_ns(self):
        m = re.search(r"#define LS_CYCLE_NS\s+(\d+)ull", self.h)
        self.assertEqual(int(m.group(1)), L.LS_CYCLE_NS)

    def test_sources(self):
        m = re.search(r"enum \{ LS_SRC_ENFORCER = 1, (.*?)\};", self.h, re.S)
        pairs = dict((int(v), k.strip()) for k, v in re.findall(r"LS_SRC_(\w+) = (\d+)", "LS_SRC_ENFORCER = 1, " + m.group(1)))
        for num, name in pairs.items():
            self.assertEqual(L.SRC_NAMES[num], name.lower())

    def test_events_and_modes(self):
        for name, num in re.findall(r"LS_EV_(\w+)\s*=\s*(\d+)", self.h):
            self.assertEqual(L.VITAL_EV[int(num)], name.lower())
        m = re.search(r"LS_MODE_STANDSTILL = 0, (.*?)\n.*?\} ls_mode_t", self.h, re.S)
        modes = ["STANDSTILL"] + re.findall(r"LS_MODE_(\w+)", m.group(0))[1:]
        self.assertEqual(modes, L.MODE_NAMES)


class TestNormalise(unittest.TestCase):
    def test_trace_cycle(self):
        r = L.normalise(trace("cycle", 1, 2, 7, 100, [1500, 3100250, 200], [33000, 6, 2 | (3 << 8) | (1 << 16), -1], 4))
        self.assertEqual((r["kind"], r["cycle"], r["lateness_ns"], r["pos_est_mm"]), ("cycle", 7, 1500, 3100250))
        self.assertEqual((r["mode"], r["brake_level"], r["reason"], r["traction_cut"], r["missed_cycles"]), (6, 2, 3, 1, 4))

    def test_trace_truth_and_tick(self):
        t = L.normalise(trace("truth", 3, 6, 10, 5, [4000, 16, 9], [100, 0, 0, 3 | (2 << 8) | (1 << 16)], 4300000))
        self.assertEqual((t["pos_true_mm"], t["brake_applied"], t["traction_cut"], t["eoa_mm"], t["notch"]),
                         (4000, 2, 1, 4300000, 3))
        k = L.normalise(trace("tick", 2, 3, 5, 1000, [400, 1250, 5], [1, 2, 7, 0]))
        self.assertEqual((k["t_emit_ns"], k["t_capture_ns"], k["advance"], k["tick_gaps"]), (400, 1000, 2, 7))

    def test_platform_events(self):
        d = L.normalise(trace("event", 4, 10, 1, 9, [1, 77, 1], [0, 0, 0, 0]))
        self.assertEqual((d["event"], d["errno"]), ("denied", 1))
        nd = L.normalise(trace("event", 4, 10, 1, 9, [1, 77, 0], [0, 0, 0, 0]))
        self.assertEqual(nd["event"], "not_denied")
        k = L.normalise(trace("event", 4, 11, 1, 9, [2, 77, 9], [1, 0, 0, 0]))
        self.assertEqual(k["event"], "kill")
        b = L.normalise(trace("event", 4, 4, 1, 9, [3, 2, 1], [1, 0, 0, 0]))
        self.assertEqual((b["event"], b["errno"], b["who"]), ("brake_cmd", 1, "brake"))

    def test_decoded_forms(self):
        c = L.normalise({"type": "cycle", "source": "x", "t_ns": 5, "cycle": 3, "lateness_ns": 9, "pos_est_mm": 1,
                         "missed_cycles": 0, "odo_age_us": -1})
        self.assertEqual((c["kind"], c["cycle"], c["lateness_ns"]), ("cycle", 3, 9))
        k = L.normalise({"type": "tick", "t_ns": 50, "seq": 2, "t_emit_ns": 0, "latency_ns": -1, "received": 2,
                         "advance": 1})
        self.assertNotIn("latency_ns_reported", k)
        self.assertEqual(k["ticks_received"], 2)
        e = L.normalise({"type": "event", "kind": "brake_cmd", "t_ns": 1,
                         "detail": {"ring": "ev_brake", "code": 3, "src": 4, "seq": 1, "a1": 2, "a2": 13, "b": [0, 0, 0, 0]}})
        self.assertEqual((e["errno"], e["who"]), (13, "brake"))
        s = L.normalise({"type": "event", "kind": "stopped", "detail": {"margin_mm": -1200, "eoa_mm": 5}})
        self.assertEqual(s["margin_mm"], -1200)

    def test_big_ints_and_sse(self):
        r = L.parse_line('data: {"type":"status","boot_nonce":11400714819323198486}')
        self.assertEqual(r["boot_nonce"], 11400714819323198486)
        self.assertIsNone(L.parse_line(": ping"))
        self.assertIsNone(L.parse_line("{broken"))


class TestStats(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="lsbench-test-")

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def test_pctl_nearest_rank(self):
        v = list(range(1, 101))
        self.assertEqual(stats.pctl(v, 0.5), 50)
        self.assertEqual(stats.pctl(v, 0.99), 99)
        self.assertEqual(stats.pctl(v, 1.0), 100)
        self.assertEqual(stats.pctl([7], 0.99), 7)
        self.assertIsNone(stats.pctl([], 0.5))

    def build_run(self, src="unit-test"):
        d = os.path.join(self.tmp, "run")
        for c in "ABC":
            os.makedirs(os.path.join(d, c))
        evA = [trace("event", 4, 10, 1, 10 ** 9 + 7, [1, 77, 1], [0, 0, 0, 0], source=src),
               trace("event", 4, 10, 2, 10 ** 9 + 8, [1, 77, 0], [0, 0, 0, 0], source=src),
               {"v": 1, "type": "event", "source": src, "t_ns": 10 ** 9 + 9, "kind": "denied", "synthetic": True,
                "detail": {"errno": 1}},
               {"v": 1, "type": "metrics", "source": src, "t_ns": 10 ** 9 + 10, "ring_drops": 3}]
        # A: two approaches split by a producer restart; late cycles, overrun
        a1 = approach(10 ** 9, late_fn=lambda i: 60000000 if i == 5 else 2000, err_mm=300, eoa=4300000, source=src,
                      extra=evA)
        a2 = approach(10 ** 12, late_fn=lambda i: 3000, err_mm=-500, stop_at=150, eoa=4005000, source=src)
        write_ndjson(os.path.join(d, "A", "raw.ndjson"), a1 + a2)
        # B: marker-segmented; better lateness, but larger position error than A in one metric
        b1 = approach(10 ** 9, late_fn=lambda i: 1000, err_mm=900, stop_at=100, eoa=4100000, source=src)
        b2 = approach(5 * 10 ** 9, cyc0=0, late_fn=lambda i: 1000, err_mm=0, stop_at=100, eoa=4100000, source=src)
        write_ndjson(os.path.join(d, "B", "raw.ndjson"), b1 + b2)
        with open(os.path.join(d, "B", "markers.ndjson"), "w") as f:
            f.write(json.dumps({"line": 0, "label": "approach_start"}) + "\n")
            f.write(json.dumps({"line": 40, "label": "dmi_kill"}) + "\n")
            f.write(json.dumps({"line": len(b1), "label": "approach_start"}) + "\n")
        write_ndjson(os.path.join(d, "C", "raw.ndjson"), approach(10 ** 9, source=src))
        return d

    def test_end_to_end(self):
        d = self.build_run()
        res, segs = stats.build(stats.discover(d), d, {"run_id": "unit", "seed": 5, "load": "none"})
        A, B, C = (res["conditions"][c] for c in "ABC")
        self.assertEqual((A["approaches"], B["approaches"], C["approaches"]), (2, 2, 1))
        self.assertEqual(B["segmentation"], "relay markers")
        self.assertEqual(A["n_cycles"], 80)
        self.assertEqual(A["late_ge_period"], 1)
        self.assertEqual(A["lateness_us"]["max"], 60000.0)
        self.assertEqual(B["lateness_us"]["p99"], 1.0)
        # position error: estimate = truth + err exactly at equal timestamps
        self.assertAlmostEqual(A["position_error_mm"]["abs_max"], 500.0)
        self.assertAlmostEqual(B["position_error_mm"]["abs_max"], 900.0)
        # ticks: 20 per approach, latency 20 us, one gap of 2
        self.assertEqual(A["tick_capture_latency_us"]["p99"], 20.0)
        self.assertEqual(A["tick_gaps"], 4)
        self.assertEqual(A["tick_records_missing_from_stream"], 0)
        # stop: A approach 2 stops at 4000000 + 150*10000 = 5500000 > eoa 4005000 -> overrun
        st = A["stops"][1]
        self.assertTrue(st["stopped"])
        self.assertEqual(st["margin_mm"], 4005000 - 5500000)
        self.assertEqual(A["stop_margin_m"]["overruns"], 2)       # approach 1 never stops and runs past EoA
        self.assertFalse(A["stops"][0]["stopped"])
        self.assertTrue(A["stops"][0]["passed_eoa"])
        self.assertEqual(A["stop_margin_m"]["no_stop"], 1)
        self.assertEqual(B["stops"][0]["margin_mm"], 4100000 - 5000000)
        # denied: errno 1 counted, errno 0 = not denied, synthetic excluded
        self.assertEqual(A["denied"], {"EPERM": 1})
        self.assertEqual(A["not_denied"], 1)
        self.assertEqual(A["synthetic_events_excluded"], 1)
        self.assertEqual(A["ring_drops"], 3)
        self.assertIn("NOT REPORTED", B["ring_drops_note"])
        # marker -> fault at approx producer time
        self.assertTrue(any(f["what"] == "dmi_kill" for f in B["faults"][0]))
        # comparison must name what B is NOT better at
        worse = [r["metric"] for r in res["comparison"] if "NOT better" in r["verdict"]]
        self.assertIn("max |position error| (mm)", worse)
        md = open(os.path.join(d, "results.md")).read()
        self.assertIn("B is NOT better than A in:", md)
        self.assertIn("Where this ran", md)
        for c in "ABC":
            for k in ("cycles", "ticks", "truth", "events"):
                self.assertTrue(os.path.exists(os.path.join(d, "csv", "%s_%s.csv" % (c, k))))
        # charts render as well-formed SVG
        for svg in (charts.chart_lateness(res, d), charts.chart_poserr(res, d, 1), charts.chart_stop(res)):
            root = ET.fromstring(svg)
            self.assertTrue(root.tag.endswith("svg"))
            self.assertNotIn("DEV ONLY</text>", svg)

    def test_devsim_refused(self):
        d = self.build_run(src="devsim")
        with self.assertRaises(stats.Refused):
            stats.build(stats.discover(d), d, None)
        with self.assertRaises(stats.Refused):
            stats.build(stats.discover(d), os.path.join(REPO, "evidence", "runs", "x"), None, dev=True)
        out = os.path.join(self.tmp, "devout")
        res, _ = stats.build(stats.discover(d), out, None, dev=True)
        self.assertTrue(res["label"].startswith("DEV ONLY"))
        self.assertIn("DEV ONLY</text>", charts.chart_stop(res))
        self.assertFalse(os.path.exists(os.path.join(REPO, "evidence", "runs", "x")))

    def test_dev_flag_on_real_source_refused(self):
        d = self.build_run()
        with self.assertRaises(stats.Refused):
            stats.build(stats.discover(d), os.path.join(self.tmp, "o"), None, dev=True)


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    p = s.getsockname()[1]
    s.close()
    return p


class FakeExporter:
    def __init__(self, lines_per_conn):
        self.srv = socket.socket()
        self.srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.srv.bind(("127.0.0.1", 0))
        self.srv.listen(4)
        self.port = self.srv.getsockname()[1]
        self.batches = list(lines_per_conn)
        self.go = threading.Event()
        threading.Thread(target=self.serve, daemon=True).start()

    def serve(self):
        for batch in self.batches:
            c, _ = self.srv.accept()
            self.go.wait(10)
            for ln in batch:
                c.sendall(ln.encode())
                time.sleep(0.01)
            time.sleep(0.3)
            c.close()                     # simulate exporter restart
        time.sleep(30)


class TestRelay(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="lsbench-relay-")

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def start(self, batches, extra=()):
        fx = FakeExporter(batches)
        port = free_port()
        p = subprocess.Popen([sys.executable, os.path.join(BENCH, "relay.py"), "--exporter", "127.0.0.1:%d" % fx.port,
                              "--out", self.tmp, "--port", str(port), "--quiet", "--tick-every", "2",
                              "--run-id", "unit", "--condition", "B"] + list(extra))
        for _ in range(50):
            try:
                urllib.request.urlopen("http://127.0.0.1:%d/health" % port, timeout=1).read()
                break
            except OSError:
                time.sleep(0.1)
        self.fx = fx
        return p, port

    def test_record_reconnect_sse_mark(self):
        b1 = [json.dumps({"type": "track", "source": "unit-test", "t_ns": 0}) + "\n"] + \
             [json.dumps({"type": "tick", "source": "unit-test", "t_ns": i, "seq": i}) + "\n" for i in range(10)] + \
             ['{"type":"cycle","source":"unit-test","t_ns":99,"cyc']          # partial line at disconnect
        b2 = [json.dumps({"type": "cycle", "source": "unit-test", "t_ns": 100 + i, "cycle": i}) + "\n" for i in range(5)]
        p, port = self.start([b1, b2])
        try:
            sse = urllib.request.urlopen("http://127.0.0.1:%d/bench-events" % port, timeout=5)
            time.sleep(0.3)
            self.fx.go.set()
            got = []
            t_end = time.time() + 6
            while time.time() < t_end and sum(1 for g in got if '"cycle"' in g) < 5:
                ln = sse.readline().decode()
                if ln.startswith("data:"):
                    got.append(ln)
            m = json.loads(urllib.request.urlopen(urllib.request.Request(
                "http://127.0.0.1:%d/mark" % port, data=b'{"label":"approach_start"}'), timeout=2).read())
            h = json.loads(urllib.request.urlopen("http://127.0.0.1:%d/health" % port, timeout=2).read())
        finally:
            p.terminate()
            p.wait(10)
        self.assertTrue(any('"hello"' in g for g in got))
        self.assertEqual(sum(1 for g in got if '"cycle"' in g), 5)
        self.assertEqual(sum(1 for g in got if '"tick"' in g), 5)      # thinned 1 in 2 for the browser
        raw = [l for l in open(os.path.join(self.tmp, "raw.ndjson")) if l.strip()]
        self.assertEqual(len(raw), 16)                                    # all 10 ticks + track + 5 cycles
        self.assertEqual(h["connects"], 2)
        self.assertEqual(h["partial_discarded"], 1)
        self.assertEqual(m["marker"]["line"], 16)
        log = open(os.path.join(self.tmp, "relay.log.ndjson")).read()
        self.assertIn("exporter_disconnected", log)

    def test_devsim_refused(self):
        b = [json.dumps({"type": "cycle", "source": "devsim", "t_ns": 1}) + "\n"]
        p, _ = self.start([b])
        self.fx.go.set()
        rc = p.wait(10)
        self.assertEqual(rc, 3)
        self.assertEqual(open(os.path.join(self.tmp, "raw.ndjson")).read(), "")


class TestRunDry(unittest.TestCase):
    def test_dry_run_and_refusals(self):
        tmp = tempfile.mkdtemp(prefix="lsbench-run-")
        try:
            r = subprocess.run([sys.executable, os.path.join(BENCH, "run.py"), "--target", "192.0.2.1", "--dry-run",
                                "--approaches", "1", "--conditions", "A,B", "--no-lock-check", "--out-root", tmp,
                                "--run-id", "dry", "--seed", "42"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            self.assertEqual(r.returncode, 0, r.stdout.decode()[-2000:])
            plan = open(os.path.join(tmp, "dry", "B", "plan_B.txt")).read()
            self.assertIn("--seed 42", plan)
            man = json.load(open(os.path.join(tmp, "dry", "run.json")))
            self.assertEqual(man["status"], "dry-run")
            self.assertTrue(man["asymmetries"])
            r2 = subprocess.run([sys.executable, os.path.join(BENCH, "run.py"), "--target", "x", "--source", "devsim"],
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            self.assertEqual(r2.returncode, 3)
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    unittest.main()
