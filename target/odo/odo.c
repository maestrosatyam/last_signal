/* LAST SIGNAL — odo: resource manager at /dev/odo (QNX 8.0).
 *
 * Counts axle ticks and serves position/speed with devctl(DCMD_LS_ODO_GET).
 * Single-threaded dispatch loop (no locks needed): tick pulses and devctl
 * requests are serialised by the channel, and QNX priority inheritance runs
 * each request at the sender's priority (enforcer 50, plant tick pulses 55).
 *
 * BACKENDS
 *   -b sim  (default) SIMULATED test bench: the plant delivers one pulse per
 *           axle tick, code LS_PULSE_TICK, value = tick sequence (low 32 bits).
 *           HOW THE PLANT REACHES THIS CHANNEL: a QNX file descriptor IS a
 *           connection id to the resource manager's channel, so the plant does
 *               int coid = open(LS_PATH_ODO, O_RDONLY);
 *               MsgSendPulse(coid, LS_PRIO_ODO, LS_PULSE_TICK, (int)seq);
 *           No name_attach is needed. (Different user id -> the plant needs
 *           PROCMGR_AID_CONNECTION; see MsgSendPulse() docs.) Optionally the
 *           plant writes emit stamps to LS_SHM_TICKSTAMP before each pulse.
 *   -b gpio NOT IMPLEMENTED. Exits with an error. See gpio_backend_start().
 *
 * TRACE: one LS_TR_TICK record per accepted tick into /ls_ring_ticks.
 * SNAPSHOT: ls_odo_t published to LS_SHM_ODO (seqlock) on every tick and on a
 * LS_ODO_PUB_NS timer, for /dev/brake's non-blocking standstill check.
 * No stderr output after start-up (vital path).
 *
 * Usage: odo [-b sim|gpio] [-p prio] [-r ring_capacity] [-v]
 */
#include <sys/iofunc.h>      /* before <sys/dispatch.h>: defines RESMGR_OCB_T (review B1) */
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <sys/stat.h>

#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "ls_proto.h"
#include "ls_ring.h"
#include "ls_rt.h"
#include "ls_time.h"
#include "odo_est.h"

static resmgr_connect_funcs_t connect_funcs;
static resmgr_io_funcs_t      io_funcs;
static iofunc_attr_t          dev_attr;

static ls_odo_est_t est;
static ls_ring_t   *ring_ticks;
static const ls_tickstamp_shm_t *stamps;
static uint64_t     stamps_next_try_ns;
static ls_odo_shm_t *odo_shm;

#define PULSE_PUBLISH 10      /* internal timer pulse code (not on the wire) */

static void publish(uint64_t now)
{
    if (!odo_shm) return;
    ls_odo_t o;
    ls_odo_fill(&est, now, &o);
    ls_odo_shm_publish(odo_shm, &o);
}

/* Map the plant's optional emit-stamp table; retried at most once per second
 * so a missing table never costs a syscall per tick. */
static const ls_tickstamp_shm_t *get_stamps(uint64_t now)
{
    if (stamps || now < stamps_next_try_ns) return stamps;
    stamps_next_try_ns = now + LS_NS_PER_S;
    const ls_tickstamp_shm_t *s = ls_rt_shm_open(LS_SHM_TICKSTAMP, sizeof *s, 1);
    if (s && (s->version != LS_PROTO_VERSION || s->slots != LS_TICKSTAMP_SLOTS)) {
        fprintf(stderr, "odo: %s has wrong version/slots; ignoring\n", LS_SHM_TICKSTAMP);
        s = NULL;   /* mapping intentionally leaked: one-off at start-up */
    }
    stamps = s;
    return stamps;
}

