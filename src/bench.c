#include "memcat/feature.h"
#include "memcat/bench.h"
#include "memcat/compiler.h"
#include "memcat/memory.h"
#include "memcat/platform.h"
#include "memcat/thread.h"
#include "memcat/util.h"

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MEMCAT_DURATION_BATCH_BYTES (1024ULL * 1024ULL)

typedef struct {
    MEMCAT_ALIGNAS(64) memcat_atomic_u32 ready;
    MEMCAT_ALIGNAS(64) memcat_atomic_u32 go;
    MEMCAT_ALIGNAS(64) memcat_atomic_u32 done;
    MEMCAT_ALIGNAS(64) memcat_atomic_u32 abort;
} start_gate;

typedef struct {
    uint64_t start_ns;
    uint64_t end_ns;
    uint64_t bytes;
    uint64_t sink;
    uint64_t pad[4];
} worker_slot;

typedef struct {
    const memcat_bench_config *cfg;
    const memcat_kernel_ops *ops;
    start_gate *gate;
    memcat_thread thread;
    bool thread_started;
    unsigned index;
    unsigned threads;
    uint8_t *buf_a;
    uint8_t *buf_b;
    bool init_a;
    bool init_b;
    uint64_t init_seed_a;
    uint64_t init_seed_b;
    uint64_t write_seed;
    uint64_t warmup_passes;
    uint64_t warmup_time_ns;
    uint64_t min_sample_duration_ns;
    uint64_t duration_batch;
    uint64_t duration_ns;
    worker_slot *slots; /* [repeats * threads], each slot on its own cache line */
    int cpu_actual;
    int failed;
    char err[192];
} worker_ctx;

static bool gate_wait_go(start_gate *gate, unsigned epoch)
{
    unsigned spins = 0;
    for (;;) {
        if (memcat_atomic_load_acquire(&gate->go) == epoch) {
            return true;
        }
        if (memcat_atomic_load_acquire(&gate->abort) != 0) {
            return false;
        }
        memcat_cpu_relax();
        if (++spins >= 4096) {
            spins = 0;
            memcat_thread_yield();
        }
    }
}

static bool main_wait_counter(start_gate *gate, memcat_atomic_u32 *counter, unsigned target)
{
    unsigned spins = 0;
    for (;;) {
        if (memcat_atomic_load_acquire(counter) >= target) {
            return true;
        }
        if (memcat_atomic_load_acquire(&gate->abort) != 0) {
            return false;
        }
        memcat_cpu_relax();
        if (++spins >= 2048) {
            spins = 0;
            memcat_thread_yield();
        }
    }
}

/* Execute `passes` kernel passes.  *sink receives the return value of the last
 * pass: every pass over the same data returns the same value, so the sink is a
 * per-pass checksum that can be compared across backends regardless of how
 * many passes each one ran. */
static void execute_passes(const memcat_bench_config *cfg, const memcat_kernel_ops *ops,
                           uint8_t *a, uint8_t *b, uint64_t passes, uint64_t write_seed,
                           uint64_t *sink)
{
    const size_t size = (size_t)cfg->size_bytes;
    uint64_t last = *sink;
    switch (cfg->mode) {
    case MEMCAT_BENCH_READ:
        for (uint64_t k = 0; k < passes; k++) {
            last = ops->read(a, size);
        }
        break;
    case MEMCAT_BENCH_WRITE:
        for (uint64_t k = 0; k < passes; k++) {
            last = ops->write(a, size, write_seed);
        }
        break;
    case MEMCAT_BENCH_COPY:
        for (uint64_t k = 0; k < passes; k++) {
            last = ops->copy(b, a, size);
        }
        break;
    }
    *sink = last;
}

static void worker_fail(worker_ctx *w, const char *message)
{
    snprintf(w->err, sizeof(w->err), "%s", message);
    w->failed = 1;
    memcat_atomic_store_release(&w->gate->abort, 1);
}

