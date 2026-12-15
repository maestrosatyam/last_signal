/* LAST SIGNAL — minimal non-blocking HTTP/1.1 + SSE server. See lshttp.h. */
#define _POSIX_C_SOURCE 200809L
#include "lshttp.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0   /* callers also ignore SIGPIPE */
#endif

enum { C_FREE = 0, C_READ, C_WRITE_CLOSE, C_SSE };

typedef struct {
    int      fd, state;
    char     in[LSHTTP_REQ_MAX];
    size_t   in_len;
    char    *out;
    size_t   out_len, out_off, out_cap;
    uint64_t t_open_ms, t_progress_ms;
    uint64_t dropped;
} client_t;

struct lshttp {
    int lfd;
    uint16_t port;
    char docroot[512];
    lshttp_cb_t cb;
    client_t c[LSHTTP_MAX_CLIENTS];
    lshttp_stats_t st;
};

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static int set_nonblock(int fd) {
    int fl = fcntl(fd, F_GETFL, 0);
    return fl < 0 ? -1 : fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

/* ---------------------------------------------------------------- helpers -- */
int lshttp_parse_head(const char *buf, size_t len, char *method, size_t mcap,
                      char *path, size_t pcap, size_t *content_length) {
    const char *end = NULL;
    for (size_t i = 0; i + 3 < len; i++)
        if (buf[i] == '\r' && buf[i + 1] == '\n' && buf[i + 2] == '\r' && buf[i + 3] == '\n') {
            end = buf + i; break;
        }
    if (!end) return len >= LSHTTP_REQ_MAX ? -1 : 0;
    size_t hlen = (size_t)(end - buf) + 4;
    /* request line */
    const char *sp1 = memchr(buf, ' ', (size_t)(end - buf));
    if (!sp1 || (size_t)(sp1 - buf) >= mcap || sp1 == buf) return -1;
    const char *sp2 = memchr(sp1 + 1, ' ', (size_t)(end - sp1 - 1));
    if (!sp2 || (size_t)(sp2 - sp1 - 1) >= pcap || sp2 == sp1 + 1) return -1;
    if ((size_t)(end - sp2) < 9 || memcmp(sp2 + 1, "HTTP/1.", 7) != 0) return -1;
    memcpy(method, buf, (size_t)(sp1 - buf)); method[sp1 - buf] = 0;
    memcpy(path, sp1 + 1, (size_t)(sp2 - sp1 - 1)); path[sp2 - sp1 - 1] = 0;
    for (char *m = method; *m; m++) if (!isupper((unsigned char)*m)) return -1;
    /* headers */
    *content_length = 0;
    const char *line = memchr(buf, '\n', hlen);
    while (line && line + 1 < end) {
        line++;
        const char *eol = memchr(line, '\r', (size_t)(end + 2 - line));
        if (!eol) break;
        static const char cl[] = "content-length:";
        if ((size_t)(eol - line) > sizeof cl - 1 && strncasecmp(line, cl, sizeof cl - 1) == 0) {
            const char *v = line + sizeof cl - 1;
            while (v < eol && (*v == ' ' || *v == '\t')) v++;
            if (v == eol) return -1;
            size_t n = 0;
            for (; v < eol && *v >= '0' && *v <= '9'; v++) {
                n = n * 10 + (size_t)(*v - '0');
                if (n > LSHTTP_REQ_MAX) return -1;
            }
            while (v < eol && (*v == ' ' || *v == '\t')) v++;
            if (v != eol) return -1;
            *content_length = n;
        }
        line = memchr(line, '\n', (size_t)(end + 2 - line));
    }
    return (int)hlen;
}

int lshttp_safe_path(const char *url, char *out, size_t cap) {
    size_t n = strcspn(url, "?#");
    if (n == 0 || url[0] != '/') return -1;
    const char *p = url + 1; n--;
    if (n == 0) { p = "index.html"; n = 10; }
    if (n >= cap) return -1;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)p[i];
        if (c < 0x20 || c == '\\' || c == '%' || c == 0x7f) return -1;
        if (c == '/' && i + 1 < n && p[i + 1] == '/') return -1;   /* "//" */
    }
    if (p[0] == '/') return -1;
    /* reject any ".." segment and hidden files */
    for (size_t i = 0; i < n; i++)
        if ((i == 0 || p[i - 1] == '/') && p[i] == '.') return -1;
    memcpy(out, p, n); out[n] = 0;
    if (out[n - 1] == '/') {                    /* directory -> index.html */
        if (n + 10 >= cap) return -1;
        memcpy(out + n, "index.html", 11);
    }
    return 0;
}

