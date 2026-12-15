/* Host unit tests: wire-contract header validation, message decode without
 * mutation on error, brake arbitration and EB latch (brake_logic.c). */
#include <errno.h>
#include <string.h>

#include "brake_logic.h"
#include "ls_msg.h"
#include "ls_proto.h"
#include "ls_test.h"

static size_t make_ma(unsigned char *buf, uint16_t ver, uint16_t type, uint32_t len)
{
    ls_hdr_t h;
    ls_hdr_fill(&h, type, len, 0x1234, 7, 99);
    h.version = ver;
    ls_ma_update_t m = { 3, 2, {0, 0, 0}, 1500000 };
    memcpy(buf, &h, sizeof h);
    memcpy(buf + sizeof h, &m, sizeof m);
    return sizeof h + sizeof m;
}

static void test_layout(void)
{
    CHECK_EQ(sizeof(ls_hdr_t), 32);
    CHECK_EQ(sizeof(ls_trace_t), 64);
    CHECK_EQ(sizeof(ls_brake_cmd_t), 8);
    CHECK_EQ(sizeof(ls_driver_input_t), 4);
    CHECK_EQ(sizeof(ls_ma_update_t), 16);
    CHECK_EQ(LS_PROTO_VERSION, 1);
}

static void test_hdr_check(void)
{
    unsigned char buf[128];
    size_t n = make_ma(buf, 1, LS_MSG_MA_UPDATE, sizeof(ls_ma_update_t));
    const ls_hdr_t *h = (const ls_hdr_t *)buf;
    CHECK_EQ(ls_hdr_check(h, (uint32_t)n, LS_MSG_MA_UPDATE, sizeof(ls_ma_update_t)), 0);
    CHECK_EQ(ls_hdr_check(h, sizeof(ls_hdr_t) - 1, LS_MSG_MA_UPDATE, sizeof(ls_ma_update_t)), -1);
    CHECK_EQ(ls_hdr_check(h, (uint32_t)n, LS_MSG_DRIVER_INPUT, sizeof(ls_ma_update_t)), -3);
    CHECK_EQ(ls_hdr_check(h, (uint32_t)n - 1, LS_MSG_MA_UPDATE, sizeof(ls_ma_update_t)), -4);
    make_ma(buf, 2, LS_MSG_MA_UPDATE, sizeof(ls_ma_update_t));
    CHECK_EQ(ls_hdr_check(h, (uint32_t)n, LS_MSG_MA_UPDATE, sizeof(ls_ma_update_t)), -2);
    make_ma(buf, 1, LS_MSG_MA_UPDATE, sizeof(ls_ma_update_t) + 4);
    CHECK_EQ(ls_hdr_check(h, (uint32_t)n, LS_MSG_MA_UPDATE, sizeof(ls_ma_update_t)), -4);
}

static void test_decode_no_mutation(void)
{
    unsigned char buf[128];
    ls_msg_t out, before;
    memset(&out, 0x5A, sizeof out);
    before = out;
    size_t n;

    n = make_ma(buf, 0, LS_MSG_MA_UPDATE, sizeof(ls_ma_update_t));        /* bad version */
    CHECK_EQ(ls_msg_decode(buf, n, &out), EBADMSG);
    CHECK(memcmp(&out, &before, sizeof out) == 0);
    n = make_ma(buf, 0x100, LS_MSG_MA_UPDATE, sizeof(ls_ma_update_t));    /* _IO_CONNECT-like */
    CHECK_EQ(ls_msg_decode(buf, n, &out), EBADMSG);
    CHECK(memcmp(&out, &before, sizeof out) == 0);
    n = make_ma(buf, 1, LS_MSG_MA_UPDATE, sizeof(ls_ma_update_t) - 1);    /* bad len field */
    CHECK_EQ(ls_msg_decode(buf, n, &out), EBADMSG);
    CHECK(memcmp(&out, &before, sizeof out) == 0);
    n = make_ma(buf, 1, LS_MSG_MA_UPDATE, sizeof(ls_ma_update_t));        /* truncated */
    CHECK_EQ(ls_msg_decode(buf, n - 1, &out), EBADMSG);
    CHECK(memcmp(&out, &before, sizeof out) == 0);
    CHECK_EQ(ls_msg_decode(buf, 3, &out), EBADMSG);
    CHECK(memcmp(&out, &before, sizeof out) == 0);
    n = make_ma(buf, 1, 0x1FF, sizeof(ls_ma_update_t));                   /* unknown type */
    CHECK_EQ(ls_msg_decode(buf, n, &out), ENOSYS);
    CHECK(memcmp(&out, &before, sizeof out) == 0);

    n = make_ma(buf, 1, LS_MSG_MA_UPDATE, sizeof(ls_ma_update_t));        /* good */
    CHECK(ls_is_ls_msg(buf, n));
    CHECK_EQ(ls_msg_decode(buf, n, &out), 0);
    CHECK_EQ(out.hdr.seq, 7);
    CHECK_EQ(out.u.ma.signal_id, 3);
    CHECK_EQ(out.u.ma.eoa_mm, 1500000);
    uint16_t io_connect = 0x100;
    CHECK(!ls_is_ls_msg(&io_connect, sizeof io_connect));
}

