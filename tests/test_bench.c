#include "test_helpers.h"

#include "memcat/bench.h"
#include "memcat/memory.h"
#include "memcat/platform.h"

#if defined(__linux__)
#include <sched.h>
#endif

static void check_stats_finite(const memcat_stats *s, size_t expected_count)
{
    CHECK_U64(s->count, expected_count);
    CHECK(isfinite(s->median));
    CHECK(isfinite(s->min));
    CHECK(isfinite(s->max));
    CHECK(isfinite(s->mean));
    CHECK(isfinite(s->stddev));
    CHECK(s->min <= s->median + 1e-12);
    CHECK(s->median <= s->max + 1e-12);
    CHECK(s->min <= s->max + 1e-12);
    CHECK(s->stddev >= 0.0);
}

static void test_fixed_size(void)
{
    memcat_bench_mode modes[] = { MEMCAT_BENCH_READ, MEMCAT_BENCH_WRITE, MEMCAT_BENCH_COPY };
    for (size_t mi = 0; mi < sizeof(modes) / sizeof(modes[0]); mi++) {
        memcat_bench_config cfg;
        memcat_bench_config_init(&cfg);
        cfg.mode = modes[mi];
        cfg.size_bytes = 256 * 1024;
        cfg.threads = 2;
        cfg.warmup = 1;
        cfg.repeats = 3;
        cfg.kernel = MEMCAT_KERNEL_AUTO;
        cfg.alignment = 64;

        memcat_bench_result res;
        char err[256] = "";
        bool ok = memcat_bench_run(&cfg, &res, err, sizeof(err));
        CHECK_MSG(ok, "bench %s failed: %s", memcat_bench_mode_name(cfg.mode), err);
        if (!ok) {
            continue;
        }
        CHECK_U64(res.threads, 2);
        CHECK_U64(res.repeats, 3);
        CHECK_U64(res.size_bytes, cfg.size_bytes);
        CHECK_U64(res.bytes_per_worker_sample, cfg.size_bytes);
        uint64_t per_thread_alloc = cfg.size_bytes * (cfg.mode == MEMCAT_BENCH_COPY ? 2 : 1);
        CHECK_U64(res.allocated_bytes_total, per_thread_alloc * cfg.threads);
        CHECK(res.samples != NULL && res.per_thread != NULL);
        if (res.samples == NULL || res.per_thread == NULL) {
            memcat_bench_result_free(&res);
            continue;
        }
        check_stats_finite(&res.aggregate_gbps, 3);
        check_stats_finite(&res.aggregate_gibps, 3);
        check_stats_finite(&res.wall_elapsed_ms, 3);
        CHECK_NEAR(res.aggregate_gibps.median, memcat_gbps_to_gibps(res.aggregate_gbps.median), 1e-9);

        for (unsigned s = 0; s < res.repeats; s++) {
            const memcat_sample *sm = &res.samples[s];
            CHECK(sm->workers != NULL);
            uint64_t sum = 0;
            for (unsigned i = 0; i < res.threads; i++) {
                CHECK_U64(sm->workers[i].bytes, cfg.size_bytes);
                CHECK(sm->workers[i].elapsed_ns > 0);
                CHECK(sm->wall_elapsed_ns >= sm->workers[i].elapsed_ns);
                sum += sm->workers[i].bytes;
            }
            CHECK_U64(sm->total_bytes, sum);
            CHECK_U64(sm->total_bytes, cfg.size_bytes * cfg.threads);
            CHECK(sm->wall_elapsed_ns > 0);
            double expected_gbps = (double)sm->total_bytes / (double)sm->wall_elapsed_ns;
            CHECK_NEAR(sm->aggregate_gbps, expected_gbps, expected_gbps * 1e-12 + 1e-12);
            CHECK_NEAR(sm->aggregate_gibps, memcat_gbps_to_gibps(expected_gbps),
                       expected_gbps * 1e-12 + 1e-12);
            CHECK(sm->aggregate_bytes_per_sec > 0.0);
        }
        double values[3];
        for (unsigned s = 0; s < res.repeats; s++) {
            values[s] = res.samples[s].aggregate_gbps;
        }
        memcat_stats expected = memcat_stats_compute(values, 3);
        CHECK_NEAR(res.aggregate_gbps.median, expected.median, 1e-9);
        CHECK_NEAR(res.aggregate_gbps.min, expected.min, 1e-9);
        CHECK_NEAR(res.aggregate_gbps.max, expected.max, 1e-9);
        CHECK_NEAR(res.aggregate_gbps.stddev, expected.stddev, 1e-9);

        for (unsigned i = 0; i < res.threads; i++) {
            const memcat_thread_result *tr = &res.per_thread[i];
            CHECK_U64(tr->thread, i);
            CHECK_U64(tr->bytes_per_sample, cfg.size_bytes);
            CHECK(tr->elapsed_ms_median > 0.0);
            CHECK(tr->elapsed_ms_min <= tr->elapsed_ms_median + 1e-12);
            CHECK(tr->elapsed_ms_median <= tr->elapsed_ms_max + 1e-12);
            check_stats_finite(&tr->gbps, 3);
            check_stats_finite(&tr->gibps, 3);
            CHECK(tr->gbps.min > 0.0);
            CHECK_NEAR(tr->gibps.median, memcat_gbps_to_gibps(tr->gbps.median), 1e-9);
        }
        if (cfg.mode == MEMCAT_BENCH_READ) {
            CHECK(res.checksum != 0);
        }
        memcat_bench_result_free(&res);
        CHECK(res.samples == NULL && res.per_thread == NULL);
    }
}

