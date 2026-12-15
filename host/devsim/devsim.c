/* LAST SIGNAL — devsim: HOST-ONLY Linux development harness.
 *
 *   DEV ONLY — not QNX evidence. Never shown as Live, never used for evidence.
 *
 * One Linux process that links the SIMULATED plant physics
 * (target/plant/plant_model.c), the real supervision code
 * (target/common/supervision.c), the DAS inference (target/das/das_mlp.c)
 * and the same HTTP/SSE server + NDJSON encoders as the QNX dmi
 * (target/dmi/lshttp.c, ls_json.c), and emits the SAME event stream
 * (docs/STREAM.md) with "source":"devsim" on every payload.
 *
 * Odometry here is an in-process tick counter (no /dev/odo), timing is Linux
 * wall-clock, there is no secpol, no HAM and no separate processes: anything
 * about isolation or timing measured here means nothing for QNX.
 */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <inttypes.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../../target/common/ls_proto.h"
#include "../../target/common/ls_stats.h"
#include "../../target/common/supervision.h"
#include "../../target/das/das_mlp.h"
#include "../../target/dmi/ls_json.h"
#include "../../target/dmi/lshttp.h"
#include "../../target/plant/plant_model.h"
#include "../../target/plant/plant_snap.h"

#define SRC "devsim"
#define OVERLAP_MM 50000u
#define ODO_WIN 10u                 /* speed estimate window: 10 cycles = 500 ms */

static volatile sig_atomic_t g_stop;
static void on_sig(int s) { (void)s; g_stop = 1; }

typedef enum { DRV_MANUAL, DRV_RECKLESS, DRV_DAS } driver_mode_t;

typedef struct {
    /* config */
    const char *bind, *web, *record, *scenario;
    uint16_t port;
    uint64_t seed;
    double speed;
    double duration_s;
    int fast, to_stdout, slow_ms;
    driver_mode_t drv_mode;

    /* sim */
    lsp_t plant;
    ls_train_t train;
    ls_profile_t prof;
    ls_sup_state_t sup;
    ls_late_t late;
    ls_status_t status;
    uint64_t boot_nonce;
    uint64_t cycle;
    uint64_t odo_origin_mm;        /* track coordinate of tick 0 */
    uint64_t odo_ticks;            /* ticks counted by the in-process "odo" */
    uint64_t tick_hist[ODO_WIN + 1];
    uint8_t  ack_pending;
    ls_driver_input_t drv;
    uint8_t  last_mode, last_brake;
    int      stopped_reported;
    int      spad_reported;
    int64_t  pos_err_mm, pos_err_max_mm;
    uint32_t denied;
    uint64_t advice_count;
    ls_advice_t advice;
    int      have_advice;

    /* io */
    lshttp_t *http;                /* DMI stream  :port   /events        (killable) */
    lshttp_t *bench;               /* TEST BENCH  :port+1 /bench-events  (never killed) */
    uint16_t bench_port;
    int film;                      /* scripted film timeline (synthetic events labelled) */
    uint32_t dmi_restart_ms;
    uint64_t dmi_dead_since_ns, dmi_dead_until_ns;
    uint32_t dmi_kills;
    uint64_t dmi_starved_until_ns;  /* "starve" injection: dmi socket open but silent */
    uint32_t truth_seq;
    FILE *rec;
    uint64_t t0_wall_ns;
} devsim_t;

static uint64_t wall_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* Stream clock: simulated ns since start (deterministic; never a target clock). */
static uint64_t sim_ns(const devsim_t *d) { return d->plant.t_ms * 1000000ull; }

enum { TO_DMI = 1, TO_BENCH = 2, TO_BOTH = 3 };
static uint64_t wall_ns(void);
static void emit_to(devsim_t *d, int to, const char *json, size_t n) {
    if (n == 0) { fprintf(stderr, "devsim: JSON encode overflow (dropped)\n"); return; }
    /* "starve": emulate a CPU-starved dmi — SSE connections stay open, nothing is sent */
    int starved = d->dmi_starved_until_ns && wall_ns() < d->dmi_starved_until_ns;
    if ((to & TO_DMI) && d->http && !starved) lshttp_broadcast(d->http, json, n);
    if ((to & TO_BENCH) && d->bench) lshttp_broadcast(d->bench, json, n);
    if (d->rec) { fwrite(json, 1, n, d->rec); fputc('\n', d->rec); }
    if (d->to_stdout) { fwrite(json, 1, n, stdout); fputc('\n', stdout); }
}

