/* LAST SIGNAL — exporter: drains the SPSC trace rings (/ls_ring_<name>) and
 * streams decoded NDJSON over TCP (:9100) to the host bench/relay.
 *
 * NON-VITAL, secpol type exporter_t. Priority: inherited from the launcher
 * (`on -p 22r` in the lsrun plans, above the stress load 11..20, below every
 * vital process); --prio P overrides. (Until 2026-12-15 it always reset itself
 * to RR 9, below the load, and stalled for the whole stress window.) Plain POSIX (shm + sockets +
 * poll), so it also builds and is tested on the host (DEV ONLY there).
 *
 * - Never blocks a producer: rings are SPSC with producer-side drop counting
 *   (target/common/ls_ring.h); the exporter only advances `tail`.
 * - Rings are attached lazily and re-attached when the producer restarts
 *   (magic/nonce change).
 * - Every record drained is written to every connected client (bounded 1 MiB
 *   buffer per client; overflow drops lines for that client, counted) and to
 *   --out FILE if given. Records drained while no client is connected and no
 *   --out is given are counted as "unsent".
 * - Once per second: {"type":"metrics", ... per-ring records/drops ...},
 *   {"type":"aspects"} (lineside aspects from the SIMULATED plant snapshot
 *   /ls_plant) and {"type":"health"} for brake and vitalwd (from their
 *   read-only seqlock snapshots LS_SHM_BRAKE / LS_SHM_VITALWD; alive = a
 *   consistent snapshot published < 1 s ago). docs/STREAM.md.
 * - Platform event boards (/ls_evb_das, /ls_evb_das_test, /ls_evb_lsrun:
 *   denied / not_denied / kill / restart / das_slow / start, ls_evboard.h) are
 *   drained as {"type":"event","kind":<kind>,"detail":{board,pid,arg,...}}
 *   with the producer's own CLOCK_MONOTONIC t_ns; lost events are counted in
 *   metrics ("evb_lost").
 * - {"type":"run"} (run id, condition, target identity, boot nonces) is the
 *   first line of --out and of every client connection, followed by aspects.
 *
 * usage: exporter [--port 9100] [--rings cycles,ticks,truth,...] [--source qnx-qemu]
 *                 [--out FILE] [--duration S] [--prio P]
 *                 [--run-id ID] [--condition A|B|C] [--target-id STR (default: uname)]
 */
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

#include "../common/ls_proto.h"
#include "../common/ls_ring.h"
#include "../common/ls_rt.h"
#include "../common/ls_time.h"
#include "../common/ls_seqlock.h"
#include "../dmi/ls_evboard.h"
#include "../dmi/ls_json.h"
#include "../plant/plant_snap.h"

#define MAX_RINGS   16
#define MAX_CLIENTS 4
#define CLIENT_BUF  (1u << 20)
#define DRAIN_BATCH 4096

typedef struct {
    char name[32];
    ls_ring_t *r;
    size_t bytes;
    uint64_t nonce, records, last_drops, t_retry;
} ring_t;

typedef struct { int fd; char *buf; size_t len, off; uint64_t dropped; } client_t;

static volatile sig_atomic_t g_stop;
static void on_sig(int s) { (void)s; g_stop = 1; }

static ring_t g_rings[MAX_RINGS];
static int g_nrings;
static client_t g_cli[MAX_CLIENTS];
static FILE *g_out;
static const char *g_source = "qnx";
static uint64_t g_lines, g_unsent, g_client_drops;
static const char *g_run_id = "", *g_condition = "";
static char g_target_id[256];
static uint64_t g_nonce;

/* read-only snapshots (mapped lazily, retried once per second) */
static const ls_status_t      *g_st;
static const lsp_snap_t       *g_plant;
static const ls_brake_shm_t   *g_brake;
static const ls_vitalwd_shm_t *g_vwd;

static void map_snapshots(void) {
    if (!g_st)    g_st = ls_rt_shm_open(LS_SHM_STATUS, sizeof(ls_status_t), 1);
    if (!g_plant) g_plant = ls_rt_shm_open(LSP_SHM_SNAP, sizeof(lsp_snap_t), 1);
    if (!g_brake) g_brake = ls_rt_shm_open(LS_SHM_BRAKE, sizeof(ls_brake_shm_t), 1);
    if (!g_vwd)   g_vwd = ls_rt_shm_open(LS_SHM_VITALWD, sizeof(ls_vitalwd_shm_t), 1);
}