const char *lshttp_mime(const char *path) {
    static const struct { const char *ext, *mime; } m[] = {
        {".html", "text/html; charset=utf-8"}, {".htm", "text/html; charset=utf-8"},
        {".js", "text/javascript; charset=utf-8"}, {".mjs", "text/javascript; charset=utf-8"},
        {".css", "text/css; charset=utf-8"}, {".json", "application/json"},
        {".ndjson", "application/x-ndjson"}, {".svg", "image/svg+xml"},
        {".png", "image/png"}, {".jpg", "image/jpeg"}, {".jpeg", "image/jpeg"},
        {".ico", "image/x-icon"}, {".woff2", "font/woff2"}, {".woff", "font/woff"},
        {".wasm", "application/wasm"}, {".txt", "text/plain; charset=utf-8"},
        {".csv", "text/csv; charset=utf-8"}, {".wav", "audio/wav"}, {".mp3", "audio/mpeg"},
        {".ogg", "audio/ogg"}, {".webm", "video/webm"}, {".mp4", "video/mp4"},
    };
    const char *dot = strrchr(path, '.');
    if (dot && !strchr(dot, '/'))
        for (size_t i = 0; i < sizeof m / sizeof m[0]; i++)
            if (strcasecmp(dot, m[i].ext) == 0) return m[i].mime;
    return "application/octet-stream";
}

size_t lshttp_sse_frame(char *out, size_t cap, const char *json, size_t len) {
    if (memchr(json, '\n', len) || memchr(json, '\r', len)) return 0;
    if (len + 8 > cap) return 0;
    memcpy(out, "data: ", 6);
    memcpy(out + 6, json, len);
    out[6 + len] = '\n'; out[7 + len] = '\n';
    return len + 8;
}

/* ------------------------------------------------------------ client io --- */
static void client_close(lshttp_t *h, client_t *c) {
    if (c->fd >= 0) close(c->fd);
    free(c->out);
    memset(c, 0, sizeof *c);
    c->fd = -1;
    c->state = C_FREE;
    (void)h;
}

static int out_reserve(client_t *c, size_t extra, size_t limit) {
    if (c->out_off > 0 && c->out_off == c->out_len) c->out_off = c->out_len = 0;
    if (c->out_len + extra <= c->out_cap) return 0;
    /* compact first */
    if (c->out_off > 0) {
        memmove(c->out, c->out + c->out_off, c->out_len - c->out_off);
        c->out_len -= c->out_off; c->out_off = 0;
        if (c->out_len + extra <= c->out_cap) return 0;
    }
    size_t need = c->out_len + extra;
    if (need > limit) return -1;
    size_t ncap = c->out_cap ? c->out_cap : 4096;
    while (ncap < need) ncap *= 2;
    if (ncap > limit) ncap = limit;
    char *p = realloc(c->out, ncap);
    if (!p) return -1;
    c->out = p; c->out_cap = ncap;
    return 0;
}

static int out_append(client_t *c, const void *d, size_t n, size_t limit) {
    if (out_reserve(c, n, limit) != 0) return -1;
    memcpy(c->out + c->out_len, d, n);
    c->out_len += n;
    return 0;
}

static void respond(lshttp_t *h, client_t *c, int status, const char *ctype,
                    const char *body, size_t blen) {
    const char *reason = status == 200 ? "OK" : status == 204 ? "No Content" :
                         status == 400 ? "Bad Request" : status == 403 ? "Forbidden" :
                         status == 404 ? "Not Found" : status == 405 ? "Method Not Allowed" :
                         status == 413 ? "Payload Too Large" : status == 503 ? "Service Unavailable" :
                         "Internal Server Error";
    char head[512];
    int n = snprintf(head, sizeof head,
                     "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                     "Cache-Control: no-store\r\nAccess-Control-Allow-Origin: *\r\n"
                     "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
                     "Access-Control-Allow-Headers: Content-Type\r\n"
                     "X-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n",
                     status, reason, ctype ? ctype : "text/plain", blen);
    c->out_len = c->out_off = 0;
    if (out_append(c, head, (size_t)n, LSHTTP_FILE_MAX + 1024) != 0 ||
        (blen && out_append(c, body, blen, LSHTTP_FILE_MAX + 1024) != 0)) {
        client_close(h, c);
        return;
    }
    c->state = C_WRITE_CLOSE;
    c->t_progress_ms = now_ms();
}

