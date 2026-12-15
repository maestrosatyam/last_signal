/* LAST SIGNAL — brake command arbitration and EB latch. See brake_logic.h. */
#include "brake_logic.h"

#include <errno.h>
#include <string.h>

void ls_brake_init(ls_brake_state_t *s)
{
    memset(s, 0, sizeof *s);
    s->level = LS_BRAKE_EMERGENCY;
    s->traction_cut = 1;
    s->latched = 1;
    s->reason = LS_REASON_STARTUP;
}

void ls_brake_init_released(ls_brake_state_t *s)
{
    memset(s, 0, sizeof *s);
}

int ls_brake_apply(ls_brake_state_t *s, const ls_brake_cmd_t *c, int standstill,
                   uint64_t now_ns, int *changed)
{
    *changed = 0;
    if (c->level > LS_BRAKE_EMERGENCY || c->traction_cut > 1 || c->release > 1 ||
        c->reason > LS_REASON_MAX) {
        s->commands_rejected++;
        return EINVAL;
    }
    if (s->latched && c->level < LS_BRAKE_EMERGENCY) {
        if (!c->release) { s->commands_rejected++; return EBUSY; }
        if (!standstill) { s->commands_rejected++; return EAGAIN; }
    }

    const uint8_t level = c->level;
    const uint8_t cut = (level == LS_BRAKE_EMERGENCY) ? 1 : c->traction_cut;
    if (level != s->level || cut != s->traction_cut) {
        *changed = 1;
        s->t_last_change_ns = now_ns;
    }
    /* Keep the reason that latched the EB while it stays latched. */
    if (!(s->latched && level == LS_BRAKE_EMERGENCY)) s->reason = c->reason;
    s->level = level;
    s->traction_cut = cut;
    s->latched = (level == LS_BRAKE_EMERGENCY) ? 1 : 0;
    s->commands_accepted++;
    return 0;
}