#define emit(d, buf, n) emit_to((d), TO_BOTH, (buf), (n))
static void emit_event(devsim_t *d, const char *kind, const char *detail, int synthetic) {
    char buf[1024];
    emit(d, buf, ls_json_event(buf, sizeof buf, SRC, sim_ns(d), kind, detail, synthetic));
}

static void build_profile(devsim_t *d, uint64_t eoa_mm) {
    const lsp_track_t *t = &LSP_TRACK_DEFAULT;
    memset(&d->prof, 0, sizeof d->prof);
    d->prof.eoa_mm = eoa_mm;
    d->prof.svl_mm = eoa_mm + OVERLAP_MM;
    d->prof.line_speed_mm_s = t->line_speed_mm_s;
    d->prof.n_restr = t->n_speed;
    for (uint32_t i = 0; i < t->n_speed; i++) {
        d->prof.restr[i].start_mm = t->speed[i].start_mm;
        d->prof.restr[i].end_mm = t->speed[i].end_mm;
        d->prof.restr[i].v_mm_s = t->speed[i].v_max_mm_s;
    }
}

static void poll_ma(devsim_t *d) {
    ls_ma_update_t ma;
    if (!lsp_poll_ma(&d->plant, &ma)) return;
    build_profile(d, ma.eoa_mm);
    char det[200];
    snprintf(det, sizeof det, "{\"signal_id\":%" PRIu32 ",\"aspect\":\"%s\",\"eoa_mm\":%" PRIu64 "}",
             ma.signal_id, ls_json_aspect_name(ma.aspect), ma.eoa_mm);
    emit_event(d, "ma_update", det, 0);
}

/* ---- DAS (driver advisory) -------------------------------------------------- */
static void run_das(devsim_t *d) {
    das_features_t f;
    das_features_from(&f, d->status.speed_mm_s, (int64_t)d->status.eoa_mm - (int64_t)d->status.pos_mm,
                      lsp_static_limit_mm_s(&LSP_TRACK_DEFAULT, (double)d->status.pos_mm / 1000.0),
                      lsp_gradient_permille(&LSP_TRACK_DEFAULT, (double)d->status.pos_mm / 1000.0),
                      d->status.v_permitted_mm_s);
    uint64_t t0 = wall_ns();
    das_infer(&f, &d->advice);
    das_apply_hold(&d->status, &d->advice);       /* "suspended" while the protection intervenes */
    d->advice.inference_us = (uint32_t)((wall_ns() - t0) / 1000u);
    if (d->slow_ms > 0) d->advice.inference_us += (uint32_t)d->slow_ms * 1000u; /* labelled: artificial */
    d->have_advice = 1;
    d->advice_count++;
    char buf[512];
    emit_to(d, TO_DMI, buf, ls_json_advice(buf, sizeof buf, SRC, sim_ns(d), &d->advice, das_model_name(),
                                (uint32_t)d->slow_ms));
}

static void auto_driver(devsim_t *d) {
    ls_driver_input_t in = d->drv;
    if (d->drv_mode == DRV_RECKLESS) { in.power_notch = 4; in.service_brake = 0; }
    else if (d->drv_mode == DRV_DAS && d->have_advice) {
        in.power_notch = d->advice.action == 0 ? 3 : 0;
        in.service_brake = d->advice.action == 2 ? 2 : 0;
        /* Simulated driver behaviour (not the model): the DAS advises on energy;
         * the final stop at a signal is the driver's job. Within 300 m of the
         * EoA below 6 m/s the simulated driver brakes to a stop. */
        int64_t to_eoa = (int64_t)d->status.eoa_mm - (int64_t)d->status.pos_mm;
        if (to_eoa < 300000 && d->status.speed_mm_s < 6000) { in.power_notch = 0; in.service_brake = 3; }
    } else return;
    d->drv = in;
    lsp_apply_driver(&d->plant, &in);
}

