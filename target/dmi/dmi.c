/* LAST SIGNAL — dmi: driver display gateway (QNX 8.0, NON-VITAL, killable).
 *
 * SCHED_RR 12, secpol type dmi_t. Restarted by HAM (or lsrun fallback).
 *   - HTTP/1.1 on :8080 (lshttp.c, poll(), all sockets non-blocking): static
 *     web assets from --web, SSE /events, POST /input.
 *   - Reads the enforcer status snapshot /ls_status (seqlock, read-only map;
 *     ls_status_try_read, at most 3 tries, never waits on the writer) and the
 *     SIMULATED plant truth snapshot /ls_plant (TEST BENCH panel only).
 *   - Receives LS_MSG_ADVICE from das on LS_NAME_DMI (separate thread).
 *   - Reads event boards /ls_evb_das, /ls_evb_das_test, /ls_evb_lsrun (denied/kill/restart).
 *   - POST /input -> LS_MSG_DRIVER_INPUT to the plant (notch, service brake)
 *     and to the enforcer (acknowledge), each MsgSend bounded by
 *     TimerTimeout(50 ms) so a busy peer cannot wedge the dmi.
 *
 * usage: dmi [--port 8080] [--web /data/lastsignal/web] [--source qnx-qemu] [--prio 12]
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
#include <sys/mman.h>
#include <sys/neutrino.h>

#include "../common/ls_msg.h"
#include "../common/ls_proto.h"
#include "../common/ls_rt.h"
#include "../common/ls_seqlock.h"
#include "../common/ls_time.h"
#include "../das/das_weights.h"
#include "../plant/plant_snap.h"
#include "dmi_core.h"
#include "ls_evboard.h"
#include "ls_json.h"
#include "ls_srv.h"
#include "lshttp.h"

#define SEND_TIMEOUT_NS 50000000ull

static const char *g_source = "qnx";
static uint64_t g_nonce;
static uint32_t g_seq;
static dmi_core_t g_core;
static lshttp_t *g_http;
static volatile sig_atomic_t g_stop;

/* advice mailbox (advice thread -> main loop) */
static pthread_mutex_t g_adv_mtx = PTHREAD_MUTEX_INITIALIZER;
static ls_advice_t g_adv;
static uint64_t g_adv_t_ns, g_adv_gen;

static void on_sig(int s) { (void)s; g_stop = 1; }
static void emit(void *ctx, const char *json, size_t n) { (void)ctx; lshttp_broadcast(g_http, json, n); }

/* --- bounded MsgSend to a named peer -------------------------------------------- */
static int send_bounded(int *coid, const char *name, const ls_driver_input_t *in) {
    if (*coid < 0) *coid = name_open(name, 0);
    if (*coid < 0) return errno;
    uint64_t to = SEND_TIMEOUT_NS;
    TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &to, NULL);
    int e = ls_cli_send(*coid, LS_MSG_DRIVER_INPUT, in, sizeof *in, g_nonce, ++g_seq, ls_now_ns());
    if (e != 0 && e != EINVAL && e != EBADMSG) { name_close(*coid); *coid = -1; }
    return e;
}

static int on_post(void *ctx, const char *path, const char *body, size_t len, char *resp, size_t cap) {
    (void)ctx;
    static int coid_plant = -1, coid_enf = -1;
    static ls_driver_input_t last;
    if (strcmp(path, "/input") != 0) { snprintf(resp, cap, "{\"ok\":false,\"error\":\"no such endpoint\"}"); return 404; }
    ls_driver_input_t in = last;
    in.acknowledge = 0;
    if (ls_json_parse_driver_input(body, len, &in) != 0) {
        snprintf(resp, cap, "{\"ok\":false,\"error\":\"bad input\"}"); return 400;
    }
    int ep = 0, ee = 0;
    ls_driver_input_t to_plant = in; to_plant.acknowledge = 0;
    ep = send_bounded(&coid_plant, LS_NAME_PLANT, &to_plant);
    if (in.acknowledge) ee = send_bounded(&coid_enf, LS_NAME_ENFORCER, &in);
    last = in; last.acknowledge = 0;
    char det[200];
    snprintf(det, sizeof det, "{\"power_notch\":%d,\"service_brake\":%u,\"acknowledge\":%u,"
             "\"plant_errno\":%d,\"enforcer_errno\":%d}", in.power_notch, in.service_brake,
             in.acknowledge, ep, ee);
    dmi_core_event(&g_core, ls_now_ns(), "driver_input", det);
    snprintf(resp, cap, "{\"ok\":%s,\"plant\":\"%s\",\"enforcer\":\"%s\"}", (ep || ee) ? "false" : "true",
             ep ? strerror(ep) : "ok", in.acknowledge ? (ee ? strerror(ee) : "ok") : "n/a");
    return (ep || ee) ? 503 : 200;
}

