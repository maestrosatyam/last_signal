# Future work: GPIO odometry on Raspberry Pi 5 (QNX 8.0 quick-start image)

Design notes for a hardware odometry backend: `odo` counting axle-tick edges from a
GPIO input, and `plant` emitting ticks on a GPIO output, so the same programs can be
exercised with real I/O on a Raspberry Pi 5. **Not implemented in this release**; the
GPIO backend in `odo` is a stub. Items marked UNVERIFIED must be checked on the board.

## 1. Interface we target (verified from source and docs)
- Resource manager: `rpi_gpio`, mounted at `/dev/gpio`. Use the `msg` node for structured commands.
  - Source: https://gitlab.com/qnx/projects/rpi-gpio at commit `880d66fe`. The files that matter are `resmgr/main.c` (msg_gpio), `resmgr/event.c` (IST and event delivery) and `resmgr/rp1_gpio.c` (the Pi 5 RP1 backend, IRQ 160).
  - Docs: qnxeverywhere `…/qsti/qnxos_on_rpi.html` §Resource managers.
- Header: `<sys/rpi_gpio.h>`, from `rpi-gpio/resmgr/public/sys/rpi_gpio.h`.
  - **Do not copy it into this repo.** It carries a QNX licence header.
  - Build with `-I$(RPI_GPIO_INC)`, where `RPI_GPIO_INC` points at a clone outside the repo, or at SDP if SDP ships it (UNVERIFIED).
  - Add to `odo/module.mk`: `odo_CFLAGS += $(if $(RPI_GPIO_INC),-I$(RPI_GPIO_INC) -DLS_HAVE_RPI_GPIO)`.
  - Keep the GPIO code under `#ifdef LS_HAVE_RPI_GPIO`, so host and x86_64 builds stay unchanged and `-b gpio` keeps its "not built in" error there.
- Messages: send `MsgSend(fd, &m, sizeof m, &m, sizeof m)` to the fd from `open("/dev/gpio/msg", O_RDWR)`, with `m.hdr.type=_IO_MSG` and `m.hdr.mgrid=RPI_GPIO_IOMGR`.

| subtype | struct | value | reply |
|---|---|---|---|
| `RPI_GPIO_SET_SELECT` | `rpi_gpio_msg_t` | `RPI_GPIO_FUNC_IN` (0) / `RPI_GPIO_FUNC_OUT` (1) | previous function |
| `RPI_GPIO_PUD` | `rpi_gpio_msg_t` | `RPI_GPIO_PUD_DOWN` (1) | none (EINVAL on bad value) |
| `RPI_GPIO_WRITE` | `rpi_gpio_msg_t` | 0/1. **ENXIO unless the pin is FUNC_OUT** | none |
| `RPI_GPIO_READ` | `rpi_gpio_msg_t` | n/a. Needs the fd opened readable; ENXIO if the pin is an output | level in `value` |
| `RPI_GPIO_ADD_EVENT` | `rpi_gpio_event_t` `{gpio, detect, event, match, reserved}` | `detect = RPI_EVENT_EDGE_RISING \| RPI_EVENT_EDGE_FALLING`; `match = 1` | EOK; events follow asynchronously |

Server behaviour that matters (from `event.c`/`main.c`):
1. **One client per GPIO.** A second registrant gets `EBUSY`. Events are removed when the client **closes the fd**, so odo keeps `gpio_fd` open for its lifetime.
2. GPIO numbers are **BCM 0–27** (`RPI_GPIO_NUM 28`). `>= 28` gets `ERANGE`.
3. The IST runs at **priority 200** (`-p` option; QSTI pidin shows `200r INTR`). It does `InterruptWait`, scans the 28 GPIOs, and for each latched GPIO calls `MsgDeliverEvent(stored rcvid, &event)`.
   - It sets `sival_int = +gpio` if the pin reads high after the edge and `-gpio` if it reads low.
   - **Two edges on one GPIO before the IST services the latch are counted once.** That is a hardware/IST coalescing loss, and §3 below detects it.
4. QNX 8.0: delivery to rcvid > 0 **requires a secure event**. The client must `MsgRegisterEvent(&ev, gpio_fd)` before sending `ADD_EVENT` (MsgDeliverEvent docs, 8.0). The server's ±gpio value only reaches us if the event is marked updateable (`SIGEV_MAKE_UPDATEABLE`; MsgRegisterEvent docs).
5. Node permissions are 0660, owned by `rpi_gpio`'s `-u` uid/gid. The Pi 4 CTI uses `-u 522:522`, and group `gpio` contains `qnxuser`. On the Pi 5 QSTI this is UNVERIFIED; check with `ls -l /dev/gpio; id`.

## 2. Pins (header-safe pair, no alternate function in use on the QSTI)
| Role | BCM | Physical pin | Config |
|---|---|---|---|
| Tick OUT (plant) | **GPIO 17** | **11** | FUNC_OUT, driven low at start and stop |
| Tick IN (odo) | **GPIO 27** | **13** | FUNC_IN, **pull-down**, both edges |
| EB lamp (brake, optional) | GPIO 22 | 15 (GND on 14) | FUNC_OUT |

