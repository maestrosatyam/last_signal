/* Host unit tests: supervision curves and status machine (target/common/supervision.c). */
#include <string.h>

#include "ls_test.h"
#include "supervision.h"

static ls_train_t T;

static void setup(void) { ls_train_defaults(&T); }

static ls_profile_t stop_profile(uint64_t eoa)
{
    ls_profile_t p;
    memset(&p, 0, sizeof p);
    p.eoa_mm = eoa;
    p.svl_mm = eoa + 50000;
    p.line_speed_mm_s = 44444;
    return p;
}

static void test_defaults_valid(void)
{
    CHECK_EQ(ls_train_valid(&T), 0);
    ls_train_t bad = T; bad.a_eb_mm_s2 = 0;               CHECK(ls_train_valid(&bad) != 0);
    bad = T; bad.dv_ebi_mm_s = bad.dv_sbi_mm_s - 1;       CHECK(ls_train_valid(&bad) != 0);
    bad = T; bad.t_be_ms = -1;                            CHECK(ls_train_valid(&bad) != 0);
}

static void test_trigger_monotonic_and_ordered(void)
{
    for (int ve = 0; ve <= 20000; ve += 10000) {
        int64_t prev[LS_CURVE_N];
        for (int k = 0; k < LS_CURVE_N; k++) prev[k] = -1;
        int mono_ok = 1, order_ok = 1;
        for (int32_t v = 0; v <= 60000; v += 37) {
            int64_t d[LS_CURVE_N];
            for (int k = 0; k < LS_CURVE_N; k++) {
                d[k] = ls_sup_trigger_dist(&T, k, v, ve);
                if (d[k] < prev[k]) mono_ok = 0;
                prev[k] = d[k];
            }
            for (int k = 1; k < LS_CURVE_N; k++) if (d[k] < d[k - 1]) order_ok = 0;
        }
        CHECK(mono_ok);
        CHECK(order_ok);
    }
    /* sanity: EB-only braking distance from 160 km/h is about 1.1 km plus reaction */
    int64_t d = ls_sup_trigger_dist(&T, LS_CURVE_EBI, 44444, 0);
    CHECK(d > 1097000 && d < 1400000);
}

static void test_speed_at_inverse(void)
{
    int ok_max = 1, ok_mono = 1;
    int32_t prev = 0;
    for (int64_t dist = -1000; dist <= 3000000; dist += 997) {
        for (int k = 0; k < LS_CURVE_N; k++) {
            int32_t v = ls_sup_speed_at(&T, k, dist, 0);
            if (v > 0 && ls_sup_trigger_dist(&T, k, v, 0) > dist) ok_max = 0;
            if (ls_sup_trigger_dist(&T, k, v + 1, 0) <= dist) ok_max = 0;
            if (k == LS_CURVE_P) { if (v < prev) ok_mono = 0; prev = v; }
        }
    }
    CHECK(ok_max);
    CHECK(ok_mono);
    CHECK_EQ(ls_sup_speed_at(&T, LS_CURVE_EBI, -5, 0), 0);
}

static void check_order(const ls_curves_t *c, int *ok)
{
    if (!(c->v_ebi_mm_s >= c->v_sbi_mm_s && c->v_sbi_mm_s >= c->v_w_mm_s &&
          c->v_w_mm_s >= c->v_p_mm_s && c->v_p_mm_s >= c->v_i_mm_s && c->v_i_mm_s >= 0))
        *ok = 0;
}

static void test_curves_order_and_approach(void)
{
    ls_profile_t p = stop_profile(3000000);
    /* restriction 60 km/h at 1.2..1.6 km, 40 km/h at 2.0..2.2 km */
    p.restr[0] = (ls_restr_t){ 1200000, 1600000, 16667 };
    p.restr[1] = (ls_restr_t){ 2000000, 2200000, 11111 };
    p.n_restr = 2;
    int ok = 1, mono = 1, under_restr = 1;
    int32_t prev_p_stop = INT32_MAX;
    ls_profile_t only_stop = stop_profile(3000000);
    for (uint64_t x = 0; x <= 3100000; x += 1000) {
        ls_curves_t c;
        ls_sup_curves(&T, &p, x, &c);
        check_order(&c, &ok);
        if (x >= 1200000 && x < 1600000 && c.v_p_mm_s > 16667) under_restr = 0;
        ls_curves_t s;
        ls_sup_curves(&T, &only_stop, x, &s);
        check_order(&s, &ok);
        if (s.v_p_mm_s > prev_p_stop) mono = 0;     /* approaching the SvL: never rises */
        prev_p_stop = s.v_p_mm_s;
    }
    CHECK(ok);
    CHECK(mono);
    CHECK(under_restr);
    ls_curves_t c;
    ls_sup_curves(&T, &only_stop, 3050000, &c);          /* at the SvL */
    CHECK_EQ(c.v_ebi_mm_s, 0);
    CHECK_EQ(c.v_p_mm_s, 0);
    ls_sup_curves(&T, &only_stop, 0, &c);                /* 3 km away: ceiling */
    CHECK_EQ(c.v_p_mm_s, 44444);
    CHECK_EQ(c.v_ebi_mm_s, 44444 + T.dv_ebi_mm_s);
    CHECK_EQ(c.target_dist_mm, 3000000);
    CHECK_EQ(c.target_speed_mm_s, 0);
    /* most restrictive target is the 60 km/h restriction when close to it */
    ls_sup_curves(&T, &p, 1150000, &c);
    CHECK_EQ(c.target_speed_mm_s, 16667);
    CHECK_EQ(c.target_dist_mm, 50000);
}

