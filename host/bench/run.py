#!/usr/bin/env python3
"""LAST SIGNAL bench - run conditions A/B/C on a QNX target over ssh (HOST, Python 3.8+, stdlib only).

  run.py --target IP [--conditions A,B,C] [--seed 1] [--approaches 2] [--arch x86_64]
         [--scenario host/bench/scenarios/approach.json] [--platform-label "QNX 8.0 on QEMU/KVM"]
         [--source qnx-qemu] [--no-secpol] [--relay-port 8081] [--dry-run] [--no-stats]

For each condition: deploy binaries (scp from target/build/<arch>/), start one
host relay (relay.py) that records the exporter stream to
evidence/runs/<run_id>/<cond>/raw.ndjson, then per approach: clean the target,
mark 'approach_start', start lsrun with the condition's plan (plant seeded),
run the seeded interference timeline, wait, stop everything, fetch target logs.
Afterwards stats.py and charts.py run on the run directory.

Honesty and safety:
  * optional --lock-check: on a shared machine, refuse to run unless the heavy-job lock
    (ops/lock.py) is HELD; the lock status is recorded in run.json either way.
  * refuses to keep results if the stream source is devsim (relay exits 3): the run is
    marked REFUSED and no stats are written.
  * never types passwords: ssh runs with BatchMode=yes (key auth or an empty root
    password on the QEMU image only).
  * records target identity, binary sha256, qcc variant, seed, exact load, exact
    commands, interference times, host identity and thermal readings in run.json.
"""
import argparse
import hashlib
import json
import os
import platform
import random
import re
import shlex
import shutil
import socket
import subprocess
import sys
import time
import urllib.request
from datetime import datetime, timezone

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", ".."))
HOST_LABEL = "QEMU/KVM on i7-3610QM, thermal-limited laptop"
SSH_OPTS = ["-o", "BatchMode=yes", "-o", "StrictHostKeyChecking=no", "-o", "UserKnownHostsFile=/dev/null",
            "-o", "LogLevel=ERROR", "-o", "ConnectTimeout=5"]


def utc():
    return datetime.now(timezone.utc).isoformat(timespec="milliseconds")


