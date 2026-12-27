#ifndef MEMCAT_SWEEP_H
#define MEMCAT_SWEEP_H

#include "memcat/feature.h"
#include "memcat/bench.h"
#include "memcat/memcat.h"
#include "memcat/platform.h"
#include "memcat/stats.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MEMCAT_SWEEP_DEFAULT_MIN (4ULL * 1024ULL)
#define MEMCAT_SWEEP_DEFAULT_MAX (512ULL * 1024ULL * 1024ULL)
#define MEMCAT_SWEEP_DEFAULT_FACTOR 2.0
#define MEMCAT_SWEEP_DEFAULT_WARMUP 2u
#define MEMCAT_SWEEP_DEFAULT_REPEATS 5u
#define MEMCAT_SWEEP_MIN_SAMPLE_BYTES (8ULL * 1024ULL * 1024ULL)
#define MEMCAT_SWEEP_MIN_SAMPLE_ACCESSES 262144ULL
#define MEMCAT_SWEEP_DEFAULT_BW_DROP_PCT 15.0
#define MEMCAT_SWEEP_DEFAULT_LATENCY_JUMP_PCT 25.0
#define MEMCAT_SWEEP_MAX_POINTS 100000u

typedef enum {
    MEMCAT_SWEEP_BANDWIDTH = 0,
    MEMCAT_SWEEP_LATENCY
} memcat_sweep_metric;

typedef struct {
    uint64_t size_bytes;         /* requested working-set size for this point */
    uint64_t effective_bytes;    /* latency: nodes * stride; bandwidth: size_bytes */
    uint64_t inner_iterations;   /* bandwidth: kernel passes per worker per sample;
                                    latency: passes per sample */
    unsigned sample_count;
    double *sample_values;       /* [sample_count] GB/s (bandwidth) or ns (latency) */
    memcat_stats bandwidth;      /* aggregate GB/s statistics (bandwidth sweep) */
    memcat_stats latency_ns;     /* latency statistics (latency sweep) */

    /* Transition analysis relative to the previous size. */
    double change_pct;           /* signed % change of the median metric vs previous point */
    bool candidate_boundary;     /* heuristic: significant drop (BW) or rise (latency) */
    char near_cache[128];        /* OS-reported cache size(s) in (prev_size, size]; if any */
} memcat_sweep_point;

typedef struct {
    memcat_sweep_metric metric;
    memcat_bench_mode bench_mode; /* read/write/copy (bandwidth sweep) */
    uint64_t min_size;
    uint64_t max_size;
    double factor;
    unsigned threads;
    unsigned warmup;
    unsigned repeats;
    uint64_t warmup_time_ns;         /* minimum untimed warm-up time per point */
    uint64_t min_sample_bytes;       /* bandwidth: minimum payload per worker per sample */
    uint64_t min_sample_duration_ns; /* minimum duration of each timed sample (0 = off) */
    uint64_t alignment;
    memcat_kernel_t kernel;
    memcat_qos_t qos;
    const int *affinity_cpus;
    size_t affinity_cpu_count;
    memcat_buffer_placement placement;
    uint64_t write_seed;
    /* Latency sweep parameters */
    uint64_t stride_bytes;
    uint64_t passes;
    uint64_t seed;
    uint64_t min_sample_accesses; /* latency: minimum dependent loads per sample */
    /* Transition detection thresholds (percent) */
    double bandwidth_drop_threshold_pct;
    double latency_increase_threshold_pct;
} memcat_sweep_config;

typedef struct {
    memcat_sweep_metric metric;
    memcat_bench_mode bench_mode;
    uint64_t min_size;
    uint64_t max_size;
    double factor;
    unsigned threads;
    unsigned warmup;
    unsigned repeats;
    uint64_t alignment;
    memcat_buffer_placement placement;
    char kernel_name[24];
    uint64_t warmup_time_ns;
    uint64_t min_sample_duration_ns;
    uint64_t stride_bytes;
    uint64_t passes_configured;
    uint64_t seed;
    uint64_t min_sample_bytes;
    uint64_t min_sample_accesses;
    double bandwidth_drop_threshold_pct;
    double latency_increase_threshold_pct;
    memcat_sweep_point *points;
    size_t point_count;
    size_t candidate_count;
} memcat_sweep_result;

void memcat_sweep_config_init(memcat_sweep_config *cfg);
bool memcat_sweep_validate(const memcat_sweep_config *cfg, char *err, size_t errlen);

/*
 * Generate geometric working-set sizes from min to max (both inclusive),
 * stepping by factor and rounding intermediate sizes to a relative
 * granularity of at most ~1.6% (a power-of-two multiple capped at 1 MiB).
 */
bool memcat_sweep_build_sizes(uint64_t min_size, uint64_t max_size, double factor,
                              uint64_t **out_sizes, size_t *out_count, char *err,
                              size_t errlen);

/*
 * Analyze adjacent sweep points: fills change_pct, candidate_boundary and
 * near_cache for every point after the first.  A bandwidth drop of at least
 * `bw_drop_pct` percent or a latency increase of at least `latency_jump_pct`
 * percent is flagged.  This is only a heuristic: a transition is never
 * asserted to be a specific cache level.  Returns the number of candidates.
 * `cache` may be NULL; when provided, OS-reported capacities that fall inside
 * a candidate interval are noted for context.
 */
size_t memcat_sweep_analyze(memcat_sweep_point *points, size_t count,
                            memcat_sweep_metric metric, double bw_drop_pct,
                            double latency_jump_pct, const memcat_cache_info *cache);

bool memcat_sweep_run(const memcat_sweep_config *cfg, const memcat_cache_info *cache,
                      memcat_sweep_result *result, char *err, size_t errlen);
void memcat_sweep_result_free(memcat_sweep_result *result);

#endif /* MEMCAT_SWEEP_H */
