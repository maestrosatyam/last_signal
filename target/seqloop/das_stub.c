/* LAST SIGNAL — seqloop's synchronous Driver Advisory System call.
 *
 * Calls the REAL advisor inference das_infer_status() (target/das/das_mlp.c,
 * ls_das_infer_fn) in line, exactly as the isolated das process computes it.
 *
 * ARTIFICIAL, LABELLED SLOW MODE (test interference, matches `das --slow-ms`
 * in condition B): from ls_das_slow_from_ns (ls_now_ns() clock; 0 = from the
 * start) every call additionally waits ls_das_slow_ms milliseconds — by
 * nanosleep (default, same as das.c) or by spinning (--das-spin). The added
 * time is included in out->inference_us like das.c does. */
#include <stdint.h>
#include <string.h>
#include <time.h>

#include "../das/das_mlp.h"
#include "ls_das_hook.h"
#include "ls_time.h"

unsigned ls_das_slow_ms;        /* --das-delay-ms (0 = never slow) */
uint64_t ls_das_slow_from_ns;   /* absolute ls_now_ns() when slow mode starts */
int      ls_das_slow_spin;      /* 1 = burn CPU instead of sleeping */

int ls_das_slow_active(uint64_t now_ns)
{
    return ls_das_slow_ms > 0 && now_ns >= ls_das_slow_from_ns;
}

int ls_das_seq_infer(const ls_status_t *st, ls_advice_t *out)
{
    const uint64_t t0 = ls_now_ns();
    const int rc = das_infer_status(st, out);
    if (ls_das_slow_active(t0)) {                 /* ARTIFICIAL test delay */
        const uint64_t d = (uint64_t)ls_das_slow_ms * LS_NS_PER_MS;
        if (ls_das_slow_spin) {
            volatile uint64_t sink = 0;
            while (ls_now_ns() - t0 < d) sink++;
        } else {
            struct timespec ts = ls_ns_to_ts(d);
            while (nanosleep(&ts, &ts) != 0) { }
        }
    }
    out->inference_us = (uint32_t)((ls_now_ns() - t0) / 1000u);
    return rc;
}
