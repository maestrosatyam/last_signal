/* LAST SIGNAL — seqloop: BASELINE A, the sequential design (QNX 8.0).
 *
 * What a careful team would plausibly ship on a single cab computer without
 * an isolation architecture: ONE high-priority (SCHED_FIFO 50, same as the
 * enforcer) event loop that owns everything. It is not a strawman:
 *   - it uses the SAME vital core as the enforcer (common/ls_vital.c: MA,
 *     ETCS-inspired curves, status machine, brake command policy) and the
 *     SAME odometry estimator (common/odo_est.c);
 *   - it is itself the /dev/odo resource manager (so the plant and every
 *     other client are unchanged) and receives tick pulses on its channel;
 *   - it uses the SAME 50 ms CLOCK_MONOTONIC timer pulse, absolute schedule
 *     and overrun accounting, the same /dev/brake, heartbeats to vitalwd
 *     (disable with -H), the same status snapshot and trace rings;
 *   - each cycle it then does what a monolithic cab computer does in line:
 *     renders the DMI frame by writing a status line to the connected DMI
 *     client (TCP, blocking write — a stalled reader eventually blocks it),
 *     and calls the Driver Advisory System inference synchronously.
 *     Driver acknowledge arrives on the same DMI link ("ACK\n", read
 *     non-blocking each cycle).
 * Ticks that arrive while a cycle runs are queued by the kernel and counted
 * after it (capture stamps are taken when they are dequeued).
 *
 * DAS: the REAL advisor inference (das/das_mlp.c, das_infer_status) is called
 * in line. ARTIFICIAL, LABELLED slow mode for the interference timeline:
 * --das-delay-ms N adds N ms per call from --das-slow-at-ms T after the first
 * cycle (default T = 0 = from the start); nanosleep like `das --slow-ms`, or
 * CPU-bound with --das-spin. --seed is recorded in the start event (seqloop
 * itself draws no random numbers).
 *
 * It refuses to start if /dev/odo is already served (review m8): a second
 * registration would silently shadow odo and leave seqloop blind.
 * It publishes the same LS_SHM_ODO snapshot as odo for /dev/brake.
 * Being a single-threaded legacy design, it reconnects /dev/brake and
 * vitalwd in line (a bounded open()/name_open() at most every 20 cycles).
 *
 * Usage: seqloop -t track.txt [-p prio] [-P period_ms] [-d dmi_port] [-s sndbuf]
 *                [--das-delay-ms N] [--das-slow-at-ms T] [--das-spin] [--seed N] [-H]
 */
#include <sys/iofunc.h>      /* before <sys/dispatch.h> (review B1) */
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <sys/socket.h>
#include <sys/stat.h>

#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "ls_das_hook.h"
#include "ls_proto.h"
#include "ls_ring.h"
#include "ls_rt.h"
#include "ls_seqlock.h"
#include "ls_time.h"
#include "ls_vital.h"
#include "odo_est.h"
#include "supervision.h"
#include "track.h"

extern unsigned ls_das_slow_ms;
extern uint64_t ls_das_slow_from_ns;
extern int      ls_das_slow_spin;
int ls_das_slow_active(uint64_t now_ns);
int ls_das_seq_infer(const ls_status_t *st, ls_advice_t *out);

static resmgr_connect_funcs_t connect_funcs;
static resmgr_io_funcs_t      io_funcs;
static iofunc_attr_t          dev_attr;

static ls_track_t    g_track;
static ls_vital_t    g_v;
static ls_odo_est_t  est;
static ls_ring_t    *ring_ticks, *ring_cyc, *ring_ev;
static ls_status_t  *shm;
static uint32_t      ev_seq;
static int           brake_fd = -1, vwd_coid = -1, heartbeat = 1;
static int           listen_fd = -1, dmi_fd = -1, dmi_sndbuf;
static ls_das_infer_fn das_infer = ls_das_seq_infer;
static ls_odo_shm_t *odo_shm;
static uint64_t      das_slow_at_ms;
static int           das_slow_logged;

static int conn_lost(int rc)
{
    return rc == EBADF || rc == ESRCH || rc == ENXIO || rc == ENOTCONN || rc == EPIPE;
}

