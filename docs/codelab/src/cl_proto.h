/* cl_proto.h - shared definitions for the "safety loop on time" codelab.
 * Verified on QNX 8.0 on QEMU x86_64, 2026-12-15 (see ../index.md). Standalone: does not depend on LAST SIGNAL sources. */
#ifndef CL_PROTO_H
#define CL_PROTO_H

#include <stdint.h>
#include <time.h>
#include <devctl.h>
#include <sys/neutrino.h>

#define CL_ODO_PATH     "/dev/odo"      /* resource manager path            */
#define CL_DISPLAY_NAME "cl_display"    /* name_attach() name (seq mode)    */
#define CL_SHM_NAME     "/cl_status"    /* shared status for the display    */
#define CL_PULSE_TICK   (_PULSE_CODE_MINAVAIL + 1)   /* wheel -> odo        */
#define CL_PULSE_CYCLE  (_PULSE_CODE_MINAVAIL + 2)   /* timer -> loop/wheel */
#define CL_PERIOD_NS    50000000LL                   /* 50 ms supervision   */

/* Odometer state returned by devctl(DCMD_CL_ODO_GET). */
typedef struct {
    uint64_t ticks;      /* pulses counted                              */
    uint64_t gaps;       /* pulses missing according to sequence numbers */
    uint32_t last_seq;   /* sequence number carried by the last pulse    */
    uint32_t rsvd;
    uint64_t t_last_ns;  /* CLOCK_MONOTONIC when the last pulse arrived  */
} cl_odo_t;

#define DCMD_CL_ODO_GET __DIOF(_DCMD_MISC, 0x51, cl_odo_t)

/* Status the loop publishes in shared memory (seqlock: odd = being written). */
typedef struct {
    volatile uint32_t seq;
    uint32_t cycle;
    int64_t  late_ns;
    int64_t  max_late_ns;
    uint64_t ticks;
    uint64_t gaps;
    uint32_t missed;
    char     mode[4];
} cl_status_t;

/* Message the sequential loop sends to the display (synchronous MsgSend). */
typedef struct {
    uint16_t type;       /* CL_MSG_FRAME, above _IO_MAX so it never looks like I/O */
    uint16_t subtype;
    uint32_t cycle;
    uint64_t ticks;
    int64_t  late_ns;
} cl_frame_t;
#define CL_MSG_FRAME (_IO_MAX + 1)

static inline uint64_t cl_now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

#endif
