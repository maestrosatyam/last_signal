/* LAST SIGNAL — convert a parsed track.txt (target/common/track.h) into the
 * SIMULATED plant's track model. Portable C11. */
#ifndef LS_PLANT_TRACK_H
#define LS_PLANT_TRACK_H
#include "plant_model.h"
#include "../common/track.h"
/* Returns 0, or -1 if the track exceeds the plant's fixed limits. */
int lsp_track_from(lsp_track_t *out, const ls_track_t *in);
/* Returns 0 if a and b describe the same line (signals, restrictions, gradients). */
int lsp_track_equal(const lsp_track_t *a, const lsp_track_t *b);
#endif
