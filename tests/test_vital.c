/* Host unit tests: shared vital core (ls_vital.c) closed-loop with the real
 * odometry estimator and brake arbitration, against a crude worst-case plant
 * model written here (HOST TEST ONLY — not the platform engineer's plant). */
#include <errno.h>
#include <string.h>

#include "brake_logic.h"
#include "ls_test.h"
#include "ls_vital.h"
#include "odo_est.h"
#include "track.h"

#define MS 1000000ull

static ls_track_t TRACK;

static void load_track(void)
{
    int line = 0;
    int rc = ls_track_load(LS_EXAMPLE_TRACK, &TRACK, &line);
    CHECK_EQ(rc, LS_TRK_OK);
}

static void test_schedule(void)
{
    ls_vital_t v;
    ls_vital_init(&v, &TRACK, 1, 1000 * MS, 50 * MS);
    int64_t late; uint32_t skip;
    CHECK_EQ(ls_vital_schedule(&v, 1000 * MS + 200000, &late, &skip), 0);   /* slot 0 */
    CHECK_EQ(late, 200000);
    CHECK_EQ(skip, 0);
    CHECK_EQ(ls_vital_schedule(&v, 1050 * MS + 10, &late, &skip), 0);       /* slot 1 */
    CHECK_EQ(late, 10);
    /* stall: next pulse handled 130 ms late (slot 4 time), slots 3 and 4 owed */
    CHECK_EQ(ls_vital_schedule(&v, 1230 * MS, &late, &skip), 0);
    CHECK_EQ(late, 130 * MS);                                                /* vs slot 2 */
    CHECK_EQ(skip, 2);
    /* queued pulses for slots 3 and 4 arrive right after: not run twice */
    CHECK_EQ(ls_vital_schedule(&v, 1230 * MS + 5000, &late, &skip), -1);
    CHECK_EQ(ls_vital_schedule(&v, 1231 * MS, &late, &skip), -1);
    CHECK_EQ(ls_vital_schedule(&v, 1250 * MS + 7, &late, &skip), 0);         /* slot 5 */
    CHECK_EQ(late, 7);
    CHECK_EQ(v.missed, 2);
}

typedef struct {
    double x_mm, v_mm_s;
    uint32_t seq;
    double next_tick_mm;
    int power;                        /* driver holds full power */
    int sb_works;                     /* 0 = service brake fails (worst case) */
    int64_t t_cut_ms, t_eb_ms, t_sb_ms;  /* command times, -1 = none */
} plant_t;

/* Worst-case plant matching the supervision model: traction persists
 * T_traction after the cut; EB force starts T_traction + T_be after the EB
 * command; SB gives 0.5 m/s^2 one second after the cut. */
static double plant_accel(const plant_t *p, int64_t t_ms, const ls_train_t *tr)
{
    if (p->t_eb_ms >= 0 && t_ms >= p->t_eb_ms + tr->t_traction_ms + tr->t_be_ms)
        return -(double)tr->a_eb_mm_s2;
    const int traction = p->power && (p->t_cut_ms < 0 || t_ms < p->t_cut_ms + tr->t_traction_ms);
    double a = traction ? (double)tr->a_acc_mm_s2 : 0.0;
    if (p->sb_works && p->t_sb_ms >= 0 && t_ms >= p->t_sb_ms + 1000) a -= 500.0;
    if (p->v_mm_s >= tr->v_max_mm_s && a > 0) a = 0;   /* traction limit at line speed */
    return a;
}

typedef struct {
    double stop_x_mm;
    int eb_seen, sb_seen, final_mode, released, first_eb_reason;
    uint32_t ticks_emitted;
    uint64_t ticks_counted;
} run_result_t;

static int g_brake_start_latched;   /* 1 = real start-up latch (brake default) */