/* Worst case from the EBI point: accelerate A_acc for t_detect+t_traction,
 * constant speed for T_be, then constant A_eb. Must stop at or before the SvL. */
static void test_stop_before_svl_analytic(void)
{
    int ok = 1;
    double worst_margin = 1e18;
    for (int32_t v0 = 50; v0 <= 60000; v0 += 50) {
        const double d_ebi = (double)ls_sup_trigger_dist(&T, LS_CURVE_EBI, v0, 0);
        const double v = v0, a = T.a_acc_mm_s2, aeb = T.a_eb_mm_s2;
        const double t1 = (T.t_detect_ms + T.t_traction_ms) / 1000.0;
        const double tbe = T.t_be_ms / 1000.0;
        const double vbec = v + a * t1;
        const double travel = v * t1 + 0.5 * a * t1 * t1 + vbec * tbe + vbec * vbec / (2 * aeb);
        const double margin = d_ebi - travel;
        if (margin < 0) ok = 0;
        if (margin < worst_margin) worst_margin = margin;
    }
    CHECK(ok);
    CHECK(worst_margin < 10.0);          /* and the bound is tight (< 1 cm of rounding) */
}

/* Closed loop: 1 ms physics, 50 ms supervision cycle on 100 ms-stale odometry,
 * driver holds full power (worst case), SB ignored (assume it fails). After
 * the EB command: traction persists T_traction, no braking for T_be, then A_eb. */
static void test_stop_before_svl_closed_loop(void)
{
    int ok = 1;
    for (int32_t v_start = 2000; v_start <= 44000; v_start += 3000) {
        ls_profile_t p = stop_profile(3000000);
        ls_sup_state_t st; ls_sup_init(&st);
        double x = 0, v = v_start;            /* mm, mm/s */
        double hx[101], hv[101];              /* 100 ms of history at 1 ms */
        for (int i = 0; i <= 100; i++) { hx[i] = x; hv[i] = v; }
        int64_t t_eb = -1;
        for (int64_t t = 0; t < 600000; t++) {   /* up to 600 s */
            hx[t % 101] = x; hv[t % 101] = v;
            const int old = (int)((t + 1) % 101);  /* sample taken 100 ms ago */
            if (t % 50 == 0 && t_eb < 0) {
                ls_curves_t c;
                ls_sup_in_t in = { (uint64_t)hx[old], (int32_t)hv[old], 0, 1 };
                ls_sup_out_t out;
                ls_sup_curves(&T, &p, in.front_mm, &c);
                ls_sup_step(&st, &T, &p, &c, &in, &out);
                if (out.brake_level == LS_BRAKE_EMERGENCY) t_eb = t;
            }
            double a;
            if (t_eb < 0 || t < t_eb + T.t_traction_ms) a = T.a_acc_mm_s2;
            else if (t < t_eb + T.t_traction_ms + T.t_be_ms) a = 0;
            else a = -T.a_eb_mm_s2;
            double vn = v + a * 0.001;
            if (vn < 0) vn = 0;
            x += (v + vn) * 0.5 * 0.001;
            v = vn;
            if (t_eb >= 0 && v == 0) break;
        }
        if (!(t_eb >= 0 && v == 0 && x <= (double)p.svl_mm)) {
            ok = 0;
            fprintf(stderr, "  closed loop v_start=%d: stop at %.0f mm, SvL %llu\n",
                    v_start, x, (unsigned long long)p.svl_mm);
        }
    }
    CHECK(ok);
}