/* seqlock read with a few retries (non-vital reader may spin briefly) */
static int snap_read(const volatile uint32_t *seq, void *dst, const void *src, size_t n) {
    for (int i = 0; i < 8; i++) if (ls_seq_try_read(seq, dst, src, n) == 0) return 0;
    return -1;
}

static void detach(ring_t *rg) {
    if (rg->r) munmap(rg->r, rg->bytes);
    rg->r = NULL; rg->bytes = 0;
}

static void attach(ring_t *rg, uint64_t now) {
    if (rg->r || now - rg->t_retry < 1000000000ull) return;
    rg->t_retry = now;
    char shm[1400];   /* large: silences a gcc -Wformat-truncation false positive */
    snprintf(shm, sizeof shm, LS_SHM_RING_FMT, rg->name);
    ls_ring_t *h = ls_rt_shm_open(shm, sizeof(ls_ring_t), 0);
    if (!h) return;
    int ok = ls_ring_valid(h) == 0;
    uint32_t cap = h->capacity;
    munmap(h, sizeof(ls_ring_t));
    if (!ok) return;
    size_t bytes = ls_ring_bytes(cap);
    ls_ring_t *r = ls_rt_shm_open(shm, bytes, 0);
    if (!r) return;
    if (ls_ring_valid(r) != 0 || r->capacity != cap) { munmap(r, bytes); return; }
    rg->r = r; rg->bytes = bytes; rg->nonce = r->nonce;
    rg->last_drops = ls_ring_drops(r);
    fprintf(stderr, "exporter: attached %s (capacity %u)\n", shm, cap);
}

static void out_line(const char *json, size_t n) {
    if (!n) return;
    g_lines++;
    int sent = 0;
    if (g_out) { fwrite(json, 1, n, g_out); fputc('\n', g_out); sent = 1; }
    for (int i = 0; i < MAX_CLIENTS; i++) {
        client_t *c = &g_cli[i];
        if (c->fd < 0) continue;
        sent = 1;
        if (c->off && c->off == c->len) c->off = c->len = 0;
        if (c->len + n + 1 > CLIENT_BUF) {
            if (c->off) { memmove(c->buf, c->buf + c->off, c->len - c->off); c->len -= c->off; c->off = 0; }
            if (c->len + n + 1 > CLIENT_BUF) { c->dropped++; g_client_drops++; continue; }
        }
        memcpy(c->buf + c->len, json, n);
        c->buf[c->len + n] = '\n';
        c->len += n + 1;
    }
    if (!sent) g_unsent++;
}

static void drain(ring_t *rg) {
    if (!rg->r) return;
    if (ls_ring_valid(rg->r) != 0 || rg->r->nonce != rg->nonce) {   /* producer restarted */
        char det[128];
        snprintf(det, sizeof det, "{\"ring\":\"%.31s\",\"reason\":\"producer restart\"}", rg->name);
        char buf[256];
        out_line(buf, ls_json_event(buf, sizeof buf, g_source, ls_now_ns(), "ring_reattach", det, 0));
        detach(rg);
        rg->t_retry = 0;
        return;
    }
    ls_trace_t rec;
    char buf[1024];
    for (int k = 0; k < DRAIN_BATCH && ls_ring_pop(rg->r, &rec); k++) {
        size_t n;
        switch (rec.kind) {
        case LS_TR_CYCLE: n = ls_json_cycle(buf, sizeof buf, g_source, &rec); break;
        case LS_TR_TICK:  n = ls_json_tick(buf, sizeof buf, g_source, &rec); break;
        case LS_TR_TRUTH: n = ls_json_truth_rec(buf, sizeof buf, g_source, &rec); break;
        case LS_TR_EVENT: n = ls_json_vevent(buf, sizeof buf, g_source, rg->name, &rec); break;
        default:          n = ls_json_trace(buf, sizeof buf, g_source, rg->name, &rec); break;
        }
        out_line(buf, n);
        rg->records++;
    }
}

/* ---- platform event boards (non-vital; readers never affect the writer) ---- */
#define N_EVB 3
static const char *g_evb_names[N_EVB] = {"das", "das_test", "lsrun"};
static const ls_evboard_t *g_evb[N_EVB];
static ls_evb_reader_t g_evb_rd[N_EVB];
static uint64_t g_evb_lines;

