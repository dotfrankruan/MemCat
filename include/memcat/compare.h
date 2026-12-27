#ifndef MEMCAT_COMPARE_H
#define MEMCAT_COMPARE_H

#include "memcat/feature.h"
#include "memcat/bench.h"
#include "memcat/memcat.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    memcat_kernel_t kernel;
    char name[24];
    char arch[16];
    char isa[24];
    char description[160];
    bool compiled;
    bool runtime_supported;
    bool available;
    bool executed;
    char skip_reason[256];
    memcat_bench_result bench; /* valid when executed == true */
    bool has_scalar_baseline;
    double median_gbps;
    double speedup_vs_scalar; /* 0 when no scalar baseline or scalar value is 0 */
    bool checksum_matches_scalar;
} memcat_compare_entry;

typedef struct {
    memcat_bench_mode mode;
    memcat_run_mode run_mode;
    unsigned threads;
    uint64_t size_bytes;
    uint64_t alignment;
    unsigned warmup;
    unsigned repeats;
    uint64_t warmup_time_ns;
    uint64_t min_sample_duration_ns;
    double duration_seconds;
    uint64_t duration_ns;
    memcat_buffer_placement placement;
    uint64_t write_seed;
    memcat_qos_t qos;
    bool qos_applied;
    bool affinity_requested;
    bool affinity_applied;
    int *affinity_cpus;
    size_t affinity_cpu_count;
    memcat_compare_entry *entries;
    size_t entry_count;
    size_t executed_count;
    bool has_scalar_baseline;
    double scalar_median_gbps;
} memcat_compare_result;

/*
 * Measure every compiled+runtime-supported backend under one identical
 * memcat_bench_config (base->kernel is ignored).  Backends that are not
 * compiled or not supported by the current CPU/OS are listed with their
 * reason and are never executed.  Speedup and checksum agreement are relative
 * to the scalar baseline.
 */
bool memcat_compare_run(const memcat_bench_config *base, memcat_compare_result *result,
                        char *err, size_t errlen);
void memcat_compare_result_free(memcat_compare_result *result);

#endif /* MEMCAT_COMPARE_H */
