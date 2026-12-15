/* loop.c - the 50 ms supervision loop.
 *   -m iso  (default) publish status to shared memory; never wait on the display
 *   -m seq  "legacy" sequential loop: also MsgSend()s each frame to the display
 *           and waits for its reply
 * Usage: loop [-m iso|seq] [-n cycles] [-p prio] [-v]   (defaults iso, 600, 50)
 * Verified on QNX 8.0 on QEMU x86_64, 2026-12-15 (see ../index.md). */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/dispatch.h>
#include "cl_proto.h"

static int cmp64(const void *a, const void *b)
{
    int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return (x > y) - (x < y);
}

int main(int argc, char **argv)
{
    int prio = 50, seq_mode = 0, verbose = 0, opt;
    long ncycles = 600;
    while ((opt = getopt(argc, argv, "m:n:p:v")) != -1) {
        if (opt == 'm') seq_mode = (strcmp(optarg, "seq") == 0);
        else if (opt == 'n') ncycles = atol(optarg);
        else if (opt == 'p') prio = atoi(optarg);
        else if (opt == 'v') verbose = 1;
    }
    const char *mode = seq_mode ? "seq" : "iso";
    struct sched_param sp = { .sched_priority = prio };
    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != EOK)
        fprintf(stderr, "loop: cannot set FIFO %d (run as root)\n", prio);

    int fd = open(CL_ODO_PATH, O_RDWR);
    if (fd == -1) { perror("loop: open " CL_ODO_PATH); return EXIT_FAILURE; }

    /* Status for the display: shared memory, so the display can never block us. */
    int sfd = shm_open(CL_SHM_NAME, O_RDWR | O_CREAT, 0644);
    ftruncate(sfd, sizeof(cl_status_t));
    cl_status_t *st = mmap(NULL, sizeof *st, PROT_READ | PROT_WRITE, MAP_SHARED, sfd, 0);
    if (st == MAP_FAILED) { perror("loop: mmap"); return EXIT_FAILURE; }
    memset(st, 0, sizeof *st);
    memcpy(st->mode, mode, 4);

    int dcoid = -1;
    if (seq_mode && (dcoid = name_open(CL_DISPLAY_NAME, 0)) == -1) {
        perror("loop: name_open " CL_DISPLAY_NAME " (start 'display -m server' first)");
        return EXIT_FAILURE;
    }

    /* 50 ms timer that delivers a pulse, at our priority, to our own channel. */
    int chid = ChannelCreate(0);
    int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, coid, prio, CL_PULSE_CYCLE, 0);
    timer_t tid;
    timer_create(CLOCK_MONOTONIC, &ev, &tid);
    int64_t *late = calloc((size_t)ncycles, sizeof *late);
    uint64_t t0 = cl_now_ns();
    struct itimerspec its = {
        .it_value    = { (time_t)((t0 + CL_PERIOD_NS) / 1000000000ULL), (long)((t0 + CL_PERIOD_NS) % 1000000000ULL) },
        .it_interval = { 0, CL_PERIOD_NS },
    };
    timer_settime(tid, TIMER_ABSTIME, &its, NULL);

    long done = 0, slot_prev = 0, missed = 0;
    uint64_t t_prev = t0, max_gap = 0;
    int64_t max_late = 0;
    cl_odo_t od = {0};
    struct _pulse p;
    while (slot_prev < ncycles) {
        MsgReceivePulse(chid, &p, sizeof p, NULL);
        uint64_t t = cl_now_ns();
        long slot = (long)((t - t0) / CL_PERIOD_NS);          /* latest cycle that is due */
        if (slot <= slot_prev) continue;                      /* stale queued pulse       */
        missed += slot - slot_prev - 1;                       /* cycles we never ran      */
        int64_t l = (int64_t)(t - (t0 + (uint64_t)slot * CL_PERIOD_NS));
        slot_prev = slot;
        if (t - t_prev > max_gap) max_gap = t - t_prev;
        t_prev = t;
        late[done++] = l;
        if (l > max_late) max_late = l;

        /* The supervision work: read the odometer (message passing). */
        if (devctl(fd, DCMD_CL_ODO_GET, &od, sizeof od, NULL) != EOK)
            fprintf(stderr, "loop: devctl failed\n");

        if (seq_mode && dcoid != -1) {     /* legacy design: wait for the display */
            cl_frame_t f = { CL_MSG_FRAME, 0, (uint32_t)slot, od.ticks, l };
            if (MsgSend(dcoid, &f, sizeof f, NULL, 0) == -1) {
                perror("loop: display gone");
                dcoid = -1;
            }
        }

        st->seq++;                                         /* seqlock: begin write */
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        st->cycle = (uint32_t)slot; st->late_ns = l; st->max_late_ns = max_late;
        st->ticks = od.ticks; st->gaps = od.gaps; st->missed = (uint32_t)missed;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        st->seq++;                                         /* seqlock: end write   */

        if (verbose && slot % 20 == 0)
            printf("loop[%s] cycle %ld late %.2f ms\n", mode, slot, l / 1e6);
    }

    qsort(late, (size_t)done, sizeof *late, cmp64);
    printf("loop[%s]: cycles=%ld missed=%ld late_p50=%.2f ms late_p99=%.2f ms "
           "late_max=%.2f ms max_gap=%.1f ms\n", mode, done, missed,
           late[done / 2] / 1e6, late[(done * 99) / 100] / 1e6, max_late / 1e6, max_gap / 1e6);
    printf("loop[%s]: odo ticks=%llu gaps=%llu\n", mode,
           (unsigned long long)od.ticks, (unsigned long long)od.gaps);
    return EXIT_SUCCESS;
}
