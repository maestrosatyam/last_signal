/* LAST SIGNAL — non-vital event board: one writer, any number of readers,
 * overwrite-oldest, in shared memory ("/ls_evb_<name>"). Portable C11 with GCC
 * __atomic builtins (header-only, host-testable).
 *
 * Used by the non-vital platform processes (das, lsrun) to tell the dmi about
 * "denied", "kill", "restart", "das_slow" events. Unlike the SPSC trace rings
 * (target/common/ls_ring.h, drained by the exporter), readers here never
 * affect the writer and several readers may watch the same board; a slow
 * reader simply loses the oldest events (counted).
 *
 * Each slot is protected by its own seqlock (ls_seqlock.h); the slot's
 * `index` identifies which event it holds, so a reader detects overwrites. */
#ifndef LS_EVBOARD_H
#define LS_EVBOARD_H

#include <stdint.h>
#include <string.h>

#include "../common/ls_seqlock.h"

#define LS_EVB_MAGIC  0x4C534542u   /* 'LSEB' */
#define LS_EVB_SLOTS  64u
#define LS_EVB_FMT    "/ls_evb_%s"

/* Platform event codes (event board + platform LS_TR_EVENT a[0]); distinct
 * from the vital LS_EV_* codes in ls_proto.h. */
enum { LS_EVB_DENIED = 101, LS_EVB_KILL = 102, LS_EVB_RESTART = 103, LS_EVB_DAS_SLOW = 104,
       LS_EVB_START = 105 };

typedef struct {
    volatile uint32_t seq;          /* seqlock */
    uint32_t code;                  /* LS_EV_* */
    uint64_t index;                 /* event number (0-based) held in this slot */
    uint64_t t_ns;
    int64_t  pid, arg;              /* arg: errno / signal / exit status */
    uint32_t restarts, rsvd;
    char     kind[16];              /* JSON event kind, e.g. "denied" */
    char     detail[160];           /* JSON object text */
} ls_evb_slot_t;

typedef struct {
    uint32_t magic, version;
    uint64_t nonce;                 /* writer boot nonce */
    uint64_t head;                  /* events ever written (release-published) */
    uint8_t  pad[40];
    ls_evb_slot_t slot[LS_EVB_SLOTS];
} ls_evboard_t;

#define LS_EVB_SLOT_OFF offsetof(ls_evb_slot_t, code)
#define LS_EVB_SLOT_LEN (sizeof(ls_evb_slot_t) - LS_EVB_SLOT_OFF)

static inline void ls_evb_init(ls_evboard_t *b, uint64_t nonce) {
    __atomic_store_n(&b->magic, 0u, __ATOMIC_RELAXED);
    memset((char *)b + sizeof b->magic, 0, sizeof *b - sizeof b->magic);
    b->version = 1;
    b->nonce = nonce;
    __atomic_store_n(&b->magic, LS_EVB_MAGIC, __ATOMIC_RELEASE);
}

/* Writer (single thread). Never blocks. */
static inline void ls_evb_post(ls_evboard_t *b, uint32_t code, const char *kind, uint64_t t_ns,
                               int64_t pid, int64_t arg, uint32_t restarts, const char *detail) {
    const uint64_t i = b->head;
    ls_evb_slot_t tmp;
    memset(&tmp, 0, sizeof tmp);
    tmp.code = code; tmp.index = i; tmp.t_ns = t_ns; tmp.pid = pid; tmp.arg = arg;
    tmp.restarts = restarts;
    strncpy(tmp.kind, kind ? kind : "", sizeof tmp.kind - 1);
    strncpy(tmp.detail, detail && *detail ? detail : "{}", sizeof tmp.detail - 1);
    ls_evb_slot_t *s = &b->slot[i % LS_EVB_SLOTS];
    ls_seq_write(&s->seq, (char *)s + LS_EVB_SLOT_OFF, (const char *)&tmp + LS_EVB_SLOT_OFF,
                 LS_EVB_SLOT_LEN);
    __atomic_store_n(&b->head, i + 1u, __ATOMIC_RELEASE);
}

typedef struct { uint64_t next; uint64_t nonce; uint64_t lost; } ls_evb_reader_t;

/* Reader: fetch the next event. Returns 1 with *out filled, 0 if none.
 * Detects a writer restart (nonce change) and resynchronises to its start. */
static inline int ls_evb_next(const ls_evboard_t *b, ls_evb_reader_t *r, ls_evb_slot_t *out) {
    if (__atomic_load_n(&b->magic, __ATOMIC_ACQUIRE) != LS_EVB_MAGIC) return 0;
    if (b->nonce != r->nonce) { r->nonce = b->nonce; r->next = 0; }
    for (int tries = 0; tries < 4; tries++) {
        const uint64_t head = __atomic_load_n(&b->head, __ATOMIC_ACQUIRE);
        if (r->next >= head) return 0;
        if (head - r->next > LS_EVB_SLOTS) {          /* overwritten before we read them */
            r->lost += head - LS_EVB_SLOTS - r->next;
            r->next = head - LS_EVB_SLOTS;
        }
        const ls_evb_slot_t *s = &b->slot[r->next % LS_EVB_SLOTS];
        if (ls_seq_try_read(&s->seq, (char *)out + LS_EVB_SLOT_OFF, (const char *)s + LS_EVB_SLOT_OFF,
                            LS_EVB_SLOT_LEN) == 0 && out->index == r->next) {
            out->seq = 0;
            out->kind[sizeof out->kind - 1] = 0;
            out->detail[sizeof out->detail - 1] = 0;
            r->next++;
            return 1;
        }
        /* raced with the writer or overwritten: retry (bounded) */
    }
    return 0;
}

#endif
