/* LAST SIGNAL — enforcer: the vital supervision loop (QNX 8.0). Condition B/C.
 *
 * THREADS
 *   cycle thread  SCHED_FIFO 50 (LS_PRIO_ENFORCER). Private channel
 *                 (_NTO_CHF_PRIVATE) that receives only its own
 *                 timer_create(CLOCK_MONOTONIC, SIGEV_PULSE) pulse every 50 ms,
 *                 armed on an absolute, resolution-aligned schedule.
 *                 Per cycle: devctl(/dev/odo, DCMD_LS_ODO_GET) -> shared vital
 *                 core (common/ls_vital.c) -> devctl(/dev/brake,
 *                 DCMD_LS_BRAKE_SET) EVERY cycle -> heartbeat pulse to vitalwd
 *                 ONLY while the brake path works -> seqlock status snapshot in
 *                 /ls_status -> LS_TR_CYCLE record. Its only blocking calls are
 *                 to the odo (55) and brake (52) servers, whose handlers never
 *                 block (they run at its priority by priority inheritance).
 *                 No path resolution, no stderr, no allocation in the loop.
 *   connector     SCHED_FIFO 21. Does every blocking connection job for the
 *                 cycle thread: name_open(vitalwd), (re)open of /dev/brake and
 *                 /dev/odo after a lost connection, closing dead fds. Hands fds
 *                 over with atomics (review m2, M4).
 *   input thread  SCHED_FIFO 20 (LS_PRIO_ENF_INPUT). name_attach(LS_NAME_ENFORCER).
 *                 LS_MSG_DRIVER_INPUT (acknowledge) from the DMI and
 *                 LS_MSG_MA_UPDATE from the lineside simulator; validates,
 *                 replies at once, hands over through lock-free mailboxes (an
 *                 atomic ack counter and a seqlock-protected MA slot read with
 *                 ONE attempt per cycle). Also receives _PULSE_CODE_COIDDEATH
 *                 for our connections and flags a dead /dev/brake connection.
 *
 * If the brake command fails for LS_VITAL_HB_FAIL_LIMIT consecutive cycles the
 * heartbeat is withheld, so vitalwd trips and takes its two independent paths
 * to the safe state.
 *
 * Usage: enforcer -t track.txt [-p prio] [-P period_ms] [-w wait_ms]
 */
#include <sys/iofunc.h>      /* before <sys/dispatch.h> (review B1) */
#include <sys/dispatch.h>
#include <sys/iomsg.h>
#include <sys/neutrino.h>

#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "ls_msg.h"
#include "ls_proto.h"
#include "ls_ring.h"
#include "ls_rt.h"
#include "ls_seqlock.h"
#include "ls_time.h"
#include "ls_vital.h"
#include "track.h"

#define CONNECTOR_PRIO 21
#define CONNECTOR_PERIOD_NS (50ull * LS_NS_PER_MS)

/* ---- mailboxes: input thread (single writer) -> cycle thread (single reader) */
static struct {
    uint32_t          ack_count;     /* __atomic increments */
    volatile uint32_t ma_seq;        /* seqlock over ma */
    ls_ma_update_t    ma;
    uint32_t          ma_count;      /* __atomic, bumped after each MA write */
} inbox;

/* ---- connections: connector thread <-> cycle thread (atomics only) -------- */
static int g_brake_fd = -1, g_brake_dead = -1;
static int g_odo_fd = -1,   g_odo_dead = -1;
static int g_vwd_coid = -1, g_vwd_dead = -1;
static int g_coiddeath = -1;         /* input thread: last COIDDEATH coid */

static ls_track_t   g_track;        /* read-only after start-up */

static int conn_lost(int rc)
{
    return rc == EBADF || rc == ESRCH || rc == ENXIO || rc == ENOTCONN || rc == EPIPE;
}

/* Cycle thread: give a dead connection to the connector (never closes itself). */
static void hand_back(int *live, int *dead)
{
    const int fd = __atomic_exchange_n(live, -1, __ATOMIC_ACQ_REL);
    if (fd >= 0) __atomic_store_n(dead, fd, __ATOMIC_RELEASE);
}

