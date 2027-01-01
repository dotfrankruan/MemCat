#include "memcat/feature.h"
#include "memcat/sweep.h"
#include "memcat/latency.h"
#include "memcat/util.h"

#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void memcat_sweep_config_init(memcat_sweep_config *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->metric = MEMCAT_SWEEP_BANDWIDTH;
    cfg->bench_mode = MEMCAT_BENCH_READ;
    cfg->min_size = MEMCAT_SWEEP_DEFAULT_MIN;
    cfg->max_size = MEMCAT_SWEEP_DEFAULT_MAX;
    cfg->factor = MEMCAT_SWEEP_DEFAULT_FACTOR;
    cfg->threads = 1;
    cfg->warmup = MEMCAT_SWEEP_DEFAULT_WARMUP;
    cfg->repeats = MEMCAT_SWEEP_DEFAULT_REPEATS;
    cfg->warmup_time_ns = 50ULL * 1000ULL * 1000ULL; /* 50 ms per point */
    cfg->min_sample_bytes = MEMCAT_SWEEP_MIN_SAMPLE_BYTES;
    cfg->min_sample_duration_ns = 500ULL * 1000ULL; /* 0.5 ms per timed sample */
    cfg->alignment = 64;
    cfg->kernel = MEMCAT_KERNEL_AUTO;
    cfg->qos = MEMCAT_QOS_DEFAULT;
    cfg->affinity_cpus = NULL;
    cfg->affinity_cpu_count = 0;
    cfg->placement = MEMCAT_BUFFERS_SEPARATE;
    cfg->write_seed = MEMCAT_DEFAULT_WRITE_SEED;
    cfg->stride_bytes = 0; /* caller resolves the default cache-line stride */
    cfg->passes = 4;
    cfg->seed = MEMCAT_DEFAULT_LATENCY_SEED;
    cfg->min_sample_accesses = MEMCAT_SWEEP_MIN_SAMPLE_ACCESSES;
    cfg->bandwidth_drop_threshold_pct = MEMCAT_SWEEP_DEFAULT_BW_DROP_PCT;
    cfg->latency_increase_threshold_pct = MEMCAT_SWEEP_DEFAULT_LATENCY_JUMP_PCT;
}

static uint64_t sweep_granularity(uint64_t size)
{
    uint64_t g = size / 64;
    if (g == 0) {
        g = 1;
    }
    unsigned highest = 0;
    uint64_t t = g;
    while ((t >>= 1) != 0) {
        highest++;
    }
    g = 1ULL << highest;
    if (g > (1ULL << 20)) {
        g = 1ULL << 20;
    }
    return g;
}