static void on_sse_open(void *ctx, lshttp_t *h, int client) {
    (void)ctx;
    char buf[2048];
    /* The plant runs LSP_TRACK_DEFAULT (unit-tested to equal target/plant/tracks/<scenario>.txt). */
    size_t tn = ls_json_track(buf, sizeof buf, g_source, &LSP_TRACK_DEFAULT, 50000);
    if (tn) lshttp_send_to(h, client, buf, tn);
    char det[200];
    snprintf(det, sizeof det, "{\"proc\":\"dmi\",\"boot_nonce\":%" PRIu64 "}", g_nonce);
    size_t n = ls_json_event(buf, sizeof buf, g_source, ls_now_ns(), "hello", det, 0);
    if (n) lshttp_send_to(h, client, buf, n);
}

/* --- advice receiver: LS_NAME_DMI ------------------------------------------------- */
static void *advice_thread(void *arg) {
    name_attach_t *att = arg;
    ls_rxbuf_t m;
    struct _msg_info info;
    for (;;) {
        rcvid_t rcvid = MsgReceive(att->chid, &m, sizeof m, &info);
        if (rcvid == -1) { if (errno == EINTR) continue; perror("dmi: MsgReceive"); return NULL; }
        if (rcvid == 0) {
            if (m.pulse.code == _PULSE_CODE_DISCONNECT) ConnectDetach(m.pulse.scoid);
            continue;
        }
        size_t got = (info.msglen > 0 && (size_t)info.msglen < sizeof m) ? (size_t)info.msglen : sizeof m;
        if (!ls_is_ls_msg(&m, got)) { ls_srv_reply_foreign(rcvid, &m); continue; }
        ls_msg_t msg;
        int e = ls_msg_decode(&m, got, &msg);
        if (e) { MsgError(rcvid, e); continue; }
        if (msg.hdr.type != LS_MSG_ADVICE || msg.u.advice.action > LS_ADVICE_SUSPENDED) { MsgError(rcvid, EINVAL); continue; }
        pthread_mutex_lock(&g_adv_mtx);
        g_adv = msg.u.advice;
        g_adv_t_ns = msg.hdr.t_mono_ns;
        g_adv_gen++;
        pthread_mutex_unlock(&g_adv_mtx);
        ls_srv_ack(rcvid, g_nonce, msg.hdr.seq, ls_now_ns());
    }
}

/* --- dmi start counter: tells the UI whether this is a restart ---------------------- */
typedef struct { uint32_t magic, starts; uint64_t last_nonce; } dmi_state_t;

static void announce_start(void) {
    dmi_state_t *s = ls_rt_shm_create("/ls_dmi_state", sizeof *s);
    uint32_t starts = 1; int restart = 0;
    if (s) {
        if (s->magic == 0x4C53444Du) { starts = s->starts + 1; restart = 1; }
        s->magic = 0x4C53444Du; s->starts = starts; s->last_nonce = g_nonce;
    }
    char det[200];
    snprintf(det, sizeof det, "{\"proc\":\"dmi\",\"boot_nonce\":%" PRIu64 ",\"starts\":%u,\"restart\":%s}",
             g_nonce, starts, restart ? "true" : "false");
    dmi_core_event(&g_core, ls_now_ns(), "dmi_start", det);
    printf("dmi: start #%u%s\n", starts, restart ? " (restart)" : "");
}

static const void *map_ro(const char *name, size_t bytes) {
    return ls_rt_shm_open(name, bytes, 1);
}

