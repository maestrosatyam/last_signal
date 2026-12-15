/* LAST SIGNAL — ETCS-inspired supervision. See supervision.h for the model,
 * units and the list of SUBSET-026 elements that are omitted. */
#include "supervision.h"

#include <stddef.h>

#define LS_V_SEARCH_MAX 200000   /* mm/s (720 km/h): binary-search upper bound */

static int64_t ceil_div(int64_t a, int64_t b)   /* a >= 0, b > 0 */
{
    return (a + b - 1) / b;
}

void ls_train_defaults(ls_train_t *t)
{
    t->a_eb_mm_s2        = 900;     /* 0.9 m/s^2 guaranteed EB deceleration */
    t->a_acc_mm_s2       = 500;     /* 0.5 m/s^2 worst-case traction */
    t->t_detect_ms       = 150;     /* 50 ms cycle + 100 ms odometry age budget */
    t->t_traction_ms     = 1000;
    t->t_be_ms           = 1500;
    t->t_bs_ms           = 1500;
    t->t_warning_ms      = 2000;
    t->t_driver_ms       = 2000;
    t->t_ind_ms          = 5000;
    t->dv_warning_mm_s   = 1111;    /* 4.0 km/h */
    t->dv_sbi_mm_s       = 1528;    /* 5.5 km/h */
    t->dv_ebi_mm_s       = 2083;    /* 7.5 km/h */
    t->v_max_mm_s        = 44444;   /* 160 km/h */
    t->v_standstill_mm_s = 0;
}

int ls_train_valid(const ls_train_t *t)
{
    if (t->a_eb_mm_s2 <= 0 || t->a_eb_mm_s2 > 5000) return -1;
    if (t->a_acc_mm_s2 < 0 || t->a_acc_mm_s2 > 5000) return -1;
    if (t->t_detect_ms < 0 || t->t_traction_ms < 0 || t->t_be_ms < 0 || t->t_bs_ms < 0 ||
        t->t_warning_ms < 0 || t->t_driver_ms < 0 || t->t_ind_ms < 0) return -1;
    if (t->t_detect_ms + t->t_traction_ms > 60000 || t->t_be_ms > 60000) return -1;
    if (t->dv_warning_mm_s < 0 || t->dv_sbi_mm_s < t->dv_warning_mm_s ||
        t->dv_ebi_mm_s < t->dv_sbi_mm_s) return -1;
    if (t->v_max_mm_s <= 0 || t->v_max_mm_s > LS_V_SEARCH_MAX / 2) return -1;
    if (t->v_standstill_mm_s < 0 || t->v_standstill_mm_s >= t->v_max_mm_s) return -1;
    return 0;
}

int64_t ls_sup_trigger_dist(const ls_train_t *t, int kind, int32_t v_mm_s, int32_t ve_mm_s)
{
    const int64_t v  = v_mm_s < 0 ? 0 : v_mm_s;
    const int64_t ve = ve_mm_s < 0 ? 0 : ve_mm_s;
    const int64_t t1 = (int64_t)t->t_detect_ms + t->t_traction_ms;
    const int64_t acc = t->a_acc_mm_s2;

    int64_t d = ceil_div(v * t1, 1000) + ceil_div(acc * t1 * t1, 2000000);
    const int64_t v_bec = v + ceil_div(acc * t1, 1000);
    d += ceil_div(v_bec * t->t_be_ms, 1000);
    if (v_bec > ve)
        d += ceil_div(v_bec * v_bec - ve * ve, 2 * (int64_t)t->a_eb_mm_s2);
    if (kind == LS_CURVE_EBI) return d;
    d += ceil_div(v * t->t_bs_ms, 1000);
    if (kind == LS_CURVE_SBI) return d;
    d += ceil_div(v * t->t_warning_ms, 1000);
    if (kind == LS_CURVE_W) return d;
    d += ceil_div(v * t->t_driver_ms, 1000);
    if (kind == LS_CURVE_P) return d;
    d += ceil_div(v * t->t_ind_ms, 1000);
    return d;
}

int32_t ls_sup_speed_at(const ls_train_t *t, int kind, int64_t d_mm, int32_t ve_mm_s)
{
    if (ls_sup_trigger_dist(t, kind, 0, ve_mm_s) > d_mm) return 0;
    int32_t lo = 0, hi = LS_V_SEARCH_MAX;
    if (ls_sup_trigger_dist(t, kind, hi, ve_mm_s) <= d_mm) return hi;
    /* invariant: D(lo) <= d < D(hi); at most 18 iterations */
    while (hi - lo > 1) {
        const int32_t mid = lo + (hi - lo) / 2;
        if (ls_sup_trigger_dist(t, kind, mid, ve_mm_s) <= d_mm) lo = mid;
        else hi = mid;
    }
    return lo;
}

