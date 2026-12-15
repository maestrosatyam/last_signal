/* rogue.c - an untrusted process that tries to forge wheel pulses.
 *   rogue -n   harmless dry run (used while secpolgenerate learns what rogue needs)
 *   rogue      try to open /dev/odo and inject 1000 fake pulses
 * Verified on QNX 8.0 on QEMU x86_64, 2026-12-15 (see ../index.md). */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cl_proto.h"

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "-n") == 0) {
        printf("rogue: dry run, not touching %s\n", CL_ODO_PATH);
        return EXIT_SUCCESS;
    }
    int fd = open(CL_ODO_PATH, O_RDWR);
    if (fd == -1) {
        printf("rogue: open %s failed: %s\n", CL_ODO_PATH, strerror(errno));
        return EXIT_FAILURE;
    }
    for (int i = 0; i < 1000; i++)
        MsgSendPulse(fd, 10, CL_PULSE_TICK, 0x7fff0000 + i);
    printf("rogue: connected and injected 1000 fake pulses (odometry corrupted!)\n");
    return EXIT_SUCCESS;
}
