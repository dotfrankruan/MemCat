#ifndef MEMCAT_LATENCY_H
#define MEMCAT_LATENCY_H

#include "memcat/feature.h"
#include "memcat/memcat.h"
#include "memcat/stats.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MEMCAT_DEFAULT_LATENCY_SEED 0x9E3779B97F4A7C15ULL

typedef struct {
    uint64_t elapsed_ns;
    uint64_t accesses;
    double latency_ns; /* elapsed_ns / accesses */
} memcat_latency_sample;

typedef struct {
    memcat_run_mode run_mode;
    uint64_t size_bytes;          /* requested working-set size */
    uint64_t effective_bytes;     /* nodes * stride_bytes */
    uint64_t stride_bytes;        /* byte stride between chain nodes */
    uint64_t nodes;               /* number of chain nodes */
    uint64_t seed;                /* PRNG seed for the permutation */
    uint64_t passes;              /* passes per fixed-size sample */
    uint64_t warmup;              /* warm-up samples (fixed-size) or passes (duration) */
    uint64_t warmup_passes;       /* total untimed passes over the chain */
    uint64_t warmup_time_ns;      /* additional minimum untimed warm-up time */
    uint64_t min_sample_duration_ns; /* fixed-size: extend each sample to at least this */
    unsigned repeats;
    double duration_seconds;
    uint64_t duration_ns;
    uint64_t accesses_per_sample; /* fixed-size mode */
    memcat_stats latency_ns;      /* median/min/max/stddev/mean latency in ns */
    double median_accesses_per_second;
    uint64_t checksum; /* sink derived from the final pointer after warm-up/samples */
    memcat_latency_sample *samples; /* [repeats] */

    /* Scheduling controls applied on the dedicated benchmark thread. */
    memcat_qos_t qos;
    bool qos_applied;
    bool affinity_requested;
    bool affinity_applied;
    int *affinity_cpus; /* requested CPU list, [affinity_cpu_count] */
    size_t affinity_cpu_count;
    int cpu_actual; /* actual CPU when pinned, -1 otherwise */
} memcat_latency_result;

typedef struct {
    uint64_t size_bytes;   /* working set (bytes) */
    uint64_t stride_bytes; /* node stride; typically the cache line size */
    uint64_t seed;
    uint64_t passes; /* passes per fixed-size sample */
    unsigned warmup; /* warm-up samples (fixed-size) or passes (duration) */
    unsigned repeats;
    memcat_run_mode run_mode;
    double duration_seconds;
    uint64_t warmup_time_ns;         /* additional minimum untimed warm-up time */
    uint64_t min_sample_duration_ns; /* fixed-size: extend each sample to at least this */
    memcat_qos_t qos;
    const int *affinity_cpus;
    size_t affinity_cpu_count;
} memcat_latency_config;

void memcat_latency_config_init(memcat_latency_config *cfg);
bool memcat_latency_validate(const memcat_latency_config *cfg, char *err, size_t errlen);

/*
 * Build a single-cycle random permutation over a preallocated, zeroed or
 * initialized buffer.  `size_bytes` is the requested working set and
 * `stride_bytes` the per-node slot size; effective size is
 * floor(size_bytes / stride_bytes) * stride_bytes.  Every node slot begins
 * with an 8-byte pointer to the next node.  Building writes every node, so it
 * also prefaults the buffer.  `out_start` receives the address of the first
 * node visited.
 */
bool memcat_latency_build_chain(void *buffer, size_t buffer_bytes, uint64_t size_bytes,
                                uint64_t stride_bytes, uint64_t seed, uint64_t *out_nodes,
                                uint64_t *out_start, char *err, size_t errlen);

/* Verify that the chain is a single cycle visiting exactly `nodes` nodes. */
bool memcat_latency_validate_chain(const void *buffer, uint64_t nodes, uint64_t stride_bytes,
                                   uint64_t start, char *err, size_t errlen);

/* Dependent pointer chase: exactly `accesses` serialized loads starting at start. */
uint64_t memcat_latency_chase(uint64_t start, uint64_t accesses);

bool memcat_latency_run(const memcat_latency_config *cfg, memcat_latency_result *result,
                        char *err, size_t errlen);
void memcat_latency_result_free(memcat_latency_result *result);

/* Default slot stride: the OS-reported cache line, falling back to 64 bytes. */
uint64_t memcat_latency_default_stride(uint64_t observed_line_size);

#endif /* MEMCAT_LATENCY_H */