static void event(uint64_t t, int64_t code, int64_t a1, int64_t a2, int32_t b0)
{
    ls_rt_trace(ring_ev, LS_TR_EVENT, LS_SRC_SEQLOOP, ev_seq++, t, code, a1, a2, b0, 0, 0, 0, 0);
}

/* ---- odometry: identical to odo's sim backend ---------------------------------- */
static int on_tick(message_context_t *ctp, int code, unsigned flags, void *handle)
{
    (void)code; (void)flags; (void)handle;
    const uint64_t t_cap = ls_now_ns();
    const uint32_t seq = (uint32_t)ctp->msg->pulse.value.sival_int;
    const uint32_t adv = ls_odo_on_tick(&est, seq, t_cap);
    ls_rt_trace(ring_ticks, LS_TR_TICK, LS_SRC_SEQLOOP, seq, t_cap, 0,
                (int64_t)ls_odo_pos_mm(&est), (int64_t)est.ticks_rx, ls_odo_speed(&est, t_cap),
                (int32_t)adv, (int32_t)est.gaps, (int32_t)est.dups, 0);
    if (odo_shm) { ls_odo_t o; ls_odo_fill(&est, t_cap, &o); ls_odo_shm_publish(odo_shm, &o); }
    return 0;
}

static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, iofunc_ocb_t *ocb)
{
    if (msg->i.dcmd != DCMD_LS_ODO_GET) return iofunc_devctl_default(ctp, msg, ocb);
    if (!(ocb->ioflag & _IO_FLAG_RD)) return EPERM;
    struct _io_devctl_reply *reply = (struct _io_devctl_reply *)ctp->msg;
    if (ctp->info.dstmsglen < (ssize_t)(sizeof(*reply) + sizeof(ls_odo_t))) return EINVAL;
    ls_odo_t o;
    ls_odo_fill(&est, ls_now_ns(), &o);
    memset(reply, 0, sizeof *reply);
    reply->nbytes = sizeof o;
    memcpy(_DEVCTL_DATA(*reply), &o, sizeof o);
    SETIOV(ctp->iov, reply, sizeof(*reply) + sizeof o);
    return _RESMGR_NPARTS(1);
}

/* ---- DMI frame: synchronous, blocking write to the connected client ----------- */
static void dmi_accept(void)
{
    if (listen_fd < 0 || dmi_fd >= 0) return;
    const int fd = accept(listen_fd, NULL, NULL);       /* listen socket is non-blocking */
    if (fd < 0) return;
    const int fl = fcntl(fd, F_GETFL);
    if (fl != -1) fcntl(fd, F_SETFL, fl & ~O_NONBLOCK);  /* the client socket blocks */
    if (dmi_sndbuf > 0) setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &dmi_sndbuf, sizeof dmi_sndbuf);
    dmi_fd = fd;
}

/* Non-blocking read of driver input from the DMI client: any line starting
 * with "ACK" is a driver acknowledge. */
static int dmi_poll_ack(void)
{
    if (dmi_fd < 0) return 0;
    char buf[128];
    int ack = 0;
    for (;;) {
        const ssize_t r = recv(dmi_fd, buf, sizeof buf - 1, MSG_DONTWAIT);
        if (r <= 0) {
            if (r == 0) { close(dmi_fd); dmi_fd = -1; }       /* client closed */
            break;
        }
        buf[r] = '\0';
        if (strstr(buf, "ACK")) ack = 1;
    }
    return ack;
}