static void worker_main(void *arg)
{
    worker_ctx *w = (worker_ctx *)arg;
    const memcat_bench_config *cfg = w->cfg;
    char err[192] = "";

    if (memcat_worker_apply_qos(cfg->qos, err, sizeof(err)) != 0) {
        worker_fail(w, err);
        return;
    }
    if (cfg->affinity_cpu_count > 0) {
        int cpu = cfg->affinity_cpus[w->index % cfg->affinity_cpu_count];
        int actual = -1;
        if (memcat_worker_apply_affinity(cpu, &actual, err, sizeof(err)) != 0) {
            worker_fail(w, err);
            return;
        }
        w->cpu_actual = actual;
    }

    /* Initialization and first-touch page faults happen inside the worker
     * that owns the buffer, before it signals readiness. */
    if (w->init_a) {
        memcat_init_buffer(w->buf_a, (size_t)cfg->size_bytes, w->init_seed_a);
    }
    if (w->init_b) {
        memcat_init_buffer(w->buf_b, (size_t)cfg->size_bytes, w->init_seed_b);
    }
    if (memcat_atomic_load_acquire(&w->gate->abort) != 0) {
        return;
    }

    uint64_t sink = 0;
    const uint64_t warm_start = w->warmup_time_ns > 0 ? memcat_now_ns() : 0;
    if (w->warmup_passes > 0) {
        uint64_t remaining = w->warmup_passes;
        while (remaining > 0) {
            uint64_t chunk = remaining > 64 ? 64 : remaining;
            execute_passes(cfg, w->ops, w->buf_a, w->buf_b, chunk, w->write_seed, &sink);
            remaining -= chunk;
            if (memcat_atomic_load_acquire(&w->gate->abort) != 0) {
                return;
            }
        }
    }
    if (w->warmup_time_ns > 0) {
        for (;;) {
            const uint64_t now = memcat_now_ns();
            if (now >= warm_start && now - warm_start >= w->warmup_time_ns) {
                break;
            }
            execute_passes(cfg, w->ops, w->buf_a, w->buf_b, w->duration_batch, w->write_seed,
                           &sink);
            if (memcat_atomic_load_acquire(&w->gate->abort) != 0) {
                return;
            }
        }
    }

    for (unsigned s = 0; s < cfg->repeats; s++) {
        memcat_atomic_fetch_add_release(&w->gate->ready, 1);
        if (!gate_wait_go(w->gate, s + 1)) {
            return;
        }

        const uint64_t t0 = memcat_now_ns();
        uint64_t bytes = 0;
        uint64_t t1 = 0;

        if (cfg->run_mode == MEMCAT_RUN_FIXED_SIZE) {
            execute_passes(cfg, w->ops, w->buf_a, w->buf_b, cfg->inner_iterations,
                           w->write_seed, &sink);
            bytes = cfg->inner_iterations * cfg->size_bytes;
            t1 = memcat_now_ns();
            if (w->min_sample_duration_ns > 0) {
                const uint64_t deadline = t0 + w->min_sample_duration_ns;
                while (t1 < deadline) {
                    const uint64_t batch = w->duration_batch;
                    execute_passes(cfg, w->ops, w->buf_a, w->buf_b, batch, w->write_seed, &sink);
                    bytes += batch * cfg->size_bytes;
                    t1 = memcat_now_ns();
                }
            }
        } else {
            const uint64_t deadline = t0 + w->duration_ns;
            for (;;) {
                const uint64_t batch = w->duration_batch;
                execute_passes(cfg, w->ops, w->buf_a, w->buf_b, batch, w->write_seed, &sink);
                bytes += batch * cfg->size_bytes;
                uint64_t now = memcat_now_ns();
                if (now >= deadline) {
                    t1 = now;
                    break;
                }
            }
        }

        worker_slot *slot = &w->slots[(size_t)s * w->threads + w->index];
        slot->start_ns = t0;
        slot->end_ns = t1;
        slot->bytes = bytes;
        slot->sink = sink;
        memcat_atomic_fetch_add_release(&w->gate->done, 1);
    }
}

static bool mul_u64_checked(uint64_t a, uint64_t b, uint64_t *out)
{
    if (a != 0 && b > UINT64_MAX / a) {
        return false;
    }
    *out = a * b;
    return true;
}