static void respond_text(lshttp_t *h, client_t *c, int status, const char *msg) {
    respond(h, c, status, "text/plain; charset=utf-8", msg, strlen(msg));
}

static void serve_static(lshttp_t *h, client_t *c, const char *url, int head_only) {
    char rel[400], full[1024];
    if (!h->docroot[0]) { respond_text(h, c, 404, "no docroot\n"); return; }
    if (lshttp_safe_path(url, rel, sizeof rel) != 0) { respond_text(h, c, 403, "forbidden\n"); return; }
    snprintf(full, sizeof full, "%s/%s", h->docroot, rel);
    FILE *f = fopen(full, "rb");
    if (!f) { respond_text(h, c, 404, "not found\n"); return; }
    struct stat sb;
    if (fstat(fileno(f), &sb) != 0 || !S_ISREG(sb.st_mode) || sb.st_size > (off_t)LSHTTP_FILE_MAX) {
        fclose(f); respond_text(h, c, 404, "not found\n"); return;
    }
    size_t sz = (size_t)sb.st_size;
    char *buf = malloc(sz ? sz : 1);
    if (!buf) { fclose(f); respond_text(h, c, 503, "busy\n"); return; }
    size_t got = sz ? fread(buf, 1, sz, f) : 0;
    fclose(f);
    if (got != sz) { free(buf); respond_text(h, c, 404, "read error\n"); return; }
    respond(h, c, 200, lshttp_mime(rel), buf, head_only ? 0 : sz);
    free(buf);
}

static int find_client_index(lshttp_t *h, client_t *c) { return (int)(c - h->c); }

static void start_sse(lshttp_t *h, client_t *c) {
    static const char hdr[] =
        "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-store\r\n"
        "Connection: keep-alive\r\nAccess-Control-Allow-Origin: *\r\nX-Accel-Buffering: no\r\n\r\n"
        "retry: 1000\n\n";
    c->out_len = c->out_off = 0;
    if (out_append(c, hdr, sizeof hdr - 1, LSHTTP_SSE_BUF) != 0) { client_close(h, c); return; }
    c->state = C_SSE;
    c->t_progress_ms = now_ms();
    h->st.sse_clients++;
    if (h->cb.on_sse_open) h->cb.on_sse_open(h->cb.ctx, h, find_client_index(h, c));
}

static void handle_request(lshttp_t *h, client_t *c) {
    char method[16], path[512];
    size_t clen = 0;
    int hl = lshttp_parse_head(c->in, c->in_len, method, sizeof method, path, sizeof path, &clen);
    if (hl == 0) return;                                   /* need more */
    if (hl < 0) { respond_text(h, c, 400, "bad request\n"); return; }
    if ((size_t)hl + clen > LSHTTP_REQ_MAX) { respond_text(h, c, 413, "too large\n"); return; }
    if (c->in_len < (size_t)hl + clen) return;             /* body incomplete */
    h->st.requests++;
    const char *body = c->in + hl;
    size_t qlen = strcspn(path, "?");
    char route[512];
    memcpy(route, path, qlen); route[qlen] = 0;

    if (strcmp(method, "OPTIONS") == 0) { respond(h, c, 204, "text/plain", "", 0); return; }
    if (strcmp(method, "GET") == 0 || strcmp(method, "HEAD") == 0) {
        const char *sp = h->cb.sse_path ? h->cb.sse_path : "/events";
        if (strcmp(route, sp) == 0 && method[0] == 'G') { start_sse(h, c); return; }
        if (strcmp(route, "/health") == 0) {
            char b[256];
            int n = snprintf(b, sizeof b, "{\"ok\":true,\"source\":\"%s\",\"sse_clients\":%u}\n",
                             h->cb.source ? h->cb.source : "unknown", h->st.sse_clients);
            respond(h, c, 200, "application/json", b, (size_t)n);
            return;
        }
        serve_static(h, c, path, method[0] == 'H');
        return;
    }
    if (strcmp(method, "POST") == 0) {
        if (!h->cb.on_post) { respond_text(h, c, 404, "not found\n"); return; }
        char resp[1024]; resp[0] = 0;
        int st = h->cb.on_post(h->cb.ctx, route, body, clen, resp, sizeof resp);
        respond(h, c, st, "application/json", resp, strlen(resp));
        return;
    }
    respond_text(h, c, 405, "method not allowed\n");
}

