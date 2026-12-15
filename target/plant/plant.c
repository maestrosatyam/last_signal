/* LAST SIGNAL — plant: SIMULATED train + track (hardware-in-the-loop TEST BENCH).
 *
 *   SIMULATED. Not a train. Every output is labelled SIMULATED TRACK / TEST BENCH.
 *
 * QNX 8.0 process (SCHED_FIFO 60, secpol type plant_t). Threads:
 *   physics (FIFO 60): 1 kHz timer pulse (timer_create(CLOCK_MONOTONIC,
 *       SIGEV_PULSE)) on the ACTUATOR channel LS_NAME_PLANT_ACT; LS_PULSE_ACTUATE
 *       is accepted ONLY there (from brake, and LS_ACT_FROM_WD from vitalwd;
 *       actuator latch + dead-man per the ls_proto.h actuator contract);
 *       steps the model in exact 1 ms steps
 *       (catching up after a delay, bounded), sends one LS_PULSE_TICK per
 *       0.25 m to /dev/odo, applies LS_PULSE_ACTUATE pulses, publishes the
 *       ground-truth snapshot /ls_plant (seqlock) and LS_TR_TRUTH records
 *       to ring /ls_ring_truth every 10 ms.
 *   input (FIFO 15): LS_NAME_PLANT channel — LS_MSG_DRIVER_INPUT from the dmi.
 *   ma (FIFO 50): sends LS_MSG_MA_UPDATE to the enforcer (lineside radio sim)
 *       so the physics thread never blocks on MsgSend.
 *
 * Connection to odo: open(LS_PATH_ODO) and MsgSendPulse(fd, 55, LS_PULSE_TICK,
 * seq & 0xffffffff). QNX docs (MsgSendPulse): the coid may come from open().
 * The odo resource manager must pulse_attach(LS_PULSE_TICK).
 *
 * usage: plant [--scenario demo] [--track DIR/demo.txt] [--seed N]
 *              [--duration S] [--prio 60] [--tick-prio 55] [--no-odo] [--no-ma]
 */
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <sys/iofunc.h>      /* before <sys/dispatch.h> (QNX-API-REVIEW-1 B1) */
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <sys/netmgr.h>

#include "../common/ls_msg.h"
#include "../common/ls_proto.h"
#include "../common/ls_ring.h"
#include "../common/ls_rt.h"
#include "../common/ls_time.h"
#include "../common/track.h"
#include "../dmi/ls_srv.h"
#include "plant_model.h"
#include "plant_snap.h"
#include "plant_track.h"

#define PULSE_STEP        16                       /* private: 1 kHz physics timer */
#define MAX_CATCHUP_STEPS 50                       /* bound work per timer pulse */
#define SNAP_EVERY_MS     10

static lsp_t g_p;
static lsp_track_t g_trk;
static lsp_scenario_t g_sc;
static uint64_t g_nonce, g_seed = 1;
static lsp_snap_t *g_snap;
static ls_ring_t *g_ring;
static int g_odo = -1, g_tick_prio = LS_PRIO_ODO;
static int g_use_odo = 1, g_use_ma = 1;
static uint64_t g_tick_seq, g_tick_fail, g_overrun_steps;
static volatile sig_atomic_t g_stop;

/* driver input mailbox: input thread -> physics thread (lock-free) */
static _Atomic uint32_t g_drv_word;   /* notch | service<<8 | valid<<16 */
static _Atomic uint32_t g_drv_gen;

/* MA mailbox: physics -> ma thread */
static pthread_mutex_t g_ma_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_ma_cv = PTHREAD_COND_INITIALIZER;
static ls_ma_update_t g_ma_pending;
static int g_ma_have;

static void on_sig(int s) { (void)s; g_stop = 1; }

static void die(const char *what) {
    fprintf(stderr, "plant: FATAL %s: %s\n", what, strerror(errno));
    exit(1);
}

static ls_tickstamp_shm_t *g_stamps;   /* LS_SHM_TICKSTAMP: emit time per seq, read by odo */

