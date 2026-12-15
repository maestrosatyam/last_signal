/* LAST SIGNAL — minimal HTTP/1.1 + Server-Sent Events server.
 *
 * POSIX sockets + poll(), single thread, every socket non-blocking, no
 * external libraries. Builds on Linux (host/devsim) and QNX 8.0 io-sock
 * (target/dmi, link with -lsocket).
 *
 * Stall tolerance: the server never blocks on a client. Each SSE client has a
 * bounded output buffer; when it is full new messages are DROPPED for that
 * client (counted), and a client that makes no write progress for
 * LSHTTP_STALL_MS is disconnected. Requests that do not complete within
 * LSHTTP_REQ_MS are dropped. Responses are Connection: close except SSE.
 *
 * Routes: GET /events (SSE), GET /health, OPTIONS * (CORS preflight),
 *         POST <any> -> on_post callback, GET <path> -> static file under docroot.
 */
#ifndef LSHTTP_H
#define LSHTTP_H

#include <stddef.h>
#include <stdint.h>

#define LSHTTP_MAX_CLIENTS   32
#define LSHTTP_REQ_MAX       8192
#define LSHTTP_SSE_BUF       (256u * 1024u)
#define LSHTTP_FILE_MAX      (16u * 1024u * 1024u)
#define LSHTTP_STALL_MS      10000u
#define LSHTTP_REQ_MS        5000u

typedef struct lshttp lshttp_t;

typedef struct {
    /* POST handler: fill resp (JSON text, NUL-terminated) and return an HTTP
     * status (200, 400, ...). NULL -> 404 for every POST. */
    int  (*on_post)(void *ctx, const char *path, const char *body, size_t len,
                    char *resp, size_t resp_cap);
    /* A new SSE subscriber `client` was accepted; use lshttp_send_to() to prime
     * it (e.g. the track description). May be NULL. */
    void (*on_sse_open)(void *ctx, lshttp_t *h, int client);
    void *ctx;
    const char *source;   /* reported by GET /health */
    const char *sse_path; /* SSE route; NULL = "/events" */
} lshttp_cb_t;

typedef struct {
    uint32_t clients, sse_clients;
    uint64_t accepted, requests, sse_msgs, sse_dropped, stalled_closed, rejected;
} lshttp_stats_t;

/* Bind addr:port (addr NULL or "" = 0.0.0.0). docroot may be NULL (no static files).
 * Returns NULL with errno set on failure. */
lshttp_t *lshttp_open(const char *addr, uint16_t port, const char *docroot,
                      const lshttp_cb_t *cb);
/* Service sockets for up to timeout_ms. If extra_fd >= 0 it is polled for
 * POLLIN as well and *extra_ready is set to 1 when readable.
 * Returns 0, or -1 on a fatal poll error. */
int  lshttp_poll(lshttp_t *h, int timeout_ms, int extra_fd, int *extra_ready);
/* Queue one SSE message ("data: <json>\n\n") to every subscriber. Never blocks. */
void lshttp_broadcast(lshttp_t *h, const char *json, size_t len);
/* Queue one SSE message to a single subscriber. Returns 0 or -1 (dropped). */
int  lshttp_send_to(lshttp_t *h, int client, const char *json, size_t len);
void lshttp_get_stats(const lshttp_t *h, lshttp_stats_t *st);
uint16_t lshttp_port(const lshttp_t *h);
void lshttp_close(lshttp_t *h);

/* ---- pure helpers (unit-tested) -------------------------------------------- */
/* Parse a request head. Returns header length (incl. CRLFCRLF) when complete,
 * 0 if more bytes are needed, -1 if malformed or too large. */
int  lshttp_parse_head(const char *buf, size_t len, char *method, size_t mcap,
                       char *path, size_t pcap, size_t *content_length);
/* Sanitize a URL path into a relative file path ("/" -> "index.html").
 * Returns 0 or -1 if the path is unsafe (.., backslash, NUL, %, etc.). */
int  lshttp_safe_path(const char *url, char *out, size_t cap);
const char *lshttp_mime(const char *path);
/* Frame one SSE message. Returns bytes written or 0 if it does not fit / json has a newline. */
size_t lshttp_sse_frame(char *out, size_t cap, const char *json, size_t len);

#endif
