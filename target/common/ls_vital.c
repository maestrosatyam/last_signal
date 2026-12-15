/* LAST SIGNAL — shared per-cycle vital core. See ls_vital.h. */
#include "ls_vital.h"

#include <errno.h>
#include <string.h>

void ls_vital_init(ls_vital_t *v, const ls_track_t *t, uint64_t boot_nonce,
                   uint64_t t0_mono_ns, uint64_t period_ns)
{
    memset(v, 0, sizeof *v);
    v->track = *t;
    v->boot_nonce = boot_nonce;
    v->t0_mono_ns = t0_mono_ns;
    v->period_ns = period_ns ? period_ns : LS_CYCLE_NS;
    v->k_last = -1;
    v->front_mm = t->start_mm;
    ls_ma_init(&v->ma, &v->track, v->front_mm);
    ls_track_profile(&v->track, &v->ma, &v->prof);
    ls_sup_init(&v->sup);
    ls_late_init(&v->late);
    v->cmd_pending = 1;     /* announce our state at once; discovers a stale EB latch */
}

int ls_vital_schedule(ls_vital_t *v, uint64_t m_now, int64_t *lateness_ns, uint32_t *skipped)
{
    /* POSIX timers never expire early, so m_now >= the slot it belongs to. */
    const int64_t k = m_now <= v->t0_mono_ns ? 0
                    : (int64_t)((m_now - v->t0_mono_ns) / v->period_ns);
    const int64_t due = v->k_last + 1;
    if (k < due) return -1;
    *lateness_ns = (int64_t)m_now - (int64_t)(v->t0_mono_ns + (uint64_t)due * v->period_ns);
    *skipped = (uint32_t)(k - due);
    v->missed += (uint32_t)(k - due);
    v->k_last = k;
    return 0;
}

void ls_vital_step(ls_vital_t *v, const ls_vital_in_t *in, ls_vital_out_t *out,
                   ls_status_t *st)
{
    memset(out, 0, sizeof *out);
    const ls_train_t *tr = &v->track.train;
    v->cycle++;
    ls_late_add_ns(&v->late, in->lateness_ns);

    /* Odometry plausibility: a failed read or an impossible speed is a fault. */
    const int odo_ok = in->odo_ok && in->odo.speed_mm_s >= 0 &&
                       (int64_t)in->odo.speed_mm_s <= 2 * (int64_t)tr->v_max_mm_s;
    const int32_t vel = odo_ok ? in->odo.speed_mm_s : 0;
    if (odo_ok) v->front_mm = v->track.start_mm + in->odo.pos_mm;

    out->ma_rc = 1;
    if (in->ma) {
        if (ls_ma_apply(&v->ma, &v->track, in->ma, v->front_mm) == 0) {
            ls_track_profile(&v->track, &v->ma, &v->prof);
            out->ma_rc = 0;
        } else {
            out->ma_rc = -1;
        }
    }

    ls_curves_t c;
    ls_sup_curves(tr, &v->prof, v->front_mm, &c);
    const ls_sup_in_t si = { v->front_mm, vel, in->ack, (uint8_t)odo_ok };
    ls_sup_out_t so;
    out->old_mode = v->sup.mode;
    const uint8_t reason_before = v->sup.eb_reason;
    ls_sup_step(&v->sup, tr, &v->prof, &c, &si, &so);
    out->mode = v->sup.mode;
    out->ack_used = so.released;
    if (so.released) v->released_reason = reason_before;

    ls_brake_cmd_t cmd;
    memset(&cmd, 0, sizeof cmd);
    cmd.level = so.brake_level;
    cmd.traction_cut = so.traction_cut;
    cmd.reason = so.reason;
    cmd.release = so.released;
    cmd.cycle = (uint32_t)v->cycle;
    out->send_brake = 1;                     /* every cycle (review m3) */
    out->cmd = cmd;

    const uint64_t t_tick = in->odo.t_last_tick_ns;
    const int have_tick = odo_ok && t_tick != 0;
    const uint64_t odo_age = (have_tick && in->t_start_ns > t_tick) ? in->t_start_ns - t_tick : 0;

    memset(st, 0, sizeof *st);
    st->version = LS_PROTO_VERSION;
    st->boot_nonce = v->boot_nonce;
    st->cycle = v->cycle;
    st->t_cycle_ns = in->t_start_ns;
    st->mode = v->sup.mode;
    st->brake_level = so.brake_level;
    st->reason = so.reason;
    st->traction_cut = so.traction_cut;
    st->speed_mm_s = vel;
    st->pos_mm = v->front_mm;
    st->eoa_mm = v->prof.eoa_mm;
    st->svl_mm = v->prof.svl_mm;
    st->v_permitted_mm_s = c.v_p_mm_s;
    st->v_warning_mm_s = c.v_w_mm_s;
    st->v_sbi_mm_s = c.v_sbi_mm_s;
    st->v_ebi_mm_s = c.v_ebi_mm_s;
    st->target_dist_mm = c.target_dist_mm;
    st->target_speed_mm_s = c.target_speed_mm_s;
    st->missed_cycles = v->missed;
    st->tick_gaps = in->odo.tick_gaps;
    st->lateness_p99_us = ls_late_p99_us(&v->late);
    st->lateness_max_us = ls_late_max_us(&v->late);
    st->odo_age_ns = odo_age;
    ls_points_t pts;
    ls_sup_points(tr, &v->prof, v->front_mm, vel, &pts);
    st->ebi_point_mm = pts.point_mm[LS_CURVE_EBI];
    st->sbi_point_mm = pts.point_mm[LS_CURVE_SBI];
    st->w_point_mm   = pts.point_mm[LS_CURVE_W];
    st->p_point_mm   = pts.point_mm[LS_CURVE_P];
    st->i_point_mm   = pts.point_mm[LS_CURVE_I];

    ls_trace_t *t = &out->trace;
    t->kind = LS_TR_CYCLE;
    t->src = 0;                              /* caller sets LS_SRC_ENFORCER / LS_SRC_SEQLOOP */
    t->seq = (uint32_t)v->cycle;
    t->t_ns = in->t_start_ns;
    t->a[0] = in->lateness_ns;
    t->a[1] = (int64_t)v->front_mm;
    t->a[2] = 0;
    t->b[0] = vel;
    t->b[1] = v->sup.mode;
    t->b[2] = so.brake_level | (so.reason << 8) | (so.traction_cut << 16);
    t->b[3] = !have_tick ? -1 : (odo_age / 1000u > INT32_MAX ? INT32_MAX : (int32_t)(odo_age / 1000u));
    t->rsvd = v->missed;
}