bool memcat_sweep_build_sizes(uint64_t min_size, uint64_t max_size, double factor,
                              uint64_t **out_sizes, size_t *out_count, char *err,
                              size_t errlen)
{
    *out_sizes = NULL;
    *out_count = 0;
    if (min_size < 64) {
        memcat_set_error(err, errlen, "minimum sweep size must be at least 64 bytes");
        return false;
    }
    if (max_size < min_size) {
        memcat_set_error(err, errlen,
                         "maximum sweep size (%" PRIu64 " bytes) must not be smaller than "
                         "minimum (%" PRIu64 " bytes)",
                         max_size, min_size);
        return false;
    }
    if (!isfinite(factor) || factor <= 1.0 || factor > 1000000.0) {
        memcat_set_error(err, errlen, "step factor must be greater than 1.0 and at most 1e6");
        return false;
    }

    uint64_t *sizes = NULL;
    size_t count = 0;
    size_t capacity = 0;
    uint64_t current = min_size;
    for (;;) {
        if (count >= MEMCAT_SWEEP_MAX_POINTS) {
            memcat_set_error(err, errlen,
                             "sweep would generate more than %u points; increase --factor or "
                             "narrow the range",
                             MEMCAT_SWEEP_MAX_POINTS);
            free(sizes);
            return false;
        }
        if (count == capacity) {
            size_t new_cap = capacity == 0 ? 16 : capacity * 2;
            if (new_cap > MEMCAT_SWEEP_MAX_POINTS) {
                new_cap = MEMCAT_SWEEP_MAX_POINTS;
            }
            uint64_t *grown = (uint64_t *)realloc(sizes, new_cap * sizeof(uint64_t));
            if (grown == NULL) {
                memcat_set_error(err, errlen, "out of memory while generating sweep sizes");
                free(sizes);
                return false;
            }
            sizes = grown;
            capacity = new_cap;
        }
        sizes[count++] = current;
        if (current >= max_size) {
            break;
        }

        uint64_t gran = sweep_granularity(current);
        long double raw = (long double)current * (long double)factor;
        long double units = floorl(raw / (long double)gran + 0.5L);
        if (units < 1.0L) {
            units = 1.0L;
        }
        long double next_ld = units * (long double)gran;
        uint64_t next = 0;
        if (next_ld >= (long double)max_size) {
            next = max_size;
        } else {
            next = (uint64_t)next_ld;
        }
        if (next <= current) {
            if (current > UINT64_MAX - gran) {
                next = max_size;
            } else {
                next = current + gran;
            }
        }
        if (next > max_size) {
            next = max_size;
        }
        current = next;
    }
    *out_sizes = sizes;
    *out_count = count;
    return true;
}

/* Passes per latency sample at one sweep point: the configured --passes, raised
 * so that each sample performs at least min_sample_accesses dependent loads. */
static uint64_t sweep_latency_passes(const memcat_sweep_config *cfg, uint64_t size)
{
    const uint64_t nodes = size / cfg->stride_bytes;
    uint64_t passes = cfg->passes;
    if (cfg->min_sample_accesses != 0 && nodes != 0) {
        const uint64_t needed =
            cfg->min_sample_accesses / nodes + (cfg->min_sample_accesses % nodes != 0);
        if (needed > passes) {
            passes = needed;
        }
    }
    return passes;
}

