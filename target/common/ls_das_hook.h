/* LAST SIGNAL — Driver Advisory System inference hook.
 * The platform engineer's DAS (target/das) implements this signature for its
 * C MLP inference so the sequential baseline (seqloop) can call the SAME
 * inference synchronously. In the isolated design the DAS is its own process
 * at prio 10 and never touches the vital path. */
#ifndef LS_DAS_HOOK_H
#define LS_DAS_HOOK_H

#include "ls_proto.h"

/* Returns 0 and fills *out, or a negative value on failure. */
typedef int (*ls_das_infer_fn)(const ls_status_t *st, ls_advice_t *out);

#endif /* LS_DAS_HOOK_H */
