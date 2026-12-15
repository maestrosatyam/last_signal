/* LAST SIGNAL — QNX message-passing helpers shared by the platform processes
 * (plant, dmi, das). QNX 8.0 only (guarded by __QNX__).
 *
 * APIs used (QNX 8.0 docs, lib_ref): name_attach/name_open (n/name_attach.html,
 * n/name_open.html), MsgReceive/MsgReply/MsgError/MsgSendv
 * (m/msgreceive.html ...), rcvid_t is 64-bit in 8.0.
 *
 * Our messages start with ls_hdr_t (first uint16_t = LS_PROTO_VERSION = 1),
 * so classification follows target/common/ls_msg.h: version 1 -> ours;
 * _IO_CONNECT (sent by name_open) -> EOK; anything else -> ENOSYS. */
#ifndef LS_SRV_H
#define LS_SRV_H

#if defined(__QNX__)
#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/iomsg.h>
#include <sys/neutrino.h>

#include "../common/ls_msg.h"
#include "../common/ls_proto.h"

typedef union {
    struct _pulse pulse;
    uint16_t      type;
    ls_hdr_t      hdr;
    char          raw[256];
} ls_rxbuf_t;

/* Handle a message that is not one of ours. Always replies. */
static inline void ls_srv_reply_foreign(rcvid_t rcvid, const ls_rxbuf_t *m) {
    if (m->type == _IO_CONNECT) MsgReply(rcvid, EOK, NULL, 0);
    else MsgError(rcvid, ENOSYS);
}

/* Reply LS_MSG_ACK (header only). */
static inline void ls_srv_ack(rcvid_t rcvid, uint64_t nonce, uint32_t seq, uint64_t t_ns) {
    ls_hdr_t h;
    ls_hdr_fill(&h, LS_MSG_ACK, 0, nonce, seq, t_ns);
    MsgReply(rcvid, EOK, &h, sizeof h);
}

/* Client: send header + payload, expect an LS_MSG_ACK header back.
 * Returns 0, or an errno (from MsgSendv or EBADMSG for a bad reply). */
static inline int ls_cli_send(int coid, uint16_t type, const void *payload, uint32_t len,
                              uint64_t nonce, uint32_t seq, uint64_t t_ns) {
    ls_hdr_t h, r;
    ls_hdr_fill(&h, type, len, nonce, seq, t_ns);
    iov_t siov[2], riov[1];
    SETIOV(&siov[0], &h, sizeof h);
    SETIOV(&siov[1], (void *)(uintptr_t)payload, len);
    SETIOV(&riov[0], &r, sizeof r);
    memset(&r, 0, sizeof r);
    long rc = MsgSendv(coid, siov, 2, riov, 1);
    if (rc == -1) return errno;
    if (r.version != LS_PROTO_VERSION || r.type != LS_MSG_ACK) return EBADMSG;
    return 0;
}
#endif /* __QNX__ */
#endif
