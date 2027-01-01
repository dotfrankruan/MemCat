#ifndef MEMCAT_MEMCAT_H
#define MEMCAT_MEMCAT_H

#include "memcat/feature.h"
#include "memcat/version.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ------------------------------------------------------------------------- */
/* Units and conversion constants                                            */
/* ------------------------------------------------------------------------- */

/*
 * Throughput is stored internally in GB/s (decimal, 10^9 bytes/s).  Because
 * 1 byte/ns == 10^9 bytes/s, a byte count divided by an elapsed time in
 * nanoseconds is numerically GB/s.  GiB/s uses 2^30 bytes/s, so
 *
 *     GiB/s = GB/s / 1.073741824        (1 GiB/s = 1.073741824 GB/s)
 *
 * 1 GB/s = 0.931322574615478515625 GiB/s.
 */
#define MEMCAT_MAX_THREADS 1024u
#define MEMCAT_MAX_REPEATS 1000000u
#define MEMCAT_MAX_WARMUP 1000000u
#define MEMCAT_MAX_LATENCY_PASSES 1000000000ULL

#define MEMCAT_NS_PER_SECOND 1000000000ULL
#define MEMCAT_BYTES_PER_GB 1000000000ULL
#define MEMCAT_BYTES_PER_GIB 1073741824ULL
#define MEMCAT_GB_TO_GIB 0.931322574615478515625
#define MEMCAT_GIB_TO_GB 1.073741824

static inline double memcat_gbps_to_gibps(double gbps)
{
    return gbps * MEMCAT_GB_TO_GIB;
}

static inline double memcat_gibps_to_gbps(double gibps)
{
    return gibps * MEMCAT_GIB_TO_GB;
}

/* ------------------------------------------------------------------------- */
/* Shared enumerations                                                       */
/* ------------------------------------------------------------------------- */

typedef enum {
    MEMCAT_KERNEL_AUTO = 0,
    MEMCAT_KERNEL_NEON,
    MEMCAT_KERNEL_SCALAR,
    MEMCAT_KERNEL_ASM,
    MEMCAT_KERNEL_SVE,
    MEMCAT_KERNEL_SVE2,
    MEMCAT_KERNEL_SSE2,
    MEMCAT_KERNEL_AVX2,
    MEMCAT_KERNEL_AVX512,
    MEMCAT_KERNEL_RVV,
    MEMCAT_KERNEL_VSX,
    MEMCAT_KERNEL_SSE2_ASM,
    MEMCAT_KERNEL_AVX2_ASM,
    MEMCAT_KERNEL_AVX512_ASM,
    MEMCAT_KERNEL_SVE_ASM,
    MEMCAT_KERNEL_SVE2_ASM,
    MEMCAT_KERNEL_RVV_ASM,
    MEMCAT_KERNEL_VSX_ASM,
    MEMCAT_KERNEL_COUNT
} memcat_kernel_t;

typedef enum {
    MEMCAT_BENCH_READ = 0,
    MEMCAT_BENCH_WRITE,
    MEMCAT_BENCH_COPY
} memcat_bench_mode;

typedef enum {
    MEMCAT_RUN_FIXED_SIZE = 0,
    MEMCAT_RUN_FIXED_DURATION
} memcat_run_mode;

typedef enum {
    MEMCAT_BUFFERS_SEPARATE = 0,
    MEMCAT_BUFFERS_SHARED
} memcat_buffer_placement;

typedef enum {
    MEMCAT_QOS_DEFAULT = 0,
    MEMCAT_QOS_USER_INTERACTIVE,
    MEMCAT_QOS_USER_INITIATED,
    MEMCAT_QOS_UTILITY,
    MEMCAT_QOS_BACKGROUND
} memcat_qos_t;

typedef enum {
    MEMCAT_UNITS_GB = 0,
    MEMCAT_UNITS_GIB
} memcat_units_t;

/* ------------------------------------------------------------------------- */
/* Name / parse helpers                                                      */
/* ------------------------------------------------------------------------- */

const char *memcat_kernel_name(memcat_kernel_t kernel);
bool memcat_kernel_parse(const char *text, memcat_kernel_t *out);

const char *memcat_bench_mode_name(memcat_bench_mode mode);
bool memcat_bench_mode_parse(const char *text, memcat_bench_mode *out);

const char *memcat_run_mode_name(memcat_run_mode mode);

const char *memcat_qos_name(memcat_qos_t qos);
bool memcat_qos_parse(const char *text, memcat_qos_t *out);

const char *memcat_units_name(memcat_units_t units);
bool memcat_units_parse(const char *text, memcat_units_t *out);

#endif /* MEMCAT_MEMCAT_H */