static ls_brake_cmd_t cmd(uint8_t level, uint8_t cut, uint8_t reason, uint8_t release)
{
    ls_brake_cmd_t c = { level, cut, reason, release, 0 };
    return c;
}

static void test_brake_starts_latched(void)
{
    ls_brake_state_t s;
    ls_brake_init(&s);
    CHECK_EQ(s.level, LS_BRAKE_EMERGENCY);
    CHECK_EQ(s.traction_cut, 1);
    CHECK_EQ(s.latched, 1);
    CHECK_EQ(s.reason, LS_REASON_STARTUP);
    CHECK_EQ(ls_brake_actuate_value(&s), 2 | (1 << 8));
    int ch;
    ls_brake_cmd_t c = { LS_BRAKE_NONE, 0, 0, 0, 0 };
    CHECK_EQ(ls_brake_apply(&s, &c, 1, 5, &ch), EBUSY);       /* no release flag */
    c.release = 1;
    CHECK_EQ(ls_brake_apply(&s, &c, 0, 5, &ch), EAGAIN);      /* not standstill */
    CHECK_EQ(ls_brake_apply(&s, &c, 1, 5, &ch), 0);           /* standstill + release */
    CHECK_EQ(s.latched, 0);
    CHECK_EQ(ch, 1);
    c.reason = LS_REASON_MAX + 1; c.release = 0;
    CHECK_EQ(ls_brake_apply(&s, &c, 1, 5, &ch), EINVAL);
}

static void test_brake_latch(void)
{
    ls_brake_state_t s, snap;
    ls_brake_init_released(&s);
    int ch;
    ls_brake_cmd_t c = cmd(LS_BRAKE_SERVICE, 1, LS_REASON_SBI, 0);
    CHECK_EQ(ls_brake_apply(&s, &c, 0, 10, &ch), 0);
    CHECK_EQ(ch, 1);
    CHECK_EQ(s.level, LS_BRAKE_SERVICE);
    CHECK_EQ(s.latched, 0);
    c = cmd(LS_BRAKE_NONE, 0, 0, 0);                       /* SB is not latched */
    CHECK_EQ(ls_brake_apply(&s, &c, 0, 20, &ch), 0);
    CHECK_EQ(s.level, LS_BRAKE_NONE);

    c = cmd(LS_BRAKE_EMERGENCY, 0, LS_REASON_WATCHDOG, 0);
    CHECK_EQ(ls_brake_apply(&s, &c, 0, 30, &ch), 0);
    CHECK_EQ(s.latched, 1);
    CHECK_EQ(s.traction_cut, 1);                           /* EB always cuts traction */
    CHECK_EQ(s.reason, LS_REASON_WATCHDOG);
    CHECK_EQ(s.t_last_change_ns, 30);

    snap = s;
    c = cmd(LS_BRAKE_NONE, 0, 0, 0);                       /* lower without release */
    CHECK_EQ(ls_brake_apply(&s, &c, 1, 40, &ch), EBUSY);
    CHECK_EQ(ch, 0);
    c = cmd(LS_BRAKE_SERVICE, 1, 0, 0);
    CHECK_EQ(ls_brake_apply(&s, &c, 1, 40, &ch), EBUSY);
    c = cmd(LS_BRAKE_NONE, 0, 0, 1);                       /* release while moving */
    CHECK_EQ(ls_brake_apply(&s, &c, 0, 40, &ch), EAGAIN);
    c = cmd(7, 0, 0, 0);                                   /* invalid level */
    CHECK_EQ(ls_brake_apply(&s, &c, 1, 40, &ch), EINVAL);
    CHECK_EQ(s.commands_rejected, snap.commands_rejected + 4);
    snap.commands_rejected = s.commands_rejected;
    CHECK(memcmp(&s, &snap, sizeof s) == 0);               /* rejected: no other change */

    c = cmd(LS_BRAKE_EMERGENCY, 1, LS_REASON_EBI, 0);      /* EB again: keeps first reason */
    CHECK_EQ(ls_brake_apply(&s, &c, 0, 50, &ch), 0);
    CHECK_EQ(ch, 0);
    CHECK_EQ(s.reason, LS_REASON_WATCHDOG);

    c = cmd(LS_BRAKE_NONE, 0, 0, 1);                       /* release at standstill */
    CHECK_EQ(ls_brake_apply(&s, &c, 1, 60, &ch), 0);
    CHECK_EQ(ch, 1);
    CHECK_EQ(s.latched, 0);
    CHECK_EQ(s.level, LS_BRAKE_NONE);
    CHECK_EQ(s.traction_cut, 0);
    CHECK_EQ(s.commands_accepted, 5);
    CHECK_EQ(s.commands_rejected, 4);
    CHECK_EQ(ls_brake_actuate_value(&s), 0);
    c = cmd(LS_BRAKE_SERVICE, 1, LS_REASON_SBI, 0);
    ls_brake_apply(&s, &c, 0, 70, &ch);
    CHECK_EQ(ls_brake_actuate_value(&s), 1 | (1 << 8));
}

int main(void)
{
    LS_RUN(test_layout);
    LS_RUN(test_hdr_check);
    LS_RUN(test_decode_no_mutation);
    LS_RUN(test_brake_starts_latched);
    LS_RUN(test_brake_latch);
    LS_DONE("proto+brake");
}