static ls_curves_t fixed_curves(void)
{
    ls_curves_t c;
    memset(&c, 0, sizeof c);
    c.v_ebi_mm_s = 30000; c.v_sbi_mm_s = 28000; c.v_w_mm_s = 26000;
    c.v_p_mm_s = 24000;   c.v_i_mm_s = 20000;  c.v_ceiling_mm_s = 24000;
    return c;
}

static uint8_t step(ls_sup_state_t *s, const ls_profile_t *p, uint64_t x, int32_t v,
                    int ack, int odo_ok, ls_sup_out_t *o)
{
    ls_curves_t c = fixed_curves();
    ls_sup_in_t in = { x, v, (uint8_t)ack, (uint8_t)odo_ok };
    ls_sup_step(s, &T, p, &c, &in, o);
    return s->mode;
}

static void test_modes_basic(void)
{
    ls_profile_t p = stop_profile(5000000);
    ls_sup_state_t s; ls_sup_init(&s);
    ls_sup_out_t o;
    CHECK_EQ(step(&s, &p, 0, 0, 0, 1, &o), LS_MODE_STANDSTILL);
    CHECK_EQ(step(&s, &p, 0, 10000, 0, 1, &o), LS_MODE_FS);
    CHECK_EQ(o.brake_level, LS_BRAKE_NONE);
    CHECK_EQ(step(&s, &p, 0, 21000, 0, 1, &o), LS_MODE_IND);
    CHECK_EQ(step(&s, &p, 0, 25000, 0, 1, &o), LS_MODE_OVS);
    CHECK_EQ(step(&s, &p, 0, 27000, 0, 1, &o), LS_MODE_WRN);
    CHECK_EQ(o.traction_cut, 0);
    CHECK_EQ(step(&s, &p, 0, 29000, 0, 1, &o), LS_MODE_INT_SB);
    CHECK_EQ(o.brake_level, LS_BRAKE_SERVICE);
    CHECK_EQ(o.traction_cut, 1);
    CHECK_EQ(o.reason, LS_REASON_SBI);
    /* SB stays until v <= V_P */
    CHECK_EQ(step(&s, &p, 0, 25000, 0, 1, &o), LS_MODE_INT_SB);
    CHECK_EQ(step(&s, &p, 0, 24000, 0, 1, &o), LS_MODE_IND);
    CHECK_EQ(o.brake_level, LS_BRAKE_NONE);
    CHECK_EQ(o.traction_cut, 0);
}

static void test_eb_latch_and_release(void)
{
    ls_profile_t p = stop_profile(5000000);
    ls_sup_state_t s; ls_sup_init(&s);
    ls_sup_out_t o;
    CHECK_EQ(step(&s, &p, 0, 31000, 0, 1, &o), LS_MODE_INT_EB);
    CHECK_EQ(o.brake_level, LS_BRAKE_EMERGENCY);
    CHECK_EQ(o.reason, LS_REASON_EBI);
    CHECK_EQ(o.traction_cut, 1);
    /* slowing down below every curve: still latched */
    CHECK_EQ(step(&s, &p, 0, 10000, 0, 1, &o), LS_MODE_INT_EB);
    /* acknowledge while moving is ignored */
    CHECK_EQ(step(&s, &p, 0, 500, 1, 1, &o), LS_MODE_INT_EB);
    CHECK_EQ(o.released, 0);
    /* standstill without acknowledge: still latched */
    CHECK_EQ(step(&s, &p, 0, 0, 0, 1, &o), LS_MODE_INT_EB);
    CHECK_EQ(o.brake_level, LS_BRAKE_EMERGENCY);
    /* standstill + acknowledge but odometry faulty: still latched (reason odo) */
    CHECK_EQ(step(&s, &p, 0, 0, 1, 0, &o), LS_MODE_INT_EB);
    CHECK_EQ(o.released, 0);
    /* standstill + acknowledge + odo ok: released */
    CHECK_EQ(step(&s, &p, 0, 0, 1, 1, &o), LS_MODE_STANDSTILL);
    CHECK_EQ(o.released, 1);
    CHECK_EQ(o.brake_level, LS_BRAKE_NONE);
    CHECK_EQ(o.traction_cut, 0);
    CHECK_EQ(o.reason, LS_REASON_NONE);
    /* next cycle: released flag is one-shot */
    CHECK_EQ(step(&s, &p, 0, 0, 0, 1, &o), LS_MODE_STANDSTILL);
    CHECK_EQ(o.released, 0);
}

