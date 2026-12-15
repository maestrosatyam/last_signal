/* LAST SIGNAL — NDJSON encoders. See ls_json.h and docs/STREAM.md. */
#include "ls_json.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char *p; size_t cap, len; int bad; } jb_t;

static void jb_printf(jb_t *b, const char *fmt, ...) {
    if (b->bad) return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b->p + b->len, b->cap - b->len, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= b->cap - b->len) { b->bad = 1; return; }
    b->len += (size_t)n;
}

static size_t jb_done(jb_t *b) {
    if (b->bad) { if (b->cap) b->p[0] = 0; return 0; }
    return b->len;
}

size_t ls_json_escape(char *out, size_t cap, const char *s) {
    size_t n = 0;
    if (!s) s = "";
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        char tmp[8]; size_t k;
        if (c == '"' || c == '\\') { tmp[0] = '\\'; tmp[1] = (char)c; k = 2; }
        else if (c == '\n') { memcpy(tmp, "\\n", 2); k = 2; }
        else if (c == '\r') { memcpy(tmp, "\\r", 2); k = 2; }
        else if (c == '\t') { memcpy(tmp, "\\t", 2); k = 2; }
        else if (c < 0x20) { snprintf(tmp, sizeof tmp, "\\u%04x", c); k = 6; }
        else { tmp[0] = (char)c; k = 1; }
        if (n + k >= cap) { if (cap) out[0] = 0; return 0; }
        memcpy(out + n, tmp, k); n += k;
    }
    if (n >= cap) return 0;
    out[n] = 0;
    return n;
}

static void jb_str(jb_t *b, const char *s) {
    char tmp[512];
    if (ls_json_escape(tmp, sizeof tmp, s) == 0 && s && *s) { b->bad = 1; return; }
    jb_printf(b, "\"%s\"", tmp);
}

static void jb_head(jb_t *b, const char *type, const char *source, uint64_t t_ns) {
    jb_printf(b, "{\"v\":%d,\"type\":\"%s\",\"source\":", LS_STREAM_SCHEMA, type);
    jb_str(b, source ? source : "unknown");
    jb_printf(b, ",\"t_ns\":%" PRIu64, t_ns);
}

const char *ls_json_mode_name(uint8_t m) {
    static const char *n[] = {"STANDSTILL", "FS", "IND", "OVS", "WRN", "INT_SB", "INT_EB", "TRIP"};
    return m < sizeof n / sizeof n[0] ? n[m] : "UNKNOWN";
}
const char *ls_json_reason_name(uint8_t r) {
    static const char *n[] = {"NONE", "SBI", "EBI", "EOA_PASSED", "WATCHDOG", "ODO_FAULT"};
    return r < sizeof n / sizeof n[0] ? n[r] : "UNKNOWN";
}
const char *ls_json_aspect_name(uint8_t a) {
    static const char *n[] = {"danger", "caution", "clear"};
    return a < 3 ? n[a] : "unknown";
}
const char *ls_json_action_name(uint8_t a) {
    static const char *n[] = {"power", "coast", "brake", "suspended"};
    return a < 4 ? n[a] : "unknown";
}