static void send_tick(void) {
    uint32_t seq = (uint32_t)(++g_tick_seq);
    if (g_stamps) {               /* stamp BEFORE the pulse (contract in ls_proto.h) */
        ls_tickstamp_t *s = &g_stamps->slot[seq & (LS_TICKSTAMP_SLOTS - 1u)];
        s->t_emit_ns = ls_now_ns();
        s->seq = seq;
    }
    if (g_odo >= 0 && MsgSendPulse(g_odo, g_tick_prio, LS_PULSE_TICK, (long)seq) == -1)
        g_tick_fail++;
}

static void publish(void) {
    lsp_snap_t s;
    uint64_t t = ls_now_ns();
    lsp_snap_fill(&s, &g_p, g_nonce, g_seed, t);
    s.tick_send_fail = (uint32_t)g_tick_fail;
    s.overrun_steps = (uint32_t)g_overrun_steps;
    if (g_snap) lsp_snap_publish(g_snap, &s);
    ls_trace_t r;
    lsp_truth_record(&g_p, (uint32_t)g_p.t_ms, t, &r);
    if (g_ring) ls_ring_push(g_ring, &r);
}

static void one_step(void) {
    uint32_t gen = atomic_load_explicit(&g_drv_gen, memory_order_acquire);
    static uint32_t seen;
    if (gen != seen) {
        seen = gen;
        uint32_t w = atomic_load_explicit(&g_drv_word, memory_order_relaxed);
        ls_driver_input_t in = { .power_notch = (int8_t)(w & 0xff), .service_brake = (uint8_t)((w >> 8) & 0xff) };
        lsp_apply_driver(&g_p, &in);
    }
    unsigned ticks = lsp_step(&g_p);
    for (unsigned i = 0; i < ticks; i++) send_tick();
    ls_ma_update_t ma;
    if (lsp_poll_ma(&g_p, &ma)) {
        pthread_mutex_lock(&g_ma_mtx);
        g_ma_pending = ma; g_ma_have = 1;
        pthread_cond_signal(&g_ma_cv);
        pthread_mutex_unlock(&g_ma_mtx);
    }
    if (g_p.t_ms % SNAP_EVERY_MS == 0) publish();
}

/* ---- input thread: LS_NAME_PLANT ---------------------------------------------- */
static void *input_thread(void *arg) {
    name_attach_t *att = arg;
    ls_rt_set_fifo(15);
    ls_rxbuf_t m;
    struct _msg_info info;
    for (;;) {
        rcvid_t rcvid = MsgReceive(att->chid, &m, sizeof m, &info);
        if (rcvid == -1) { if (errno == EINTR) continue; perror("plant: MsgReceive(input)"); break; }
        if (rcvid == 0) {
            /* LS_PULSE_ACTUATE is NOT accepted on the driver-input channel
             * (PR-1: a display could otherwise forge a brake release). */
            if (m.pulse.code == _PULSE_CODE_DISCONNECT) ConnectDetach(m.pulse.scoid);
            continue;
        }
        size_t got = (info.msglen > 0 && (size_t)info.msglen < sizeof m) ? (size_t)info.msglen : sizeof m;
        if (!ls_is_ls_msg(&m, got)) { ls_srv_reply_foreign(rcvid, &m); continue; }
        ls_msg_t msg;
        int e = ls_msg_decode(&m, got, &msg);
        if (e) { MsgError(rcvid, e); continue; }
        if (msg.hdr.type != LS_MSG_DRIVER_INPUT) { MsgError(rcvid, ENOSYS); continue; }
        int n = msg.u.driver.power_notch;
        if (n < 0 || n > 4 || msg.u.driver.service_brake > 3) { MsgError(rcvid, EINVAL); continue; }
        atomic_store_explicit(&g_drv_word, (uint32_t)n | ((uint32_t)msg.u.driver.service_brake << 8) | (1u << 16),
                              memory_order_relaxed);
        atomic_fetch_add_explicit(&g_drv_gen, 1, memory_order_release);
        ls_srv_ack(rcvid, g_nonce, msg.hdr.seq, ls_now_ns());
    }
    return NULL;
}

