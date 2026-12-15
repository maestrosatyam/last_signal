/* LAST SIGNAL — seqlock for one writer and any number of readers.
 * Portable C11 with GCC __atomic builtins (gcc and qcc are both GCC).
 *
 * The writer never waits. Readers retry if they observe an odd sequence or a
 * sequence change. IMPORTANT for real-time use: a higher-priority reader must
 * NOT spin on a lower-priority writer on the same CPU (the writer could be
 * preempted mid-update and the reader would livelock). Vital readers call
 * ls_seq_try_read() ONCE and keep their previous copy on failure.
 *
 * Data copies inside the critical section are plain memcpy; tearing is
 * detected by the sequence check, which is the standard seqlock practice.
 */
#ifndef LS_SEQLOCK_H
#define LS_SEQLOCK_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "ls_proto.h"

/* Writer: copy n bytes from src into dst, bracketed by *seq updates. */
static inline void ls_seq_write(volatile uint32_t *seq, void *dst, const void *src, size_t n)
{
    const uint32_t s = __atomic_load_n(seq, __ATOMIC_RELAXED);
    __atomic_store_n(seq, s + 1u, __ATOMIC_RELAXED);     /* odd: writer active */
    __atomic_thread_fence(__ATOMIC_RELEASE);
    memcpy(dst, src, n);
    __atomic_store_n(seq, s + 2u, __ATOMIC_RELEASE);     /* even: stable */
}

/* Reader: one attempt. Returns 0 if *dst holds a consistent copy, -1 if the
 * writer was active or raced (dst contents are then unspecified). */
static inline int ls_seq_try_read(const volatile uint32_t *seq, void *dst, const void *src, size_t n)
{
    const uint32_t s1 = __atomic_load_n(seq, __ATOMIC_ACQUIRE);
    if (s1 & 1u) return -1;
    memcpy(dst, src, n);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    const uint32_t s2 = __atomic_load_n(seq, __ATOMIC_RELAXED);
    return (s1 == s2) ? 0 : -1;
}

/* ls_status_t specialisation: the seqlock word is the first member; the
 * payload is everything after it. */
#define LS_STATUS_PAYLOAD_OFF offsetof(ls_status_t, version)
#define LS_STATUS_PAYLOAD_LEN (sizeof(ls_status_t) - LS_STATUS_PAYLOAD_OFF)

static inline void ls_status_publish(ls_status_t *shm, const ls_status_t *src)
{
    ls_seq_write(&shm->seqlock, (char *)shm + LS_STATUS_PAYLOAD_OFF,
                 (const char *)src + LS_STATUS_PAYLOAD_OFF, LS_STATUS_PAYLOAD_LEN);
}

static inline int ls_status_try_read(const ls_status_t *shm, ls_status_t *out)
{
    if (ls_seq_try_read(&shm->seqlock, (char *)out + LS_STATUS_PAYLOAD_OFF,
                        (const char *)shm + LS_STATUS_PAYLOAD_OFF, LS_STATUS_PAYLOAD_LEN) != 0)
        return -1;
    out->seqlock = 0;
    return 0;
}

#endif /* LS_SEQLOCK_H */