static void test_shared_buffer(void)
{
    memcat_bench_mode modes[] = { MEMCAT_BENCH_READ, MEMCAT_BENCH_COPY };
    for (size_t mi = 0; mi < 2; mi++) {
        memcat_bench_config cfg;
        memcat_bench_config_init(&cfg);
        cfg.mode = modes[mi];
        cfg.size_bytes = 128 * 1024;
        cfg.threads = 2;
        cfg.warmup = 0;
        cfg.repeats = 2;
        cfg.placement = MEMCAT_BUFFERS_SHARED;
        memcat_bench_result res;
        char err[256] = "";
        bool ok = memcat_bench_run(&cfg, &res, err, sizeof(err));
        CHECK_MSG(ok, "shared %s failed: %s", memcat_bench_mode_name(cfg.mode), err);
        if (!ok) {
            continue;
        }
        uint64_t expected_alloc = cfg.size_bytes;
        if (cfg.mode == MEMCAT_BENCH_COPY) {
            expected_alloc += cfg.size_bytes * cfg.threads;
        }
        CHECK_U64(res.allocated_bytes_total, expected_alloc);
        CHECK_U64(res.placement, MEMCAT_BUFFERS_SHARED);
        for (unsigned s = 0; s < res.repeats; s++) {
            CHECK_U64(res.samples[s].total_bytes, cfg.size_bytes * cfg.threads);
        }
        memcat_bench_result_free(&res);
    }

    /* Shared writes are rejected (workers would race on the same bytes). */
    memcat_bench_config cfg;
    memcat_bench_config_init(&cfg);
    cfg.mode = MEMCAT_BENCH_WRITE;
    cfg.size_bytes = 64 * 1024;
    cfg.placement = MEMCAT_BUFFERS_SHARED;
    memcat_bench_result res;
    char err[256] = "";
    CHECK(!memcat_bench_run(&cfg, &res, err, sizeof(err)));
    CHECK(strstr(err, "shared-buffer") != NULL);
}

static void test_fixed_duration(void)
{
    memcat_bench_config cfg;
    memcat_bench_config_init(&cfg);
    cfg.mode = MEMCAT_BENCH_READ;
    cfg.run_mode = MEMCAT_RUN_FIXED_DURATION;
    cfg.size_bytes = 128 * 1024;
    cfg.threads = 2;
    cfg.warmup = 0;
    cfg.repeats = 2;
    cfg.duration_seconds = 0.03;
    cfg.kernel = MEMCAT_KERNEL_SCALAR;

    memcat_bench_result res;
    char err[256] = "";
    bool ok = memcat_bench_run(&cfg, &res, err, sizeof(err));
    CHECK_MSG(ok, "duration bench failed: %s", err);
    if (!ok) {
        return;
    }
    CHECK_U64(res.run_mode, MEMCAT_RUN_FIXED_DURATION);
    CHECK(res.duration_ns == 30000000ULL);
    CHECK_U64(res.repeats, 2);
    CHECK(res.aggregate_gbps.median > 0.0);
    for (unsigned s = 0; s < res.repeats; s++) {
        for (unsigned i = 0; i < res.threads; i++) {
            CHECK(res.samples[s].workers[i].bytes > 0);
            CHECK(res.samples[s].workers[i].elapsed_ns >= res.duration_ns);
        }
    }
    for (unsigned i = 0; i < res.threads; i++) {
        CHECK(res.per_thread[i].bytes_per_sample > 0);
        CHECK(res.per_thread[i].gbps.median > 0.0);
    }
    memcat_bench_result_free(&res);
}