static int32_t min32(int32_t a, int32_t b) { return a < b ? a : b; }
static int32_t max32(int32_t a, int32_t b) { return a > b ? a : b; }

void ls_sup_curves(const ls_train_t *t, const ls_profile_t *p, uint64_t front_mm,
                   ls_curves_t *out)
{
    /* Ceiling: MRSP at the front end. */
    int32_t ceil_v = min32(p->line_speed_mm_s, t->v_max_mm_s);
    const uint32_t nr = p->n_restr < LS_SUP_MAX_RESTR ? p->n_restr : LS_SUP_MAX_RESTR;
    for (uint32_t i = 0; i < nr; i++) {
        const ls_restr_t *r = &p->restr[i];
        if (r->start_mm <= front_mm && front_mm < r->end_mm) ceil_v = min32(ceil_v, r->v_mm_s);
    }
    if (ceil_v < 0) ceil_v = 0;

    int32_t v[LS_CURVE_N];
    v[LS_CURVE_EBI] = ceil_v + t->dv_ebi_mm_s;
    v[LS_CURVE_SBI] = ceil_v + t->dv_sbi_mm_s;
    v[LS_CURVE_W]   = ceil_v + t->dv_warning_mm_s;
    v[LS_CURVE_P]   = ceil_v;
    v[LS_CURVE_I]   = INT32_MAX;               /* indication comes from targets only */

    /* Stop target: EBD ends at the SvL with speed 0. */
    const int64_t d_svl = (int64_t)p->svl_mm - (int64_t)front_mm;
    int32_t best_vp = INT32_MAX;
    int64_t best_dist = (int64_t)p->eoa_mm - (int64_t)front_mm;
    int32_t best_vt = 0;
    {
        int32_t vp = 0;
        for (int k = 0; k < LS_CURVE_N; k++) {
            const int32_t vk = ls_sup_speed_at(t, k, d_svl, 0);
            v[k] = min32(v[k], vk);
            if (k == LS_CURVE_P) vp = vk;
        }
        best_vp = vp;
    }

    /* Speed-restriction targets ahead of the front and before the SvL. */
    const int32_t dv_floor[LS_CURVE_N] = { t->dv_ebi_mm_s, t->dv_sbi_mm_s,
                                           t->dv_warning_mm_s, 0, 0 };
    for (uint32_t i = 0; i < nr; i++) {
        const ls_restr_t *r = &p->restr[i];
        if (r->start_mm <= front_mm || r->start_mm >= p->svl_mm) continue;
        const int64_t d = (int64_t)r->start_mm - (int64_t)front_mm;
        const int32_t ve = r->v_mm_s + t->dv_ebi_mm_s;
        int32_t vp = 0;
        for (int k = 0; k < LS_CURVE_N; k++) {
            const int32_t vk = max32(ls_sup_speed_at(t, k, d, ve), r->v_mm_s + dv_floor[k]);
            v[k] = min32(v[k], vk);
            if (k == LS_CURVE_P) vp = vk;
        }
        if (vp < best_vp || (vp == best_vp && d < best_dist)) {
            best_vp = vp; best_dist = d; best_vt = r->v_mm_s;
        }
    }

    if (v[LS_CURVE_I] > v[LS_CURVE_P]) v[LS_CURVE_I] = v[LS_CURVE_P];

    out->v_ebi_mm_s = v[LS_CURVE_EBI];
    out->v_sbi_mm_s = v[LS_CURVE_SBI];
    out->v_w_mm_s   = v[LS_CURVE_W];
    out->v_p_mm_s   = v[LS_CURVE_P];
    out->v_i_mm_s   = v[LS_CURVE_I];
    out->v_ceiling_mm_s   = ceil_v;
    out->target_dist_mm   = best_dist;
    out->target_speed_mm_s = best_vt;
    out->svl_dist_mm      = d_svl;
}