static void drain_boards(void) {
    for (int i = 0; i < N_EVB; i++) {
        if (!g_evb[i]) continue;
        ls_evb_slot_t e;
        for (int k = 0; k < (int)LS_EVB_SLOTS && ls_evb_next(g_evb[i], &g_evb_rd[i], &e); k++) {
            char det[320], buf[640];
            const char *d = e.detail[0] == '{' ? e.detail + 1 : "}";
            while (*d == ' ') d++;
            snprintf(det, sizeof det, "{\"board\":\"%s\",\"pid\":%" PRId64 ",\"arg\":%" PRId64
                     ",\"restarts\":%" PRIu32 "%s%s", g_evb_names[i], e.pid, e.arg, e.restarts,
                     *d == '}' ? "" : ",", d);
            out_line(buf, ls_json_event(buf, sizeof buf, g_source, e.t_ns, e.kind, det, 0));
            g_evb_lines++;
        }
    }
}

static void map_boards(void) {
    for (int i = 0; i < N_EVB; i++) if (!g_evb[i]) {
        char nm[32];
        snprintf(nm, sizeof nm, LS_EVB_FMT, g_evb_names[i]);
        g_evb[i] = ls_rt_shm_open(nm, sizeof(ls_evboard_t), 1);
    }
}

static void client_line(client_t *c, const char *json, size_t n) {
    if (!n || c->fd < 0 || c->len + n + 1 > CLIENT_BUF) return;
    memcpy(c->buf + c->len, json, n);
    c->buf[c->len + n] = '\n';
    c->len += n + 1;
}

static size_t json_run(char *buf, size_t cap, uint64_t now) {
    char id[128], cond[16], tgt[300];
    ls_json_escape(id, sizeof id, g_run_id);
    ls_json_escape(cond, sizeof cond, g_condition);
    ls_json_escape(tgt, sizeof tgt, g_target_id);
    uint64_t vital_nonce = 0;
    ls_status_t st;
    if (g_st && snap_read(&g_st->seqlock, (char *)&st + LS_STATUS_PAYLOAD_OFF,
                          (const char *)g_st + LS_STATUS_PAYLOAD_OFF, LS_STATUS_PAYLOAD_LEN) == 0)
        vital_nonce = st.boot_nonce;
    int n = snprintf(buf, cap, "{\"v\":%d,\"type\":\"run\",\"source\":\"%s\",\"t_ns\":%" PRIu64
                     ",\"run_id\":\"%s\",\"condition\":\"%s\",\"target\":\"%s\",\"boot_nonce\":%" PRIu64
                     ",\"vital_boot_nonce\":%" PRIu64 "}",
                     LS_STREAM_SCHEMA, g_source, now, id, cond, tgt, g_nonce, vital_nonce);
    return (n > 0 && (size_t)n < cap) ? (size_t)n : 0;
}

static size_t json_aspects(char *buf, size_t cap, uint64_t now) {
    static lsp_snap_t p;
    if (!g_plant || snap_read(&g_plant->seqlock, (char *)&p + sizeof p.seqlock,
                              (const char *)g_plant + sizeof p.seqlock, sizeof p - sizeof p.seqlock) != 0)
        return 0;
    int n = snprintf(buf, cap, "{\"v\":%d,\"type\":\"aspects\",\"source\":\"%s\",\"t_ns\":%" PRIu64
                     ",\"label\":\"SIMULATED TRACK / TEST BENCH\",\"signals\":[", LS_STREAM_SCHEMA, g_source, now);
    const uint32_t ns = p.n_signals < LSP_MAX_SIGNALS ? p.n_signals : LSP_MAX_SIGNALS;
    for (uint32_t i = 0; i < ns && n > 0 && (size_t)n < cap; i++)
        n += snprintf(buf + n, cap - (size_t)n, "%s{\"id\":%" PRIu32 ",\"pos_mm\":%" PRIu64 ",\"aspect\":\"%s\"}",
                      i ? "," : "", p.signal_id[i], p.signal_pos_mm[i], ls_json_aspect_name(p.aspect[i]));
    if (n > 0 && (size_t)n < cap) n += snprintf(buf + n, cap - (size_t)n, "]}");
    return (n > 0 && (size_t)n < cap) ? (size_t)n : 0;
}

static int fresh(uint64_t t_pub, uint64_t now) {
    return t_pub && t_pub <= now + 1000000ull && now - t_pub < 1000000000ull;
}

