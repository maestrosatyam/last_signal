/* LAST SIGNAL — lsrun: launcher + restart supervisor (QNX 8.0, secpol type launcher_t).
 *
 * Starts the processes listed in a plan file, in order, each through
 *     on -T <secpol type> -p <prio><f|r> <bin> <args...>
 * (QNX `on` utility: -T type, -p priority[policy]; docs utilities/o/on.html),
 * waits for each one's readiness path (e.g. /dev/odo, /dev/name/local/...),
 * then supervises its children with waitpid():
 *   - restart=yes entries (dmi, das): on death, post a "kill" event (signal or
 *     exit status), wait --restart-ms (default 2000, fixed and logged), respawn,
 *     post a "restart" event with the measured down time.
 *   - restart=no entries (vital path): post an event and DO NOT restart; the
 *     vital watchdog (vitalwd) is responsible for the safe state.
 * Events go to the event board /ls_evb_lsrun, read by the dmi.
 *
 * HAM: the QNX 8.0 docs include HAM (utilities/h/ham.html, libham
 * ham_attach/ham_condition/ham_action_restart). This file implements the
 * documented FALLBACK (launcher-owned restart via waitpid) because it can be
 * tested without the SDK; target/image/ham.txt describes the HAM variant.
 * Whichever runs is named in the restart event ("by":"lsrun").
 *
 * NOTE (to verify on target): whether `on` execs the program in place (same
 * pid) or spawns it and waits. Either way waitpid() on the `on` pid reports
 * the death; the reported pid is the one lsrun spawned.
 *
 * Plan file format (one process per line, '#' comments):
 *   name  type  prio  policy(f|r)  restart(yes|no)  ready(path|-)  bin  [args...]
 * `@BIN@`, `@WEB@`, `@SOURCE@`, `@TRACK@`, `@SCENARIO@`, `@SEED@` are substituted.
 *
 * usage: lsrun --plan FILE [--bin DIR] [--web DIR] [--source L] [--track F]
 *              [--scenario S] [--seed N] [--restart-ms N] [--no-secpol] [--dry-run]
 */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <inttypes.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "../common/ls_rt.h"
#include "../common/ls_time.h"
#include "../dmi/ls_evboard.h"

extern char **environ;

#define MAX_PROCS 16
#define MAX_ARGS  24

typedef struct {
    char name[24], type[32], policy, ready[128];
    int prio, restart;
    char *argv[MAX_ARGS];      /* program + args (substituted) */
    int argc;
    pid_t pid;
    uint32_t restarts;
    uint64_t t_death_ns;
    int pending;               /* waiting for restart */
} proc_t;

static proc_t g_p[MAX_PROCS];
static int g_n;
static ls_evboard_t *g_evb;
static int g_secpol = 1, g_dry;
static volatile sig_atomic_t g_stop;
static const char *g_bin = "/data/lastsignal/bin", *g_web = "/data/lastsignal/web",
                  *g_source = "qnx-qemu", *g_track = "/data/lastsignal/tracks/approach.txt",
                  *g_scenario = "approach", *g_seed = "1";

static void on_sig(int s) { (void)s; g_stop = 1; }

static void post(uint32_t code, const char *kind, pid_t pid, int64_t arg, uint32_t restarts, const char *det) {
    if (g_evb) ls_evb_post(g_evb, code, kind, ls_now_ns(), pid, arg, restarts, det);
    printf("lsrun: %s %s\n", kind, det);
    fflush(stdout);
}

static char *subst(const char *s) {
    static const struct { const char *k; const char **v; } m[] = {
        {"@BIN@", &g_bin}, {"@WEB@", &g_web}, {"@SOURCE@", &g_source},
        {"@TRACK@", &g_track}, {"@SCENARIO@", &g_scenario}, {"@SEED@", &g_seed}};
    char out[512]; size_t o = 0;
    while (*s && o < sizeof out - 1) {
        int hit = 0;
        for (size_t i = 0; i < sizeof m / sizeof m[0]; i++) {
            size_t kl = strlen(m[i].k);
            if (strncmp(s, m[i].k, kl) == 0) {
                o += (size_t)snprintf(out + o, sizeof out - o, "%s", *m[i].v);
                if (o >= sizeof out) o = sizeof out - 1;
                s += kl; hit = 1; break;
            }
        }
        if (!hit) out[o++] = *s++;
    }
    out[o] = 0;
    return strdup(out);
}