static void dmi_render(const ls_status_t *st, const ls_advice_t *adv, uint64_t t)
{
    if (dmi_fd < 0) return;
    char line[320];
    const int n = snprintf(line, sizeof line,
        "LS1 cycle=%llu mode=%s v=%d vp=%d vw=%d vsbi=%d vebi=%d pos=%llu eoa=%llu tgt=%lld "
        "brake=%u reason=%u late_p99_us=%u late_max_us=%u missed=%u advice=%u\n",
        (unsigned long long)st->cycle, ls_mode_name(st->mode), st->speed_mm_s,
        st->v_permitted_mm_s, st->v_warning_mm_s, st->v_sbi_mm_s, st->v_ebi_mm_s,
        (unsigned long long)st->pos_mm, (unsigned long long)st->eoa_mm,
        (long long)st->target_dist_mm, st->brake_level, st->reason, st->lateness_p99_us,
        st->lateness_max_us, st->missed_cycles, adv->action);
    size_t off = 0;
    while (off < (size_t)n) {
        const ssize_t w = write(dmi_fd, line + off, (size_t)n - off);   /* may block */
        if (w < 0) {
            if (errno == EINTR) continue;
            event(t, LS_EV_IO_ERROR, errno, LS_SITE_DMI_WRITE, 0);
            close(dmi_fd);
            dmi_fd = -1;
            return;
        }
        off += (size_t)w;
    }
}

/* ---- the sequential cycle ----------------------------------------------------- */
static int on_cycle(message_context_t *ctp, int code, unsigned flags, void *handle)
{
    (void)ctp; (void)code; (void)flags; (void)handle;
    const uint64_t t_start = ls_now_ns();
    int64_t lateness; uint32_t skipped;
    if (ls_vital_schedule(&g_v, ls_mono_ns(), &lateness, &skipped) != 0) return 0;
    if (skipped) event(t_start, LS_EV_OVERRUN, skipped, (int64_t)g_v.cycle, 0);

    ls_vital_in_t in;
    memset(&in, 0, sizeof in);
    in.t_start_ns = t_start;
    in.lateness_ns = lateness;
    ls_odo_fill(&est, t_start, &in.odo);       /* in-process odometry: no IPC */
    if (odo_shm) ls_odo_shm_publish(odo_shm, &in.odo);
    in.odo_ok = 1;
    in.ack = dmi_poll_ack();                   /* driver input arrives over the DMI link */

    ls_vital_out_t out;
    ls_status_t st;
    ls_vital_step(&g_v, &in, &out, &st);
    if (out.send_brake) {
        if (brake_fd < 0 && g_v.cycle % 20 == 0) brake_fd = open(LS_PATH_BRAKE, O_RDWR);
        const int rc = brake_fd < 0 ? ENOTCONN
                                    : devctl(brake_fd, DCMD_LS_BRAKE_SET, &out.cmd, sizeof out.cmd, NULL);
        ls_brake_state_t bs;
        int have_bs = 0;
        if (rc == EBUSY && !g_v.sup.eb_latched)
            have_bs = devctl(brake_fd, DCMD_LS_BRAKE_GET, &bs, sizeof bs, NULL) == EOK;
        ls_vital_brake_result(&g_v, &out.cmd, rc, have_bs ? &bs : NULL);
        if (rc != EOK && rc != EBUSY) {
            event(t_start, LS_EV_IO_ERROR, rc, LS_SITE_BRAKE_SET, 0);
            if (brake_fd >= 0 && conn_lost(rc)) { close(brake_fd); brake_fd = -1; }
        }
    }
    if (heartbeat && ls_vital_heartbeat_ok(&g_v)) {
        if (vwd_coid < 0 && g_v.cycle % 20 == 0) vwd_coid = name_open(LS_NAME_VITALWD, 0);
        if (vwd_coid >= 0 &&
            MsgSendPulse(vwd_coid, LS_PRIO_VITALWD, LS_PULSE_HEARTBEAT, (int)(uint32_t)g_v.cycle) == -1) {
            name_close(vwd_coid);
            vwd_coid = -1;
        }
    }
    if (shm) ls_status_publish(shm, &st);
    if (out.mode != out.old_mode)
        ls_rt_trace(ring_ev, LS_TR_EVENT, LS_SRC_SEQLOOP, ev_seq++, t_start, LS_EV_MODE,
                    out.mode, out.old_mode, st.reason, (int32_t)g_v.cycle, 0, 0, 0);

    /* In-line non-vital work, exactly as a monolithic design would do it. */
    dmi_accept();
    ls_advice_t adv;
    memset(&adv, 0, sizeof adv);
    if (!das_slow_logged && ls_das_slow_active(t_start)) {
        das_slow_logged = 1;                   /* ARTIFICIAL slow advisor switched on */
        event(t_start, LS_EV_DAS_SLOW, ls_das_slow_ms, (int64_t)g_v.cycle, 0);
    }
    (void)das_infer(&st, &adv);
    dmi_render(&st, &adv, t_start);

    out.trace.src = LS_SRC_SEQLOOP;
    out.trace.a[2] = (int64_t)ls_now_ns();
    if (ring_cyc) (void)ls_ring_push(ring_cyc, &out.trace);
    return 0;
}