static void health(uint64_t now) {
    char buf[600];
    int n;
    ls_brake_shm_t b;
    int have_b = g_brake && snap_read(&g_brake->seqlock, (char *)&b + sizeof b.seqlock,
                                      (const char *)g_brake + sizeof b.seqlock, sizeof b - sizeof b.seqlock) == 0
                 && b.version == LS_PROTO_VERSION;
    int act_latch = -1;
    static lsp_snap_t p;
    if (g_plant && snap_read(&g_plant->seqlock, (char *)&p + sizeof p.seqlock,
                             (const char *)g_plant + sizeof p.seqlock, sizeof p - sizeof p.seqlock) == 0)
        act_latch = p.act_latch;
    if (have_b)
        n = snprintf(buf, sizeof buf, "{\"v\":%d,\"type\":\"health\",\"source\":\"%s\",\"t_ns\":%" PRIu64
                     ",\"proc\":\"brake\",\"alive\":%s,\"pid\":%" PRIu32 ",\"level\":%u,\"traction_cut\":%u"
                     ",\"latched\":%s,\"reason\":%u,\"actuator_latch\":%d,\"commands_accepted\":%" PRIu32
                     ",\"commands_rejected\":%" PRIu32 ",\"age_ns\":%" PRIu64 "}",
                     LS_STREAM_SCHEMA, g_source, now, fresh(b.t_pub_ns, now) ? "true" : "false", b.pid,
                     b.st.level, b.st.traction_cut, b.st.latched ? "true" : "false", b.st.reason, act_latch,
                     b.st.commands_accepted, b.st.commands_rejected, now > b.t_pub_ns ? now - b.t_pub_ns : 0);
    else
        n = snprintf(buf, sizeof buf, "{\"v\":%d,\"type\":\"health\",\"source\":\"%s\",\"t_ns\":%" PRIu64
                     ",\"proc\":\"brake\",\"alive\":false,\"actuator_latch\":%d,\"note\":\"no %s snapshot\"}",
                     LS_STREAM_SCHEMA, g_source, now, act_latch, LS_SHM_BRAKE);
    if (n > 0 && (size_t)n < sizeof buf) out_line(buf, (size_t)n);

    ls_vitalwd_shm_t w;
    int have_w = g_vwd && snap_read(&g_vwd->seqlock, (char *)&w + sizeof w.seqlock,
                                    (const char *)g_vwd + sizeof w.seqlock, sizeof w - sizeof w.seqlock) == 0
                 && w.version == LS_PROTO_VERSION;
    if (have_w)
        n = snprintf(buf, sizeof buf, "{\"v\":%d,\"type\":\"health\",\"source\":\"%s\",\"t_ns\":%" PRIu64
                     ",\"proc\":\"vitalwd\",\"alive\":%s,\"pid\":%" PRIu32 ",\"armed\":%s,\"tripped\":%s"
                     ",\"last_heartbeat_cycle\":%" PRIu32 ",\"missed_heartbeats\":%" PRIu32
                     ",\"brake_rc\":%" PRId32 ",\"age_ns\":%" PRIu64 "}",
                     LS_STREAM_SCHEMA, g_source, now, fresh(w.t_pub_ns, now) ? "true" : "false", w.pid,
                     w.armed ? "true" : "false", w.tripped ? "true" : "false", w.last_heartbeat_cycle,
                     w.missed_heartbeats, w.brake_rc, now > w.t_pub_ns ? now - w.t_pub_ns : 0);
    else
        n = snprintf(buf, sizeof buf, "{\"v\":%d,\"type\":\"health\",\"source\":\"%s\",\"t_ns\":%" PRIu64
                     ",\"proc\":\"vitalwd\",\"alive\":false,\"note\":\"no %s snapshot\"}",
                     LS_STREAM_SCHEMA, g_source, now, LS_SHM_VITALWD);
    if (n > 0 && (size_t)n < sizeof buf) out_line(buf, (size_t)n);
}

