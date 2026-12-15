# Keep a QNX safety loop on time when everything else fails

> **Verification status (2026-12-15, 10:13-10:23 UTC).** Steps from "Build and boot" through
> "Confine an untrusted process with secpol" were run as written on **QNX 8.0 on QEMU x86_64**
> (2 vCPU, KVM, i7-3610QM host), with the programs built by QNX SDP 8.0 `qcc` 12.2.0. The
> image without policies (`--secpol=no`) was used for the timing steps; a fresh
> `mkqnximage --secpol=open` image was used for the boot check and the secpol step. Every
> **OBSERVED** block is real output from that run (trimmed where marked); raw transcripts are in
> `evidence/target/codelab-20261215T0846Z/`. QEMU was started with user-mode networking (see the
> first step), not `mkqnximage --run`, so `mkqnximage --run`, `--getip` and `--stop` and the
> host-side **Reset** commands are **not verified in this pass**. The Challenge is not verified.
> Numbers describe this VM on this laptop, not hardware guarantees.
>
> Timing steps were also re-run on the `--secpol=open` image with the same conclusions (second
> walkthrough, `evidence/target/codelab-walkthrough2-20261215T1026Z/`); host-side Reset
> `--build`/`--wipe` were verified there too. `mkqnximage --run`, `--getip` and `--stop` remain
> unverified.
>
> **Source file:** this file (`docs/codelab/codelab.md`) is the single source.
> `keep-qnx-safety-loop-on-time.md` is the claat variant for the QNX codelabs site, generated
> from it by `python3 docs/codelab/make_claat.py`; edit this file, not the generated one.
>
> Companion project: LAST SIGNAL (`../SPEC.md`).

## Overview
Duration: 3:00

You will build a small mixed-criticality system on QNX 8.0 and then try to break it.

```
 wheel (FIFO 55) --pulse--> /dev/odo  (resource manager, base prio 10)
                                ^
                                | devctl()  (message passing, priority inheritance)
 timer --pulse every 50 ms--> loop (FIFO 50) --shared memory--> display (RR 10, killable)
                                                                 ^
 hog (FIFO 40, every CPU)    rogue (untrusted, confined by secpol) x--> /dev/odo
```

The processes:

- **`odo`**: a resource manager at `/dev/odo`. It counts numbered wheel pulses and detects any that go missing.
- **`wheel`**: a **simulated** axle sensor that sends one pulse every 2 ms.
- **`loop`**: the vital supervision loop. A timer pulse wakes it every 50 ms, and it reads the odometer with `devctl()`.
- **`display`**: a low-priority, non-vital display. You will kill it and freeze it.
- **`hog`**: CPU load that runs above the display and below the loop.
- **`rogue`**: an untrusted process that tries to inject fake wheel pulses. A security policy stops it.

### What you'll learn

- How to write a minimal resource manager that handles pulses and a custom `devctl()`.
- How a timer that delivers a pulse drives a periodic loop at `SCHED_FIFO` priority.
- How priority inheritance lets a low-priority server do high-priority work on time.
- Why a sequential loop that waits on a display is fragile, measured with the same interference applied to both designs.
- How to confine a process with a secpol type and read the denied connection in `/dev/secpolgenerate/errors`.

### Honest scope

- This is a teaching example, not a safety system.
- The wheel is simulated.
- QNX SDP 8.0 (non-commercial) is **not** QNX OS for Safety. Nothing here is safety-certified.
- The numbers you measure on QEMU describe this VM on your machine. They are not hardware guarantees.

### What you'll need