/* ---- bench-stream additions (docs/STREAM.md "aspects", "health") -------------- */
/* Current lineside aspects of every signal, so the bench can draw lit signal heads. */
static size_t json_aspects(const devsim_t *d, char *buf, size_t cap) {
    const lsp_track_t *t = d->plant.trk;
    int n = snprintf(buf, cap, "{\"v\":1,\"type\":\"aspects\",\"source\":\"" SRC "\",\"t_ns\":%" PRIu64 ",\"signals\":[",
                     sim_ns(d));
    for (uint32_t i = 0; i < t->n_signals && n > 0 && (size_t)n < cap; i++)
        n += snprintf(buf + n, cap - (size_t)n, "%s{\"id\":%" PRIu32 ",\"pos_mm\":%" PRIu64 ",\"aspect\":\"%s\"}",
                      i ? "," : "", t->signals[i].id, t->signals[i].pos_mm,
                      ls_json_aspect_name(lsp_shown_aspect(&d->plant, i)));
    if (n > 0 && (size_t)n < cap) n += snprintf(buf + n, cap - (size_t)n, "]}");
    return (n > 0 && (size_t)n < cap) ? (size_t)n : 0;
}
/* Liveness of the brake and vitalwd roles. In devsim both are functions inside this
 * one process ("in_process":true); on QNX the exporter reports the real processes. */
static void emit_health(devsim_t *d, const ls_sup_out_t *out) {
    char buf[512];
    int n = snprintf(buf, sizeof buf,
        "{\"v\":1,\"type\":\"health\",\"source\":\"" SRC "\",\"t_ns\":%" PRIu64 ",\"proc\":\"brake\","
        "\"alive\":true,\"in_process\":true,\"level\":%u,\"traction_cut\":%u,\"latched\":%s,"
        "\"actuator_latch\":%u}",
        sim_ns(d), out->brake_level, out->traction_cut, d->sup.eb_latched ? "true" : "false",
        (unsigned)d->plant.act_latch);
    if (n > 0 && (size_t)n < sizeof buf) emit_to(d, TO_BENCH, buf, (size_t)n);
    n = snprintf(buf, sizeof buf,
        "{\"v\":1,\"type\":\"health\",\"source\":\"" SRC "\",\"t_ns\":%" PRIu64 ",\"proc\":\"vitalwd\","
        "\"alive\":true,\"in_process\":true,\"armed\":true,\"last_heartbeat_cycle\":%" PRIu64 ","
        "\"missed_heartbeats\":0,\"note\":\"devsim: heartbeat is a function call in one process\"}",
        sim_ns(d), d->cycle);
    if (n > 0 && (size_t)n < sizeof buf) emit_to(d, TO_BENCH, buf, (size_t)n);
}

