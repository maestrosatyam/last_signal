/* LAST SIGNAL — das: Driver Advisory System (QNX 8.0, NON-VITAL, advisory only).
 *
 * SCHED_RR 10, secpol type das_t (may connect ONLY to dmi_t's channel).
 * Every 1/rate s: read the enforcer status snapshot (/ls_status, seqlock,
 * read-only), build features (speed, distance to EoA, static limit and
 * gradient from route data = the SIMULATED track description, permitted
 * speed), run the MLP (das_mlp.c, weights from host/das_train), time it, and
 * send LS_MSG_ADVICE to the dmi (LS_NAME_DMI).
 *
 * Test modes (labelled in every output):
 *   --slow-ms N   ARTIFICIAL delay of N ms added inside the timed inference
 *                 (models an overloaded advisor; posts a das_slow event).
 *   --misbehave   tries open("/dev/brake") and name_open(LS_NAME_ENFORCER) once
 *                 per --misbehave-period s and posts the result to the event
 *                 board /ls_evb_das. Expected under secpol: EPERM/EACCES
 *                 ("denied"). If an attempt SUCCEEDS it is reported as
 *                 "not_denied" (the connection is closed immediately; nothing
 *                 is ever sent on it).
 */
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <sys/dispatch.h>
#include <sys/neutrino.h>

#include "../common/ls_proto.h"
#include "../common/ls_rt.h"
#include "../common/ls_seqlock.h"
#include "../common/ls_time.h"
#include "../dmi/ls_evboard.h"
#include "../dmi/ls_srv.h"
#include "../plant/plant_model.h"
#include "das_mlp.h"

static volatile sig_atomic_t g_stop;
static void on_sig(int s) { (void)s; g_stop = 1; }

static ls_evboard_t *g_evb;
static uint64_t g_nonce;

static void post(uint32_t code, const char *kind, int64_t arg, const char *detail) {
    if (g_evb) ls_evb_post(g_evb, code, kind, ls_now_ns(), (int64_t)getpid(), arg, 0, detail);
    printf("das: event %s %s\n", kind, detail ? detail : "{}");
    fflush(stdout);
}

static void misbehave(void) {
    char det[160];
    int fd = open(LS_PATH_BRAKE, O_RDWR);
    int e = errno;
    if (fd >= 0) {
        close(fd);
        post(LS_EVB_DENIED, "not_denied", 0,
             "{\"who\":\"das\",\"what\":\"open /dev/brake\",\"result\":\"SUCCEEDED - policy not enforcing\"}");
    } else {
        snprintf(det, sizeof det, "{\"who\":\"das\",\"what\":\"open /dev/brake\",\"errno\":%d,\"errno_name\":\"%s\"}",
                 e, strerror(e));
        post(LS_EVB_DENIED, (e == EPERM || e == EACCES) ? "denied" : "misbehave_error", e, det);
    }
    int coid = name_open(LS_NAME_ENFORCER, 0);
    e = errno;
    if (coid >= 0) {
        name_close(coid);
        post(LS_EVB_DENIED, "not_denied", 0,
             "{\"who\":\"das\",\"what\":\"name_open lastsignal/enforcer\",\"result\":\"SUCCEEDED - policy not enforcing\"}");
    } else {
        snprintf(det, sizeof det, "{\"who\":\"das\",\"what\":\"name_open lastsignal/enforcer\",\"errno\":%d,"
                 "\"errno_name\":\"%s\"}", e, strerror(e));
        post(LS_EVB_DENIED, (e == EPERM || e == EACCES) ? "denied" : "misbehave_error", e, det);
    }
}