static void relatch(ls_vital_t *v, uint8_t reason)
{
    v->sup.eb_latched = 1;
    v->sup.eb_reason = reason;
    v->sup.sb_active = 0;
    v->sup.mode = reason == LS_REASON_EOA_PASSED ? LS_MODE_TRIP : LS_MODE_INT_EB;
    v->last_cmd.level = LS_BRAKE_EMERGENCY;
    v->last_cmd.traction_cut = 1;
    v->last_cmd.release = 0;
}

void ls_vital_brake_result(ls_vital_t *v, const ls_brake_cmd_t *cmd, int rc,
                           const ls_brake_state_t *bs)
{
    if (rc == 0) {
        v->last_cmd = *cmd;
        v->last_cmd.release = 0;
        v->cmd_pending = 0;
        v->brake_fail_cycles = 0;
    } else if (rc == EAGAIN && cmd->release) {
        /* Release refused at the brake: the latch is still on. Keep the true
         * reason instead of later mislabelling it as a foreign latch. */
        relatch(v, v->released_reason ? v->released_reason : LS_REASON_FOREIGN_LATCH);
        v->cmd_pending = 0;
        v->brake_fail_cycles = 0;
        v->brake_rejects++;
    } else if (rc == EBUSY) {
        if (!v->sup.eb_latched) {
            uint8_t r = LS_REASON_FOREIGN_LATCH;
            if (bs && bs->latched && bs->reason != LS_REASON_NONE && bs->reason <= LS_REASON_MAX)
                r = bs->reason;
            relatch(v, r);
        }
        v->cmd_pending = 0;
        v->brake_fail_cycles = 0;
        v->brake_rejects++;
    } else {
        v->cmd_pending = 1;
        v->brake_fail_cycles++;
        v->brake_rejects++;
    }
}