static void count_tick(uint32_t seq, uint64_t t_cap)
{
    const uint32_t adv = ls_odo_on_tick(&est, seq, t_cap);
    uint64_t t_emit = 0;
    const ls_tickstamp_shm_t *s = get_stamps(t_cap);
    if (s) {
        const ls_tickstamp_t *slot = &s->slot[seq & (LS_TICKSTAMP_SLOTS - 1u)];
        if (slot->seq == seq) t_emit = slot->t_emit_ns;
    }
    ls_rt_trace(ring_ticks, LS_TR_TICK, LS_SRC_ODO, seq, t_cap,
                (int64_t)t_emit, (int64_t)ls_odo_pos_mm(&est), (int64_t)est.ticks_rx,
                ls_odo_speed(&est, t_cap), (int32_t)adv, (int32_t)est.gaps,
                (int32_t)est.dups, 0);
    publish(t_cap);
}

static int on_publish(message_context_t *ctp, int code, unsigned flags, void *handle)
{
    (void)ctp; (void)code; (void)flags; (void)handle;
    publish(ls_now_ns());
    return 0;
}

/* pulse_attach() handler for LS_PULSE_TICK (sim backend). */
static int on_tick(message_context_t *ctp, int code, unsigned flags, void *handle)
{
    (void)code; (void)flags; (void)handle;
    const uint64_t t_cap = ls_now_ns();          /* capture stamp: first thing */
    count_tick((uint32_t)ctp->msg->pulse.value.sival_int, t_cap);
    return 0;
}

static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, iofunc_ocb_t *ocb)
{
    /* Our command first, so a dcmd value shared with a generic command can
     * never be swallowed by the default handler. */
    if (msg->i.dcmd != DCMD_LS_ODO_GET)
        return iofunc_devctl_default(ctp, msg, ocb);

    if (!(ocb->ioflag & _IO_FLAG_RD)) return EPERM;
    struct _io_devctl_reply *reply = (struct _io_devctl_reply *)ctp->msg;
    if (ctp->info.dstmsglen < (ssize_t)(sizeof(*reply) + sizeof(ls_odo_t))) return EINVAL;

    ls_odo_t o;
    ls_odo_fill(&est, ls_now_ns(), &o);
    /* The input has been fully consumed; the reply may overwrite ctp->msg. */
    memset(reply, 0, sizeof *reply);
    reply->nbytes = sizeof o;
    memcpy(_DEVCTL_DATA(*reply), &o, sizeof o);
    SETIOV(ctp->iov, reply, sizeof(*reply) + sizeof o);
    return _RESMGR_NPARTS(1);
}

/* ---- Raspberry Pi 5 GPIO backend: NOT IMPLEMENTED ------------------------------
 * TODO(pi5): verify, on the installed SDP 8.0 + rpi5 quick-start BSP, which GPIO
 * interface exists for the RP1 GPIO block before writing any code:
 *   - the BSP's GPIO resource manager / devctl interface (look for /dev/gpio*,
 *     the `gpio` / `rpi_gpio` utility and its public header in the BSP), and
 *   - whether an edge on the input pin can be delivered as a sigevent
 *     (InterruptAttachEvent() on the RP1 GPIO interrupt -> pulse to this
 *     channel; QNX 8.0 has no ISRs) or only polled.
 * The backend must call count_tick(local_seq++, ls_now_ns()) per rising edge.
 * Until that is verified on hardware this backend refuses to start. */
static int gpio_backend_start(dispatch_t *dpp)
{
    (void)dpp;
    fprintf(stderr, "odo: GPIO backend is NOT IMPLEMENTED (see TODO(pi5) in odo.c)\n");
    return -1;
}

static void usage(void)
{
    fprintf(stderr, "usage: odo [-b sim|gpio] [-p prio] [-r ring_capacity] [-v]\n");
    exit(EXIT_FAILURE);
}