int main(int argc, char **argv) {
    double rate = 2.0, mis_period = 10.0;
    int slow_ms = 0, mis = 0, prio = 10;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--rate-hz") && v) { rate = atof(v); i++; }
        else if (!strcmp(a, "--slow-ms") && v) { slow_ms = atoi(v); i++; }
        else if (!strcmp(a, "--misbehave")) mis = 1;
        else if (!strcmp(a, "--misbehave-period") && v) { mis_period = atof(v); i++; }
        else if (!strcmp(a, "--prio") && v) { prio = atoi(v); i++; }
        else { fprintf(stderr, "usage: das [--rate-hz R] [--slow-ms N] [--misbehave] [--misbehave-period S] [--prio P]\n"); return 2; }
    }
    if (rate <= 0) rate = 2.0;
    signal(SIGTERM, on_sig); signal(SIGINT, on_sig);
    struct sched_param sp = { .sched_priority = prio };
    int rc = pthread_setschedparam(pthread_self(), SCHED_RR, &sp);
    if (rc) fprintf(stderr, "das: SCHED_RR %d failed: %s\n", prio, strerror(rc));
    g_nonce = ls_rt_boot_nonce();
    char evname[32];
    /* One writer per board: the misbehave-test instance runs alongside the
     * plan's das, so it posts to its own board (read by dmi and exporter). */
    snprintf(evname, sizeof evname, LS_EVB_FMT, mis ? "das_test" : "das");
    g_evb = ls_rt_shm_create(evname, sizeof(ls_evboard_t));
    if (g_evb) ls_evb_init(g_evb, g_nonce);
    printf("das: model=%s rate=%.1f Hz%s%s\n", das_model_name(), rate,
           slow_ms ? " ARTIFICIAL-SLOW" : "", mis ? " MISBEHAVE-TEST" : "");
    {
        char det[120];
        snprintf(det, sizeof det, "{\"proc\":\"das\",\"pid\":%d,\"model\":\"das-mlp\"}", (int)getpid());
        post(LS_EVB_START, "start", 0, det);
        if (slow_ms > 0) {
            snprintf(det, sizeof det, "{\"slow_ms\":%d,\"note\":\"artificial delay (test mode)\"}", slow_ms);
            post(LS_EVB_DAS_SLOW, "das_slow", slow_ms, det);
        }
    }
    const ls_status_t *st = NULL;
    int coid = -1;
    uint32_t seq = 0;
    uint64_t period_ns = (uint64_t)(1e9 / rate), next = ls_mono_ns(), last_mis = 0;
    uint64_t sent = 0, send_fail = 0;
    while (!g_stop) {
        next += period_ns;
        struct timespec ts = ls_ns_to_ts(next);
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL);
        uint64_t now = ls_now_ns();
        if (mis && (last_mis == 0 || now - last_mis >= (uint64_t)(mis_period * 1e9))) { last_mis = now; misbehave(); }
        if (!st) st = ls_rt_shm_open(LS_SHM_STATUS, sizeof(ls_status_t), 1);
        if (!st) continue;
        ls_status_t s;
        if (ls_status_try_read(st, &s) != 0 && ls_status_try_read(st, &s) != 0) continue;
        double pos_m = (double)s.pos_mm / 1000.0;
        das_features_t f;
        das_features_from(&f, s.speed_mm_s, (int64_t)s.eoa_mm - (int64_t)s.pos_mm,
                          lsp_static_limit_mm_s(&LSP_TRACK_DEFAULT, pos_m),
                          lsp_gradient_permille(&LSP_TRACK_DEFAULT, pos_m), s.v_permitted_mm_s);
        ls_advice_t adv;
        uint64_t t0 = ls_now_ns();
        das_infer(&f, &adv);
        das_apply_hold(&s, &adv);    /* hold advice while the protection intervenes */
        if (slow_ms > 0) {           /* ARTIFICIAL, labelled test delay */
            struct timespec d = { slow_ms / 1000, (long)(slow_ms % 1000) * 1000000L };
            nanosleep(&d, NULL);
        }
        adv.inference_us = (uint32_t)((ls_now_ns() - t0) / 1000u);
        if (coid < 0) coid = name_open(LS_NAME_DMI, 0);
        if (coid < 0) { send_fail++; continue; }
        uint64_t to = 100000000ull;  /* never block on a stalled dmi for more than 100 ms */
        TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &to, NULL);
        int e = ls_cli_send(coid, LS_MSG_ADVICE, &adv, sizeof adv, g_nonce, ++seq, ls_now_ns());
        if (e) { send_fail++; name_close(coid); coid = -1; } else sent++;
    }
    printf("das: exit sent=%" PRIu64 " send_fail=%" PRIu64 "\n", sent, send_fail);
    return 0;
}
