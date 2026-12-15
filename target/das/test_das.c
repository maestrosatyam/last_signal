/* Host test: C DAS inference vs numpy reference on held-out DP states.
 * usage: test_das host/das_train/heldout.csv */
#define _POSIX_C_SOURCE 200809L
#include "das_mlp.h"
#include "../common/ls_das_hook.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static double now_s(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

int main(int argc, char **argv) {
    int fails = 0;
    /* feature construction sanity */
    das_features_t f;
    das_features_from(&f, 22222, 6000000, 44444, -6, 30000);
    if (fabsf(f.x[0] - 0.5f) > 1e-3f || f.x[1] != 1.0f || fabsf(f.x[3] + 0.6f) > 1e-6f) {
        fprintf(stderr, "FAIL feature construction\n"); fails++;
    }
    {   /* hook signature check + call */
        ls_das_infer_fn fn = das_infer_status;
        ls_status_t st; memset(&st, 0, sizeof st);
        st.speed_mm_s = 30000; st.pos_mm = 2500000; st.eoa_mm = 4300000; st.v_permitted_mm_s = 40000;
        ls_advice_t a;
        if (fn(&st, &a) != 0 || a.action > 2) { fprintf(stderr, "FAIL das_infer_status\n"); fails++; }
    }
    if (!das_have_weights()) { printf("test_das: no trained weights compiled in (SKIP accuracy)\n"); return fails; }
    FILE *in = fopen(argc > 1 ? argv[1] : "heldout.csv", "r");
    if (!in) { perror("heldout.csv"); return 1; }
    char line[512];
    int n = 0, agree = 0, correct = 0;
    double maxdiff = 0, t_total = 0;
    while (fgets(line, sizeof line, in)) {
        if (line[0] == '#') continue;
        double v[10]; int k = 0;
        char *s = line, *e;
        while (k < 10) { v[k] = strtod(s, &e); if (e == s) break; k++; s = e; if (*s == ',') s++; }
        if (k != 10) continue;
        for (int i = 0; i < 6; i++) f.x[i] = (float)v[i];
        ls_advice_t a;
        double t0 = now_s();
        das_infer(&f, &a);
        t_total += now_s() - t0;
        int ref = 0;
        for (int j = 1; j < 3; j++) if (v[7 + j] > v[7 + ref]) ref = j;
        for (int j = 0; j < 3; j++) { double d = fabs(a.model_out[j] - v[7 + j]); if (d > maxdiff) maxdiff = d; }
        agree += a.action == ref;
        correct += a.action == (int)v[6];
        n++;
    }
    fclose(in);
    {   /* advice hold while the protection intervenes (ls_proto.h "Advice hold") */
        ls_status_t st; memset(&st, 0, sizeof st);
        st.mode = LS_MODE_FS; st.speed_mm_s = 20000; st.eoa_mm = 3000000; st.v_permitted_mm_s = 30000;
        ls_advice_t a;
        if (das_infer_status(&st, &a) != 0 || a.action == LS_ADVICE_SUSPENDED) { fprintf(stderr, "FAIL hold in FS\n"); fails++; }
        const uint8_t lv[] = { LS_BRAKE_SERVICE, LS_BRAKE_EMERGENCY };
        for (int i = 0; i < 2; i++) {
            st.brake_level = lv[i];
            das_infer_status(&st, &a);
            if (a.action != LS_ADVICE_SUSPENDED || a.confidence_pct != 0) { fprintf(stderr, "FAIL hold brake %u\n", lv[i]); fails++; }
        }
        st.brake_level = 0; st.mode = LS_MODE_TRIP;
        if (!das_should_hold(&st)) { fprintf(stderr, "FAIL hold TRIP\n"); fails++; }
        st.mode = LS_MODE_WRN;
        if (das_should_hold(&st)) { fprintf(stderr, "FAIL no hold in WRN\n"); fails++; }
    }
    if (n == 0 || maxdiff > 1e-3 || agree < n - 2) { fprintf(stderr, "FAIL C vs numpy\n"); fails++; }
    printf("test_das (host Linux): %d held-out samples, C==numpy argmax %d/%d, max |p diff| %.2e, "
           "C accuracy vs DP labels %.2f%%, mean inference %.2f us  %s\n  model: %s\n",
           n, agree, n, maxdiff, 100.0 * correct / (n ? n : 1), 1e6 * t_total / (n ? n : 1),
           fails ? "FAIL" : "PASS", das_model_name());
    return fails ? 1 : 0;
}