/* ---- one supervision cycle (50 ms of sim time) -------------------------------- */
static void cycle(devsim_t *d, int64_t lateness_ns) {
    d->cycle++;
    ls_late_add_ns(&d->late, lateness_ns);
    for (unsigned i = ODO_WIN; i > 0; i--) d->tick_hist[i] = d->tick_hist[i - 1];
    d->tick_hist[0] = d->odo_ticks;
    uint64_t win_ticks = d->cycle > ODO_WIN ? d->tick_hist[0] - d->tick_hist[ODO_WIN] : 0;
    uint64_t front = d->odo_origin_mm + d->odo_ticks * LS_TICK_MM;
    int32_t v_est = d->cycle > ODO_WIN
        ? (int32_t)(win_ticks * LS_TICK_MM * 1000u / (ODO_WIN * (LS_CYCLE_NS / 1000000u)))
        : lsp_speed_mm_s(&d->plant);   /* first 500 ms: seeded from the known start speed */

    ls_curves_t c;
    ls_sup_curves(&d->train, &d->prof, front, &c);
    ls_sup_in_t in = { .front_mm = front, .v_mm_s = v_est, .ack = d->ack_pending, .odo_ok = 1 };
    d->ack_pending = 0;
    ls_sup_out_t out;
    ls_sup_step(&d->sup, &d->train, &d->prof, &c, &in, &out);
    lsp_apply_actuate(&d->plant, (uint32_t)out.brake_level | ((uint32_t)out.traction_cut << 8));

    ls_status_t *s = &d->status;
    memset(s, 0, sizeof *s);
    s->version = LS_PROTO_VERSION;
    s->boot_nonce = d->boot_nonce;
    s->cycle = d->cycle;
    s->t_cycle_ns = sim_ns(d);
    s->mode = d->sup.mode; s->brake_level = out.brake_level; s->reason = out.reason;
    s->traction_cut = out.traction_cut;
    s->speed_mm_s = v_est; s->pos_mm = front;
    s->eoa_mm = d->prof.eoa_mm; s->svl_mm = d->prof.svl_mm;
    s->v_permitted_mm_s = c.v_p_mm_s; s->v_warning_mm_s = c.v_w_mm_s;
    s->v_sbi_mm_s = c.v_sbi_mm_s; s->v_ebi_mm_s = c.v_ebi_mm_s;
    s->target_dist_mm = c.target_dist_mm; s->target_speed_mm_s = c.target_speed_mm_s;
    s->lateness_p99_us = ls_late_p99_us(&d->late);
    s->lateness_max_us = ls_late_max_us(&d->late);
    s->odo_age_ns = 0;
    ls_points_t pts;                          /* braking points (same code as ls_vital.c) */
    ls_sup_points(&d->train, &d->prof, front, v_est, &pts);
    s->ebi_point_mm = pts.point_mm[LS_CURVE_EBI]; s->sbi_point_mm = pts.point_mm[LS_CURVE_SBI];
    s->w_point_mm = pts.point_mm[LS_CURVE_W]; s->p_point_mm = pts.point_mm[LS_CURVE_P];
    s->i_point_mm = pts.point_mm[LS_CURVE_I];

    d->pos_err_mm = (int64_t)front - (int64_t)lsp_pos_mm(&d->plant);
    int64_t ae = d->pos_err_mm < 0 ? -d->pos_err_mm : d->pos_err_mm;
    if (ae > d->pos_err_max_mm) d->pos_err_max_mm = ae;

    char buf[2048];
    emit_to(d, TO_DMI, buf, ls_json_status(buf, sizeof buf, SRC, sim_ns(d), s));
    /* bench stream: the same decoded records the QNX exporter emits */
    ls_trace_t tr;
    memset(&tr, 0, sizeof tr);
    tr.kind = LS_TR_CYCLE; tr.src = LS_SRC_ENFORCER; tr.seq = (uint32_t)d->cycle; tr.t_ns = sim_ns(d);
    tr.a[0] = lateness_ns; tr.a[1] = (int64_t)front; tr.a[2] = (int64_t)sim_ns(d);
    tr.b[0] = v_est; tr.b[1] = s->mode;
    tr.b[2] = (int32_t)((uint32_t)s->brake_level | ((uint32_t)s->reason << 8) | ((uint32_t)s->traction_cut << 16));
    tr.b[3] = 0; tr.rsvd = 0;
    emit_to(d, TO_BENCH, buf, ls_json_cycle(buf, sizeof buf, SRC, &tr));
    lsp_truth_record(&d->plant, (uint32_t)d->plant.t_ms, sim_ns(d), &tr);
    emit_to(d, TO_BENCH, buf, ls_json_truth_rec(buf, sizeof buf, SRC, &tr));

    /* events derived from state changes */
    if (s->mode != d->last_mode) {
        if (s->mode == LS_MODE_INT_SB || s->mode == LS_MODE_INT_EB || s->mode == LS_MODE_TRIP) {
            char det[256];
            snprintf(det, sizeof det, "{\"mode\":\"%s\",\"reason\":\"%s\",\"brake_level\":%u,"
                     "\"speed_mm_s\":%" PRId32 ",\"pos_mm\":%" PRIu64 ",\"eoa_mm\":%" PRIu64 "}",
                     ls_json_mode_name(s->mode), ls_json_reason_name(s->reason), s->brake_level,
                     s->speed_mm_s, s->pos_mm, s->eoa_mm);
            emit_event(d, "intervention", det, 0);
            d->stopped_reported = 0;
        }
        d->last_mode = s->mode;
    }
    if (out.released) emit_event(d, "eb_release", "{}", 0);
    if (!d->stopped_reported && d->plant.v_mps == 0 && d->last_brake != LS_BRAKE_NONE) {
        char det[256];
        int64_t margin = (int64_t)d->prof.eoa_mm - (int64_t)lsp_pos_mm(&d->plant);
        snprintf(det, sizeof det, "{\"pos_true_mm\":%" PRIu64 ",\"eoa_mm\":%" PRIu64
                 ",\"margin_mm\":%" PRId64 ",\"note\":\"margin = EoA - true front; negative = overrun\"}",
                 lsp_pos_mm(&d->plant), d->prof.eoa_mm, margin);
        emit_event(d, "stopped", det, 0);
        d->stopped_reported = 1;
    }
    if (!d->spad_reported && d->plant.spad_idx >= 0) {
        char det[128];
        snprintf(det, sizeof det, "{\"signal_id\":%" PRIu32 "}",
                 d->plant.trk->signals[d->plant.spad_idx].id);
        emit_event(d, "spad", det, 0);
        d->spad_reported = 1;
    }
    d->last_brake = out.brake_level;

    if (d->cycle % 10 == 0) run_das(d);             /* 2 Hz advice */
    if (d->cycle % 20 == 0) {                       /* 1 Hz metrics */
        ls_metrics_view_t m;
        memset(&m, 0, sizeof m);
        m.cycles = d->cycle;
        m.lateness_p99_us = s->lateness_p99_us; m.lateness_max_us = s->lateness_max_us;
        m.ticks_emitted = d->plant.ticks_emitted; m.ticks_counted = d->odo_ticks;
        m.pos_err_mm = d->pos_err_mm; m.pos_err_max_mm = d->pos_err_max_mm;
        m.denied = d->denied; m.advice_count = d->advice_count;
        m.uptime_ms = d->plant.t_ms;
        if (d->http || d->bench) {
            lshttp_stats_t st;
            lshttp_get_stats(d->http ? d->http : d->bench, &st);
            m.sse_clients = st.sse_clients; m.sse_dropped = st.sse_dropped;
        }
        emit_to(d, TO_BENCH, buf, ls_json_metrics(buf, sizeof buf, SRC, sim_ns(d), &m));
        emit_to(d, TO_BENCH, buf, json_aspects(d, buf, sizeof buf));
        emit_health(d, &out);
    }
    auto_driver(d);
}

