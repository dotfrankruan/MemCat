#ifndef MEMCAT_SCALE_H
#define MEMCAT_SCALE_H

#include "memcat/feature.h"
#include "memcat/bench.h"
#include "memcat/memcat.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    memcat_bench_mode mode;
    memcat_run_mode run_mode;
    uint64_t size_bytes; /* per-thread working set */
    unsigned warmup;
    unsigned repeats;
    uint64_t warmup_time_ns;
    double duration_seconds;
    uint64_t alignment;
    uint64_t inner_iterations; /* fixed-size mode passes per sample */
    memcat_buffer_placement placement;
    memcat_kernel_t kernel;
    memcat_qos_t qos;
    const int *affinity_cpus;
    size_t affinity_cpu_count;
    uint64_t write_seed;
    const unsigned *thread_counts; /* strictly increasing, e.g. 1,2,4,6,8,10 */
    size_t thread_count_count;
} memcat_scale_config;

typedef struct {
    unsigned threads;
    uint64_t allocated_bytes_total;
    memcat_bench_result bench; /* full result including samples and per-thread data */
    double per_thread_median_gbps; /* median across threads of per-thread medians */
    double per_thread_min_gbps;
    double per_thread_max_gbps;
    double speedup;        /* aggregate median / one-thread aggregate median; 0 if no baseline */
    double efficiency_pct; /* speedup / threads * 100; 0 if no baseline */
    bool has_baseline;
} memcat_scale_entry;

typedef struct {
    memcat_bench_mode mode;
    memcat_run_mode run_mode;
    uint64_t size_bytes;
    unsigned warmup;
    unsigned repeats;
    uint64_t warmup_time_ns;
    double duration_seconds;
    uint64_t alignment;
    uint64_t inner_iterations;
    memcat_buffer_placement placement;
    char kernel_name[16];
    memcat_scale_entry *runs;
    size_t run_count;
    bool has_baseline;
    unsigned baseline_threads;
} memcat_scale_result;

void memcat_scale_config_init(memcat_scale_config *cfg);
bool memcat_scale_validate(const memcat_scale_config *cfg, char *err, size_t errlen);

/*
 * Run the same benchmark for every thread count in ascending order.  Each
 * thread count gets its own allocation, initialization, warm-up and
 * synchronised samples; speedup and efficiency are computed relative to the
 * one-thread run when it is present.
 */
bool memcat_scale_run(const memcat_scale_config *cfg, memcat_scale_result *result,
                      char *err, size_t errlen);
void memcat_scale_result_free(memcat_scale_result *result);

#endif /* MEMCAT_SCALE_H */
