/* LAST SIGNAL — dmi stream logic. See dmi_core.h and docs/STREAM.md. */
#include "dmi_core.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

static void out(dmi_core_t *d, const char *buf, size_t n) { if (n) d->emit(d->ctx, buf, n); }

void dmi_core_init(dmi_core_t *d, const char *source, dmi_emit_fn emit, void *ctx, uint64_t now_ns) {
    memset(d, 0, sizeof *d);
    d->source = source; d->emit = emit; d->ctx = ctx;
    d->last_mode = 0xff;
    d->t_start_ns = now_ns;
}

void dmi_core_event(dmi_core_t *d, uint64_t t_ns, const char *kind, const char *detail) {
    char buf[1024];
    out(d, buf, ls_json_event(buf, sizeof buf, d->source, t_ns, kind, detail, 0));
}

void dmi_core_on_status(dmi_core_t *d, const ls_status_t *s) {
    if (d->have_status && s->cycle == d->st.cycle && s->boot_nonce == d->st.boot_nonce) return;
    char buf[2048], det[320];
    if (d->have_status && s->boot_nonce != d->last_nonce) {
        snprintf(det, sizeof det, "{\"proc\":\"enforcer\",\"boot_nonce\":%" PRIu64 "}", s->boot_nonce);
        dmi_core_event(d, s->t_cycle_ns, "restart", det);
    }
    d->st = *s;
    d->have_status = 1;
    d->last_nonce = s->boot_nonce;
    d->status_msgs++;
    out(d, buf, ls_json_status(buf, sizeof buf, d->source, s->t_cycle_ns, s));

    if (s->eoa_mm != d->last_eoa) {
        snprintf(det, sizeof det, "{\"eoa_mm\":%" PRIu64 ",\"svl_mm\":%" PRIu64 "}", s->eoa_mm, s->svl_mm);
        dmi_core_event(d, s->t_cycle_ns, "ma_update", det);
        d->last_eoa = s->eoa_mm;
    }
    if (s->mode != d->last_mode) {
        if (s->mode == LS_MODE_INT_SB || s->mode == LS_MODE_INT_EB || s->mode == LS_MODE_TRIP) {
            snprintf(det, sizeof det, "{\"mode\":\"%s\",\"reason\":\"%s\",\"brake_level\":%u,"
                     "\"speed_mm_s\":%" PRId32 ",\"pos_mm\":%" PRIu64 ",\"eoa_mm\":%" PRIu64 "}",
                     ls_json_mode_name(s->mode), ls_json_reason_name(s->reason), s->brake_level,
                     s->speed_mm_s, s->pos_mm, s->eoa_mm);
            dmi_core_event(d, s->t_cycle_ns, "intervention", det);
            d->stopped_reported = 0;
            d->braking_seen = 1;
        }
        d->last_mode = s->mode;
    }
    if (d->last_brake == LS_BRAKE_EMERGENCY && s->brake_level == LS_BRAKE_NONE)
        dmi_core_event(d, s->t_cycle_ns, "eb_release", "{}");
    d->last_brake = s->brake_level;
}

void dmi_core_on_truth(dmi_core_t *d, const lsp_snap_t *t) {
    char buf[2048], det[256];
    d->truth = *t;
    d->have_truth = 1;
    out(d, buf, ls_json_truth(buf, sizeof buf, d->source, t));
    if (d->have_status && t->t_ns >= d->st.t_cycle_ns) {
        /* truth at the status instant: back-extrapolate the newer truth sample */
        int64_t dt_ns = (int64_t)(t->t_ns - d->st.t_cycle_ns);
        if (dt_ns < 20000000) {     /* only pair samples < 20 ms apart */
            int64_t truth_at = (int64_t)t->pos_mm - (int64_t)t->speed_mm_s * dt_ns / 1000000000;
            d->pos_err_mm = (int64_t)d->st.pos_mm - truth_at;
            int64_t a = d->pos_err_mm < 0 ? -d->pos_err_mm : d->pos_err_mm;
            if (a > d->pos_err_max_mm) d->pos_err_max_mm = a;
        }
    }
    if (t->act_level != LS_BRAKE_NONE) d->braking_seen = 1;
    if (d->braking_seen && !d->stopped_reported && t->speed_mm_s == 0) {
        int64_t margin = (int64_t)t->eoa_mm - (int64_t)t->pos_mm;
        snprintf(det, sizeof det, "{\"pos_true_mm\":%" PRIu64 ",\"eoa_mm\":%" PRIu64 ",\"margin_mm\":%" PRId64
                 ",\"note\":\"margin = EoA - true front; negative = overrun\"}", t->pos_mm, t->eoa_mm, margin);
        dmi_core_event(d, t->t_ns, "stopped", det);
        d->stopped_reported = 1;
        d->braking_seen = 0;
    }
    if (t->spad_signal_id && t->spad_signal_id != d->spad_reported) {
        snprintf(det, sizeof det, "{\"signal_id\":%" PRIu32 "}", t->spad_signal_id);
        dmi_core_event(d, t->t_ns, "spad", det);
        d->spad_reported = t->spad_signal_id;
    }
}

void dmi_core_on_advice(dmi_core_t *d, const ls_advice_t *a, uint64_t t_ns, const char *model) {
    char buf[512];
    d->advice_count++;
    out(d, buf, ls_json_advice(buf, sizeof buf, d->source, t_ns, a, model, d->das_slow_ms));
}

void dmi_core_on_event(dmi_core_t *d, const ls_evb_slot_t *e) {
    if (e->code == LS_EVB_DENIED) d->denied++;
    if (e->code == LS_EVB_DAS_SLOW) d->das_slow_ms = (uint32_t)e->arg;
    dmi_core_event(d, e->t_ns, e->kind[0] ? e->kind : "event", e->detail);
}

void dmi_core_metrics(dmi_core_t *d, uint64_t now_ns, uint32_t sse_clients, uint64_t sse_dropped,
                      uint64_t ring_drops) {
    ls_metrics_view_t m;
    memset(&m, 0, sizeof m);
    m.cycles = d->st.cycle;
    m.missed_cycles = d->st.missed_cycles;
    m.lateness_p99_us = d->st.lateness_p99_us;
    m.lateness_max_us = d->st.lateness_max_us;
    m.ticks_emitted = d->truth.ticks_emitted;
    m.ticks_counted = 0;               /* not visible to the dmi; see exporter "ticks" ring */
    m.tick_gaps = d->st.tick_gaps;
    m.pos_err_mm = d->pos_err_mm;
    m.pos_err_max_mm = d->pos_err_max_mm;
    m.ring_drops = ring_drops;
    m.sse_clients = sse_clients;
    m.sse_dropped = sse_dropped;
    m.denied = d->denied;
    m.advice_count = d->advice_count;
    m.uptime_ms = (now_ns - d->t_start_ns) / 1000000u;
    char buf[1024];
    out(d, buf, ls_json_metrics(buf, sizeof buf, d->source, now_ns, &m));
}