static void dmi_kill(devsim_t *d, int synthetic_film);
static void step_ms(devsim_t *d, int64_t lateness_ns) {
    if (d->film) {   /* the film timeline, t0 = 10.0 s; all injected events are SYNTHETIC */
        uint64_t t = d->plant.t_ms;
        if (t == 10000) dmi_kill(d, 1);
        if (t == 14500) {
            emit_event(d, "denied", "{\"who\":\"das\",\"what\":\"open /dev/brake\",\"errno\":1,"
                       "\"errno_name\":\"EPERM\",\"note\":\"synthetic devsim film timeline\"}", 1);
            emit_event(d, "denied", "{\"who\":\"das\",\"what\":\"name_open lastsignal/enforcer\",\"errno\":1,"
                       "\"errno_name\":\"EPERM\",\"note\":\"synthetic devsim film timeline\"}", 1);
            d->denied += 2;
        }
        if (t == 20500)
            emit_event(d, "stress_on", "{\"threads\":8,\"prio\":\"11-20\",\"note\":\"synthetic devsim film timeline; no load is applied in devsim\"}", 1);
    }
    unsigned t = lsp_step(&d->plant);
    d->odo_ticks += t;                 /* devsim "odo": every tick counted, in-process */
    poll_ma(d);
    if (d->plant.t_ms % (LS_CYCLE_NS / 1000000u) == 0) cycle(d, lateness_ns);
}

/* ---- DMI kill / restart simulation (devsim only; QNX: real kill -9 + lsrun/HAM) --- */
static void on_sse_open(void *ctx, lshttp_t *h, int client);
static int on_post(void *ctx, const char *path, const char *body, size_t len, char *resp, size_t cap);

static void dmi_kill(devsim_t *d, int film) {
    if (!d->http && !d->fast) return;
    if (d->http) { lshttp_close(d->http); d->http = NULL; }
    d->dmi_kills++;
    d->dmi_dead_since_ns = wall_ns();
    d->dmi_dead_until_ns = d->dmi_dead_since_ns + (uint64_t)d->dmi_restart_ms * 1000000ull;
    char det[200];
    snprintf(det, sizeof det, "{\"proc\":\"dmi\",\"signal\":9,\"kills\":%u,\"note\":\"synthetic devsim %s\"}",
             d->dmi_kills, film ? "film timeline" : "injection");
    emit_event(d, "kill", det, 1);
}

static void dmi_maybe_restart(devsim_t *d) {
    if (d->http || d->fast || wall_ns() < d->dmi_dead_until_ns) return;
    lshttp_cb_t cb = { .on_post = on_post, .on_sse_open = on_sse_open, .ctx = d, .source = SRC,
                       .sse_path = "/events" };
    d->http = lshttp_open(d->bind, d->port, d->web, &cb);
    if (!d->http) { d->dmi_dead_until_ns = wall_ns() + 200000000ull; return; }
    char det[200];
    snprintf(det, sizeof det, "{\"proc\":\"dmi\",\"restarts\":%u,\"down_ms\":%.1f,\"note\":\"synthetic devsim restart\"}",
             d->dmi_kills, (double)(wall_ns() - d->dmi_dead_since_ns) / 1e6);
    emit_event(d, "restart", det, 1);
}