static void test_inner_iterations(void)
{
    memcat_bench_config cfg;
    memcat_bench_config_init(&cfg);
    cfg.mode = MEMCAT_BENCH_READ;
    cfg.size_bytes = 64 * 1024;
    cfg.inner_iterations = 4;
    cfg.threads = 2;
    cfg.warmup = 1;
    cfg.repeats = 2;
    cfg.kernel = MEMCAT_KERNEL_SCALAR;

    memcat_bench_result res;
    char err[256] = "";
    bool ok = memcat_bench_run(&cfg, &res, err, sizeof(err));
    CHECK_MSG(ok, "inner iterations bench failed: %s", err);
    if (!ok) {
        return;
    }
    CHECK_U64(res.bytes_per_worker_sample, cfg.size_bytes * cfg.inner_iterations);
    for (unsigned s = 0; s < res.repeats; s++) {
        CHECK_U64(res.samples[s].total_bytes,
                  cfg.size_bytes * cfg.inner_iterations * cfg.threads);
    }
    for (unsigned i = 0; i < res.threads; i++) {
        CHECK_U64(res.per_thread[i].bytes_per_sample,
                  cfg.size_bytes * cfg.inner_iterations);
    }
    memcat_bench_result_free(&res);
}

static void test_kernel_backends(void)
{
    memcat_kernel_t kernels[3] = { MEMCAT_KERNEL_SCALAR, MEMCAT_KERNEL_NEON, MEMCAT_KERNEL_ASM };
    for (size_t k = 0; k < 3; k++) {
        if (!memcat_kernel_is_available(kernels[k])) {
            continue;
        }
        memcat_bench_config cfg;
        memcat_bench_config_init(&cfg);
        cfg.mode = MEMCAT_BENCH_READ;
        cfg.size_bytes = 64 * 1024;
        cfg.threads = 1;
        cfg.warmup = 0;
        cfg.repeats = 1;
        cfg.kernel = kernels[k];

        memcat_kernel_ops ops;
        char err[256] = "";
        CHECK(memcat_kernels_select(kernels[k], &ops, err, sizeof(err)));

        memcat_bench_result res;
        bool ok = memcat_bench_run(&cfg, &res, err, sizeof(err));
        CHECK_MSG(ok, "kernel %s bench failed: %s", memcat_kernel_name(kernels[k]), err);
        if (!ok) {
            continue;
        }
        CHECK(strcmp(res.kernel_name, ops.name) == 0);
        CHECK(res.checksum != 0);
        CHECK(res.aggregate_gbps.median > 0.0);
        memcat_bench_result_free(&res);
    }
}

static void test_validation(void)
{
    char err[256] = "";
    memcat_kernel_ops ops;
    memcat_bench_config cfg;
    memcat_bench_config_init(&cfg);
    CHECK(memcat_bench_validate(&cfg, err, sizeof(err)));

    memcat_bench_config bad = cfg;
    bad.size_bytes = 63;
    CHECK(!memcat_bench_validate(&bad, err, sizeof(err)));
    bad = cfg;
    bad.threads = 0;
    CHECK(!memcat_bench_validate(&bad, err, sizeof(err)));
    bad = cfg;
    bad.repeats = 0;
    CHECK(!memcat_bench_validate(&bad, err, sizeof(err)));
    bad = cfg;
    bad.alignment = 24;
    CHECK(!memcat_bench_validate(&bad, err, sizeof(err)));
    bad = cfg;
    bad.alignment = 8;
    CHECK(!memcat_bench_validate(&bad, err, sizeof(err)));
    bad = cfg;
    bad.run_mode = MEMCAT_RUN_FIXED_DURATION;
    bad.duration_seconds = 0.0;
    CHECK(!memcat_bench_validate(&bad, err, sizeof(err)));
    bad.duration_seconds = 0.01;
    bad.inner_iterations = 2;
    CHECK(!memcat_bench_validate(&bad, err, sizeof(err)));
    bad = cfg;
    bad.qos = MEMCAT_QOS_UTILITY;
#if defined(__APPLE__)
    CHECK(memcat_bench_validate(&bad, err, sizeof(err)));
#else
    CHECK(!memcat_bench_validate(&bad, err, sizeof(err)));
#endif
    bad = cfg;
    bad.kernel = MEMCAT_KERNEL_NEON;
    CHECK(memcat_bench_validate(&bad, err, sizeof(err)) == (MEMCAT_HAVE_NEON != 0));
    bad = cfg;
    bad.kernel = MEMCAT_KERNEL_ASM;
    CHECK(memcat_bench_validate(&bad, err, sizeof(err)) == (MEMCAT_HAVE_ASM != 0));
    CHECK(memcat_kernels_select(MEMCAT_KERNEL_AUTO, &ops, err, sizeof(err)));

    int cpu = 0;
    bad = cfg;
    bad.affinity_cpus = &cpu;
    bad.affinity_cpu_count = 1;
#if defined(__linux__) || defined(__FreeBSD__) || defined(_WIN32)
    CHECK(memcat_bench_validate(&bad, err, sizeof(err)));
#else
    CHECK(!memcat_bench_validate(&bad, err, sizeof(err)));
    CHECK(strstr(err, "affinity") != NULL);
#endif
}

