/* LAST SIGNAL — dmi stream logic (portable C11, host-tested).
 * Turns status snapshots, SIMULATED plant truth snapshots, DAS advice and
 * event-board entries into the NDJSON objects of docs/STREAM.md. */
#ifndef LS_DMI_CORE_H
#define LS_DMI_CORE_H

#include <stddef.h>
#include <stdint.h>

#include "../common/ls_proto.h"
#include "../plant/plant_snap.h"
#include "ls_evboard.h"
#include "ls_json.h"

typedef void (*dmi_emit_fn)(void *ctx, const char *json, size_t n);

typedef struct {
    const char *source;
    dmi_emit_fn emit;
    void *ctx;
    /* status */
    int      have_status;
    ls_status_t st;
    uint8_t  last_mode, last_brake;
    uint64_t last_eoa, last_nonce;
    uint64_t status_msgs;
    /* truth */
    int      have_truth;
    lsp_snap_t truth;
    uint32_t spad_reported;
    int      stopped_reported, braking_seen;
    int64_t  pos_err_mm, pos_err_max_mm;
    /* advice / events */
    uint64_t advice_count;
    uint32_t denied;
    uint32_t das_slow_ms;
    uint64_t t_start_ns;
} dmi_core_t;

void dmi_core_init(dmi_core_t *d, const char *source, dmi_emit_fn emit, void *ctx, uint64_t now_ns);
/* Call with every consistent snapshot read; emits only when `cycle` changed. */
void dmi_core_on_status(dmi_core_t *d, const ls_status_t *s);
void dmi_core_on_truth(dmi_core_t *d, const lsp_snap_t *t);
void dmi_core_on_advice(dmi_core_t *d, const ls_advice_t *a, uint64_t t_ns, const char *model);
void dmi_core_on_event(dmi_core_t *d, const ls_evb_slot_t *e);
void dmi_core_event(dmi_core_t *d, uint64_t t_ns, const char *kind, const char *detail);
void dmi_core_metrics(dmi_core_t *d, uint64_t now_ns, uint32_t sse_clients, uint64_t sse_dropped,
                      uint64_t ring_drops);

#endif
