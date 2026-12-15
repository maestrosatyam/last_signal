/* LAST SIGNAL — SIMULATED train + track model (hardware-in-the-loop test bench).
 *
 * THIS IS A SIMULATION. Nothing here is a real train, track or signal.
 * Every output derived from it must be labelled "SIMULATED TRACK / TEST BENCH".
 *
 * Portable C11, no OS calls: compiled into the QNX `plant` process and into
 * the HOST-ONLY `host/devsim` harness, and unit-tested on the host
 * (target/plant/test_plant_model.c).
 *
 * Units: mm, mm/s and ms at the interface; SI doubles internally.
 * Deterministic: same seed + same input timeline => same trajectory
 * (on the same CPU architecture / libm). */
#ifndef LS_PLANT_MODEL_H
#define LS_PLANT_MODEL_H

#include <stdint.h>
#include "../common/ls_proto.h"

#define LSP_MAX_SIGNALS  8
#define LSP_MAX_SEGS     8
#define LSP_MAX_SCRIPT  16
#define LSP_LABEL "SIMULATED TRACK / TEST BENCH"

enum { LSP_ASPECT_DANGER = 0, LSP_ASPECT_CAUTION = 1, LSP_ASPECT_CLEAR = 2 };

typedef struct { uint32_t id; uint64_t pos_mm; } lsp_signal_t;
typedef struct { uint64_t start_mm, end_mm; int32_t v_max_mm_s; } lsp_speed_seg_t;
typedef struct { uint64_t start_mm, end_mm; int32_t permille; } lsp_grad_seg_t; /* + = uphill */

typedef struct {
    uint64_t length_mm;                 /* buffer stop / end of track */
    int32_t  line_speed_mm_s;
    uint32_t n_signals;  lsp_signal_t   signals[LSP_MAX_SIGNALS];
    uint32_t n_speed;    lsp_speed_seg_t speed[LSP_MAX_SEGS];   /* restrictions below line speed */
    uint32_t n_grad;     lsp_grad_seg_t  grad[LSP_MAX_SEGS];
} lsp_track_t;

/* Scenario script: signal `signal_idx` (index into track.signals) shows
 * `aspect` from sim time `t_ms` onward. Entries must be sorted by t_ms. */
typedef struct { uint32_t t_ms; uint8_t signal_idx; uint8_t aspect; } lsp_script_t;

typedef struct {
    const char *name;
    uint64_t start_pos_mm;
    int32_t  start_speed_mm_s;
    int8_t   start_notch;
    uint32_t n_script;  lsp_script_t script[LSP_MAX_SCRIPT];
} lsp_scenario_t;

/* Train data (SIMULATED rolling stock; numbers are plausible, not a real fleet). */
typedef struct {
    double mass_kg;              /* static mass */
    double rot_factor;           /* rotating-mass allowance (effective mass multiplier) */
    double f_trac_max_n;         /* tractive effort at notch 4, low speed */
    double p_trac_max_w;         /* power at notch 4 */
    double davis_a, davis_b, davis_c; /* R = a + b v + c v^2 (N, v in m/s) */
    double a_service_max;        /* m/s^2, full service brake */
    double a_emergency;          /* m/s^2, nominal emergency brake */
    double t_service_build_s;    /* 0 -> full service */
    double t_emergency_build_s;  /* 0 -> full emergency (brake build-up time) */
    double t_release_s;          /* full -> 0 */
    double t_traction_ramp_s;    /* 0 -> full traction */
    double t_traction_cut_s;     /* full -> 0 on traction cut */
    double eb_variation;         /* +- fraction of a_emergency drawn from the seed */
} lsp_train_t;

