/* LAST SIGNAL — vitalwd: fail-safe supervisor of the enforcer (QNX 8.0).
 *
 * - name_attach(LS_NAME_VITALWD): the enforcer sends one LS_PULSE_HEARTBEAT per
 *   cycle (value = cycle, low 32 bits) — and WITHHOLDS it while its brake
 *   commands fail, so a dead brake path also trips this watchdog.
 * - A CLOCK_MONOTONIC timer sends LS_PULSE_WD_CHECK to the same channel every
 *   period (default = LS_CYCLE_NS). Each check with no heartbeat since the
 *   previous check is a miss; LS_VITALWD_MISS_LIMIT consecutive misses TRIP.
 * - Start-up grace (-g, default 5000 ms) before the first heartbeat; no
 *   heartbeat within the grace also trips (fail-safe).
 *
 * TWO INDEPENDENT PATHS TO THE SAFE STATE ON TRIP (review M5):
 *   1. direct: MsgSendPulse(LS_NAME_PLANT_ACT, LS_PULSE_ACTUATE,
 *      EMERGENCY | cut << 8 | LS_ACT_FROM_WD) from THIS thread at every check
 *      while tripped. MsgSendPulse never blocks; the actuator latches it.
 *      (On the Pi this is the GPIO dead-man line.)
 *   2. via /dev/brake: devctl(DCMD_LS_BRAKE_SET, EMERGENCY, reason WATCHDOG),
 *      done by a separate actor thread (FIFO 53) so a hung brake manager can
 *      block only the actor, never the checks or path 1. Retried every 100 ms
 *      until accepted; the fd is reopened after any failure.
 * The check thread never makes a blocking call after start-up: name_open(),
 * open() and devctl() all live in the actor thread; results come back through
 * atomics and are logged by the check thread (single ring producer).
 * Heartbeats resuming re-arm the watchdog; they do not release any brake.
 *
 * Usage: vitalwd [-p prio] [-P period_ms] [-n miss_limit] [-g grace_ms]
 */
#include <sys/iofunc.h>      /* before <sys/dispatch.h> (review B1) */
#include <sys/dispatch.h>
#include <sys/iomsg.h>
#include <sys/neutrino.h>

#include <devctl.h>
#include <errno.h>
#include <stddef.h>
#include <fcntl.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "ls_proto.h"
#include "ls_ring.h"
#include "ls_rt.h"
#include "ls_seqlock.h"
#include "ls_time.h"

#define ACTOR_PERIOD_NS (100ull * LS_NS_PER_MS)

typedef union {
    uint16_t       type;
    struct _pulse  pulse;
    char           raw[256];
} rx_t;

static ls_ring_t *ring_ev;
static uint32_t   ev_seq;
static int        g_prio = LS_PRIO_VITALWD;

/* check thread <-> actor thread (atomics only) */
static int      act_coid = -1;        /* actuator connection, -1 = none */
static int      act_dead = -1;        /* coid for the actor to close */
static int      trip_req;             /* 1 = EB via /dev/brake wanted */
static uint32_t trip_cycle;
static int      brake_rc = -1;        /* last devctl result (-1 = none yet) */
static uint32_t brake_attempts;
static sem_t    actor_wake;

static ls_vitalwd_shm_t *vshm;       /* liveness snapshot for the bench (LS_SHM_VITALWD) */

static void publish(int armed, int tripped, uint32_t last_cycle, unsigned misses)
{
    if (!vshm) return;
    ls_vitalwd_shm_t t;
    memset(&t, 0, sizeof t);
    t.version = LS_PROTO_VERSION;
    t.pid = (uint32_t)getpid();
    t.armed = (uint8_t)armed;
    t.tripped = (uint8_t)tripped;
    t.t_pub_ns = ls_now_ns();
    t.last_heartbeat_cycle = last_cycle;
    t.missed_heartbeats = misses;
    t.brake_rc = __atomic_load_n(&brake_rc, __ATOMIC_ACQUIRE);
    t.brake_attempts = __atomic_load_n(&brake_attempts, __ATOMIC_ACQUIRE);
    const size_t off = offsetof(ls_vitalwd_shm_t, version);
    ls_seq_write(&vshm->seqlock, (char *)vshm + off, (const char *)&t + off, sizeof t - off);
}

static void event(int64_t code, int64_t a1, int64_t a2)
{
    ls_rt_trace(ring_ev, LS_TR_EVENT, LS_SRC_VITALWD, ev_seq++, ls_now_ns(), code, a1, a2,
                0, 0, 0, 0, 0);
}

