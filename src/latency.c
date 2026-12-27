#include "memcat/feature.h"
#include "memcat/latency.h"
#include "memcat/memory.h"
#include "memcat/platform.h"
#include "memcat/util.h"

#include <inttypes.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MEMCAT_LATENCY_BATCH_ACCESSES 65536ULL

uint64_t memcat_latency_default_stride(uint64_t observed_line_size)
{
    return observed_line_size >= sizeof(uintptr_t) ? observed_line_size : 64;
}

static uint64_t splitmix64(uint64_t *state)
{
    uint64_t z = (*state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

bool memcat_latency_build_chain(void *buffer, size_t buffer_bytes, uint64_t size_bytes,
                                uint64_t stride_bytes, uint64_t seed, uint64_t *out_nodes,
                                uint64_t *out_start, char *err, size_t errlen)
{
    if (stride_bytes < sizeof(uintptr_t)) {
        memcat_set_error(err, errlen,
                         "node stride must be at least %zu bytes (got %" PRIu64 ")",
                         sizeof(uintptr_t), stride_bytes);
        return false;
    }
    if (size_bytes < stride_bytes) {
        memcat_set_error(err, errlen,
                         "working-set size %" PRIu64 " bytes is smaller than the stride %" PRIu64
                         " bytes (need at least one node)",
                         size_bytes, stride_bytes);
        return false;
    }
    const uint64_t nodes = size_bytes / stride_bytes;
    const uint64_t effective = nodes * stride_bytes;
    if (buffer_bytes < effective) {
        memcat_set_error(err, errlen, "chain buffer too small");
        return false;
    }
    if (nodes > (uint64_t)(SIZE_MAX / sizeof(uint64_t))) {
        memcat_set_error(err, errlen, "too many chain nodes (%" PRIu64 ")", nodes);
        return false;
    }

    uint64_t *order = (uint64_t *)malloc((size_t)nodes * sizeof(uint64_t));
    if (order == NULL) {
        memcat_set_error(err, errlen, "out of memory while building pointer-chase chain");
        return false;
    }
    for (uint64_t i = 0; i < nodes; i++) {
        order[i] = i;
    }
    uint64_t state = seed;
    for (uint64_t i = nodes - 1; i > 0; i--) {
        uint64_t j = splitmix64(&state) % (i + 1);
        uint64_t tmp = order[i];
        order[i] = order[j];
        order[j] = tmp;
    }

    uint8_t *base = (uint8_t *)buffer;
    for (uint64_t i = 0; i < nodes; i++) {
        uint64_t next_index = (i + 1 == nodes) ? 0 : i + 1;
        uintptr_t node_addr = (uintptr_t)(base + (size_t)(order[i] * stride_bytes));
        uintptr_t next_addr = (uintptr_t)(base + (size_t)(order[next_index] * stride_bytes));
        memcpy((void *)node_addr, &next_addr, sizeof(next_addr));
    }
    uint64_t start = (uint64_t)(uintptr_t)(base + (size_t)(order[0] * stride_bytes));
    free(order);

    if (out_nodes != NULL) {
        *out_nodes = nodes;
    }
    if (out_start != NULL) {
        *out_start = start;
    }
    return true;
}

bool memcat_latency_validate_chain(const void *buffer, uint64_t nodes, uint64_t stride_bytes,
                                   uint64_t start, char *err, size_t errlen)
{
    if (nodes == 0 || stride_bytes < sizeof(uintptr_t)) {
        memcat_set_error(err, errlen, "invalid chain geometry");
        return false;
    }
    const uint64_t base = (uint64_t)(uintptr_t)buffer;
    const uint64_t end = base + nodes * stride_bytes;
    uint64_t p = start;
    for (uint64_t i = 0; i < nodes; i++) {
        if (p < base || p >= end || (p - base) % stride_bytes != 0) {
            memcat_set_error(err, errlen,
                             "chain node %" PRIu64 " at 0x%" PRIx64 " is outside the buffer or "
                             "misaligned",
                             i, p);
            return false;
        }
        uint64_t next = 0;
        memcpy(&next, (const void *)(uintptr_t)p, sizeof(next));
        p = next;
        if (i + 1 < nodes && p == start) {
            memcat_set_error(err, errlen,
                             "chain returns to the start after %" PRIu64 " nodes (cycle shorter "
                             "than %" PRIu64 ")",
                             i + 1, nodes);
            return false;
        }
    }
    if (p != start) {
        memcat_set_error(err, errlen, "chain does not return to the start after %" PRIu64 " nodes",
                         nodes);
        return false;
    }
    return true;
}

uint64_t memcat_latency_chase(uint64_t start, uint64_t accesses)
{
    uintptr_t p = (uintptr_t)start;
    uint64_t i = 0;
    /* Unrolled 8x to amortise loop overhead; the loads remain strictly serial. */
    for (; i + 8 <= accesses; i += 8) {
        p = *(const volatile uintptr_t *)p;
        p = *(const volatile uintptr_t *)p;
        p = *(const volatile uintptr_t *)p;
        p = *(const volatile uintptr_t *)p;
        p = *(const volatile uintptr_t *)p;
        p = *(const volatile uintptr_t *)p;
        p = *(const volatile uintptr_t *)p;
        p = *(const volatile uintptr_t *)p;
    }
    for (; i < accesses; i++) {
        p = *(const volatile uintptr_t *)p;
    }
    return (uint64_t)p;
}

void memcat_latency_config_init(memcat_latency_config *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->size_bytes = 64ULL * 1024ULL * 1024ULL;
    cfg->stride_bytes = 0; /* caller resolves to the cache-line size */
    cfg->seed = MEMCAT_DEFAULT_LATENCY_SEED;
    cfg->passes = 4;
    cfg->warmup = 1;
    cfg->repeats = 1;
    cfg->run_mode = MEMCAT_RUN_FIXED_SIZE;
    cfg->duration_seconds = 1.0;
}

static bool latency_mul_checked(uint64_t a, uint64_t b, uint64_t *out)
{
    if (a != 0 && b > UINT64_MAX / a) {
        return false;
    }
    *out = a * b;
    return true;
}

bool memcat_latency_validate(const memcat_latency_config *cfg, char *err, size_t errlen)
{
    if (cfg == NULL) {
        memcat_set_error(err, errlen, "missing latency configuration");
        return false;
    }
    if (cfg->stride_bytes < sizeof(uintptr_t)) {
        memcat_set_error(err, errlen, "node stride must be at least %zu bytes (got %" PRIu64 ")",
                         sizeof(uintptr_t), cfg->stride_bytes);
        return false;
    }
    if (cfg->size_bytes < cfg->stride_bytes) {
        memcat_set_error(err, errlen,
                         "working-set size %" PRIu64 " bytes must be at least one stride "
                         "(%" PRIu64 " bytes)",
                         cfg->size_bytes, cfg->stride_bytes);
        return false;
    }
    if (cfg->size_bytes > (uint64_t)SIZE_MAX) {
        memcat_set_error(err, errlen, "working-set size does not fit in size_t");
        return false;
    }
    if (cfg->passes < 1 || cfg->passes > 1000000000ULL) {
        memcat_set_error(err, errlen, "passes must be between 1 and 1000000000 (got %" PRIu64 ")",
                         cfg->passes);
        return false;
    }
    if (cfg->repeats < 1 || cfg->repeats > MEMCAT_MAX_REPEATS) {
        memcat_set_error(err, errlen, "repeats %u is outside the supported range 1-%u",
                         cfg->repeats, MEMCAT_MAX_REPEATS);
        return false;
    }
    if (cfg->warmup > MEMCAT_MAX_WARMUP) {
        memcat_set_error(err, errlen, "warmup %u exceeds the supported maximum %u", cfg->warmup,
                         MEMCAT_MAX_WARMUP);
        return false;
    }
    const uint64_t nodes = cfg->size_bytes / cfg->stride_bytes;
    if (nodes == 0) {
        memcat_set_error(err, errlen, "working set does not contain a single chain node");
        return false;
    }
    if (cfg->run_mode != MEMCAT_RUN_FIXED_SIZE && cfg->run_mode != MEMCAT_RUN_FIXED_DURATION) {
        memcat_set_error(err, errlen, "unknown latency run mode");
        return false;
    }
    uint64_t accesses = 0;
    uint64_t warmup_passes = 0;
    uint64_t scratch = 0;
    if (cfg->run_mode == MEMCAT_RUN_FIXED_SIZE) {
        if (!latency_mul_checked(cfg->passes, nodes, &accesses) ||
            !latency_mul_checked(cfg->warmup, cfg->passes, &warmup_passes) ||
            !latency_mul_checked(warmup_passes, nodes, &scratch)) {
            memcat_set_error(err, errlen, "pointer-chase access count overflows");
            return false;
        }
    } else {
        if (!isfinite(cfg->duration_seconds) || cfg->duration_seconds <= 0.0 ||
            cfg->duration_seconds > 86400.0) {
            memcat_set_error(err, errlen,
                             "duration must be greater than 0 and at most 86400 seconds");
            return false;
        }
        warmup_passes = cfg->warmup;
        if (!latency_mul_checked(warmup_passes, nodes, &scratch)) {
            memcat_set_error(err, errlen, "pointer-chase warm-up access count overflows");
            return false;
        }
    }
    return true;
}

void memcat_latency_result_free(memcat_latency_result *result)
{
    if (result == NULL) {
        return;
    }
    free(result->samples);
    memset(result, 0, sizeof(*result));
}

bool memcat_latency_run(const memcat_latency_config *cfg, memcat_latency_result *result,
                        char *err, size_t errlen)
{
    memset(result, 0, sizeof(*result));
    if (!memcat_latency_validate(cfg, err, errlen)) {
        return false;
    }

    const uint64_t nodes = cfg->size_bytes / cfg->stride_bytes;
    const uint64_t effective = nodes * cfg->stride_bytes;
    result->run_mode = cfg->run_mode;
    result->size_bytes = cfg->size_bytes;
    result->effective_bytes = effective;
    result->stride_bytes = cfg->stride_bytes;
    result->nodes = nodes;
    result->seed = cfg->seed;
    result->passes = cfg->passes;
    result->warmup = cfg->warmup;
    result->repeats = cfg->repeats;
    result->duration_seconds = cfg->duration_seconds;
    if (cfg->run_mode == MEMCAT_RUN_FIXED_SIZE) {
        result->warmup_passes = (uint64_t)cfg->warmup * cfg->passes;
        result->accesses_per_sample = cfg->passes * nodes;
    } else {
        result->warmup_passes = cfg->warmup;
        result->accesses_per_sample = 0;
        result->duration_ns = (uint64_t)(cfg->duration_seconds * (double)MEMCAT_NS_PER_SECOND + 0.5);
        if (result->duration_ns == 0) {
            result->duration_ns = 1;
        }
    }

    void *buffer = NULL;
    int rc = memcat_aligned_alloc(64, (size_t)effective, &buffer);
    if (rc != 0) {
        memcat_set_error(err, errlen,
                         "failed to allocate %" PRIu64 "-byte pointer-chase buffer: %s",
                         effective, strerror(rc));
        return false;
    }
    uint64_t actual_nodes = 0;
    uint64_t start = 0;
    if (!memcat_latency_build_chain(buffer, (size_t)effective, cfg->size_bytes,
                                    cfg->stride_bytes, cfg->seed, &actual_nodes, &start, err,
                                    errlen)) {
        free(buffer);
        return false;
    }

    result->samples = (memcat_latency_sample *)calloc(cfg->repeats, sizeof(memcat_latency_sample));
    if (result->samples == NULL) {
        memcat_set_error(err, errlen, "out of memory while preparing latency samples");
        free(buffer);
        return false;
    }

    uint64_t sink = 0;
    if (result->warmup_passes > 0) {
        sink ^= memcat_latency_chase(start, result->warmup_passes * actual_nodes);
    }

    for (unsigned s = 0; s < cfg->repeats; s++) {
        uint64_t t0 = memcat_now_ns();
        uint64_t t1 = 0;
        uint64_t accesses = 0;
        if (cfg->run_mode == MEMCAT_RUN_FIXED_SIZE) {
            accesses = result->accesses_per_sample;
            sink ^= memcat_latency_chase(start, accesses);
            t1 = memcat_now_ns();
        } else {
            const uint64_t deadline = t0 + result->duration_ns;
            uint64_t batch_passes = MEMCAT_LATENCY_BATCH_ACCESSES / actual_nodes;
            if (batch_passes == 0) {
                batch_passes = 1;
            }
            if (batch_passes > 65536) {
                batch_passes = 65536;
            }
            for (;;) {
                uint64_t count = batch_passes * actual_nodes;
                sink ^= memcat_latency_chase(start, count);
                accesses += count;
                uint64_t now = memcat_now_ns();
                if (now >= deadline) {
                    t1 = now;
                    break;
                }
            }
        }
        uint64_t elapsed = t1 > t0 ? t1 - t0 : 1;
        result->samples[s].elapsed_ns = elapsed;
        result->samples[s].accesses = accesses;
        result->samples[s].latency_ns = (double)elapsed / (double)accesses;
    }
    result->checksum = sink ^ memcat_latency_chase(start, 1);

    double *values = (double *)malloc((size_t)cfg->repeats * sizeof(double));
    if (values == NULL) {
        memcat_set_error(err, errlen, "out of memory while computing latency statistics");
        free(buffer);
        memcat_latency_result_free(result);
        return false;
    }
    for (unsigned s = 0; s < cfg->repeats; s++) {
        values[s] = result->samples[s].latency_ns;
    }
    result->latency_ns = memcat_stats_compute(values, cfg->repeats);
    free(values);
    result->median_accesses_per_second =
        result->latency_ns.median > 0.0 ? 1e9 / result->latency_ns.median : 0.0;

    free(buffer);
    return true;
}
