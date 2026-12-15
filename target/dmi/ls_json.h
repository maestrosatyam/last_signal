/* LAST SIGNAL — NDJSON encoders for the DMI / devsim / exporter event stream.
 * Schema: docs/STREAM.md (schema version LS_STREAM_SCHEMA).
 * Portable C11, no allocation. Each encoder writes ONE JSON object with no
 * trailing newline and returns its length, or 0 if `cap` was too small
 * (output is then not usable). */
#ifndef LS_JSON_H
#define LS_JSON_H

#include <stddef.h>
#include <stdint.h>

#include "../common/ls_proto.h"
#include "../plant/plant_model.h"
#include "../plant/plant_snap.h"

#define LS_STREAM_SCHEMA 1

typedef struct {
    uint64_t cycles, missed_cycles;
    uint32_t lateness_p99_us, lateness_max_us;
    uint64_t ticks_emitted, ticks_counted;
    uint32_t tick_gaps;
    int64_t  pos_err_mm, pos_err_max_mm;   /* estimate - truth (same instant, same clock) */
    uint64_t ring_drops;
    uint32_t sse_clients;
    uint64_t sse_dropped;
    uint32_t denied;                       /* unauthorized attempts denied (EPERM) */
    uint64_t advice_count;
    uint64_t uptime_ms;
} ls_metrics_view_t;

const char *ls_json_mode_name(uint8_t mode);
const char *ls_json_reason_name(uint8_t reason);
const char *ls_json_aspect_name(uint8_t aspect);
const char *ls_json_action_name(uint8_t action);

size_t ls_json_status(char *out, size_t cap, const char *source, uint64_t t_ns,
                      const ls_status_t *s);
size_t ls_json_truth(char *out, size_t cap, const char *source, const lsp_snap_t *t);
size_t ls_json_advice(char *out, size_t cap, const char *source, uint64_t t_ns,
                      const ls_advice_t *a, const char *model, uint32_t slow_ms);
/* detail_json: a JSON object text (e.g. "{\"pid\":12}") or NULL for {} */
size_t ls_json_event(char *out, size_t cap, const char *source, uint64_t t_ns,
                     const char *kind, const char *detail_json, int synthetic);
size_t ls_json_metrics(char *out, size_t cap, const char *source, uint64_t t_ns,
                       const ls_metrics_view_t *m);
size_t ls_json_track(char *out, size_t cap, const char *source, const lsp_track_t *t,
                     uint64_t overlap_mm);
/* One trace-ring record (exporter). ring = ring name ("cycles", "ticks", ...). */
size_t ls_json_trace(char *out, size_t cap, const char *source, const char *ring,
                     const ls_trace_t *r);

/* Decoded trace records (bench stream; identical from exporter and devsim).
 * cycle: LS_TR_CYCLE layout (ls_proto.h); truth: LS_TR_TRUTH (plant);
 * vevent: LS_TR_EVENT with vital LS_EV_* codes. Return 0 on overflow. */
size_t ls_json_cycle(char *out, size_t cap, const char *source, const ls_trace_t *r);
size_t ls_json_truth_rec(char *out, size_t cap, const char *source, const ls_trace_t *r);
size_t ls_json_tick(char *out, size_t cap, const char *source, const ls_trace_t *r);
size_t ls_json_vevent(char *out, size_t cap, const char *source, const char *ring, const ls_trace_t *r);

/* Parse a POST /input body such as {"power_notch":2,"service_brake":0,"acknowledge":1}.
 * Missing keys keep the values already in *in. Returns 0 on success, -1 if
 * no recognised key was found or a value is out of range. */
int ls_json_parse_driver_input(const char *body, size_t len, ls_driver_input_t *in);

/* Escape `s` into a JSON string body (no quotes). Returns length or 0 on overflow. */
size_t ls_json_escape(char *out, size_t cap, const char *s);

#endif
