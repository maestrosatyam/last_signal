/* Minimal host unit-test harness (no dependencies). Each test file defines
 * test functions and calls LS_RUN() for each in main(), then LS_DONE(). */
#ifndef LS_TEST_H
#define LS_TEST_H

#include <stdio.h>
#include <stdlib.h>

static int ls_t_checks, ls_t_failures;

#define CHECK(cond) do { ls_t_checks++; if (!(cond)) { ls_t_failures++; \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); ls_t_checks++; \
    if (_a != _b) { ls_t_failures++; fprintf(stderr, "FAIL %s:%d: %s == %s (%lld vs %lld)\n", \
    __FILE__, __LINE__, #a, #b, _a, _b); } } while (0)
#define LS_RUN(fn) do { int _f = ls_t_failures; fn(); \
    if (ls_t_failures != _f) fprintf(stderr, "  in %s\n", #fn); } while (0)
#define LS_DONE(name) do { \
    printf("%s %s: %d checks, %d failures\n", ls_t_failures ? "FAIL" : "PASS", name, \
           ls_t_checks, ls_t_failures); \
    return ls_t_failures ? EXIT_FAILURE : EXIT_SUCCESS; } while (0)

#endif
