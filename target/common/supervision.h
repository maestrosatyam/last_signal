/* LAST SIGNAL — ETCS-inspired speed and distance supervision (simplified).
 * Portable C11, integer arithmetic only, no allocation, bounded loops.
 *
 * UNITS: positions and distances in millimetres (mm), speeds in mm/s,
 * accelerations in mm/s^2, times in milliseconds (ms). Positions are track
 * coordinates of the train FRONT (odometer position + track start offset).
 *
 * MODEL (SPEC §3). For each braking target (location L, target speed Vt) and
 * current estimated speed v, the trigger distances before L are:
 *
 *   t1     = T_detect + T_traction           (detection + traction cut-off)
 *   v_bec  = v + A_acc * t1                  (worst-case acceleration meanwhile)
 *   D_EBI  = v*t1 + A_acc*t1^2/2             (travel during t1)
 *          + v_bec * T_be                    (EB build-up, constant speed)
 *          + (v_bec^2 - Ve^2) / (2 * A_eb)   (EBD: constant A_eb down to Ve)
 *            where Ve = 0 for the SvL and Vt + dV_ebi for a speed restriction
 *   D_SBI  = D_EBI + v * T_bs                (service-brake margin)
 *   D_W    = D_SBI + v * T_warning  (2 s)
 *   D_P    = D_W   + v * T_driver   (2 s)
 *   D_I    = D_P   + v * T_ind      (5 s)
 *
 * Every D_x(v) is non-decreasing in v, so the supervised speed at distance d
 * is V_x(d) = max{ v : D_x(v) <= d }, found by a fixed 18-step binary search
 * (bounded cost). For speed-restriction targets V_x is floored at Vt + dV_x
 * (dV_ebi, dV_sbi, dV_warning, 0, 0); the ceiling (MRSP at the front) gives
 * V_P = Vmrsp, V_W = Vmrsp + dV_warning, V_SBI = Vmrsp + dV_sbi,
 * V_EBI = Vmrsp + dV_ebi. The supervised value is the minimum over the
 * ceiling and all targets, hence V_EBI >= V_SBI >= V_W >= V_P >= 0 always.
 *
 * T_detect is our addition: the time between the train crossing a trigger
 * point and the supervision noticing (cycle period + odometry age budget).
 * The guarantee "EB at EBI stops before the SvL" only holds while cycle
 * lateness + odometry staleness stay inside T_detect — which is exactly the
 * property LAST SIGNAL measures under interference.
 *
 * OMITTED vs UNISIG SUBSET-026 (stated in README and film):
 *   - gradient-compensated deceleration models and the A_brake_emergency /
 *     A_brake_service speed-dependent step functions (we use one constant A_eb)
 *   - the integrated correction factors Kv / Kr / Kt and brake-position data
 *   - service brake deceleration (SBD) curves to the EoA; SBI/W/P/I here are
 *     time shifts of the EBI curve to the SvL only
 *   - release speed calculation (the train must stop before V_P reaches 0)
 *   - speed-dependent dV_ebi / dV_sbi / dV_warning (we use fixed minima)
 *   - train length for restriction release (front-end only), and
 *     direction / rollaway / reverse movement protection
 *   - odometry confidence interval (max safe / min safe front end); we use
 *     the estimated front end and report position error instead
 *   - balise linking, level transitions, mode set beyond the eight below,
 *     guidance curve, traction model during brake build-up beyond A_acc
 *   - ETCS mode names: our "modes" are supervision statuses
 *     (FS/IND/OVS/WRN/INT_SB/INT_EB/TRIP/STANDSTILL), not SUBSET-026 modes
 */
#ifndef LS_SUPERVISION_H
#define LS_SUPERVISION_H

#include <stdint.h>

#include "ls_proto.h"

typedef struct {
    int32_t a_eb_mm_s2;        /* guaranteed emergency deceleration (> 0) */
    int32_t a_acc_mm_s2;       /* worst-case acceleration before traction is cut (>= 0) */
    int32_t t_detect_ms;       /* supervision detection budget (cycle + odo age) */
    int32_t t_traction_ms;     /* traction cut-off time */
    int32_t t_be_ms;           /* emergency brake build-up (equivalent) time */
    int32_t t_bs_ms;           /* service brake margin: SBI = EBI shifted by v*T_bs */
    int32_t t_warning_ms;      /* W  = SBI shifted by v*T_warning (SPEC: 2 s) */
    int32_t t_driver_ms;       /* P  = W shifted by v*T_driver (SPEC: 2 s) */
    int32_t t_ind_ms;          /* I  = P shifted by v*T_ind (SPEC: 5 s) */
    int32_t dv_warning_mm_s;   /* ceiling margins (ETCS minima 4 / 5.5 / 7.5 km/h) */
    int32_t dv_sbi_mm_s;
    int32_t dv_ebi_mm_s;
    int32_t v_max_mm_s;        /* train maximum speed (part of the ceiling) */
    int32_t v_standstill_mm_s; /* speed <= this is standstill */
} ls_train_t;

