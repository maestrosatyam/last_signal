/* LAST SIGNAL — axle-tick odometry estimator. See odo_est.h. */
#include "odo_est.h"

#include <string.h>

void ls_odo_init(ls_odo_est_t *e)
{
    memset(e, 0, sizeof *e);
}

uint32_t ls_odo_on_tick(ls_odo_est_t *e, uint32_t seq, uint64_t t_capture_ns)
{
    uint32_t delta = 1;
    if (e->have_seq) {
        delta = seq - e->last_seq;               /* modulo 2^32 */
        if (delta == 0 || delta >= 0x80000000u) { e->dups++; return 0; }
        if (delta > 1) { e->gaps++; e->missing += delta - 1u; }
    }
    e->have_seq = 1;
    e->last_seq = seq;
    e->ticks_rx++;
    e->pos_ticks += delta;
    e->t_last_ns = t_capture_ns;
    e->h_t[e->h_i] = t_capture_ns;
    e->h_pos[e->h_i] = e->pos_ticks;
    e->h_i = (e->h_i + 1u) % LS_ODO_HIST;
    if (e->h_n < LS_ODO_HIST) e->h_n++;
    return delta;
}

int32_t ls_odo_speed(const ls_odo_est_t *e, uint64_t t_now_ns)
{
    if (e->h_n < 2) return 0;
    const uint32_t newest = (e->h_i + LS_ODO_HIST - 1u) % LS_ODO_HIST;
    const uint64_t t_new = e->h_t[newest];
    const uint64_t age = t_now_ns > t_new ? t_now_ns - t_new : 0;
    if (age >= LS_ODO_STANDSTILL_NS) return 0;

    /* Oldest history entry still inside the averaging window. */
    uint32_t oldest = newest;
    for (uint32_t k = 1; k < e->h_n; k++) {
        const uint32_t j = (newest + LS_ODO_HIST - k) % LS_ODO_HIST;
        if (t_new - e->h_t[j] > LS_ODO_WIN_NS) break;
        oldest = j;
    }
    uint64_t v;
    if (e->h_pos[newest] - e->h_pos[(newest + LS_ODO_HIST - 1u) % LS_ODO_HIST] > 1000000u)
        return INT32_MAX;      /* absurd jump: report implausible speed, never overflow */
    if (oldest == newest) {
        /* only one tick in the window: use the interval to the previous tick */
        const uint32_t prev = (newest + LS_ODO_HIST - 1u) % LS_ODO_HIST;
        const uint64_t dt = t_new - e->h_t[prev];
        const uint64_t dp = e->h_pos[newest] - e->h_pos[prev];
        v = dt ? (dp * LS_TICK_MM * 1000000000ull) / dt : 0;
    } else {
        const uint64_t dt = t_new - e->h_t[oldest];
        const uint64_t dp = e->h_pos[newest] - e->h_pos[oldest];
        v = dt ? (dp * LS_TICK_MM * 1000000000ull) / dt : 0;
    }
    if (age > 0) {
        const uint64_t bound = ((uint64_t)LS_TICK_MM * 1000000000ull) / age;
        if (bound < v) v = bound;
    }
    return v > INT32_MAX ? INT32_MAX : (int32_t)v;
}

void ls_odo_fill(const ls_odo_est_t *e, uint64_t t_now_ns, ls_odo_t *out)
{
    out->ticks = e->ticks_rx;
    out->pos_mm = ls_odo_pos_mm(e);
    out->speed_mm_s = ls_odo_speed(e, t_now_ns);
    out->tick_gaps = e->gaps;
    out->t_last_tick_ns = e->t_last_ns;
    out->t_reply_ns = t_now_ns;
}