static run_result_t run(ls_vital_t *v, plant_t *p, int64_t max_ms, int ack_at_standstill,
                        const ls_ma_update_t *ma_at_1s)
{
    const ls_train_t *tr = &TRACK.train;
    ls_odo_est_t odo; ls_odo_init(&odo);
    ls_brake_state_t br;
    if (g_brake_start_latched) { ls_brake_init(&br); p->t_eb_ms = 0; p->t_cut_ms = 0; }
    else ls_brake_init_released(&br);
    run_result_t r; memset(&r, 0, sizeof r);
    uint64_t standstill_since = 0;
    for (int64_t t = 0; t < max_ms; t++) {
        const uint64_t now = 1000 * MS + (uint64_t)t * MS;
        /* physics 1 ms */
        double a = plant_accel(p, t, tr);
        double vn = p->v_mm_s + a * 0.001;
        if (vn < 0) vn = 0;
        p->x_mm += (p->v_mm_s + vn) * 0.0005;
        p->v_mm_s = vn;
        while (p->x_mm >= p->next_tick_mm) {
            ls_odo_on_tick(&odo, p->seq++, now);
            p->next_tick_mm += LS_TICK_MM;
        }
        if (t % 50 != 0) continue;
        /* supervision cycle */
        int64_t late; uint32_t skip;
        if (ls_vital_schedule(v, now, &late, &skip) != 0) continue;
        ls_vital_in_t in; memset(&in, 0, sizeof in);
        ls_odo_fill(&odo, now, &in.odo);
        in.odo_ok = 1;
        in.t_start_ns = now;
        in.lateness_ns = late;
        if (in.odo.speed_mm_s == 0 && p->v_mm_s == 0) {
            if (!standstill_since) standstill_since = now;
        } else {
            standstill_since = 0;
        }
        in.ack = ack_at_standstill && standstill_since && now - standstill_since > 3000 * MS;
        if (ma_at_1s && t == 1000) in.ma = ma_at_1s;
        ls_vital_out_t out; ls_status_t st;
        ls_vital_step(v, &in, &out, &st);
        if (out.send_brake) {
            int changed;
            /* brake's standstill = its own odometry snapshot, as on target */
            const int rc = ls_brake_apply(&br, &out.cmd, ls_odo_snap_standstill(&in.odo, now), now, &changed);
            ls_vital_brake_result(v, &out.cmd, rc, rc == EBUSY ? &br : NULL);
            if (changed) {
                if (br.level == LS_BRAKE_EMERGENCY && p->t_eb_ms < 0) p->t_eb_ms = t;
                if (br.level == LS_BRAKE_SERVICE && p->t_sb_ms < 0) p->t_sb_ms = t;
                if (br.traction_cut && p->t_cut_ms < 0) p->t_cut_ms = t;
                if (br.level == LS_BRAKE_NONE) {
                    p->t_eb_ms = p->t_sb_ms = p->t_cut_ms = -1;
                    r.released++;
                    p->power = 0;           /* driver stops after the intervention */
                }
            }
        }
        if ((st.mode == LS_MODE_INT_EB || st.mode == LS_MODE_TRIP) && !r.eb_seen) {
            r.eb_seen = 1;
            r.first_eb_reason = st.reason;
        }
        if (st.mode == LS_MODE_INT_SB) r.sb_seen = 1;
        r.final_mode = st.mode;
        if (r.released) break;
    }
    r.stop_x_mm = p->x_mm;
    r.ticks_emitted = p->seq;
    r.ticks_counted = odo.ticks_rx;
    return r;
}

static void plant_init(plant_t *p, double v0)
{
    memset(p, 0, sizeof *p);
    p->v_mm_s = v0;
    p->next_tick_mm = LS_TICK_MM;
    p->power = 1;
    p->sb_works = 1;
    p->t_cut_ms = p->t_eb_ms = p->t_sb_ms = -1;
}

/* Driver keeps full power towards the red signal at 1.8 km; service brake
 * deliberately ineffective (worst case): the EB must stop the train before
 * the SvL, then standstill + acknowledge releases it. */
