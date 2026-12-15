/* LAST SIGNAL — brake: resource manager at /dev/brake (QNX 8.0).
 *
 * devctl(DCMD_LS_BRAKE_SET, ls_brake_cmd_t)    enforcer / vitalwd only (secpol)
 * devctl(DCMD_LS_BRAKE_GET) -> ls_brake_state_t
 *
 * Arbitration and the EB latch are the pure logic in common/brake_logic.c
 * (host-tested). START-UP IS LATCHED IN EB (reason STARTUP, review M3); -u
 * starts released and exists ONLY for the test-bench launch where the
 * SIMULATED train is already moving at t = 0 — a restart must never pass it.
 *
 * THE COMMAND PATH NEVER BLOCKS (review M1/M2/m1). The dispatch thread
 * (SCHED_FIFO 52) only:
 *   - reads the odometry snapshot LS_SHM_ODO with ONE seqlock attempt for the
 *     standstill check of a release (missing/torn/stale = not standstill);
 *   - sends LS_PULSE_ACTUATE to the actuator channel LS_NAME_PLANT_ACT with
 *     MsgSendPulse() (non-blocking), on every change and every
 *     LS_ACT_REFRESH_NS (the actuator's dead-man expects that refresh);
 *   - logs to the trace ring /ls_ring_ev_brake (never to stderr);
 *   - publishes its state to LS_SHM_BRAKE (seqlock, liveness for the bench).
 * A helper thread (SCHED_FIFO 21, below vital, above the stress load) does the
 * blocking work: name_open() of the actuator, name_close() of a dead
 * connection, and shm_open()/mmap() of LS_SHM_ODO. It hands results over with
 * atomics. If the actuator is absent the command is still accepted (state is
 * kept and re-sent once it connects).
 *
 * Usage: brake [-p prio] [-u] [-v]
 */
#include <sys/iofunc.h>      /* before <sys/dispatch.h>: defines RESMGR_OCB_T (review B1) */
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <sys/stat.h>

#include <devctl.h>
#include <errno.h>
#include <stddef.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "brake_logic.h"
#include "ls_proto.h"
#include "ls_ring.h"
#include "ls_rt.h"
#include "ls_seqlock.h"
#include "ls_time.h"
#include "odo_est.h"

#define PULSE_REFRESH  10      /* internal timer pulse code (not on the wire) */
#define HELPER_PRIO    21
#define HELPER_PERIOD_NS (100ull * LS_NS_PER_MS)

static resmgr_connect_funcs_t connect_funcs;
static resmgr_io_funcs_t      io_funcs;
static iofunc_attr_t          dev_attr;

static ls_brake_state_t st;
static ls_ring_t *ring_ev;
static uint32_t   ev_seq;

/* helper thread -> dispatch thread */
static int                 act_coid = -1;      /* __atomic; -1 = not connected */
static int                 act_dead = -1;      /* __atomic; coid for the helper to close */
static ls_odo_shm_t       *odo_shm;            /* __atomic pointer; NULL until mapped */

static ls_brake_shm_t *bshm;          /* liveness snapshot for the bench (LS_SHM_BRAKE) */

static void publish(void)
{
    if (!bshm) return;
    ls_brake_shm_t t;
    memset(&t, 0, sizeof t);
    t.version = LS_PROTO_VERSION;
    t.pid = (uint32_t)getpid();
    t.t_pub_ns = ls_now_ns();
    t.st = st;
    const size_t off = offsetof(ls_brake_shm_t, version);
    ls_seq_write(&bshm->seqlock, (char *)bshm + off, (const char *)&t + off, sizeof t - off);
}

static void event(int64_t code, int64_t a1, int64_t a2, int32_t b0)
{
    ls_rt_trace(ring_ev, LS_TR_EVENT, LS_SRC_BRAKE, ev_seq++, ls_now_ns(), code, a1, a2,
                b0, 0, 0, 0, 0);
}

