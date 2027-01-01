#include "test_helpers.h"

#include "memcat/latency.h"
#include "memcat/memory.h"
#include "memcat/platform.h"
#include "memcat/util.h"

#if defined(__linux__)
#include <sched.h>
#endif

static void test_chain_build_and_validate(void)
{
    struct {
        uint64_t size;
        uint64_t stride;
        uint64_t expected_nodes;
    } cases[] = {
        { 64, 64, 1 },       { 128, 64, 2 },        { 64 * 3, 64, 3 },
        { 64 * 100 + 13, 64, 100 }, { 128 * 4096, 128, 4096 },
        { 104 * 1000 + 99, 104, 1000 }, { 4096, 4096, 1 },
    };
    for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        size_t buffer_bytes = (size_t)cases[c].size;
        void *buffer = NULL;
        int rc = memcat_aligned_alloc(64, buffer_bytes, &buffer);
        CHECK(rc == 0 && buffer != NULL);
        if (buffer == NULL) {
            continue;
        }
        uint64_t nodes = 0;
        uint64_t start = 0;
        char err[256] = "";
        bool ok = memcat_latency_build_chain(buffer, buffer_bytes, cases[c].size,
                                             cases[c].stride, 0x1234ULL, &nodes, &start, err,
                                             sizeof(err));
        CHECK_MSG(ok, "build_chain failed: %s", err);
        if (ok) {
            CHECK_U64(nodes, cases[c].expected_nodes);
            CHECK(start >= (uint64_t)(uintptr_t)buffer);
            CHECK(start < (uint64_t)(uintptr_t)buffer + nodes * cases[c].stride);
            CHECK(((start - (uint64_t)(uintptr_t)buffer) % cases[c].stride) == 0);
            CHECK(memcat_latency_validate_chain(buffer, nodes, cases[c].stride, start, err,
                                                sizeof(err)));
        }
        memcat_aligned_free(buffer);
    }
}

static bool same_permutation_offsets(const uint8_t *a, const uint8_t *b, uint64_t size,
                                     uint64_t stride, uint64_t start_a, uint64_t start_b)
{
    if (start_a - (uint64_t)(uintptr_t)a != start_b - (uint64_t)(uintptr_t)b) {
        return false;
    }
    for (uint64_t off = 0; off < size; off += stride) {
        uint64_t na = 0, nb = 0;
        memcpy(&na, a + off, sizeof(na));
        memcpy(&nb, b + off, sizeof(nb));
        if (na - (uint64_t)(uintptr_t)a != nb - (uint64_t)(uintptr_t)b) {
            return false;
        }
    }
    return true;
}

static void test_chain_determinism_and_corruption(void)
{
    const uint64_t size = 64 * 1024;
    const uint64_t stride = 64;
    uint8_t *a = NULL;
    uint8_t *b = NULL;
    CHECK(memcat_aligned_alloc(64, (size_t)size, (void **)&a) == 0);
    CHECK(memcat_aligned_alloc(64, (size_t)size, (void **)&b) == 0);
    if (a == NULL || b == NULL) {
        memcat_aligned_free(a);
        memcat_aligned_free(b);
        return;
    }
    uint64_t nodes_a = 0, start_a = 0, nodes_b = 0, start_b = 0;
    char err[256] = "";
    CHECK(memcat_latency_build_chain(a, (size_t)size, size, stride, 42, &nodes_a, &start_a, err,
                                     sizeof(err)));
    CHECK(memcat_latency_build_chain(b, (size_t)size, size, stride, 42, &nodes_b, &start_b, err,
                                     sizeof(err)));
    CHECK_U64(nodes_a, nodes_b);
    /* Absolute pointers depend on the buffer address; the permutation offsets must match. */
    CHECK(same_permutation_offsets(a, b, size, stride, start_a, start_b));

    CHECK(memcat_latency_build_chain(b, (size_t)size, size, stride, 43, &nodes_b, &start_b, err,
                                     sizeof(err)));
    CHECK(!same_permutation_offsets(a, b, size, stride, start_a, start_b));

    /* A valid chain passes validation. */
    CHECK(memcat_latency_validate_chain(a, nodes_a, stride, start_a, err, sizeof(err)));

    /* Overwriting the start node's next pointer with a self-loop must be detected. */
    uint64_t self = start_a;
    memcpy((void *)(uintptr_t)start_a, &self, sizeof(self));
    CHECK(!memcat_latency_validate_chain(a, nodes_a, stride, start_a, err, sizeof(err)));

    /* A next pointer outside the buffer must be detected. */
    uint64_t outside = (uint64_t)(uintptr_t)a + size + 64;
    memcpy((void *)(uintptr_t)start_a, &outside, sizeof(outside));
    CHECK(!memcat_latency_validate_chain(a, nodes_a, stride, start_a, err, sizeof(err)));

    memcat_aligned_free(a);
    memcat_aligned_free(b);
}