static void test_red_signal_eb_stop_and_release(void)
{
    const double v0s[] = { 8000, 20000, 30000, 40000, 44000 };
    for (size_t i = 0; i < sizeof v0s / sizeof v0s[0]; i++) {
        ls_vital_t v;
        ls_vital_init(&v, &TRACK, 1, 1000 * MS, 50 * MS);
        plant_t p; plant_init(&p, v0s[i]);
        p.sb_works = 0;                   /* failed service brake: EB path exercised */
        const run_result_t r = run(&v, &p, 400000, 1, NULL);
        CHECK(r.eb_seen);
        const double svl = 1800000.0 + 50000.0;
        CHECK(r.eb_seen || r.sb_seen);
        CHECK(r.stop_x_mm <= svl);
        CHECK(r.released >= 1);
        CHECK_EQ(r.final_mode, LS_MODE_STANDSTILL);
        CHECK_EQ(r.ticks_counted, r.ticks_emitted);
        if (r.stop_x_mm > svl)
            fprintf(stderr, "  v0=%.0f stopped at %.0f mm > SvL\n", v0s[i], r.stop_x_mm);
    }
}

static void test_ma_clears_signal(void)
{
    ls_vital_t v;
    ls_vital_init(&v, &TRACK, 1, 1000 * MS, 50 * MS);
    CHECK_EQ(v.prof.eoa_mm, 1800000);
    plant_t p; plant_init(&p, 15000);
    p.power = 0;                                     /* coasting at 54 km/h */
    ls_ma_update_t u = { 1, 2, {0, 0, 0}, 0 };      /* signal 1 clears at t = 1 s */
    run(&v, &p, 150000, 0, &u);                      /* 150 s: 2.25 km */
    CHECK_EQ(v.prof.eoa_mm, 6000000);                /* signal 2 clear: buffer stop */
    CHECK(p.x_mm > 1800000.0);                       /* passed the (now clear) signal */
    CHECK(v.sup.mode != LS_MODE_TRIP && v.sup.mode != LS_MODE_INT_EB);
}

/* Start of mission: brake starts latched (reason STARTUP). The enforcer
 * adopts it with the brake's own reason; standstill + acknowledge releases. */
static void test_startup_latch(void)
{
    ls_vital_t v;
    ls_vital_init(&v, &TRACK, 1, 1000 * MS, 50 * MS);
    plant_t p; plant_init(&p, 0);
    p.power = 0;                                     /* driver waits for the release */
    g_brake_start_latched = 1;
    const run_result_t r = run(&v, &p, 20000, 1, NULL);
    g_brake_start_latched = 0;
    CHECK(r.eb_seen);
    CHECK_EQ(r.first_eb_reason, LS_REASON_STARTUP);
    CHECK_EQ(r.released, 1);
    CHECK_EQ(r.final_mode, LS_MODE_STANDSTILL);
    CHECK(p.x_mm == 0.0);                            /* never moved while latched */
}

