/* Host unit tests for the SIMULATED plant model.
 * cc -std=c11 -Wall -Wextra -Werror -O2 test_plant_model.c plant_model.c -lm */
#include "plant_model.h"
#include "plant_track.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void run_ms(lsp_t *p, unsigned ms) { while (ms--) lsp_step(p); }

static void test_determinism(void) {
    lsp_t a, b;
    lsp_init(&a, &LSP_TRACK_DEFAULT, lsp_scenario_by_name("depart"), NULL, 42);
    lsp_init(&b, &LSP_TRACK_DEFAULT, lsp_scenario_by_name("depart"), NULL, 42);
    ls_driver_input_t in = { .power_notch = 4 };
    lsp_apply_driver(&a, &in); lsp_apply_driver(&b, &in);
    run_ms(&a, 60000); run_ms(&b, 60000);
    CHECK(lsp_pos_mm(&a) == lsp_pos_mm(&b));
    CHECK(a.ticks_emitted == b.ticks_emitted);
    lsp_t c;
    lsp_init(&c, &LSP_TRACK_DEFAULT, lsp_scenario_by_name("depart"), NULL, 43);
    CHECK(c.a_eb_actual != a.a_eb_actual);  /* seed changes this run's EB rate */
    CHECK(a.a_eb_actual > 1.13 && a.a_eb_actual < 1.27);
}

static void test_traction_and_ticks(void) {
    lsp_t p;
    lsp_init(&p, &LSP_TRACK_DEFAULT, lsp_scenario_by_name("depart"), NULL, 1);
    ls_driver_input_t in = { .power_notch = 4 };
    lsp_apply_driver(&p, &in);
    uint64_t ticks = 0;
    for (int i = 0; i < 30000; i++) ticks += lsp_step(&p);
    CHECK(p.v_mps > 10.0 && p.v_mps < 30.0);            /* ~0.7 m/s^2 max, power-limited */
    CHECK(ticks == p.ticks_emitted);
    CHECK(ticks == lsp_pos_mm(&p) / LS_TICK_MM);
    CHECK(p.energy_j > 0);
    /* no traction, standstill on level track stays put */
    lsp_t q;
    lsp_init(&q, &LSP_TRACK_DEFAULT, lsp_scenario_by_name("depart"), NULL, 1);
    run_ms(&q, 5000);
    CHECK(lsp_pos_mm(&q) == 0 && q.v_mps == 0);
}

static void test_emergency_stop(void) {
    lsp_t p;
    lsp_init(&p, &LSP_TRACK_DEFAULT, lsp_scenario_by_name("demo"), NULL, 7);
    uint64_t x0 = lsp_pos_mm(&p);
    lsp_apply_actuate(&p, LS_BRAKE_EMERGENCY | (1u << 8));
    unsigned ms = 0;
    while (p.v_mps > 0 && ms < 120000) { lsp_step(&p); ms++; }
    double d = (double)(lsp_pos_mm(&p) - x0) / 1000.0;
    /* 33.3 m/s: v^2/2a ~ 463 m at 1.2 m/s^2, plus build-up and downhill grade */
    CHECK(d > 420.0 && d < 650.0);
    CHECK(ms > 20000 && ms < 45000);
    printf("  EB stop from 120 km/h: %.1f m in %.1f s (a_eb=%.3f)\n", d, ms / 1000.0, p.a_eb_actual);
}

static void test_ma_and_spad(void) {
    lsp_t p;
    lsp_init(&p, &LSP_TRACK_DEFAULT, lsp_scenario_by_name("demo"), NULL, 3);
    ls_ma_update_t ma;
    CHECK(lsp_poll_ma(&p, &ma) == 1);
    CHECK(ma.eoa_mm == 4300000);
    CHECK(lsp_poll_ma(&p, &ma) == 0);
    CHECK(lsp_shown_aspect(&p, 1) == LSP_ASPECT_CAUTION);  /* S2 in rear of red S3 */
    ls_driver_input_t in = { .power_notch = 4 };
    lsp_apply_driver(&p, &in);
    unsigned ms = 0;
    while (lsp_pos_mm(&p) < 4400000 && ms < 200000) { lsp_step(&p); ms++; }
    CHECK(p.spad_idx == 2);                    /* unsupervised train passes S3 at danger */
    CHECK(lsp_poll_ma(&p, &ma) == 0 || ma.eoa_mm == 4300000);
    run_ms(&p, 240000);                        /* S3 clears at t=240 s ... */
    CHECK(p.eoa_mm == 4300000);                /* ... but authority stays at the SPAD */

    lsp_t q;  /* late_red: authority shortens at t=20 s */
    lsp_init(&q, &LSP_TRACK_DEFAULT, lsp_scenario_by_name("late_red"), NULL, 3);
    CHECK(lsp_poll_ma(&q, &ma) == 1 && ma.eoa_mm == 5700000);
    run_ms(&q, 20000);
    CHECK(lsp_poll_ma(&q, &ma) == 1 && ma.eoa_mm == 4300000 && ma.signal_id == 3 && ma.aspect == 0);
}