static void test_qos_run(void)
{
#if defined(__APPLE__)
    memcat_qos_t classes[] = { MEMCAT_QOS_USER_INTERACTIVE, MEMCAT_QOS_USER_INITIATED,
                               MEMCAT_QOS_UTILITY, MEMCAT_QOS_BACKGROUND };
    for (size_t i = 0; i < sizeof(classes) / sizeof(classes[0]); i++) {
        memcat_bench_config cfg;
        memcat_bench_config_init(&cfg);
        cfg.mode = MEMCAT_BENCH_READ;
        cfg.size_bytes = 64 * 1024;
        cfg.threads = 1;
        cfg.warmup = 0;
        cfg.repeats = 1;
        cfg.qos = classes[i];
        memcat_bench_result res;
        char err[256] = "";
        bool ok = memcat_bench_run(&cfg, &res, err, sizeof(err));
        CHECK_MSG(ok, "QoS run %s failed: %s", memcat_qos_name(classes[i]), err);
        if (ok) {
            CHECK(res.qos_applied);
            CHECK(res.qos == classes[i]);
            memcat_bench_result_free(&res);
        }
    }
#else
    memcat_bench_config cfg;
    memcat_bench_config_init(&cfg);
    cfg.size_bytes = 64 * 1024;
    cfg.qos = MEMCAT_QOS_BACKGROUND;
    memcat_bench_result res;
    char err[256] = "";
    CHECK(!memcat_bench_run(&cfg, &res, err, sizeof(err)));
    CHECK(err[0] != '\0');
#endif
}

static void test_affinity_run(void)
{
#if defined(__linux__)
    cpu_set_t original;
    CPU_ZERO(&original);
    if (sched_getaffinity(0, sizeof(original), &original) != 0) {
        return;
    }
    int allowed = -1;
    int allowed_count = 0;
    for (int cpu = 0; cpu < CPU_SETSIZE; cpu++) {
        if (CPU_ISSET((unsigned)cpu, &original)) {
            if (allowed < 0) {
                allowed = cpu;
            }
            allowed_count++;
        }
    }
    if (allowed < 0) {
        return;
    }
    int cpus[2] = { allowed, allowed };
    memcat_bench_config cfg;
    memcat_bench_config_init(&cfg);
    cfg.mode = MEMCAT_BENCH_READ;
    cfg.size_bytes = 64 * 1024;
    cfg.threads = 2;
    cfg.warmup = 0;
    cfg.repeats = 1;
    cfg.affinity_cpus = cpus;
    cfg.affinity_cpu_count = (size_t)(allowed_count >= 2 ? 2 : 1);

    memcat_bench_result res;
    char err[256] = "";
    bool ok = memcat_bench_run(&cfg, &res, err, sizeof(err));
    CHECK_MSG(ok, "affinity bench failed: %s", err);
    if (ok) {
        CHECK(res.affinity_requested);
        CHECK(res.affinity_applied);
        CHECK_U64(res.affinity_cpu_count, cfg.affinity_cpu_count);
        for (unsigned i = 0; i < res.threads; i++) {
            int expected = cpus[i % cfg.affinity_cpu_count];
            CHECK_U64((uint64_t)(res.per_thread[i].cpu >= 0 ? res.per_thread[i].cpu : -1),
                      (uint64_t)expected);
        }
        memcat_bench_result_free(&res);
    }
#elif defined(_WIN32)
    int cpus[1] = { 0 };
    memcat_bench_config cfg;
    memcat_bench_config_init(&cfg);
    cfg.mode = MEMCAT_BENCH_READ;
    cfg.size_bytes = 64 * 1024;
    cfg.threads = 2;
    cfg.warmup = 0;
    cfg.repeats = 1;
    cfg.affinity_cpus = cpus;
    cfg.affinity_cpu_count = 1;

    memcat_bench_result res;
    char err[256] = "";
    bool ok = memcat_bench_run(&cfg, &res, err, sizeof(err));
    CHECK_MSG(ok, "affinity bench failed: %s", err);
    if (ok) {
        CHECK(res.affinity_requested);
        CHECK(res.affinity_applied);
        CHECK_U64(res.affinity_cpu_count, 1);
        for (unsigned i = 0; i < res.threads; i++) {
            CHECK_U64((uint64_t)res.per_thread[i].cpu, 0);
        }
        memcat_bench_result_free(&res);
    }
#else
    int cpu = 0;
    memcat_bench_config cfg;
    memcat_bench_config_init(&cfg);
    cfg.size_bytes = 64 * 1024;
    cfg.affinity_cpus = &cpu;
    cfg.affinity_cpu_count = 1;
    memcat_bench_result res;
    char err[256] = "";
    CHECK(!memcat_bench_run(&cfg, &res, err, sizeof(err)));
    CHECK(strstr(err, "not supported") != NULL);
#endif
}