static void test_chase_semantics(void)
{
    const uint64_t stride = 64;
    const uint64_t nodes_expected = 37;
    const uint64_t size = nodes_expected * stride;
    void *buffer = NULL;
    CHECK(memcat_aligned_alloc(64, (size_t)size, &buffer) == 0 && buffer != NULL);
    if (buffer == NULL) {
        return;
    }
    uint64_t nodes = 0, start = 0;
    char err[256] = "";
    CHECK(memcat_latency_build_chain(buffer, (size_t)size, size, stride, 7, &nodes, &start, err,
                                     sizeof(err)));
    CHECK_U64(nodes, nodes_expected);

    const uint64_t steps[] = { 0, 1, 2, 7, 8, 9, 15, 16, 17, 36, 37, 38, 100, 1000 };
    for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
        uint64_t expected = start;
        for (uint64_t k = 0; k < steps[i]; k++) {
            uint64_t next = 0;
            memcpy(&next, (const void *)(uintptr_t)expected, sizeof(next));
            expected = next;
        }
        uint64_t got = memcat_latency_chase(start, steps[i]);
        CHECK_MSG(got == expected, "chase(%" PRIu64 ") = 0x%" PRIx64 ", expected 0x%" PRIx64,
                  steps[i], got, expected);
    }
    CHECK(memcat_latency_validate_chain(buffer, nodes, stride, start, err, sizeof(err)));
    memcat_aligned_free(buffer);
}

static void test_fixed_size_run(void)
{
    memcat_latency_config cfg;
    memcat_latency_config_init(&cfg);
    cfg.size_bytes = 64 * 1024;
    cfg.stride_bytes = 64;
    cfg.passes = 2;
    cfg.warmup = 1;
    cfg.repeats = 3;

    memcat_latency_result res;
    char err[256] = "";
    bool ok = memcat_latency_run(&cfg, &res, err, sizeof(err));
    CHECK_MSG(ok, "latency run failed: %s", err);
    if (!ok) {
        return;
    }
    CHECK_U64(res.nodes, 1024);
    CHECK_U64(res.effective_bytes, 64 * 1024);
    CHECK_U64(res.accesses_per_sample, 2048);
    CHECK_U64(res.warmup_passes, 2);
    CHECK_U64(res.latency_ns.count, 3);
    CHECK(res.latency_ns.median > 0.0);
    CHECK(res.latency_ns.min > 0.0);
    CHECK(res.latency_ns.min <= res.latency_ns.median + 1e-12);
    CHECK(res.latency_ns.median <= res.latency_ns.max + 1e-12);
    CHECK(res.latency_ns.stddev >= 0.0);
    CHECK_NEAR(res.median_accesses_per_second, 1e9 / res.latency_ns.median, 1.0);

    double values[3];
    for (unsigned s = 0; s < 3; s++) {
        const memcat_latency_sample *sm = &res.samples[s];
        CHECK_U64(sm->accesses, 2048);
        CHECK(sm->elapsed_ns > 0);
        CHECK_NEAR(sm->latency_ns, (double)sm->elapsed_ns / 2048.0, 1e-12);
        values[s] = sm->latency_ns;
    }
    memcat_stats expected = memcat_stats_compute(values, 3);
    CHECK_NEAR(res.latency_ns.median, expected.median, 1e-12);
    CHECK_NEAR(res.latency_ns.min, expected.min, 1e-12);
    CHECK_NEAR(res.latency_ns.max, expected.max, 1e-12);
    CHECK_NEAR(res.latency_ns.stddev, expected.stddev, 1e-12);
    memcat_latency_result_free(&res);
    CHECK(res.samples == NULL);

    /* Non-multiple working set: effective size is rounded down to whole nodes. */
    cfg.size_bytes = 64 * 100 + 37;
    cfg.passes = 1;
    cfg.repeats = 1;
    cfg.warmup = 0;
    ok = memcat_latency_run(&cfg, &res, err, sizeof(err));
    CHECK_MSG(ok, "non-multiple latency run failed: %s", err);
    if (ok) {
        CHECK_U64(res.size_bytes, 64 * 100 + 37);
        CHECK_U64(res.nodes, 100);
        CHECK_U64(res.effective_bytes, 64 * 100);
        CHECK_U64(res.accesses_per_sample, 100);
        memcat_latency_result_free(&res);
    }
}

