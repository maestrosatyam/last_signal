/* LAST SIGNAL — track.txt parser and movement authority. See track.h. */
#include "track.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_TOK 6

static int is_space(char c) { return c == ' ' || c == '\t' || c == '\r'; }

/* Split one line (NUL-terminated, comments already stripped) into tokens. */
static int tokenize(char *s, char *tok[MAX_TOK + 1])
{
    int n = 0;
    while (*s) {
        while (*s && is_space(*s)) s++;
        if (!*s) break;
        if (n > MAX_TOK) return -1;
        tok[n++] = s;
        while (*s && !is_space(*s)) s++;
        if (*s) *s++ = '\0';
    }
    return n;
}

static int parse_u64(const char *s, uint64_t *v)
{
    if (*s < '0' || *s > '9') return -1;
    char *end;
    errno = 0;
    unsigned long long x = strtoull(s, &end, 10);
    if (errno || *end) return -1;
    *v = (uint64_t)x;
    return 0;
}

static int parse_i32(const char *s, int32_t *v)
{
    if (!((*s >= '0' && *s <= '9') || *s == '-')) return -1;
    char *end;
    errno = 0;
    long long x = strtoll(s, &end, 10);
    if (errno || *end || x < INT32_MIN || x > INT32_MAX) return -1;
    *v = (int32_t)x;
    return 0;
}

static int parse_aspect(const char *s, uint8_t *a)
{
    if (!strcmp(s, "danger"))  { *a = LS_ASPECT_DANGER;  return 0; }
    if (!strcmp(s, "caution")) { *a = LS_ASPECT_CAUTION; return 0; }
    if (!strcmp(s, "clear"))   { *a = LS_ASPECT_CLEAR;   return 0; }
    return -1;
}