static void test_brake_result_paths(void)
{
    ls_vital_t v;
    ls_vital_init(&v, &TRACK, 1, 1000 * MS, 50 * MS);
    ls_vital_in_t in; memset(&in, 0, sizeof in);
    in.odo_ok = 1; in.odo.speed_mm_s = 10000; in.t_start_ns = 1;
    ls_vital_out_t out; ls_status_t st;
    ls_vital_step(&v, &in, &out, &st);
    CHECK_EQ(out.send_brake, 1);
    CHECK_EQ(out.cmd.level, LS_BRAKE_NONE);
    /* EBUSY without brake state: neutral FOREIGN_LATCH, never a false WATCHDOG */
    ls_vital_brake_result(&v, &out.cmd, EBUSY, NULL);
    CHECK_EQ(v.sup.eb_latched, 1);
    ls_vital_step(&v, &in, &out, &st);
    CHECK_EQ(st.mode, LS_MODE_INT_EB);
    CHECK_EQ(st.brake_level, LS_BRAKE_EMERGENCY);
    CHECK_EQ(st.reason, LS_REASON_FOREIGN_LATCH);
    CHECK_EQ(out.send_brake, 1);                     /* sent every cycle (review m3) */
    CHECK_EQ(out.cmd.level, LS_BRAKE_EMERGENCY);
    ls_vital_brake_result(&v, &out.cmd, 0, NULL);
    /* standstill + ack: release requested */
    in.odo.speed_mm_s = 0; in.ack = 1;
    ls_vital_step(&v, &in, &out, &st);
    CHECK_EQ(out.cmd.release, 1);
    CHECK_EQ(out.cmd.level, LS_BRAKE_NONE);
    CHECK_EQ(st.mode, LS_MODE_STANDSTILL);
    /* brake refuses (its own odometry says not standstill): re-latched with the
     * reason it had, not relabelled */
    ls_vital_brake_result(&v, &out.cmd, EAGAIN, NULL);
    CHECK_EQ(v.sup.eb_latched, 1);
    CHECK_EQ(v.sup.eb_reason, LS_REASON_FOREIGN_LATCH);
    in.ack = 0;
    ls_vital_step(&v, &in, &out, &st);
    CHECK_EQ(st.mode, LS_MODE_INT_EB);
    CHECK_EQ(out.cmd.level, LS_BRAKE_EMERGENCY);
    ls_vital_brake_result(&v, &out.cmd, 0, NULL);

    /* EBUSY with the brake's state: adopt its reason (vitalwd trip) */
    ls_vital_t w;
    ls_vital_init(&w, &TRACK, 1, 1000 * MS, 50 * MS);
    in.odo.speed_mm_s = 10000;
    ls_vital_step(&w, &in, &out, &st);
    ls_brake_state_t bs; ls_brake_init(&bs); bs.reason = LS_REASON_WATCHDOG;
    ls_vital_brake_result(&w, &out.cmd, EBUSY, &bs);
    ls_vital_step(&w, &in, &out, &st);
    CHECK_EQ(st.reason, LS_REASON_WATCHDOG);
}

/* Heartbeat is withheld after LS_VITAL_HB_FAIL_LIMIT consecutive failed
 * brake commands and restored by the first accepted one (review M4). */
static void test_heartbeat_withheld(void)
{
    ls_vital_t v;
    ls_vital_init(&v, &TRACK, 1, 1000 * MS, 50 * MS);
    ls_vital_in_t in; memset(&in, 0, sizeof in);
    in.odo_ok = 1; in.odo.speed_mm_s = 10000; in.t_start_ns = 1;
    ls_vital_out_t out; ls_status_t st;
    CHECK(ls_vital_heartbeat_ok(&v));
    ls_vital_step(&v, &in, &out, &st);
    ls_vital_brake_result(&v, &out.cmd, EBADF, NULL);
    CHECK(ls_vital_heartbeat_ok(&v));                /* one failure tolerated */
    ls_vital_step(&v, &in, &out, &st);
    CHECK_EQ(out.send_brake, 1);
    ls_vital_brake_result(&v, &out.cmd, ENOTCONN, NULL);
    CHECK(!ls_vital_heartbeat_ok(&v));               /* second consecutive: withhold */
    ls_vital_step(&v, &in, &out, &st);
    ls_vital_brake_result(&v, &out.cmd, 0, NULL);
    CHECK(ls_vital_heartbeat_ok(&v));
    /* EBUSY/EAGAIN are answers from a live brake: they never withhold */
    ls_vital_step(&v, &in, &out, &st);
    ls_vital_brake_result(&v, &out.cmd, EBUSY, NULL);
    ls_vital_step(&v, &in, &out, &st);
    ls_vital_brake_result(&v, &out.cmd, EBUSY, NULL);
    CHECK(ls_vital_heartbeat_ok(&v));
}