bool memcat_sweep_validate(const memcat_sweep_config *cfg, char *err, size_t errlen)
{
    if (cfg == NULL) {
        memcat_set_error(err, errlen, "missing sweep configuration");
        return false;
    }
    if (cfg->metric != MEMCAT_SWEEP_BANDWIDTH && cfg->metric != MEMCAT_SWEEP_LATENCY) {
        memcat_set_error(err, errlen, "unknown sweep metric");
        return false;
    }
    if (cfg->warmup > MEMCAT_MAX_WARMUP) {
        memcat_set_error(err, errlen, "warmup %u exceeds the supported maximum %u", cfg->warmup,
                         MEMCAT_MAX_WARMUP);
        return false;
    }
    if (cfg->repeats < 1 || cfg->repeats > MEMCAT_MAX_REPEATS) {
        memcat_set_error(err, errlen, "repeats %u is outside the supported range 1-%u",
                         cfg->repeats, MEMCAT_MAX_REPEATS);
        return false;
    }
    if (!isfinite(cfg->bandwidth_drop_threshold_pct) ||
        cfg->bandwidth_drop_threshold_pct <= 0.0 || cfg->bandwidth_drop_threshold_pct > 100.0) {
        memcat_set_error(err, errlen, "bandwidth drop threshold must be in (0, 100] percent");
        return false;
    }
    if (!isfinite(cfg->latency_increase_threshold_pct) ||
        cfg->latency_increase_threshold_pct <= 0.0) {
        memcat_set_error(err, errlen, "latency increase threshold must be greater than 0 percent");
        return false;
    }
    if (cfg->warmup_time_ns > 3600ULL * MEMCAT_NS_PER_SECOND) {
        memcat_set_error(err, errlen, "warm-up time must be at most 3600 seconds");
        return false;
    }
    if (cfg->min_sample_duration_ns > 3600ULL * MEMCAT_NS_PER_SECOND) {
        memcat_set_error(err, errlen, "minimum sample duration must be at most 3600 seconds");
        return false;
    }
    if (cfg->min_sample_bytes > (1ULL << 40)) {
        memcat_set_error(err, errlen, "minimum sample bytes must be at most 1 TiB");
        return false;
    }
    if (cfg->min_sample_accesses > 1000000000000ULL) {
        memcat_set_error(err, errlen, "minimum sample accesses must be at most 1e12");
        return false;
    }

    uint64_t *sizes = NULL;
    size_t count = 0;
    if (!memcat_sweep_build_sizes(cfg->min_size, cfg->max_size, cfg->factor, &sizes, &count, err,
                                  errlen)) {
        return false;
    }
    const uint64_t smallest = count > 0 ? sizes[0] : cfg->min_size;
    free(sizes);

    if (cfg->metric == MEMCAT_SWEEP_BANDWIDTH) {
        if (cfg->bench_mode != MEMCAT_BENCH_READ && cfg->bench_mode != MEMCAT_BENCH_WRITE &&
            cfg->bench_mode != MEMCAT_BENCH_COPY) {
            memcat_set_error(err, errlen, "unknown bandwidth benchmark mode for sweep");
            return false;
        }
        memcat_bench_config bc;
        memcat_bench_config_init(&bc);
        bc.mode = cfg->bench_mode;
        bc.run_mode = MEMCAT_RUN_FIXED_SIZE;
        bc.size_bytes = cfg->max_size;
        bc.threads = cfg->threads;
        bc.warmup = cfg->warmup;
        bc.repeats = cfg->repeats;
        bc.warmup_time_ns = cfg->warmup_time_ns;
        bc.min_sample_duration_ns = cfg->min_sample_duration_ns;
        bc.alignment = cfg->alignment;
        bc.placement = cfg->placement;
        bc.inner_iterations = 1;
        bc.kernel = cfg->kernel;
        bc.qos = cfg->qos;
        bc.affinity_cpus = cfg->affinity_cpus;
        bc.affinity_cpu_count = cfg->affinity_cpu_count;
        bc.write_seed = cfg->write_seed;
        if (!memcat_bench_validate(&bc, err, errlen)) {
            return false;
        }
    } else {
        if (cfg->threads != 1) {
            memcat_set_error(err, errlen,
                             "latency sweep is single-threaded; use --threads 1 (threads=%u)",
                             cfg->threads);
            return false;
        }
        if (cfg->placement == MEMCAT_BUFFERS_SHARED) {
            memcat_set_error(err, errlen, "--shared-buffer is not applicable to latency sweeps");
            return false;
        }
        if (cfg->stride_bytes < sizeof(uintptr_t)) {
            memcat_set_error(err, errlen, "latency stride must be at least %llu bytes",
                             (unsigned long long)sizeof(uintptr_t));
            return false;
        }
        if (cfg->stride_bytes % _Alignof(uintptr_t) != 0) {
            memcat_set_error(err, errlen, "latency stride must be a multiple of %llu bytes",
                             (unsigned long long)_Alignof(uintptr_t));
            return false;
        }
        if (smallest >= cfg->stride_bytes) {
            const uint64_t passes_eff = sweep_latency_passes(cfg, smallest);
            if (passes_eff > MEMCAT_MAX_LATENCY_PASSES) {
                memcat_set_error(err, errlen,
                                 "--min-sample-accesses %" PRIu64 " needs %" PRIu64
                                 " passes at the %" PRIu64 "-byte sweep point (maximum %llu); "
                                 "raise --min or lower --min-sample-accesses",
                                 cfg->min_sample_accesses, passes_eff, smallest,
                                 (unsigned long long)MEMCAT_MAX_LATENCY_PASSES);
                return false;
            }
        }
        memcat_latency_config lc;
        memcat_latency_config_init(&lc);
        lc.size_bytes = cfg->min_size;
        lc.stride_bytes = cfg->stride_bytes;
        lc.seed = cfg->seed;
        lc.passes = cfg->passes;
        lc.warmup = cfg->warmup;
        lc.repeats = cfg->repeats;
        lc.run_mode = MEMCAT_RUN_FIXED_SIZE;
        lc.warmup_time_ns = cfg->warmup_time_ns;
        lc.min_sample_duration_ns = cfg->min_sample_duration_ns;
        lc.qos = cfg->qos;
        lc.affinity_cpus = cfg->affinity_cpus;
        lc.affinity_cpu_count = cfg->affinity_cpu_count;
        if (!memcat_latency_validate(&lc, err, errlen)) {
            return false;
        }
        lc.size_bytes = cfg->max_size;
        if (!memcat_latency_validate(&lc, err, errlen)) {
            return false;
        }
    }
    return true;
}