static int load_plan(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) { perror(path); return -1; }
    char line[1024];
    int ln = 0;
    while (fgets(line, sizeof line, f) && g_n < MAX_PROCS) {
        ln++;
        char *h = strchr(line, '#'); if (h) *h = 0;
        char *tok[MAX_ARGS + 6]; int nt = 0;
        for (char *t = strtok(line, " \t\r\n"); t && nt < MAX_ARGS + 6; t = strtok(NULL, " \t\r\n")) tok[nt++] = t;
        if (nt == 0) continue;
        if (nt < 7) { fprintf(stderr, "lsrun: %s:%d: need >= 7 fields\n", path, ln); fclose(f); return -1; }
        proc_t *p = &g_p[g_n++];
        memset(p, 0, sizeof *p);
        snprintf(p->name, sizeof p->name, "%s", tok[0]);
        snprintf(p->type, sizeof p->type, "%s", tok[1]);
        p->prio = atoi(tok[2]);
        p->policy = tok[3][0] == 'f' ? 'f' : 'r';
        p->restart = strcmp(tok[4], "yes") == 0;
        snprintf(p->ready, sizeof p->ready, "%s", strcmp(tok[5], "-") ? tok[5] : "");
        for (int i = 6; i < nt && p->argc < MAX_ARGS - 1; i++) p->argv[p->argc++] = subst(tok[i]);
        p->argv[p->argc] = NULL;
        if (p->prio < 1 || p->prio > 63) { fprintf(stderr, "lsrun: %s:%d: prio 1..63\n", path, ln); fclose(f); return -1; }
    }
    fclose(f);
    return 0;
}

static pid_t spawn_one(proc_t *p) {
    char *av[MAX_ARGS + 8]; int n = 0;
    char prio[16];
    snprintf(prio, sizeof prio, "%d%c", p->prio, p->policy);
    av[n++] = "on";
    if (g_secpol) { av[n++] = "-T"; av[n++] = p->type; }
    av[n++] = "-p"; av[n++] = prio;
    for (int i = 0; i < p->argc; i++) av[n++] = p->argv[i];
    av[n] = NULL;
    printf("lsrun: start %-9s:", p->name);
    for (int i = 0; i < n; i++) printf(" %s", av[i]);
    printf("\n");
    fflush(stdout);
    if (g_dry) return 0;
    pid_t pid;
    int rc = posix_spawnp(&pid, "on", NULL, NULL, av, environ);
    if (rc) { fprintf(stderr, "lsrun: spawn %s: %s\n", p->name, strerror(rc)); return -1; }
    return pid;
}

/* Readiness = the path is registered in the process manager's pathname space.
 * We look it up under /proc/mount (served by procnto) instead of stat()ing the
 * path itself: stat("/dev/brake") sends _IO_CONNECT to the brake's channel,
 * which secpol (lastsignal.policy) deliberately does not grant launcher_t.
 * Falls back to stat(path) where /proc/mount is unavailable. */
static int path_registered(const char *path) {
    struct stat sb;
    char pm[160];
    snprintf(pm, sizeof pm, "/proc/mount%s", path);
    if (stat(pm, &sb) == 0) return 1;
    if (stat("/proc/mount", &sb) == 0) return 0;
    return stat(path, &sb) == 0;
}

static int wait_ready(const proc_t *p, double timeout_s) {
    if (!p->ready[0] || g_dry) return 0;
    uint64_t t0 = ls_mono_ns();
    while (!path_registered(p->ready)) {
        if (ls_mono_ns() - t0 > (uint64_t)(timeout_s * 1e9)) return -1;
        struct timespec ts = {0, 20000000};
        nanosleep(&ts, NULL);
    }
    return 0;
}

