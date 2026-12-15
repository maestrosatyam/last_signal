/* LAST SIGNAL — track description (track.txt) parser and movement authority.
 * Portable C11, no allocation, no JSON dependency.
 *
 * track.txt FORMAT, version 1 (line oriented, ASCII):
 *   - '#' starts a comment (to end of line); blank lines are ignored.
 *   - Tokens are separated by spaces/tabs. Integers are decimal.
 *   - Units: mm, mm/s, mm/s^2, ms, permille. Positions are track coordinates.
 *   - Directives (one per line):
 *       ls_track 1                       REQUIRED first directive (format version)
 *       name <word>                      optional, <= 31 chars
 *       length_mm <u64>                  REQUIRED, end of line = buffer stop
 *       line_speed_mm_s <i32>            REQUIRED, > 0
 *       overlap_mm <u64>                 default 50000 (SvL = EoA + overlap)
 *       start_mm <u64>                   train front position when odometer = 0 (default 0)
 *       signal <id> <pos_mm> <aspect>    aspect: danger | caution | clear (initial)
 *       speed <start_mm> <end_mm> <v_mm_s>       static restriction on [start, end)
 *       gradient <start_mm> <end_mm> <permille>  PLANT ONLY (onboard ignores; documented omission)
 *       train <key> <value>              train data, keys = ls_train_t field names
 *                                        (a_eb_mm_s2, a_acc_mm_s2, t_detect_ms, t_traction_ms,
 *                                         t_be_ms, t_bs_ms, t_warning_ms, t_driver_ms, t_ind_ms,
 *                                         dv_warning_mm_s, dv_sbi_mm_s, dv_ebi_mm_s,
 *                                         v_max_mm_s, v_standstill_mm_s); defaults otherwise
 *       end                              REQUIRED last directive (detects truncation)
 *   - Signal ids are unique and non-zero; positions lie in [0, length_mm].
 *   - Unknown directives, extra tokens, bad numbers or limits exceeded are errors.
 *
 * The plant reads everything; the enforcer uses only what an onboard unit
 * would know (signals/MA, speed restrictions, train data) — never plant truth.
 */
#ifndef LS_TRACK_H
#define LS_TRACK_H

#include <stddef.h>
#include <stdint.h>

#include "ls_proto.h"
#include "supervision.h"

#define LS_TRACK_FORMAT_VERSION 1
#define LS_TRACK_MAX_SIGNALS 32
#define LS_TRACK_MAX_SPEED   LS_SUP_MAX_RESTR
#define LS_TRACK_MAX_GRAD    64
#define LS_TRACK_MAX_LINE    256

enum { LS_ASPECT_DANGER = 0, LS_ASPECT_CAUTION = 1, LS_ASPECT_CLEAR = 2 };

typedef struct { uint32_t id; uint64_t pos_mm; uint8_t aspect; } ls_signal_t;
typedef struct { uint64_t start_mm, end_mm; int32_t permille; } ls_grad_t;

typedef struct {
    char       name[32];
    uint64_t   length_mm;
    int32_t    line_speed_mm_s;
    uint64_t   overlap_mm;
    uint64_t   start_mm;
    uint32_t   n_signals;
    ls_signal_t signals[LS_TRACK_MAX_SIGNALS];
    uint32_t   n_speed;
    ls_restr_t speed[LS_TRACK_MAX_SPEED];
    uint32_t   n_grad;
    ls_grad_t  grad[LS_TRACK_MAX_GRAD];
    ls_train_t train;
} ls_track_t;

/* Error codes (negative). *err_line receives the 1-based line (0 if global). */
enum {
    LS_TRK_OK = 0, LS_TRK_ESYNTAX = -1, LS_TRK_EVERSION = -2, LS_TRK_ERANGE = -3,
    LS_TRK_ELIMIT = -4, LS_TRK_EMISSING = -5, LS_TRK_EDUP = -6, LS_TRK_EIO = -7,
};

/* Parse text[0..len). On failure *out is NOT modified. */
int ls_track_parse(const char *text, size_t len, ls_track_t *out, int *err_line);
/* Read and parse a file (max 64 KiB). On failure *out is NOT modified. */
int ls_track_load(const char *path, ls_track_t *out, int *err_line);
const char *ls_track_strerror(int rc);

/* ---- Movement authority (onboard view) ------------------------------------- */
typedef struct {
    uint64_t eoa_mm;
    uint8_t  aspect[LS_TRACK_MAX_SIGNALS];   /* indexed like track->signals */
} ls_ma_t;

/* First signal at danger with pos >= from_mm, else the buffer stop (length). */
uint64_t ls_track_next_danger(const ls_track_t *t, const uint8_t *aspect, uint64_t from_mm);
void     ls_ma_init(ls_ma_t *ma, const ls_track_t *t, uint64_t front_mm);
/* Apply LS_MSG_MA_UPDATE. eoa_mm != 0 is an explicit authority (RBC-like);
 * eoa_mm == 0 means "derive EoA from aspects". Returns 0, or -1 for an
 * unknown signal id / bad aspect / EoA beyond the line (no mutation). */
int      ls_ma_apply(ls_ma_t *ma, const ls_track_t *t, const ls_ma_update_t *u, uint64_t front_mm);
/* Build the supervision profile from track + MA. */
void     ls_track_profile(const ls_track_t *t, const ls_ma_t *ma, ls_profile_t *p);

#endif /* LS_TRACK_H */