/* ---- MA thread: lineside sim -> enforcer ---------------------------------------- */
static void *ma_thread(void *arg) {
    (void)arg;
    ls_rt_set_fifo(50);
    int coid = -1;
    uint32_t seq = 0;
    for (;;) {
        pthread_mutex_lock(&g_ma_mtx);
        while (!g_ma_have) pthread_cond_wait(&g_ma_cv, &g_ma_mtx);
        ls_ma_update_t ma = g_ma_pending;
        g_ma_have = 0;
        pthread_mutex_unlock(&g_ma_mtx);
        for (int attempt = 0; attempt < 100; attempt++) {
            if (coid < 0) coid = name_open(LS_NAME_ENFORCER, 0);
            if (coid >= 0) {
                int e = ls_cli_send(coid, LS_MSG_MA_UPDATE, &ma, sizeof ma, g_nonce, ++seq, ls_now_ns());
                if (e == 0) break;
                fprintf(stderr, "plant: MA update to enforcer failed: %s\n", strerror(e));
                name_close(coid); coid = -1;
            }
            struct timespec ts = {0, 100 * 1000 * 1000};
            nanosleep(&ts, NULL);
            pthread_mutex_lock(&g_ma_mtx);       /* a newer MA supersedes this one */
            int newer = g_ma_have;
            pthread_mutex_unlock(&g_ma_mtx);
            if (newer) break;
        }
    }
    return NULL;
}