typedef struct {
    const char *label;
    uint64_t bytes;
} cache_ref;

static size_t collect_cache_refs(const memcat_cache_info *cache, cache_ref *refs, size_t max)
{
    size_t n = 0;
    if (cache == NULL) {
        return 0;
    }
#define ADD_REF(label_, bytes_)                                                        \
    do {                                                                               \
        if (n < max && (bytes_) != 0) {                                                \
            refs[n].label = (label_);                                                  \
            refs[n].bytes = (bytes_);                                                  \
            n++;                                                                       \
        }                                                                              \
    } while (0)
    if (cache->cluster_available) {
        ADD_REF("P-cluster L1D", cache->perf_l1d_bytes);
        ADD_REF("P-cluster L2", cache->perf_l2_bytes);
        ADD_REF("E-cluster L1D", cache->eff_l1d_bytes);
        ADD_REF("E-cluster L2", cache->eff_l2_bytes);
        ADD_REF("L3", cache->l3_bytes);
    } else if (cache->generic_available) {
        ADD_REF("L1D", cache->l1d_bytes);
        ADD_REF("L2", cache->l2_bytes);
        ADD_REF("L3", cache->l3_bytes);
    }
#undef ADD_REF
    return n;
}

static void append_cache_note(char *buf, size_t buflen, const char *label, uint64_t bytes)
{
    char human[32];
    memcat_format_bytes(bytes, human, sizeof(human));
    size_t used = strlen(buf);
    if (used >= buflen) {
        return;
    }
    snprintf(buf + used, buflen - used, "%sOS-reported %s (%s)", used > 0 ? "; " : "", label,
             human);
}

size_t memcat_sweep_analyze(memcat_sweep_point *points, size_t count,
                            memcat_sweep_metric metric, double bw_drop_pct,
                            double latency_jump_pct, const memcat_cache_info *cache)
{
    size_t candidates = 0;
    cache_ref refs[8];
    size_t ref_count = collect_cache_refs(cache, refs, sizeof(refs) / sizeof(refs[0]));
    for (size_t i = 0; i < count; i++) {
        points[i].change_pct = 0.0;
        points[i].candidate_boundary = false;
        points[i].near_cache[0] = '\0';
        if (i == 0) {
            continue;
        }
        const double prev = metric == MEMCAT_SWEEP_BANDWIDTH
                                ? points[i - 1].bandwidth.median
                                : points[i - 1].latency_ns.median;
        const double cur = metric == MEMCAT_SWEEP_BANDWIDTH ? points[i].bandwidth.median
                                                            : points[i].latency_ns.median;
        if (!(prev > 0.0) || !isfinite(prev) || !isfinite(cur)) {
            continue;
        }
        double change = (cur - prev) / prev * 100.0;
        points[i].change_pct = change;
        bool candidate = false;
        if (metric == MEMCAT_SWEEP_BANDWIDTH) {
            candidate = change <= -bw_drop_pct;
        } else {
            candidate = change >= latency_jump_pct;
        }
        if (candidate) {
            points[i].candidate_boundary = true;
            candidates++;
            const uint64_t prev_size = points[i - 1].size_bytes;
            const uint64_t cur_size = points[i].size_bytes;
            for (size_t r = 0; r < ref_count; r++) {
                if (refs[r].bytes >= prev_size && refs[r].bytes <= cur_size) {
                    append_cache_note(points[i].near_cache, sizeof(points[i].near_cache),
                                      refs[r].label, refs[r].bytes);
                }
            }
        }
    }
    return candidates;
}