int main(int argc, char **argv)
{
    const char *backend = "sim";
    int prio = LS_PRIO_ODO;
    unsigned ring_cap = LS_RING_DEFAULT_CAP;
    int c;
    while ((c = getopt(argc, argv, "b:p:r:v")) != -1) {
        switch (c) {
        case 'b': backend = optarg; break;
        case 'p': prio = atoi(optarg); break;
        case 'r': ring_cap = (unsigned)strtoul(optarg, NULL, 0); break;
        case 'v': break;   /* kept for compatibility; gaps are in the tick trace */
        default: usage();
        }
    }

    ls_rt_lock_memory();
    ls_odo_init(&est);
    const uint64_t nonce = ls_rt_boot_nonce();
    ring_ticks = ls_rt_ring_create(LS_RING_TICKS, ring_cap, nonce);
    if (!ring_ticks) fprintf(stderr, "odo: WARNING: no tick trace ring\n");
    odo_shm = ls_rt_shm_create(LS_SHM_ODO, sizeof(ls_odo_shm_t));
    if (!odo_shm) fprintf(stderr, "odo: WARNING: no %s (brake will refuse every release)\n", LS_SHM_ODO);

    dispatch_t *dpp = dispatch_create();
    if (!dpp) { perror("odo: dispatch_create"); return EXIT_FAILURE; }

    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof rattr);
    rattr.nparts_max = 1;
    rattr.msg_max_size = 2048;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_funcs);
    io_funcs.devctl = io_devctl;
    iofunc_attr_init(&dev_attr, S_IFCHR | 0666, NULL, NULL);

    if (!strcmp(backend, "sim")) {
        if (pulse_attach(dpp, 0, LS_PULSE_TICK, on_tick, NULL) == -1) {
            perror("odo: pulse_attach(LS_PULSE_TICK)");
            return EXIT_FAILURE;
        }
    } else if (!strcmp(backend, "gpio")) {
        if (gpio_backend_start(dpp) != 0) return EXIT_FAILURE;
    } else {
        usage();
    }

    if (pulse_attach(dpp, 0, PULSE_PUBLISH, on_publish, NULL) == -1) {
        perror("odo: pulse_attach(publish)");
        return EXIT_FAILURE;
    }
    if (resmgr_attach(dpp, &rattr, LS_PATH_ODO, _FTYPE_ANY, 0,
                      &connect_funcs, &io_funcs, &dev_attr) == -1) {
        perror("odo: resmgr_attach(" LS_PATH_ODO ")");
        return EXIT_FAILURE;
    }

    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    if (!ctp) { perror("odo: dispatch_context_alloc"); return EXIT_FAILURE; }
    const int self = message_connect(dpp, MSG_FLAG_SIDE_CHANNEL);
    if (self == -1) { perror("odo: message_connect"); return EXIT_FAILURE; }
    struct sigevent sev;
    SIGEV_PULSE_INIT(&sev, self, prio, PULSE_PUBLISH, 0);
    timer_t tid;
    if (timer_create(CLOCK_MONOTONIC, &sev, &tid) == -1) { perror("odo: timer_create"); return EXIT_FAILURE; }
    struct itimerspec its;
    its.it_value = ls_ns_to_ts(LS_ODO_PUB_NS);
    its.it_interval = its.it_value;
    if (timer_settime(tid, 0, &its, NULL) == -1) { perror("odo: timer_settime"); return EXIT_FAILURE; }
    publish(ls_now_ns());

    if (ls_rt_set_fifo(prio) != 0) return EXIT_FAILURE;      /* fail loudly (review m5) */
    ls_rt_trace(ring_ticks, LS_TR_EVENT, LS_SRC_ODO, 0, ls_now_ns(), LS_EV_START, getpid(), 0,
                0, 0, 0, 0, 0);
    fprintf(stderr, "odo: %s backend (SIMULATED test bench input), %s ready, prio %d\n",
            backend, LS_PATH_ODO, prio);

    for (;;) {
        dispatch_context_t *n = dispatch_block(ctp);
        if (!n) {
            if (errno == EINTR) continue;
            perror("odo: dispatch_block");
            return EXIT_FAILURE;
        }
        ctp = n;
        dispatch_handler(ctp);
    }
}