/* Defaults for the demo train (documented in track.txt as well). */
void ls_train_defaults(ls_train_t *t);
/* Returns 0 if the train data is physically meaningful. */
int  ls_train_valid(const ls_train_t *t);

#define LS_SUP_MAX_RESTR 64

typedef struct {
    uint64_t start_mm, end_mm;   /* [start, end) in track coordinates */
    int32_t  v_mm_s;
} ls_restr_t;

/* What the onboard unit knows: movement authority + static speed profile. */
typedef struct {
    uint64_t eoa_mm;             /* End of Authority */
    uint64_t svl_mm;             /* Supervised Location = EoA + overlap */
    int32_t  line_speed_mm_s;    /* applies where no restriction covers */
    uint32_t n_restr;
    ls_restr_t restr[LS_SUP_MAX_RESTR];
} ls_profile_t;

typedef struct {
    int32_t v_ebi_mm_s, v_sbi_mm_s, v_w_mm_s, v_p_mm_s, v_i_mm_s;
    int32_t v_ceiling_mm_s;      /* MRSP at the front */
    int64_t target_dist_mm;      /* to the most restrictive target (EoA for the stop target) */
    int32_t target_speed_mm_s;
    int64_t svl_dist_mm;         /* SvL - front (may be negative) */
} ls_curves_t;

/* Trigger distance for curve kind at speed v towards a target whose EBD ends
 * at ve_mm_s (0 for the SvL). Exposed for tests. */
enum { LS_CURVE_EBI = 0, LS_CURVE_SBI, LS_CURVE_W, LS_CURVE_P, LS_CURVE_I, LS_CURVE_N };
int64_t ls_sup_trigger_dist(const ls_train_t *t, int kind, int32_t v_mm_s, int32_t ve_mm_s);
/* Largest v with trigger_dist(kind, v) <= d (0 if none). */
int32_t ls_sup_speed_at(const ls_train_t *t, int kind, int64_t d_mm, int32_t ve_mm_s);

/* Compute all supervised speeds at the given front position. */
void ls_sup_curves(const ls_train_t *t, const ls_profile_t *p, uint64_t front_mm,
                   ls_curves_t *out);

/* Braking points (track coordinates, mm) at the current speed v: for each
 * curve kind, min over the SvL target and every restriction target ahead
 * with v > its speed, of (target location - trigger_dist(kind, v, Ve)).
 * Bounded: one evaluation per target and kind. */
typedef struct { int64_t point_mm[LS_CURVE_N]; } ls_points_t;
void ls_sup_points(const ls_train_t *t, const ls_profile_t *p, uint64_t front_mm,
                   int32_t v_mm_s, ls_points_t *out);

/* ---- Supervision status machine -------------------------------------------- */
typedef struct {
    uint8_t mode;          /* ls_mode_t */
    uint8_t eb_latched;    /* 1 = emergency brake latched until standstill + ack */
    uint8_t eb_reason;     /* ls_reason_t that latched the EB */
    uint8_t sb_active;     /* service brake intervention active */
} ls_sup_state_t;

typedef struct {
    uint64_t front_mm;     /* estimated front position */
    int32_t  v_mm_s;       /* estimated speed */
    uint8_t  ack;          /* driver acknowledge received this cycle */
    uint8_t  odo_ok;       /* odometry read succeeded and is plausible */
} ls_sup_in_t;

typedef struct {
    uint8_t brake_level;   /* ls_brake_level_t */
    uint8_t traction_cut;
    uint8_t reason;        /* ls_reason_t */
    uint8_t released;      /* 1 = EB latch released this cycle (send release=1) */
} ls_sup_out_t;

void ls_sup_init(ls_sup_state_t *s);
/* One supervision step. Pure: depends only on its arguments.
 * Order: (1) EB release if latched, standstill, odo ok and ack;
 *        (2) latch triggers: odo fault, front > EoA (TRIP), v > V_EBI;
 *        (3) SB: set when v > V_SBI, revoked when v <= V_P;
 *        (4) status: TRIP / INT_EB / INT_SB / WRN / OVS / STANDSTILL / IND / FS. */
void ls_sup_step(ls_sup_state_t *s, const ls_train_t *t, const ls_profile_t *p,
                 const ls_curves_t *c, const ls_sup_in_t *in, ls_sup_out_t *out);

const char *ls_mode_name(uint8_t mode);

#endif /* LS_SUPERVISION_H */