- An x86_64 Linux host (Ubuntu 22.04 or 24.04 tested by QNX) with KVM, and about 4 GB free.
- A free **QNX Everywhere** non-commercial licence, deployed in QNX Software Center. See the [licence codelab](https://qnx.github.io/codelabs/get-non-commercial-qnx-license/).
- **QNX SDP 8.0** installed through QNX Software Center (default location `~/qnx800`).
- QEMU set up as described in QNX's [QEMU guide](https://www.qnx.com/developers/docs/qnxeverywhere/com.qnx.doc.target_images/topic/qsti_qemu/about.html) and the [Ubuntu QEMU codelab](https://qnx.github.io/codelabs/setup-qsti-qemu-on-ubuntu/).
- An ssh public key. The commands below use `~/.ssh/id_ed25519.pub`. If you only have `~/.ssh/id_rsa.pub`, use that path in `--ssh-ident`. If you have neither, run `ssh-keygen -t ed25519`.
- Two terminal windows.

---

## Build and boot a QEMU target with security policies
Duration: 10:00

Use `mkqnximage` to build a QEMU x86_64 image. `--secpol=open` turns on policy *generation*: everything still runs unconstrained, and `secpolgenerate` records what each process does. You need this in the last step, and choosing it now saves a rebuild.

```bash
source ~/qnx800/qnxsdp-env.sh
mkdir -p ~/cl-qemu && cd ~/cl-qemu
mkqnximage --type=qemu --arch=x86_64 --hostname=clqnx \
           --ssh-ident=$HOME/.ssh/id_ed25519.pub --secpol=open --build
mkqnximage --run=-h                 # headless; console goes to output/qemu.out
export TARGET=$(mkqnximage --getip) # waits until the image is up
ssh root@$TARGET 'uname -a; ls /dev/secpolgenerate'
```

> aside negative
>
> Leave `--secpol` off and the last step will not work. You can rebuild later with
> `mkqnximage --secpol=open --build` (run `mkqnximage --stop` first).

> aside positive
>
> **No host bridge (or no sudo)?** `mkqnximage --run` needs QEMU's bridge helper. Instead, start
> QEMU yourself with user-mode networking from the image directory, and use
> `ssh -p 10022 root@127.0.0.1` and `scp -P 10022 ... root@127.0.0.1:...` wherever this codelab
> says `ssh root@$TARGET` and `scp ... root@$TARGET:...`. This is how we verified the codelab:
>
> ```bash
> cd ~/cl-qemu
> qemu-system-x86_64 -smp 2 --enable-kvm -cpu host -m 1G \
>   -drive file=output/disk-qemu.vmdk,if=ide,id=drv0 \
>   -netdev user,id=net0,hostfwd=tcp:127.0.0.1:10022-:22 -device virtio-net-pci,netdev=net0 \
>   -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-pci,rng=rng0 \
>   -kernel output/ifs.bin -display none -vga none -serial file:output/qemu.out -monitor none \
>   -pidfile output/qemu.pid -daemonize
> ```
>
> To stop it, run `ssh -p 10022 root@127.0.0.1 sync` and then `kill $(cat output/qemu.pid)`.
> Without the `sync`, files you wrote to `/data` can be lost.

**OBSERVED** (QNX 8.0 on QEMU x86_64, `--secpol=open` image built with the command above, booted with user-mode networking, 2026-12-15; the build took a few seconds):

```
QNX clqnx 8.0.0 2026/10/30-09:10:05EDT x86pc x86_64
control
errors
policy
request
unused
```

`mkqnximage` refuses to build in a directory that already holds other files unless you add `--force`, so run it in an empty `~/cl-qemu` before copying the sources in.

---

## Get the code and cross-compile it
Duration: 5:00

The sources are in this repository under `docs/codelab/src/`. There are six short C files, a shared header, a Makefile and a scenario script.

```bash
cd ~/cl-qemu
cp -r <path-to-repo>/docs/codelab/src cl && cd cl
make                                  # qcc -Vgcc_ntox86_64 for each program
file loop                             # should say: ELF 64-bit ... x86-64
ssh root@$TARGET 'mkdir -p /data/cl'
scp odo wheel loop display hog rogue scenario.sh root@$TARGET:/data/cl/
```

> aside positive
>
> Building for a Raspberry Pi 5 instead? Run `make clean && make VARIANT=gcc_ntoaarch64le`.

**OBSERVED** (host Linux, QNX SDP 8.0 qcc 12.2.0, 2026-12-15; the same build also passes with `make CFLAGS="-O2 -Wall -Werror -std=gnu11"`):

```
qcc -Vgcc_ntox86_64 -O2 -Wall -std=gnu11 -o odo odo.c
qcc -Vgcc_ntox86_64 -O2 -Wall -std=gnu11 -o wheel wheel.c
qcc -Vgcc_ntox86_64 -O2 -Wall -std=gnu11 -o loop loop.c
qcc -Vgcc_ntox86_64 -O2 -Wall -std=gnu11 -o display display.c
qcc -Vgcc_ntox86_64 -O2 -Wall -std=gnu11 -o hog hog.c
qcc -Vgcc_ntox86_64 -O2 -Wall -std=gnu11 -o rogue rogue.c
loop: ELF 64-bit LSB pie executable, x86-64, version 1 (SYSV), dynamically linked, interpreter /usr/lib/ldqnx-64.so.2, BuildID[md5/uuid]=..., with debug_info, not stripped
```

---

## A resource manager that counts pulses
Duration: 10:00

`odo.c` registers `/dev/odo` and handles two things.

**1. Pulses from the wheel.** A pulse is a small message that never blocks the sender, and each one carries a sequence number. If a number is skipped, the gap is counted, so a lost pulse is *known* rather than silently missing:

```c
static int on_tick(message_context_t *ctp, int code, unsigned flags, void *h)
{
    uint32_t seq = (uint32_t)ctp->msg->pulse.value.sival_int;
    /* seq 0 = a new wheel run started; only count gaps within one run */
    if (odo.ticks > 0 && seq != 0 && seq != odo.last_seq + 1)
        odo.gaps += (uint32_t)(seq - odo.last_seq - 1);
    odo.last_seq = seq;
    odo.ticks++;
    odo.t_last_ns = cl_now_ns();
    return 0;
}
...
pulse_attach(dpp, 0, CL_PULSE_TICK, on_tick, NULL);
```

**2. A custom `devctl()`** that returns the odometer state to a client:

```c
#define DCMD_CL_ODO_GET __DIOF(_DCMD_MISC, 0x51, cl_odo_t)

static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, iofunc_ocb_t *ocb)
{
    int status = iofunc_devctl_default(ctp, msg, ocb);
    if (status != _RESMGR_DEFAULT) return status;
    if (msg->i.dcmd != DCMD_CL_ODO_GET) return ENOSYS;
    cl_odo_t *out = _DEVCTL_DATA(msg->o);
    *out = odo;
    memset(&msg->o, 0, sizeof msg->o);
    msg->o.nbytes = sizeof *out;
    return _RESMGR_PTR(ctp, &msg->o, sizeof msg->o + sizeof *out);
}
```

Look at what is *not* in the code: no locks and no threads. `odo` is single-threaded, so pulses and `devctl()` requests are handled one at a time, in priority order.

Start it, then start the wheel. In **terminal A**:

```bash
ssh root@$TARGET
cd /data/cl
./odo &
ls -l /dev/odo
./wheel -t 5          # 5 s of pulses at FIFO 55, one every 2 ms
```

**OBSERVED** (QNX 8.0 on QEMU x86_64, 2 vCPU, KVM, 2026-12-15):

```
odo: serving /dev/odo (inherited priority)
crw-rw-rw-  1 root root 0,   1 2026-12-15 10:13 /dev/odo
wheel: sent 2500 pulses (SIMULATED axle sensor)
```

Each `wheel` run numbers its pulses from 0, so `odo` treats sequence 0 as the start of a new run and does not count it as a gap.

---

## A 50 ms supervision loop driven by a timer pulse
Duration: 10:00

`loop.c` raises itself to `SCHED_FIFO` priority 50. It then creates a timer that sends a pulse to its own channel every 50 ms:

```c
int chid = ChannelCreate(0);
int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
SIGEV_PULSE_INIT(&ev, coid, prio, CL_PULSE_CYCLE, 0);
timer_create(CLOCK_MONOTONIC, &ev, &tid);
timer_settime(tid, TIMER_ABSTIME, &its, NULL);      /* first expiry t0 + 50 ms */
```

Each cycle does four things:

1. It waits for the pulse.
2. It measures **lateness**: how far past its scheduled time the cycle woke up.
3. It reads the odometer:
   ```c
   devctl(fd, DCMD_CL_ODO_GET, &od, sizeof od, NULL);
   ```
4. It publishes its status to shared memory, protected by a seqlock.

If cycles were skipped entirely, the loop counts them as **missed**. It also records the longest gap between two cycles (**max_gap**, ideally 50 ms).

**Priority inheritance.** `devctl()` is a QNX *message*, and the client stays blocked until `odo` replies. `odo` was started at the shell's default priority (10). When the loop's message arrives, the kernel runs `odo` at the **sender's** priority (50). Wheel pulses likewise carry priority 55. Load at priority 40 therefore cannot delay `odo` while it is doing work for higher-priority clients. You will test this claim below, and turn it off in the challenge.

In **terminal A** (`odo` still running):

```bash
./wheel -t 25 &
./loop -n 200 -v      # 10 s, prints every 20th cycle
```

In **terminal B**:

```bash
ssh root@$TARGET /data/cl/display
```

When `loop` finishes, press **Ctrl-C** in terminal B. The display keeps showing the last frame until you do.

**OBSERVED** (QNX 8.0 on QEMU x86_64, 2 vCPU, KVM, 2026-12-15; `odo` had already counted the 2,500 pulses of the previous step):

```
loop[iso] cycle 20 late 1.05 ms
loop[iso] cycle 40 late 1.05 ms
...
loop[iso] cycle 200 late 0.97 ms
loop[iso]: cycles=200 missed=0 late_p50=1.06 ms late_p99=1.13 ms late_max=1.14 ms max_gap=51.1 ms
loop[iso]: odo ticks=7500 gaps=0
```

Terminal B (the display redraws every 200 ms, so the cycle count goes up by about 4 per line):

```
display: cycle    30  late   1.05 ms  max   1.12 ms  ticks    3250  gaps 0  missed 0
display: cycle    34  late   1.05 ms  max   1.12 ms  ticks    3350  gaps 0  missed 0
```

`ticks` is the 2,500 pulses from the previous step plus the pulses sent so far, so expect a value close to, but not exactly, 7,500.

Lateness stayed at about one clock tick (the default QNX tick is about 1 ms). Your numbers will differ; write down what you see.

---

## Break everything except the loop
Duration: 10:00

The loop must not care what happens to the display. Wait until the previous `wheel` has finished, restart `odo` so its count starts from zero, and start a long run in **terminal A**:

```bash
slay odo; ./odo &
./wheel -t 55 &
./loop -n 1200       # 60 s
```

While it runs, do the following in **terminal B**:

```bash
ssh root@$TARGET             # if terminal B is not already logged in
/data/cl/display &           # watch it for a few seconds
kill -STOP %1                # freeze the display
kill -CONT %1                # ...and let it run again
kill -9 %1                   # kill it outright
/data/cl/hog -p 40 -t 10     # saturate every CPU for 10 s
```

The display keeps printing while you type; just type the next command and press Enter.

While `hog` runs, this ssh session (priority 10) stops responding. That is expected: the shell is below the hog. It recovers by itself after 10 s.

**OBSERVED** (QNX 8.0 on QEMU x86_64, 2 vCPU, KVM, 2026-12-15; terminal B's actions were scripted with process ids instead of `%1`, with timestamps added):

```
10:16:32 display running: 20 frames so far
10:16:32 kill -STOP display
10:16:35 frames while stopped: 0
10:16:35 kill -CONT display
10:16:38 frames after CONT (3 s): 15
10:16:39 kill -9 display; alive? 0
10:16:39 ./hog -p 40 -t 10
hog: 2 spinner(s) at FIFO 40 for 10 s
hog: done
10:16:49 hog returned
```

Terminal A, at the end:

```
loop[iso]: cycles=1200 missed=0 late_p50=0.85 ms late_p99=0.90 ms late_max=0.92 ms max_gap=50.8 ms
loop[iso]: odo ticks=27500 gaps=0
wheel: sent 27500 pulses (SIMULATED axle sensor)
```

`ticks` equals 55 s × 500 pulses/s = 27,500, the number `wheel` reports sending, and no pulses are missing. The loop runs at 50, above the hog; the wheel at 55, above the hog; and `odo` borrows their priorities whenever it works for them.

---

## Compare: the same interference against a sequential loop
Duration: 10:00

Many older designs run one loop that does everything in turn: read the sensor, supervise, *then update the display and wait until it is done*. Here `loop -m seq` does exactly that. After each cycle it sends a frame to the display with `MsgSend()` and waits for the reply.

`scenario.sh` applies identical interference to either design:

| Time | Event |
|---|---|
| t = 5 s | freeze the display for 3 s |
| t = 12 s | kill the display |
| t = 15 s | 10 s of CPU hog |

The loop runs 600 cycles (30 s) and the wheel runs for 25 s.

```bash
slay odo; cd /data/cl
./scenario.sh iso
./scenario.sh seq
```

**OBSERVED** (QNX 8.0 on QEMU x86_64, 2 vCPU, KVM, 2026-12-15):

```
scenario[iso]: t=5  stall display (SIGSTOP)
scenario[iso]: t=8  resume display (SIGCONT)
scenario[iso]: t=12 kill display (SIGKILL)
scenario[iso]: t=15 CPU hog for 10 s
hog: 2 spinner(s) at FIFO 40 for 10 s
wheel: sent 12500 pulses (SIMULATED axle sensor)
hog: done
loop[iso]: cycles=600 missed=0 late_p50=0.25 ms late_p99=0.33 ms late_max=0.38 ms max_gap=50.3 ms
loop[iso]: odo ticks=12500 gaps=0

scenario[seq]: t=5  stall display (SIGSTOP)
scenario[seq]: t=8  resume display (SIGCONT)
scenario[seq]: t=12 kill display (SIGKILL)
loop: display gone: Bad file descriptor
scenario[seq]: t=15 CPU hog for 10 s
hog: 2 spinner(s) at FIFO 40 for 10 s
wheel: sent 12500 pulses (SIMULATED axle sensor)
hog: done
loop[seq]: cycles=542 missed=58 late_p50=0.33 ms late_p99=0.39 ms late_max=6.88 ms max_gap=2956.5 ms
loop[seq]: odo ticks=12500 gaps=0
```

A separate `ssh ... true` started during the hog took 7.4 s to return in both runs: the shell waited for the hog to finish.

Our numbers from that run, then fill in your own:

| | iso (ours) | seq (ours) | iso (yours) | seq (yours) |
|---|---|---|---|---|
| missed cycles | 0 | 58 | | |
| max gap between cycles | 50.3 ms | 2956.5 ms | | |
| lateness p99 / max | 0.33 / 0.38 ms | 0.39 / 6.88 ms | | |
| pulses sent / counted / gaps | 12500 / 12500 / 0 | 12500 / 12500 / 0 | | |

**Reading the result.**

- In `seq` mode, while the display was frozen the loop sat blocked in `MsgSend()`, so for about 3 s nobody supervised the train. At 160 km/h a train covers about 133 m in 3 s.
- The pulses were still counted, because `odo` is a separate process. But nothing acted on them.
- Killing the display does not hang the sequential loop: `MsgSend()` fails and the loop carries on. A stalled display is the dangerous case, not a dead one.

---

## Confine an untrusted process with secpol
Duration: 15:00

`rogue` opens `/dev/odo` and injects 1,000 fake pulses. If that works, the odometry is corrupted. You will give every process a **security type** and restrict `rogue_t` to only what it was seen to need.

**1. Learn.** The image is in `--secpol=open` mode, so `secpolgenerate` is recording. Run the healthy system with types. Run `rogue` only in its harmless dry-run mode, so the recorded policy never contains a rule letting `rogue_t` reach `odo_t`. In **terminal A**:

```bash
cd /data/cl
on -T odo_t ./odo &
sleep 1
on -T display_t ./display > /tmp/d.log &
on -T wheel_t ./wheel -t 5 &
on -T loop_t ./loop -n 100
on -T rogue_t ./rogue -n
slay odo display
cat /dev/secpolgenerate/policy > /data/cl/cl.policy
```

**2. Inspect the recorded policy** on the host:

```bash
cd ~/cl-qemu
scp root@$TARGET:/data/cl/cl.policy .
grep -n -E 'rogue_t|odo_t' cl.policy
sed -n '/Rules for type rogue_t/,/^};/p' cl.policy   # must not list channel_connect:odo_t
```

The `grep` shows `channel_connect:odo_t` on bare lines without the owning type; the `sed` prints only the `rogue_t` rules so you can check them directly.

**OBSERVED** (QNX 8.0 on QEMU x86_64, `--secpol=open`, 2026-12-15). The learning run printed:

```
odo: serving /dev/odo (inherited priority)
loop[iso]: cycles=100 missed=0 late_p50=0.37 ms late_p99=0.40 ms late_max=0.40 ms max_gap=50.3 ms
loop[iso]: odo ticks=2500 gaps=0
rogue: dry run, not touching /dev/odo
wheel: sent 2500 pulses (SIMULATED axle sensor)
```

The recorded policy was 525 lines in our run; yours will be about 500 lines, and the exact count varies. The `grep` and the rules it points to:

```
33:type odo_t;
40:type rogue_t;
...
allow loop_t self:ability {
    prot_exec
    map_fixed
    public_channel
    channel_connect:odo_t
};
...
allow_attach odo_t {
    /dev/odo
};
...
allow rogue_t self:ability {
    prot_exec
    map_fixed
};
...
allow wheel_t self:ability {
    prot_exec
    map_fixed
    public_channel
    channel_connect:odo_t
};
```

`loop_t` and `wheel_t` may connect to `odo_t` (`channel_connect:odo_t`). The `rogue_t` rules must **not** contain `channel_connect:odo_t`. If they do, delete that line.

**3. Restrict `rogue_t`.** Rebuild the image with this policy as its base, restart it, then mark `rogue_t` as restricted. All other types stay unrestricted.

```bash
mkqnximage --stop
mkqnximage --policy=$HOME/cl-qemu/cl.policy --build
mkqnximage --run=-h
export TARGET=$(mkqnximage --getip); ssh-keygen -R $TARGET
ssh root@$TARGET 'ls /data/cl || mkdir -p /data/cl'
cd ~/cl-qemu/cl && scp odo wheel loop display hog rogue scenario.sh root@$TARGET:/data/cl/ && cd ..   # the rebuild empties /data
ssh root@$TARGET 'echo "type rogue_t restricted" >> /data/var/secpol/config; sync'
mkqnximage --stop && mkqnximage --run=-h   # restart so secpolgenerate rereads its config
```

> aside positive
>
> **No bridge?** Replace the block with: `ssh -p 10022 root@127.0.0.1 sync; kill $(cat output/qemu.pid)`;
> `mkqnximage --policy=$HOME/cl-qemu/cl.policy --build`; start QEMU with the command from the first
> step; `ssh-keygen -R '[127.0.0.1]:10022'`; then the `ssh`/`scp` lines with `-p 10022`/`-P 10022`;
> to restart, repeat sync, kill and the QEMU command.

In our run the rebuild emptied `/data/cl`, so we copied the binaries again. `/data/var/secpol/config` then read:

```
option unrestricted
option deny_read_exec
# By default allow console to do anything
type console_t unrestricted
type rogue_t restricted
```

**4. Watch the denial.** In **terminal A**:

```bash
ssh root@$TARGET
cd /data/cl
on -T odo_t ./odo &
on -T rogue_t ./rogue
on -T loop_t ./loop -n 20          # legitimate client: still works
cat /dev/secpolgenerate/errors
```

**OBSERVED** (QNX 8.0 on QEMU x86_64, `--secpol=open` image rebuilt with `cl.policy`, `rogue_t` restricted, 2026-12-15):

```
odo: serving /dev/odo (inherited priority)
rogue: open /dev/odo failed: Operation not permitted
loop[iso]: cycles=20 missed=0 late_p50=0.66 ms late_p99=0.66 ms late_max=0.66 ms max_gap=50.7 ms
loop[iso]: odo ticks=0 gaps=0
# This file represents errors that have been encountered.  These errors might be
...
2026-12-15 10:21:46 rogue (pid:938006 type:rogue_t) failed to use ability channel_connect:odo_t as root

# === Rules for type rogue_t ============
allow rogue_t self:ability {
    channel_connect:odo_t
};
```

`/dev/secpolgenerate/errors` names `rogue`, its type `rogue_t`, and the refused ability `channel_connect:odo_t`, and shows the rule that would have allowed it. (It also listed two `dumper` slog2 errors from boot, not shown.) `loop`, in type `loop_t`, still reads the odometer.

> aside negative
>
> We could not use `secpolmonitor` on this image. `secpolmonitor -v` prints
> `Nothing to do, none of the options -a, -p or -u were specified`, and `secpolmonitor -v -a`
> prints `trace system is in use by another program`, because `secpolgenerate` (running in
> `--secpol=open` mode) holds the trace system. Read `/dev/secpolgenerate/errors` instead.

The kernel refused the connection, so `rogue` never got to send a single pulse. In this mode only `rogue_t` is held to the policy. A production image would boot with `--secpol=secure` and hold *every* type to a reviewed policy; see QNX's [security policy tutorial](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/setup_security_types.html).

---

## Reset
Duration: 2:00

On the target:

```bash
for p in odo wheel loop display hog rogue; do slay $p; done
rm -f /dev/shmem/cl_status /tmp/d.log /tmp/cl_display.log
```

`slay` reports `Unable to find process` for programs that already exited; that is harmless.

On the host:

```bash
cd ~/cl-qemu
mkqnximage --stop                                   # stop the VM
mkqnximage --secpol=no --policy=none --build        # back to an image without policies
mkqnximage --wipe                                   # or delete everything and start again
```

No bridge: stop with `ssh -p 10022 root@127.0.0.1 sync; kill $(cat output/qemu.pid)`.

---

## Troubleshooting
Duration: 3:00

**`qcc` fails with a licence error, or `mkqnximage` refuses to run**

- Your licence is not deployed. Open QNX Software Center, go to *Manage licenses*, and deploy it. Then open a new shell and `source ~/qnx800/qnxsdp-env.sh` again.

**`qcc: command not found`, or `cc1: not found`**

- The environment is not sourced in this shell. Run `source ~/qnx800/qnxsdp-env.sh`.
- `qcc -V` lists the variants your SDP provides. Use `gcc_ntox86_64` for QEMU x86_64 and `gcc_ntoaarch64le` for the Pi.

**`mkqnximage --getip` never returns**

- Check `output/qemu.out` for the console log.
- On Linux, QEMU networking needs the bridge helper set up as in QNX's QEMU guide.

**ssh asks for a password**

- The image was built without `--ssh-ident`, or with a different key. Rebuild with `--ssh-ident=$HOME/.ssh/id_ed25519.pub`.
- If your `mkqnximage` expects the private key path instead, pass `$HOME/.ssh/id_ed25519`.
- QNX documents the image's default accounts. Do not use them anywhere except a throwaway VM.

**`WARNING: REMOTE HOST IDENTIFICATION HAS CHANGED`**

- The image was rebuilt. Run `ssh-keygen -R $TARGET` (no bridge: `ssh-keygen -R '[127.0.0.1]:10022'`).

**`WARNING: connection is not using a post-quantum key exchange algorithm`**

- Printed by OpenSSH 10+ clients. It is harmless for this local VM.

**`loop: cannot set FIFO 50`**

- Run as root.

**`loop: name_open cl_display`**

- In `seq` mode, start `display -m server` first. `scenario.sh` does this for you.

**`/dev/secpolgenerate` is missing**

- The image was built without security policies. Check with `mkqnximage --options | grep -i secpol`.
- If your `mkqnximage` rejects `--secpol=open`, run `mkqnximage --help=secpol` and use the policy-generation value it lists.

**`rogue` still connects**

- Either the recorded `rogue_t` rules contain `channel_connect:odo_t` (you ran `rogue` without `-n` while learning), or `rogue_t restricted` was not read.
- Remove the rule, rebuild, check `/data/var/secpol/config` (run `sync` after editing it), and restart.

**`secpolmonitor`: `trace system is in use by another program`**

- In `--secpol=open` mode `secpolgenerate` holds the trace system. Read `/dev/secpolgenerate/errors` instead.
- `secpolmonitor` also needs one of `-a`, `-p` or `-u`.

**`rogue` cannot even start once restricted**

- Your recorded policy lacks something `rogue -n` needs. Check `/dev/secpolgenerate/errors`, re-run the learning step, and compare.

---

## Challenge
Duration: 10:00

1. **Switch priority inheritance off.**
   - Restart the odometer as `./odo -f`. Its channel is now created with `_NTO_CHF_FIXED_PRIORITY`, so `odo` always runs at its own priority (10).
   - Run `./scenario.sh iso` again.
   - What happens to `late_max`, `max_gap` and the pulse count while the hog runs? Why does the loop, at priority 50, now wait behind a process at priority 40?
2. **Change the timing.**
   - Change `CL_PERIOD_NS` in `cl_proto.h` to 10 ms, or run the wheel faster (`./wheel -u 500`).
   - Find the shortest period your target sustains with `missed=0` while the hog runs. Record the clock period (`pidin info` or `ClockPeriod()`), and explain the floor you hit.
3. **Make the legacy design honest.**
   - Move pulse counting *into* `loop -m seq`: receive the wheel's pulses on the loop's own channel instead of on `/dev/odo`.
   - Repeat the display freeze. Do you now lose pulses, or only delay them? What does `gaps` say?

---

## What you built, and where it leads
Duration: 2:00

You built:

- a resource manager with a pulse handler and a custom `devctl()`;
- a timer-pulse supervision loop at `SCHED_FIFO` priority;
- a measured comparison against a sequential design under identical interference;
- a secpol type that the kernel enforces.

These are the same mechanisms used by **LAST SIGNAL**, an onboard train-protection prototype that runs a vital supervisor next to a driver display and an advisory model on one QNX 8.0 computer (`../SPEC.md`).

Why the timing matters in rail is summarised in `../IMPACT.md` §4:

- ETCS gives the onboard unit under 1 s to order the emergency brake.
- The braking curve is computed from a position whose error bound assumes no pulse was lost.

References:

- [Resource managers (Getting Started with QNX)](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.getting_started/topic/s1_resmgr.html)
- [`timer_create()`](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/t/timer_create.html)
- [`pulse_attach()`](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/p/pulse_attach.html)
- [`ChannelCreate()` flags](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/c/channelcreate.html)
- [`mkqnximage`](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.utilities/topic/m/mkqnximage.html)
- [mkqnximage secpol options](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/mkqnximage_secpol.html)
- [Security policy language](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/secpol_language.html)
- [`secpolgenerate`](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.utilities/topic/s/secpolgenerate.html)
- [`secpolmonitor`](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.utilities/topic/s/secpolmonitor.html)
