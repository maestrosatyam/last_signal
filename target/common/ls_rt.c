/* LAST SIGNAL — POSIX runtime helpers. See ls_rt.h. */
#include "ls_rt.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "ls_time.h"

int ls_rt_set_fifo(int prio)
{
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = prio;
    int rc = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    if (rc != 0)
        fprintf(stderr, "ls_rt: pthread_setschedparam(SCHED_FIFO, %d) failed: %s\n",
                prio, strerror(rc));
    return rc;
}

int ls_rt_lock_memory(void)
{
    if (mlockall(MCL_CURRENT | MCL_FUTURE) != 0) {
        int e = errno;
        fprintf(stderr, "ls_rt: mlockall failed: %s (continuing; page faults possible)\n",
                strerror(e));
        return e;
    }
    return 0;
}

static void *map_fd(int fd, size_t bytes, int ro)
{
    void *p = mmap(NULL, bytes, ro ? PROT_READ : (PROT_READ | PROT_WRITE), MAP_SHARED, fd, 0);
    int e = errno;
    close(fd);
    if (p == MAP_FAILED) { errno = e; return NULL; }
    return p;
}

void *ls_rt_shm_create(const char *name, size_t bytes)
{
    int fd = shm_open(name, O_CREAT | O_RDWR, 0660);
    if (fd < 0) {
        fprintf(stderr, "ls_rt: shm_open(%s) failed: %s\n", name, strerror(errno));
        return NULL;
    }
    if (ftruncate(fd, (off_t)bytes) != 0) {
        int e = errno;
        fprintf(stderr, "ls_rt: ftruncate(%s, %zu) failed: %s\n", name, bytes, strerror(e));
        close(fd);
        errno = e;
        return NULL;
    }
    void *p = map_fd(fd, bytes, 0);
    if (!p) fprintf(stderr, "ls_rt: mmap(%s) failed: %s\n", name, strerror(errno));
    return p;
}

void *ls_rt_shm_open(const char *name, size_t bytes, int ro)
{
    int fd = shm_open(name, ro ? O_RDONLY : O_RDWR, 0);
    if (fd < 0) return NULL;
    return map_fd(fd, bytes, ro);
}

ls_ring_t *ls_rt_ring_create(const char *suffix, uint32_t capacity, uint64_t nonce)
{
    char name[64];
    snprintf(name, sizeof name, LS_SHM_RING_FMT, suffix);
    ls_ring_t *r = ls_rt_shm_create(name, ls_ring_bytes(capacity));
    if (!r) return NULL;
    if (ls_ring_init(r, capacity, nonce) != 0) {
        fprintf(stderr, "ls_rt: ring %s: bad capacity %u\n", name, capacity);
        munmap(r, ls_ring_bytes(capacity));
        return NULL;
    }
    return r;
}

uint64_t ls_rt_boot_nonce(void)
{
    struct timespec rt;
    clock_gettime(CLOCK_REALTIME, &rt);
    uint64_t n = ls_now_ns() ^ ((uint64_t)getpid() << 32) ^
                 ((uint64_t)rt.tv_sec * 1000000000ull + (uint64_t)rt.tv_nsec);
    return n ? n : 1u;
}

void ls_rt_trace(ls_ring_t *r, uint16_t kind, uint16_t src, uint32_t seq, uint64_t t_ns,
                 int64_t a0, int64_t a1, int64_t a2,
                 int32_t b0, int32_t b1, int32_t b2, int32_t b3, uint64_t rsvd)
{
    if (!r) return;
    ls_trace_t t;
    t.kind = kind; t.src = src; t.seq = seq; t.t_ns = t_ns;
    t.a[0] = a0; t.a[1] = a1; t.a[2] = a2;
    t.b[0] = b0; t.b[1] = b1; t.b[2] = b2; t.b[3] = b3;
    t.rsvd = rsvd;
    (void)ls_ring_push(r, &t);
}

int ls_rt_aligned_start(uint64_t offset_ns, uint64_t period_ns, uint64_t *t0_out)
{
    struct timespec r;
    uint64_t res = 1;
    if (clock_getres(CLOCK_MONOTONIC, &r) == 0) {
        res = (uint64_t)r.tv_sec * LS_NS_PER_S + (uint64_t)r.tv_nsec;
        if (res == 0) res = 1;
    }
    if (period_ns == 0 || period_ns % res != 0) {
        fprintf(stderr, "ls_rt: period %llu ns is not a multiple of the CLOCK_MONOTONIC "
                "resolution %llu ns\n", (unsigned long long)period_ns, (unsigned long long)res);
        return -1;
    }
    const uint64_t t = ls_mono_ns() + offset_ns;
    *t0_out = (t / res + 1u) * res;
    return 0;
}

int64_t ls_rt_clock_ppm(uint64_t window_ns)
{
    const uint64_t m0 = ls_mono_ns(), c0 = ls_now_ns();
    struct timespec ts = ls_ns_to_ts(window_ns);
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) { }
    const uint64_t m1 = ls_mono_ns(), c1 = ls_now_ns();
    const int64_t dm = (int64_t)(m1 - m0), dc = (int64_t)(c1 - c0);
    if (dm <= 0) return 0;
    return ((dc - dm) * 1000000) / dm;
}