/* Non-blocking: one MsgSendPulse or nothing. */
static void actuate(void)
{
    const int coid = __atomic_load_n(&act_coid, __ATOMIC_ACQUIRE);
    if (coid < 0) return;
    if (MsgSendPulse(coid, LS_PRIO_BRAKE, LS_PULSE_ACTUATE, ls_brake_actuate_value(&st)) == -1) {
        event(LS_EV_IO_ERROR, errno, LS_SITE_ACTUATE, 0);
        __atomic_store_n(&act_coid, -1, __ATOMIC_RELEASE);
        __atomic_store_n(&act_dead, coid, __ATOMIC_RELEASE);   /* helper closes it */
    }
}

static void *helper_thread(void *arg)
{
    (void)arg;
    ls_rt_set_fifo(HELPER_PRIO);
    const struct timespec period = ls_ns_to_ts(HELPER_PERIOD_NS);
    for (;;) {
        const int dead = __atomic_exchange_n(&act_dead, -1, __ATOMIC_ACQ_REL);
        if (dead >= 0) name_close(dead);
        if (__atomic_load_n(&act_coid, __ATOMIC_ACQUIRE) < 0) {
            const int c = name_open(LS_NAME_PLANT_ACT, 0);
            if (c >= 0) __atomic_store_n(&act_coid, c, __ATOMIC_RELEASE);
        }
        if (!__atomic_load_n(&odo_shm, __ATOMIC_ACQUIRE)) {
            ls_odo_shm_t *m = ls_rt_shm_open(LS_SHM_ODO, sizeof(ls_odo_shm_t), 1);
            if (m) __atomic_store_n(&odo_shm, m, __ATOMIC_RELEASE);
        }
        nanosleep(&period, NULL);
    }
    return NULL;
}

static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, iofunc_ocb_t *ocb)
{
    const int dcmd = msg->i.dcmd;
    if (dcmd == DCMD_LS_BRAKE_SET) {
        if (!(ocb->ioflag & _IO_FLAG_WR)) { st.commands_rejected++; return EPERM; }
        /* Bytes the client sent after the devctl header (short message: ctp->size). */
        if (ctp->size < sizeof(msg->i) + sizeof(ls_brake_cmd_t)) { st.commands_rejected++; return EBADMSG; }
        ls_brake_cmd_t cmd;
        memcpy(&cmd, _IO_INPUT_PAYLOAD(msg), sizeof cmd);

        const uint64_t now = ls_now_ns();
        int standstill = 0;
        if (st.latched && cmd.release && cmd.level < LS_BRAKE_EMERGENCY)
            standstill = ls_odo_shm_standstill(__atomic_load_n(&odo_shm, __ATOMIC_ACQUIRE), now);
        int changed = 0;
        const int rc = ls_brake_apply(&st, &cmd, standstill, now, &changed);
        if (changed) actuate();
        publish();
        /* Trace only state changes and rejections: commands arrive every cycle. */
        if (changed || rc)
            event(LS_EV_BRAKE_CMD, cmd.level | (cmd.traction_cut << 8) | (cmd.release << 16), rc,
                  cmd.reason);
        return rc ? rc : EOK;
    }
    if (dcmd == DCMD_LS_BRAKE_GET) {
        if (!(ocb->ioflag & _IO_FLAG_RD)) return EPERM;
        struct _io_devctl_reply *reply = (struct _io_devctl_reply *)ctp->msg;
        if (ctp->info.dstmsglen < (ssize_t)(sizeof(*reply) + sizeof(ls_brake_state_t))) return EINVAL;
        const ls_brake_state_t snap = st;
        memset(reply, 0, sizeof *reply);
        reply->nbytes = sizeof snap;
        memcpy(_DEVCTL_DATA(*reply), &snap, sizeof snap);
        SETIOV(ctp->iov, reply, sizeof(*reply) + sizeof snap);
        return _RESMGR_NPARTS(1);
    }
    return iofunc_devctl_default(ctp, msg, ocb);
}

static int on_refresh(message_context_t *ctp, int code, unsigned flags, void *handle)
{
    (void)ctp; (void)code; (void)flags; (void)handle;
    actuate();
    publish();
    return 0;
}