size_t ls_json_status(char *out, size_t cap, const char *source, uint64_t t_ns,
                      const ls_status_t *s) {
    jb_t b = {out, cap, 0, 0};
    jb_head(&b, "status", source, t_ns);
    jb_printf(&b, ",\"version\":%" PRIu32 ",\"boot_nonce\":%" PRIu64 ",\"cycle\":%" PRIu64
                  ",\"t_cycle_ns\":%" PRIu64,
              s->version, s->boot_nonce, s->cycle, s->t_cycle_ns);
    jb_printf(&b, ",\"mode\":%u,\"mode_name\":\"%s\",\"brake_level\":%u,\"reason\":%u,"
                  "\"reason_name\":\"%s\",\"traction_cut\":%u",
              s->mode, ls_json_mode_name(s->mode), s->brake_level, s->reason,
              ls_json_reason_name(s->reason), s->traction_cut);
    jb_printf(&b, ",\"speed_mm_s\":%" PRId32 ",\"pos_mm\":%" PRIu64 ",\"eoa_mm\":%" PRIu64
                  ",\"svl_mm\":%" PRIu64,
              s->speed_mm_s, s->pos_mm, s->eoa_mm, s->svl_mm);
    jb_printf(&b, ",\"v_permitted_mm_s\":%" PRId32 ",\"v_warning_mm_s\":%" PRId32
                  ",\"v_sbi_mm_s\":%" PRId32 ",\"v_ebi_mm_s\":%" PRId32,
              s->v_permitted_mm_s, s->v_warning_mm_s, s->v_sbi_mm_s, s->v_ebi_mm_s);
    jb_printf(&b, ",\"target_dist_mm\":%" PRId64 ",\"target_speed_mm_s\":%" PRId32
                  ",\"missed_cycles\":%" PRIu32 ",\"tick_gaps\":%" PRIu32
                  ",\"lateness_p99_us\":%" PRIu32 ",\"lateness_max_us\":%" PRIu32
                  ",\"odo_age_ns\":%" PRIu64,
              s->target_dist_mm, s->target_speed_mm_s, s->missed_cycles, s->tick_gaps,
              s->lateness_p99_us, s->lateness_max_us, s->odo_age_ns);
    jb_printf(&b, ",\"ebi_point_mm\":%" PRId64 ",\"sbi_point_mm\":%" PRId64 ",\"w_point_mm\":%" PRId64
                  ",\"p_point_mm\":%" PRId64 ",\"i_point_mm\":%" PRId64 "}",
              s->ebi_point_mm, s->sbi_point_mm, s->w_point_mm, s->p_point_mm, s->i_point_mm);
    return jb_done(&b);
}

size_t ls_json_truth(char *out, size_t cap, const char *source, const lsp_snap_t *t) {
    jb_t b = {out, cap, 0, 0};
    jb_head(&b, "truth", source, t->t_ns);
    jb_printf(&b, ",\"label\":\"" LSP_LABEL "\",\"scenario\":");
    jb_str(&b, t->scenario);
    jb_printf(&b, ",\"seed\":%" PRIu64 ",\"sim_ms\":%" PRIu64 ",\"pos_true_mm\":%" PRIu64
                  ",\"speed_true_mm_s\":%" PRId32 ",\"accel_mm_s2\":%" PRId32
                  ",\"brake_decel_mm_s2\":%" PRId32 ",\"gradient_permille\":%" PRId32,
              t->seed, t->sim_ms, t->pos_mm, t->speed_mm_s, t->acc_mm_s2,
              t->brake_decel_mm_s2, t->gradient_permille);
    jb_printf(&b, ",\"notch\":%d,\"driver_service_brake\":%u,\"brake_applied\":%u,"
                  "\"traction_cut\":%u,\"static_limit_mm_s\":%" PRId32
                  ",\"ticks_emitted\":%" PRIu64 ",\"energy_j\":%" PRIu64
                  ",\"eoa_mm\":%" PRIu64 ",\"spad_signal_id\":%" PRIu32 ",\"signals\":[",
              t->notch, t->drv_service, t->act_level, t->traction_cut, t->static_limit_mm_s,
              t->ticks_emitted, t->energy_j, t->eoa_mm, t->spad_signal_id);
    uint32_t n = t->n_signals > LSP_MAX_SIGNALS ? LSP_MAX_SIGNALS : t->n_signals;
    for (uint32_t i = 0; i < n; i++)
        jb_printf(&b, "%s{\"id\":%" PRIu32 ",\"pos_mm\":%" PRIu64 ",\"aspect\":\"%s\"}",
                  i ? "," : "", t->signal_id[i], t->signal_pos_mm[i],
                  ls_json_aspect_name(t->aspect[i]));
    jb_printf(&b, "]}");
    return jb_done(&b);
}

