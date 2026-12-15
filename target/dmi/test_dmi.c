/* Host unit tests: NDJSON encoders + HTTP helpers (portable parts of the dmi). */
#define _POSIX_C_SOURCE 200809L
#include "ls_json.h"
#include "lshttp.h"
#include "dmi_core.h"
#include "ls_evboard.h"

#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static int balanced(const char *s) {   /* crude JSON sanity: braces/brackets balance outside strings */
    int depth = 0, in = 0;
    for (; *s; s++) {
        if (in) { if (*s == '\\') { s++; continue; } if (*s == '"') in = 0; continue; }
        if (*s == '"') in = 1;
        else if (*s == '{' || *s == '[') depth++;
        else if (*s == '}' || *s == ']') { if (--depth < 0) return 0; }
        else if (*s == '\n') return 0;
    }
    return depth == 0 && !in;
}

static void test_json(void) {
    char buf[2048];
    ls_status_t s; memset(&s, 0, sizeof s);
    s.version = 1; s.cycle = 7; s.mode = LS_MODE_INT_EB; s.reason = LS_REASON_EBI;
    s.speed_mm_s = 12345; s.target_dist_mm = -5;
    size_t n = ls_json_status(buf, sizeof buf, "qnx-qemu", 99, &s);
    CHECK(n > 0 && n == strlen(buf) && balanced(buf));
    CHECK(strstr(buf, "\"type\":\"status\",\"source\":\"qnx-qemu\",\"t_ns\":99"));
    CHECK(strstr(buf, "\"mode_name\":\"INT_EB\"") && strstr(buf, "\"reason_name\":\"EBI\""));
    CHECK(strstr(buf, "\"target_dist_mm\":-5"));
    CHECK(ls_json_status(buf, 50, "x", 0, &s) == 0);         /* overflow -> 0 */

    lsp_t p; lsp_snap_t snap;
    lsp_init(&p, &LSP_TRACK_DEFAULT, lsp_scenario_by_name("demo"), NULL, 5);
    lsp_snap_fill(&snap, &p, 1, 5, 1000);
    n = ls_json_truth(buf, sizeof buf, "devsim", &snap);
    CHECK(n > 0 && balanced(buf) && strstr(buf, "SIMULATED TRACK") && strstr(buf, "\"aspect\":\"danger\""));
    CHECK(strstr(buf, "\"scenario\":\"demo\""));

    ls_advice_t a = { .action = 1, .confidence_pct = 80, .model_out = {0.1f, 0.8f, 0.1f}, .inference_us = 12 };
    n = ls_json_advice(buf, sizeof buf, "devsim", 5, &a, "m\"x", 400);
    CHECK(n > 0 && balanced(buf) && strstr(buf, "\"action\":\"coast\"") && strstr(buf, "\"model\":\"m\\\"x\""));
    CHECK(strstr(buf, "\"slow_ms\":400"));

    n = ls_json_event(buf, sizeof buf, "devsim", 1, "denied", "{\"errno\":1}", 1);
    CHECK(n > 0 && balanced(buf) && strstr(buf, "\"synthetic\":true,\"detail\":{\"errno\":1}"));
    n = ls_json_event(buf, sizeof buf, "devsim", 1, "x\ny", NULL, 0);
    CHECK(n > 0 && balanced(buf) && strstr(buf, "x\\ny"));

    ls_metrics_view_t m; memset(&m, 0, sizeof m); m.pos_err_mm = -3;
    n = ls_json_metrics(buf, sizeof buf, "devsim", 1, &m);
    CHECK(n > 0 && balanced(buf) && strstr(buf, "\"pos_err_mm\":-3"));
    n = ls_json_track(buf, sizeof buf, "devsim", &LSP_TRACK_DEFAULT, 50000);
    CHECK(n > 0 && balanced(buf) && strstr(buf, "\"pos_mm\":4300000"));
    ls_trace_t r; memset(&r, 0, sizeof r); r.kind = LS_TR_TICK; r.a[0] = -1;
    n = ls_json_trace(buf, sizeof buf, "qnx-qemu", "ticks", &r);
    CHECK(n > 0 && balanced(buf) && strstr(buf, "\"kind\":\"tick\"") && strstr(buf, "\"a\":[-1,0,0]"));
}

