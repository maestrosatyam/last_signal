/* LAST SIGNAL — stress: LABELLED load generator (interference for conditions A/B).
 *
 * N CPU-spinning threads at a fixed priority/policy, plus an optional IPC
 * storm (pairs of threads doing synchronous request/reply as fast as
 * possible: QNX MsgSend/MsgReceive/MsgReply on a private channel; pipes on
 * the host). Priorities 11..20 sit above dmi/das and below every vital
 * process (SPEC §1). Prints what it ran and iteration counts at exit.
 *
 * usage: stress [--threads 8] [--prio 15] [--policy rr|fifo] [--ipc-pairs 0]
 *               [--duration S] [--prio-spread]   (spread: thread i gets prio+i%10, capped 20)
 */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <inttypes.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#if defined(__QNX__)
#include <sys/neutrino.h>
#include <sys/netmgr.h>
#endif

#define MAX_THREADS 64

static atomic_int g_stop;
static uint64_t g_iter[MAX_THREADS];
static uint64_t g_ipc[MAX_THREADS];

typedef struct { int idx, prio, policy; int chid; int rfd, wfd; int rfd2, wfd2; } targ_t;

static void set_sched(int policy, int prio) {
    struct sched_param sp = { .sched_priority = prio };
    int rc = pthread_setschedparam(pthread_self(), policy, &sp);
    if (rc) fprintf(stderr, "stress: setschedparam(%d) failed: %s\n", prio, strerror(rc));
}

static void *spin(void *p) {
    targ_t *a = p;
    set_sched(a->policy, a->prio);
    volatile uint64_t x = 0;
    while (!atomic_load_explicit(&g_stop, memory_order_relaxed)) {
        for (int k = 0; k < 100000; k++) x += (uint64_t)k;
        g_iter[a->idx]++;
    }
    return NULL;
}

#if defined(__QNX__)
static void *ipc_server(void *p) {
    targ_t *a = p;
    set_sched(a->policy, a->prio);
    char m[64];
    while (!atomic_load_explicit(&g_stop, memory_order_relaxed)) {
        rcvid_t r = MsgReceive(a->chid, m, sizeof m, NULL);
        if (r > 0) MsgReply(r, 0, m, sizeof m);
        else if (r == -1 && errno != EINTR) break;
    }
    return NULL;
}
static void *ipc_client(void *p) {
    targ_t *a = p;
    set_sched(a->policy, a->prio);
    int coid = ConnectAttach(ND_LOCAL_NODE, 0, a->chid, _NTO_SIDE_CHANNEL, 0);
    if (coid == -1) { perror("stress: ConnectAttach"); return NULL; }
    char m[64] = {0}, r[64];
    while (!atomic_load_explicit(&g_stop, memory_order_relaxed)) {
        if (MsgSend(coid, m, sizeof m, r, sizeof r) == -1) break;
        g_ipc[a->idx]++;
    }
    ConnectDetach(coid);
    return NULL;
}
#else
static void *ipc_server(void *p) {
    targ_t *a = p;
    set_sched(a->policy, a->prio);
    char m[64];
    while (!atomic_load_explicit(&g_stop, memory_order_relaxed)) {
        if (read(a->rfd, m, sizeof m) <= 0) break;
        if (write(a->wfd2, m, sizeof m) <= 0) break;
    }
    return NULL;
}
static void *ipc_client(void *p) {
    targ_t *a = p;
    set_sched(a->policy, a->prio);
    char m[64] = {0};
    while (!atomic_load_explicit(&g_stop, memory_order_relaxed)) {
        if (write(a->wfd, m, sizeof m) <= 0) break;
        if (read(a->rfd2, m, sizeof m) <= 0) break;
        g_ipc[a->idx]++;
    }
    return NULL;
}
#endif

static void on_sig(int s) { (void)s; atomic_store(&g_stop, 1); }

int main(int argc, char **argv) {
    int n = 8, prio = 15, pairs = 0, spread = 0, policy = SCHED_RR;
    double duration = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--threads") && v) { n = atoi(v); i++; }
        else if (!strcmp(a, "--prio") && v) { prio = atoi(v); i++; }
        else if (!strcmp(a, "--policy") && v) { policy = strcmp(v, "fifo") ? SCHED_RR : SCHED_FIFO; i++; }
        else if (!strcmp(a, "--ipc-pairs") && v) { pairs = atoi(v); i++; }
        else if (!strcmp(a, "--duration") && v) { duration = atof(v); i++; }
        else if (!strcmp(a, "--prio-spread")) spread = 1;
        else { fprintf(stderr, "usage: stress [--threads N] [--prio P] [--policy rr|fifo] [--ipc-pairs K] [--duration S] [--prio-spread]\n"); return 2; }
    }
    if (n < 0) n = 0;
    if (n + 2 * pairs > MAX_THREADS) { fprintf(stderr, "stress: too many threads\n"); return 2; }
    signal(SIGTERM, on_sig); signal(SIGINT, on_sig);
    printf("stress: LOAD GENERATOR (labelled interference) threads=%d prio=%d%s policy=%s ipc_pairs=%d duration=%.1fs\n",
           n, prio, spread ? "+spread" : "", policy == SCHED_FIFO ? "fifo" : "rr", pairs, duration);
    fflush(stdout);
    /* The controlling thread must outrank its own spinners BEFORE creating them (prio <= 20) or the stop
     * timer is starved and the load never ends. 25 stays below every vital process. */
    {
        struct sched_param sp = { .sched_priority = 25 };
        int e = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
        if (e) fprintf(stderr, "stress: cannot raise controller to 25f (%s); duration may not be honoured\n", strerror(e));
    }
    pthread_t th[MAX_THREADS];
    targ_t args[MAX_THREADS];
    int nt = 0;
    for (int i = 0; i < n; i++, nt++) {
        int p = spread ? prio + i % 10 : prio;
        if (spread && p > 20) p = 20;
        args[nt] = (targ_t){ .idx = nt, .prio = p, .policy = policy };
        pthread_create(&th[nt], NULL, spin, &args[nt]);
    }
    for (int k = 0; k < pairs; k++) {
        targ_t base = { .prio = prio, .policy = policy };
#if defined(__QNX__)
        base.chid = ChannelCreate(_NTO_CHF_PRIVATE);
        if (base.chid == -1) { perror("stress: ChannelCreate"); break; }
#else
        int a1[2], a2[2];
        if (pipe(a1) || pipe(a2)) { perror("stress: pipe"); break; }
        base.rfd = a1[0]; base.wfd = a1[1]; base.rfd2 = a2[0]; base.wfd2 = a2[1];
#endif
        args[nt] = base; args[nt].idx = nt; pthread_create(&th[nt], NULL, ipc_server, &args[nt]); nt++;
        args[nt] = base; args[nt].idx = nt; pthread_create(&th[nt], NULL, ipc_client, &args[nt]); nt++;
    }
    if (duration > 0) {
        struct timespec ts = { (time_t)duration, (long)((duration - (double)(time_t)duration) * 1e9) };
        while (nanosleep(&ts, &ts) == -1 && errno == EINTR && !atomic_load(&g_stop)) {}
        atomic_store(&g_stop, 1);
    } else {
        while (!atomic_load(&g_stop)) pause();
    }
    uint64_t it = 0, ipc = 0;
    for (int i = 0; i < nt; i++) { it += g_iter[i]; ipc += g_ipc[i]; }
    /* IPC threads may be blocked in a peer call; do not join them (process exits). */
    printf("stress: stop spin_iterations=%" PRIu64 " ipc_roundtrips=%" PRIu64 "\n", it, ipc);
    return 0;
}