Avoided pins:
- 0/1 (HAT ID EEPROM);
- 2/3 (I2C, external pull-ups);
- 7–11 (SPI0);
- 14/15 (serial console, pins 8/10);
- 12/13/18/19 (hardware PWM).

**Order:** odo configures GPIO 27 as input *before* anything configures GPIO 17 as output. Nothing ever sets GPIO 27 as an output (two drivers on one wire).

## 3. odo `-b gpio` (event backend): replaces `gpio_backend_start()`
```c
/* ls_proto.h (vital owner): new private pulse code */
LS_PULSE_GPIO_EDGE = 6,   /* rpi_gpio IST -> odo; value = +/-gpio (level after edge) */

static int gpio_fd = -1;  static uint32_t gpio_seq;  static int last_level = -1;
static uint64_t parity_anomalies;

static int gpio_msg(unsigned sub, unsigned gpio, unsigned val, unsigned *out) {
    rpi_gpio_msg_t m = { .hdr.type=_IO_MSG, .hdr.subtype=sub, .hdr.mgrid=RPI_GPIO_IOMGR,
                         .gpio=gpio, .value=val };
    if (MsgSend(gpio_fd, &m, sizeof m, &m, sizeof m) == -1) return -1;
    if (out) *out = m.value;  return 0;
}

static int on_gpio_edge(message_context_t *ctp, int code, unsigned flags, void *h) {
    const uint64_t t_cap = ls_now_ns();                    /* first thing */
    const int v = ctp->msg->pulse.value.sival_int;         /* +27 high, -27 low */
    const int level = v > 0;
    if (last_level == level) parity_anomalies++;          /* >=1 edge coalesced/missed */
    last_level = level;
    count_tick(++gpio_seq, t_cap);                          /* existing path */
    return 0;
}

static int gpio_backend_start(dispatch_t *dpp, unsigned in_gpio) {
    gpio_fd = open("/dev/gpio/msg", O_RDWR);                   /* keep open forever */
    if (gpio_fd == -1) { perror("odo: open /dev/gpio/msg"); return -1; }
    if (gpio_msg(RPI_GPIO_SET_SELECT, in_gpio, RPI_GPIO_FUNC_IN, NULL) == -1 ||
        gpio_msg(RPI_GPIO_PUD, in_gpio, RPI_GPIO_PUD_DOWN, NULL) == -1) { perror("odo: gpio cfg"); return -1; }
    unsigned lvl; if (gpio_msg(RPI_GPIO_READ, in_gpio, 0, &lvl) == 0) last_level = (int)lvl;
    if (pulse_attach(dpp, 0, LS_PULSE_GPIO_EDGE, on_gpio_edge, NULL) == -1) return -1;
    const int self = message_connect(dpp, MSG_FLAG_SIDE_CHANNEL);   /* coid to our own channel */
    if (self == -1) { perror("odo: message_connect"); return -1; }
    rpi_gpio_event_t e = { .hdr.type=_IO_MSG, .hdr.subtype=RPI_GPIO_ADD_EVENT,
        .hdr.mgrid=RPI_GPIO_IOMGR, .gpio=in_gpio,
        .detect=RPI_EVENT_EDGE_RISING|RPI_EVENT_EDGE_FALLING, .match=1 };
    SIGEV_PULSE_INIT(&e.event, self, LS_PRIO_ODO, LS_PULSE_GPIO_EDGE, (int)in_gpio);
    SIGEV_MAKE_UPDATEABLE(&e.event);                    /* let server supply +/-gpio */
    if (MsgRegisterEvent(&e.event, gpio_fd) == -1) { perror("odo: MsgRegisterEvent"); return -1; }
    if (MsgSend(gpio_fd, &e, sizeof e, NULL, 0) == -1) { perror("odo: RPI_GPIO_ADD_EVENT"); return -1; }
    return 0;
}
```
Notes for the implementer:
- **Pulse priority is explicit (`LS_PRIO_ODO`, 55), not `SIGEV_PULSE_PRIO_INHERIT`.** QNX samples use -1. With -1 the pulse would arrive at the IST's priority 200 and odo's dispatch thread would run above everything.
- **Gaps cannot be seen in this mode** because the sequence is local. Set a mode flag so that:
  - odo's trace/`ls_odo_t` report tick gaps as *n/a* (e.g. a `-1` sentinel agreed in `ls_proto.h`);
  - `parity_anomalies` is reported instead, e.g. `LS_TR_TICK b[2]` in GPIO mode. The vital owner decides the field and must document it.
