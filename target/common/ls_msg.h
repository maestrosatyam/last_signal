/* LAST SIGNAL — decode of header-framed messages (LS_MSG_*). Portable C11.
 *
 * QNX NOTE: our messages start with ls_hdr_t, whose first uint16_t is the
 * protocol VERSION (1), not a message type. QNX system messages start with a
 * type (_IO_CONNECT = 0x100 ... _IO_MAX = 0x1FF). A raw MsgReceive() server
 * must therefore classify by the first uint16_t:
 *     == LS_PROTO_VERSION           -> ours, decode with ls_msg_decode()
 *     anything else                 -> system/foreign: _IO_CONNECT gets EOK,
 *                                      everything else MsgError(ENOSYS/EBADMSG)
 * Do not use the "type <= _IO_MAX means system message" idiom from the
 * name_attach() example for these channels: version 1 is <= _IO_MAX.
 */
#ifndef LS_MSG_H
#define LS_MSG_H

#include <stddef.h>
#include <stdint.h>

#include "ls_proto.h"

typedef struct {
    ls_hdr_t hdr;
    union {
        ls_driver_input_t driver;
        ls_advice_t       advice;
        ls_ma_update_t    ma;
    } u;
} ls_msg_t;

/* Validate and copy a received message. Returns 0 on success; on failure
 * returns a positive errno (EBADMSG for version/length problems, ENOSYS for an
 * unknown type) and leaves *out untouched. */
int ls_msg_decode(const void *buf, size_t n, ls_msg_t *out);

/* Build a header (sender side). */
void ls_hdr_fill(ls_hdr_t *h, uint16_t type, uint32_t len, uint64_t boot_nonce,
                 uint32_t seq, uint64_t t_mono_ns);

static inline int ls_is_ls_msg(const void *buf, size_t n)
{
    uint16_t first;
    if (n < sizeof first) return 0;
    __builtin_memcpy(&first, buf, sizeof first);
    return first == LS_PROTO_VERSION;
}

#endif /* LS_MSG_H */
