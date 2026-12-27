#include "test_helpers.h"

#include "memcat/platform.h"
#include "memcat/scale.h"

static void test_scale_run(void)
{
    const unsigned counts[] = { 1, 2, 4 };
    memcat_scale_config cfg;
    memcat_scale_config_init(&cfg);
    cfg.mode = MEMCAT_BENCH_READ;
    cfg.size_bytes = 128 * 1024;
    cfg.warmup = 1;
    cfg.repeats = 2;
    cfg.kernel = MEMCAT_KERNEL_SCALAR;
    cfg.thread_counts = counts;
    cfg.thread_count_count = 3;

    memcat_scale_result res;
    char err[256] = "";
    bool ok = memcat_scale_run(&cfg, &res, err, sizeof(err));
    CHECK_MSG(ok, "scale run failed: %s", err);
    if (!ok) {
        return;
    }
    CHECK_U64(res.run_count, 3);
    CHECK(res.has_baseline);
    CHECK_U64(res.baseline_threads, 1);
    CHECK(strcmp(res.kernel_name, "scalar") == 0);
    CHECK_U64(res.mode, MEMCAT_BENCH_READ);
    CHECK_U64(res.size_bytes, cfg.size_bytes);
    for (size_t i = 0; i < 3; i++) {
        const memcat_scale_entry *run = &res.runs[i];
        CHECK_U64(run->threads, counts[i]);
        CHECK_U64(run->bench.threads, counts[i]);
        CHECK_U64(run->allocated_bytes_total, cfg.size_bytes * counts[i]);
        CHECK_U64(run->bench.allocated_bytes_total, cfg.size_bytes * counts[i]);
        CHECK(run->bench.aggregate_gbps.median > 0.0);
        CHECK(run->has_baseline);
        CHECK(run->speedup > 0.0);
        CHECK_NEAR(run->efficiency_pct, run->speedup / (double)counts[i] * 100.0, 1e-9);
        CHECK(run->per_thread_min_gbps <= run->per_thread_median_gbps + 1e-12);
        CHECK(run->per_thread_median_gbps <= run->per_thread_max_gbps + 1e-12);
        CHECK(run->per_thread_min_gbps > 0.0);
    }
    CHECK_NEAR(res.runs[0].speedup, 1.0, 1e-12);
    CHECK_NEAR(res.runs[0].efficiency_pct, 100.0, 1e-9);
    double manual_speedup = res.runs[2].bench.aggregate_gbps.median /
                            res.runs[0].bench.aggregate_gbps.median;
    CHECK_NEAR(res.runs[2].speedup, manual_speedup, 1e-9);
    memcat_scale_result_free(&res);
    CHECK(res.runs == NULL && res.run_count == 0);
}

static void test_scale_without_baseline(void)
{
    const unsigned counts[] = { 2, 4 };
    memcat_scale_config cfg;
    memcat_scale_config_init(&cfg);
    cfg.mode = MEMCAT_BENCH_COPY;
    cfg.size_bytes = 64 * 1024;
    cfg.warmup = 0;
    cfg.repeats = 1;
    cfg.kernel = MEMCAT_KERNEL_SCALAR;
    cfg.thread_counts = counts;
    cfg.thread_count_count = 2;

    memcat_scale_result res;
    char err[256] = "";
    bool ok = memcat_scale_run(&cfg, &res, err, sizeof(err));
    CHECK_MSG(ok, "scale copy run failed: %s", err);
    if (!ok) {
        return;
    }
    CHECK(!res.has_baseline);
    CHECK_U64(res.run_count, 2);
    for (size_t i = 0; i < 2; i++) {
        CHECK_U64(res.runs[i].threads, counts[i]);
        CHECK_U64(res.runs[i].allocated_bytes_total, cfg.size_bytes * counts[i] * 2);
        CHECK(!res.runs[i].has_baseline);
        CHECK(res.runs[i].speedup == 0.0);
        CHECK(res.runs[i].efficiency_pct == 0.0);
        CHECK(res.runs[i].bench.aggregate_gbps.median > 0.0);
    }
    memcat_scale_result_free(&res);
}

