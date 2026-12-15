/* Host test helper: create ring "/ls_ring_<name>" (capacity 64) and push
 * records: 20 cycles, then 100 truth records without a consumer (overflow ->
 * drops), then wait for the exporter to drain. usage: producer NAME */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "../common/ls_ring.h"
#include "../common/ls_rt.h"
int main(int argc, char **argv) {
    if (argc < 2) return 2;
    ls_ring_t *r = ls_rt_ring_create(argv[1], 64, 1234);
    if (!r) return 1;
    for (int i = 0; i < 20; i++)
        ls_rt_trace(r, LS_TR_CYCLE, LS_SRC_ENFORCER, (uint32_t)i, 1000u + (uint64_t)i, 5000, 2500000 + i, 0,
                    30000, 1, 0, 100, 0);
    struct timespec ts = {1, 500000000};
    nanosleep(&ts, NULL);                 /* exporter attaches (<=1 s retry) and drains */
    for (int i = 0; i < 100; i++)
        ls_rt_trace(r, LS_TR_TRUTH, LS_SRC_PLANT, (uint32_t)i, 2000u + (uint64_t)i, 3100000 + i, i, 0,
                    33333, 0, 0, 2, 4300000);
    printf("producer: drops=%llu\n", (unsigned long long)ls_ring_drops(r));
    ts.tv_sec = 2; ts.tv_nsec = 0;
    nanosleep(&ts, NULL);
    return 0;
}
