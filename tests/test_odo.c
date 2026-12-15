/* Host unit tests: odometry estimator (odo_est.c) and lateness stats (ls_stats.c). */
#include <string.h>

#include "ls_stats.h"
#include "ls_test.h"
#include "odo_est.h"

#define MS 1000000ull

static void test_counting_and_gaps(void)
{
    ls_odo_est_t e; ls_odo_init(&e);
    CHECK_EQ(ls_odo_on_tick(&e, 100, 1 * MS), 1);         /* first tick defines the base */
    CHECK_EQ(ls_odo_on_tick(&e, 101, 2 * MS), 1);
    CHECK_EQ(ls_odo_on_tick(&e, 104, 3 * MS), 3);         /* 2 lost pulses */
    CHECK_EQ(e.gaps, 1);
    CHECK_EQ(e.missing, 2);
    CHECK_EQ(ls_odo_on_tick(&e, 104, 4 * MS), 0);         /* duplicate ignored */
    CHECK_EQ(ls_odo_on_tick(&e, 90, 4 * MS), 0);          /* backwards ignored */
    CHECK_EQ(e.dups, 2);
    CHECK_EQ(e.ticks_rx, 3);
    CHECK_EQ(ls_odo_pos_mm(&e), 5 * LS_TICK_MM);
    /* 32-bit wraparound is not a gap */
    ls_odo_init(&e);
    ls_odo_on_tick(&e, 0xFFFFFFFFu, MS);
    CHECK_EQ(ls_odo_on_tick(&e, 0, 2 * MS), 1);
    CHECK_EQ(e.gaps, 0);
}

static void test_speed(void)
{
    ls_odo_est_t e; ls_odo_init(&e);
    CHECK_EQ(ls_odo_speed(&e, 0), 0);
    /* 20 m/s = one 250 mm tick every 12.5 ms */
    uint64_t t = 0;
    for (uint32_t i = 0; i < 40; i++) { t = 1000 * MS + i * 12500000ull; ls_odo_on_tick(&e, i, t); }
    int32_t v = ls_odo_speed(&e, t);
    CHECK(v >= 19990 && v <= 20010);
    v = ls_odo_speed(&e, t + 10 * MS);                    /* inside the tick interval */
    CHECK(v >= 19990 && v <= 20010);
    v = ls_odo_speed(&e, t + 100 * MS);                   /* no tick for 100 ms: <= 2.5 m/s */
    CHECK(v <= 2500);
    CHECK_EQ(ls_odo_speed(&e, t + 2000 * MS), 0);         /* standstill */
    ls_odo_t o;
    ls_odo_fill(&e, t, &o);
    CHECK_EQ(o.ticks, 40);
    CHECK_EQ(o.pos_mm, 40 * LS_TICK_MM);
    CHECK_EQ(o.t_last_tick_ns, t);
    CHECK_EQ(o.t_reply_ns, t);
}

static void test_lateness(void)
{
    ls_late_t s; ls_late_init(&s);
    CHECK_EQ(ls_late_p99_us(&s), 0);
    ls_late_add_ns(&s, -5000);                             /* early counts as 0 */
    CHECK_EQ(ls_late_max_us(&s), 0);
    ls_late_init(&s);
    for (int i = 1; i <= 50; i++) ls_late_add_ns(&s, i * 1000);
    CHECK_EQ(ls_late_p99_us(&s), 50);                      /* n < 100: p99 = max */
    ls_late_init(&s);
    for (int i = 1; i <= 200; i++) ls_late_add_ns(&s, i * 1000);
    CHECK_EQ(ls_late_p99_us(&s), 198);                     /* nearest rank 198 of 200 */
    CHECK_EQ(ls_late_max_us(&s), 200);
    /* window slides: 200 more small samples evict the large ones; max stays */
    for (int i = 0; i < 200; i++) ls_late_add_ns(&s, 7000);
    CHECK_EQ(ls_late_p99_us(&s), 7);
    CHECK_EQ(ls_late_max_us(&s), 200);
    CHECK_EQ(s.count, 400);
    /* two outliers in 200 are inside the 1 % tail; three are not */
    ls_late_init(&s);
    for (int i = 0; i < 198; i++) ls_late_add_ns(&s, 1000);
    ls_late_add_ns(&s, 900000); ls_late_add_ns(&s, 800000);
    CHECK_EQ(ls_late_p99_us(&s), 1);
    ls_late_add_ns(&s, 700000);                            /* evicts one 1000 */
    CHECK_EQ(ls_late_p99_us(&s), 700);
}

int main(void)
{
    LS_RUN(test_counting_and_gaps);
    LS_RUN(test_speed);
    LS_RUN(test_lateness);
    LS_DONE("odo+stats");
}