static void test_duration_run(void)
{
    memcat_latency_config cfg;
    memcat_latency_config_init(&cfg);
    cfg.size_bytes = 16 * 1024;
    cfg.stride_bytes = 64;
    cfg.run_mode = MEMCAT_RUN_FIXED_DURATION;
    cfg.duration_seconds = 0.02;
    cfg.warmup = 1;
    cfg.repeats = 2;

    memcat_latency_result res;
    char err[256] = "";
    bool ok = memcat_latency_run(&cfg, &res, err, sizeof(err));
    CHECK_MSG(ok, "duration latency run failed: %s", err);
    if (!ok) {
        return;
    }
    CHECK_U64(res.run_mode, MEMCAT_RUN_FIXED_DURATION);
    CHECK(res.duration_ns == 20000000ULL);
    CHECK_U64(res.warmup_passes, 1);
    for (unsigned s = 0; s < res.repeats; s++) {
        CHECK(res.samples[s].accesses > 0);
        CHECK(res.samples[s].elapsed_ns >= res.duration_ns);
        CHECK(res.samples[s].latency_ns > 0.0);
        CHECK_NEAR(res.samples[s].latency_ns,
                   (double)res.samples[s].elapsed_ns / (double)res.samples[s].accesses, 1e-12);
    }
    CHECK(res.latency_ns.median > 0.0);
    memcat_latency_result_free(&res);
}

static void test_validation_and_defaults(void)
{
    char err[256] = "";
    memcat_latency_config cfg;
    memcat_latency_config_init(&cfg);
    cfg.size_bytes = 1024 * 1024;
    cfg.stride_bytes = 64;
    CHECK(memcat_latency_validate(&cfg, err, sizeof(err)));

    memcat_latency_config bad = cfg;
    bad.stride_bytes = 4;
    CHECK(!memcat_latency_validate(&bad, err, sizeof(err)));
    /* Strides that would put chain pointers at misaligned addresses. */
    const uint64_t misaligned[] = { 12, 65, 100, 4097 };
    for (size_t i = 0; i < sizeof(misaligned) / sizeof(misaligned[0]); i++) {
        bad = cfg;
        bad.stride_bytes = misaligned[i];
        CHECK_MSG(!memcat_latency_validate(&bad, err, sizeof(err)),
                  "stride %" PRIu64 " should be rejected", misaligned[i]);
        CHECK(strstr(err, "multiple of") != NULL);
        uint8_t chain[8192];
        uint64_t nodes = 0;
        uint64_t start = 0;
        CHECK(!memcat_latency_build_chain(chain, sizeof(chain), sizeof(chain), misaligned[i],
                                          1, &nodes, &start, err, sizeof(err)));
    }
    bad = cfg;
    bad.size_bytes = 63;
    CHECK(!memcat_latency_validate(&bad, err, sizeof(err)));
    bad = cfg;
    bad.passes = 0;
    CHECK(!memcat_latency_validate(&bad, err, sizeof(err)));
    bad = cfg;
    bad.repeats = 0;
    CHECK(!memcat_latency_validate(&bad, err, sizeof(err)));
    bad = cfg;
    bad.warmup = MEMCAT_MAX_WARMUP + 1;
    CHECK(!memcat_latency_validate(&bad, err, sizeof(err)));
    bad = cfg;
    bad.run_mode = MEMCAT_RUN_FIXED_DURATION;
    bad.duration_seconds = 0.0;
    CHECK(!memcat_latency_validate(&bad, err, sizeof(err)));
    bad = cfg;
    bad.size_bytes = 1ULL << 40;
    bad.stride_bytes = 8;
    bad.passes = 1000000000ULL;
    CHECK(!memcat_latency_validate(&bad, err, sizeof(err)));

    CHECK_U64(memcat_latency_default_stride(128), 128);
    CHECK_U64(memcat_latency_default_stride(64), 64);
    CHECK_U64(memcat_latency_default_stride(0), 64);
    CHECK_U64(memcat_latency_default_stride(8), 8);
}