size_t ls_json_advice(char *out, size_t cap, const char *source, uint64_t t_ns,
                      const ls_advice_t *a, const char *model, uint32_t slow_ms) {
    jb_t b = {out, cap, 0, 0};
    jb_head(&b, "advice", source, t_ns);
    jb_printf(&b, ",\"action\":\"%s\",\"action_id\":%u,\"confidence_pct\":%u,"
                  "\"model_out\":[%.4f,%.4f,%.4f],\"inference_us\":%" PRIu32
                  ",\"slow_ms\":%" PRIu32 ",\"model\":",
              ls_json_action_name(a->action), a->action, a->confidence_pct,
              (double)a->model_out[0], (double)a->model_out[1], (double)a->model_out[2],
              a->inference_us, slow_ms);
    jb_str(&b, model ? model : "");
    jb_printf(&b, "}");
    return jb_done(&b);
}

size_t ls_json_event(char *out, size_t cap, const char *source, uint64_t t_ns,
                     const char *kind, const char *detail_json, int synthetic) {
    jb_t b = {out, cap, 0, 0};
    jb_head(&b, "event", source, t_ns);
    jb_printf(&b, ",\"kind\":");
    jb_str(&b, kind);
    jb_printf(&b, ",\"synthetic\":%s,\"detail\":%s}", synthetic ? "true" : "false",
              detail_json && *detail_json ? detail_json : "{}");
    return jb_done(&b);
}

size_t ls_json_metrics(char *out, size_t cap, const char *source, uint64_t t_ns,
                       const ls_metrics_view_t *m) {
    jb_t b = {out, cap, 0, 0};
    jb_head(&b, "metrics", source, t_ns);
    jb_printf(&b, ",\"cycles\":%" PRIu64 ",\"missed_cycles\":%" PRIu64
                  ",\"lateness_p99_us\":%" PRIu32 ",\"lateness_max_us\":%" PRIu32
                  ",\"ticks_emitted\":%" PRIu64 ",\"ticks_counted\":%" PRIu64
                  ",\"tick_gaps\":%" PRIu32 ",\"pos_err_mm\":%" PRId64
                  ",\"pos_err_max_mm\":%" PRId64 ",\"ring_drops\":%" PRIu64
                  ",\"sse_clients\":%" PRIu32 ",\"sse_dropped\":%" PRIu64
                  ",\"denied\":%" PRIu32 ",\"advice_count\":%" PRIu64
                  ",\"uptime_ms\":%" PRIu64 "}",
              m->cycles, m->missed_cycles, m->lateness_p99_us, m->lateness_max_us,
              m->ticks_emitted, m->ticks_counted, m->tick_gaps, m->pos_err_mm,
              m->pos_err_max_mm, m->ring_drops, m->sse_clients, m->sse_dropped, m->denied,
              m->advice_count, m->uptime_ms);
    return jb_done(&b);
}

size_t ls_json_track(char *out, size_t cap, const char *source, const lsp_track_t *t,
                     uint64_t overlap_mm) {
    jb_t b = {out, cap, 0, 0};
    jb_head(&b, "track", source, 0);
    jb_printf(&b, ",\"label\":\"" LSP_LABEL "\",\"length_mm\":%" PRIu64
                  ",\"line_speed_mm_s\":%" PRId32 ",\"overlap_mm\":%" PRIu64 ",\"signals\":[",
              t->length_mm, t->line_speed_mm_s, overlap_mm);
    for (uint32_t i = 0; i < t->n_signals && i < LSP_MAX_SIGNALS; i++)
        jb_printf(&b, "%s{\"id\":%" PRIu32 ",\"pos_mm\":%" PRIu64 "}", i ? "," : "",
                  t->signals[i].id, t->signals[i].pos_mm);
    jb_printf(&b, "],\"speed_restrictions\":[");
    for (uint32_t i = 0; i < t->n_speed && i < LSP_MAX_SEGS; i++)
        jb_printf(&b, "%s{\"start_mm\":%" PRIu64 ",\"end_mm\":%" PRIu64 ",\"v_max_mm_s\":%" PRId32 "}",
                  i ? "," : "", t->speed[i].start_mm, t->speed[i].end_mm, t->speed[i].v_max_mm_s);
    jb_printf(&b, "],\"gradients\":[");
    for (uint32_t i = 0; i < t->n_grad && i < LSP_MAX_SEGS; i++)
        jb_printf(&b, "%s{\"start_mm\":%" PRIu64 ",\"end_mm\":%" PRIu64 ",\"permille\":%" PRId32 "}",
                  i ? "," : "", t->grad[i].start_mm, t->grad[i].end_mm, t->grad[i].permille);
    jb_printf(&b, "]}");
    return jb_done(&b);
}

