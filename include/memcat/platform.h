#ifndef MEMCAT_PLATFORM_H
#define MEMCAT_PLATFORM_H

#include "memcat/feature.h"
#include "memcat/memcat.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    bool generic_available; /* OS reported at least one cache size */
    uint64_t l1d_bytes;
    uint64_t l1i_bytes;
    uint64_t l2_bytes;
    uint64_t l3_bytes;
    uint64_t line_size_bytes;

    /*
     * Apple Silicon performance/efficiency cluster information from
     * hw.perflevel0.* / hw.perflevel1.*.  On Apple Silicon the generic
     * hw.l2cachesize may describe only one cluster, so the per-level values
     * are reported separately.
     */
    bool cluster_available;
    uint64_t perf_l1d_bytes;
    uint64_t perf_l1i_bytes;
    uint64_t perf_l2_bytes;
    uint64_t eff_l1d_bytes;
    uint64_t eff_l1i_bytes;
    uint64_t eff_l2_bytes;
    unsigned perf_cores;
    unsigned eff_cores;
    char perf_name[32];
    char eff_name[32];
} memcat_cache_info;

typedef struct {
    char arch[32];           /* uname machine, e.g. arm64 / aarch64 */
    char os[192];            /* "macOS 27.3.1 (Darwin 27.3.0, arm64)" */
    char kernel_release[64]; /* uname release */
    char cpu_model[192];     /* e.g. "Apple M5" or "Raspberry Pi 5 ... (Cortex-A76)" */
    unsigned cores_logical;
    unsigned cores_physical; /* 0 when the OS does not report it */
    unsigned perf_cores;     /* 0 when unknown / not applicable */
    unsigned eff_cores;
    uint64_t page_size;
    uint64_t total_memory_bytes;
    memcat_cache_info cache;
    char compiler[160];
    char build_type[32];
    bool neon_available;
    bool asm_backend_built;
    char timer_name[48];
    uint64_t timer_resolution_ns; /* reported clock resolution, 0 if unknown */
} memcat_env;

/* Collect OS, CPU, cache, compiler and build information. */
void memcat_env_collect(memcat_env *env);

/* High-resolution monotonic clock in nanoseconds (CLOCK_MONOTONIC_RAW). */
uint64_t memcat_now_ns(void);
const char *memcat_timer_name(void);
/* Resolution of the memcat_now_ns() clock in nanoseconds (at least 1), or 0
 * if the platform does not report it. */
uint64_t memcat_timer_resolution_ns(void);

/* Platform capability queries. */
bool memcat_platform_supports_affinity(void);
bool memcat_platform_supports_qos(void);

/*
 * Apply a QoS class to the calling worker thread (macOS).  MEMCAT_QOS_DEFAULT
 * is a no-op everywhere.  On non-macOS platforms a non-default class fails
 * with ENOTSUP.
 */
int memcat_worker_apply_qos(memcat_qos_t qos, char *err, size_t errlen);

/*
 * Pin the calling worker thread to a CPU (Linux sched_setaffinity).  On
 * success stores the CPU the thread is actually running on in *actual_cpu
 * (if non-NULL).  On platforms without CPU affinity support returns ENOTSUP;
 * macOS deliberately does not pretend to offer strict affinity.
 */
int memcat_worker_apply_affinity(int cpu, int *actual_cpu, char *err, size_t errlen);

/*
 * Output-file helpers used to write reports atomically.
 *
 * memcat_path_can_replace: true if `path` does not exist or is a regular file
 * (not a symlink, device, FIFO or directory), i.e. it is safe to write a
 * temporary file next to it and rename it over `path`.
 *
 * memcat_replace_file: atomically rename `tmp_path` over `path`, keeping the
 * permission bits of an existing `path` where the platform supports it.
 * Returns 0 or an errno value.
 *
 * memcat_paths_same_file: true if the two paths name the same file, either
 * because both exist and share an identity (device + inode, or the same
 * canonical path) or because neither exists and they resolve to the same
 * canonical location.
 *
 * memcat_process_id: the current process ID (used for unique temp names).
 */
bool memcat_path_can_replace(const char *path);
int memcat_replace_file(const char *tmp_path, const char *path);
bool memcat_paths_same_file(const char *a, const char *b);
unsigned long memcat_process_id(void);

/* One-line human-readable cache description (OS-reported values). */
void memcat_describe_cache(const memcat_cache_info *cache, char *buf, size_t buflen);

#endif /* MEMCAT_PLATFORM_H */