static memcat_stats convert_stats_gbps_to_gibps(memcat_stats in)
{
    in.median = memcat_gbps_to_gibps(in.median);
    in.min = memcat_gbps_to_gibps(in.min);
    in.max = memcat_gbps_to_gibps(in.max);
    in.mean = memcat_gbps_to_gibps(in.mean);
    in.stddev = memcat_gbps_to_gibps(in.stddev);
    return in;
}

void memcat_bench_config_init(memcat_bench_config *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->mode = MEMCAT_BENCH_READ;
    cfg->run_mode = MEMCAT_RUN_FIXED_SIZE;
    cfg->size_bytes = 64ULL * 1024ULL * 1024ULL;
    cfg->threads = 1;
    cfg->warmup = 1;
    cfg->repeats = 1;
    cfg->warmup_time_ns = 0;
    cfg->min_sample_duration_ns = 0;
    cfg->duration_seconds = 1.0;
    cfg->alignment = 64;
    cfg->placement = MEMCAT_BUFFERS_SEPARATE;
    cfg->inner_iterations = 1;
    cfg->kernel = MEMCAT_KERNEL_AUTO;
    cfg->qos = MEMCAT_QOS_DEFAULT;
    cfg->affinity_cpus = NULL;
    cfg->affinity_cpu_count = 0;
    cfg->write_seed = MEMCAT_DEFAULT_WRITE_SEED;
}