size_t ls_json_trace(char *out, size_t cap, const char *source, const char *ring,
                     const ls_trace_t *r) {
    static const char *kinds[] = {"?", "cycle", "tick", "truth", "event"};
    jb_t b = {out, cap, 0, 0};
    jb_head(&b, "trace", source, r->t_ns);
    jb_printf(&b, ",\"ring\":");
    jb_str(&b, ring);
    jb_printf(&b, ",\"kind\":\"%s\",\"kind_id\":%u,\"src\":%u,\"seq\":%" PRIu32
                  ",\"a\":[%" PRId64 ",%" PRId64 ",%" PRId64 "],\"b\":[%" PRId32 ",%" PRId32
                  ",%" PRId32 ",%" PRId32 "],\"rsvd\":%" PRIu64 "}",
              r->kind < 5 ? kinds[r->kind] : "?", r->kind, r->src, r->seq,
              r->a[0], r->a[1], r->a[2], r->b[0], r->b[1], r->b[2], r->b[3], r->rsvd);
    return jb_done(&b);
}

size_t ls_json_cycle(char *out, size_t cap, const char *source, const ls_trace_t *r) {
    jb_t b = {out, cap, 0, 0};
    uint32_t bl = (uint32_t)r->b[2];
    jb_head(&b, "cycle", source, r->t_ns);
    jb_printf(&b, ",\"src\":%u,\"cycle\":%" PRIu32 ",\"lateness_ns\":%" PRId64 ",\"pos_est_mm\":%" PRId64
                  ",\"t_end_ns\":%" PRId64 ",\"speed_est_mm_s\":%" PRId32 ",\"mode\":%" PRId32
                  ",\"mode_name\":\"%s\",\"brake_level\":%u,\"reason\":%u,\"reason_name\":\"%s\""
                  ",\"traction_cut\":%u,\"odo_age_us\":%" PRId32 ",\"missed_cycles\":%" PRIu64 "}",
              r->src, r->seq, r->a[0], r->a[1], r->a[2], r->b[0], r->b[1],
              ls_json_mode_name((uint8_t)r->b[1]), bl & 0xffu, (bl >> 8) & 0xffu,
              ls_json_reason_name((uint8_t)((bl >> 8) & 0xffu)), (bl >> 16) & 0xffu, r->b[3], r->rsvd);
    return jb_done(&b);
}

size_t ls_json_truth_rec(char *out, size_t cap, const char *source, const ls_trace_t *r) {
    jb_t b = {out, cap, 0, 0};
    uint32_t w = (uint32_t)r->b[3];
    jb_head(&b, "truth", source, r->t_ns);
    jb_printf(&b, ",\"label\":\"" LSP_LABEL "\",\"sim_ms\":%" PRIu32 ",\"pos_true_mm\":%" PRId64
                  ",\"ticks_emitted\":%" PRId64 ",\"energy_j\":%" PRId64 ",\"speed_true_mm_s\":%" PRId32
                  ",\"accel_mm_s2\":%" PRId32 ",\"brake_decel_mm_s2\":%" PRId32 ",\"notch\":%u"
                  ",\"brake_applied\":%u,\"traction_cut\":%u,\"driver_service_brake\":%u,\"eoa_mm\":%" PRIu64 "}",
              r->seq, r->a[0], r->a[1], r->a[2], r->b[0], r->b[1], r->b[2],
              w & 0xffu, (w >> 8) & 0xffu, (w >> 16) & 0xffu, (w >> 24) & 0xffu, r->rsvd);
    return jb_done(&b);
}

