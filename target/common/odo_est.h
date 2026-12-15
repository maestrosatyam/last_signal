/* LAST SIGNAL — axle-tick odometry estimator. Portable C11, no allocation.
 *
 * Input: one call per received tick with its sequence number and capture time.
 *  - Sim backend: seq is the plant's tick counter carried in the pulse value.
 *  - GPIO backend: seq is a local edge counter (no gaps detectable).
 * Position is seq-derived: if pulses were lost, the sequence jump still moves
 * the position by the right number of ticks and is counted as a gap.
 * A sequence that does not advance (duplicate / reordered / wrapped backwards
 * by more than 2^31) is ignored and counted in `dups`.
 * Direction: forward-only (documented omission).
 *
 * Speed (mm/s): average over the ticks captured in the last LS_ODO_WIN_NS
 * (at most LS_ODO_HIST ticks), then bounded by LS_TICK_MM / age-of-newest-tick
 * (no tick for longer than one tick distance means the train cannot be faster
 * on average since that tick), and 0 after LS_ODO_STANDSTILL_NS without ticks.
 */
#ifndef LS_ODO_EST_H
#define LS_ODO_EST_H

#include <stdint.h>

#include "ls_proto.h"
#include "ls_seqlock.h"

#define LS_ODO_HIST          16u
#define LS_ODO_WIN_NS        1000000000ull   /* 1 s averaging window */
#define LS_ODO_STANDSTILL_NS 2000000000ull   /* 2 s without ticks = standstill */

typedef struct {
    uint32_t last_seq;
    uint8_t  have_seq;
    uint64_t ticks_rx;       /* pulses accepted */
    uint64_t pos_ticks;      /* position in ticks (gaps included) */
    uint32_t gaps;           /* discontinuity events (seq jumped by > 1) */
    uint64_t missing;        /* ticks inferred from gaps */
    uint32_t dups;           /* ignored non-advancing sequences */
    uint64_t t_last_ns;      /* capture time of the newest accepted tick */
    uint64_t h_t[LS_ODO_HIST];
    uint64_t h_pos[LS_ODO_HIST];
    uint32_t h_n, h_i;
} ls_odo_est_t;

void ls_odo_init(ls_odo_est_t *e);
/* Returns the position advance in ticks (0 if ignored as duplicate). */
uint32_t ls_odo_on_tick(ls_odo_est_t *e, uint32_t seq, uint64_t t_capture_ns);
int32_t  ls_odo_speed(const ls_odo_est_t *e, uint64_t t_now_ns);
static inline uint64_t ls_odo_pos_mm(const ls_odo_est_t *e) { return e->pos_ticks * LS_TICK_MM; }
/* Fill the DCMD_LS_ODO_GET reply. */
void ls_odo_fill(const ls_odo_est_t *e, uint64_t t_now_ns, ls_odo_t *out);

/* ---- LS_SHM_ODO snapshot (see ls_proto.h) ----------------------------------- */
static inline void ls_odo_shm_publish(ls_odo_shm_t *shm, const ls_odo_t *o)
{
    shm->version = LS_PROTO_VERSION;
    ls_seq_write(&shm->seqlock, &shm->odo, o, sizeof *o);
}

/* Pure standstill decision on a snapshot copy (host-tested). */
static inline int ls_odo_snap_standstill(const ls_odo_t *o, uint64_t now_ns)
{
    if (o->t_reply_ns == 0 || o->t_reply_ns > now_ns) return 0;
    if (now_ns - o->t_reply_ns > LS_ODO_SNAP_FRESH_NS) return 0;
    return o->speed_mm_s == 0;
}

/* One non-blocking attempt; missing, torn, wrong-version or stale = 0. */
static inline int ls_odo_shm_standstill(const ls_odo_shm_t *shm, uint64_t now_ns)
{
    if (!shm || shm->version != LS_PROTO_VERSION) return 0;
    ls_odo_t o;
    if (ls_seq_try_read(&shm->seqlock, &o, &shm->odo, sizeof o) != 0) return 0;
    return ls_odo_snap_standstill(&o, now_ns);
}

#endif /* LS_ODO_EST_H */