static void metrics(uint64_t now) {
    char buf[4096];
    size_t n = 0;
    uint64_t drops = 0;
    uint64_t evb_lost = 0;
    for (int i = 0; i < g_nrings; i++) if (g_rings[i].r) drops += ls_ring_drops(g_rings[i].r);
    for (int i = 0; i < N_EVB; i++) evb_lost += g_evb_rd[i].lost;
    n += (size_t)snprintf(buf + n, sizeof buf - n,
                          "{\"v\":%d,\"type\":\"metrics\",\"source\":\"%s\",\"t_ns\":%" PRIu64
                          ",\"proc\":\"exporter\",\"ring_drops\":%" PRIu64 ",\"lines\":%" PRIu64
                          ",\"unsent\":%" PRIu64 ",\"client_drops\":%" PRIu64 ",\"evb_events\":%" PRIu64
                          ",\"evb_lost\":%" PRIu64 ",\"rings\":{",
                          LS_STREAM_SCHEMA, g_source, now, drops, g_lines, g_unsent, g_client_drops,
                          g_evb_lines, evb_lost);
    for (int i = 0; i < g_nrings && n < sizeof buf - 200; i++) {
        ring_t *rg = &g_rings[i];
        n += (size_t)snprintf(buf + n, sizeof buf - n,
                              "%s\"%s\":{\"attached\":%s,\"records\":%" PRIu64 ",\"drops\":%" PRIu64
                              ",\"used\":%" PRIu64 "}", i ? "," : "", rg->name, rg->r ? "true" : "false",
                              rg->records, rg->r ? ls_ring_drops(rg->r) : 0, rg->r ? ls_ring_used(rg->r) : 0);
    }
    if (n < sizeof buf - 3) { buf[n++] = '}'; buf[n++] = '}'; buf[n] = 0; out_line(buf, n); }
}