/* ---- connector thread ---------------------------------------------------------- */
static void *connector_thread(void *arg)
{
    (void)arg;
    const struct timespec period = ls_ns_to_ts(CONNECTOR_PERIOD_NS);
    for (;;) {
        int d;
        if ((d = __atomic_exchange_n(&g_brake_dead, -1, __ATOMIC_ACQ_REL)) >= 0) close(d);
        if ((d = __atomic_exchange_n(&g_odo_dead, -1, __ATOMIC_ACQ_REL)) >= 0) close(d);
        if ((d = __atomic_exchange_n(&g_vwd_dead, -1, __ATOMIC_ACQ_REL)) >= 0) name_close(d);
        if (__atomic_load_n(&g_brake_fd, __ATOMIC_ACQUIRE) < 0) {
            const int fd = open(LS_PATH_BRAKE, O_RDWR);
            if (fd >= 0) __atomic_store_n(&g_brake_fd, fd, __ATOMIC_RELEASE);
        }
        if (__atomic_load_n(&g_odo_fd, __ATOMIC_ACQUIRE) < 0) {
            const int fd = open(LS_PATH_ODO, O_RDONLY);
            if (fd >= 0) __atomic_store_n(&g_odo_fd, fd, __ATOMIC_RELEASE);
        }
        if (__atomic_load_n(&g_vwd_coid, __ATOMIC_ACQUIRE) < 0) {
            const int c = name_open(LS_NAME_VITALWD, 0);
            if (c >= 0) __atomic_store_n(&g_vwd_coid, c, __ATOMIC_RELEASE);
        }
        nanosleep(&period, NULL);
    }
    return NULL;
}

/* ---- input thread -------------------------------------------------------------- */
typedef union {
    uint16_t      type;
    struct _pulse pulse;
    char          raw[256];
} rx_t;

static uint64_t g_ack_nonce;   /* boot nonce in our ACK headers */

static void *input_thread(void *arg)
{
    name_attach_t *att = arg;
    rx_t buf;
    struct _msg_info info;
    for (;;) {
        const rcvid_t rcvid = MsgReceive(att->chid, &buf, sizeof buf, &info);
        if (rcvid == -1) {
            if (errno == EINTR) continue;
            return NULL;
        }
        if (rcvid == 0) {
            if (buf.pulse.code == _PULSE_CODE_DISCONNECT) ConnectDetach(buf.pulse.scoid);
            else if (buf.pulse.code == _PULSE_CODE_COIDDEATH)
                __atomic_store_n(&g_coiddeath, buf.pulse.value.sival_int, __ATOMIC_RELEASE);
            continue;
        }
        const size_t n = info.msglen < 0 ? 0 : (size_t)info.msglen;
        if (info.srcmsglen > (ssize_t)sizeof buf) { MsgError(rcvid, EBADMSG); continue; }
        if (!ls_is_ls_msg(&buf, n)) {
            if (n >= sizeof(uint16_t) && buf.type == _IO_CONNECT) MsgReply(rcvid, EOK, NULL, 0);
            else MsgError(rcvid, ENOSYS);
            continue;
        }
        ls_msg_t m;
        int rc = ls_msg_decode(&buf, n, &m);
        if (rc == 0 && m.hdr.type == LS_MSG_DRIVER_INPUT) {
            if (m.u.driver.acknowledge) __atomic_add_fetch(&inbox.ack_count, 1u, __ATOMIC_RELEASE);
        } else if (rc == 0 && m.hdr.type == LS_MSG_MA_UPDATE) {
            /* Validate against the static track now so the sender gets EINVAL;
             * the cycle thread applies it (it owns the MA state). */
            ls_ma_t scratch;
            ls_ma_init(&scratch, &g_track, 0);
            if (ls_ma_apply(&scratch, &g_track, &m.u.ma, 0) != 0) {
                rc = EINVAL;
            } else {
                ls_seq_write(&inbox.ma_seq, &inbox.ma, &m.u.ma, sizeof inbox.ma);
                __atomic_add_fetch(&inbox.ma_count, 1u, __ATOMIC_RELEASE);
            }
        } else if (rc == 0) {
            rc = ENOSYS;                  /* e.g. LS_MSG_ADVICE is not for us */
        }
        if (rc == 0) {
            /* Reply an LS_MSG_ACK header: senders (plant MA updates, dmi
             * acknowledge via ls_cli_send) require it and treated the old
             * empty reply as EBADMSG, then re-sent the same message. */
            ls_hdr_t ack;
            ls_hdr_fill(&ack, LS_MSG_ACK, 0, g_ack_nonce, m.hdr.seq, ls_now_ns());
            MsgReply(rcvid, EOK, &ack, sizeof ack);
        } else {
            MsgError(rcvid, rc);
        }
    }
}