- **With toggle encoding (§4), a parity anomaly means ≥ 1 edge pair was coalesced.** It is a lower bound on misses. The authoritative loss figure is plant-emitted N vs odo-counted M.
- `t_emit` lookup:
  - keep `slot[gpio_seq & mask]` with `slot->seq == gpio_seq`;
  - **also require `0 <= t_cap − t_emit < 2 ms`** (half the 300 km/h period); otherwise log `t_emit = 0` and count `t_emit_unmatched`.
  - After any miss the local seq misaligns, every later lookup fails the window, and that is visible rather than silently wrong.
- Add a CLI option: `odo -b gpio [-g IN_GPIO]` (default 27). Print `odo: gpio backend (REAL GPIO input BCM 27, edge events via rpi_gpio)`. The startup line currently says "SIMULATED test bench input" for every backend; make it backend-specific.
- The parity check relies on the server-updated ±gpio value. If R0 shows every pulse carrying the registered value unchanged (always `+27`), the updateable path is not honoured. In that case disable the parity counter and report it as n/a, instead of reporting a 50% anomaly rate.
- Error policy: any setup failure exits non-zero with the errno. **Do not fall back silently to polling.**

### Polling fallback `odo -b gpio-poll [-P period_us|busy]`
Use this only if R0 shows that event delivery does not work.
- A second thread at SCHED_FIFO `LS_PRIO_ODO` loops: `RPI_GPIO_READ`; on a level change, `count_tick(++gpio_seq, ls_now_ns())`; then `clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, next += period)`. The default period is 1000 µs. The tick period (`ClockPeriod`) is UNVERIFIED; record it.
- `count_tick` and the devctl handler then run on two threads. Either wrap `est` in a mutex or have the poll thread `MsgSendPulse` to odo's own channel, which keeps the single-threaded design. **Prefer the pulse.**
- Label the backend `gpio-poll` in the start event and trace. Its miss rate is measured, never assumed zero.

## 4. plant `--tick-out gpio:<bcm>` (platform engineer)
- **Encoding: one tick = one level toggle** of GPIO 17. Each level then lasts a full tick period: 5.6 ms at 160 km/h, 3.0 ms at 300 km/h. That doubles the margin for both IST coalescing and the poll fallback, and halves the write count.
- At start:
  1. `open("/dev/gpio/msg", O_RDWR)`;
  2. `SET_SELECT FUNC_OUT`;
  3. `WRITE 0`;
  4. sleep 100 ms (settle), then begin.
- The harness also resets the line before every run.
- Emit in `send_tick()`, which runs on the physics thread at prio 60: write the tickstamp slot `{seq, t_emit = ls_now_ns()}` **before** `WRITE level^1`. Stamping before the write makes the latency include the write path (conservative). No `LS_PULSE_TICK` is sent in this mode, and `/dev/odo` is not opened for pulses.
- Each `WRITE` is a synchronous MsgSend to `rpi_gpio`. Its main thread is 10r, but it receives at the sender's priority through priority inheritance. Expect a few µs (UNVERIFIED). Count failures in `tick_send_fail`.
- At stop or SIGTERM: if the level is 1, emit one final toggle and **count it in N** (odo will count it), then leave the pin low. Print `plant: stop … ticks=N tick_send_fail=F` as today.
- Constant-speed bench scenario: `--scenario cruise --speed-kmh 160|300` holds speed with no signals, so the tick rate is fixed. Ticks are quantized to the 1 kHz step: 5/6 ms intervals at 160, 3 ms at 300. **Label it SIMULATED TRACK / TEST BENCH.**

## 5. Stand-alone probe `gpioloop` (optional, ~120 lines; whoever owns `tools/`)
Run this first on the board, independent of odo and plant, to get the edge-event verdict in minutes.
- An emitter thread (FIFO 60) toggles GPIO 17 at R Hz from an absolute timer. A receiver thread (FIFO 55) gets the registered edge pulse on GPIO 27, using the same calls as §3.
- It prints emitted, received, parity anomalies and latency p50/p99/max (`t_cap − t_before_write`), with `-m event|poll`, `-r 178|333` and `-d seconds`.
- Its output goes verbatim to `evidence/pi/<session>/R0_*.txt`.

## 6. seqloop (condition A) on the Pi (vital owner's call)
If implemented, seqloop registers the same edge event on its own channel. Pulses queue while its loop is busy, so counts should survive, but **capture timestamps are taken when the loop gets round to them**. The A-vs-B difference then shows up as capture latency, not loss. Report it that way. If seqloop gets no GPIO backend, R4 is skipped and the claim is B/C only.

## 7. Verification checklist on the board (before trusting any number)
1. `ls -l /dev/gpio` shows `msg` with group rw for `qnxuser`.
2. The wire check passes.
3. `gpioloop -m event -r 178 -d 30` gives received == emitted, or the miss is explained.
4. `pidin -p odo` shows priority 55f. The pulse-handler priority is visible in `pidin` while it runs.
5. A second `odo -b gpio` instance fails with `EBUSY` (proves the one-client rule, so no stale registrant is stealing events).