int main(int argc, char **argv) {
    const char *web = "/data/lastsignal/web";
    int port = 8080, prio = 12;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--port") && v) { port = atoi(v); i++; }
        else if (!strcmp(a, "--web") && v) { web = v; i++; }
        else if (!strcmp(a, "--source") && v) { g_source = v; i++; }
        else if (!strcmp(a, "--prio") && v) { prio = atoi(v); i++; }
        else { fprintf(stderr, "usage: dmi [--port P] [--web DIR] [--source LABEL] [--prio P]\n"); return 2; }
    }
    signal(SIGPIPE, SIG_IGN); signal(SIGTERM, on_sig); signal(SIGINT, on_sig);
    struct sched_param sp = { .sched_priority = prio };
    int rc = pthread_setschedparam(pthread_self(), SCHED_RR, &sp);
    if (rc) fprintf(stderr, "dmi: SCHED_RR %d failed: %s\n", prio, strerror(rc));
    g_nonce = ls_rt_boot_nonce();
    dmi_core_init(&g_core, g_source, emit, NULL, ls_now_ns());

    lshttp_cb_t cb = { .on_post = on_post, .on_sse_open = on_sse_open, .ctx = NULL, .source = g_source };
    g_http = lshttp_open(NULL, (uint16_t)port, web, &cb);
    if (!g_http) { fprintf(stderr, "dmi: listen :%d: %s\n", port, strerror(errno)); return 1; }
    printf("dmi: http://0.0.0.0:%d/ web=%s source=%s\n", port, web, g_source);

    name_attach_t *att = name_attach(NULL, LS_NAME_DMI, 0);
    if (!att) fprintf(stderr, "dmi: name_attach %s: %s (no advice)\n", LS_NAME_DMI, strerror(errno));
    else {
        pthread_t th;
        pthread_attr_t pa;
        pthread_attr_init(&pa);
        pthread_attr_setinheritsched(&pa, PTHREAD_INHERIT_SCHED);
        if (pthread_create(&th, &pa, advice_thread, att)) perror("dmi: pthread_create");
    }
    announce_start();

    const ls_status_t *st = NULL;
    const lsp_snap_t *ps = NULL;
    const ls_evboard_t *evb[3] = {NULL, NULL, NULL};
    static const char *evb_names[3] = {"das", "das_test", "lsrun"};
    ls_evb_reader_t rd[3];
    memset(rd, 0, sizeof rd);
    uint64_t adv_seen = 0, last_truth = 0, last_metrics = 0, last_retry = 0;
    uint64_t status_fail = 0;

    while (!g_stop) {
        lshttp_poll(g_http, 10, -1, NULL);
        uint64_t now = ls_now_ns();

        if (now - last_retry > 1000000000ull) {          /* (re)attach shared objects lazily */
            last_retry = now;
            if (!st) st = map_ro(LS_SHM_STATUS, sizeof(ls_status_t));
            if (!ps) ps = map_ro(LSP_SHM_SNAP, sizeof(lsp_snap_t));
            for (int i = 0; i < 3; i++) if (!evb[i]) {
                char nm[32];
                snprintf(nm, sizeof nm, LS_EVB_FMT, evb_names[i]);
                evb[i] = map_ro(nm, sizeof(ls_evboard_t));
            }
        }
        if (st) {
            ls_status_t s;
            int ok = -1;
            for (int t = 0; t < 3 && ok != 0; t++) ok = ls_status_try_read(st, &s);
            if (ok == 0) dmi_core_on_status(&g_core, &s); else status_fail++;
        }
        if (ps && now - last_truth >= 50000000ull) {
            lsp_snap_t t;
            int ok = -1;
            for (int k = 0; k < 3 && ok != 0; k++) ok = lsp_snap_try_read(ps, &t);
            if (ok == 0 && t.version == 1) { dmi_core_on_truth(&g_core, &t); last_truth = now; }
        }
        pthread_mutex_lock(&g_adv_mtx);
        int new_adv = g_adv_gen != adv_seen;
        ls_advice_t a = g_adv; uint64_t at = g_adv_t_ns;
        adv_seen = g_adv_gen;
        pthread_mutex_unlock(&g_adv_mtx);
        if (new_adv) dmi_core_on_advice(&g_core, &a, at, DAS_MODEL_NAME);
        for (int i = 0; i < 3; i++) {
            ls_evb_slot_t e;
            int budget = 16;
            while (evb[i] && budget-- && ls_evb_next(evb[i], &rd[i], &e)) dmi_core_on_event(&g_core, &e);
        }
        if (now - last_metrics >= 1000000000ull) {
            last_metrics = now;
            lshttp_stats_t hs;
            lshttp_get_stats(g_http, &hs);
            dmi_core_metrics(&g_core, now, hs.sse_clients, hs.sse_dropped, 0);
        }
    }
    lshttp_close(g_http);
    printf("dmi: exit (status read retries exhausted %" PRIu64 " times)\n", status_fail);
    return 0;
}
