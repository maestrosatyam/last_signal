/* LAST SIGNAL — Driver Advisory System (DAS) inference. Portable C11.
 *
 * A small MLP (6 -> 24 -> 24 -> 3, ReLU, softmax) trained OFFLINE on the host
 * (host/das_train/train_das.py, numpy only) to imitate an energy-optimal
 * dynamic-programming driving policy computed on the SIMULATED plant physics.
 * Weights are exported to das_weights.h. Output: 0 power, 1 coast, 2 brake.
 *
 * Non-vital and advisory only: secpol confines the das process to sending
 * LS_MSG_ADVICE to the dmi. */
#ifndef LS_DAS_MLP_H
#define LS_DAS_MLP_H

#include <stdint.h>
#include "../common/ls_proto.h"

#define DAS_N_IN 6

typedef struct { float x[DAS_N_IN]; } das_features_t;

/* Feature construction (must match host/das_train/train_das.py::features). */
void das_features_from(das_features_t *f, int32_t speed_mm_s, int64_t dist_to_eoa_mm,
                       int32_t static_limit_mm_s, int32_t gradient_permille,
                       int32_t v_permitted_mm_s);
/* Runs the model; fills action, confidence_pct, model_out (softmax). Does not
 * touch inference_us (the caller times it). */
void das_infer(const das_features_t *f, ls_advice_t *out);
const char *das_model_name(void);
/* Implements ls_das_infer_fn (target/common/ls_das_hook.h). Needs plant/plant_model.c. */
int das_infer_status(const ls_status_t *st, ls_advice_t *out);
int das_have_weights(void);
/* Advice hold (ls_proto.h "Advice hold"): 1 while the protection intervenes
 * (brake_level >= SERVICE, or mode INT_SB / INT_EB / TRIP). */
int  das_should_hold(const ls_status_t *st);
/* If das_should_hold(st): action = LS_ADVICE_SUSPENDED, confidence 0
 * (model_out kept for the record). Returns 1 if held. */
int  das_apply_hold(const ls_status_t *st, ls_advice_t *out);

#endif