int main(int argc, char **argv) {
    const char *plan = NULL;
    unsigned restart_ms = 2000;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--plan") && v) { plan = v; i++; }
        else if (!strcmp(a, "--bin") && v) { g_bin = v; i++; }
        else if (!strcmp(a, "--web") && v) { g_web = v; i++; }
        else if (!strcmp(a, "--source") && v) { g_source = v; i++; }
        else if (!strcmp(a, "--track") && v) { g_track = v; i++; }
        else if (!strcmp(a, "--scenario") && v) { g_scenario = v; i++; }
        else if (!strcmp(a, "--seed") && v) { g_seed = v; i++; }
        else if (!strcmp(a, "--restart-ms") && v) { restart_ms = (unsigned)atoi(v); i++; }
        else if (!strcmp(a, "--no-secpol")) g_secpol = 0;
        else if (!strcmp(a, "--dry-run")) g_dry = 1;
        else { fprintf(stderr, "usage: lsrun --plan F [--bin D] [--web D] [--source L] [--track F] "
                               "[--scenario S] [--seed N] [--restart-ms N] [--no-secpol] [--dry-run]\n"); return 2; }
    }
    if (!plan || load_plan(plan) != 0) return 2;
    signal(SIGTERM, on_sig); signal(SIGINT, on_sig);
    if (!g_secpol) printf("lsrun: WARNING --no-secpol: processes start WITHOUT secpol types\n");
    if (!g_dry) {
        char nm[32];
        snprintf(nm, sizeof nm, LS_EVB_FMT, "lsrun");
        g_evb = ls_rt_shm_create(nm, sizeof(ls_evboard_t));
        if (g_evb) ls_evb_init(g_evb, ls_rt_boot_nonce());
    }
    for (int i = 0; i < g_n; i++) {
        proc_t *p = &g_p[i];
        p->pid = spawn_one(p);
        if (p->pid < 0) { fprintf(stderr, "lsrun: FATAL could not start %s\n", p->name); return 1; }
        if (wait_ready(p, 5.0) != 0) { fprintf(stderr, "lsrun: FATAL %s not ready (%s)\n", p->name, p->ready); return 1; }
        char det[160];
        snprintf(det, sizeof det, "{\"proc\":\"%.32s\",\"pid\":%d,\"type\":\"%.32s\",\"prio\":\"%d%c\"}",
                 p->name, (int)p->pid, g_secpol ? p->type : "none", p->prio, p->policy);
        post(LS_EVB_START, "start", p->pid, 0, 0, det);
    }
    if (g_dry) return 0;

    while (!g_stop) {
        int st;
        pid_t pid = waitpid(-1, &st, WNOHANG);
        uint64_t now = ls_mono_ns();
        if (pid > 0) {
            for (int i = 0; i < g_n; i++) if (g_p[i].pid == pid) {
                proc_t *p = &g_p[i];
                char det[200];
                int sig = WIFSIGNALED(st) ? WTERMSIG(st) : 0;
                snprintf(det, sizeof det, "{\"proc\":\"%.32s\",\"pid\":%d,\"signal\":%d,\"exit\":%d,\"restart\":%s}",
                         p->name, (int)pid, sig, WIFEXITED(st) ? WEXITSTATUS(st) : -1, p->restart ? "true" : "false");
                post(LS_EVB_KILL, sig ? "kill" : "exit", pid, sig, p->restarts, det);
                p->pid = 0;
                p->t_death_ns = now;
                p->pending = p->restart;
            }
        }
        for (int i = 0; i < g_n; i++) {
            proc_t *p = &g_p[i];
            if (!p->pending || now - p->t_death_ns < (uint64_t)restart_ms * 1000000ull) continue;
            p->pending = 0;
            p->pid = spawn_one(p);
            if (p->pid > 0) {
                p->restarts++;
                char det[200];
                snprintf(det, sizeof det, "{\"proc\":\"%.32s\",\"pid\":%d,\"restarts\":%u,\"down_ms\":%.1f,"
                         "\"restart_delay_ms\":%u,\"by\":\"lsrun\"}", p->name, (int)p->pid, p->restarts,
                         (double)(ls_mono_ns() - p->t_death_ns) / 1e6, restart_ms);
                post(LS_EVB_RESTART, "restart", p->pid, 0, p->restarts, det);
            }
        }
        struct timespec ts = {0, 10000000};   /* 10 ms supervision tick (non-vital) */
        nanosleep(&ts, NULL);
    }
    printf("lsrun: stopping children\n");
    for (int i = g_n - 1; i >= 0; i--) if (g_p[i].pid > 0) kill(g_p[i].pid, SIGTERM);
    return 0;
}