static void test_scale_duration(void)
{
    const unsigned counts[] = { 1, 2 };
    memcat_scale_config cfg;
    memcat_scale_config_init(&cfg);
    cfg.mode = MEMCAT_BENCH_READ;
    cfg.run_mode = MEMCAT_RUN_FIXED_DURATION;
    cfg.size_bytes = 64 * 1024;
    cfg.warmup = 0;
    cfg.repeats = 1;
    cfg.duration_seconds = 0.015;
    cfg.kernel = MEMCAT_KERNEL_SCALAR;
    cfg.thread_counts = counts;
    cfg.thread_count_count = 2;

    memcat_scale_result res;
    char err[256] = "";
    bool ok = memcat_scale_run(&cfg, &res, err, sizeof(err));
    CHECK_MSG(ok, "scale duration run failed: %s", err);
    if (!ok) {
        return;
    }
    CHECK_U64(res.run_mode, MEMCAT_RUN_FIXED_DURATION);
    CHECK_U64(res.run_count, 2);
    for (size_t i = 0; i < 2; i++) {
        CHECK_U64(res.runs[i].bench.run_mode, MEMCAT_RUN_FIXED_DURATION);
        CHECK(res.runs[i].bench.duration_ns == 15000000ULL);
        CHECK(res.runs[i].bench.samples[0].workers[0].elapsed_ns >= 15000000ULL);
        CHECK(res.runs[i].speedup > 0.0);
    }
    memcat_scale_result_free(&res);
}

static void test_scale_validation(void)
{
    const unsigned good[] = { 1, 2, 4 };
    const unsigned decreasing[] = { 2, 1 };
    const unsigned duplicate[] = { 2, 2 };
    const unsigned zero[] = { 0, 1 };
    char err[256] = "";
    memcat_scale_config cfg;
    memcat_scale_config_init(&cfg);
    cfg.thread_counts = good;
    cfg.thread_count_count = 3;
    CHECK(memcat_scale_validate(&cfg, err, sizeof(err)));

    memcat_scale_config bad = cfg;
    bad.thread_counts = NULL;
    bad.thread_count_count = 0;
    CHECK(!memcat_scale_validate(&bad, err, sizeof(err)));
    bad = cfg;
    bad.thread_counts = decreasing;
    bad.thread_count_count = 2;
    CHECK(!memcat_scale_validate(&bad, err, sizeof(err)));
    bad.thread_counts = duplicate;
    CHECK(!memcat_scale_validate(&bad, err, sizeof(err)));
    bad.thread_counts = zero;
    CHECK(!memcat_scale_validate(&bad, err, sizeof(err)));
    bad = cfg;
    bad.placement = MEMCAT_BUFFERS_SHARED;
    bad.mode = MEMCAT_BENCH_WRITE;
    CHECK(!memcat_scale_validate(&bad, err, sizeof(err)));
    bad = cfg;
    bad.size_bytes = 32;
    CHECK(!memcat_scale_validate(&bad, err, sizeof(err)));
    bad = cfg;
    bad.repeats = 0;
    CHECK(!memcat_scale_validate(&bad, err, sizeof(err)));
    bad = cfg;
    bad.kernel = MEMCAT_KERNEL_ASM;
    CHECK(memcat_scale_validate(&bad, err, sizeof(err)) == (MEMCAT_HAVE_ASM != 0));
}

static void test_scale_warmup_time(void)
{
    const unsigned counts[] = { 1, 2 };
    memcat_scale_config cfg;
    memcat_scale_config_init(&cfg);
    cfg.mode = MEMCAT_BENCH_READ;
    cfg.size_bytes = 64 * 1024;
    cfg.warmup = 0;
    cfg.warmup_time_ns = 10ULL * 1000ULL * 1000ULL;
    cfg.repeats = 1;
    cfg.kernel = MEMCAT_KERNEL_SCALAR;
    cfg.thread_counts = counts;
    cfg.thread_count_count = 2;

    memcat_scale_result res;
    char err[256] = "";
    const uint64_t t0 = memcat_now_ns();
    bool ok = memcat_scale_run(&cfg, &res, err, sizeof(err));
    const uint64_t t1 = memcat_now_ns();
    CHECK_MSG(ok, "scale warmup-time run failed: %s", err);
    if (!ok) {
        return;
    }
    CHECK(t1 - t0 >= cfg.warmup_time_ns);
    CHECK_U64(res.warmup_time_ns, cfg.warmup_time_ns);
    for (size_t i = 0; i < 2; i++) {
        CHECK_U64(res.runs[i].bench.warmup_time_ns, cfg.warmup_time_ns);
        CHECK_U64(res.runs[i].bench.per_thread[0].gbps.count, 1);
    }
    memcat_scale_result_free(&res);
}

int main(void)
{
    RUN_TEST(test_scale_run);
    RUN_TEST(test_scale_without_baseline);
    RUN_TEST(test_scale_duration);
    RUN_TEST(test_scale_validation);
    RUN_TEST(test_scale_warmup_time);
    return TEST_SUMMARY();
}