static void usage(void)
{
    fprintf(stderr, "usage: brake [-p prio] [-u] [-v]\n"
                    "  -u  start RELEASED (test-bench launch with a moving SIMULATED train only;\n"
                    "      never on restart). Default: start latched in EMERGENCY.\n");
    exit(EXIT_FAILURE);
}

int main(int argc, char **argv)
{
    int prio = LS_PRIO_BRAKE, start_released = 0, c;
    while ((c = getopt(argc, argv, "p:s:uv")) != -1) {
        switch (c) {
        case 'p': prio = atoi(optarg); break;
        case 'u': start_released = 1; break;
        case 's': break;   /* removed option (-s odo|trust): standstill now always comes from LS_SHM_ODO */
        case 'v': break;                      /* kept for compatibility; events go to the ring */
        default: usage();
        }
    }

    ls_rt_lock_memory();
    if (start_released) ls_brake_init_released(&st);
    else ls_brake_init(&st);
    ring_ev = ls_rt_ring_create(LS_RING_EV_BRAKE, 1024, ls_rt_boot_nonce());
    bshm = ls_rt_shm_create(LS_SHM_BRAKE, sizeof(ls_brake_shm_t));
    publish();

    dispatch_t *dpp = dispatch_create();
    if (!dpp) { perror("brake: dispatch_create"); return EXIT_FAILURE; }
    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof rattr);
    rattr.nparts_max = 1;
    rattr.msg_max_size = 2048;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_funcs);
    io_funcs.devctl = io_devctl;
    iofunc_attr_init(&dev_attr, S_IFCHR | 0660, NULL, NULL);

    if (pulse_attach(dpp, 0, PULSE_REFRESH, on_refresh, NULL) == -1) {
        perror("brake: pulse_attach"); return EXIT_FAILURE;
    }
    if (resmgr_attach(dpp, &rattr, LS_PATH_BRAKE, _FTYPE_ANY, 0,
                      &connect_funcs, &io_funcs, &dev_attr) == -1) {
        perror("brake: resmgr_attach(" LS_PATH_BRAKE ")");
        return EXIT_FAILURE;
    }
    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    if (!ctp) { perror("brake: dispatch_context_alloc"); return EXIT_FAILURE; }

    /* Actuator refresh timer into our own dispatch channel. */
    const int self = message_connect(dpp, MSG_FLAG_SIDE_CHANNEL);
    if (self == -1) { perror("brake: message_connect"); return EXIT_FAILURE; }
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, self, prio, PULSE_REFRESH, 0);
    timer_t tid;
    if (timer_create(CLOCK_MONOTONIC, &ev, &tid) == -1) { perror("brake: timer_create"); return EXIT_FAILURE; }
    struct itimerspec its;
    its.it_value = ls_ns_to_ts(LS_ACT_REFRESH_NS);
    its.it_interval = its.it_value;
    if (timer_settime(tid, 0, &its, NULL) == -1) { perror("brake: timer_settime"); return EXIT_FAILURE; }

    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_t th;
    if (pthread_create(&th, &a, helper_thread, NULL) != 0) {
        fprintf(stderr, "brake: cannot start helper thread\n");
        return EXIT_FAILURE;
    }
    pthread_attr_destroy(&a);

    if (ls_rt_set_fifo(prio) != 0) return EXIT_FAILURE;      /* fail loudly (review m5) */
    event(LS_EV_START, getpid(), st.latched, st.reason);
    fprintf(stderr, "brake: %s ready, prio %d, start %s, actuator = SIMULATED %s\n",
            LS_PATH_BRAKE, prio, st.latched ? "LATCHED EB" : "released (-u bench launch)",
            LS_NAME_PLANT_ACT);

    for (;;) {
        dispatch_context_t *n = dispatch_block(ctp);
        if (!n) {
            if (errno == EINTR) continue;
            perror("brake: dispatch_block");
            return EXIT_FAILURE;
        }
        ctp = n;
        dispatch_handler(ctp);
    }
}