static void *actor_thread(void *arg)
{
    (void)arg;
    ls_rt_set_fifo(g_prio > 1 ? g_prio - 1 : g_prio);
    int brake_fd = open(LS_PATH_BRAKE, O_RDWR);
    for (;;) {
        const int dead = __atomic_exchange_n(&act_dead, -1, __ATOMIC_ACQ_REL);
        if (dead >= 0) name_close(dead);
        if (__atomic_load_n(&act_coid, __ATOMIC_ACQUIRE) < 0) {
            const int c = name_open(LS_NAME_PLANT_ACT, 0);
            if (c >= 0) __atomic_store_n(&act_coid, c, __ATOMIC_RELEASE);
        }
        if (__atomic_load_n(&trip_req, __ATOMIC_ACQUIRE)) {
            int rc = ENOENT;
            if (brake_fd < 0 && (brake_fd = open(LS_PATH_BRAKE, O_RDWR)) < 0) rc = errno;
            if (brake_fd >= 0) {
                ls_brake_cmd_t cmd;
                memset(&cmd, 0, sizeof cmd);
                cmd.level = LS_BRAKE_EMERGENCY;
                cmd.traction_cut = 1;
                cmd.reason = LS_REASON_WATCHDOG;
                cmd.cycle = __atomic_load_n(&trip_cycle, __ATOMIC_ACQUIRE);
                rc = devctl(brake_fd, DCMD_LS_BRAKE_SET, &cmd, sizeof cmd, NULL);   /* may block: only us */
                if (rc != EOK) { close(brake_fd); brake_fd = -1; }
            }
            __atomic_add_fetch(&brake_attempts, 1u, __ATOMIC_RELEASE);
            __atomic_store_n(&brake_rc, rc, __ATOMIC_RELEASE);
            if (rc == EOK) __atomic_store_n(&trip_req, 0, __ATOMIC_RELEASE);
        }
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        const uint64_t until = (uint64_t)ts.tv_sec * LS_NS_PER_S + (uint64_t)ts.tv_nsec + ACTOR_PERIOD_NS;
        ts = ls_ns_to_ts(until);
        while (sem_timedwait(&actor_wake, &ts) == -1 && errno == EINTR) { }
    }
    return NULL;
}

/* Direct EB to the actuator: non-blocking, from the check thread. */
static void direct_eb(void)
{
    const int coid = __atomic_load_n(&act_coid, __ATOMIC_ACQUIRE);
    if (coid < 0) { event(LS_EV_IO_ERROR, ENOTCONN, LS_SITE_ACTUATE); return; }
    const int v = (int)(LS_BRAKE_EMERGENCY | (1u << 8) | LS_ACT_FROM_WD);
    if (MsgSendPulse(coid, g_prio, LS_PULSE_ACTUATE, v) == -1) {
        event(LS_EV_IO_ERROR, errno, LS_SITE_ACTUATE);
        __atomic_store_n(&act_coid, -1, __ATOMIC_RELEASE);
        __atomic_store_n(&act_dead, coid, __ATOMIC_RELEASE);
    }
}

static void usage(void)
{
    fprintf(stderr, "usage: vitalwd [-p prio] [-P period_ms] [-n miss_limit] [-g grace_ms]\n");
    exit(EXIT_FAILURE);
}