void memcat_sweep_result_free(memcat_sweep_result *result)
{
    if (result == NULL) {
        return;
    }
    if (result->points != NULL) {
        for (size_t i = 0; i < result->point_count; i++) {
            free(result->points[i].sample_values);
        }
        free(result->points);
    }
    memset(result, 0, sizeof(*result));
}

static void prefix_error(char *err, size_t errlen, const char *prefix)
{
    char saved[192];
    snprintf(saved, sizeof(saved), "%s", err != NULL ? err : "");
    memcat_set_error(err, errlen, "%s: %s", prefix, saved);
}

bool memcat_sweep_run(const memcat_sweep_config *cfg, const memcat_cache_info *cache,
                      memcat_sweep_result *result, char *err, size_t errlen)
{
    memset(result, 0, sizeof(*result));
    if (!memcat_sweep_validate(cfg, err, errlen)) {
        return false;
    }

    uint64_t *sizes = NULL;
    size_t count = 0;
    if (!memcat_sweep_build_sizes(cfg->min_size, cfg->max_size, cfg->factor, &sizes, &count, err,
                                  errlen)) {
        return false;
    }

    result->points = (memcat_sweep_point *)calloc(count, sizeof(memcat_sweep_point));
    if (result->points == NULL) {
        free(sizes);
        memcat_set_error(err, errlen, "out of memory while preparing sweep results");
        return false;
    }
    result->point_count = count;
    result->metric = cfg->metric;
    result->bench_mode = cfg->bench_mode;
    result->min_size = cfg->min_size;
    result->max_size = cfg->max_size;
    result->factor = cfg->factor;
    result->threads = cfg->threads;
    result->warmup = cfg->warmup;
    result->repeats = cfg->repeats;
    result->warmup_time_ns = cfg->warmup_time_ns;
    result->min_sample_duration_ns = cfg->min_sample_duration_ns;
    result->alignment = cfg->alignment;
    result->placement = cfg->placement;
    result->stride_bytes = cfg->stride_bytes;
    result->passes_configured = cfg->passes;
    result->seed = cfg->seed;
    result->min_sample_bytes =
        cfg->metric == MEMCAT_SWEEP_BANDWIDTH ? cfg->min_sample_bytes : 0;
    result->min_sample_accesses =
        cfg->metric == MEMCAT_SWEEP_LATENCY ? cfg->min_sample_accesses : 0;
    result->bandwidth_drop_threshold_pct = cfg->bandwidth_drop_threshold_pct;
    result->latency_increase_threshold_pct = cfg->latency_increase_threshold_pct;
    if (cfg->metric == MEMCAT_SWEEP_BANDWIDTH) {
        memcat_kernel_ops ops;
        if (!memcat_kernels_select(cfg->kernel, &ops, err, errlen)) {
            free(sizes);
            memcat_sweep_result_free(result);
            return false;
        }
        snprintf(result->kernel_name, sizeof(result->kernel_name), "%s", ops.name);
    } else {
        snprintf(result->kernel_name, sizeof(result->kernel_name), "pointer-chase");
    }

    for (size_t i = 0; i < count; i++) {
        memcat_sweep_point *point = &result->points[i];
        const uint64_t size = sizes[i];
        point->size_bytes = size;
        char label[48];
        char human[32];
        memcat_format_bytes(size, human, sizeof(human));
        snprintf(label, sizeof(label), "sweep point %s", human);

        if (cfg->metric == MEMCAT_SWEEP_LATENCY) {
            const uint64_t passes_eff = sweep_latency_passes(cfg, size);
            memcat_latency_config lc;
            memcat_latency_config_init(&lc);
            lc.size_bytes = size;
            lc.stride_bytes = cfg->stride_bytes;
            lc.seed = cfg->seed;
            lc.passes = passes_eff;
            lc.warmup = cfg->warmup;
            lc.repeats = cfg->repeats;
            lc.run_mode = MEMCAT_RUN_FIXED_SIZE;
            lc.warmup_time_ns = cfg->warmup_time_ns;
            lc.min_sample_duration_ns = cfg->min_sample_duration_ns;
            lc.qos = cfg->qos;
            lc.affinity_cpus = cfg->affinity_cpus;
            lc.affinity_cpu_count = cfg->affinity_cpu_count;

            memcat_latency_result lr;
            if (!memcat_latency_run(&lc, &lr, err, errlen)) {
                prefix_error(err, errlen, label);
                free(sizes);
                memcat_sweep_result_free(result);
                return false;
            }
            point->effective_bytes = lr.effective_bytes;
            point->inner_iterations = lr.passes;
            point->latency_ns = lr.latency_ns;
            point->sample_count = cfg->repeats;
            point->sample_values = (double *)malloc((size_t)cfg->repeats * sizeof(double));
            if (point->sample_values == NULL) {
                memcat_latency_result_free(&lr);
                memcat_set_error(err, errlen, "out of memory while storing sweep samples");
                free(sizes);
                memcat_sweep_result_free(result);
                return false;
            }
            for (unsigned s = 0; s < cfg->repeats; s++) {
                point->sample_values[s] = lr.samples[s].latency_ns;
            }
            memcat_latency_result_free(&lr);
        } else {
            uint64_t inner = cfg->min_sample_bytes == 0
                                 ? 1
                                 : cfg->min_sample_bytes / size +
                                       (cfg->min_sample_bytes % size != 0);
            if (inner < 1) {
                inner = 1;
            }
            memcat_bench_config bc;
            memcat_bench_config_init(&bc);
            bc.mode = cfg->bench_mode;
            bc.run_mode = MEMCAT_RUN_FIXED_SIZE;
            bc.size_bytes = size;
            bc.threads = cfg->threads;
            bc.warmup = cfg->warmup;
            bc.repeats = cfg->repeats;
            bc.warmup_time_ns = cfg->warmup_time_ns;
            bc.min_sample_duration_ns = cfg->min_sample_duration_ns;
            bc.alignment = cfg->alignment;
            bc.placement = cfg->placement;
            bc.inner_iterations = inner;
            bc.kernel = cfg->kernel;
            bc.qos = cfg->qos;
            bc.affinity_cpus = cfg->affinity_cpus;
            bc.affinity_cpu_count = cfg->affinity_cpu_count;
            bc.write_seed = cfg->write_seed;

            memcat_bench_result br;
            if (!memcat_bench_run(&bc, &br, err, errlen)) {
                prefix_error(err, errlen, label);
                free(sizes);
                memcat_sweep_result_free(result);
                return false;
            }
            point->effective_bytes = size;
            point->inner_iterations = inner;
            point->bandwidth = br.aggregate_gbps;
            point->sample_count = cfg->repeats;
            point->sample_values = (double *)malloc((size_t)cfg->repeats * sizeof(double));
            if (point->sample_values == NULL) {
                memcat_bench_result_free(&br);
                memcat_set_error(err, errlen, "out of memory while storing sweep samples");
                free(sizes);
                memcat_sweep_result_free(result);
                return false;
            }
            for (unsigned s = 0; s < cfg->repeats; s++) {
                point->sample_values[s] = br.samples[s].aggregate_gbps;
            }
            memcat_bench_result_free(&br);
        }
    }

    result->candidate_count =
        memcat_sweep_analyze(result->points, result->point_count, cfg->metric,
                             cfg->bandwidth_drop_threshold_pct,
                             cfg->latency_increase_threshold_pct, cache);
    free(sizes);
    return true;
}