int main(int argc, char **argv) {
    const char *scenario = "demo", *track_path = NULL;
    double duration = 0;
    int prio = LS_PRIO_PLANT;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--scenario") && v) { scenario = v; i++; }
        else if (!strcmp(a, "--track") && v) { track_path = v; i++; }
        else if (!strcmp(a, "--seed") && v) { g_seed = strtoull(v, NULL, 0); i++; }
        else if (!strcmp(a, "--duration") && v) { duration = atof(v); i++; }
        else if (!strcmp(a, "--prio") && v) { prio = atoi(v); i++; }
        else if (!strcmp(a, "--tick-prio") && v) { g_tick_prio = atoi(v); i++; }
        else if (!strcmp(a, "--no-odo")) g_use_odo = 0;
        else if (!strcmp(a, "--no-ma")) g_use_ma = 0;
        else { fprintf(stderr, "usage: plant [--scenario S] [--track F] [--seed N] [--duration S] "
                               "[--prio P] [--tick-prio P] [--no-odo] [--no-ma]\n"); return 2; }
    }
    printf("plant: SIMULATED TRACK / TEST BENCH — scenario=%s seed=%" PRIu64 "\n", scenario, g_seed);
    const lsp_scenario_t *sc = lsp_scenario_by_name(scenario);
    if (!sc) { fprintf(stderr, "plant: unknown scenario %s\n", scenario); return 2; }
    g_sc = *sc;
    g_trk = LSP_TRACK_DEFAULT;
    if (track_path) {
        static ls_track_t t;
        int line = 0, rc = ls_track_load(track_path, &t, &line);
        if (rc) { fprintf(stderr, "plant: %s:%d: %s\n", track_path, line, ls_track_strerror(rc)); return 1; }
        if (lsp_track_from(&g_trk, &t)) { fprintf(stderr, "plant: track too large for plant model\n"); return 1; }
        if (t.start_mm != sc->start_pos_mm) {
            fprintf(stderr, "plant: track start_mm %" PRIu64 " != scenario start %" PRIu64 " (refusing)\n",
                    t.start_mm, sc->start_pos_mm);
            return 1;
        }
    }
    signal(SIGTERM, on_sig); signal(SIGINT, on_sig);
    ls_rt_lock_memory();
    g_nonce = ls_rt_boot_nonce();
    lsp_init(&g_p, &g_trk, &g_sc, NULL, g_seed);
    g_p.deadman_ms = (uint32_t)(LS_ACT_DEADMAN_NS / 1000000ull);   /* actuator dead-man armed */

    g_snap = ls_rt_shm_create(LSP_SHM_SNAP, sizeof(lsp_snap_t));
    if (!g_snap) die("shm " LSP_SHM_SNAP);
    g_ring = ls_rt_ring_create(LS_RING_TRUTH, LS_RING_DEFAULT_CAP, g_nonce);
    g_stamps = ls_rt_shm_create(LS_SHM_TICKSTAMP, sizeof(ls_tickstamp_shm_t));
    if (g_stamps) { g_stamps->version = LS_PROTO_VERSION; g_stamps->slots = LS_TICKSTAMP_SLOTS; }
    else fprintf(stderr, "plant: WARNING no %s (odo logs t_emit=0)\n", LS_SHM_TICKSTAMP);
    if (!g_ring) fprintf(stderr, "plant: WARNING no truth ring (continuing without trace)\n");

    if (g_use_odo) {
        for (int i = 0; i < 50 && g_odo < 0; i++) {
            g_odo = open(LS_PATH_ODO, O_RDWR);
            if (g_odo < 0) { struct timespec ts = {0, 100000000}; nanosleep(&ts, NULL); }
        }
        if (g_odo < 0) die("open " LS_PATH_ODO);
    }

    name_attach_t *act = name_attach(NULL, LS_NAME_PLANT_ACT, 0);
    if (!act) die("name_attach " LS_NAME_PLANT_ACT);
    name_attach_t *inp = name_attach(NULL, LS_NAME_PLANT, 0);
    if (!inp) die("name_attach " LS_NAME_PLANT);

    pthread_t th_in, th_ma;
    if (pthread_create(&th_in, NULL, input_thread, inp)) die("pthread_create input");
    if (g_use_ma && pthread_create(&th_ma, NULL, ma_thread, NULL)) die("pthread_create ma");
    if (!g_use_ma) { ls_ma_update_t ma; (void)lsp_poll_ma(&g_p, &ma); }

    if (ls_rt_set_fifo(prio)) fprintf(stderr, "plant: running without FIFO %d\n", prio);

    int self = ConnectAttach(ND_LOCAL_NODE, 0, act->chid, _NTO_SIDE_CHANNEL, 0);
    if (self == -1) die("ConnectAttach");
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, self, prio, PULSE_STEP, 0);
    timer_t tid;
    if (timer_create(CLOCK_MONOTONIC, &ev, &tid) == -1) die("timer_create");
    struct itimerspec its = { .it_value = {0, 1000000}, .it_interval = {0, 1000000} };
    if (timer_settime(tid, 0, &its, NULL) == -1) die("timer_settime");

    publish();
    uint64_t t0 = ls_mono_ns();
    uint64_t end_ms = duration > 0 ? (uint64_t)(duration * 1000.0) : UINT64_MAX;
    ls_rxbuf_t m;
    while (!g_stop && g_p.t_ms < end_ms) {
        rcvid_t rcvid = MsgReceive(act->chid, &m, sizeof m, NULL);
        if (rcvid == -1) { if (errno == EINTR) continue; die("MsgReceive"); }
        if (rcvid > 0) { ls_srv_reply_foreign(rcvid, &m); continue; }  /* no messages on this channel */
        switch (m.pulse.code) {
        case PULSE_STEP: {
            uint64_t due = (ls_mono_ns() - t0) / LS_PLANT_STEP_NS;
            unsigned n = 0;
            while (g_p.t_ms < due && n < MAX_CATCHUP_STEPS) { one_step(); n++; }
            if (g_p.t_ms < due) {           /* fell behind by more than the bound: re-base, count */
                g_overrun_steps += due - g_p.t_ms;
                t0 += (due - g_p.t_ms) * LS_PLANT_STEP_NS;
            }
            break;
        }
        case LS_PULSE_ACTUATE:
            lsp_apply_actuate(&g_p, (uint32_t)m.pulse.value.sival_int);
            break;
        case _PULSE_CODE_DISCONNECT:
            ConnectDetach(m.pulse.scoid);
            break;
        default:
            break;
        }
    }
    printf("plant: stop t=%.3f s pos=%.2f m ticks=%" PRIu64 " tick_send_fail=%" PRIu64
           " overrun_steps=%" PRIu64 " (SIMULATED)\n",
           g_p.t_ms / 1000.0, g_p.pos_m, g_tick_seq, g_tick_fail, g_overrun_steps);
    return 0;
}
