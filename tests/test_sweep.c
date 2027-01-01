#include "test_helpers.h"

#include "memcat/platform.h"
#include "memcat/sweep.h"
#include "memcat/util.h"

static void test_build_sizes(void)
{
    uint64_t *sizes = NULL;
    size_t count = 0;
    char err[256] = "";

    CHECK(memcat_sweep_build_sizes(4096, 512ULL * 1024 * 1024, 2.0, &sizes, &count, err,
                                   sizeof(err)));
    CHECK_U64(count, 18);
    if (count == 18) {
        CHECK_U64(sizes[0], 4096);
        CHECK_U64(sizes[17], 512ULL * 1024 * 1024);
        for (size_t i = 0; i < count; i++) {
            CHECK_U64(sizes[i], 4096ULL << i);
        }
    }
    free(sizes);
    sizes = NULL;

    CHECK(memcat_sweep_build_sizes(4096, 4096, 2.0, &sizes, &count, err, sizeof(err)));
    CHECK_U64(count, 1);
    if (count == 1) {
        CHECK_U64(sizes[0], 4096);
    }
    free(sizes);
    sizes = NULL;

    CHECK(memcat_sweep_build_sizes(1000, 5000, 2.0, &sizes, &count, err, sizeof(err)));
    CHECK_U64(count, 4);
    if (count == 4) {
        CHECK_U64(sizes[0], 1000);
        CHECK_U64(sizes[1], 2000);
        CHECK_U64(sizes[2], 4000);
        CHECK_U64(sizes[3], 5000);
    }
    free(sizes);
    sizes = NULL;

    CHECK(memcat_sweep_build_sizes(4096, 512ULL * 1024 * 1024, 1.5, &sizes, &count, err,
                                   sizeof(err)));
    CHECK(count > 20);
    if (count > 0) {
        CHECK_U64(sizes[0], 4096);
        CHECK_U64(sizes[1], 6144);
        CHECK_U64(sizes[2], 9216);
        CHECK_U64(sizes[3], 13824);
        CHECK_U64(sizes[count - 1], 512ULL * 1024 * 1024);
        for (size_t i = 1; i < count; i++) {
            CHECK(sizes[i] > sizes[i - 1]);
        }
    }
    free(sizes);
    sizes = NULL;

    CHECK(!memcat_sweep_build_sizes(63, 5000, 2.0, &sizes, &count, err, sizeof(err)));
    CHECK(!memcat_sweep_build_sizes(5000, 4000, 2.0, &sizes, &count, err, sizeof(err)));
    CHECK(!memcat_sweep_build_sizes(4096, 8192, 1.0, &sizes, &count, err, sizeof(err)));
    CHECK(!memcat_sweep_build_sizes(4096, 8192, 0.5, &sizes, &count, err, sizeof(err)));
    /* A very small factor with a 4 KiB minimum yields a valid, long geometric sweep. */
    CHECK(memcat_sweep_build_sizes(4096, 512ULL * 1024 * 1024, 1.01, &sizes, &count, err,
                                   sizeof(err)));
    CHECK(count > 100 && count < MEMCAT_SWEEP_MAX_POINTS);
    for (size_t i = 1; i < count; i++) {
        CHECK(sizes[i] > sizes[i - 1]);
    }
    free(sizes);
    sizes = NULL;

    /* Factors below the rounding granularity still make strict progress to max. */
    CHECK(memcat_sweep_build_sizes(64, 512ULL * 1024 * 1024, 1.0001, &sizes, &count, err,
                                   sizeof(err)));
    CHECK(count > 10 && count < MEMCAT_SWEEP_MAX_POINTS);
    if (count > 0) {
        CHECK_U64(sizes[0], 64);
        CHECK_U64(sizes[count - 1], 512ULL * 1024 * 1024);
        for (size_t i = 1; i < count; i++) {
            CHECK(sizes[i] > sizes[i - 1]);
        }
    }
    free(sizes);
    sizes = NULL;
    CHECK(memcat_sweep_build_sizes(4096, 512ULL * 1024 * 1024, 1.5, &sizes, &count, err,
                                   sizeof(err)));
    free(sizes);
    sizes = NULL;
}

