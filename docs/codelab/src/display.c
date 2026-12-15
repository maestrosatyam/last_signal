/* display.c - the non-vital driver display (low priority, killable).
 *   -m shm     (default) poll the loop's shared-memory status 5x per second
 *   -m server  register "cl_display" and serve the sequential loop's MsgSend()s
 * Verified on QNX 8.0 on QEMU x86_64, 2026-12-15 (see ../index.md). */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/dispatch.h>
#include "cl_proto.h"

static int run_shm(void)
{
    int fd;
    while ((fd = shm_open(CL_SHM_NAME, O_RDONLY, 0)) == -1) sleep(1);   /* wait for loop */
    const cl_status_t *st = mmap(NULL, sizeof *st, PROT_READ, MAP_SHARED, fd, 0);
    if (st == MAP_FAILED) { perror("display: mmap"); return EXIT_FAILURE; }
    for (;;) {
        cl_status_t s;
        uint32_t a;
        do {                                   /* seqlock read: retry if torn */
            a = st->seq;
            __atomic_thread_fence(__ATOMIC_SEQ_CST);
            s = *st;
            __atomic_thread_fence(__ATOMIC_SEQ_CST);
        } while ((a & 1) || a != st->seq);
        printf("display: cycle %5u  late %6.2f ms  max %6.2f ms  ticks %7llu  gaps %llu  missed %u\n",
               s.cycle, s.late_ns / 1e6, s.max_late_ns / 1e6,
               (unsigned long long)s.ticks, (unsigned long long)s.gaps, s.missed);
        fflush(stdout);
        usleep(200000);
    }
}

static int run_server(void)
{
    name_attach_t *att = name_attach(NULL, CL_DISPLAY_NAME, 0);
    if (att == NULL) { perror("display: name_attach"); return EXIT_FAILURE; }
    printf("display: serving '%s' for the sequential loop\n", CL_DISPLAY_NAME);
    union { struct _pulse pulse; struct _io_connect conn; cl_frame_t frame; } msg;
    for (;;) {
        rcvid_t rcvid = MsgReceive(att->chid, &msg, sizeof msg, NULL);
        if (rcvid == -1) continue;
        if (rcvid == 0) {                                     /* pulse */
            if (msg.pulse.code == _PULSE_CODE_DISCONNECT) ConnectDetach(msg.pulse.scoid);
            continue;
        }
        if (msg.conn.type == _IO_CONNECT) { MsgReply(rcvid, EOK, NULL, 0); continue; }
        if (msg.frame.type != CL_MSG_FRAME) { MsgError(rcvid, ENOSYS); continue; }
        if (msg.frame.cycle % 20 == 0)
            printf("display: frame %u  late %.2f ms\n", msg.frame.cycle, msg.frame.late_ns / 1e6);
        MsgReply(rcvid, EOK, NULL, 0);                        /* the loop waits for this */
    }
}

int main(int argc, char **argv)
{
    int server = (argc > 2 && strcmp(argv[1], "-m") == 0 && strcmp(argv[2], "server") == 0);
    return server ? run_server() : run_shm();
}
