/* LAST SIGNAL — SIMULATED train + track model. See plant_model.h.
 * THIS IS A SIMULATION (hardware-in-the-loop test bench), not a real train. */
#include "plant_model.h"

#include <math.h>
#include <string.h>

#define G_MPS2 9.81
#define DT_S   0.001

/* ---- SIMULATED track: ~6 km, 4 signals, one speed restriction ----------- *
 * Mirrors target/plant/track.json (test_plant_model.c checks they agree).   */
const lsp_track_t LSP_TRACK_DEFAULT = {
    .length_mm = 6000000,
    .line_speed_mm_s = 44444,                      /* 160 km/h */
    .n_signals = 4,
    .signals = { {1, 1500000}, {2, 3000000}, {3, 4300000}, {4, 5700000} },
    .n_speed = 1,
    .speed = { {4800000, 5300000, 22222} },        /* 80 km/h */
    .n_grad = 4,
    .grad = { {0, 1800000, 0}, {1800000, 3200000, 4},
              {3200000, 4600000, -6}, {4600000, 6000000, 0} },
};

/* Signal indices: 0=S1 1=S2 2=S3 3=S4. */
#ifndef APPROACH_START_MM
#define APPROACH_START_MM 1800000
#endif
#ifndef APPROACH_START_SPEED_MM_S
#define APPROACH_START_SPEED_MM_S 43000   /* 155 km/h; notch 2 takes it to ~160 km/h */
#endif
const lsp_scenario_t LSP_SCENARIOS[] = {
    { .name = "demo",       /* storyboard: red S3 1.8 km ahead at 120 km/h */
      .start_pos_mm = 2500000, .start_speed_mm_s = 33333, .start_notch = 2,
      .n_script = 5,
      .script = { {0, 0, LSP_ASPECT_CLEAR}, {0, 1, LSP_ASPECT_CLEAR},
                  {0, 2, LSP_ASPECT_DANGER}, {0, 3, LSP_ASPECT_DANGER},
                  {240000, 2, LSP_ASPECT_CLEAR} } },
    { .name = "depart",     /* standstill start, S3 clears after 150 s */
      .start_pos_mm = 0, .start_speed_mm_s = 0, .start_notch = 0,
      .n_script = 5,
      .script = { {0, 0, LSP_ASPECT_CLEAR}, {0, 1, LSP_ASPECT_CLEAR},
                  {0, 2, LSP_ASPECT_DANGER}, {0, 3, LSP_ASPECT_DANGER},
                  {150000, 2, LSP_ASPECT_CLEAR} } },
    { .name = "approach",   /* bench + film: 2.5 km before S3 at 155 km/h, notch 2 held (reaches
                             ~160 km/h, the line speed), S3 at danger, never clears. Supervision
                             intervenes ~25-30 s in, so the bench interference (t = 4..10 s) is
                             active before and during the intervention and the stop. */
      .start_pos_mm = APPROACH_START_MM, .start_speed_mm_s = APPROACH_START_SPEED_MM_S, .start_notch = 2,
      .n_script = 4,
      .script = { {0, 0, LSP_ASPECT_CLEAR}, {0, 1, LSP_ASPECT_CLEAR},
                  {0, 2, LSP_ASPECT_DANGER}, {0, 3, LSP_ASPECT_DANGER} } },
    { .name = "late_red",   /* S3 drops to danger 20 s into the run */
      .start_pos_mm = 2500000, .start_speed_mm_s = 33333, .start_notch = 2,
      .n_script = 5,
      .script = { {0, 0, LSP_ASPECT_CLEAR}, {0, 1, LSP_ASPECT_CLEAR},
                  {0, 2, LSP_ASPECT_CLEAR}, {0, 3, LSP_ASPECT_DANGER},
                  {20000, 2, LSP_ASPECT_DANGER} } },
};
const unsigned LSP_N_SCENARIOS = sizeof LSP_SCENARIOS / sizeof LSP_SCENARIOS[0];

const lsp_scenario_t *lsp_scenario_by_name(const char *name) {
    for (unsigned i = 0; i < LSP_N_SCENARIOS; i++)
        if (name && strcmp(name, LSP_SCENARIOS[i].name) == 0) return &LSP_SCENARIOS[i];
    return NULL;
}