/* ---- HTTP callbacks ------------------------------------------------------------ */
static int contains(const char *hay, size_t n, const char *needle) {
    size_t k = strlen(needle);
    for (size_t i = 0; i + k <= n; i++) if (memcmp(hay + i, needle, k) == 0) return 1;
    return 0;
}

static void on_sse_open(void *ctx, lshttp_t *h, int client) {
    devsim_t *d = ctx;
    char buf[2048];
    size_t n = ls_json_track(buf, sizeof buf, SRC, &LSP_TRACK_DEFAULT, OVERLAP_MM);
    if (n) lshttp_send_to(h, client, buf, n);
    char det[256];
    snprintf(det, sizeof det, "{\"note\":\"DEV ONLY - not QNX evidence\",\"scenario\":\"%s\","
             "\"seed\":%" PRIu64 ",\"driver\":\"%s\"}", d->scenario, d->seed,
             d->drv_mode == DRV_RECKLESS ? "reckless" : d->drv_mode == DRV_DAS ? "das" : "manual");
    n = ls_json_event(buf, sizeof buf, SRC, sim_ns(d), "hello", det, 0);
    if (n) lshttp_send_to(h, client, buf, n);
    if (h == d->bench) {   /* bench joins mid-run: run identity + the lit signals at once */
        int rn = snprintf(buf, sizeof buf, "{\"v\":1,\"type\":\"run\",\"source\":\"" SRC "\",\"t_ns\":%" PRIu64
                          ",\"run_id\":\"devsim-s%" PRIu64 "\",\"condition\":\"\",\"target\":\"host Linux devsim (DEV ONLY)\","
                          "\"boot_nonce\":%" PRIu64 "}", sim_ns(d), d->seed, d->boot_nonce);
        if (rn > 0 && (size_t)rn < sizeof buf) lshttp_send_to(h, client, buf, (size_t)rn);
        n = json_aspects(d, buf, sizeof buf);
        if (n) lshttp_send_to(h, client, buf, n);
    }
}

static int on_post(void *ctx, const char *path, const char *body, size_t len,
                   char *resp, size_t cap) {
    devsim_t *d = ctx;
    if (strcmp(path, "/input") == 0) {
        ls_driver_input_t in = d->drv;
        in.acknowledge = 0;
        if (ls_json_parse_driver_input(body, len, &in) != 0) {
            snprintf(resp, cap, "{\"ok\":false,\"error\":\"bad input\"}");
            return 400;
        }
        d->drv = in;
        if (d->drv_mode == DRV_MANUAL) lsp_apply_driver(&d->plant, &in);
        if (in.acknowledge) d->ack_pending = 1;
        char det[160];
        snprintf(det, sizeof det, "{\"power_notch\":%d,\"service_brake\":%u,\"acknowledge\":%u}",
                 in.power_notch, in.service_brake, in.acknowledge);
        emit_event(d, "driver_input", det, 0);
        snprintf(resp, cap, "{\"ok\":true,\"source\":\"" SRC "\"}");
        return 200;
    }
    if (strcmp(path, "/inject") == 0) {
        /* UI development aid: emits a SYNTHETIC event (marked "synthetic":true).
         * body: {"kind":"kill"} etc. Never evidence of anything. */
        if (contains(body, len, "\"starve\"")) {
            /* SYNTHETIC: silence the DMI stream for 4 s without closing it (UI stale-data test) */
            d->dmi_starved_until_ns = wall_ns() + 4000000000ull;
            emit_to(d, TO_BENCH, "{\"v\":1,\"type\":\"event\",\"source\":\"devsim\",\"kind\":\"dmi_starved\",\"synthetic\":true,\"detail\":{\"ms\":4000,\"note\":\"synthetic devsim: dmi stream silent, socket open\"}}",
                    strlen("{\"v\":1,\"type\":\"event\",\"source\":\"devsim\",\"kind\":\"dmi_starved\",\"synthetic\":true,\"detail\":{\"ms\":4000,\"note\":\"synthetic devsim: dmi stream silent, socket open\"}}"));
            snprintf(resp, cap, "{\"ok\":true,\"synthetic\":true,\"starve_ms\":4000}");
            return 200;
        }
        static const char *ok[] = {"kill", "restart", "denied", "das_slow", "stall"};
        for (size_t i = 0; i < sizeof ok / sizeof ok[0]; i++) {
            char key[32];
            snprintf(key, sizeof key, "\"%s\"", ok[i]);
            if (contains(body, len, key)) {
                if (strcmp(ok[i], "denied") == 0) d->denied++;
                if (strcmp(ok[i], "kill") == 0) { dmi_kill(d, 0); }
                else emit_event(d, ok[i], "{\"note\":\"synthetic devsim injection for UI development\"}", 1);
                snprintf(resp, cap, "{\"ok\":true,\"synthetic\":true}");
                return 200;
            }
        }
        snprintf(resp, cap, "{\"ok\":false,\"error\":\"kind must be one of kill|restart|denied|das_slow|stall|starve\"}");
        return 400;
    }
    snprintf(resp, cap, "{\"ok\":false,\"error\":\"no such endpoint\"}");
    return 404;
}