static void test_truth_record(void) {
    lsp_t p; ls_trace_t r;
    lsp_init(&p, &LSP_TRACK_DEFAULT, lsp_scenario_by_name("demo"), NULL, 3);
    run_ms(&p, 1000);
    lsp_truth_record(&p, 9, 123, &r);
    CHECK(r.kind == LS_TR_TRUTH && r.seq == 9 && r.t_ns == 123);
    CHECK(r.a[0] == (int64_t)lsp_pos_mm(&p) && r.b[0] == lsp_speed_mm_s(&p));
    CHECK((r.b[3] & 0xff) == 2);
}

/* tracks/<scenario>.txt (vital owner's track.txt format) must agree with
 * LSP_TRACK_DEFAULT and with the scenario start position. */
static void test_track_files(const char *dir) {
    for (unsigned k = 0; k < LSP_N_SCENARIOS; k++) {
        char path[512];
        snprintf(path, sizeof path, "%s/%s.txt", dir, LSP_SCENARIOS[k].name);
        ls_track_t t; int line = 0;
        int rc = ls_track_load(path, &t, &line);
        if (rc != 0) fprintf(stderr, "  %s: %s (line %d)\n", path, ls_track_strerror(rc), line);
        CHECK(rc == 0);
        if (rc) continue;
        lsp_track_t pt;
        CHECK(lsp_track_from(&pt, &t) == 0);
        CHECK(lsp_track_equal(&pt, &LSP_TRACK_DEFAULT) == 0);
        CHECK(t.start_mm == LSP_SCENARIOS[k].start_pos_mm);
        CHECK(t.overlap_mm == 50000);
    }
}

/* Actuator contract (ls_proto.h): vitalwd's direct EB latches; the dead-man
 * latches EB when brake pulses stop; a latch releases only at standstill on
 * a fresh brake pulse. */
static void test_actuator_latch_and_deadman(void) {
    lsp_t p;
    lsp_init(&p, &LSP_TRACK_DEFAULT, lsp_scenario_by_name("demo"), NULL, 7);
    p.deadman_ms = 600;
    run_ms(&p, 1000);
    CHECK(p.act_level == LS_BRAKE_NONE);                  /* not armed before the first pulse */
    lsp_apply_actuate(&p, LS_BRAKE_NONE);                 /* brake: release, arms the dead-man */
    run_ms(&p, 500);
    lsp_apply_actuate(&p, LS_BRAKE_NONE);                 /* refreshed in time */
    run_ms(&p, 500);
    CHECK(p.act_latch == LSP_ACT_LATCH_NONE && p.act_level == LS_BRAKE_NONE);
    run_ms(&p, 200);                                      /* 700 ms without a pulse */
    CHECK(p.act_latch == LSP_ACT_LATCH_DEADMAN);
    CHECK(p.act_level == LS_BRAKE_EMERGENCY && p.act_traction_cut == 1);
    lsp_apply_actuate(&p, LS_BRAKE_NONE);                 /* brake back, train still moving */
    CHECK(p.act_level == LS_BRAKE_EMERGENCY);             /* latch holds until standstill */
    unsigned ms = 0;
    while (p.v_mps > 0 && ms < 120000) {
        if (ms % 200 == 0) lsp_apply_actuate(&p, LS_BRAKE_NONE);
        lsp_step(&p); ms++;
    }
    CHECK(p.v_mps == 0);
    lsp_apply_actuate(&p, LS_BRAKE_NONE);                 /* standstill + brake pulse: released */
    CHECK(p.act_latch == LSP_ACT_LATCH_NONE && p.act_level == LS_BRAKE_NONE);

    lsp_t q;                                              /* vitalwd direct path */
    lsp_init(&q, &LSP_TRACK_DEFAULT, lsp_scenario_by_name("demo"), NULL, 7);
    lsp_apply_actuate(&q, LS_BRAKE_NONE);
    lsp_apply_actuate(&q, LS_BRAKE_EMERGENCY | (1u << 8) | LS_ACT_FROM_WD);
    CHECK(q.act_latch == LSP_ACT_LATCH_WD && q.act_level == LS_BRAKE_EMERGENCY);
    lsp_apply_actuate(&q, LS_BRAKE_NONE);                 /* a brake NONE cannot override while moving */
    CHECK(q.act_level == LS_BRAKE_EMERGENCY);
    CHECK(q.deadman_ms == 0);                             /* host default: dead-man off */
}

int main(int argc, char **argv) {
    test_determinism();
    test_traction_and_ticks();
    test_emergency_stop();
    test_ma_and_spad();
    test_truth_record();
    test_actuator_latch_and_deadman();
    test_track_files(argc > 1 ? argv[1] : "tracks");
    printf("test_plant_model (host Linux, SIMULATED plant): %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
