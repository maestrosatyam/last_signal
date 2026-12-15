/* LAST SIGNAL — brake command arbitration and EB latch. Portable C11, pure.
 *
 * Rules (enforced by /dev/brake, SPEC §1):
 *   - level must be NONE/SERVICE/EMERGENCY, traction_cut and release 0/1,
 *     otherwise EINVAL.
 *   - EMERGENCY latches. While latched, any command with level < EMERGENCY is
 *     rejected (EBUSY) unless release = 1.
 *   - release = 1 while latched is honoured only at standstill (as measured by
 *     the brake manager itself from /dev/odo, not as claimed by the client);
 *     otherwise EAGAIN. A honoured release applies the command's level.
 *   - EMERGENCY always cuts traction.
 *   - Rejected commands never change the actuator state; they only increment
 *     commands_rejected.
 *   - START-UP IS LATCHED: ls_brake_init() = EMERGENCY, traction cut, latched,
 *     reason LS_REASON_STARTUP (review M3). A brake manager that restarts
 *     mid-run therefore never releases a held EB; release follows the normal
 *     standstill + acknowledge path. ls_brake_init_released() exists only for
 *     the test-bench launch where the SIMULATED train starts in motion
 *     (brake -u); a restart must never use it.
 */
#ifndef LS_BRAKE_LOGIC_H
#define LS_BRAKE_LOGIC_H

#include <stdint.h>

#include "ls_proto.h"

void ls_brake_init(ls_brake_state_t *s);           /* latched EB (fail-safe) */
void ls_brake_init_released(ls_brake_state_t *s);  /* bench launch only */
/* Returns 0 (accepted) or a positive errno value (rejected).
 * *changed = 1 if level or traction_cut changed (actuator must be updated). */
int  ls_brake_apply(ls_brake_state_t *s, const ls_brake_cmd_t *c, int standstill,
                    uint64_t now_ns, int *changed);
/* Pulse value for LS_PULSE_ACTUATE: level | (traction_cut << 8). */
static inline int ls_brake_actuate_value(const ls_brake_state_t *s)
{
    return (int)s->level | ((int)s->traction_cut << 8);
}

#endif /* LS_BRAKE_LOGIC_H */