static void test_input_parse(void) {
    ls_driver_input_t in = { .power_notch = 2, .service_brake = 1 };
    const char *b1 = "{\"power_notch\": 3, \"acknowledge\":true}";
    CHECK(ls_json_parse_driver_input(b1, strlen(b1), &in) == 0);
    CHECK(in.power_notch == 3 && in.service_brake == 1 && in.acknowledge == 1);
    const char *b2 = "{\"power_notch\":5}";
    CHECK(ls_json_parse_driver_input(b2, strlen(b2), &in) == -1 && in.power_notch == 3);
    const char *b3 = "{\"foo\":1}";
    CHECK(ls_json_parse_driver_input(b3, strlen(b3), &in) == -1);
    const char *b4 = "{\"service_brake\":-1}";
    CHECK(ls_json_parse_driver_input(b4, strlen(b4), &in) == -1);
    const char *b5 = "{\"power_notch\":\"x\"}";
    CHECK(ls_json_parse_driver_input(b5, strlen(b5), &in) == -1);
}

static void test_http_helpers(void) {
    char m[16], p[256], out[256]; size_t cl = 0;
    const char *r1 = "GET /events HTTP/1.1\r\nHost: a\r\n\r\n";
    CHECK(lshttp_parse_head(r1, strlen(r1), m, sizeof m, p, sizeof p, &cl) == (int)strlen(r1));
    CHECK(strcmp(m, "GET") == 0 && strcmp(p, "/events") == 0 && cl == 0);
    const char *r2 = "POST /input HTTP/1.1\r\ncontent-LENGTH: 17\r\n\r\n{\"power_notch\":1}";
    CHECK(lshttp_parse_head(r2, strlen(r2), m, sizeof m, p, sizeof p, &cl) > 0 && cl == 17);
    const char *r3 = "GET /x HTTP/1.1\r\nHost: a\r\n";
    CHECK(lshttp_parse_head(r3, strlen(r3), m, sizeof m, p, sizeof p, &cl) == 0);
    const char *r4 = "GARBAGE\r\n\r\n";
    CHECK(lshttp_parse_head(r4, strlen(r4), m, sizeof m, p, sizeof p, &cl) == -1);
    const char *r5 = "POST /x HTTP/1.1\r\nContent-Length: 99999999\r\n\r\n";
    CHECK(lshttp_parse_head(r5, strlen(r5), m, sizeof m, p, sizeof p, &cl) == -1);

    CHECK(lshttp_safe_path("/", out, sizeof out) == 0 && strcmp(out, "index.html") == 0);
    CHECK(lshttp_safe_path("/js/app.js?x=1", out, sizeof out) == 0 && strcmp(out, "js/app.js") == 0);
    CHECK(lshttp_safe_path("/css/", out, sizeof out) == 0 && strcmp(out, "css/index.html") == 0);
    CHECK(lshttp_safe_path("/../etc/passwd", out, sizeof out) == -1);
    CHECK(lshttp_safe_path("/a/../../b", out, sizeof out) == -1);
    CHECK(lshttp_safe_path("/.git/config", out, sizeof out) == -1);
    CHECK(lshttp_safe_path("//etc/passwd", out, sizeof out) == -1);
    CHECK(lshttp_safe_path("/a%2e%2e/b", out, sizeof out) == -1);
    CHECK(lshttp_safe_path("/a\\b", out, sizeof out) == -1);
    CHECK(strcmp(lshttp_mime("a/b.JS"), "text/javascript; charset=utf-8") == 0);
    CHECK(strcmp(lshttp_mime("noext"), "application/octet-stream") == 0);

    char f[64];
    CHECK(lshttp_sse_frame(f, sizeof f, "{\"a\":1}", 7) == 15 && memcmp(f, "data: {\"a\":1}\n\n", 15) == 0);
    CHECK(lshttp_sse_frame(f, sizeof f, "a\nb", 3) == 0);
    CHECK(lshttp_sse_frame(f, 10, "{\"a\":1}", 7) == 0);
}