static void do_read(lshttp_t *h, client_t *c) {
    if (c->state == C_SSE || c->state == C_WRITE_CLOSE) {
        char sink[512];                      /* SSE clients send nothing; detect EOF */
        ssize_t n = recv(c->fd, sink, sizeof sink, 0);
        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
            if (c->state == C_SSE && h->st.sse_clients) h->st.sse_clients--;
            client_close(h, c);
        }
        return;
    }
    ssize_t n = recv(c->fd, c->in + c->in_len, sizeof c->in - c->in_len, 0);
    if (n == 0) { client_close(h, c); return; }
    if (n < 0) {
        if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) client_close(h, c);
        return;
    }
    c->in_len += (size_t)n;
    handle_request(h, c);
    if (c->state == C_READ && c->in_len >= sizeof c->in) respond_text(h, c, 413, "too large\n");
}

static void do_write(lshttp_t *h, client_t *c) {
    while (c->out_off < c->out_len) {
        ssize_t n = send(c->fd, c->out + c->out_off, c->out_len - c->out_off, MSG_NOSIGNAL);
        if (n > 0) { c->out_off += (size_t)n; c->t_progress_ms = now_ms(); continue; }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) return;
        if (c->state == C_SSE && h->st.sse_clients) h->st.sse_clients--;
        client_close(h, c);
        return;
    }
    c->out_off = c->out_len = 0;
    if (c->state == C_WRITE_CLOSE) {
        shutdown(c->fd, SHUT_WR);
        client_close(h, c);
    }
}

