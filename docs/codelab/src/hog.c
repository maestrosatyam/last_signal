/* hog.c - CPU load: one FIFO spinner per CPU for a fixed time, then exit.
 * Usage: hog [-p prio] [-t seconds]   (defaults 40, 10)
 * Priority 40 sits ABOVE the display (10) and BELOW the loop (50) and wheel (55).
 * Your shell is starved too while it runs; it always stops after -t seconds.
 * Verified on QNX 8.0 on QEMU x86_64, 2026-12-15 (see ../index.md). */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/syspage.h>
#include "cl_proto.h"

static int prio = 40;
static uint64_t until;

static void *spin(void *arg)
{
    (void)arg;
    struct sched_param sp = { .sched_priority = prio };
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    volatile uint64_t n = 0;
    while (cl_now_ns() < until) n++;
    return NULL;
}

int main(int argc, char **argv)
{
    long secs = 10;
    int opt;
    while ((opt = getopt(argc, argv, "p:t:")) != -1) {
        if (opt == 'p') prio = atoi(optarg);
        else if (opt == 't') secs = atol(optarg);
    }
    int ncpu = _syspage_ptr->num_cpu;
    printf("hog: %d spinner(s) at FIFO %d for %ld s\n", ncpu, prio, secs);
    fflush(stdout);
    until = cl_now_ns() + (uint64_t)secs * 1000000000ULL;
    pthread_t th[64];
    if (ncpu > 64) ncpu = 64;
    for (int i = 0; i < ncpu; i++) pthread_create(&th[i], NULL, spin, NULL);
    for (int i = 0; i < ncpu; i++) pthread_join(th[i], NULL);
    printf("hog: done\n");
    return EXIT_SUCCESS;
}
