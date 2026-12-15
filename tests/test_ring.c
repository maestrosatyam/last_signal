/* Host unit tests: SPSC trace ring (ls_ring.h) and seqlock (ls_seqlock.h). */
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include "ls_ring.h"
#include "ls_seqlock.h"
#include "ls_test.h"

static ls_ring_t *new_ring(uint32_t cap)
{
    void *mem = aligned_alloc(64, ls_ring_bytes(cap));
    memset(mem, 0xA5, ls_ring_bytes(cap));          /* garbage before init */
    CHECK_EQ(ls_ring_init(mem, cap, 42), 0);
    return mem;
}

static ls_trace_t rec(uint32_t seq)
{
    ls_trace_t t;
    memset(&t, 0, sizeof t);
    t.kind = LS_TR_EVENT; t.seq = seq; t.a[0] = (int64_t)seq * 3;
    return t;
}

static void test_init_validation(void)
{
    char buf[1024] __attribute__((aligned(64)));
    CHECK(ls_ring_init((ls_ring_t *)buf, 6, 1) != 0);     /* not a power of two */
    CHECK(ls_ring_init((ls_ring_t *)buf, 1, 1) != 0);
    memset(buf, 0, sizeof buf);
    CHECK(ls_ring_valid((ls_ring_t *)buf) != 0);           /* magic missing */
    ls_ring_t *r = new_ring(8);
    CHECK_EQ(ls_ring_valid(r), 0);
    CHECK_EQ(r->capacity, 8);
    CHECK_EQ(r->nonce, 42);
    CHECK_EQ(r->head, 0);
    CHECK_EQ(r->drops, 0);
    r->version = 99;
    CHECK(ls_ring_valid(r) != 0);
    free(r);
}

static void test_overflow_drops(void)
{
    ls_ring_t *r = new_ring(8);
    int stored = 0, dropped = 0;
    for (uint32_t i = 0; i < 11; i++) {
        ls_trace_t t = rec(i);
        if (ls_ring_push(r, &t) == 0) stored++; else dropped++;
    }
    CHECK_EQ(stored, 8);
    CHECK_EQ(dropped, 3);
    CHECK_EQ(ls_ring_drops(r), 3);
    CHECK_EQ(ls_ring_used(r), 8);
    /* the oldest 8 survive, in order (producer never overwrites unread data) */
    ls_trace_t out;
    for (uint32_t i = 0; i < 8; i++) {
        CHECK_EQ(ls_ring_pop(r, &out), 1);
        CHECK_EQ(out.seq, i);
        CHECK_EQ(out.a[0], (int64_t)i * 3);
    }
    CHECK_EQ(ls_ring_pop(r, &out), 0);
    /* space is reusable, drops are sticky */
    ls_trace_t t = rec(100);
    CHECK_EQ(ls_ring_push(r, &t), 0);
    CHECK_EQ(ls_ring_pop(r, &out), 1);
    CHECK_EQ(out.seq, 100);
    CHECK_EQ(ls_ring_drops(r), 3);
    free(r);
}

static void test_wraparound(void)
{
    ls_ring_t *r = new_ring(4);
    ls_trace_t out;
    int ok = 1;
    for (uint32_t i = 0; i < 1000; i++) {
        ls_trace_t t = rec(i);
        if (ls_ring_push(r, &t) != 0) ok = 0;
        if (ls_ring_pop(r, &out) != 1 || out.seq != i) ok = 0;
    }
    CHECK(ok);
    CHECK_EQ(ls_ring_drops(r), 0);
    free(r);
}

/* Concurrent producer/consumer: every record is either consumed in order or
 * counted as a drop — never lost silently, never duplicated. */
#define N_CONC 200000u
static void *producer(void *arg)
{
    ls_ring_t *r = arg;
    for (uint32_t i = 0; i < N_CONC; i++) { ls_trace_t t = rec(i); (void)ls_ring_push(r, &t); }
    return NULL;
}

static void test_concurrent_accounting(void)
{
    ls_ring_t *r = new_ring(64);
    pthread_t th;
    pthread_create(&th, NULL, producer, r);
    uint64_t got = 0; int64_t last = -1; int order_ok = 1;
    ls_trace_t out;
    for (;;) {
        if (ls_ring_pop(r, &out)) {
            if ((int64_t)out.seq <= last || out.a[0] != (int64_t)out.seq * 3) order_ok = 0;
            last = out.seq; got++;
        } else if (__atomic_load_n(&r->head, __ATOMIC_ACQUIRE) + ls_ring_drops(r) >= N_CONC &&
                   ls_ring_used(r) == 0) {
            break;
        }
    }
    pthread_join(th, NULL);
    CHECK(order_ok);
    CHECK_EQ(got + ls_ring_drops(r), N_CONC);
    free(r);
}

static void test_seqlock(void)
{
    ls_status_t shm, src, out;
    memset(&shm, 0, sizeof shm);
    memset(&src, 0, sizeof src);
    src.version = LS_PROTO_VERSION; src.cycle = 77; src.speed_mm_s = 1234;
    ls_status_publish(&shm, &src);
    CHECK_EQ(shm.seqlock, 2);
    CHECK_EQ(ls_status_try_read(&shm, &out), 0);
    CHECK_EQ(out.cycle, 77);
    CHECK_EQ(out.speed_mm_s, 1234);
    shm.seqlock = 3;                                      /* writer active */
    CHECK(ls_status_try_read(&shm, &out) != 0);
}

int main(void)
{
    LS_RUN(test_init_validation);
    LS_RUN(test_overflow_drops);
    LS_RUN(test_wraparound);
    LS_RUN(test_concurrent_accounting);
    LS_RUN(test_seqlock);
    LS_DONE("ring");
}