static void test_analyze(void)
{
    const uint64_t sizes[] = { 4096, 8192, 16384, 32768, 65536, 131072, 262144 };
    const double bandwidths[] = { 100.0, 99.0, 98.0, 70.0, 69.0, 68.0, 40.0 };
    memcat_sweep_point points[7];
    memset(points, 0, sizeof(points));
    for (size_t i = 0; i < 7; i++) {
        points[i].size_bytes = sizes[i];
        points[i].bandwidth.median = bandwidths[i];
    }
    memcat_cache_info cache;
    memset(&cache, 0, sizeof(cache));
    cache.cluster_available = true;
    cache.perf_l1d_bytes = 32768;
    cache.perf_l2_bytes = 262144;
    cache.eff_l1d_bytes = 16384;
    cache.eff_l2_bytes = 65536;
    cache.line_size_bytes = 128;

    size_t candidates = memcat_sweep_analyze(points, 7, MEMCAT_SWEEP_BANDWIDTH, 15.0, 25.0,
                                             &cache);
    CHECK_U64(candidates, 2);
    CHECK(!points[0].candidate_boundary && points[0].change_pct == 0.0);
    CHECK(!points[1].candidate_boundary);
    CHECK(!points[2].candidate_boundary);
    CHECK(points[3].candidate_boundary);
    CHECK_NEAR(points[3].change_pct, (70.0 - 98.0) / 98.0 * 100.0, 1e-9);
    CHECK(strstr(points[3].near_cache, "P-cluster L1D") != NULL);
    CHECK(strstr(points[3].near_cache, "E-cluster L1D") != NULL);
    CHECK(strstr(points[3].near_cache, "32 KiB") != NULL);
    CHECK(!points[4].candidate_boundary);
    CHECK(!points[5].candidate_boundary);
    CHECK(points[6].candidate_boundary);
    CHECK_NEAR(points[6].change_pct, (40.0 - 68.0) / 68.0 * 100.0, 1e-9);
    CHECK(strstr(points[6].near_cache, "P-cluster L2") != NULL);
    CHECK(strstr(points[6].near_cache, "256 KiB") != NULL);

    /* A bandwidth increase is never a capacity-boundary candidate. */
    points[1].bandwidth.median = 150.0;
    CHECK_U64(memcat_sweep_analyze(points, 2, MEMCAT_SWEEP_BANDWIDTH, 15.0, 25.0, &cache), 0);
    CHECK(!points[1].candidate_boundary);

    /* Latency: a sufficient increase is flagged, a small change is not. */
    const double latencies[] = { 1.0, 1.1, 2.0, 2.1, 4.0 };
    memcat_sweep_point lat[5];
    memset(lat, 0, sizeof(lat));
    for (size_t i = 0; i < 5; i++) {
        lat[i].size_bytes = 4096ULL << i;
        lat[i].latency_ns.median = latencies[i];
    }
    candidates = memcat_sweep_analyze(lat, 5, MEMCAT_SWEEP_LATENCY, 15.0, 25.0, &cache);
    CHECK_U64(candidates, 2);
    CHECK(!lat[1].candidate_boundary);
    CHECK(lat[2].candidate_boundary);
    CHECK(!lat[3].candidate_boundary);
    CHECK(lat[4].candidate_boundary);
    CHECK_NEAR(lat[2].change_pct, (2.0 - 1.1) / 1.1 * 100.0, 1e-9);
    CHECK(lat[2].near_cache[0] != '\0');

    /* Without cache information analysis still works. */
    candidates = memcat_sweep_analyze(lat, 5, MEMCAT_SWEEP_LATENCY, 15.0, 25.0, NULL);
    CHECK_U64(candidates, 2);
    CHECK(lat[2].near_cache[0] == '\0');
}

