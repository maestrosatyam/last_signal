/* LAST SIGNAL — small POSIX runtime helpers shared by the target processes.
 * Portable (POSIX.1-2008); builds on QNX 8.0 and on the host.
 * Failures are reported loudly to stderr; callers decide whether to continue. */
#ifndef LS_RT_H
#define LS_RT_H

#include <stddef.h>
#include <stdint.h>

#include "ls_proto.h"
#include "ls_ring.h"

/* SCHED_FIFO at prio for the calling thread. Returns 0 or errno. */
int   ls_rt_set_fifo(int prio);
/* mlockall(MCL_CURRENT|MCL_FUTURE). On QNX needs PROCMGR_AID_MEM_LOCK.
 * Returns 0 or errno (warning printed). */
int   ls_rt_lock_memory(void);
/* Create (O_CREAT|O_RDWR, 0660), size and map a shared-memory object.
 * Returns the mapping or NULL (errno set). */
void *ls_rt_shm_create(const char *name, size_t bytes);
/* Open and map an existing object read-write (or read-only if ro). */
void *ls_rt_shm_open(const char *name, size_t bytes, int ro);
/* Create + init a trace ring "/ls_ring_<suffix>". NULL on failure. */
ls_ring_t *ls_rt_ring_create(const char *suffix, uint32_t capacity, uint64_t nonce);
/* Per-boot-of-sender nonce: monotonic ns ^ pid ^ realtime ns. Never 0. */
uint64_t ls_rt_boot_nonce(void);
/* First absolute CLOCK_MONOTONIC expiry >= now + offset_ns, rounded UP to a
 * multiple of the clock resolution so timer_settime() does not round each
 * slot (review m6). Returns 0, or -1 if period_ns is not a multiple of the
 * resolution (caller fails loudly). */
int   ls_rt_aligned_start(uint64_t offset_ns, uint64_t period_ns, uint64_t *t0_out);
/* Rate error of ls_now_ns() against CLOCK_MONOTONIC measured over window_ns
 * (blocking sleep; start-up only), in parts per million (review m7). */
int64_t ls_rt_clock_ppm(uint64_t window_ns);
/* Convenience: push a trace record, never blocks (no-op if r is NULL). */
void  ls_rt_trace(ls_ring_t *r, uint16_t kind, uint16_t src, uint32_t seq, uint64_t t_ns,
                  int64_t a0, int64_t a1, int64_t a2,
                  int32_t b0, int32_t b1, int32_t b2, int32_t b3, uint64_t rsvd);

#endif /* LS_RT_H */
