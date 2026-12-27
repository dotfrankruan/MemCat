#include "memcat/feature.h"
#include "memcat/compare.h"
#include "memcat/kernels.h"
#include "memcat/platform.h"
#include "memcat/util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void prefix_error(char *err, size_t errlen, const char *prefix)
{
    char saved[192];
    snprintf(saved, sizeof(saved), "%s", err != NULL ? err : "");
    memcat_set_error(err, errlen, "%s: %s", prefix, saved);
}

void memcat_compare_result_free(memcat_compare_result *result)
{
    if (result == NULL) {
        return;
    }
    if (result->entries != NULL) {
        for (size_t i = 0; i < result->entry_count; i++) {
            if (result->entries[i].executed) {
                memcat_bench_result_free(&result->entries[i].bench);
            }
        }
        free(result->entries);
    }
    free(result->affinity_cpus);
    memset(result, 0, sizeof(*result));
}

bool memcat_compare_run(const memcat_bench_config *base, memcat_compare_result *result,
                        char *err, size_t errlen)
{
    memset(result, 0, sizeof(*result));
    memcat_bench_config probe = *base;
    probe.kernel = MEMCAT_KERNEL_AUTO;
    if (!memcat_bench_validate(&probe, err, errlen)) {
        return false;
    }

    result->mode = base->mode;
    result->run_mode = base->run_mode;
    result->threads = base->threads;
    result->size_bytes = base->size_bytes;
    result->alignment = base->alignment;
    result->warmup = base->warmup;
    result->repeats = base->repeats;
    result->warmup_time_ns = base->warmup_time_ns;
    result->min_sample_duration_ns =
        base->run_mode == MEMCAT_RUN_FIXED_SIZE ? base->min_sample_duration_ns : 0;
    result->duration_seconds = base->duration_seconds;
    if (base->run_mode == MEMCAT_RUN_FIXED_DURATION) {
        double ns = base->duration_seconds * (double)MEMCAT_NS_PER_SECOND;
        result->duration_ns = (uint64_t)(ns + 0.5);
        if (result->duration_ns == 0) {
            result->duration_ns = 1;
        }
    }
    result->placement = base->placement;
    result->write_seed = base->write_seed;
    result->qos = base->qos;
    result->qos_applied = base->qos != MEMCAT_QOS_DEFAULT && memcat_platform_supports_qos();
    result->affinity_requested = base->affinity_cpu_count > 0;
    result->affinity_applied = result->affinity_requested && memcat_platform_supports_affinity();
    result->affinity_cpu_count = base->affinity_cpu_count;
    if (base->affinity_cpu_count > 0) {
        result->affinity_cpus = (int *)malloc(base->affinity_cpu_count * sizeof(int));
        if (result->affinity_cpus == NULL) {
            memcat_set_error(err, errlen, "out of memory while copying the CPU affinity list");
            memcat_compare_result_free(result);
            return false;
        }
        memcpy(result->affinity_cpus, base->affinity_cpus,
               base->affinity_cpu_count * sizeof(int));
    }

    const size_t count = memcat_kernel_status_count();
    result->entries = (memcat_compare_entry *)calloc(count, sizeof(memcat_compare_entry));
    if (result->entries == NULL) {
        memcat_set_error(err, errlen, "out of memory while preparing kernel comparison");
        memcat_compare_result_free(result);
        return false;
    }
    result->entry_count = count;

    for (size_t i = 0; i < count; i++) {
        memcat_kernel_status st;
        memcat_kernel_status_get(i, &st);
        memcat_compare_entry *entry = &result->entries[i];
        entry->kernel = st.id;
        snprintf(entry->name, sizeof(entry->name), "%s", st.name);
        snprintf(entry->arch, sizeof(entry->arch), "%s", st.arch);
        snprintf(entry->isa, sizeof(entry->isa), "%s", st.isa);
        snprintf(entry->description, sizeof(entry->description), "%s", st.description);
        entry->compiled = st.compiled;
        entry->runtime_supported = st.runtime_supported;
        entry->available = st.available;
        if (!st.available) {
            snprintf(entry->skip_reason, sizeof(entry->skip_reason), "%s", st.reason);
            entry->executed = false;
            continue;
        }

        memcat_bench_config cfg = *base;
        cfg.kernel = st.id;
        memcat_bench_result bench;
        if (!memcat_bench_run(&cfg, &bench, err, errlen)) {
            char prefix[96];
            snprintf(prefix, sizeof(prefix), "kernel '%s' failed", st.name);
            prefix_error(err, errlen, prefix);
            memcat_compare_result_free(result);
            return false;
        }
        entry->bench = bench;
        entry->executed = true;
        entry->median_gbps = bench.aggregate_gbps.median;
        entry->checksum_matches_scalar = true;
        result->executed_count++;
    }

    const memcat_compare_entry *scalar = NULL;
    for (size_t i = 0; i < count; i++) {
        if (result->entries[i].executed && result->entries[i].kernel == MEMCAT_KERNEL_SCALAR) {
            scalar = &result->entries[i];
            break;
        }
    }
    if (scalar != NULL) {
        result->has_scalar_baseline = true;
        result->scalar_median_gbps = scalar->median_gbps;
        for (size_t i = 0; i < count; i++) {
            memcat_compare_entry *entry = &result->entries[i];
            if (!entry->executed) {
                continue;
            }
            entry->has_scalar_baseline = true;
            entry->checksum_matches_scalar = entry->bench.checksum == scalar->bench.checksum;
            entry->speedup_vs_scalar =
                scalar->median_gbps > 0.0 ? entry->median_gbps / scalar->median_gbps : 0.0;
        }
    }
    return true;
}