bool memcat_bench_validate(const memcat_bench_config *cfg, char *err, size_t errlen)
{
    if (cfg == NULL) {
        memcat_set_error(err, errlen, "missing benchmark configuration");
        return false;
    }
    if (cfg->mode != MEMCAT_BENCH_READ && cfg->mode != MEMCAT_BENCH_WRITE &&
        cfg->mode != MEMCAT_BENCH_COPY) {
        memcat_set_error(err, errlen, "unknown benchmark mode");
        return false;
    }
    if (cfg->run_mode != MEMCAT_RUN_FIXED_SIZE &&
        cfg->run_mode != MEMCAT_RUN_FIXED_DURATION) {
        memcat_set_error(err, errlen, "unknown run mode");
        return false;
    }
    if (cfg->threads < 1 || cfg->threads > MEMCAT_MAX_THREADS) {
        memcat_set_error(err, errlen, "thread count %u is outside the supported range 1-%u",
                         cfg->threads, MEMCAT_MAX_THREADS);
        return false;
    }
    if (cfg->repeats < 1 || cfg->repeats > MEMCAT_MAX_REPEATS) {
        memcat_set_error(err, errlen, "repeats %u is outside the supported range 1-%u",
                         cfg->repeats, MEMCAT_MAX_REPEATS);
        return false;
    }
    if (cfg->warmup > MEMCAT_MAX_WARMUP) {
        memcat_set_error(err, errlen, "warmup %u exceeds the supported maximum %u",
                         cfg->warmup, MEMCAT_MAX_WARMUP);
        return false;
    }
    if (cfg->size_bytes < 64) {
        memcat_set_error(err, errlen,
                         "working-set size must be at least 64 bytes (got %llu bytes)",
                         (unsigned long long)cfg->size_bytes);
        return false;
    }
    if (cfg->size_bytes > (uint64_t)SIZE_MAX) {
        memcat_set_error(err, errlen, "working-set size does not fit in size_t");
        return false;
    }
    if (cfg->alignment < 16 || cfg->alignment > (1ULL << 30) ||
        !memcat_is_power_of_two((size_t)cfg->alignment)) {
        memcat_set_error(err, errlen,
                         "alignment must be a power of two between 16 bytes and 1 GiB (got %llu)",
                         (unsigned long long)cfg->alignment);
        return false;
    }
    if (cfg->placement != MEMCAT_BUFFERS_SEPARATE && cfg->placement != MEMCAT_BUFFERS_SHARED) {
        memcat_set_error(err, errlen, "unknown buffer placement");
        return false;
    }
    if (cfg->placement == MEMCAT_BUFFERS_SHARED && cfg->mode == MEMCAT_BENCH_WRITE) {
        memcat_set_error(err, errlen,
                         "shared-buffer mode is not supported for write benchmarks "
                         "(concurrent writes to one buffer would race; use private buffers)");
        return false;
    }
    if (cfg->inner_iterations < 1) {
        memcat_set_error(err, errlen, "inner iterations must be at least 1");
        return false;
    }
    if (cfg->warmup_time_ns > 86400ULL * MEMCAT_NS_PER_SECOND) {
        memcat_set_error(err, errlen, "warm-up time exceeds 86400 seconds");
        return false;
    }
    if (cfg->min_sample_duration_ns > 86400ULL * MEMCAT_NS_PER_SECOND) {
        memcat_set_error(err, errlen, "minimum sample duration exceeds 86400 seconds");
        return false;
    }

    uint64_t per_worker = 0;
    uint64_t total = 0;
    uint64_t alloc = 0;
    if (!mul_u64_checked(cfg->size_bytes, cfg->inner_iterations, &per_worker) ||
        !mul_u64_checked(per_worker, cfg->threads, &total) || per_worker > (uint64_t)SIZE_MAX) {
        memcat_set_error(err, errlen, "requested transfer size overflows");
        return false;
    }
    uint64_t warmup_mul = 0;
    if (cfg->run_mode == MEMCAT_RUN_FIXED_SIZE) {
        if (!mul_u64_checked(cfg->warmup, cfg->inner_iterations, &warmup_mul)) {
            memcat_set_error(err, errlen, "warm-up passes overflow");
            return false;
        }
    }
    if (cfg->run_mode == MEMCAT_RUN_FIXED_DURATION) {
        if (!isfinite(cfg->duration_seconds) || cfg->duration_seconds <= 0.0 ||
            cfg->duration_seconds > 86400.0) {
            memcat_set_error(err, errlen,
                             "duration must be greater than 0 and at most 86400 seconds");
            return false;
        }
        if (cfg->inner_iterations != 1) {
            memcat_set_error(err, errlen,
                             "inner iterations are not used in fixed-duration mode");
            return false;
        }
    }

    if (cfg->placement == MEMCAT_BUFFERS_SEPARATE) {
        uint64_t per_thread = cfg->mode == MEMCAT_BENCH_COPY ? 2 : 1;
        if (!mul_u64_checked(cfg->size_bytes, per_thread, &alloc) ||
            !mul_u64_checked(alloc, cfg->threads, &alloc) || alloc > (uint64_t)SIZE_MAX) {
            memcat_set_error(err, errlen, "total buffer allocation overflows");
            return false;
        }
    } else {
        /* Shared source buffer; copy additionally needs one private dst per worker. */
        alloc = cfg->size_bytes;
        if (cfg->mode == MEMCAT_BENCH_COPY) {
            uint64_t dsts = 0;
            if (!mul_u64_checked(cfg->size_bytes, cfg->threads, &dsts) ||
                dsts > UINT64_MAX - alloc) {
                memcat_set_error(err, errlen, "total buffer allocation overflows");
                return false;
            }
            alloc += dsts;
        }
    }

    /* Per-sample bookkeeping: one worker_slot per (repeat, thread). */
    uint64_t slot_bytes = 0;
    if (!mul_u64_checked(cfg->repeats, cfg->threads, &slot_bytes) ||
        !mul_u64_checked(slot_bytes, sizeof(worker_slot), &slot_bytes) ||
        slot_bytes > (uint64_t)SIZE_MAX) {
        memcat_set_error(err, errlen, "repeats x threads is too large for this platform");
        return false;
    }

    memcat_kernel_ops ops;
    if (!memcat_kernels_select(cfg->kernel, &ops, err, errlen)) {
        return false;
    }
    if (cfg->qos != MEMCAT_QOS_DEFAULT && !memcat_platform_supports_qos()) {
        memcat_set_error(err, errlen,
                         "QoS class '%s' is only supported on macOS (use --qos default)",
                         memcat_qos_name(cfg->qos));
        return false;
    }
    if (cfg->affinity_cpu_count > 0) {
        if (cfg->affinity_cpus == NULL) {
            memcat_set_error(err, errlen, "CPU affinity list is missing");
            return false;
        }
        if (!memcat_platform_supports_affinity()) {
            memcat_set_error(err, errlen,
                             "strict CPU affinity is not supported on this platform "
                             "(macOS exposes no CPU pinning API; use --qos instead)");
            return false;
        }
        for (size_t i = 0; i < cfg->affinity_cpu_count; i++) {
            if (cfg->affinity_cpus[i] < 0) {
                memcat_set_error(err, errlen, "invalid CPU id %d in affinity list",
                                 cfg->affinity_cpus[i]);
                return false;
            }
        }
    }
    return true;
}