static int start_thread(void *(*fn)(void *), void *arg, int prio)
{
    pthread_attr_t a;
    struct sched_param sp;
    pthread_attr_init(&a);
    pthread_attr_setinheritsched(&a, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&a, SCHED_FIFO);
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = prio;
    pthread_attr_setschedparam(&a, &sp);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_t th;
    const int rc = pthread_create(&th, &a, fn, arg);
    pthread_attr_destroy(&a);
    if (rc) fprintf(stderr, "enforcer: pthread_create: %s\n", strerror(rc));
    return rc;
}

static int open_wait(const char *path, int flags, uint64_t wait_ns)
{
    const uint64_t until = ls_mono_ns() + wait_ns;
    for (;;) {
        int fd = open(path, flags);
        if (fd >= 0) return fd;
        if (ls_mono_ns() >= until) return -1;
        struct timespec ts = { 0, 100000000L };
        nanosleep(&ts, NULL);
    }
}

static void usage(void)
{
    fprintf(stderr, "usage: enforcer -t track.txt [-p prio] [-P period_ms] [-w wait_ms]\n");
    exit(EXIT_FAILURE);
}

int main(int argc, char **argv)
{
    const char *track_path = NULL;
    int prio = LS_PRIO_ENFORCER, c;
    uint64_t period_ns = LS_CYCLE_NS, wait_ns = 10000ull * LS_NS_PER_MS;
    while ((c = getopt(argc, argv, "t:p:P:w:v")) != -1) {
        switch (c) {
        case 't': track_path = optarg; break;
        case 'p': prio = atoi(optarg); break;
        case 'P': period_ns = strtoull(optarg, NULL, 0) * LS_NS_PER_MS; break;
        case 'w': wait_ns = strtoull(optarg, NULL, 0) * LS_NS_PER_MS; break;
        case 'v': break;                     /* events go to the trace rings */
        default: usage();
        }
    }
    if (!track_path || period_ns == 0) usage();

    int line = 0;
    int rc = ls_track_load(track_path, &g_track, &line);
    if (rc) {
        fprintf(stderr, "enforcer: %s: %s (line %d)\n", track_path, ls_track_strerror(rc), line);
        return EXIT_FAILURE;
    }

    ls_rt_lock_memory();
    const uint64_t nonce = ls_rt_boot_nonce();
    g_ack_nonce = nonce;
    ls_status_t *shm = ls_rt_shm_create(LS_SHM_STATUS, sizeof(ls_status_t));
    ls_ring_t *ring_cyc = ls_rt_ring_create(LS_RING_CYCLES, LS_RING_DEFAULT_CAP, nonce);
    ls_ring_t *ring_ev = ls_rt_ring_create(LS_RING_EV_ENFORCER, 1024, nonce);
    if (!shm) fprintf(stderr, "enforcer: WARNING: no status snapshot (DMI will be blind)\n");
    uint32_t ev_seq = 0;

    /* Vital servers must exist before the first cycle (fail loudly otherwise). */
    g_odo_fd = open_wait(LS_PATH_ODO, O_RDONLY, wait_ns);
    g_brake_fd = open_wait(LS_PATH_BRAKE, O_RDWR, wait_ns);
    if (g_odo_fd < 0 || g_brake_fd < 0) {
        fprintf(stderr, "enforcer: %s or %s not available after wait: %s\n",
                LS_PATH_ODO, LS_PATH_BRAKE, strerror(errno));
        return EXIT_FAILURE;
    }
    g_vwd_coid = name_open(LS_NAME_VITALWD, 0);
    if (g_vwd_coid < 0) fprintf(stderr, "enforcer: WARNING: vitalwd not found yet; connector retries\n");
    const int64_t ppm = ls_rt_clock_ppm(500ull * LS_NS_PER_MS);

    name_attach_t *att = name_attach(NULL, LS_NAME_ENFORCER, 0);
    if (!att) { perror("enforcer: name_attach(" LS_NAME_ENFORCER ")"); return EXIT_FAILURE; }
    if (start_thread(input_thread, att, LS_PRIO_ENF_INPUT) != 0) return EXIT_FAILURE;
    if (start_thread(connector_thread, NULL, CONNECTOR_PRIO) != 0) return EXIT_FAILURE;

    /* Private channel + side-channel connection for the timer pulse. */
    const int chid = ChannelCreate(_NTO_CHF_PRIVATE);
    if (chid == -1) { perror("enforcer: ChannelCreate"); return EXIT_FAILURE; }
    const int self = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    if (self == -1) { perror("enforcer: ConnectAttach"); return EXIT_FAILURE; }
    struct sigevent sev;
    SIGEV_PULSE_INIT(&sev, self, prio, LS_PULSE_CYCLE, 0);
    timer_t tid;
    if (timer_create(CLOCK_MONOTONIC, &sev, &tid) == -1) { perror("enforcer: timer_create"); return EXIT_FAILURE; }

    if (ls_rt_set_fifo(prio) != 0) return EXIT_FAILURE;

    /* Absolute schedule: slot k expires at t0 + k * period on CLOCK_MONOTONIC. */
    uint64_t t0;
    if (ls_rt_aligned_start(200ull * LS_NS_PER_MS, period_ns, &t0) != 0) return EXIT_FAILURE;
    static ls_vital_t v;            /* ~6 KiB: static, not on the stack */
    ls_vital_init(&v, &g_track, nonce, t0, period_ns);
    struct itimerspec its;
    its.it_value = ls_ns_to_ts(t0);
    its.it_interval = ls_ns_to_ts(period_ns);
    if (timer_settime(tid, TIMER_ABSTIME, &its, NULL) == -1) { perror("enforcer: timer_settime"); return EXIT_FAILURE; }

    ls_rt_trace(ring_ev, LS_TR_EVENT, LS_SRC_ENFORCER, ev_seq++, ls_now_ns(), LS_EV_START, getpid(), ppm,
                0, 0, 0, 0, 0);
    fprintf(stderr, "enforcer: track '%s', EoA %llu mm, period %llu ms, prio %d, "
            "ls_now_ns rate error %lld ppm — running\n",
            g_track.name, (unsigned long long)v.prof.eoa_mm,
            (unsigned long long)(period_ns / LS_NS_PER_MS), prio, (long long)ppm);

    uint32_t last_ack = 0, last_ma = 0;
    struct _pulse pulse;
    for (;;) {
        const rcvid_t rcvid = MsgReceive(chid, &pulse, sizeof pulse, NULL);
        if (rcvid == -1) {
            if (errno == EINTR) continue;
            return EXIT_FAILURE;            /* cannot happen with a valid chid; vitalwd trips */
        }
        if (rcvid > 0) { MsgError(rcvid, ENOSYS); continue; }   /* private: not expected */
        if (pulse.code != LS_PULSE_CYCLE) continue;

        const uint64_t t_start = ls_now_ns();
        int64_t lateness; uint32_t skipped;
        if (ls_vital_schedule(&v, ls_mono_ns(), &lateness, &skipped) != 0) continue;
        if (skipped)
            ls_rt_trace(ring_ev, LS_TR_EVENT, LS_SRC_ENFORCER, ev_seq++, t_start, LS_EV_OVERRUN,
                        skipped, (int64_t)v.cycle, 0, 0, 0, 0, 0);

        /* A COIDDEATH for our brake connection (input thread) = lost connection. */
        const int dead = __atomic_exchange_n(&g_coiddeath, -1, __ATOMIC_ACQ_REL);
        if (dead >= 0 && dead == __atomic_load_n(&g_brake_fd, __ATOMIC_ACQUIRE))
            hand_back(&g_brake_fd, &g_brake_dead);

        ls_vital_in_t in;
        memset(&in, 0, sizeof in);
        in.t_start_ns = t_start;
        in.lateness_ns = lateness;
        const int odo_fd = __atomic_load_n(&g_odo_fd, __ATOMIC_ACQUIRE);
        rc = odo_fd < 0 ? ENOTCONN : devctl(odo_fd, DCMD_LS_ODO_GET, &in.odo, sizeof in.odo, NULL);
        in.odo_ok = (rc == EOK);
        if (rc != EOK) {
            ls_rt_trace(ring_ev, LS_TR_EVENT, LS_SRC_ENFORCER, ev_seq++, t_start, LS_EV_IO_ERROR,
                        rc, LS_SITE_ODO_GET, 0, 0, 0, 0, 0);
            if (odo_fd >= 0 && conn_lost(rc)) hand_back(&g_odo_fd, &g_odo_dead);
        }

        const uint32_t ack_now = __atomic_load_n(&inbox.ack_count, __ATOMIC_ACQUIRE);
        in.ack = (ack_now != last_ack);
        last_ack = ack_now;

        ls_ma_update_t ma;
        memset(&ma, 0, sizeof ma);
        const uint32_t ma_now = __atomic_load_n(&inbox.ma_count, __ATOMIC_ACQUIRE);
        if (ma_now != last_ma && ls_seq_try_read(&inbox.ma_seq, &ma, &inbox.ma, sizeof ma) == 0) {
            in.ma = &ma;            /* one attempt only; a racing writer is retried next cycle */
            last_ma = ma_now;
        }

        ls_vital_out_t out;
        ls_status_t st;
        ls_vital_step(&v, &in, &out, &st);

        if (out.send_brake) {
            const int brake_fd = __atomic_load_n(&g_brake_fd, __ATOMIC_ACQUIRE);
            rc = brake_fd < 0 ? ENOTCONN
                              : devctl(brake_fd, DCMD_LS_BRAKE_SET, &out.cmd, sizeof out.cmd, NULL);
            ls_brake_state_t bs;
            int have_bs = 0;
            if (rc == EBUSY && !v.sup.eb_latched)     /* learn the true reason of the latch */
                have_bs = devctl(brake_fd, DCMD_LS_BRAKE_GET, &bs, sizeof bs, NULL) == EOK;
            ls_vital_brake_result(&v, &out.cmd, rc, have_bs ? &bs : NULL);
            if (rc != EOK && rc != EBUSY) {
                ls_rt_trace(ring_ev, LS_TR_EVENT, LS_SRC_ENFORCER, ev_seq++, t_start, LS_EV_IO_ERROR,
                            rc, LS_SITE_BRAKE_SET, 0, 0, 0, 0, 0);
                if (brake_fd >= 0 && conn_lost(rc)) hand_back(&g_brake_fd, &g_brake_dead);
            }
        }

        /* Heartbeat = vital loop AND actuation path healthy (review M4). */
        const int vwd = __atomic_load_n(&g_vwd_coid, __ATOMIC_ACQUIRE);
        if (vwd >= 0 && ls_vital_heartbeat_ok(&v) &&
            MsgSendPulse(vwd, LS_PRIO_VITALWD, LS_PULSE_HEARTBEAT, (int)(uint32_t)v.cycle) == -1) {
            ls_rt_trace(ring_ev, LS_TR_EVENT, LS_SRC_ENFORCER, ev_seq++, t_start, LS_EV_IO_ERROR,
                        errno, LS_SITE_HEARTBEAT, 0, 0, 0, 0, 0);
            hand_back(&g_vwd_coid, &g_vwd_dead);
        }

        if (shm) ls_status_publish(shm, &st);

        if (out.mode != out.old_mode)
            ls_rt_trace(ring_ev, LS_TR_EVENT, LS_SRC_ENFORCER, ev_seq++, t_start, LS_EV_MODE,
                        out.mode, out.old_mode, st.reason, (int32_t)v.cycle, 0, 0, 0);
        if (out.ack_used || in.ack)
            ls_rt_trace(ring_ev, LS_TR_EVENT, LS_SRC_ENFORCER, ev_seq++, t_start, LS_EV_ACK,
                        ack_now, 0, out.ack_used, 0, 0, 0, 0);
        if (out.ma_rc != 1)
            ls_rt_trace(ring_ev, LS_TR_EVENT, LS_SRC_ENFORCER, ev_seq++, t_start, LS_EV_MA,
                        (int64_t)v.prof.eoa_mm, ma.signal_id, ma.aspect, out.ma_rc == 0, 0, 0, 0);

        out.trace.src = LS_SRC_ENFORCER;
        out.trace.a[2] = (int64_t)ls_now_ns();
        if (ring_cyc) (void)ls_ring_push(ring_cyc, &out.trace);
    }
}