static void usage(void) {
    fprintf(stderr,
        "devsim — HOST-ONLY dev harness. DEV ONLY — not QNX evidence.\n"
        "usage: devsim [--port 8080] [--bind 127.0.0.1] [--web host/web]\n"
        "              [--scenario demo|depart|late_red] [--seed N] [--speed X]\n"
        "              [--driver manual|reckless|das] [--slow-ms N] [--record out.ndjson]\n"
        "              [--duration S] [--fast] [--stdout] [--film] [--bench-port P]\n"
        "              [--dmi-restart-ms N]\n"
        "  --film      scenario 'approach' + the film timeline (synthetic kill/denied/stress events)\n"
        "  --fast      run as fast as possible without HTTP (needs --duration); for tests/recording\n");
}

int main(int argc, char **argv) {
    static devsim_t d;
    d.bind = "127.0.0.1"; d.port = 8080; d.web = "host/web"; d.scenario = "demo";
    d.seed = 1; d.speed = 1.0; d.drv_mode = DRV_MANUAL; d.dmi_restart_ms = 2000;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = i + 1 < argc ? argv[i + 1] : NULL;
#define ARG(name) (strcmp(a, name) == 0 && v && (i++, 1))
        if (ARG("--port")) d.port = (uint16_t)atoi(v);
        else if (ARG("--bind")) d.bind = v;
        else if (ARG("--web")) d.web = v;
        else if (ARG("--scenario")) d.scenario = v;
        else if (ARG("--seed")) d.seed = strtoull(v, NULL, 0);
        else if (ARG("--speed")) d.speed = atof(v);
        else if (ARG("--record")) d.record = v;
        else if (ARG("--duration")) d.duration_s = atof(v);
        else if (ARG("--slow-ms")) d.slow_ms = atoi(v);
        else if (ARG("--driver")) {
            d.drv_mode = strcmp(v, "reckless") == 0 ? DRV_RECKLESS :
                         strcmp(v, "das") == 0 ? DRV_DAS : DRV_MANUAL;
        }
        else if (strcmp(a, "--fast") == 0) d.fast = 1;
        else if (strcmp(a, "--film") == 0) d.film = 1;
        else if (ARG("--bench-port")) d.bench_port = (uint16_t)atoi(v);
        else if (ARG("--dmi-restart-ms")) d.dmi_restart_ms = (uint32_t)atoi(v);
        else if (strcmp(a, "--stdout") == 0) d.to_stdout = 1;
        else { usage(); return 2; }
#undef ARG
    }
    if (d.film) d.scenario = "approach";
    if (!d.bench_port) d.bench_port = (uint16_t)(d.port + 1);
    const lsp_scenario_t *sc = lsp_scenario_by_name(d.scenario);
    if (!sc) { fprintf(stderr, "devsim: unknown scenario '%s'\n", d.scenario); return 2; }
    if (d.speed <= 0) d.speed = 1.0;
    if (d.fast && d.duration_s <= 0) { fprintf(stderr, "devsim: --fast needs --duration\n"); return 2; }

    fprintf(stderr, "==============================================================\n"
                    " DEV ONLY — not QNX evidence (host Linux devsim, SIMULATED plant)\n"
                    "==============================================================\n");
    signal(SIGINT, on_sig); signal(SIGTERM, on_sig); signal(SIGPIPE, SIG_IGN);

    lsp_init(&d.plant, &LSP_TRACK_DEFAULT, sc, NULL, d.seed);
    ls_train_defaults(&d.train);
    ls_sup_init(&d.sup);
    ls_late_init(&d.late);
    d.boot_nonce = d.seed * 0x9E3779B97F4A7C15ull + 1;
    d.odo_origin_mm = sc->start_pos_mm - sc->start_pos_mm % LS_TICK_MM;
    d.drv.power_notch = sc->start_notch;
    d.last_mode = 0xff;
    build_profile(&d, d.plant.eoa_mm);

    if (d.record) {
        d.rec = fopen(d.record, "w");
        if (!d.rec) { perror(d.record); return 1; }
    }
    if (!d.fast) {
        lshttp_cb_t cb = { .on_post = on_post, .on_sse_open = on_sse_open, .ctx = &d, .source = SRC,
                           .sse_path = "/events" };
        d.http = lshttp_open(d.bind, d.port, d.web, &cb);
        if (!d.http) { fprintf(stderr, "devsim: bind %s:%u: %s\n", d.bind, d.port, strerror(errno)); return 1; }
        lshttp_cb_t cbb = cb;
        cbb.sse_path = "/bench-events";
        d.bench = lshttp_open(d.bind, d.bench_port, d.web, &cbb);
        if (!d.bench) { fprintf(stderr, "devsim: bind %s:%u: %s\n", d.bind, d.bench_port, strerror(errno)); return 1; }
        fprintf(stderr, "devsim: DMI   http://%s:%u/  SSE /events (killable), POST /input\n"
                        "devsim: BENCH http://%s:%u/  SSE /bench-events, POST /inject  web=%s\n",
                d.bind, lshttp_port(d.http), d.bind, lshttp_port(d.bench), d.web);
        if (d.film) fprintf(stderr, "devsim: FILM timeline: t0=10.0 s dmi kill (restart %u ms), t0+4.5 s denied x2, "
                                    "t0+10.5 s stress_on  (all SYNTHETIC in devsim)\n", d.dmi_restart_ms);
    }
    fprintf(stderr, "devsim: scenario=%s seed=%" PRIu64 " speed=%.2fx driver=%s das=%s\n",
            d.scenario, d.seed, d.speed,
            d.drv_mode == DRV_RECKLESS ? "reckless" : d.drv_mode == DRV_DAS ? "das" : "manual",
            das_model_name());
    {
        char buf[2048];
        emit(&d, buf, ls_json_track(buf, sizeof buf, SRC, &LSP_TRACK_DEFAULT, OVERLAP_MM));
        char det[200];
        snprintf(det, sizeof det, "{\"note\":\"DEV ONLY - not QNX evidence\",\"scenario\":\"%s\",\"seed\":%" PRIu64 "}",
                 d.scenario, d.seed);
        emit_event(&d, "devsim_start", det, 0);
    }
    poll_ma(&d);

    uint64_t end_ms = d.duration_s > 0 ? (uint64_t)(d.duration_s * 1000.0) : UINT64_MAX;
    d.t0_wall_ns = wall_ns();
    while (!g_stop && d.plant.t_ms < end_ms) {
        if (d.fast) { step_ms(&d, 0); continue; }
        if (d.http) lshttp_poll(d.http, 2, -1, NULL);
        lshttp_poll(d.bench, d.http ? 2 : 4, -1, NULL);
        dmi_maybe_restart(&d);
        uint64_t now = wall_ns();
        double target_ms = (double)(now - d.t0_wall_ns) / 1e6 * d.speed;
        unsigned budget = 2000;                    /* never spin forever after a host stall */
        while ((double)d.plant.t_ms < target_ms && budget-- && d.plant.t_ms < end_ms) {
            /* lateness of this sim-ms vs its ideal wall time (host Linux, devsim only) */
            uint64_t ideal = d.t0_wall_ns + (uint64_t)((double)(d.plant.t_ms + 1) * 1e6 / d.speed);
            int64_t late = (int64_t)(wall_ns() - ideal);
            step_ms(&d, late);
        }
        if (d.rec) fflush(d.rec);
        if (d.to_stdout) fflush(stdout);
    }
    if (d.rec) fclose(d.rec);
    lshttp_close(d.http);
    lshttp_close(d.bench);
    fprintf(stderr, "devsim: stopped at sim t=%.1f s, pos=%.1f m, cycles=%" PRIu64 " (DEV ONLY)\n",
            d.plant.t_ms / 1000.0, d.plant.pos_m, d.cycle);
    return 0;
}