static void test_bandwidth_sweep_run(void)
{
    memcat_env env;
    memcat_env_collect(&env);

    memcat_sweep_config cfg;
    memcat_sweep_config_init(&cfg);
    cfg.metric = MEMCAT_SWEEP_BANDWIDTH;
    cfg.bench_mode = MEMCAT_BENCH_READ;
    cfg.min_size = 64 * 1024;
    cfg.max_size = 512 * 1024;
    cfg.factor = 2.0;
    cfg.threads = 1;
    cfg.warmup = 1;
    cfg.repeats = 2;
    cfg.kernel = MEMCAT_KERNEL_SCALAR;

    memcat_sweep_result res;
    char err[256] = "";
    bool ok = memcat_sweep_run(&cfg, &env.cache, &res, err, sizeof(err));
    CHECK_MSG(ok, "bandwidth sweep failed: %s", err);
    if (ok) {
        CHECK_U64(res.point_count, 4);
        CHECK(strcmp(res.kernel_name, "scalar") == 0);
        CHECK_U64(res.min_sample_bytes, MEMCAT_SWEEP_MIN_SAMPLE_BYTES);
        const uint64_t expected_sizes[4] = { 65536, 131072, 262144, 524288 };
        const uint64_t expected_inner[4] = { 128, 64, 32, 16 };
        size_t flagged = 0;
        for (size_t i = 0; i < res.point_count; i++) {
            const memcat_sweep_point *p = &res.points[i];
            CHECK_U64(p->size_bytes, expected_sizes[i]);
            CHECK_U64(p->effective_bytes, expected_sizes[i]);
            CHECK_U64(p->inner_iterations, expected_inner[i]);
            CHECK_U64(p->sample_count, 2);
            CHECK(p->sample_values != NULL);
            CHECK_U64(p->bandwidth.count, 2);
            CHECK(p->bandwidth.median > 0.0);
            CHECK(p->bandwidth.min <= p->bandwidth.median + 1e-12);
            CHECK(p->bandwidth.median <= p->bandwidth.max + 1e-12);
            double recomputed[2];
            if (p->sample_values != NULL) {
                recomputed[0] = p->sample_values[0];
                recomputed[1] = p->sample_values[1];
                memcat_stats st = memcat_stats_compute(recomputed, 2);
                CHECK_NEAR(p->bandwidth.median, st.median, 1e-9);
                CHECK_NEAR(p->bandwidth.min, st.min, 1e-9);
                CHECK_NEAR(p->bandwidth.max, st.max, 1e-9);
            }
            if (p->candidate_boundary) {
                flagged++;
            }
            CHECK(p->bandwidth.median < 1e6);
        }
        CHECK_U64(res.candidate_count, flagged);
        memcat_sweep_result_free(&res);
        CHECK(res.points == NULL && res.point_count == 0);
    }

    /* Shared source buffer with multiple threads on a single-size sweep. */
    cfg.min_size = 64 * 1024;
    cfg.max_size = 64 * 1024;
    cfg.threads = 2;
    cfg.warmup = 0;
    cfg.repeats = 1;
    cfg.placement = MEMCAT_BUFFERS_SHARED;
    ok = memcat_sweep_run(&cfg, &env.cache, &res, err, sizeof(err));
    CHECK_MSG(ok, "shared bandwidth sweep failed: %s", err);
    if (ok) {
        CHECK_U64(res.point_count, 1);
        CHECK_U64(res.points[0].inner_iterations, 128);
        memcat_sweep_result_free(&res);
    }
}

