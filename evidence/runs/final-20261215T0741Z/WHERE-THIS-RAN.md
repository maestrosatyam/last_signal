# Where run `final-20261215T0741Z` ran

**QNX 8.0 on QEMU/KVM (x86_64), 1 vCPU, secpol in secure (enforcing) mode.** Not a Raspberry Pi, not host Linux.
The train and track are a SIMULATED plant process on the same target. Results: `results.md` (stats.py, LIVE RUN).

## Target

| | |
|---|---|
| OS | `QNX noname 8.0.0 2026/10/30-09:10:05EDT x86pc x86_64` (`run.json` → target.uname) |
| CPU seen by QNX | `Processor1: 197294 Core i7/5/3 Stepping 9 2294MHz FPU` (1 vCPU), 1023 MB RAM |
| Image | `mkqnximage --type=qemu --arch=x86_64 --cpu=2 --ram=1G --ssh-ident=~/.ssh/id_rsa.pub --secpol=secure --policy=target/secpol/lastsignal.policy --noprompt --build` in `~/qnxvm/x86_64-secure` (outside the repo; no image or SDK file is committed) |
| Boot | `QEMU_SMP=1 bash tools/qnx/run_qemu.sh ~/qnxvm/x86_64-secure start` (user-mode NAT: ssh 127.0.0.1:10022, dmi :8080, exporter :9100, seqloop DMI :9200) |
| vCPUs | **1** (QEMU_SMP=1 overrides the image's `--cpu=2`). Reason: thermal, see below. |
| Security policy | `target/secpol/lastsignal.policy`, compiled by mkqnximage to `/proc/boot/secpol.bin`; every process started with `on -T <type>` (lsrun, das, stress). How it was made: `evidence/target/secpol-20261215T0711Z/README.md`. |
| Binaries | sha256 of every deployed binary in `run.json` → binaries / target.deployed_sha256_raw; built with `make -C target TARGET=qnx ARCH=x86_64` (qcc gcc_ntox86_64, -Werror) from commit cb70934 sources (the 5 dirty files at run time were host-side only: run.py thermal gate, repro.sh, run_qemu.sh, ops logs). |

## Host

Laptop, Intel i7-3610QM (2012, 4C/8T), Linux 7.0.0-48-generic, QEMU 10.2.1 with KVM, Python 3.8.8.
Thermal-limited: QEMU under load drives the package to 80-85 °C.

## Exact commands

```
# on the target, before the run (root ssh shell, type user_root_t):
secpolmonitor -apvO -o /tmp/secpolmon.txt &          # output copied to secpolmonitor-apvO.txt
# on the host:
cd host/bench && python3 run.py --target 127.0.0.1 --ssh-port 10022 --conditions A,B,C --approaches 4 \
  --cool-below 74 --source qnx-qemu \
  --platform-label 'QNX 8.0 on QEMU/KVM (x86_64, 1 vCPU), secpol secure (target/secpol/lastsignal.policy)' \
  --run-id final-20261215T0741Z
```
Scenario: `host/bench/scenarios/approach.json` (seed 1; 85 s approaches; display stall t=4 s, dmi kill -9 t=6 s (B),
das `--misbehave` at RR 21 t=8 s, 8-thread stress RR 11..20 + 2 IPC pairs t=10 s to the end; plant 'approach':
2.5 km before the red S3 at 155 km/h, notch 2 held, peak ~159 km/h). The heavy-job lock was held by the operator
for this worker.

## What the numbers say (from results.md, N = supervision cycles)

* **A** (sequential baseline, N=1388): the in-line slow advisor (+400 ms, ARTIFICIAL) blocks the loop, the
  vital watchdog trips and applies EB at ~8 s; every approach ends in an unplanned emergency stop
  1373 m before the signal; lateness p99 400 ms, 5304 missed cycles.
* **B** (isolated, N=6493): service-brake intervention at 21-28 s, all four faults already active;
  lateness p99 1047 us (963 us under full interference), 0 missed, stops 363-364 m before the signal;
  120 unauthorised attempts denied with EPERM, 0 not denied.
* **C** (B without interference, N=6391): lateness p99 1067 us, max 4594 us, stops 345-365 m.
* B is NOT better than A on the stats.py "worst stop margin" row: A's larger margin is the early
  emergency stop, not better braking. Reported as is.
* On 1 vCPU the baseline lateness of B and C is ~0.9-1.0 ms at p50, versus 45 us p50 on 2 vCPUs
  (`evidence/target/secpol-20261215T0711Z/bench/secure-check3-BA`, 1 approach). Likely cause (not verified
  with a kernel trace): the SIMULATED plant runs at FIFO 60, above the enforcer (50), with a 1 kHz physics
  step, and now shares the only CPU. C (no interference) shows the same level, so it is not the stress load.

## Thermal notes

* Rule for this run: start an approach only when acpitz and x86_pkg_temp are both < 74 °C (`--cool-below 74`,
  waits recorded in run.json → thermal_pauses), and a guard (outside the repo, 5 s sampling) stops the VM
  if either reaches 84 °C. Peak during this run: 83 °C (07:47:58Z, x86_pkg_temp); the guard did not fire.
* A first attempt on 2 vCPUs (`final-20261215T0734Z`) was aborted: the guard stopped the VM at
  x86_pkg_temp 85 °C after 75 s of the first A approach (thermal log, 07:36:10Z). It produced no
  results and is not in the repo. On 1 vCPU one approach peaked at 78 °C, so the final run used 1 vCPU.

Storage: the exporter's target-side copies (`<cond>/target-logs/approachN/exporter-target.ndjson`, written on the
target to /dev/shmem and fetched after each approach) are gzip -9 compressed (`.ndjson.gz`); `raw.ndjson` is the
stream as received by the host relay and is what stats.py reads.