void lsp_train_default(lsp_train_t *t) {
    /* SIMULATED EMU-like consist. */
    t->mass_kg = 400000.0;
    t->rot_factor = 1.06;
    t->f_trac_max_n = 300000.0;
    t->p_trac_max_w = 5.0e6;
    t->davis_a = 6000.0; t->davis_b = 100.0; t->davis_c = 8.0;
    t->a_service_max = 0.8;
    t->a_emergency = 1.2;
    t->t_service_build_s = 3.0;
    t->t_emergency_build_s = 1.5;
    t->t_release_s = 4.0;
    t->t_traction_ramp_s = 2.0;
    t->t_traction_cut_s = 0.5;
    t->eb_variation = 0.05;
}

static uint64_t splitmix64(uint64_t *s) {
    uint64_t z = (*s += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}
static double rng_unit(uint64_t *s) { return (double)(splitmix64(s) >> 11) / 9007199254740992.0; }

int32_t lsp_gradient_permille(const lsp_track_t *t, double pos_m) {
    uint64_t mm = pos_m <= 0 ? 0 : (uint64_t)(pos_m * 1000.0);
    for (uint32_t i = 0; i < t->n_grad; i++)
        if (mm >= t->grad[i].start_mm && mm < t->grad[i].end_mm) return t->grad[i].permille;
    return 0;
}

int32_t lsp_static_limit_mm_s(const lsp_track_t *t, double pos_m) {
    uint64_t mm = pos_m <= 0 ? 0 : (uint64_t)(pos_m * 1000.0);
    int32_t v = t->line_speed_mm_s;
    for (uint32_t i = 0; i < t->n_speed; i++)
        if (mm >= t->speed[i].start_mm && mm < t->speed[i].end_mm && t->speed[i].v_max_mm_s < v)
            v = t->speed[i].v_max_mm_s;
    return v;
}

static uint8_t set_aspect_of(const lsp_t *p, uint32_t i) { return p->aspect[i]; }

/* Displayed aspect: a clear signal in rear of a danger signal shows caution. */
static uint8_t shown_aspect(const lsp_t *p, uint32_t i) {
    uint8_t a = set_aspect_of(p, i);
    if (a == LSP_ASPECT_CLEAR && i + 1 < p->trk->n_signals &&
        set_aspect_of(p, i + 1) == LSP_ASPECT_DANGER)
        return LSP_ASPECT_CAUTION;
    return a;
}

static void recompute_ma(lsp_t *p, uint32_t cause_idx) {
    uint64_t eoa = p->trk->length_mm;
    if (p->spad_idx >= 0) {
        eoa = p->trk->signals[p->spad_idx].pos_mm;   /* authority never extends past a SPAD */
    } else {
        for (uint32_t i = p->next_signal; i < p->trk->n_signals; i++)
            if (p->aspect[i] == LSP_ASPECT_DANGER) { eoa = p->trk->signals[i].pos_mm; break; }
    }
    if (eoa != p->eoa_mm || p->ma_seq == 0) {
        p->eoa_mm = eoa;
        p->ma_seq++;
        p->ma_signal_id = cause_idx < p->trk->n_signals ? p->trk->signals[cause_idx].id : 0;
        p->ma_aspect = cause_idx < p->trk->n_signals ? shown_aspect(p, cause_idx) : LSP_ASPECT_CLEAR;
    }
}

static void run_script(lsp_t *p) {
    int changed = 0; uint32_t cause = 0;
    while (p->script_pos < p->sc->n_script && p->sc->script[p->script_pos].t_ms <= p->t_ms) {
        const lsp_script_t *s = &p->sc->script[p->script_pos++];
        if (s->signal_idx < p->trk->n_signals) {
            p->aspect[s->signal_idx] = s->aspect;
            changed = 1; cause = s->signal_idx;
        }
    }
    if (changed) recompute_ma(p, cause);
}

void lsp_init(lsp_t *p, const lsp_track_t *trk, const lsp_scenario_t *sc,
              const lsp_train_t *train, uint64_t seed) {
    memset(p, 0, sizeof *p);
    p->trk = trk; p->sc = sc;
    if (train) p->train = *train; else lsp_train_default(&p->train);
    p->rng = seed ^ 0x4C41535453494721ull;  /* "LASTSIG!" */
    p->a_eb_actual = p->train.a_emergency *
                     (1.0 + p->train.eb_variation * (2.0 * rng_unit(&p->rng) - 1.0));
    p->pos_m = (double)sc->start_pos_mm / 1000.0;
    p->v_mps = (double)sc->start_speed_mm_s / 1000.0;
    p->drv_notch = sc->start_notch;
    p->trac_force_n = p->train.f_trac_max_n * sc->start_notch / 4.0;
    p->spad_idx = -1;
    p->ticks_emitted = 0;
    for (uint32_t i = 0; i < trk->n_signals; i++) {
        p->aspect[i] = LSP_ASPECT_CLEAR;
        if (trk->signals[i].pos_mm <= sc->start_pos_mm) p->next_signal = i + 1;
    }
    run_script(p);              /* t = 0 entries */
    if (p->ma_seq == 0) recompute_ma(p, trk->n_signals);
    /* the initial MA names the signal at the EoA (not the last scripted entry) */
    p->ma_signal_id = 0; p->ma_aspect = LSP_ASPECT_CLEAR;
    for (uint32_t i = 0; i < trk->n_signals; i++)
        if (trk->signals[i].pos_mm == p->eoa_mm) {
            p->ma_signal_id = trk->signals[i].id; p->ma_aspect = shown_aspect(p, i);
        }
}

void lsp_copy(lsp_t *dst, const lsp_t *src) { *dst = *src; }

static void act_effective(lsp_t *p) {
    if (p->act_latch != LSP_ACT_LATCH_NONE) {
        p->act_level = LS_BRAKE_EMERGENCY;
        p->act_traction_cut = 1;
    } else {
        p->act_level = p->brk_level;
        p->act_traction_cut = p->brk_cut;
    }
}

void lsp_apply_actuate(lsp_t *p, uint32_t v) {
    uint8_t lvl = (uint8_t)(v & 0xff);
    if (lvl > LS_BRAKE_EMERGENCY) lvl = LS_BRAKE_EMERGENCY;
    if (v & LS_ACT_FROM_WD) {                 /* vitalwd's independent path */
        p->act_latch = LSP_ACT_LATCH_WD;
    } else {                                  /* /dev/brake */
        p->brk_level = lvl;
        p->brk_cut = (uint8_t)((v >> 8) & 1u);
        p->act_seen = 1;
        p->act_last_ms = p->t_ms;
        if (p->act_latch != LSP_ACT_LATCH_NONE && p->v_mps <= 0.0) p->act_latch = LSP_ACT_LATCH_NONE;
    }
    act_effective(p);
}

void lsp_apply_driver(lsp_t *p, const ls_driver_input_t *in) {
    int n = in->power_notch;
    p->drv_notch = (int8_t)(n < 0 ? 0 : n > 4 ? 4 : n);
    p->drv_service = in->service_brake > 3 ? 3 : in->service_brake;
}

static double ramp(double cur, double target, double up_rate, double down_rate) {
    if (target > cur) { cur += up_rate * DT_S; if (cur > target) cur = target; }
    else if (target < cur) { cur -= down_rate * DT_S; if (cur < target) cur = target; }
    return cur;
}

unsigned lsp_step(lsp_t *p) {
    const lsp_train_t *tr = &p->train;
    p->t_ms++;
    run_script(p);

    /* --- actuator dead-man: brake pulses stopped arriving --- */
    if (p->deadman_ms && p->act_seen && p->act_latch == LSP_ACT_LATCH_NONE &&
        p->t_ms - p->act_last_ms > p->deadman_ms) {
        p->act_latch = LSP_ACT_LATCH_DEADMAN;
        act_effective(p);
    }

    /* --- brake demand (max of driver service brake and /dev/brake actuation) --- */
    double demand = tr->a_service_max * p->drv_service / 3.0;
    double up_rate = tr->a_service_max / tr->t_service_build_s;
    if (p->act_level == LS_BRAKE_SERVICE && tr->a_service_max > demand) demand = tr->a_service_max;
    if (p->act_level == LS_BRAKE_EMERGENCY) {
        demand = p->a_eb_actual;
        up_rate = p->a_eb_actual / tr->t_emergency_build_s;
    }
    p->brake_decel = ramp(p->brake_decel, demand, up_rate, p->a_eb_actual / tr->t_release_s);

    /* --- traction (cut by any brake demand or by /dev/brake traction cut) --- */
    int cut = p->act_traction_cut || p->act_level != LS_BRAKE_NONE || p->drv_service > 0;
    double f_target = cut ? 0.0 : tr->f_trac_max_n * p->drv_notch / 4.0;
    double f_rate = tr->f_trac_max_n / tr->t_traction_ramp_s;
    double f_down = cut ? tr->f_trac_max_n / tr->t_traction_cut_s : f_rate;
    p->trac_force_n = ramp(p->trac_force_n, f_target, f_rate, f_down);
    double f = p->trac_force_n;
    double p_avail = tr->p_trac_max_w * (f / tr->f_trac_max_n);
    double v_eff = p->v_mps < 0.5 ? 0.5 : p->v_mps;
    if (f > p_avail / v_eff) f = p_avail / v_eff;

    /* --- longitudinal dynamics --- */
    double m_eff = tr->mass_kg * tr->rot_factor;
    double grad = lsp_gradient_permille(p->trk, p->pos_m) / 1000.0;
    double f_grade = tr->mass_kg * G_MPS2 * grad;
    double v = p->v_mps;
    double f_res = v > 0 ? tr->davis_a + tr->davis_b * v + tr->davis_c * v * v : 0.0;
    double a = (f - f_res - f_grade) / m_eff;
    if (v > 0 || a > 0) a -= p->brake_decel;
    double v_new = v + a * DT_S;
    if (v_new < 0) {
        v_new = 0;
        /* no roll-back on this bench: standstill holds unless traction beats grade */
    }
    if (v == 0 && v_new == 0) a = 0;
    double ds = 0.5 * (v + v_new) * DT_S;
    double old_mm = p->pos_m * 1000.0;
    p->pos_m += ds;
    p->v_mps = v_new;
    p->acc_mps2 = a;
    if (f > 0 && ds > 0) p->energy_j += (uint64_t)(f * ds + 0.5);

    /* --- axle ticks every LS_TICK_MM --- */
    uint64_t t_old = (uint64_t)(old_mm / LS_TICK_MM);
    uint64_t t_new = (uint64_t)(p->pos_m * 1000.0 / LS_TICK_MM);
    unsigned ticks = (unsigned)(t_new - t_old);
    p->ticks_emitted += ticks;

    /* --- lineside: signals passed --- */
    uint64_t pos_mm = lsp_pos_mm(p);
    while (p->next_signal < p->trk->n_signals &&
           pos_mm >= p->trk->signals[p->next_signal].pos_mm) {
        uint32_t i = p->next_signal++;
        if (p->aspect[i] == LSP_ASPECT_DANGER && p->spad_idx < 0) {
            p->spad_idx = (int32_t)i;
            recompute_ma(p, i);
        }
    }
    return ticks;
}

int lsp_poll_ma(lsp_t *p, ls_ma_update_t *out) {
    if (p->ma_seq == p->ma_seq_polled) return 0;
    p->ma_seq_polled = p->ma_seq;
    memset(out, 0, sizeof *out);
    out->signal_id = p->ma_signal_id;
    out->aspect = p->ma_aspect;
    out->eoa_mm = p->eoa_mm;
    return 1;
}

uint64_t lsp_pos_mm(const lsp_t *p) { return p->pos_m <= 0 ? 0 : (uint64_t)(p->pos_m * 1000.0); }
int32_t  lsp_speed_mm_s(const lsp_t *p) { return (int32_t)(p->v_mps * 1000.0 + 0.5); }

uint8_t lsp_shown_aspect(const lsp_t *p, uint32_t i) { return shown_aspect(p, i); }

void lsp_truth_record(const lsp_t *p, uint32_t seq, uint64_t t_ns, ls_trace_t *r) {
    memset(r, 0, sizeof *r);
    r->kind = LS_TR_TRUTH;
    r->src = LS_SRC_PLANT;
    r->seq = seq;
    r->t_ns = t_ns;
    r->a[0] = (int64_t)lsp_pos_mm(p);
    r->a[1] = (int64_t)p->ticks_emitted;
    r->a[2] = (int64_t)p->energy_j;
    r->b[0] = lsp_speed_mm_s(p);
    r->b[1] = (int32_t)(p->acc_mps2 * 1000.0);
    r->b[2] = (int32_t)(p->brake_decel * 1000.0);
    r->b[3] = (int32_t)((uint32_t)(uint8_t)p->drv_notch | ((uint32_t)p->act_level << 8) |
                        ((uint32_t)p->act_traction_cut << 16) | ((uint32_t)p->drv_service << 24));
    r->rsvd = p->eoa_mm;
}