static void test_latency_sweep_run(void)
{
    memcat_sweep_config cfg;
    memcat_sweep_config_init(&cfg);
    cfg.metric = MEMCAT_SWEEP_LATENCY;
    cfg.min_size = 4 * 1024;
    cfg.max_size = 16 * 1024;
    cfg.factor = 2.0;
    cfg.threads = 1;
    cfg.warmup = 1;
    cfg.repeats = 2;
    cfg.stride_bytes = 64;
    cfg.passes = 1;

    memcat_sweep_result res;
    char err[256] = "";
    bool ok = memcat_sweep_run(&cfg, NULL, &res, err, sizeof(err));
    CHECK_MSG(ok, "latency sweep failed: %s", err);
    if (!ok) {
        return;
    }
    CHECK_U64(res.point_count, 3);
    CHECK(strcmp(res.kernel_name, "pointer-chase") == 0);
    const uint64_t expected_passes[3] = { 4096, 2048, 1024 };
    const uint64_t expected_nodes[3] = { 64, 128, 256 };
    for (size_t i = 0; i < res.point_count; i++) {
        const memcat_sweep_point *p = &res.points[i];
        CHECK_U64(p->inner_iterations, expected_passes[i]);
        CHECK_U64(p->effective_bytes, cfg.min_size << i);
        CHECK_U64(p->latency_ns.count, 2);
        CHECK(p->latency_ns.median > 0.0);
        CHECK(p->inner_iterations * expected_nodes[i] == MEMCAT_SWEEP_MIN_SAMPLE_ACCESSES);
    }
    memcat_sweep_result_free(&res);
}

static void test_sweep_validation(void)
{
    char err[256] = "";
    memcat_sweep_config cfg;
    memcat_sweep_config_init(&cfg);
    cfg.min_size = 64 * 1024;
    cfg.max_size = 256 * 1024;
    cfg.kernel = MEMCAT_KERNEL_SCALAR;
    CHECK(memcat_sweep_validate(&cfg, err, sizeof(err)));

    memcat_sweep_config bad = cfg;
    bad.factor = 1.0;
    CHECK(!memcat_sweep_validate(&bad, err, sizeof(err)));
    bad = cfg;
    bad.min_size = 63;
    CHECK(!memcat_sweep_validate(&bad, err, sizeof(err)));
    bad = cfg;
    bad.max_size = 1024;
    CHECK(!memcat_sweep_validate(&bad, err, sizeof(err)));
    bad = cfg;
    bad.metric = MEMCAT_SWEEP_LATENCY;
    bad.threads = 2;
    bad.stride_bytes = 64;
    CHECK(!memcat_sweep_validate(&bad, err, sizeof(err)));
    bad.threads = 1;
    bad.stride_bytes = 4;
    CHECK(!memcat_sweep_validate(&bad, err, sizeof(err)));
    bad.stride_bytes = 64;
    bad.placement = MEMCAT_BUFFERS_SHARED;
    bad.min_size = 4096;
    CHECK(!memcat_sweep_validate(&bad, err, sizeof(err)));
    bad = cfg;
    bad.bench_mode = MEMCAT_BENCH_WRITE;
    bad.placement = MEMCAT_BUFFERS_SHARED;
    CHECK(!memcat_sweep_validate(&bad, err, sizeof(err)));
    bad = cfg;
    bad.bandwidth_drop_threshold_pct = 0.0;
    CHECK(!memcat_sweep_validate(&bad, err, sizeof(err)));
    bad = cfg;
    bad.repeats = 0;
    CHECK(!memcat_sweep_validate(&bad, err, sizeof(err)));
}

