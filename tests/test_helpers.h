#ifndef MEMCAT_TEST_HELPERS_H
#define MEMCAT_TEST_HELPERS_H

#include "memcat/feature.h"

#include <inttypes.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static int memcat_test_failures = 0;
static int memcat_test_checks = 0;

#define CHECK(cond)                                                            \
    do {                                                                       \
        memcat_test_checks++;                                                  \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            memcat_test_failures++;                                            \
        }                                                                      \
    } while (0)

#define CHECK_MSG(cond, ...)                                                   \
    do {                                                                       \
        memcat_test_checks++;                                                  \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s: ", __FILE__, __LINE__, #cond);    \
            fprintf(stderr, __VA_ARGS__);                                      \
            fprintf(stderr, "\n");                                             \
            memcat_test_failures++;                                            \
        }                                                                      \
    } while (0)

#define CHECK_U64(actual, expected)                                            \
    do {                                                                       \
        uint64_t a_ = (uint64_t)(actual);                                      \
        uint64_t e_ = (uint64_t)(expected);                                    \
        memcat_test_checks++;                                                  \
        if (a_ != e_) {                                                        \
            fprintf(stderr, "FAIL %s:%d: %s == %" PRIu64 ", expected %" PRIu64 "\n", \
                    __FILE__, __LINE__, #actual, a_, e_);                      \
            memcat_test_failures++;                                            \
        }                                                                      \
    } while (0)

#define CHECK_NEAR(actual, expected, tolerance)                                \
    do {                                                                       \
        double a_ = (double)(actual);                                          \
        double e_ = (double)(expected);                                        \
        double t_ = (double)(tolerance);                                       \
        memcat_test_checks++;                                                  \
        if (!(fabs(a_ - e_) <= t_)) {                                          \
            fprintf(stderr, "FAIL %s:%d: %s == %.12g, expected %.12g +/- %.3g\n", \
                    __FILE__, __LINE__, #actual, a_, e_, t_);                  \
            memcat_test_failures++;                                            \
        }                                                                      \
    } while (0)

#define RUN_TEST(fn)                                                           \
    do {                                                                       \
        int before_ = memcat_test_failures;                                    \
        fn();                                                                  \
        printf("%s %s\n", (memcat_test_failures == before_) ? "ok  " : "FAIL", #fn); \
    } while (0)

#define TEST_SUMMARY()                                                         \
    (printf("%d checks, %d failures\n", memcat_test_checks, memcat_test_failures), \
     memcat_test_failures == 0 ? 0 : 1)

#endif /* MEMCAT_TEST_HELPERS_H */