void ls_sup_points(const ls_train_t *t, const ls_profile_t *p, uint64_t front_mm,
                   int32_t v_mm_s, ls_points_t *out)
{
    const int32_t v = v_mm_s < 0 ? 0 : v_mm_s;
    for (int k = 0; k < LS_CURVE_N; k++)
        out->point_mm[k] = (int64_t)p->svl_mm - ls_sup_trigger_dist(t, k, v, 0);
    const uint32_t nr = p->n_restr < LS_SUP_MAX_RESTR ? p->n_restr : LS_SUP_MAX_RESTR;
    for (uint32_t i = 0; i < nr; i++) {
        const ls_restr_t *r = &p->restr[i];
        if (r->start_mm <= front_mm || r->start_mm >= p->svl_mm || v <= r->v_mm_s) continue;
        for (int k = 0; k < LS_CURVE_N; k++) {
            const int64_t pt = (int64_t)r->start_mm -
                               ls_sup_trigger_dist(t, k, v, r->v_mm_s + t->dv_ebi_mm_s);
            if (pt < out->point_mm[k]) out->point_mm[k] = pt;
        }
    }
}

void ls_sup_init(ls_sup_state_t *s)
{
    s->mode = LS_MODE_STANDSTILL;
    s->eb_latched = 0;
    s->eb_reason = LS_REASON_NONE;
    s->sb_active = 0;
}

static void latch(ls_sup_state_t *s, uint8_t reason)
{
    if (!s->eb_latched) {
        s->eb_latched = 1;
        s->eb_reason = reason;
    } else if (reason == LS_REASON_EOA_PASSED) {
        s->eb_reason = reason;       /* a trip outranks the reason that latched first */
    }
}

void ls_sup_step(ls_sup_state_t *s, const ls_train_t *t, const ls_profile_t *p,
                 const ls_curves_t *c, const ls_sup_in_t *in, ls_sup_out_t *out)
{
    const int32_t v = in->v_mm_s < 0 ? 0 : in->v_mm_s;
    const int standstill = v <= t->v_standstill_mm_s;
    const int passed_eoa = in->front_mm > p->eoa_mm;
    int released = 0;

    /* (1) EB release: standstill + trustworthy odometry + driver acknowledge. */
    if (s->eb_latched && standstill && in->odo_ok && in->ack) {
        s->eb_latched = 0;
        s->eb_reason = LS_REASON_NONE;
        released = 1;
    }

    /* (2) EB triggers. */
    if (!in->odo_ok)              latch(s, LS_REASON_ODO_FAULT);
    else if (passed_eoa)          latch(s, LS_REASON_EOA_PASSED);
    else if (v > c->v_ebi_mm_s)   latch(s, LS_REASON_EBI);
    if (s->eb_latched) released = 0;     /* re-latched in the same step */

    /* (3) Service brake intervention with ETCS-style revocation at V_P. */
    if (s->eb_latched) {
        s->sb_active = 0;
    } else if (v > c->v_sbi_mm_s) {
        s->sb_active = 1;
    } else if (s->sb_active && v <= c->v_p_mm_s) {
        s->sb_active = 0;
    }

    /* (4) Status. */
    if (s->eb_latched)
        s->mode = (passed_eoa || s->eb_reason == LS_REASON_EOA_PASSED) ? LS_MODE_TRIP
                                                                       : LS_MODE_INT_EB;
    else if (s->sb_active)          s->mode = LS_MODE_INT_SB;
    else if (v > c->v_w_mm_s)       s->mode = LS_MODE_WRN;
    else if (v > c->v_p_mm_s)       s->mode = LS_MODE_OVS;
    else if (standstill)            s->mode = LS_MODE_STANDSTILL;
    else if (v > c->v_i_mm_s)       s->mode = LS_MODE_IND;
    else                            s->mode = LS_MODE_FS;

    out->brake_level  = s->eb_latched ? LS_BRAKE_EMERGENCY
                      : s->sb_active  ? LS_BRAKE_SERVICE : LS_BRAKE_NONE;
    out->traction_cut = (s->eb_latched || s->sb_active) ? 1 : 0;
    out->reason       = s->eb_latched ? s->eb_reason
                      : s->sb_active  ? LS_REASON_SBI : LS_REASON_NONE;
    out->released     = (uint8_t)released;
}

const char *ls_mode_name(uint8_t mode)
{
    static const char *const names[] = { "STANDSTILL", "FS", "IND", "OVS", "WRN",
                                         "INT_SB", "INT_EB", "TRIP" };
    return mode < sizeof names / sizeof names[0] ? names[mode] : "?";
}