/* --------------------------------------------------------------- public --- */
lshttp_t *lshttp_open(const char *addr, uint16_t port, const char *docroot,
                      const lshttp_cb_t *cb) {
    lshttp_t *h = calloc(1, sizeof *h);
    if (!h) return NULL;
    for (int i = 0; i < LSHTTP_MAX_CLIENTS; i++) h->c[i].fd = -1;
    if (cb) h->cb = *cb;
    if (docroot) snprintf(h->docroot, sizeof h->docroot, "%s", docroot);
    h->lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (h->lfd < 0) { free(h); return NULL; }
    int one = 1;
    setsockopt(h->lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    sa.sin_addr.s_addr = htonl(INADDR_ANY);
    if (addr && *addr && inet_pton(AF_INET, addr, &sa.sin_addr) != 1) {
        close(h->lfd); free(h); errno = EINVAL; return NULL;
    }
    if (bind(h->lfd, (struct sockaddr *)&sa, sizeof sa) != 0 || listen(h->lfd, 16) != 0 ||
        set_nonblock(h->lfd) != 0) {
        int e = errno; close(h->lfd); free(h); errno = e; return NULL;
    }
    socklen_t sl = sizeof sa;
    if (getsockname(h->lfd, (struct sockaddr *)&sa, &sl) == 0) h->port = ntohs(sa.sin_port);
    return h;
}

uint16_t lshttp_port(const lshttp_t *h) { return h->port; }

static void do_accept(lshttp_t *h) {
    for (;;) {
        int fd = accept(h->lfd, NULL, NULL);
        if (fd < 0) return;
        client_t *slot = NULL;
        for (int i = 0; i < LSHTTP_MAX_CLIENTS; i++)
            if (h->c[i].state == C_FREE) { slot = &h->c[i]; break; }
        if (!slot || set_nonblock(fd) != 0) { close(fd); h->st.rejected++; continue; }
        int one = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        memset(slot, 0, sizeof *slot);
        slot->fd = fd;
        slot->state = C_READ;
        slot->t_open_ms = slot->t_progress_ms = now_ms();
        h->st.accepted++;
    }
}

int lshttp_poll(lshttp_t *h, int timeout_ms, int extra_fd, int *extra_ready) {
    struct pollfd pf[LSHTTP_MAX_CLIENTS + 2];
    int map[LSHTTP_MAX_CLIENTS + 2];
    nfds_t n = 0;
    pf[n].fd = h->lfd; pf[n].events = POLLIN; pf[n].revents = 0; map[n++] = -1;
    int extra_idx = -1;
    if (extra_fd >= 0) {
        extra_idx = (int)n;
        pf[n].fd = extra_fd; pf[n].events = POLLIN; pf[n].revents = 0; map[n++] = -2;
    }
    if (extra_ready) *extra_ready = 0;
    for (int i = 0; i < LSHTTP_MAX_CLIENTS; i++) {
        client_t *c = &h->c[i];
        if (c->state == C_FREE) continue;
        pf[n].fd = c->fd;
        pf[n].events = POLLIN;
        if (c->out_off < c->out_len) pf[n].events |= POLLOUT;
        pf[n].revents = 0;
        map[n++] = i;
    }
    int r = poll(pf, n, timeout_ms);
    if (r < 0) return errno == EINTR ? 0 : -1;
    for (nfds_t k = 0; k < n; k++) {
        if (!pf[k].revents) continue;
        if (map[k] == -1) { do_accept(h); continue; }
        if (map[k] == -2) { if (extra_ready) *extra_ready = 1; continue; }
        client_t *c = &h->c[map[k]];
        if (c->state == C_FREE) continue;
        if (pf[k].revents & (POLLERR | POLLNVAL)) {
            if (c->state == C_SSE && h->st.sse_clients) h->st.sse_clients--;
            client_close(h, c); continue;
        }
        if (pf[k].revents & (POLLIN | POLLHUP)) do_read(h, c);
        if (c->state != C_FREE && (pf[k].revents & POLLOUT)) do_write(h, c);
    }
    (void)extra_idx;
    /* opportunistic flush (new data queued by callbacks) + timeouts */
    uint64_t t = now_ms();
    for (int i = 0; i < LSHTTP_MAX_CLIENTS; i++) {
        client_t *c = &h->c[i];
        if (c->state == C_FREE) continue;
        if (c->state == C_READ && t - c->t_open_ms > LSHTTP_REQ_MS) { client_close(h, c); continue; }
        if (c->out_off < c->out_len) {
            do_write(h, c);
            if (c->state == C_FREE) continue;
            if (c->out_off < c->out_len && t - c->t_progress_ms > LSHTTP_STALL_MS) {
                if (c->state == C_SSE && h->st.sse_clients) h->st.sse_clients--;
                h->st.stalled_closed++;
                client_close(h, c);
            }
        } else {
            c->t_progress_ms = t;
        }
    }
    return 0;
}

int lshttp_send_to(lshttp_t *h, int idx, const char *json, size_t len) {
    if (idx < 0 || idx >= LSHTTP_MAX_CLIENTS) return -1;
    client_t *c = &h->c[idx];
    if (c->state != C_SSE) return -1;
    if (out_reserve(c, len + 8, LSHTTP_SSE_BUF) != 0) {
        c->dropped++; h->st.sse_dropped++;
        return -1;
    }
    size_t n = lshttp_sse_frame(c->out + c->out_len, c->out_cap - c->out_len, json, len);
    if (n == 0) { c->dropped++; h->st.sse_dropped++; return -1; }
    c->out_len += n;
    h->st.sse_msgs++;
    return 0;
}

void lshttp_broadcast(lshttp_t *h, const char *json, size_t len) {
    for (int i = 0; i < LSHTTP_MAX_CLIENTS; i++)
        if (h->c[i].state == C_SSE) (void)lshttp_send_to(h, i, json, len);
}

void lshttp_get_stats(const lshttp_t *h, lshttp_stats_t *st) {
    *st = h->st;
    st->clients = 0;
    for (int i = 0; i < LSHTTP_MAX_CLIENTS; i++) if (h->c[i].state != C_FREE) st->clients++;
}

void lshttp_close(lshttp_t *h) {
    if (!h) return;
    for (int i = 0; i < LSHTTP_MAX_CLIENTS; i++) if (h->c[i].state != C_FREE) client_close(h, &h->c[i]);
    close(h->lfd);
    free(h);
}