int main(int argc, char **argv) {
    int port = 9100, prio = 0;    /* 0 = keep the priority we were started with */
    double duration = 0;
    const char *rings = LS_RING_CYCLES "," LS_RING_TICKS "," LS_RING_TRUTH "," LS_RING_EV_ENFORCER ","
                        LS_RING_EV_BRAKE "," LS_RING_EV_VITALWD "," LS_RING_EV_SEQLOOP;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--port") && v) { port = atoi(v); i++; }
        else if (!strcmp(a, "--rings") && v) { rings = v; i++; }
        else if (!strcmp(a, "--source") && v) { g_source = v; i++; }
        else if (!strcmp(a, "--out") && v) { g_out = fopen(v, "w"); if (!g_out) { perror(v); return 1; } i++; }
        else if (!strcmp(a, "--duration") && v) { duration = atof(v); i++; }
        else if (!strcmp(a, "--prio") && v) { prio = atoi(v); i++; }
        else if (!strcmp(a, "--run-id") && v) { g_run_id = v; i++; }
        else if (!strcmp(a, "--condition") && v) { g_condition = v; i++; }
        else if (!strcmp(a, "--target-id") && v) { snprintf(g_target_id, sizeof g_target_id, "%s", v); i++; }
        else { fprintf(stderr, "usage: exporter [--port P] [--rings a,b] [--source L] [--out F] [--duration S] [--prio P]\n"
                               "                [--run-id ID] [--condition A|B|C] [--target-id STR]\n"); return 2; }
    }
    if (!g_target_id[0]) {
        struct utsname u;
        if (uname(&u) == 0)
            snprintf(g_target_id, sizeof g_target_id, "%.40s %.60s %.40s %.40s %.30s",
                     u.sysname, u.nodename, u.release, u.version, u.machine);
    }
    g_nonce = ls_rt_boot_nonce();
    map_snapshots();
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s", rings);
    for (char *tok = strtok(tmp, ","); tok && g_nrings < MAX_RINGS; tok = strtok(NULL, ","))
        snprintf(g_rings[g_nrings++].name, sizeof g_rings[0].name, "%s", tok);
    signal(SIGPIPE, SIG_IGN); signal(SIGTERM, on_sig); signal(SIGINT, on_sig);
    if (prio > 0) {
        struct sched_param sp = { .sched_priority = prio };
        int rc = pthread_setschedparam(pthread_self(), SCHED_RR, &sp);
        if (rc) fprintf(stderr, "exporter: SCHED_RR %d not set: %s\n", prio, strerror(rc));
    }
    for (int i = 0; i < MAX_CLIENTS; i++) g_cli[i].fd = -1;

    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET; sa.sin_port = htons((uint16_t)port); sa.sin_addr.s_addr = htonl(INADDR_ANY);
    if (lfd < 0 || bind(lfd, (struct sockaddr *)&sa, sizeof sa) || listen(lfd, 4)) {
        fprintf(stderr, "exporter: listen :%d: %s\n", port, strerror(errno)); return 1;
    }
    fcntl(lfd, F_SETFL, fcntl(lfd, F_GETFL, 0) | O_NONBLOCK);
    fprintf(stderr, "exporter: NDJSON on tcp :%d, %d rings, source=%s\n", port, g_nrings, g_source);

    uint64_t t0 = ls_now_ns(), last_m = t0;
    if (g_out) {                                  /* run record = first line of the recording */
        char rb[1024];
        size_t rn = json_run(rb, sizeof rb, t0);
        if (rn) { fwrite(rb, 1, rn, g_out); fputc('\n', g_out); }
    }
    while (!g_stop && (duration <= 0 || ls_now_ns() - t0 < (uint64_t)(duration * 1e9))) {
        struct pollfd pf[1 + MAX_CLIENTS];
        int map[1 + MAX_CLIENTS], np = 0;
        pf[np].fd = lfd; pf[np].events = POLLIN; map[np++] = -1;
        for (int i = 0; i < MAX_CLIENTS; i++) if (g_cli[i].fd >= 0) {
            pf[np].fd = g_cli[i].fd;
            pf[np].events = POLLIN | (g_cli[i].off < g_cli[i].len ? POLLOUT : 0);
            map[np++] = i;
        }
        poll(pf, (nfds_t)np, 5);
        for (int k = 0; k < np; k++) {
            if (!pf[k].revents) continue;
            if (map[k] < 0) {
                int fd = accept(lfd, NULL, NULL);
                if (fd < 0) continue;
                int slot = -1;
                for (int i = 0; i < MAX_CLIENTS; i++) if (g_cli[i].fd < 0) { slot = i; break; }
                if (slot < 0) { close(fd); continue; }
                fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
                g_cli[slot].fd = fd;
                g_cli[slot].buf = malloc(CLIENT_BUF);
                g_cli[slot].len = g_cli[slot].off = 0;
                if (!g_cli[slot].buf) { close(fd); g_cli[slot].fd = -1; continue; }
                {   /* every connection starts with the run record and the current aspects */
                    char rb[4096];
                    uint64_t tn = ls_now_ns();
                    map_snapshots();
                    client_line(&g_cli[slot], rb, json_run(rb, sizeof rb, tn));
                    client_line(&g_cli[slot], rb, json_aspects(rb, sizeof rb, tn));
                }
                continue;
            }
            client_t *c = &g_cli[map[k]];
            if (pf[k].revents & (POLLIN | POLLHUP | POLLERR)) {
                char sink[256];
                ssize_t r = recv(c->fd, sink, sizeof sink, 0);
                if (r == 0 || (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
                    close(c->fd); free(c->buf); c->fd = -1; c->buf = NULL; continue;
                }
            }
        }
        uint64_t now = ls_now_ns();
        for (int i = 0; i < g_nrings; i++) { attach(&g_rings[i], now); drain(&g_rings[i]); }
        drain_boards();
        if (now - last_m >= 1000000000ull) {
            last_m = now;
            map_snapshots();
            map_boards();
            char ab[4096];
            out_line(ab, json_aspects(ab, sizeof ab, now));
            health(now);
            metrics(now);
            if (g_out) fflush(g_out);
        }
        for (int i = 0; i < MAX_CLIENTS; i++) {     /* flush (non-blocking) */
            client_t *c = &g_cli[i];
            while (c->fd >= 0 && c->off < c->len) {
                ssize_t w = send(c->fd, c->buf + c->off, c->len - c->off, 0);
                if (w > 0) { c->off += (size_t)w; continue; }
                if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) break;
                close(c->fd); free(c->buf); c->fd = -1; c->buf = NULL;
            }
        }
    }
    map_boards();
    drain_boards();
    metrics(ls_now_ns());
    for (int i = 0; i < MAX_CLIENTS; i++) {        /* best-effort final flush */
        client_t *c = &g_cli[i];
        if (c->fd >= 0 && c->off < c->len) (void)!send(c->fd, c->buf + c->off, c->len - c->off, 0);
    }
    if (g_out) fclose(g_out);
    fprintf(stderr, "exporter: exit lines=%" PRIu64 " unsent=%" PRIu64 " client_drops=%" PRIu64 "\n",
            g_lines, g_unsent, g_client_drops);
    return 0;
}