void memcat_bench_result_free(memcat_bench_result *result)
{
    if (result == NULL) {
        return;
    }
    if (result->samples != NULL) {
        for (unsigned s = 0; s < result->repeats; s++) {
            free(result->samples[s].workers);
        }
        free(result->samples);
    }
    free(result->per_thread);
    free(result->affinity_cpus);
    memset(result, 0, sizeof(*result));
}

bool memcat_bench_run(const memcat_bench_config *cfg, memcat_bench_result *result,
                      char *err, size_t errlen)
{
    memset(result, 0, sizeof(*result));
    if (!memcat_bench_validate(cfg, err, errlen)) {
        return false;
    }

    memcat_kernel_ops ops;
    if (!memcat_kernels_select(cfg->kernel, &ops, err, errlen)) {
        return false;
    }

    const unsigned nthreads = cfg->threads;
    const unsigned repeats = cfg->repeats;
    const bool is_copy = cfg->mode == MEMCAT_BENCH_COPY;
    const bool shared = cfg->placement == MEMCAT_BUFFERS_SHARED;
    const size_t size = (size_t)cfg->size_bytes;
    const size_t alignment = (size_t)cfg->alignment;

    result->mode = cfg->mode;
    result->run_mode = cfg->run_mode;
    snprintf(result->kernel_name, sizeof(result->kernel_name), "%s", ops.name);
    snprintf(result->kernel_description, sizeof(result->kernel_description), "%s",
             ops.description);
    result->threads = nthreads;
    result->size_bytes = cfg->size_bytes;
    result->inner_iterations = cfg->inner_iterations;
    result->bytes_per_worker_sample = cfg->size_bytes * cfg->inner_iterations;
    result->placement = cfg->placement;
    result->alignment = cfg->alignment;
    result->warmup = cfg->warmup;
    result->repeats = repeats;
    result->warmup_time_ns = cfg->warmup_time_ns;
    result->min_sample_duration_ns =
        cfg->run_mode == MEMCAT_RUN_FIXED_SIZE ? cfg->min_sample_duration_ns : 0;
    result->duration_seconds = cfg->duration_seconds;
    result->write_seed = cfg->write_seed;
    result->qos = cfg->qos;
    result->qos_applied = cfg->qos != MEMCAT_QOS_DEFAULT && memcat_platform_supports_qos();
    result->affinity_requested = cfg->affinity_cpu_count > 0;
    result->affinity_applied = result->affinity_requested && memcat_platform_supports_affinity();
    result->affinity_cpu_count = cfg->affinity_cpu_count;

    if (cfg->run_mode == MEMCAT_RUN_FIXED_DURATION) {
        double ns = cfg->duration_seconds * (double)MEMCAT_NS_PER_SECOND;
        result->duration_ns = (uint64_t)(ns + 0.5);
        if (result->duration_ns == 0) {
            result->duration_ns = 1;
        }
    }
    if (cfg->affinity_cpu_count > 0) {
        result->affinity_cpus = (int *)malloc(cfg->affinity_cpu_count * sizeof(int));
        if (result->affinity_cpus == NULL) {
            memcat_set_error(err, errlen, "out of memory while copying the CPU affinity list");
            memcat_bench_result_free(result);
            return false;
        }
        memcpy(result->affinity_cpus, cfg->affinity_cpus, cfg->affinity_cpu_count * sizeof(int));
    }

    if (shared) {
        result->allocated_bytes_total = cfg->size_bytes;
        if (is_copy) {
            result->allocated_bytes_total += cfg->size_bytes * (uint64_t)nthreads;
        }
    } else {
        result->allocated_bytes_total =
            cfg->size_bytes * (uint64_t)nthreads * (is_copy ? 2ULL : 1ULL);
    }

    result->samples = (memcat_sample *)calloc(repeats, sizeof(memcat_sample));
    result->per_thread = (memcat_thread_result *)calloc(nthreads, sizeof(memcat_thread_result));
    worker_slot *slots = NULL;
    {
        size_t slot_bytes = (size_t)repeats * nthreads * sizeof(worker_slot);
        if (memcat_aligned_alloc(64, slot_bytes, (void **)&slots) != 0) {
            slots = NULL;
        } else {
            memset(slots, 0, slot_bytes);
        }
    }
    uint8_t **buf_a = (uint8_t **)calloc(nthreads, sizeof(uint8_t *));
    uint8_t **buf_b = is_copy ? (uint8_t **)calloc(nthreads, sizeof(uint8_t *)) : NULL;
    worker_ctx *workers = (worker_ctx *)calloc(nthreads, sizeof(worker_ctx));
    uint8_t *shared_src = NULL;
    unsigned threads_started = 0;
    double *metric = NULL;
    start_gate gate;
    if (result->samples == NULL || result->per_thread == NULL || slots == NULL ||
        buf_a == NULL || (is_copy && buf_b == NULL) || workers == NULL) {
        memcat_set_error(err, errlen, "out of memory while preparing benchmark buffers");
        goto fail_early;
    }
    for (unsigned s = 0; s < repeats; s++) {
        result->samples[s].workers =
            (memcat_worker_sample *)calloc(nthreads, sizeof(memcat_worker_sample));
        if (result->samples[s].workers == NULL) {
            memcat_set_error(err, errlen, "out of memory while preparing sample results");
            goto fail_early;
        }
    }

    if (shared) {
        int rc = memcat_aligned_alloc(alignment, size, (void **)&shared_src);
        if (rc != 0) {
            memcat_set_error(err, errlen,
                             "failed to allocate shared %llu-byte buffer: %s (total requested "
                             "%llu bytes). Try a smaller --size or fewer --threads.",
                             (unsigned long long)size, strerror(rc),
                             (unsigned long long)result->allocated_bytes_total);
            goto fail_early;
        }
        memcat_init_buffer(shared_src, size, 0x243F6A8885A308D3ULL);
        for (unsigned i = 0; i < nthreads; i++) {
            buf_a[i] = shared_src;
        }
        if (is_copy) {
            for (unsigned i = 0; i < nthreads; i++) {
                rc = memcat_aligned_alloc(alignment, size, (void **)&buf_b[i]);
                if (rc != 0) {
                    memcat_set_error(err, errlen,
                                     "failed to allocate %llu-byte destination buffer for worker "
                                     "%u: %s (total requested %llu bytes). Try a smaller --size "
                                     "or fewer --threads.",
                                     (unsigned long long)size, i, strerror(rc),
                                     (unsigned long long)result->allocated_bytes_total);
                    goto fail_early;
                }
            }
        }
    } else {
        for (unsigned i = 0; i < nthreads; i++) {
            int rc = memcat_aligned_alloc(alignment, size, (void **)&buf_a[i]);
            if (rc != 0) {
                memcat_set_error(err, errlen,
                                 "failed to allocate %llu-byte buffer for worker %u: %s (total "
                                 "requested %llu bytes). Try a smaller --size, fewer --threads, "
                                 "or --shared-buffer for read/copy.",
                                 (unsigned long long)size, i, strerror(rc),
                                 (unsigned long long)result->allocated_bytes_total);
                goto fail_early;
            }
            if (is_copy) {
                rc = memcat_aligned_alloc(alignment, size, (void **)&buf_b[i]);
                if (rc != 0) {
                    memcat_set_error(err, errlen,
                                     "failed to allocate %llu-byte destination buffer for worker "
                                     "%u: %s (total requested %llu bytes). Try a smaller --size, "
                                     "fewer --threads, or --shared-buffer.",
                                     (unsigned long long)size, i, strerror(rc),
                                     (unsigned long long)result->allocated_bytes_total);
                    goto fail_early;
                }
            }
        }
    }

    memcat_atomic_init(&gate.ready, 0);
    memcat_atomic_init(&gate.go, 0);
    memcat_atomic_init(&gate.done, 0);
    memcat_atomic_init(&gate.abort, 0);

    uint64_t duration_batch = (MEMCAT_DURATION_BATCH_BYTES + cfg->size_bytes - 1) / cfg->size_bytes;
    if (duration_batch == 0) {
        duration_batch = 1;
    }
    if (duration_batch > 65536) {
        duration_batch = 65536;
    }

    for (unsigned i = 0; i < nthreads; i++) {
        worker_ctx *w = &workers[i];
        w->cfg = cfg;
        w->ops = &ops;
        w->gate = &gate;
        w->index = i;
        w->threads = nthreads;
        w->buf_a = buf_a[i];
        w->buf_b = is_copy ? buf_b[i] : NULL;
        w->init_a = !shared;
        w->init_b = is_copy;
        w->init_seed_a = 0x243F6A8885A308D3ULL + (uint64_t)i * 0x9E3779B97F4A7C15ULL;
        w->init_seed_b = 0xA4093822299F31D0ULL + (uint64_t)i * 0x9E3779B97F4A7C15ULL;
        w->write_seed = shared ? cfg->write_seed
                               : cfg->write_seed + (uint64_t)i * 0x9E3779B97F4A7C15ULL;
        w->warmup_passes = cfg->run_mode == MEMCAT_RUN_FIXED_SIZE
                               ? (uint64_t)cfg->warmup * cfg->inner_iterations
                               : (uint64_t)cfg->warmup;
        w->duration_batch = duration_batch;
        w->warmup_time_ns = cfg->warmup_time_ns;
        w->min_sample_duration_ns = result->min_sample_duration_ns;
        w->duration_ns = result->duration_ns;
        w->slots = slots;
        w->cpu_actual = -1;
    }

    for (unsigned i = 0; i < nthreads; i++) {
        char thread_err[192] = "";
        if (!memcat_thread_create(&workers[i].thread, worker_main, &workers[i], thread_err,
                                  sizeof(thread_err))) {
            memcat_set_error(err, errlen, "worker %u: %s", i, thread_err);
            memcat_atomic_store_release(&gate.abort, 1);
            for (unsigned j = 0; j < threads_started; j++) {
                memcat_thread_join(&workers[j].thread);
            }
            goto fail_early;
        }
        workers[i].thread_started = true;
        threads_started = i + 1;
    }

    bool aborted = false;
    for (unsigned s = 0; s < repeats; s++) {
        if (!main_wait_counter(&gate, &gate.ready, nthreads)) {
            aborted = true;
            break;
        }
        memcat_atomic_store_relaxed(&gate.ready, 0);
        memcat_atomic_store_release(&gate.go, s + 1);
        if (!main_wait_counter(&gate, &gate.done, nthreads)) {
            aborted = true;
            break;
        }
        memcat_atomic_store_relaxed(&gate.done, 0);
    }

    if (aborted) {
        memcat_atomic_store_release(&gate.abort, 1);
        for (unsigned j = 0; j < threads_started; j++) {
            memcat_thread_join(&workers[j].thread);
        }
        bool reported = false;
        for (unsigned i = 0; i < nthreads && !reported; i++) {
            if (workers[i].failed && workers[i].err[0] != '\0') {
                memcat_set_error(err, errlen, "%s", workers[i].err);
                reported = true;
            }
        }
        if (!reported) {
            memcat_set_error(err, errlen, "benchmark aborted by a worker failure");
        }
        goto fail_early;
    }

    for (unsigned j = 0; j < threads_started; j++) {
        memcat_thread_join(&workers[j].thread);
    }
    for (unsigned i = 0; i < nthreads; i++) {
        if (workers[i].failed) {
            memcat_set_error(err, errlen, "%s",
                             workers[i].err[0] != '\0' ? workers[i].err
                                                       : "worker thread failed");
            goto fail_early;
        }
    }

    metric = (double *)malloc((size_t)repeats * sizeof(double));
    if (metric == NULL) {
        memcat_set_error(err, errlen, "out of memory while computing statistics");
        goto fail_early;
    }

    /* Fold raw worker slots into per-sample results. */
    for (unsigned s = 0; s < repeats; s++) {
        memcat_sample *sm = &result->samples[s];
        uint64_t total = 0;
        uint64_t min_start = UINT64_MAX;
        uint64_t max_end = 0;
        for (unsigned i = 0; i < nthreads; i++) {
            const worker_slot *ws = &slots[(size_t)s * nthreads + i];
            sm->workers[i].elapsed_ns = ws->end_ns > ws->start_ns ? ws->end_ns - ws->start_ns : 1;
            sm->workers[i].bytes = ws->bytes;
            total += ws->bytes;
            if (ws->start_ns < min_start) {
                min_start = ws->start_ns;
            }
            if (ws->end_ns > max_end) {
                max_end = ws->end_ns;
            }
            if (s + 1 == repeats) {
                result->checksum = memcat_checksum_mix(result->checksum, ws->sink);
            }
        }
        sm->total_bytes = total;
        sm->start_ns = min_start;
        sm->end_ns = max_end;
        sm->wall_elapsed_ns = max_end > min_start ? max_end - min_start : 1;
        sm->aggregate_gbps = (double)total / (double)sm->wall_elapsed_ns;
        sm->aggregate_bytes_per_sec = sm->aggregate_gbps * 1e9;
        sm->aggregate_gibps = memcat_gbps_to_gibps(sm->aggregate_gbps);
    }

    for (unsigned s = 0; s < repeats; s++) {
        metric[s] = result->samples[s].aggregate_gbps;
    }
    result->aggregate_gbps = memcat_stats_compute(metric, repeats);
    result->aggregate_gibps = convert_stats_gbps_to_gibps(result->aggregate_gbps);
    for (unsigned s = 0; s < repeats; s++) {
        metric[s] = (double)result->samples[s].wall_elapsed_ns / 1e6;
    }
    result->wall_elapsed_ms = memcat_stats_compute(metric, repeats);

    /* Per-thread statistics across samples. */
    for (unsigned i = 0; i < nthreads; i++) {
        memcat_thread_result *tr = &result->per_thread[i];
        tr->thread = i;
        tr->cpu = workers[i].cpu_actual;
        long double sum_bytes = 0.0L;
        for (unsigned s = 0; s < repeats; s++) {
            sum_bytes += (long double)result->samples[s].workers[i].bytes;
        }
        tr->bytes_per_sample = (uint64_t)(sum_bytes / (long double)repeats + 0.5L);

        for (unsigned s = 0; s < repeats; s++) {
            metric[s] = (double)result->samples[s].workers[i].elapsed_ns / 1e6;
        }
        memcat_stats elapsed = memcat_stats_compute(metric, repeats);
        tr->elapsed_ms_median = elapsed.median;
        tr->elapsed_ms_mean = elapsed.mean;
        tr->elapsed_ms_min = elapsed.min;
        tr->elapsed_ms_max = elapsed.max;
        tr->elapsed_ms_stddev = elapsed.stddev;

        for (unsigned s = 0; s < repeats; s++) {
            const memcat_worker_sample *ws = &result->samples[s].workers[i];
            metric[s] = (double)ws->bytes / (double)(ws->elapsed_ns != 0 ? ws->elapsed_ns : 1);
        }
        tr->gbps = memcat_stats_compute(metric, repeats);
        tr->gibps = convert_stats_gbps_to_gibps(tr->gbps);
    }

    free(metric);
    free(workers);
    if (shared) {
        memcat_aligned_free(shared_src);
    } else {
        for (unsigned i = 0; i < nthreads; i++) {
            memcat_aligned_free(buf_a[i]);
        }
    }
    if (is_copy) {
        for (unsigned i = 0; i < nthreads; i++) {
            memcat_aligned_free(buf_b[i]);
        }
    }
    free(buf_a);
    free(buf_b);
    memcat_aligned_free(slots);
    return true;

fail_early:
    /* Also reached when the bookkeeping arrays themselves failed to allocate,
     * so buf_a / buf_b may be NULL here. */
    free(metric);
    free(workers);
    if (shared) {
        memcat_aligned_free(shared_src);
    } else if (buf_a != NULL) {
        for (unsigned i = 0; i < nthreads; i++) {
            memcat_aligned_free(buf_a[i]);
        }
    }
    if (is_copy && buf_b != NULL) {
        for (unsigned i = 0; i < nthreads; i++) {
            memcat_aligned_free(buf_b[i]);
        }
    }
    free(buf_a);
    free(buf_b);
    memcat_aligned_free(slots);
    memcat_bench_result_free(result);
    return false;
}