static void test_warmup_and_sample_floor(void)
{
    memcat_bench_config cfg;
    memcat_bench_config_init(&cfg);
    cfg.mode = MEMCAT_BENCH_READ;
    cfg.size_bytes = 64 * 1024;
    cfg.threads = 2;
    cfg.warmup = 0;
    cfg.warmup_time_ns = 20ULL * 1000ULL * 1000ULL; /* 20 ms */
    cfg.min_sample_duration_ns = 2ULL * 1000ULL * 1000ULL; /* 2 ms */
    cfg.repeats = 2;
    cfg.kernel = MEMCAT_KERNEL_SCALAR;

    const uint64_t wall_start = memcat_now_ns();
    memcat_bench_result res;
    char err[256] = "";
    bool ok = memcat_bench_run(&cfg, &res, err, sizeof(err));
    const uint64_t wall_end = memcat_now_ns();
    CHECK_MSG(ok, "warmup/sample-floor bench failed: %s", err);
    if (!ok) {
        return;
    }
    CHECK(wall_end - wall_start >= cfg.warmup_time_ns);
    CHECK_U64(res.warmup_time_ns, cfg.warmup_time_ns);
    CHECK_U64(res.min_sample_duration_ns, cfg.min_sample_duration_ns);
    for (unsigned s = 0; s < res.repeats; s++) {
        for (unsigned i = 0; i < res.threads; i++) {
            const memcat_worker_sample *ws = &res.samples[s].workers[i];
            CHECK(ws->elapsed_ns >= cfg.min_sample_duration_ns);
            CHECK(ws->bytes >= cfg.size_bytes);
            CHECK((ws->bytes % cfg.size_bytes) == 0);
        }
        CHECK(res.samples[s].total_bytes >= cfg.size_bytes * res.threads);
        double expected = (double)res.samples[s].total_bytes /
                          (double)res.samples[s].wall_elapsed_ns;
        CHECK_NEAR(res.samples[s].aggregate_gbps, expected, 1e-9);
    }
    for (unsigned i = 0; i < res.threads; i++) {
        const memcat_thread_result *tr = &res.per_thread[i];
        CHECK(tr->elapsed_ms_median >= 2.0 - 1e-9);
        CHECK(tr->elapsed_ms_mean >= 2.0 - 1e-9);
        CHECK_NEAR(tr->elapsed_ms_mean,
                   (double)res.samples[0].workers[i].elapsed_ns / 1e6 * 0.5 +
                       (double)res.samples[1].workers[i].elapsed_ns / 1e6 * 0.5,
                   1e-9);
        CHECK(tr->gbps.count == 2);
    }
    memcat_bench_result_free(&res);
}

int main(void)
{
    RUN_TEST(test_fixed_size);
    RUN_TEST(test_shared_buffer);
    RUN_TEST(test_fixed_duration);
    RUN_TEST(test_inner_iterations);
    RUN_TEST(test_kernel_backends);
    RUN_TEST(test_validation);
    RUN_TEST(test_qos_run);
    RUN_TEST(test_affinity_run);
    RUN_TEST(test_warmup_and_sample_floor);
    return TEST_SUMMARY();
}