static char g_out[64][2048]; static int g_nout;
static void cap_emit(void *ctx, const char *j, size_t n) {
    (void)ctx; if (g_nout < 64 && n < 2048) { memcpy(g_out[g_nout], j, n); g_out[g_nout][n] = 0; g_nout++; }
}
static int seen(const char *needle) {
    for (int i = 0; i < g_nout; i++) if (strstr(g_out[i], needle)) return 1;
    return 0;
}

static void test_core_and_board(void) {
    dmi_core_t d; dmi_core_init(&d, "qnx-qemu", cap_emit, NULL, 0);
    ls_status_t s; memset(&s, 0, sizeof s);
    s.cycle = 1; s.mode = LS_MODE_FS; s.eoa_mm = 4300000; s.boot_nonce = 9; s.t_cycle_ns = 100;
    dmi_core_on_status(&d, &s);
    dmi_core_on_status(&d, &s);                     /* same cycle: no duplicate */
    CHECK(g_nout == 2 && seen("\"type\":\"status\"") && seen("\"kind\":\"ma_update\""));
    s.cycle = 2; s.mode = LS_MODE_INT_EB; s.brake_level = 2; s.reason = LS_REASON_EBI;
    dmi_core_on_status(&d, &s);
    CHECK(seen("\"kind\":\"intervention\"") && seen("\"mode\":\"INT_EB\""));
    lsp_snap_t t; memset(&t, 0, sizeof t);
    t.version = 1; t.t_ns = 200; t.pos_mm = 4100000; t.speed_mm_s = 0; t.eoa_mm = 4300000; t.act_level = 2;
    dmi_core_on_truth(&d, &t);
    CHECK(seen("\"kind\":\"stopped\"") && seen("\"margin_mm\":200000"));
    s.cycle = 3; s.boot_nonce = 10; dmi_core_on_status(&d, &s);
    CHECK(seen("\"proc\":\"enforcer\""));

    static ls_evboard_t b; ls_evb_reader_t r; memset(&r, 0, sizeof r);
    ls_evb_init(&b, 77);
    ls_evb_slot_t e;
    CHECK(ls_evb_next(&b, &r, &e) == 0);
    ls_evb_post(&b, LS_EVB_DENIED, "denied", 5, 123, 1, 0, "{\"errno\":1}");
    CHECK(ls_evb_next(&b, &r, &e) == 1 && e.code == LS_EVB_DENIED && e.pid == 123 && strcmp(e.kind, "denied") == 0);
    dmi_core_on_event(&d, &e);
    CHECK(d.denied == 1 && seen("\"kind\":\"denied\""));
    for (int i = 0; i < 100; i++) ls_evb_post(&b, LS_EVB_KILL, "kill", 6, i, 9, 0, NULL);
    int n = 0; while (ls_evb_next(&b, &r, &e)) n++;
    CHECK(n == (int)LS_EVB_SLOTS && r.lost == 100 - LS_EVB_SLOTS);
    ls_evb_init(&b, 78);                           /* writer restart -> resync */
    ls_evb_post(&b, LS_EVB_RESTART, "restart", 7, 1, 0, 1, NULL);
    CHECK(ls_evb_next(&b, &r, &e) == 1 && e.code == LS_EVB_RESTART);
}

int main(void) {
    test_core_and_board();
    test_json();
    test_input_parse();
    test_http_helpers();
    printf("test_dmi (host Linux): %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
