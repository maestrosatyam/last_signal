/* odo.c - a tiny resource manager at /dev/odo that counts wheel pulses.
 * Pulses arrive with MsgSendPulse(); clients read the count with devctl().
 * Usage: odo [-f]     -f = fixed-priority channel (no priority inheritance)
 * Verified on QNX 8.0 on QEMU x86_64, 2026-12-15 (see ../index.md). */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include "cl_proto.h"

static cl_odo_t odo;
static resmgr_connect_funcs_t cfuncs;
static resmgr_io_funcs_t iofuncs;
static iofunc_attr_t attr;

/* One wheel pulse. Runs at the pulse's priority (inherited from the sender). */
static int on_tick(message_context_t *ctp, int code, unsigned flags, void *h)
{
    (void)code; (void)flags; (void)h;
    uint32_t seq = (uint32_t)ctp->msg->pulse.value.sival_int;
    /* seq 0 = a new wheel run started; only count gaps within one run */
    if (odo.ticks > 0 && seq != 0 && seq != odo.last_seq + 1)
        odo.gaps += (uint32_t)(seq - odo.last_seq - 1);   /* lost pulses are KNOWN */
    odo.last_seq = seq;
    odo.ticks++;
    odo.t_last_ns = cl_now_ns();
    return 0;
}

/* devctl(DCMD_CL_ODO_GET): copy the state into the reply. */
static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, iofunc_ocb_t *ocb)
{
    int status = iofunc_devctl_default(ctp, msg, ocb);
    if (status != _RESMGR_DEFAULT)
        return status;
    if (msg->i.dcmd != DCMD_CL_ODO_GET)
        return ENOSYS;
    cl_odo_t *out = _DEVCTL_DATA(msg->o);
    *out = odo;
    memset(&msg->o, 0, sizeof msg->o);
    msg->o.nbytes = sizeof *out;
    return _RESMGR_PTR(ctp, &msg->o, sizeof msg->o + sizeof *out);
}

int main(int argc, char **argv)
{
    int fixed = (argc > 1 && strcmp(argv[1], "-f") == 0);
    dispatch_t *dpp;

    if (fixed) {   /* challenge: switch priority inheritance off */
        int chid = ChannelCreate(_NTO_CHF_FIXED_PRIORITY | _NTO_CHF_DISCONNECT | _NTO_CHF_UNBLOCK);
        dpp = (chid == -1) ? NULL : dispatch_create_channel(chid, 0);
    } else {
        dpp = dispatch_create();
    }
    if (dpp == NULL) { perror("odo: dispatch"); return EXIT_FAILURE; }

    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cfuncs, _RESMGR_IO_NFUNCS, &iofuncs);
    iofuncs.devctl = io_devctl;
    iofunc_attr_init(&attr, S_IFCHR | 0666, NULL, NULL);

    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof rattr);
    rattr.nparts_max = 1;
    rattr.msg_max_size = 1024;
    if (resmgr_attach(dpp, &rattr, CL_ODO_PATH, _FTYPE_ANY, 0,
                      &cfuncs, &iofuncs, &attr) == -1) {
        perror("odo: resmgr_attach"); return EXIT_FAILURE;
    }
    if (pulse_attach(dpp, 0, CL_PULSE_TICK, on_tick, NULL) == -1) {
        perror("odo: pulse_attach"); return EXIT_FAILURE;
    }
    printf("odo: serving %s (%s priority)\n", CL_ODO_PATH, fixed ? "FIXED" : "inherited");
    fflush(stdout);

    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    for (;;) {
        if ((ctp = dispatch_block(ctp)) == NULL) { perror("odo: dispatch_block"); return EXIT_FAILURE; }
        dispatch_handler(ctp);
    }
}