static void test_odo_fault_latches(void)
{
    ls_profile_t p = stop_profile(5000000);
    ls_sup_state_t s; ls_sup_init(&s);
    ls_sup_out_t o;
    CHECK_EQ(step(&s, &p, 0, 10000, 0, 0, &o), LS_MODE_INT_EB);
    CHECK_EQ(o.reason, LS_REASON_ODO_FAULT);
    CHECK_EQ(step(&s, &p, 0, 10000, 0, 1, &o), LS_MODE_INT_EB);   /* stays latched */
}

static void test_trip(void)
{
    ls_profile_t p = stop_profile(1000000);
    ls_sup_state_t s; ls_sup_init(&s);
    ls_sup_out_t o;
    /* latched by EBI first, then passes the EoA: reason upgrades to trip */
    CHECK_EQ(step(&s, &p, 990000, 31000, 0, 1, &o), LS_MODE_INT_EB);
    CHECK_EQ(step(&s, &p, 1000001, 20000, 0, 1, &o), LS_MODE_TRIP);
    CHECK_EQ(o.reason, LS_REASON_EOA_PASSED);
    /* standstill beyond EoA + ack: re-latched immediately, no release sent */
    CHECK_EQ(step(&s, &p, 1000100, 0, 1, 1, &o), LS_MODE_TRIP);
    CHECK_EQ(o.released, 0);
    CHECK_EQ(o.brake_level, LS_BRAKE_EMERGENCY);
    /* new authority beyond the train: ack at standstill releases */
    p.eoa_mm = 2000000; p.svl_mm = 2050000;
    CHECK_EQ(step(&s, &p, 1000100, 0, 1, 1, &o), LS_MODE_STANDSTILL);
    CHECK_EQ(o.released, 1);
    /* exactly at the EoA is not a trip */
    ls_sup_init(&s);
    CHECK_EQ(step(&s, &p, 2000000, 0, 0, 1, &o), LS_MODE_STANDSTILL);
}

/* Braking points: ordered I <= P <= W <= SBI <= EBI; at the EBI point the
 * supervised EBI speed equals the current speed; a faster train has earlier
 * points; a restriction ahead the train exceeds pulls the points earlier. */
static void test_points(void)
{
    ls_profile_t p = stop_profile(3000000);
    ls_points_t a, b;
    ls_sup_points(&T, &p, 0, 30000, &a);
    for (int k = 1; k < LS_CURVE_N; k++) CHECK(a.point_mm[k] <= a.point_mm[k - 1]);
    CHECK_EQ(a.point_mm[LS_CURVE_EBI], 3050000 - ls_sup_trigger_dist(&T, LS_CURVE_EBI, 30000, 0));
    ls_curves_t c;
    ls_sup_curves(&T, &p, (uint64_t)a.point_mm[LS_CURVE_EBI], &c);
    CHECK(c.v_ebi_mm_s >= 30000 && c.v_ebi_mm_s < 30100);
    ls_sup_points(&T, &p, 0, 40000, &b);
    CHECK(b.point_mm[LS_CURVE_EBI] < a.point_mm[LS_CURVE_EBI]);
    ls_sup_points(&T, &p, 0, 0, &b);                       /* standstill: points at/near the SvL */
    CHECK(b.point_mm[LS_CURVE_EBI] <= 3050000 && b.point_mm[LS_CURVE_EBI] > 3040000);
    p.restr[0] = (ls_restr_t){ 1200000, 1600000, 16667 };
    p.n_restr = 1;
    ls_sup_points(&T, &p, 0, 30000, &b);
    CHECK(b.point_mm[LS_CURVE_EBI] < 1200000);              /* the restriction binds first */
    ls_sup_points(&T, &p, 0, 15000, &b);                    /* below the restriction speed */
    CHECK_EQ(b.point_mm[LS_CURVE_EBI], 3050000 - ls_sup_trigger_dist(&T, LS_CURVE_EBI, 15000, 0));
}

int main(void)
{
    setup();
    LS_RUN(test_defaults_valid);
    LS_RUN(test_trigger_monotonic_and_ordered);
    LS_RUN(test_speed_at_inverse);
    LS_RUN(test_curves_order_and_approach);
    LS_RUN(test_stop_before_svl_analytic);
    LS_RUN(test_stop_before_svl_closed_loop);
    LS_RUN(test_modes_basic);
    LS_RUN(test_eb_latch_and_release);
    LS_RUN(test_odo_fault_latches);
    LS_RUN(test_trip);
    LS_RUN(test_points);
    LS_DONE("supervision");
}
