/* LAST SIGNAL — SIMULATED plant ground-truth snapshot for the non-vital side.
 *
 * The plant (SIMULATED train/track) publishes this every 10 ms into the
 * shared-memory object LSP_SHM_SNAP with the seqlock from
 * target/common/ls_seqlock.h. The dmi reads it ONLY to draw the labelled
 * "SIMULATED TRACK / TEST BENCH" panel. The enforcer never reads it (an
 * onboard unit cannot see ground truth); secpol does not need to grant
 * anything for shm, so this is enforced by code review + the enforcer source.
 *
 * Portable C11 (header-only helpers). */
#ifndef LS_PLANT_SNAP_H
#define LS_PLANT_SNAP_H

#include <stdint.h>
#include <string.h>
#include <stddef.h>

#include "plant_model.h"
#include "../common/ls_seqlock.h"

#define LSP_SHM_SNAP "/ls_plant"

typedef struct {
    volatile uint32_t seqlock;     /* odd = writer active */
    uint32_t version;              /* LS_PROTO_VERSION */
    uint64_t boot_nonce;
    uint64_t seed;
    uint64_t t_ns;                 /* plant clock (ls_now_ns) at publish */
    uint64_t sim_ms;               /* scenario time */
    uint64_t pos_mm;
    int32_t  speed_mm_s, acc_mm_s2, brake_decel_mm_s2, gradient_permille;
    int8_t   notch;
    uint8_t  drv_service, act_level, traction_cut;
    int32_t  static_limit_mm_s;
    uint64_t ticks_emitted;
    uint64_t energy_j;
    uint64_t eoa_mm;
    uint32_t spad_signal_id;       /* 0 = none */
    uint32_t n_signals;
    uint32_t signal_id[LSP_MAX_SIGNALS];
    uint64_t signal_pos_mm[LSP_MAX_SIGNALS];
    uint8_t  aspect[LSP_MAX_SIGNALS];   /* shown aspect: 0 danger 1 caution 2 clear */
    char     scenario[16];
    uint32_t tick_send_fail;       /* MsgSendPulse(LS_PULSE_TICK) failures (QNX plant only) */
    uint32_t overrun_steps;        /* physics steps skipped after falling > 50 ms behind */
    uint8_t  act_latch;            /* LSP_ACT_LATCH_* actuator latch (appended) */
    uint8_t  rsvd_tail[7];
} lsp_snap_t;

static inline void lsp_snap_fill(lsp_snap_t *s, const lsp_t *p, uint64_t boot_nonce,
                                 uint64_t seed, uint64_t t_ns) {
    s->version = 1u;
    s->boot_nonce = boot_nonce;
    s->seed = seed;
    s->t_ns = t_ns;
    s->sim_ms = p->t_ms;
    s->pos_mm = lsp_pos_mm(p);
    s->speed_mm_s = lsp_speed_mm_s(p);
    s->acc_mm_s2 = (int32_t)(p->acc_mps2 * 1000.0);
    s->brake_decel_mm_s2 = (int32_t)(p->brake_decel * 1000.0);
    s->gradient_permille = lsp_gradient_permille(p->trk, p->pos_m);
    s->notch = p->drv_notch;
    s->drv_service = p->drv_service;
    s->act_level = p->act_level;
    s->traction_cut = p->act_traction_cut;
    s->static_limit_mm_s = lsp_static_limit_mm_s(p->trk, p->pos_m);
    s->ticks_emitted = p->ticks_emitted;
    s->energy_j = p->energy_j;
    s->eoa_mm = p->eoa_mm;
    s->spad_signal_id = p->spad_idx >= 0 ? p->trk->signals[p->spad_idx].id : 0u;
    s->n_signals = p->trk->n_signals;
    for (uint32_t i = 0; i < LSP_MAX_SIGNALS; i++) {
        int in = i < p->trk->n_signals;
        s->signal_id[i] = in ? p->trk->signals[i].id : 0u;
        s->signal_pos_mm[i] = in ? p->trk->signals[i].pos_mm : 0u;
        s->aspect[i] = in ? lsp_shown_aspect(p, i) : 0u;
    }
    memset(s->scenario, 0, sizeof s->scenario);
    if (p->sc && p->sc->name) strncpy(s->scenario, p->sc->name, sizeof s->scenario - 1);
    s->tick_send_fail = 0;
    s->overrun_steps = 0;
    s->act_latch = p->act_latch;
    memset(s->rsvd_tail, 0, sizeof s->rsvd_tail);
}

#define LSP_SNAP_PAYLOAD_OFF offsetof(lsp_snap_t, version)
#define LSP_SNAP_PAYLOAD_LEN (sizeof(lsp_snap_t) - LSP_SNAP_PAYLOAD_OFF)

static inline void lsp_snap_publish(lsp_snap_t *shm, const lsp_snap_t *src) {
    ls_seq_write(&shm->seqlock, (char *)shm + LSP_SNAP_PAYLOAD_OFF,
                 (const char *)src + LSP_SNAP_PAYLOAD_OFF, LSP_SNAP_PAYLOAD_LEN);
}
static inline int lsp_snap_try_read(const lsp_snap_t *shm, lsp_snap_t *out) {
    if (ls_seq_try_read(&shm->seqlock, (char *)out + LSP_SNAP_PAYLOAD_OFF,
                        (const char *)shm + LSP_SNAP_PAYLOAD_OFF, LSP_SNAP_PAYLOAD_LEN) != 0)
        return -1;
    out->seqlock = 0;
    return 0;
}

#endif
