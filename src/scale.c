#include "memcat/feature.h"
#include "memcat/scale.h"
#include "memcat/util.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void memcat_scale_config_init(memcat_scale_config *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->mode = MEMCAT_BENCH_READ;
    cfg->run_mode = MEMCAT_RUN_FIXED_SIZE;
    cfg->size_bytes = 64ULL * 1024ULL * 1024ULL;
    cfg->warmup = 1;
    cfg->repeats = 1;
    cfg->warmup_time_ns = 0;
    cfg->duration_seconds = 1.0;
    cfg->alignment = 64;
    cfg->inner_iterations = 1;
    cfg->placement = MEMCAT_BUFFERS_SEPARATE;
    cfg->kernel = MEMCAT_KERNEL_AUTO;
    cfg->qos = MEMCAT_QOS_DEFAULT;
    cfg->affinity_cpus = NULL;
    cfg->affinity_cpu_count = 0;
    cfg->write_seed = MEMCAT_DEFAULT_WRITE_SEED;
    cfg->thread_counts = NULL;
    cfg->thread_count_count = 0;
}

static void scale_bench_config_from(const memcat_scale_config *cfg, unsigned threads,
                                    memcat_bench_config *bc)
{
    memcat_bench_config_init(bc);
    bc->mode = cfg->mode;
    bc->run_mode = cfg->run_mode;
    bc->size_bytes = cfg->size_bytes;
    bc->threads = threads;
    bc->warmup = cfg->warmup;
    bc->repeats = cfg->repeats;
    bc->warmup_time_ns = cfg->warmup_time_ns;
    bc->duration_seconds = cfg->duration_seconds;
    bc->alignment = cfg->alignment;
    bc->placement = cfg->placement;
    bc->inner_iterations = cfg->inner_iterations;
    bc->kernel = cfg->kernel;
    bc->qos = cfg->qos;
    bc->affinity_cpus = cfg->affinity_cpus;
    bc->affinity_cpu_count = cfg->affinity_cpu_count;
    bc->write_seed = cfg->write_seed;
}

bool memcat_scale_validate(const memcat_scale_config *cfg, char *err, size_t errlen)
{
    if (cfg == NULL) {
        memcat_set_error(err, errlen, "missing scale configuration");
        return false;
    }
    if (cfg->mode != MEMCAT_BENCH_READ && cfg->mode != MEMCAT_BENCH_WRITE &&
        cfg->mode != MEMCAT_BENCH_COPY) {
        memcat_set_error(err, errlen,
                         "scale supports read, write and copy benchmarks (latency is "
                         "single-threaded)");
        return false;
    }
    if (cfg->thread_counts == NULL || cfg->thread_count_count == 0) {
        memcat_set_error(err, errlen, "scale requires at least one thread count");
        return false;
    }
    if (cfg->thread_count_count > MEMCAT_MAX_THREADS) {
        memcat_set_error(err, errlen, "too many thread counts for scale (maximum %u)",
                         MEMCAT_MAX_THREADS);
        return false;
    }
    for (size_t i = 0; i < cfg->thread_count_count; i++) {
        unsigned t = cfg->thread_counts[i];
        if (t < 1 || t > MEMCAT_MAX_THREADS) {
            memcat_set_error(err, errlen, "thread count %u is outside the supported range 1-%u",
                             t, MEMCAT_MAX_THREADS);
            return false;
        }
        if (i > 0 && t <= cfg->thread_counts[i - 1]) {
            memcat_set_error(err, errlen,
                             "thread counts for scale must be strictly increasing (%u after %u)",
                             t, cfg->thread_counts[i - 1]);
            return false;
        }
        memcat_bench_config bc;
        scale_bench_config_from(cfg, t, &bc);
        if (!memcat_bench_validate(&bc, err, errlen)) {
            return false;
        }
    }
    return true;
}

void memcat_scale_result_free(memcat_scale_result *result)
{
    if (result == NULL) {
        return;
    }
    if (result->runs != NULL) {
        for (size_t i = 0; i < result->run_count; i++) {
            memcat_bench_result_free(&result->runs[i].bench);
        }
        free(result->runs);
    }
    memset(result, 0, sizeof(*result));
}

static void prefix_error(char *err, size_t errlen, const char *prefix)
{
    char saved[192];
    snprintf(saved, sizeof(saved), "%s", err != NULL ? err : "");
    memcat_set_error(err, errlen, "%s: %s", prefix, saved);
}

bool memcat_scale_run(const memcat_scale_config *cfg, memcat_scale_result *result,
                      char *err, size_t errlen)
{
    memset(result, 0, sizeof(*result));
    if (!memcat_scale_validate(cfg, err, errlen)) {
        return false;
    }

    const size_t count = cfg->thread_count_count;
    result->runs = (memcat_scale_entry *)calloc(count, sizeof(memcat_scale_entry));
    if (result->runs == NULL) {
        memcat_set_error(err, errlen, "out of memory while preparing scale runs");
        return false;
    }
    result->run_count = count;
    result->mode = cfg->mode;
    result->run_mode = cfg->run_mode;
    result->size_bytes = cfg->size_bytes;
    result->warmup = cfg->warmup;
    result->repeats = cfg->repeats;
    result->warmup_time_ns = cfg->warmup_time_ns;
    result->duration_seconds = cfg->duration_seconds;
    result->alignment = cfg->alignment;
    result->inner_iterations = cfg->inner_iterations;
    result->placement = cfg->placement;

    for (size_t i = 0; i < count; i++) {
        const unsigned threads = cfg->thread_counts[i];
        memcat_scale_entry *run = &result->runs[i];
        run->threads = threads;

        memcat_bench_config bc;
        scale_bench_config_from(cfg, threads, &bc);
        if (!memcat_bench_run(&bc, &run->bench, err, errlen)) {
            char prefix[64];
            snprintf(prefix, sizeof(prefix), "scale run with %u thread%s failed", threads,
                     threads == 1 ? "" : "s");
            prefix_error(err, errlen, prefix);
            memcat_scale_result_free(result);
            return false;
        }
        run->allocated_bytes_total = run->bench.allocated_bytes_total;

        double *values = (double *)malloc((size_t)threads * sizeof(double));
        if (values == NULL) {
            memcat_set_error(err, errlen, "out of memory while summarising scale results");
            memcat_scale_result_free(result);
            return false;
        }
        for (unsigned t = 0; t < threads; t++) {
            values[t] = run->bench.per_thread[t].gbps.median;
        }
        memcat_stats per_thread = memcat_stats_compute(values, threads);
        free(values);
        run->per_thread_median_gbps = per_thread.median;
        run->per_thread_min_gbps = per_thread.min;
        run->per_thread_max_gbps = per_thread.max;
    }

    snprintf(result->kernel_name, sizeof(result->kernel_name), "%s", result->runs[0].bench.kernel_name);

    const memcat_scale_entry *baseline = NULL;
    for (size_t i = 0; i < count; i++) {
        if (result->runs[i].threads == 1) {
            baseline = &result->runs[i];
            result->has_baseline = true;
            result->baseline_threads = 1;
            break;
        }
    }
    if (baseline != NULL && baseline->bench.aggregate_gbps.median > 0.0) {
        const double baseline_gbps = baseline->bench.aggregate_gbps.median;
        for (size_t i = 0; i < count; i++) {
            memcat_scale_entry *run = &result->runs[i];
            run->has_baseline = true;
            run->speedup = run->bench.aggregate_gbps.median / baseline_gbps;
            run->efficiency_pct = run->speedup / (double)run->threads * 100.0;
        }
    }
    return true;
}
