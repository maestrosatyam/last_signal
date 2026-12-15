/* LAST SIGNAL — single-producer / single-consumer trace ring in shared memory.
 * Portable C11 with GCC __atomic builtins (gcc and qcc are both GCC).
 *
 * Layout (all offsets fixed, see static asserts):
 *   [0..63]    header written once by the producer at init (magic last)
 *   [64..127]  head + drops   — written by the producer only
 *   [128..191] tail           — written by the consumer only
 *   [192..]    capacity x 64-byte ls_trace_t records (capacity = power of 2)
 *
 * Rules:
 *   - The producer NEVER blocks and never waits for the consumer: when the
 *     ring is full the record is discarded and `drops` is incremented.
 *   - Exactly one producer thread and one consumer thread per ring. Processes
 *     that need several producers use several rings
 *     (LS_SHM_RING_FMT with e.g. "cycles", "ticks", "ev_enforcer", ...).
 *   - The producer creates/initialises the ring; the consumer validates
 *     magic/version/rec_size and watches `nonce` to detect a producer restart.
 *   - head/tail are free-running 64-bit counters (index = counter & mask).
 */
#ifndef LS_RING_H
#define LS_RING_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "ls_proto.h"

#define LS_RING_MAGIC   0x4C535247u  /* 'LSRG' */
#define LS_RING_DEFAULT_CAP 4096u    /* 4096 x 64 B = 256 KiB + 192 B header */

typedef struct {
    /* header, written once by the producer (magic is stored last) */
    uint32_t magic;
    uint32_t version;     /* LS_PROTO_VERSION */
    uint32_t rec_size;    /* sizeof(ls_trace_t) == 64 */
    uint32_t capacity;    /* power of two */
    uint64_t nonce;       /* producer boot nonce; changes when producer restarts */
    uint8_t  pad0[40];
    /* producer-owned cache line */
    uint64_t head;        /* records ever published */
    uint64_t drops;       /* records discarded because the ring was full */
    uint8_t  pad1[48];
    /* consumer-owned cache line */
    uint64_t tail;        /* records ever consumed */
    uint8_t  pad2[56];
    ls_trace_t rec[];     /* capacity records */
} ls_ring_t;

_Static_assert(offsetof(ls_ring_t, head) == 64, "ring head offset");
_Static_assert(offsetof(ls_ring_t, tail) == 128, "ring tail offset");
_Static_assert(offsetof(ls_ring_t, rec) == 192, "ring records offset");

static inline size_t ls_ring_bytes(uint32_t capacity)
{
    return sizeof(ls_ring_t) + (size_t)capacity * sizeof(ls_trace_t);
}

static inline int ls_ring_cap_ok(uint32_t capacity)
{
    return capacity >= 2u && (capacity & (capacity - 1u)) == 0u;
}

/* Producer: initialise a zero-or-garbage region of ls_ring_bytes(capacity).
 * Returns 0, or -1 if capacity is not a power of two >= 2. */
static inline int ls_ring_init(ls_ring_t *r, uint32_t capacity, uint64_t nonce)
{
    if (!ls_ring_cap_ok(capacity)) return -1;
    __atomic_store_n(&r->magic, 0u, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    memset((char *)r + sizeof r->magic, 0, sizeof(ls_ring_t) - sizeof r->magic);
    r->version = LS_PROTO_VERSION;
    r->rec_size = (uint32_t)sizeof(ls_trace_t);
    r->capacity = capacity;
    r->nonce = nonce;
    __atomic_store_n(&r->magic, LS_RING_MAGIC, __ATOMIC_RELEASE);
    return 0;
}

/* Consumer: check that a mapped ring is initialised and compatible. */
static inline int ls_ring_valid(const ls_ring_t *r)
{
    if (__atomic_load_n(&r->magic, __ATOMIC_ACQUIRE) != LS_RING_MAGIC) return -1;
    if (r->version != LS_PROTO_VERSION) return -2;
    if (r->rec_size != sizeof(ls_trace_t)) return -3;
    if (!ls_ring_cap_ok(r->capacity)) return -4;
    return 0;
}

/* Producer: publish one record. Never blocks. Returns 0 if stored,
 * -1 if the ring was full (record dropped, drops incremented). */
static inline int ls_ring_push(ls_ring_t *r, const ls_trace_t *rec)
{
    const uint64_t head = r->head;                       /* producer-owned */
    const uint64_t tail = __atomic_load_n(&r->tail, __ATOMIC_ACQUIRE);
    if (head - tail >= r->capacity) {
        __atomic_store_n(&r->drops, r->drops + 1u, __ATOMIC_RELAXED);
        return -1;
    }
    r->rec[head & (uint64_t)(r->capacity - 1u)] = *rec;
    __atomic_store_n(&r->head, head + 1u, __ATOMIC_RELEASE);
    return 0;
}

/* Consumer: take one record. Returns 1 if *out was filled, 0 if empty. */
static inline int ls_ring_pop(ls_ring_t *r, ls_trace_t *out)
{
    const uint64_t tail = r->tail;                       /* consumer-owned */
    const uint64_t head = __atomic_load_n(&r->head, __ATOMIC_ACQUIRE);
    if (tail == head) return 0;
    *out = r->rec[tail & (uint64_t)(r->capacity - 1u)];
    __atomic_store_n(&r->tail, tail + 1u, __ATOMIC_RELEASE);
    return 1;
}

static inline uint64_t ls_ring_drops(const ls_ring_t *r)
{
    return __atomic_load_n(&r->drops, __ATOMIC_RELAXED);
}

static inline uint64_t ls_ring_used(const ls_ring_t *r)
{
    return __atomic_load_n(&r->head, __ATOMIC_ACQUIRE) -
           __atomic_load_n(&r->tail, __ATOMIC_ACQUIRE);
}

#endif /* LS_RING_H */