static void test_sampling_controls(void)
{
    memcat_sweep_config cfg;
    memcat_sweep_config_init(&cfg);
    CHECK_U64(cfg.min_sample_bytes, MEMCAT_SWEEP_MIN_SAMPLE_BYTES);
    CHECK_U64(cfg.min_sample_accesses, MEMCAT_SWEEP_MIN_SAMPLE_ACCESSES);
    CHECK_U64(cfg.warmup_time_ns, 50ULL * 1000ULL * 1000ULL);
    CHECK_U64(cfg.min_sample_duration_ns, 500ULL * 1000ULL);

    cfg.metric = MEMCAT_SWEEP_BANDWIDTH;
    cfg.bench_mode = MEMCAT_BENCH_READ;
    cfg.min_size = 64 * 1024;
    cfg.max_size = 64 * 1024;
    cfg.factor = 2.0;
    cfg.threads = 1;
    cfg.warmup = 0;
    cfg.repeats = 1;
    cfg.kernel = MEMCAT_KERNEL_SCALAR;
    cfg.warmup_time_ns = 0;
    cfg.min_sample_duration_ns = 0;
    cfg.min_sample_bytes = 128 * 1024;
    cfg.min_sample_accesses = 0;

    memcat_sweep_result res;
    char err[256] = "";
    bool ok = memcat_sweep_run(&cfg, NULL, &res, err, sizeof(err));
    CHECK_MSG(ok, "custom bandwidth sweep failed: %s", err);
    if (ok) {
        CHECK_U64(res.point_count, 1);
        CHECK_U64(res.points[0].inner_iterations, 2);
        CHECK_U64(res.min_sample_bytes, 128 * 1024);
        CHECK_U64(res.min_sample_duration_ns, 0);
        CHECK_U64(res.warmup_time_ns, 0);
        memcat_sweep_result_free(&res);
    }

    cfg.min_sample_bytes = 0;
    ok = memcat_sweep_run(&cfg, NULL, &res, err, sizeof(err));
    CHECK_MSG(ok, "zero min-sample-bytes sweep failed: %s", err);
    if (ok) {
        CHECK_U64(res.points[0].inner_iterations, 1);
        memcat_sweep_result_free(&res);
    }

    /* Latency sweep: configurable minimum accesses per sample. */
    memcat_sweep_config lcfg;
    memcat_sweep_config_init(&lcfg);
    lcfg.metric = MEMCAT_SWEEP_LATENCY;
    lcfg.min_size = 4 * 1024;
    lcfg.max_size = 4 * 1024;
    lcfg.factor = 2.0;
    lcfg.threads = 1;
    lcfg.warmup = 0;
    lcfg.repeats = 1;
    lcfg.stride_bytes = 64;
    lcfg.passes = 1;
    lcfg.warmup_time_ns = 0;
    lcfg.min_sample_duration_ns = 0;
    lcfg.min_sample_accesses = 10000;
    ok = memcat_sweep_run(&lcfg, NULL, &res, err, sizeof(err));
    CHECK_MSG(ok, "custom latency sweep failed: %s", err);
    if (ok) {
        /* nodes = 4096/64 = 64; ceil(10000/64) = 157 passes */
        CHECK_U64(res.points[0].inner_iterations, 157);
        CHECK_U64(res.min_sample_accesses, 10000);
        memcat_sweep_result_free(&res);
    }

    /* Invalid sampling limits are rejected. */
    lcfg.min_sample_duration_ns = 3601ULL * MEMCAT_NS_PER_SECOND;
    CHECK(!memcat_sweep_validate(&lcfg, err, sizeof(err)));
    lcfg.min_sample_duration_ns = 0;
    lcfg.min_sample_bytes = 1ULL << 41;
    CHECK(!memcat_sweep_validate(&lcfg, err, sizeof(err)));
    lcfg.min_sample_bytes = 0;

    /* The effective pass count at the smallest point must fit the latency
     * pass limit; validation reports it instead of failing mid-sweep. */
    lcfg.min_size = 64;
    lcfg.max_size = 128;
    lcfg.min_sample_accesses = 2000000000ULL; /* 1 node at 64 B -> 2e9 passes */
    CHECK(!memcat_sweep_validate(&lcfg, err, sizeof(err)));
    CHECK(strstr(err, "min-sample-accesses") != NULL);
    lcfg.min_sample_accesses = 1000000000ULL; /* exactly at the limit */
    CHECK_MSG(memcat_sweep_validate(&lcfg, err, sizeof(err)), "%s", err);

    /* Misaligned strides are rejected. */
    lcfg.min_size = 4096;
    lcfg.max_size = 8192;
    lcfg.min_sample_accesses = 0;
    lcfg.stride_bytes = 12;
    CHECK(!memcat_sweep_validate(&lcfg, err, sizeof(err)));
    CHECK(strstr(err, "multiple of") != NULL);
}

int main(void)
{
    RUN_TEST(test_build_sizes);
    RUN_TEST(test_analyze);
    RUN_TEST(test_bandwidth_sweep_run);
    RUN_TEST(test_latency_sweep_run);
    RUN_TEST(test_sweep_validation);
    RUN_TEST(test_sampling_controls);
    return TEST_SUMMARY();
}