static int open_dmi_listener(int port)
{
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { perror("seqloop: socket"); return -1; }
    const int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&a, sizeof a) != 0 || listen(fd, 1) != 0) {
        perror("seqloop: bind/listen");
        close(fd);
        return -1;
    }
    const int fl = fcntl(fd, F_GETFL);
    fcntl(fd, F_SETFL, (fl == -1 ? 0 : fl) | O_NONBLOCK);
    return fd;
}

static void usage(void)
{
    fprintf(stderr, "usage: seqloop -t track.txt [-p prio] [-P period_ms] [-d dmi_port] [-s sndbuf]\n"
                    "               [--das-delay-ms N] [--das-slow-at-ms T] [--das-spin] [--seed N] [-H]\n"
                    "  --das-delay-ms/--das-slow-at-ms: ARTIFICIAL slow advisor (test interference)\n");
    exit(EXIT_FAILURE);
}

int main(int argc, char **argv)
{
    const char *track_path = NULL;
    int prio = LS_PRIO_ENFORCER, dmi_port = 9200, c;
    uint64_t period_ns = LS_CYCLE_NS, seed = 0;
    static const struct option longopts[] = {
        { "das-delay-ms",   required_argument, NULL, 'D' },
        { "das-slow-at-ms", required_argument, NULL, 'T' },
        { "das-spin",       no_argument,       NULL, 'X' },
        { "das-sleep",      no_argument,       NULL, 'S' },   /* default now; kept for compatibility */
        { "seed",           required_argument, NULL, 'R' },
        { NULL, 0, NULL, 0 },
    };
    while ((c = getopt_long(argc, argv, "t:p:P:d:s:Hv", longopts, NULL)) != -1) {
        switch (c) {
        case 't': track_path = optarg; break;
        case 'p': prio = atoi(optarg); break;
        case 'P': period_ns = strtoull(optarg, NULL, 0) * LS_NS_PER_MS; break;
        case 'd': dmi_port = atoi(optarg); break;
        case 's': dmi_sndbuf = atoi(optarg); break;
        case 'D': ls_das_slow_ms = (unsigned)strtoul(optarg, NULL, 0); break;
        case 'T': das_slow_at_ms = strtoull(optarg, NULL, 0); break;
        case 'X': ls_das_slow_spin = 1; break;
        case 'S': ls_das_slow_spin = 0; break;
        case 'R': seed = strtoull(optarg, NULL, 0); break;
        case 'H': heartbeat = 0; break;
        case 'v': break;
        default: usage();
        }
    }
    if (!track_path || period_ns == 0) usage();
    int line = 0;
    const int rc = ls_track_load(track_path, &g_track, &line);
    if (rc) {
        fprintf(stderr, "seqloop: %s: %s (line %d)\n", track_path, ls_track_strerror(rc), line);
        return EXIT_FAILURE;
    }
    signal(SIGPIPE, SIG_IGN);

    /* Refuse to shadow a running odo (review m8). */
    {
        const int probe = open(LS_PATH_ODO, O_RDONLY);
        if (probe >= 0) {
            close(probe);
            fprintf(stderr, "seqloop: %s is already served (stop odo first); refusing to run blind\n",
                    LS_PATH_ODO);
            return EXIT_FAILURE;
        }
    }

    ls_rt_lock_memory();
    const uint64_t nonce = ls_rt_boot_nonce();
    shm = ls_rt_shm_create(LS_SHM_STATUS, sizeof(ls_status_t));
    ring_cyc = ls_rt_ring_create(LS_RING_CYCLES, LS_RING_DEFAULT_CAP, nonce);
    ring_ticks = ls_rt_ring_create(LS_RING_TICKS, LS_RING_DEFAULT_CAP, nonce);
    ring_ev = ls_rt_ring_create(LS_RING_EV_SEQLOOP, 1024, nonce);
    ls_odo_init(&est);
    odo_shm = ls_rt_shm_create(LS_SHM_ODO, sizeof(ls_odo_shm_t));
    listen_fd = open_dmi_listener(dmi_port);

    brake_fd = open(LS_PATH_BRAKE, O_RDWR);
    if (brake_fd < 0) { fprintf(stderr, "seqloop: %s: %s\n", LS_PATH_BRAKE, strerror(errno)); return EXIT_FAILURE; }

    dispatch_t *dpp = dispatch_create();
    if (!dpp) { perror("seqloop: dispatch_create"); return EXIT_FAILURE; }
    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof rattr);
    rattr.nparts_max = 1;
    rattr.msg_max_size = 2048;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_funcs);
    io_funcs.devctl = io_devctl;
    iofunc_attr_init(&dev_attr, S_IFCHR | 0666, NULL, NULL);
    if (pulse_attach(dpp, 0, LS_PULSE_TICK, on_tick, NULL) == -1 ||
        pulse_attach(dpp, 0, LS_PULSE_CYCLE, on_cycle, NULL) == -1) {
        perror("seqloop: pulse_attach");
        return EXIT_FAILURE;
    }
    if (resmgr_attach(dpp, &rattr, LS_PATH_ODO, _FTYPE_ANY, 0,
                      &connect_funcs, &io_funcs, &dev_attr) == -1) {
        perror("seqloop: resmgr_attach(" LS_PATH_ODO ")");
        return EXIT_FAILURE;
    }
    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    if (!ctp) { perror("seqloop: dispatch_context_alloc"); return EXIT_FAILURE; }

    const int self = message_connect(dpp, MSG_FLAG_SIDE_CHANNEL);
    if (self == -1) { perror("seqloop: message_connect"); return EXIT_FAILURE; }
    struct sigevent sev;
    SIGEV_PULSE_INIT(&sev, self, prio, LS_PULSE_CYCLE, 0);
    timer_t tid;
    if (timer_create(CLOCK_MONOTONIC, &sev, &tid) == -1) { perror("seqloop: timer_create"); return EXIT_FAILURE; }
    if (ls_rt_set_fifo(prio) != 0) return EXIT_FAILURE;

    const int64_t ppm = ls_rt_clock_ppm(500ull * LS_NS_PER_MS);
    uint64_t t0;
    if (ls_rt_aligned_start(200ull * LS_NS_PER_MS, period_ns, &t0) != 0) return EXIT_FAILURE;
    ls_vital_init(&g_v, &g_track, nonce, t0, period_ns);
    /* slow-advisor switch, relative to the first cycle, on the ls_now_ns() clock */
    ls_das_slow_from_ns = ls_now_ns() + (t0 - ls_mono_ns()) + das_slow_at_ms * LS_NS_PER_MS;
    struct itimerspec its;
    its.it_value = ls_ns_to_ts(t0);
    its.it_interval = ls_ns_to_ts(period_ns);
    if (timer_settime(tid, TIMER_ABSTIME, &its, NULL) == -1) { perror("seqloop: timer_settime"); return EXIT_FAILURE; }

    event(ls_now_ns(), LS_EV_START, getpid(), ppm, (int32_t)seed);
    fprintf(stderr, "seqloop: BASELINE A (sequential) running, prio %d, DMI tcp:%d, seed %llu, "
                    "DAS = real MLP in line%s (ARTIFICIAL +%u ms %s from %llu ms), "
                    "ls_now_ns rate error %lld ppm\n", prio, dmi_port, (unsigned long long)seed,
            ls_das_slow_ms ? "" : " (no slow mode)", ls_das_slow_ms, ls_das_slow_spin ? "spin" : "sleep",
            (unsigned long long)das_slow_at_ms, (long long)ppm);

    for (;;) {
        dispatch_context_t *n = dispatch_block(ctp);
        if (!n) {
            if (errno == EINTR) continue;
            perror("seqloop: dispatch_block");
            return EXIT_FAILURE;
        }
        ctp = n;
        dispatch_handler(ctp);
    }
}