static void test_timing_refinement(void)
{
    memcat_latency_config cfg;
    memcat_latency_config_init(&cfg);
    cfg.size_bytes = 8 * 1024;
    cfg.stride_bytes = 64;
    cfg.passes = 1;
    cfg.warmup = 0;
    cfg.repeats = 2;
    cfg.warmup_time_ns = 10ULL * 1000ULL * 1000ULL;
    cfg.min_sample_duration_ns = 2ULL * 1000ULL * 1000ULL;

    const uint64_t wall_start = memcat_now_ns();
    memcat_latency_result res;
    char err[256] = "";
    bool ok = memcat_latency_run(&cfg, &res, err, sizeof(err));
    const uint64_t wall_end = memcat_now_ns();
    CHECK_MSG(ok, "latency refinement run failed: %s", err);
    if (!ok) {
        return;
    }
    CHECK(wall_end - wall_start >= cfg.warmup_time_ns);
    CHECK_U64(res.warmup_time_ns, cfg.warmup_time_ns);
    CHECK_U64(res.min_sample_duration_ns, cfg.min_sample_duration_ns);
    CHECK(res.warmup_passes >= 1);
    for (unsigned s = 0; s < res.repeats; s++) {
        CHECK(res.samples[s].elapsed_ns >= cfg.min_sample_duration_ns);
        CHECK(res.samples[s].accesses >= res.accesses_per_sample);
        CHECK_NEAR(res.samples[s].latency_ns,
                   (double)res.samples[s].elapsed_ns / (double)res.samples[s].accesses, 1e-12);
    }
    memcat_latency_result_free(&res);
}

static void test_scheduling(void)
{
    memcat_latency_config cfg;
    memcat_latency_result res;
    char err[256] = "";
    (void)res;
#if defined(__APPLE__)
    memcat_latency_config_init(&cfg);
    cfg.size_bytes = 4 * 1024;
    cfg.stride_bytes = 64;
    cfg.passes = 1;
    cfg.warmup = 0;
    cfg.repeats = 1;
    cfg.qos = MEMCAT_QOS_UTILITY;
    bool ok = memcat_latency_run(&cfg, &res, err, sizeof(err));
    CHECK_MSG(ok, "latency QoS run failed: %s", err);
    if (ok) {
        CHECK(res.qos_applied);
        CHECK(res.qos == MEMCAT_QOS_UTILITY);
        CHECK(res.cpu_actual == -1);
        memcat_latency_result_free(&res);
    }

    int cpus[1] = { 0 };
    cfg = (memcat_latency_config){ 0 };
    memcat_latency_config_init(&cfg);
    cfg.size_bytes = 4 * 1024;
    cfg.stride_bytes = 64;
    cfg.passes = 1;
    cfg.warmup = 0;
    cfg.repeats = 1;
    cfg.affinity_cpus = cpus;
    cfg.affinity_cpu_count = 1;
    err[0] = '\0';
    CHECK(!memcat_latency_validate(&cfg, err, sizeof(err)));
    CHECK(strstr(err, "affinity") != NULL);
#else
    memcat_latency_config_init(&cfg);
    cfg.size_bytes = 4 * 1024;
    cfg.stride_bytes = 64;
    cfg.passes = 1;
    cfg.warmup = 0;
    cfg.repeats = 1;
    cfg.qos = MEMCAT_QOS_UTILITY;
    err[0] = '\0';
    CHECK(!memcat_latency_validate(&cfg, err, sizeof(err)));
    CHECK(err[0] != '\0');
#endif

#if defined(__linux__)
    memcat_latency_config_init(&cfg);
    cfg.size_bytes = 4 * 1024;
    cfg.stride_bytes = 64;
    cfg.passes = 1;
    cfg.warmup = 0;
    cfg.repeats = 1;
    cpu_set_t original;
    CPU_ZERO(&original);
    if (sched_getaffinity(0, sizeof(original), &original) == 0) {
        int chosen = -1;
        for (int cpu = 0; cpu < CPU_SETSIZE; cpu++) {
            if (CPU_ISSET((unsigned)cpu, &original)) {
                chosen = cpu;
                break;
            }
        }
        if (chosen >= 0) {
            int cpus[1] = { chosen };
            cfg.affinity_cpus = cpus;
            cfg.affinity_cpu_count = 1;
            bool ok = memcat_latency_run(&cfg, &res, err, sizeof(err));
            CHECK_MSG(ok, "latency affinity run failed: %s", err);
            if (ok) {
                CHECK(res.affinity_requested);
                CHECK(res.affinity_applied);
                CHECK_U64((uint64_t)res.cpu_actual, (uint64_t)chosen);
                memcat_latency_result_free(&res);
            }
        }
    }
#endif
}

int main(void)
{
    RUN_TEST(test_chain_build_and_validate);
    RUN_TEST(test_chain_determinism_and_corruption);
    RUN_TEST(test_chase_semantics);
    RUN_TEST(test_fixed_size_run);
    RUN_TEST(test_duration_run);
    RUN_TEST(test_validation_and_defaults);
    RUN_TEST(test_timing_refinement);
    RUN_TEST(test_scheduling);
    return TEST_SUMMARY();
}