int main(int argc, char **argv)
{
    int c;
    uint64_t period_ns = LS_CYCLE_NS, grace_ns = 5000ull * LS_NS_PER_MS;
    unsigned miss_limit = LS_VITALWD_MISS_LIMIT;
    while ((c = getopt(argc, argv, "p:P:n:g:v")) != -1) {
        switch (c) {
        case 'p': g_prio = atoi(optarg); break;
        case 'P': period_ns = strtoull(optarg, NULL, 0) * LS_NS_PER_MS; break;
        case 'n': miss_limit = (unsigned)strtoul(optarg, NULL, 0); break;
        case 'g': grace_ns = strtoull(optarg, NULL, 0) * LS_NS_PER_MS; break;
        case 'v': break;
        default: usage();
        }
    }
    if (period_ns == 0 || miss_limit == 0) usage();

    ls_rt_lock_memory();
    ring_ev = ls_rt_ring_create(LS_RING_EV_VITALWD, 1024, ls_rt_boot_nonce());
    vshm = ls_rt_shm_create(LS_SHM_VITALWD, sizeof(ls_vitalwd_shm_t));
    if (sem_init(&actor_wake, 0, 0) != 0) { perror("vitalwd: sem_init"); return EXIT_FAILURE; }

    name_attach_t *att = name_attach(NULL, LS_NAME_VITALWD, 0);
    if (!att) { perror("vitalwd: name_attach(" LS_NAME_VITALWD ")"); return EXIT_FAILURE; }

    const int self = ConnectAttach(0, 0, att->chid, _NTO_SIDE_CHANNEL, 0);
    if (self == -1) { perror("vitalwd: ConnectAttach"); return EXIT_FAILURE; }
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, self, g_prio, LS_PULSE_WD_CHECK, 0);
    timer_t tid;
    if (timer_create(CLOCK_MONOTONIC, &ev, &tid) == -1) { perror("vitalwd: timer_create"); return EXIT_FAILURE; }
    struct itimerspec its;
    its.it_value = ls_ns_to_ts(period_ns);
    its.it_interval = its.it_value;

    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_t th;
    if (pthread_create(&th, &a, actor_thread, NULL) != 0) {
        fprintf(stderr, "vitalwd: cannot start actor thread\n");
        return EXIT_FAILURE;
    }
    pthread_attr_destroy(&a);

    if (ls_rt_set_fifo(g_prio) != 0) return EXIT_FAILURE;    /* fail loudly (review m5) */
    if (timer_settime(tid, 0, &its, NULL) == -1) { perror("vitalwd: timer_settime"); return EXIT_FAILURE; }
    event(LS_EV_START, getpid(), 0);
    fprintf(stderr, "vitalwd: armed, period %llu ms, miss limit %u, grace %llu ms, prio %d\n",
            (unsigned long long)(period_ns / LS_NS_PER_MS), miss_limit,
            (unsigned long long)(grace_ns / LS_NS_PER_MS), g_prio);

    const uint64_t t_start = ls_mono_ns();
    int have_hb = 0, hb_since_check = 0, tripped = 0, logged_rc = -1;
    unsigned misses = 0;
    uint32_t last_cycle = 0, logged_attempts = 0;
    rx_t msg;
    struct _msg_info info;

    for (;;) {
        const rcvid_t rcvid = MsgReceive(att->chid, &msg, sizeof msg, &info);
        if (rcvid == -1) {
            if (errno == EINTR) continue;
            return EXIT_FAILURE;           /* cannot happen with a valid chid */
        }
        if (rcvid == 0) {
            switch (msg.pulse.code) {
            case LS_PULSE_HEARTBEAT:
                last_cycle = (uint32_t)msg.pulse.value.sival_int;
                have_hb = 1;
                hb_since_check = 1;
                break;
            case LS_PULSE_WD_CHECK:
                if (hb_since_check) {
                    if (tripped) { event(LS_EV_WD_TRIP, 0, last_cycle); tripped = 0; }  /* re-armed */
                    misses = 0;
                    __atomic_store_n(&trip_req, 0, __ATOMIC_RELEASE);
                } else if (have_hb || ls_mono_ns() - t_start >= grace_ns) {
                    misses++;
                }
                hb_since_check = 0;
                if (misses >= miss_limit) {
                    if (!tripped) {
                        tripped = 1;
                        event(LS_EV_WD_TRIP, misses, last_cycle);
                        __atomic_store_n(&trip_cycle, last_cycle, __ATOMIC_RELEASE);
                        __atomic_store_n(&trip_req, 1, __ATOMIC_RELEASE);
                        sem_post(&actor_wake);
                    }
                    direct_eb();               /* every check while tripped */
                }
                {   /* log actor results (single ring producer = this thread) */
                    const uint32_t att_n = __atomic_load_n(&brake_attempts, __ATOMIC_ACQUIRE);
                    const int rc = __atomic_load_n(&brake_rc, __ATOMIC_ACQUIRE);
                    if (att_n != logged_attempts && rc != logged_rc) {
                        event(LS_EV_BRAKE_CMD, LS_BRAKE_EMERGENCY | (1 << 8), rc);
                        logged_rc = rc;
                    }
                    logged_attempts = att_n;
                }
                publish(have_hb || ls_mono_ns() - t_start >= grace_ns, tripped, last_cycle, misses);
                break;
            case _PULSE_CODE_DISCONNECT:
                ConnectDetach(msg.pulse.scoid);
                break;
            default:            /* _PULSE_CODE_UNBLOCK, COIDDEATH (actor reconnects on failure) */
                break;
            }
            continue;
        }
        /* Messages: name_open() may send _IO_CONNECT; nothing else is expected. */
        if (info.msglen >= (ssize_t)sizeof(uint16_t) && msg.type == _IO_CONNECT) MsgReply(rcvid, EOK, NULL, 0);
        else MsgError(rcvid, ENOSYS);
    }
}
