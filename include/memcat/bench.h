#ifndef MEMCAT_BENCH_H
#define MEMCAT_BENCH_H

#include "memcat/feature.h"
#include "memcat/kernels.h"
#include "memcat/memcat.h"
#include "memcat/stats.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MEMCAT_DEFAULT_WRITE_SEED 0x0123456789ABCDEFULL

typedef struct {
    uint64_t elapsed_ns; /* per-worker elapsed time for this sample */
    uint64_t bytes;      /* payload bytes transferred by this worker */
} memcat_worker_sample;

typedef struct {
    uint64_t wall_elapsed_ns; /* earliest worker start -> latest worker completion */
    uint64_t total_bytes;     /* sum of payload bytes across all workers */
    uint64_t start_ns;        /* earliest worker start timestamp after gate release */
    uint64_t end_ns;          /* latest worker end timestamp */
    double aggregate_bytes_per_sec;
    double aggregate_gbps; /* decimal GB/s = 10^9 bytes/s */
    double aggregate_gibps;
    memcat_worker_sample *workers; /* [threads] */
} memcat_sample;

typedef struct {
    unsigned thread;
    int cpu; /* actual CPU when pinned on Linux, -1 otherwise */
    uint64_t bytes_per_sample; /* mean payload bytes per timed sample */
    double elapsed_ms_median;
    double elapsed_ms_mean;
    double elapsed_ms_min;
    double elapsed_ms_max;
    double elapsed_ms_stddev;
    memcat_stats gbps;  /* per-thread throughput across samples (GB/s) */
    memcat_stats gibps; /* per-thread throughput across samples (GiB/s) */
} memcat_thread_result;

typedef struct {
    /* Resolved configuration (snapshot taken when the run started). */
    memcat_bench_mode mode;
    memcat_run_mode run_mode;
    char kernel_name[16];
    char kernel_description[160];
    unsigned threads;
    uint64_t size_bytes;              /* per-thread working set */
    uint64_t inner_iterations;        /* kernel passes per timed sample */
    uint64_t bytes_per_worker_sample; /* fixed-size mode: inner * size */
    uint64_t allocated_bytes_total;
    memcat_buffer_placement placement;
    uint64_t alignment;
    unsigned warmup;
    unsigned repeats;
    uint64_t warmup_time_ns;        /* minimum untimed warm-up wall time per worker */
    uint64_t min_sample_duration_ns; /* fixed-size: extend each sample to at least this long */
    double duration_seconds;
    uint64_t duration_ns;
    uint64_t write_seed;
    memcat_qos_t qos;
    bool qos_applied;
    bool affinity_requested;
    bool affinity_applied;
    int *affinity_cpus; /* requested CPU list, [affinity_cpu_count] */
    size_t affinity_cpu_count;

    /* Statistics over timed samples. */
    memcat_stats aggregate_gbps;
    memcat_stats aggregate_gibps;
    memcat_stats wall_elapsed_ms;

    memcat_sample *samples;           /* [repeats] */
    memcat_thread_result *per_thread; /* [threads] */
    uint64_t checksum;                /* final-sample kernel return values, one per worker,
                                       * folded in worker order (memcat_checksum_mix) */
} memcat_bench_result;

typedef struct {
    memcat_bench_mode mode;
    memcat_run_mode run_mode;
    uint64_t size_bytes; /* per-thread working set (or shared source size) */
    unsigned threads;
    unsigned warmup;
    unsigned repeats;
    uint64_t warmup_time_ns;        /* additional minimum untimed warm-up time */
    uint64_t min_sample_duration_ns; /* fixed-size: extend each timed sample to at least this */
    double duration_seconds; /* used when run_mode == MEMCAT_RUN_FIXED_DURATION */
    uint64_t alignment;
    memcat_buffer_placement placement;
    uint64_t inner_iterations; /* passes per timed sample (fixed-size mode) */
    memcat_kernel_t kernel;
    memcat_qos_t qos;
    const int *affinity_cpus;
    size_t affinity_cpu_count;
    uint64_t write_seed;
} memcat_bench_config;

void memcat_bench_config_init(memcat_bench_config *cfg);
bool memcat_bench_validate(const memcat_bench_config *cfg, char *err, size_t errlen);

/*
 * Run a throughput benchmark.  Allocates per-worker buffers (or a shared
 * source buffer when configured), initializes and prefaults them, applies QoS
 * and affinity inside the worker threads, warms up, then measures
 * cfg->repeats synchronized samples.  Allocation, initialization, thread
 * creation and warm-up are all excluded from the timed region.
 */
bool memcat_bench_run(const memcat_bench_config *cfg, memcat_bench_result *result,
                      char *err, size_t errlen);
void memcat_bench_result_free(memcat_bench_result *result);

#endif /* MEMCAT_BENCH_H */
