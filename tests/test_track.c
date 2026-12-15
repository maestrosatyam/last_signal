/* Host unit tests: track.txt parser and movement authority (target/common/track.c). */
#include <string.h>

#include "ls_test.h"
#include "track.h"

#ifndef LS_EXAMPLE_TRACK
#define LS_EXAMPLE_TRACK "target/common/track_example.txt"
#endif

static const char *GOOD =
    "# comment\n"
    "ls_track 1\n"
    "name t1\n"
    "length_mm 5000000\n"
    "line_speed_mm_s 40000   # trailing comment\n"
    "overlap_mm 40000\n"
    "start_mm 1000\n"
    "\n"
    "signal 10 1800000 danger\n"
    "signal 11 3000000 caution\n"
    "signal 12 4000000 danger\n"
    "speed 500000 700000 20000\n"
    "gradient 0 5000000 -5\n"
    "train a_eb_mm_s2 800\r\n"
    "end\n";

static int parse(const char *s, ls_track_t *t, int *line)
{
    return ls_track_parse(s, strlen(s), t, line);
}

static void test_parse_good(void)
{
    ls_track_t t; int line = -1;
    CHECK_EQ(parse(GOOD, &t, &line), LS_TRK_OK);
    CHECK(strcmp(t.name, "t1") == 0);
    CHECK_EQ(t.length_mm, 5000000);
    CHECK_EQ(t.line_speed_mm_s, 40000);
    CHECK_EQ(t.overlap_mm, 40000);
    CHECK_EQ(t.start_mm, 1000);
    CHECK_EQ(t.n_signals, 3);
    CHECK_EQ(t.signals[1].id, 11);
    CHECK_EQ(t.signals[1].aspect, LS_ASPECT_CAUTION);
    CHECK_EQ(t.n_speed, 1);
    CHECK_EQ(t.speed[0].v_mm_s, 20000);
    CHECK_EQ(t.n_grad, 1);
    CHECK_EQ(t.grad[0].permille, -5);
    CHECK_EQ(t.train.a_eb_mm_s2, 800);
    CHECK_EQ(t.train.t_be_ms, 1500);                       /* default kept */
}

static void expect_err(const char *text, int rc_want, int line_want)
{
    ls_track_t t, before;
    memset(&t, 0x77, sizeof t);
    before = t;
    int line = -1;
    int rc = parse(text, &t, &line);
    CHECK_EQ(rc, rc_want);
    CHECK_EQ(line, line_want);
    CHECK(memcmp(&t, &before, sizeof t) == 0);             /* no mutation on error */
}

static void test_parse_errors(void)
{
    expect_err("", LS_TRK_EMISSING, 0);
    expect_err("ls_track 2\n", LS_TRK_EVERSION, 1);
    expect_err("length_mm 5\n", LS_TRK_ESYNTAX, 1);         /* header must come first */
    expect_err("ls_track 1\nlength_mm 100\nline_speed_mm_s 10\n", LS_TRK_EMISSING, 0); /* no end */
    expect_err("ls_track 1\nbogus 1\nend\n", LS_TRK_ESYNTAX, 2);
    expect_err("ls_track 1\nlength_mm 12x\nend\n", LS_TRK_ESYNTAX, 2);
    expect_err("ls_track 1\nlength_mm -5\nend\n", LS_TRK_ESYNTAX, 2);
    expect_err("ls_track 1\nlength_mm 100 7\nend\n", LS_TRK_ESYNTAX, 2);
    expect_err("ls_track 1\nlength_mm 100\nline_speed_mm_s 10\nsignal 1 50 green\nend\n",
               LS_TRK_ESYNTAX, 4);
    expect_err("ls_track 1\nlength_mm 100\nline_speed_mm_s 10\nsignal 1 50 danger\n"
               "signal 1 60 clear\nend\n", LS_TRK_EDUP, 5);
    expect_err("ls_track 1\nlength_mm 100\nline_speed_mm_s 10\nsignal 1 500 danger\nend\n",
               LS_TRK_ERANGE, 0);                              /* signal beyond the line */
    expect_err("ls_track 1\nlength_mm 100\nline_speed_mm_s 10\nspeed 50 40 10\nend\n",
               LS_TRK_ERANGE, 4);
    expect_err("ls_track 1\nlength_mm 100\nline_speed_mm_s 10\ntrain a_eb_mm_s2 0\nend\n",
               LS_TRK_ERANGE, 0);                              /* invalid train data */
    expect_err("ls_track 1\nlength_mm 100\nline_speed_mm_s 10\ntrain warp 3\nend\n",
               LS_TRK_ESYNTAX, 4);
    expect_err("ls_track 1\nlength_mm 100\nline_speed_mm_s 10\nend\nname x\n",
               LS_TRK_ESYNTAX, 5);                             /* content after end */
    char big[400];
    memset(big, 'a', sizeof big - 1); big[sizeof big - 1] = '\0';
    expect_err(big, LS_TRK_ELIMIT, 1);
    char many[4096] = "ls_track 1\nlength_mm 100000\nline_speed_mm_s 10\n";
    for (int i = 1; i <= LS_TRACK_MAX_SIGNALS + 1; i++) {
        char l[64];
        snprintf(l, sizeof l, "signal %d %d clear\n", i, i);
        strcat(many, l);
    }
    strcat(many, "end\n");
    expect_err(many, LS_TRK_ELIMIT, 3 + LS_TRACK_MAX_SIGNALS + 1);
}

