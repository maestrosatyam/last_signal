/* LAST SIGNAL — cycle lateness statistics. Portable C11.
 *
 * Fixed window of LS_LATE_WINDOW samples (200 cycles = 10 s at 50 ms).
 * p99 uses the nearest-rank definition: the ceil(0.99 * n)-th smallest of the
 * n samples in the window, i.e. the k-th largest with
 * k = n - ceil(0.99 n) + 1 (k = 3 for a full 200-sample window, k = 1 for
 * n < 100). It is found with one bounded pass keeping the top-k values, so the
 * cost is O(window) with no sorting and no allocation (safe in the vital loop).
 * max is the all-time maximum since init.
 */
#ifndef LS_STATS_H
#define LS_STATS_H

#include <stdint.h>

#define LS_LATE_WINDOW 200u
#define LS_LATE_TOPK_MAX 3u   /* ceil(0.01 * LS_LATE_WINDOW) + 1 */

typedef struct {
    uint32_t win[LS_LATE_WINDOW]; /* lateness in microseconds */
    uint32_t n;                   /* samples in window (<= LS_LATE_WINDOW) */
    uint32_t idx;                 /* next write slot */
    uint32_t max_us;              /* all-time max */
    uint64_t count;               /* samples ever added */
} ls_late_t;

void     ls_late_init(ls_late_t *s);
/* Add one sample in nanoseconds (negative = early, recorded as 0). */
void     ls_late_add_ns(ls_late_t *s, int64_t lateness_ns);
uint32_t ls_late_p99_us(const ls_late_t *s);
uint32_t ls_late_max_us(const ls_late_t *s);

#endif /* LS_STATS_H */