typedef struct {
    /* inputs */
    int8_t   drv_notch;          /* 0..4 */
    uint8_t  drv_service;        /* 0..3 */
    uint8_t  act_level;          /* EFFECTIVE actuator level (brake command or actuator latch) */
    uint8_t  act_traction_cut;
    /* actuator contract (ls_proto.h "Actuator contract") */
    uint8_t  brk_level, brk_cut;  /* last command received from /dev/brake */
    uint8_t  act_latch;           /* LSP_ACT_LATCH_* : actuator-side EB latch */
    uint8_t  act_seen;            /* a brake pulse has arrived: dead-man armed */
    uint64_t act_last_ms;         /* t_ms of the last brake pulse */
    uint32_t deadman_ms;          /* 0 = dead-man disabled (host models); plant.c sets it */

    /* state (truth) */
    uint64_t t_ms;               /* sim time since scenario start */
    double   pos_m, v_mps, acc_mps2;
    double   trac_force_n;       /* current (ramped) tractive effort */
    double   brake_decel;        /* current (ramped) brake deceleration m/s^2 */
    double   a_eb_actual;        /* this run's emergency decel (seeded) */
    uint64_t ticks_emitted;
    uint64_t energy_j;           /* traction energy at the wheel, J */
    uint8_t  aspect[LSP_MAX_SIGNALS];
    int32_t  spad_idx;           /* signal passed at danger, -1 none */
    uint32_t next_signal;        /* first signal not yet passed */
    uint32_t script_pos;
    uint64_t eoa_mm;             /* current end of authority from lineside */
    uint32_t ma_seq;             /* increments on every MA change */
    uint32_t ma_seq_polled;
    uint32_t ma_signal_id;       /* signal that caused the latest change */
    uint8_t  ma_aspect;

    const lsp_track_t    *trk;
    const lsp_scenario_t *sc;
    lsp_train_t train;
    uint64_t rng;
} lsp_t;

extern const lsp_track_t    LSP_TRACK_DEFAULT;
extern const lsp_scenario_t LSP_SCENARIOS[];
extern const unsigned       LSP_N_SCENARIOS;
const lsp_scenario_t *lsp_scenario_by_name(const char *name);
void lsp_train_default(lsp_train_t *t);

void lsp_init(lsp_t *p, const lsp_track_t *trk, const lsp_scenario_t *sc,
              const lsp_train_t *train /* NULL = default */, uint64_t seed);

/* Advance exactly 1 ms (LS_PLANT_STEP_NS). Returns the number of 0.25 m
 * axle ticks crossed during this step (each must become one LS_PULSE_TICK). */
unsigned lsp_step(lsp_t *p);

/* LS_PULSE_ACTUATE value = level | (traction_cut << 8) [| LS_ACT_FROM_WD].
 * From vitalwd (LS_ACT_FROM_WD): latch EMERGENCY. From brake: record the
 * command, refresh the dead-man, and release an actuator latch only at
 * standstill. With deadman_ms > 0, no brake pulse for deadman_ms after the
 * first one latches EMERGENCY (checked in lsp_step). */
enum { LSP_ACT_LATCH_NONE = 0, LSP_ACT_LATCH_WD = 1, LSP_ACT_LATCH_DEADMAN = 2 };
void lsp_apply_actuate(lsp_t *p, uint32_t pulse_value);
void lsp_apply_driver(lsp_t *p, const ls_driver_input_t *in);

/* Returns 1 and fills *out when the movement authority changed since the
 * previous call (lineside "radio" message to the enforcer). */
int  lsp_poll_ma(lsp_t *p, ls_ma_update_t *out);

/* Ground-truth helpers */
uint64_t lsp_pos_mm(const lsp_t *p);
int32_t  lsp_speed_mm_s(const lsp_t *p);
int32_t  lsp_gradient_permille(const lsp_track_t *t, double pos_m);
int32_t  lsp_static_limit_mm_s(const lsp_track_t *t, double pos_m);
/* Aspect shown by signal i (clear in rear of danger is shown as caution). */
uint8_t  lsp_shown_aspect(const lsp_t *p, uint32_t i);
/* Fill an LS_TR_TRUTH trace record (layout documented in docs/STREAM.md). */
void     lsp_truth_record(const lsp_t *p, uint32_t seq, uint64_t t_ns, ls_trace_t *r);

/* Fast open-loop rollout used by the DAS trainer/tests: run from the current
 * state with a fixed driver notch policy for `ms` milliseconds, no actuation. */
void lsp_copy(lsp_t *dst, const lsp_t *src);

#endif
