/* LAST SIGNAL — message decode. See ls_msg.h. */
#include "ls_msg.h"

#include <errno.h>
#include <string.h>

int ls_msg_decode(const void *buf, size_t n, ls_msg_t *out)
{
    ls_hdr_t h;
    if (n < sizeof h) return EBADMSG;
    memcpy(&h, buf, sizeof h);
    if (h.version != LS_PROTO_VERSION) return EBADMSG;

    uint32_t want;
    switch (h.type) {
    case LS_MSG_DRIVER_INPUT: want = sizeof(ls_driver_input_t); break;
    case LS_MSG_ADVICE:       want = sizeof(ls_advice_t);       break;
    case LS_MSG_MA_UPDATE:    want = sizeof(ls_ma_update_t);    break;
    default:                  return ENOSYS;
    }
    const uint32_t got = n > UINT32_MAX ? UINT32_MAX : (uint32_t)n;
    if (ls_hdr_check(&h, got, h.type, want) != 0) return EBADMSG;

    ls_msg_t m;
    memset(&m, 0, sizeof m);
    m.hdr = h;
    memcpy(&m.u, (const char *)buf + sizeof h, want);
    *out = m;
    return 0;
}

void ls_hdr_fill(ls_hdr_t *h, uint16_t type, uint32_t len, uint64_t boot_nonce,
                 uint32_t seq, uint64_t t_mono_ns)
{
    memset(h, 0, sizeof *h);
    h->version = LS_PROTO_VERSION;
    h->type = type;
    h->len = len;
    h->boot_nonce = boot_nonce;
    h->seq = seq;
    h->t_mono_ns = t_mono_ns;
}