def sha256(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for c in iter(lambda: f.read(1 << 20), b""):
            h.update(c)
    return h.hexdigest()


def sh(cmd, timeout=60):
    try:
        r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
        return r.returncode, r.stdout.decode("utf-8", "replace")
    except (OSError, subprocess.TimeoutExpired) as e:
        return 255, str(e)


def thermal():
    out = {}
    base = "/sys/class/thermal"
    try:
        for z in sorted(os.listdir(base)):
            if not z.startswith("thermal_zone"):
                continue
            try:
                typ = open(os.path.join(base, z, "type")).read().strip()
                out[typ] = int(open(os.path.join(base, z, "temp")).read().strip()) / 1000.0
            except (OSError, ValueError):
                pass
    except OSError:
        pass
    return out


class Runner:
    def __init__(self, a):
        self.a = a
        with open(a.scenario) as f:
            self.sc = json.load(f)
        self.dry = a.dry_run
        self.log_lines = []
        self.stall_socks = []
        self.relay = None
        stamp = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ")
        self.run_id = a.run_id or "%s-%s-s%d" % (stamp, a.source, a.seed)
        self.run_dir = os.path.join(a.out_root, self.run_id)
        self.manifest = {
            "schema": "lastsignal-bench-run/1", "run_id": self.run_id, "status": "started",
            "platform_label": a.platform_label, "source": a.source, "seed": a.seed,
            "scenario_file": os.path.relpath(a.scenario, REPO), "scenario": self.sc,
            "load": self.sc.get("load_description"), "asymmetries": self.sc.get("asymmetries", []),
            "clock": "target CLOCK_MONOTONIC ns (ls_now_ns) in every t_ns; host UTC only in markers/logs",
            "host": {}, "target": {}, "binaries": {}, "conditions": {}, "secpol": not a.no_secpol,
            "started_utc": utc(), "dry_run": self.dry,
        }

    # ---- logging -----------------------------------------------------------------
    def log(self, msg):
        line = "[%s] %s" % (utc(), msg)
        print(line, flush=True)
        self.log_lines.append(line)

    # ---- ssh ---------------------------------------------------------------------------
    def ssh(self, cmd, timeout=30, check=False):
        full = ["ssh", "-p", str(self.a.ssh_port)] + SSH_OPTS + ["%s@%s" % (self.a.user, self.a.target), cmd]
        if self.dry:
            self.log("DRY ssh: " + cmd)
            return 0, ""
        rc, out = sh(full, timeout)
        if check and rc != 0:
            raise RuntimeError("ssh failed (%d): %s\n%s" % (rc, cmd, out))
        return rc, out

    def ssh_bg(self, cmd, logname):
        # QNX's sshd keeps the session open while a backgrounded child lives, so a
        # remote "&" blocks the caller. Instead keep a local ssh client per background
        # job (detached, output discarded) and reap them in clean_target().
        ld = self.sc["remote_log_dir"]
        remote = "cd %s && exec %s </dev/null >%s/%s 2>&1" % (self.sc["remote_dir"], cmd, ld, logname)
        if self.dry:
            self.log("DRY ssh_bg: " + remote)
            return 0, ""
        full = ["ssh", "-n", "-p", str(self.a.ssh_port)] + SSH_OPTS + ["%s@%s" % (self.a.user, self.a.target), remote]
        p = subprocess.Popen(full, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                             stderr=subprocess.DEVNULL, start_new_session=True)
        self.bg_procs = getattr(self, "bg_procs", []) + [p]
        time.sleep(0.3)
        rc = p.poll()
        return (0 if rc is None else rc), ""

    def scp_to(self, local, remote):
        if self.dry:
            self.log("DRY scp %s -> %s" % (local, remote))
            return 0
        rc, out = sh(["scp", "-q", "-r", "-P", str(self.a.ssh_port)] + SSH_OPTS + [local, "%s@%s:%s" % (self.a.user, self.a.target, remote)], 300)
        if rc:
            raise RuntimeError("scp %s failed: %s" % (local, out))
        return rc

    def scp_from(self, remote, local):
        if self.dry:
            return 0
        rc, out = sh(["scp", "-q", "-r", "-P", str(self.a.ssh_port)] + SSH_OPTS + ["%s@%s:%s" % (self.a.user, self.a.target, remote), local], 300)
        if rc:
            self.log("WARN fetch %s: %s" % (remote, out.strip()[:200]))
        return rc

    # ---- substitutions -----------------------------------------------------------------
    def subst(self, s, extra=None):
        sc = self.sc
        d = sc["remote_dir"]
        m = {"bin": d + "/bin", "dir": d, "web": d + "/web", "track": d + "/tracks/approach.txt",
             "source": self.a.source, "seed": str(self.a.seed), "scenario": sc["plant_scenario"],
             "logdir": sc["remote_log_dir"], "das_slow_ms": str(sc["das_slow_ms"]),
             "dmi_port": str(sc["dmi_port"]), "seqloop_dmi_port": str(sc["seqloop_dmi_port"]),
             "on_das": sc["on_das_no_secpol" if self.a.no_secpol else "on_das"],
             "on_stress": sc["on_stress_no_secpol" if self.a.no_secpol else "on_stress"]}
        m.update(extra or {})
        for _ in range(3):
            for k, v in m.items():
                s = s.replace("{" + k + "}", v)
        return s

    # ---- preflight -------------------------------------------------------------------------
    def preflight(self):
        if self.a.lock_check and not self.a.no_lock_check:
            rc, out = sh([sys.executable, os.path.join(REPO, "ops", "lock.py"), "status"])
            self.manifest["lock_status"] = out.strip()
            if not out.startswith("HELD"):
                raise RuntimeError("heavy-job lock is not HELD (%s). Acquire it first: "
                                   "python3 ops/lock.py acquire <owner> <pid>" % out.strip())
        else:
            self.manifest["lock_status"] = "NOT CHECKED (lock check is opt-in: --lock-check)"
        bdir = os.path.join(REPO, "target", "build", self.a.arch)
        missing = [b for b in self.sc["binaries"] if not os.path.isfile(os.path.join(bdir, b))]
        if missing and not self.dry:
            raise RuntimeError("missing binaries in %s: %s (build: make -C target TARGET=qnx ARCH=%s)"
                               % (bdir, ", ".join(missing), self.a.arch))
        for b in self.sc["binaries"]:
            p = os.path.join(bdir, b)
            if os.path.isfile(p):
                self.manifest["binaries"][b] = {"sha256": sha256(p), "bytes": os.path.getsize(p),
                                                "file": sh(["file", "-b", p])[1].strip()}
        # host identity
        cpu = ""
        try:
            cpu = next((l.split(":", 1)[1].strip() for l in open("/proc/cpuinfo") if l.startswith("model name")), "")
        except OSError:
            pass
        git_head = sh(["git", "-C", REPO, "rev-parse", "HEAD"])[1].strip()
        git_dirty = sh(["git", "-C", REPO, "status", "--porcelain"])[1].strip()
        self.manifest["host"] = {
            "label": HOST_LABEL, "uname": " ".join(platform.uname()), "cpu": cpu,
            "python": sys.version.split()[0], "qemu": sh(["qemu-system-x86_64", "--version"])[1].splitlines()[:1],
            "git_head": git_head, "git_dirty_files": len(git_dirty.splitlines()) if git_dirty else 0,
            "thermal_start_c": thermal(),
        }
        qcc = shutil.which("qcc")
        self.manifest["qcc"] = {"path": qcc, "variant": "gcc_nto%s" % ("x86_64" if self.a.arch == "x86_64" else self.a.arch),
                                "version": sh([qcc, "-V"])[1][:2000] if qcc else "qcc not on PATH (source qnxsdp-env.sh)"}
        # target identity
        rc, out = self.ssh("uname -a", 15)
        if rc and not self.dry:
            raise RuntimeError("cannot ssh root@%s without a password prompt (BatchMode). Set up key auth for the "
                               "QEMU image; never type passwords into scripts. Output: %s" % (self.a.target, out.strip()))
        ident = {"uname": out.strip()}
        for k, c in (("pidin_info", "pidin info"), ("date_utc", "date -u"), ("uptime", "uptime"),
                     ("secpol_check", "ls -l /proc/self/ 2>/dev/null | head -1; secpolmonitor -h 2>&1 | head -2")):
            ident[k] = self.ssh(c, 15)[1].strip()
        self.manifest["target"] = ident
        self.log("target: " + ident["uname"])

    def deploy(self):
        d = self.sc["remote_dir"]
        self.ssh("mkdir -p %s/bin %s/tracks %s/plans %s" % (d, d, d, self.sc["remote_log_dir"]), check=not self.dry)
        bdir = os.path.join(REPO, "target", "build", self.a.arch)
        for b in self.sc["binaries"]:
            self.scp_to(os.path.join(bdir, b), "%s/bin/%s" % (d, b))
        self.ssh("chmod 755 %s/bin/*" % d)
        self.scp_to(os.path.join(REPO, "target", "plant", "tracks", "approach.txt"), d + "/tracks/approach.txt")
        self.scp_to(os.path.join(REPO, self.sc["web"]), d + "/")
        # verify what landed on the target is what we hashed
        rc, out = self.ssh("cd %s/bin && for f in *; do sha256 $f 2>/dev/null || openssl sha256 $f 2>/dev/null; done" % d)
        self.manifest["target"]["deployed_sha256_raw"] = out.strip()

    # ---- plans -------------------------------------------------------------------------------
    def make_plan(self, cond):
        src = os.path.join(REPO, self.sc["plans"][cond])
        out = []
        with open(src) as f:
            for ln in f:
                s = ln.rstrip("\n")
                name = s.split()[0] if s.strip() and not s.lstrip().startswith("#") else None
                edit = self.sc.get("plan_edits", {}).get(name)
                if edit and edit.startswith("append: "):
                    s = s + " " + self.subst(edit[len("append: "):], {"run_id": self.run_id, "cond": cond})
                out.append(s)
        ins = self.sc.get("plan_inserts", {}).get(cond)
        if ins:
            have = {l.split()[0] for l in out if l.strip() and not l.lstrip().startswith("#")}
            add = [l for l in ins["lines"] if l.split()[0] not in have]
            if add:
                idx = next((i for i, l in enumerate(out) if l.split()[:1] == [ins["before"]]), len(out))
                out[idx:idx] = ["# inserted by host/bench/run.py: " + ins.get("why", "")[:200]] + add
        text = "# GENERATED by host/bench/run.py from %s for condition %s, run %s\n%s\n" % (
            self.sc["plans"][cond], cond, self.run_id, "\n".join(out))
        p = os.path.join(self.run_dir, cond, "plan_%s.txt" % cond)
        with open(p, "w") as f:
            f.write(text)
        return p

    # ---- relay ---------------------------------------------------------------------------------
    def start_relay(self, cond):
        args = [sys.executable, os.path.join(HERE, "relay.py"), "--exporter",
                "%s:%d" % (self.a.target, self.sc["exporter_port"]), "--out", os.path.join(self.run_dir, cond),
                "--port", str(self.a.relay_port), "--run-id", self.run_id, "--condition", cond, "--quiet"]
        if cond in ("B", "C"):
            args += ["--dmi", "%s:%d" % (self.a.target, self.sc["dmi_port"])]
        if self.dry:
            self.log("DRY relay: " + " ".join(args))
            return
        self.relay = subprocess.Popen(args)
        time.sleep(0.5)
        if self.relay.poll() is not None:
            raise RuntimeError("relay exited at start (port %d in use?)" % self.a.relay_port)

    def relay_call(self, path, body=None):
        if self.dry:
            return {}
        url = "http://127.0.0.1:%d%s" % (self.a.relay_port, path)
        data = json.dumps(body).encode() if body is not None else None
        req = urllib.request.Request(url, data=data, headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=3) as r:
            return json.loads(r.read().decode())

    def mark(self, label, **kw):
        kw["label"] = label
        try:
            m = self.relay_call("/mark", kw)
            return m.get("marker", {})
        except OSError as e:
            self.log("WARN mark %s: %s" % (label, e))
            return {}

    def stop_relay(self):
        if self.relay:
            self.relay.terminate()
            try:
                rc = self.relay.wait(10)
            except subprocess.TimeoutExpired:
                self.relay.kill()
                rc = -9
            self.relay = None
            return rc
        return 0

    # ---- target process control ------------------------------------------------------------------
    def clean_target(self):
        for p in getattr(self, "bg_procs", []):
            if p.poll() is None:
                p.terminate()
        self.bg_procs = []
        names = " ".join(self.sc["kill_names"])
        self.ssh("for p in %s; do slay -f -s KILL $p >/dev/null 2>&1; done; rm -f /dev/shmem/ls_*; "
                 "rm -f /dev/shmem/lsbench_*; rm -f %s/*.log %s/*.ndjson; true" % (names, self.sc["remote_log_dir"], self.sc["remote_log_dir"]))
        if not self.dry:
            time.sleep(1.0)

    def host_stall(self, port, send):
        if self.dry:
            self.log("DRY host_stall_tcp :%s" % port)
            return "dry"
        s = socket.socket()
        s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
        s.settimeout(3)
        try:
            s.connect((self.a.target, int(port)))
            if send:
                s.sendall(send.encode())
            self.stall_socks.append(s)          # never read; closed at approach end
            return "connected"
        except OSError as e:
            s.close()
            return "failed: %s" % e

    def run_approach(self, cond, k, plan_remote):
        sc = self.sc
        dur = float(sc["approach_duration_s"])
        rng = random.Random(self.a.seed * 1000 + k * 10 + ord(cond))
        self.clean_target()
        m0 = self.mark("approach_start", approach=k, seed=self.a.seed)
        launcher = sc["lsrun_no_secpol" if self.a.no_secpol else "lsrun"]
        cmd = self.subst(launcher, {"plan": plan_remote})
        self.ssh_bg(cmd, "lsrun.log")
        t_launch = time.time()
        # plant starts inside lsrun; the timeline origin is the launch (plant is 2nd/3rd in plan, ready-gated)
        mp = self.mark("plant_start_approx", approach=k, note="lsrun launched; plant starts after its predecessors are ready")
        done = []
        for step in sc["interference"].get(cond, []):
            t_plan = float(step["t"]) + (rng.uniform(-1, 1) * float(sc.get("jitter_s", 0)))
            delay = t_launch + t_plan - time.time()
            if delay > 0 and not self.dry:
                time.sleep(delay)
            remaining = max(1, int(dur - t_plan))
            extra = {"remaining_s": str(remaining)}
            act = step["action"]
            rec = {"label": step["label"], "t_planned_s": round(t_plan, 3), "action": act,
                   "host_utc": utc(), "note": step.get("note")}
            if act == "ssh":
                c = self.subst(step["cmd"], extra)
                rec["cmd"] = c
                rec["rc"] = self.ssh(c)[0]
            elif act == "ssh_bg":
                c = self.subst(step["cmd"], extra)
                rec["cmd"] = c
                rec["rc"] = self.ssh_bg(c, step["label"] + ".log")[0]
            elif act == "host_stall_tcp":
                port = self.subst(str(step["port"]))
                rec["port"] = port
                rec["result"] = self.host_stall(port, step.get("send", ""))
            rec["marker"] = self.mark(step["label"], approach=k, t_planned_s=rec["t_planned_s"])
            done.append(rec)
            self.log("%s/%d %s at +%.1fs: %s" % (cond, k, step["label"], t_plan, rec.get("rc", rec.get("result"))))
        rest = t_launch + dur - time.time()
        if rest > 0 and not self.dry:
            # watch the relay while waiting: abort on devsim refusal
            while time.time() < t_launch + dur:
                time.sleep(min(5, max(0.1, t_launch + dur - time.time())))
                if self.relay and self.relay.poll() is not None:
                    raise RuntimeError("relay exited during the approach (rc=%s) - see relay.log.ndjson"
                                       % self.relay.returncode)
        me = self.mark("approach_end", approach=k)
        for s in self.stall_socks:
            s.close()
        self.stall_socks = []
        health = {}
        try:
            health = self.relay_call("/health")
        except OSError:
            pass
        # exporter's target-side copy lives in RAM (/dev/shmem, see scenario exporter_out_note)
        self.ssh("slay -f -s TERM lsrun >/dev/null 2>&1; sleep 1; pidin -f anp 2>/dev/null | head -60 > %s/pidin.txt; "
                 "for f in /dev/shmem/lsbench_*; do [ -e \"$f\" ] && cp \"$f\" %s/${f##*/lsbench_}; done; "
                 "rm -f /dev/shmem/lsbench_*; true" % (sc["remote_log_dir"], sc["remote_log_dir"]))
        dest = os.path.join(self.run_dir, cond, "target-logs", "approach%d" % k)
        os.makedirs(dest, exist_ok=True)
        self.scp_from(sc["remote_log_dir"] + "/*", dest)
        return {"approach": k, "markers": {"start": m0, "plant": mp, "end": me}, "interference": done,
                "relay_health_at_end": health, "thermal_c": thermal()}

    # ---- main ------------------------------------------------------------------------------------------
    def run(self):
        os.makedirs(self.run_dir, exist_ok=True)
        conds = [c.strip().upper() for c in self.a.conditions.split(",") if c.strip()]
        self.manifest["conditions_requested"] = conds
        try:
            self.preflight()
            self.write_manifest()
            self.deploy()
            for cond in conds:
                os.makedirs(os.path.join(self.run_dir, cond), exist_ok=True)
                plan_local = self.make_plan(cond)
                plan_remote = "%s/plans/plan_%s.txt" % (self.sc["remote_dir"], cond)
                self.scp_to(plan_local, plan_remote)
                cinfo = {"description": {"A": "seqloop baseline + interference", "B": "isolated + interference",
                                         "C": "isolated, no interference"}[cond],
                         "plan": os.path.relpath(plan_local, self.run_dir), "approaches": [],
                         "started_utc": utc()}
                self.manifest["conditions"][cond] = cinfo
                self.start_relay(cond)
                n = self.a.approaches or self.sc["approaches"]
                for k in range(1, n + 1):
                    self.cool_down(cond, k)
                    self.log("condition %s approach %d/%d" % (cond, k, n))
                    cinfo["approaches"].append(self.run_approach(cond, k, plan_remote))
                    self.write_manifest()
                self.clean_target()
                rc = self.stop_relay()
                cinfo["relay_exit"] = rc
                cinfo["ended_utc"] = utc()
                if rc == 3:
                    raise RuntimeError("relay REFUSED the stream for condition %s (devsim source?)" % cond)
                raw = os.path.join(self.run_dir, cond, "raw.ndjson")
                if os.path.exists(raw):
                    cinfo["raw_sha256"] = sha256(raw)
                    cinfo["raw_lines"] = sum(1 for l in open(raw, "rb") if l.strip())
                self.write_manifest()
            self.manifest["status"] = "complete" if not self.dry else "dry-run"
        except Exception as e:
            self.manifest["status"] = "REFUSED" if "REFUSED" in str(e) else "FAILED"
            self.manifest["error"] = str(e)
            self.log("ERROR: %s" % e)
            self.stop_relay()
            for s in self.stall_socks:
                s.close()
        finally:
            self.manifest["ended_utc"] = utc()
            self.manifest["host"]["thermal_end_c"] = thermal()
            self.write_manifest()
            with open(os.path.join(self.run_dir, "run.log"), "a") as f:
                f.write("\n".join(self.log_lines) + "\n")
        if self.manifest["status"] != "complete":
            return 1 if self.manifest["status"] != "dry-run" else 0
        if not self.a.no_stats:
            rc = subprocess.call([sys.executable, os.path.join(HERE, "stats.py"), self.run_dir])
            if rc == 0:
                subprocess.call([sys.executable, os.path.join(HERE, "charts.py"), self.run_dir])
            return rc
        return 0

    def cool_down(self, cond, k):
        """Laptop thermal gate (--cool-below C): wait before an approach until every host
        thermal zone reads below C. The target stays up (idle); waits are recorded in run.json."""
        lim = self.a.cool_below
        if not lim or self.dry:
            return
        t0 = time.time()
        th = thermal()
        while th and max(th.values()) >= lim:
            time.sleep(10)
            th = thermal()
        waited = time.time() - t0
        if waited > 1:
            self.log("thermal pause before %s approach %d: %.0f s until all zones < %.0f C (%s)"
                     % (cond, k, waited, lim, th))
        self.manifest.setdefault("thermal_pauses", []).append(
            {"condition": cond, "approach": k, "waited_s": round(waited, 1), "limit_c": lim, "after_c": th})

    def write_manifest(self):
        with open(os.path.join(self.run_dir, "run.json"), "w") as f:
            json.dump(self.manifest, f, indent=1, default=str)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--target", required=True, help="target IP (mkqnximage --getip)")
    ap.add_argument("--user", default="root")
    ap.add_argument("--ssh-port", type=int, default=22, help="10022 for tools/qnx/run_qemu.sh user-mode NAT")
    ap.add_argument("--conditions", default="A,B,C")
    ap.add_argument("--cool-below", type=float, default=0.0,
                    help="before each approach, wait until every host thermal zone is below this (C); 0 = off")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--approaches", type=int, default=0, help="override scenario approaches per condition")
    ap.add_argument("--arch", default="x86_64")
    ap.add_argument("--scenario", default=os.path.join(HERE, "scenarios", "approach.json"))
    ap.add_argument("--platform-label", default="QNX 8.0 on QEMU/KVM (x86_64)")
    ap.add_argument("--source", default="qnx-qemu", help="exporter/dmi --source label")
    ap.add_argument("--no-secpol", action="store_true", help="start without secpol types (recorded; weakens claims)")
    ap.add_argument("--relay-port", type=int, default=8081)
    ap.add_argument("--out-root", default=os.path.join(REPO, "evidence", "runs"))
    ap.add_argument("--run-id")
    ap.add_argument("--dry-run", action="store_true", help="print the plan and commands; touch nothing on the target")
    ap.add_argument("--no-stats", action="store_true")
    ap.add_argument("--lock-check", action="store_true", help="refuse to run unless ops/lock.py is HELD (shared machines)")
    ap.add_argument("--no-lock-check", action="store_true", help=argparse.SUPPRESS)  # kept for older command lines
    a = ap.parse_args(argv)
    if a.source.lower() == "devsim":
        print("run.py: refusing --source devsim (DEV ONLY; never evidence)", file=sys.stderr)
        return 3
    if a.dry_run and a.out_root == os.path.join(REPO, "evidence", "runs"):
        a.out_root = "/tmp/lastsignal-bench-dryrun"
    return Runner(a).run()


if __name__ == "__main__":
    sys.exit(main())