/* Brake standstill from the LS_SHM_ODO snapshot (review M2). */
static void test_odo_snapshot_standstill(void)
{
    static ls_odo_shm_t shm;
    memset(&shm, 0, sizeof shm);
    const uint64_t now = 5000 * MS;
    CHECK_EQ(ls_odo_shm_standstill(NULL, now), 0);           /* not mapped */
    CHECK_EQ(ls_odo_shm_standstill(&shm, now), 0);           /* never published */
    ls_odo_t o; memset(&o, 0, sizeof o);
    o.speed_mm_s = 0; o.t_reply_ns = now - 10 * MS;
    ls_odo_shm_publish(&shm, &o);
    CHECK_EQ(ls_odo_shm_standstill(&shm, now), 1);
    CHECK_EQ(ls_odo_shm_standstill(&shm, now + LS_ODO_SNAP_FRESH_NS), 0);   /* stale */
    shm.seqlock |= 1u;                                        /* torn: writer active */
    CHECK_EQ(ls_odo_shm_standstill(&shm, now), 0);
    shm.seqlock &= ~1u;
    o.speed_mm_s = 1; ls_odo_shm_publish(&shm, &o);
    CHECK_EQ(ls_odo_shm_standstill(&shm, now), 0);           /* moving */
    o.speed_mm_s = 0; ls_odo_shm_publish(&shm, &o);
    shm.version = 2;
    CHECK_EQ(ls_odo_shm_standstill(&shm, now), 0);           /* wrong version */
    o.t_reply_ns = now + MS;
    CHECK_EQ(ls_odo_snap_standstill(&o, now), 0);            /* from the future */
}

static void test_odo_fault(void)
{
    ls_vital_t v;
    ls_vital_init(&v, &TRACK, 1, 1000 * MS, 50 * MS);
    ls_vital_in_t in; memset(&in, 0, sizeof in);
    in.odo_ok = 1; in.odo.speed_mm_s = 3 * TRACK.train.v_max_mm_s;   /* implausible */
    ls_vital_out_t out; ls_status_t st;
    ls_vital_step(&v, &in, &out, &st);
    CHECK_EQ(st.mode, LS_MODE_INT_EB);
    CHECK_EQ(st.reason, LS_REASON_ODO_FAULT);
    CHECK_EQ(out.cmd.level, LS_BRAKE_EMERGENCY);
    CHECK_EQ(out.trace.b[3], -1);                    /* no tick yet */
}

static void test_status_points(void)
{
    ls_vital_t v;
    ls_vital_init(&v, &TRACK, 1, 1000 * MS, 50 * MS);
    ls_vital_in_t in; memset(&in, 0, sizeof in);
    in.odo_ok = 1; in.odo.speed_mm_s = 20000; in.odo.pos_mm = 100000; in.t_start_ns = 1;
    ls_vital_out_t out; ls_status_t st;
    ls_vital_step(&v, &in, &out, &st);
    CHECK(st.ebi_point_mm > (int64_t)st.pos_mm && st.ebi_point_mm < (int64_t)st.svl_mm);
    CHECK(st.i_point_mm <= st.p_point_mm && st.p_point_mm <= st.w_point_mm &&
          st.w_point_mm <= st.sbi_point_mm && st.sbi_point_mm <= st.ebi_point_mm);
}

int main(void)
{
    load_track();
    LS_RUN(test_schedule);
    LS_RUN(test_red_signal_eb_stop_and_release);
    LS_RUN(test_ma_clears_signal);
    LS_RUN(test_startup_latch);
    LS_RUN(test_brake_result_paths);
    LS_RUN(test_heartbeat_withheld);
    LS_RUN(test_odo_snapshot_standstill);
    LS_RUN(test_odo_fault);
    LS_RUN(test_status_points);
    LS_DONE("vital-core");
}
