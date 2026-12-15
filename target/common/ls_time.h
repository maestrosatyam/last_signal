/* LAST SIGNAL — monotonic time helpers. Portable C11 + POSIX.
 *
 * ls_now_ns():  the trace/timestamp clock. On QNX it is derived from
 *               ClockCycles() and SYSPAGE_ENTRY(qtime)->cycles_per_sec
 *               (x86_64: RDTSC, aarch64: CNTVCT_EL0), as required by SPEC §2.
 *               On the host it is clock_gettime(CLOCK_MONOTONIC).
 * ls_mono_ns(): clock_gettime(CLOCK_MONOTONIC) on both. Used only where we
 *               compare against a timer armed on CLOCK_MONOTONIC (cycle
 *               lateness), so the reference and the measurement share a clock.
 *
 * Never subtract host and target clocks (SPEC §2).
 */
#ifndef LS_TIME_H
#define LS_TIME_H

#include <stdint.h>
#include <time.h>

#if defined(__QNX__)
#include <sys/neutrino.h>
#include <sys/syspage.h>
#endif

#define LS_NS_PER_S  1000000000ull
#define LS_NS_PER_MS 1000000ull
#define LS_NS_PER_US 1000ull

static inline uint64_t ls_mono_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * LS_NS_PER_S + (uint64_t)ts.tv_nsec;
}

static inline uint64_t ls_now_ns(void)
{
#if defined(__QNX__)
    /* cycles_per_sec is fixed after boot; a benign race on first use just
     * computes the same value twice. Split the division so the product
     * cannot overflow 64 bits for any counter value below ~18 GHz. */
    static uint64_t cps;
    if (cps == 0) cps = SYSPAGE_ENTRY(qtime)->cycles_per_sec;
    const uint64_t c = ClockCycles();
    return (c / cps) * LS_NS_PER_S + ((c % cps) * LS_NS_PER_S) / cps;
#else
    return ls_mono_ns();
#endif
}

static inline struct timespec ls_ns_to_ts(uint64_t ns)
{
    struct timespec ts;
    ts.tv_sec = (time_t)(ns / LS_NS_PER_S);
    ts.tv_nsec = (long)(ns % LS_NS_PER_S);
    return ts;
}

#endif /* LS_TIME_H */
