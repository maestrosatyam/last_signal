/* wheel.c - simulated axle sensor: one numbered pulse to /dev/odo every period.
 * Usage: wheel [-p prio] [-u period_us] [-t seconds]   (defaults 55, 2000, 25)
 * Verified on QNX 8.0 on QEMU x86_64, 2026-12-15 (see ../index.md). Labelled SIMULATED: no real wheel is involved. */
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "cl_proto.h"

int main(int argc, char **argv)
{
    int prio = 55, opt;
    long period_us = 2000, secs = 25;
    while ((opt = getopt(argc, argv, "p:u:t:")) != -1) {
        if (opt == 'p') prio = atoi(optarg);
        else if (opt == 'u') period_us = atol(optarg);
        else if (opt == 't') secs = atol(optarg);
    }
    struct sched_param sp = { .sched_priority = prio };
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);

    int fd = open(CL_ODO_PATH, O_RDWR);
    if (fd == -1) { perror("wheel: open " CL_ODO_PATH); return EXIT_FAILURE; }

    /* Periodic timer that delivers a pulse to our own channel. */
    int chid = ChannelCreate(0);
    int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, coid, prio, CL_PULSE_CYCLE, 0);
    timer_t tid;
    timer_create(CLOCK_MONOTONIC, &ev, &tid);
    struct itimerspec its = {
        .it_value    = { period_us / 1000000, (period_us % 1000000) * 1000 },
        .it_interval = { period_us / 1000000, (period_us % 1000000) * 1000 },
    };
    timer_settime(tid, 0, &its, NULL);

    uint32_t seq = 0;
    long n = secs * 1000000L / period_us;
    struct _pulse p;
    for (long i = 0; i < n; i++) {
        MsgReceivePulse(chid, &p, sizeof p, NULL);
        if (MsgSendPulse(fd, prio, CL_PULSE_TICK, (long)seq) == -1) {
            perror("wheel: MsgSendPulse"); return EXIT_FAILURE;
        }
        seq++;
    }
    printf("wheel: sent %u pulses (SIMULATED axle sensor)\n", seq);
    return EXIT_SUCCESS;
}
