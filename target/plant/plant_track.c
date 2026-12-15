/* LAST SIGNAL — track.txt -> SIMULATED plant track. See plant_track.h. */
#include "plant_track.h"
#include <string.h>

int lsp_track_from(lsp_track_t *out, const ls_track_t *in) {
    if (in->n_signals > LSP_MAX_SIGNALS || in->n_speed > LSP_MAX_SEGS || in->n_grad > LSP_MAX_SEGS)
        return -1;
    memset(out, 0, sizeof *out);
    out->length_mm = in->length_mm;
    out->line_speed_mm_s = in->line_speed_mm_s;
    out->n_signals = in->n_signals;
    for (uint32_t i = 0; i < in->n_signals; i++) {
        out->signals[i].id = in->signals[i].id;
        out->signals[i].pos_mm = in->signals[i].pos_mm;
        if (i && in->signals[i].pos_mm <= in->signals[i - 1].pos_mm) return -1; /* must be sorted */
    }
    out->n_speed = in->n_speed;
    for (uint32_t i = 0; i < in->n_speed; i++) {
        out->speed[i].start_mm = in->speed[i].start_mm;
        out->speed[i].end_mm = in->speed[i].end_mm;
        out->speed[i].v_max_mm_s = in->speed[i].v_mm_s;
    }
    out->n_grad = in->n_grad;
    for (uint32_t i = 0; i < in->n_grad; i++) {
        out->grad[i].start_mm = in->grad[i].start_mm;
        out->grad[i].end_mm = in->grad[i].end_mm;
        out->grad[i].permille = in->grad[i].permille;
    }
    return 0;
}

int lsp_track_equal(const lsp_track_t *a, const lsp_track_t *b) {
    if (a->length_mm != b->length_mm || a->line_speed_mm_s != b->line_speed_mm_s ||
        a->n_signals != b->n_signals || a->n_speed != b->n_speed || a->n_grad != b->n_grad)
        return -1;
    for (uint32_t i = 0; i < a->n_signals; i++)
        if (a->signals[i].id != b->signals[i].id || a->signals[i].pos_mm != b->signals[i].pos_mm) return -1;
    for (uint32_t i = 0; i < a->n_speed; i++)
        if (a->speed[i].start_mm != b->speed[i].start_mm || a->speed[i].end_mm != b->speed[i].end_mm ||
            a->speed[i].v_max_mm_s != b->speed[i].v_max_mm_s) return -1;
    for (uint32_t i = 0; i < a->n_grad; i++)
        if (a->grad[i].start_mm != b->grad[i].start_mm || a->grad[i].end_mm != b->grad[i].end_mm ||
            a->grad[i].permille != b->grad[i].permille) return -1;
    return 0;
}
