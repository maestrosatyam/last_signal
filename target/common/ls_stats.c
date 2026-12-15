/* LAST SIGNAL — cycle lateness statistics. See ls_stats.h. */
#include "ls_stats.h"

#include <string.h>

void ls_late_init(ls_late_t *s)
{
    memset(s, 0, sizeof *s);
}

void ls_late_add_ns(ls_late_t *s, int64_t lateness_ns)
{
    uint64_t us = lateness_ns <= 0 ? 0u : (uint64_t)lateness_ns / 1000u;
    if (us > UINT32_MAX) us = UINT32_MAX;
    s->win[s->idx] = (uint32_t)us;
    s->idx = (s->idx + 1u) % LS_LATE_WINDOW;
    if (s->n < LS_LATE_WINDOW) s->n++;
    if ((uint32_t)us > s->max_us) s->max_us = (uint32_t)us;
    s->count++;
}

uint32_t ls_late_p99_us(const ls_late_t *s)
{
    const uint32_t n = s->n;
    if (n == 0) return 0;
    /* rank = ceil(0.99 n) computed in integers: (99 n + 99) / 100 */
    const uint32_t rank = (99u * n + 99u) / 100u;
    const uint32_t k = n - rank + 1u;          /* k-th largest, 1..3 */
    uint32_t top[LS_LATE_TOPK_MAX] = {0, 0, 0}; /* descending */
    uint32_t have = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t v = s->win[i];
        /* insert v into the descending top-k list */
        uint32_t j = have < k ? have : k;
        if (j == k && v <= top[k - 1u]) continue;
        if (j == k) j = k - 1u;             /* replace the smallest kept */
        while (j > 0 && top[j - 1u] < v) { top[j] = top[j - 1u]; j--; }
        top[j] = v;
        if (have < k) have++;
    }
    return top[k - 1u];
}

uint32_t ls_late_max_us(const ls_late_t *s)
{
    return s->max_us;
}