static int32_t *train_field(ls_train_t *t, const char *key)
{
    static const struct { const char *k; size_t off; } map[] = {
        { "a_eb_mm_s2",        offsetof(ls_train_t, a_eb_mm_s2) },
        { "a_acc_mm_s2",       offsetof(ls_train_t, a_acc_mm_s2) },
        { "t_detect_ms",       offsetof(ls_train_t, t_detect_ms) },
        { "t_traction_ms",     offsetof(ls_train_t, t_traction_ms) },
        { "t_be_ms",           offsetof(ls_train_t, t_be_ms) },
        { "t_bs_ms",           offsetof(ls_train_t, t_bs_ms) },
        { "t_warning_ms",      offsetof(ls_train_t, t_warning_ms) },
        { "t_driver_ms",       offsetof(ls_train_t, t_driver_ms) },
        { "t_ind_ms",          offsetof(ls_train_t, t_ind_ms) },
        { "dv_warning_mm_s",   offsetof(ls_train_t, dv_warning_mm_s) },
        { "dv_sbi_mm_s",       offsetof(ls_train_t, dv_sbi_mm_s) },
        { "dv_ebi_mm_s",       offsetof(ls_train_t, dv_ebi_mm_s) },
        { "v_max_mm_s",        offsetof(ls_train_t, v_max_mm_s) },
        { "v_standstill_mm_s", offsetof(ls_train_t, v_standstill_mm_s) },
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
        if (!strcmp(map[i].k, key)) return (int32_t *)((char *)t + map[i].off);
    return NULL;
}

int ls_track_parse(const char *text, size_t len, ls_track_t *out, int *err_line)
{
    ls_track_t tk;
    memset(&tk, 0, sizeof tk);
    tk.overlap_mm = 50000;
    tk.line_speed_mm_s = -1;
    ls_train_defaults(&tk.train);

    int lineno = 0, have_header = 0, have_length = 0, have_end = 0;
    size_t pos = 0;
    int rc = LS_TRK_OK;
    if (err_line) *err_line = 0;

    while (pos < len && rc == LS_TRK_OK) {
        char line[LS_TRACK_MAX_LINE];
        size_t n = 0;
        lineno++;
        while (pos < len && text[pos] != '\n') {
            if (text[pos] == '\0') { rc = LS_TRK_ESYNTAX; break; }
            if (n + 1 >= sizeof line) { rc = LS_TRK_ELIMIT; break; }
            line[n++] = text[pos++];
        }
        if (rc) break;
        if (pos < len) pos++;            /* consume '\n' */
        line[n] = '\0';
        char *hash = strchr(line, '#');
        if (hash) *hash = '\0';

        char *tok[MAX_TOK + 1];
        int nt = tokenize(line, tok);
        if (nt < 0) { rc = LS_TRK_ESYNTAX; break; }
        if (nt == 0) continue;
        if (have_end) { rc = LS_TRK_ESYNTAX; break; }      /* content after 'end' */
        const char *d = tok[0];

        if (!have_header) {
            uint64_t ver;
            if (strcmp(d, "ls_track") || nt != 2 || parse_u64(tok[1], &ver)) { rc = LS_TRK_ESYNTAX; break; }
            if (ver != LS_TRACK_FORMAT_VERSION) { rc = LS_TRK_EVERSION; break; }
            have_header = 1;
        } else if (!strcmp(d, "name")) {
            if (nt != 2 || strlen(tok[1]) >= sizeof tk.name) { rc = LS_TRK_ESYNTAX; break; }
            strcpy(tk.name, tok[1]);
        } else if (!strcmp(d, "length_mm")) {
            if (nt != 2 || parse_u64(tok[1], &tk.length_mm)) { rc = LS_TRK_ESYNTAX; break; }
            if (tk.length_mm == 0 || tk.length_mm > 1000000000ull) { rc = LS_TRK_ERANGE; break; }
            have_length = 1;
        } else if (!strcmp(d, "line_speed_mm_s")) {
            if (nt != 2 || parse_i32(tok[1], &tk.line_speed_mm_s)) { rc = LS_TRK_ESYNTAX; break; }
            if (tk.line_speed_mm_s <= 0) { rc = LS_TRK_ERANGE; break; }
        } else if (!strcmp(d, "overlap_mm")) {
            if (nt != 2 || parse_u64(tok[1], &tk.overlap_mm)) { rc = LS_TRK_ESYNTAX; break; }
            if (tk.overlap_mm > 1000000ull) { rc = LS_TRK_ERANGE; break; }
        } else if (!strcmp(d, "start_mm")) {
            if (nt != 2 || parse_u64(tok[1], &tk.start_mm)) { rc = LS_TRK_ESYNTAX; break; }
        } else if (!strcmp(d, "signal")) {
            uint64_t id, p; uint8_t a;
            if (nt != 4 || parse_u64(tok[1], &id) || parse_u64(tok[2], &p) ||
                parse_aspect(tok[3], &a)) { rc = LS_TRK_ESYNTAX; break; }
            if (id == 0 || id > UINT32_MAX) { rc = LS_TRK_ERANGE; break; }
            if (tk.n_signals >= LS_TRACK_MAX_SIGNALS) { rc = LS_TRK_ELIMIT; break; }
            for (uint32_t i = 0; i < tk.n_signals; i++)
                if (tk.signals[i].id == id) { rc = LS_TRK_EDUP; break; }
            if (rc) break;
            tk.signals[tk.n_signals++] = (ls_signal_t){ (uint32_t)id, p, a };
        } else if (!strcmp(d, "speed")) {
            uint64_t s, e; int32_t v;
            if (nt != 4 || parse_u64(tok[1], &s) || parse_u64(tok[2], &e) ||
                parse_i32(tok[3], &v)) { rc = LS_TRK_ESYNTAX; break; }
            if (e <= s || v <= 0) { rc = LS_TRK_ERANGE; break; }
            if (tk.n_speed >= LS_TRACK_MAX_SPEED) { rc = LS_TRK_ELIMIT; break; }
            tk.speed[tk.n_speed++] = (ls_restr_t){ s, e, v };
        } else if (!strcmp(d, "gradient")) {
            uint64_t s, e; int32_t g;
            if (nt != 4 || parse_u64(tok[1], &s) || parse_u64(tok[2], &e) ||
                parse_i32(tok[3], &g)) { rc = LS_TRK_ESYNTAX; break; }
            if (e <= s || g < -100 || g > 100) { rc = LS_TRK_ERANGE; break; }
            if (tk.n_grad >= LS_TRACK_MAX_GRAD) { rc = LS_TRK_ELIMIT; break; }
            tk.grad[tk.n_grad++] = (ls_grad_t){ s, e, g };
        } else if (!strcmp(d, "train")) {
            int32_t *f, v;
            if (nt != 3 || !(f = train_field(&tk.train, tok[1])) || parse_i32(tok[2], &v)) {
                rc = LS_TRK_ESYNTAX; break;
            }
            *f = v;
        } else if (!strcmp(d, "end")) {
            if (nt != 1) { rc = LS_TRK_ESYNTAX; break; }
            have_end = 1;
        } else {
            rc = LS_TRK_ESYNTAX;
        }
    }

    if (rc == LS_TRK_OK) {
        lineno = 0;   /* global checks */
        if (!have_header || !have_length || tk.line_speed_mm_s <= 0 || !have_end) {
            rc = LS_TRK_EMISSING;
        } else if (tk.start_mm > tk.length_mm || ls_train_valid(&tk.train) != 0) {
            rc = LS_TRK_ERANGE;
        } else {
            for (uint32_t i = 0; i < tk.n_signals; i++)
                if (tk.signals[i].pos_mm > tk.length_mm) rc = LS_TRK_ERANGE;
            for (uint32_t i = 0; i < tk.n_speed; i++)
                if (tk.speed[i].end_mm > tk.length_mm) rc = LS_TRK_ERANGE;
            for (uint32_t i = 0; i < tk.n_grad; i++)
                if (tk.grad[i].end_mm > tk.length_mm) rc = LS_TRK_ERANGE;
        }
    }
    if (rc != LS_TRK_OK) {
        if (err_line) *err_line = lineno;
        return rc;
    }
    *out = tk;
    return LS_TRK_OK;
}

int ls_track_load(const char *path, ls_track_t *out, int *err_line)
{
    static char buf[65536];   /* not re-entrant: load at start-up only */
    if (err_line) *err_line = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return LS_TRK_EIO;
    size_t n = fread(buf, 1, sizeof buf, f);
    int overflow = (n == sizeof buf);
    int err = ferror(f);
    fclose(f);
    if (err) return LS_TRK_EIO;
    if (overflow) return LS_TRK_ELIMIT;
    return ls_track_parse(buf, n, out, err_line);
}

const char *ls_track_strerror(int rc)
{
    switch (rc) {
    case LS_TRK_OK:       return "ok";
    case LS_TRK_ESYNTAX:  return "syntax error";
    case LS_TRK_EVERSION: return "unsupported format version";
    case LS_TRK_ERANGE:   return "value out of range";
    case LS_TRK_ELIMIT:   return "table or line limit exceeded";
    case LS_TRK_EMISSING: return "required directive missing (ls_track/length_mm/line_speed_mm_s/end)";
    case LS_TRK_EDUP:     return "duplicate signal id";
    case LS_TRK_EIO:      return "cannot read file";
    default:              return "unknown error";
    }
}

uint64_t ls_track_next_danger(const ls_track_t *t, const uint8_t *aspect, uint64_t from_mm)
{
    uint64_t best = t->length_mm;
    for (uint32_t i = 0; i < t->n_signals; i++)
        if (aspect[i] == LS_ASPECT_DANGER && t->signals[i].pos_mm >= from_mm &&
            t->signals[i].pos_mm < best)
            best = t->signals[i].pos_mm;
    return best;
}

void ls_ma_init(ls_ma_t *ma, const ls_track_t *t, uint64_t front_mm)
{
    memset(ma, 0, sizeof *ma);
    for (uint32_t i = 0; i < t->n_signals; i++) ma->aspect[i] = t->signals[i].aspect;
    ma->eoa_mm = ls_track_next_danger(t, ma->aspect, front_mm);
}

int ls_ma_apply(ls_ma_t *ma, const ls_track_t *t, const ls_ma_update_t *u, uint64_t front_mm)
{
    if (u->aspect > LS_ASPECT_CLEAR) return -1;
    if (u->eoa_mm > t->length_mm) return -1;
    uint32_t idx = UINT32_MAX;
    for (uint32_t i = 0; i < t->n_signals; i++)
        if (t->signals[i].id == u->signal_id) idx = i;
    if (idx == UINT32_MAX) return -1;

    ma->aspect[idx] = u->aspect;
    if (u->eoa_mm != 0) {
        ma->eoa_mm = u->eoa_mm;
    } else {
        /* Search from the front, but never skip a danger signal the train has
         * already passed (a tripped train keeps its passed EoA). */
        const uint64_t from = front_mm < ma->eoa_mm ? front_mm : ma->eoa_mm;
        ma->eoa_mm = ls_track_next_danger(t, ma->aspect, from);
    }
    return 0;
}

void ls_track_profile(const ls_track_t *t, const ls_ma_t *ma, ls_profile_t *p)
{
    p->eoa_mm = ma->eoa_mm;
    /* The buffer stop has no overlap. */
    p->svl_mm = (ma->eoa_mm >= t->length_mm) ? t->length_mm : ma->eoa_mm + t->overlap_mm;
    p->line_speed_mm_s = t->line_speed_mm_s;
    p->n_restr = t->n_speed;
    for (uint32_t i = 0; i < t->n_speed; i++) p->restr[i] = t->speed[i];
}
