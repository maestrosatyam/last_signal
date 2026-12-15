/* LAST SIGNAL — the per-cycle vital core shared by `enforcer` (isolated
 * processes, condition B/C) and `seqloop` (sequential baseline, condition A).
 * Both executables call exactly this code each cycle, so any difference in
 * outcome comes from the architecture around it, not from the logic.
 * Portable C11, no I/O, no allocation, bounded work. Host-tested.
 *
 * Per cycle the caller: (1) ls_vital_schedule() with the CLOCK_MONOTONIC time
 * of the timer pulse, (2) reads odometry, (3) ls_vital_step(), (4) sends
 * out.cmd to /dev/brake if out.send_brake and reports the devctl() result
 * with ls_vital_brake_result(), (5) publishes *status and the trace record.
 */
#ifndef LS_VITAL_H
#define LS_VITAL_H

#include <stdint.h>

#include "ls_proto.h"
#include "ls_stats.h"
#include "supervision.h"
#include "track.h"

/* The brake command is sent EVERY cycle (review m3): a foreign command to
 * /dev/brake can override it for at most one cycle, and a dead brake manager
 * is detected on the next cycle. */
#define LS_VITAL_HB_FAIL_LIMIT 2u     /* consecutive failed brake commands that stop the heartbeat */

typedef struct {
    ls_track_t     track;
    ls_ma_t        ma;
    ls_profile_t   prof;
    ls_sup_state_t sup;
    ls_late_t      late;
    uint64_t       boot_nonce;
    uint64_t       t0_mono_ns, period_ns;
    int64_t        k_last;            /* schedule index of the last executed cycle */
    uint64_t       cycle;             /* executed cycles */
    uint32_t       missed;            /* schedule slots skipped (overruns) */
    uint64_t       front_mm;          /* last trusted front position */
    ls_brake_cmd_t last_cmd;          /* last command accepted by /dev/brake */
    uint8_t        cmd_pending;       /* last command not accepted */
    uint8_t        released_reason;   /* EB reason before the latest local release */
    uint32_t       brake_rejects;
    uint32_t       brake_fail_cycles; /* consecutive cycles the brake command failed */
} ls_vital_t;

typedef struct {
    ls_odo_t  odo;
    uint8_t   odo_ok;                 /* devctl succeeded */
    uint8_t   ack;                    /* driver acknowledge since last cycle */
    const ls_ma_update_t *ma;         /* new MA update or NULL */
    uint64_t  t_start_ns;             /* ls_now_ns() at cycle start */
    int64_t   lateness_ns;            /* from ls_vital_schedule() */
} ls_vital_in_t;

typedef struct {
    uint8_t        send_brake;
    ls_brake_cmd_t cmd;
    uint8_t        mode, old_mode;
    int8_t         ma_rc;             /* 1 none, 0 applied, -1 rejected */
    uint8_t        ack_used;          /* ack released the EB latch */
    ls_trace_t     trace;             /* LS_TR_CYCLE; caller sets a[2] = t_end */
} ls_vital_out_t;

/* t0_mono_ns: CLOCK_MONOTONIC time of schedule slot 0 (first timer expiry). */
void ls_vital_init(ls_vital_t *v, const ls_track_t *t, uint64_t boot_nonce,
                   uint64_t t0_mono_ns, uint64_t period_ns);

/* Map a timer pulse received at m_now (CLOCK_MONOTONIC) to a schedule slot.
 * Returns 0 if a cycle must run now (lateness vs the slot that was due and
 * the number of skipped slots are returned), or -1 if the pulse belongs to a
 * slot already executed (a queued pulse after an overrun: do not run twice). */
int  ls_vital_schedule(ls_vital_t *v, uint64_t m_now, int64_t *lateness_ns, uint32_t *skipped);

void ls_vital_step(ls_vital_t *v, const ls_vital_in_t *in, ls_vital_out_t *out,
                   ls_status_t *status);

/* Report the devctl(DCMD_LS_BRAKE_SET) result for out->cmd (0 = EOK).
 *  EBUSY : the brake manager holds an EB latch we did not command (vitalwd
 *          trip, start-up latch, previous enforcer). The supervision adopts it
 *          with the brake's own reason if `bs` (DCMD_LS_BRAKE_GET) is given,
 *          else LS_REASON_FOREIGN_LATCH. Release = standstill + acknowledge.
 *  EAGAIN on a release command: the brake refused (not standstill by its own
 *          odometry check); the supervision re-latches with the reason it had.
 *  other : command failed (brake gone/hung): counts towards withholding the
 *          heartbeat so vitalwd trips (ls_vital_heartbeat_ok). */
void ls_vital_brake_result(ls_vital_t *v, const ls_brake_cmd_t *cmd, int rc,
                           const ls_brake_state_t *bs);

/* Heartbeat means "vital loop AND actuation path healthy". */
static inline int ls_vital_heartbeat_ok(const ls_vital_t *v)
{
    return v->brake_fail_cycles < LS_VITAL_HB_FAIL_LIMIT;
}

#endif /* LS_VITAL_H */