size_t ls_json_tick(char *out, size_t cap, const char *source, const ls_trace_t *r) {
    jb_t b = {out, cap, 0, 0};
    jb_head(&b, "tick", source, r->t_ns);
    jb_printf(&b, ",\"seq\":%" PRIu32 ",\"t_emit_ns\":%" PRId64 ",\"pos_mm\":%" PRId64 ",\"received\":%" PRId64
                  ",\"speed_mm_s\":%" PRId32 ",\"advance\":%" PRId32 ",\"tick_gaps\":%" PRId32 ",\"dups\":%" PRId32
                  ",\"latency_ns\":%" PRId64 "}",
              r->seq, r->a[0], r->a[1], r->a[2], r->b[0], r->b[1], r->b[2], r->b[3],
              r->a[0] ? (int64_t)r->t_ns - r->a[0] : (int64_t)-1);
    return jb_done(&b);
}

size_t ls_json_vevent(char *out, size_t cap, const char *source, const char *ring, const ls_trace_t *r) {
    static const char *names[] = {"?", "start", "mode", "brake_cmd", "wd_trip", "ack", "ma",
                                  "io_error", "tick_gap", "overrun"};
    const char *kind = (r->a[0] >= 1 && r->a[0] <= 9) ? names[r->a[0]] : "vital_event";
    jb_t b = {out, cap, 0, 0};
    jb_head(&b, "event", source, r->t_ns);
    jb_printf(&b, ",\"kind\":\"%s\",\"synthetic\":false,\"detail\":{\"ring\":", kind);
    jb_str(&b, ring);
    jb_printf(&b, ",\"code\":%" PRId64 ",\"src\":%u,\"seq\":%" PRIu32 ",\"a1\":%" PRId64 ",\"a2\":%" PRId64
                  ",\"b\":[%" PRId32 ",%" PRId32 ",%" PRId32 ",%" PRId32 "]}}",
              r->a[0], r->src, r->seq, r->a[1], r->a[2], r->b[0], r->b[1], r->b[2], r->b[3]);
    return jb_done(&b);
}

/* ---- tiny tolerant parser for flat {"key":int,...} bodies ------------------ */
static int find_int(const char *body, size_t len, const char *key, long *val) {
    size_t kl = strlen(key);
    for (size_t i = 0; i + kl + 2 < len; i++) {
        if (body[i] != '"' || memcmp(body + i + 1, key, kl) != 0 || body[i + 1 + kl] != '"')
            continue;
        size_t j = i + 2 + kl;
        while (j < len && (body[j] == ' ' || body[j] == '\t')) j++;
        if (j >= len || body[j] != ':') continue;
        j++;
        while (j < len && (body[j] == ' ' || body[j] == '\t')) j++;
        if (j >= len) return 0;
        if (len - j >= 4 && memcmp(body + j, "true", 4) == 0) { *val = 1; return 1; }
        if (len - j >= 5 && memcmp(body + j, "false", 5) == 0) { *val = 0; return 1; }
        char num[24]; size_t k = 0;
        while (j < len && k + 1 < sizeof num &&
               (body[j] == '-' || (body[j] >= '0' && body[j] <= '9')))
            num[k++] = body[j++];
        num[k] = 0;
        if (k == 0 || (k == 1 && num[0] == '-')) return -1;
        *val = strtol(num, NULL, 10);
        return 1;
    }
    return 0;
}

int ls_json_parse_driver_input(const char *body, size_t len, ls_driver_input_t *in) {
    long v; int found = 0, r;
    ls_driver_input_t tmp = *in;
    if ((r = find_int(body, len, "power_notch", &v)) != 0) {
        if (r < 0 || v < 0 || v > 4) return -1;
        tmp.power_notch = (int8_t)v; found = 1;
    }
    if ((r = find_int(body, len, "service_brake", &v)) != 0) {
        if (r < 0 || v < 0 || v > 3) return -1;
        tmp.service_brake = (uint8_t)v; found = 1;
    }
    if ((r = find_int(body, len, "acknowledge", &v)) != 0) {
        if (r < 0 || v < 0 || v > 1) return -1;
        tmp.acknowledge = (uint8_t)v; found = 1;
    }
    if (!found) return -1;
    *in = tmp;
    return 0;
}