static void test_example_file(void)
{
    ls_track_t t; int line = -1;
    int rc = ls_track_load(LS_EXAMPLE_TRACK, &t, &line);
    if (rc) fprintf(stderr, "  %s: %s at line %d\n", LS_EXAMPLE_TRACK, ls_track_strerror(rc), line);
    CHECK_EQ(rc, LS_TRK_OK);
    CHECK_EQ(t.n_signals, 2);
    CHECK_EQ(ls_track_load("/nonexistent/track.txt", &t, &line), LS_TRK_EIO);
}

static void test_ma(void)
{
    ls_track_t t; int line;
    CHECK_EQ(parse(GOOD, &t, &line), LS_TRK_OK);
    ls_ma_t ma;
    ls_ma_init(&ma, &t, 1000);
    CHECK_EQ(ma.eoa_mm, 1800000);                          /* first danger ahead */
    ls_profile_t p;
    ls_track_profile(&t, &ma, &p);
    CHECK_EQ(p.svl_mm, 1840000);
    CHECK_EQ(p.n_restr, 1);

    ls_ma_t before = ma;
    ls_ma_update_t bad = { 99, LS_ASPECT_CLEAR, {0, 0, 0}, 0 };   /* unknown signal */
    CHECK(ls_ma_apply(&ma, &t, &bad, 1000) != 0);
    bad.signal_id = 10; bad.aspect = 3;                            /* bad aspect */
    CHECK(ls_ma_apply(&ma, &t, &bad, 1000) != 0);
    bad.aspect = LS_ASPECT_CLEAR; bad.eoa_mm = 9000000;            /* beyond the line */
    CHECK(ls_ma_apply(&ma, &t, &bad, 1000) != 0);
    CHECK(memcmp(&ma, &before, sizeof ma) == 0);

    ls_ma_update_t u = { 10, LS_ASPECT_CLEAR, {0, 0, 0}, 0 };     /* signal 10 clears */
    CHECK_EQ(ls_ma_apply(&ma, &t, &u, 1000), 0);
    CHECK_EQ(ma.eoa_mm, 4000000);                                  /* caution does not stop */
    u.signal_id = 12;                                              /* all clear: buffer stop */
    CHECK_EQ(ls_ma_apply(&ma, &t, &u, 2000000), 0);
    CHECK_EQ(ma.eoa_mm, 5000000);
    ls_track_profile(&t, &ma, &p);
    CHECK_EQ(p.svl_mm, 5000000);                                   /* no overlap at buffer stop */
    u.signal_id = 11; u.aspect = LS_ASPECT_DANGER;                 /* signal ahead goes red */
    CHECK_EQ(ls_ma_apply(&ma, &t, &u, 2000000), 0);
    CHECK_EQ(ma.eoa_mm, 3000000);
    /* tripped train past signal 11: an unrelated change keeps the passed EoA */
    u.signal_id = 12; u.aspect = LS_ASPECT_DANGER;
    CHECK_EQ(ls_ma_apply(&ma, &t, &u, 3000500), 0);
    CHECK_EQ(ma.eoa_mm, 3000000);
    u.signal_id = 10; u.aspect = LS_ASPECT_CLEAR; u.eoa_mm = 3500000; /* explicit authority */
    CHECK_EQ(ls_ma_apply(&ma, &t, &u, 3000500), 0);
    CHECK_EQ(ma.eoa_mm, 3500000);
}

int main(void)
{
    LS_RUN(test_parse_good);
    LS_RUN(test_parse_errors);
    LS_RUN(test_example_file);
    LS_RUN(test_ma);
    LS_DONE("track");
}
