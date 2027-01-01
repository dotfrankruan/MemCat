#include "test_helpers.h"

#include "memcat/memcat.h"
#include "memcat/stats.h"
#include "memcat/util.h"

#include <limits.h>

static void test_parse_size_valid(void)
{
    struct {
        const char *text;
        uint64_t expected;
    } cases[] = {
        { "0", 0 },           { "1", 1 },           { "64", 64 },
        { "64B", 64 },        { "64b", 64 },        { "4K", 4096 },
        { "4k", 4096 },       { "4KiB", 4096 },     { "4kib", 4096 },
        { "4KB", 4000 },      { "4kb", 4000 },      { "1M", 1048576 },
        { "1MiB", 1048576 },  { "1MB", 1000000 },   { "256M", 268435456 },
        { "512M", 536870912 }, { "1G", 1073741824 }, { "1GiB", 1073741824 },
        { "1GB", 1000000000 }, { "1.5K", 1536 },    { "0.5M", 524288 },
        { " 4K ", 4096 },     { "2T", 2199023255552ULL },
        { "1TB", 1000000000000ULL },
        /* Exact integer parsing up to 2^64 - 1 (no floating-point rounding). */
        { "18446744073709551615", UINT64_MAX },
        { "9223372036854775809", 9223372036854775809ULL },
        { "9007199254740993", 9007199254740993ULL }, /* 2^53 + 1 */
        { "16777215T", 16777215ULL << 40 },
        { "0.1KB", 100 },     { "0.001MB", 1000 },  { "0.1TB", 100000000000ULL },
        { "1.000K", 1024 },   { "2.50M", 2621440 }, { "0.0009765625K", 1 },
        { "4.", 4 },          { ".5K", 512 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        uint64_t value = 12345;
        char err[256] = "";
        bool ok = memcat_parse_size(cases[i].text, &value, err, sizeof(err));
        CHECK_MSG(ok, "parse_size('%s') failed: %s", cases[i].text, err);
        if (ok) {
            CHECK_U64(value, cases[i].expected);
        }
    }
}

static void test_parse_size_invalid(void)
{
    const char *cases[] = {
        "", "   ", "-1", "+1", "K", "12X", "4 K", "4K extra", "1.2.3M",
        "4KBB", "1.5B", "1.2K", "4Ki", "4MiBB", "0x400", "4,000",
        "18446744073709551616", "16777216T", "18446744073709551615K", "0.1", ".",
        "0.00000000000000000001K", "1.0000000000000000000001K",
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        uint64_t value = 12345;
        char err[256] = "";
        bool ok = memcat_parse_size(cases[i], &value, err, sizeof(err));
        CHECK_MSG(!ok, "parse_size('%s') unexpectedly succeeded with %" PRIu64,
                  cases[i], value);
        CHECK(err[0] != '\0');
    }

    char huge[80];
    memset(huge, '9', sizeof(huge) - 1);
    huge[sizeof(huge) - 1] = '\0';
    uint64_t value = 0;
    char err[256] = "";
    CHECK(!memcat_parse_size(huge, &value, err, sizeof(err)));

    char overflow_suffix[96];
    snprintf(overflow_suffix, sizeof(overflow_suffix), "16777216T");
    CHECK(!memcat_parse_size(overflow_suffix, &value, err, sizeof(err)));
}

static void test_checksum_mix(void)
{
    /* Folding the same value twice must not cancel (plain XOR would). */
    const uint64_t v = 0x0123456789ABCDEFULL;
    CHECK(memcat_checksum_mix(memcat_checksum_mix(0, v), v) != 0);
    CHECK_U64(memcat_checksum_mix(0, v), v);
    /* Order-dependent and rotation (not shift): the top bit wraps around. */
    CHECK(memcat_checksum_mix(memcat_checksum_mix(0, 1), 2) !=
          memcat_checksum_mix(memcat_checksum_mix(0, 2), 1));
    CHECK_U64(memcat_checksum_mix(1ULL << 63, 0), 1);
}

static void test_parse_u64_and_double(void)
{
    uint64_t u = 0;
    char err[128] = "";
    CHECK(memcat_parse_u64("0", &u, err, sizeof(err)) && u == 0);
    CHECK(memcat_parse_u64("1234567890123", &u, err, sizeof(err)) && u == 1234567890123ULL);
    CHECK(memcat_parse_u64(" 42 ", &u, err, sizeof(err)) && u == 42);
    CHECK(!memcat_parse_u64("", &u, err, sizeof(err)));
    CHECK(!memcat_parse_u64("-5", &u, err, sizeof(err)));
    CHECK(!memcat_parse_u64("12x", &u, err, sizeof(err)));
    CHECK(!memcat_parse_u64("18446744073709551616", &u, err, sizeof(err)));
    CHECK(memcat_parse_u64("18446744073709551615", &u, err, sizeof(err)) && u == UINT64_MAX);

    unsigned v = 0;
    CHECK(memcat_parse_uint_range("4", 1, 1024, &v, err, sizeof(err)) && v == 4);
    CHECK(!memcat_parse_uint_range("0", 1, 1024, &v, err, sizeof(err)));
    CHECK(!memcat_parse_uint_range("1025", 1, 1024, &v, err, sizeof(err)));

    double d = 0.0;
    CHECK(memcat_parse_double("0.25", &d, err, sizeof(err)));
    CHECK_NEAR(d, 0.25, 1e-15);
    CHECK(memcat_parse_double("2", &d, err, sizeof(err)));
    CHECK_NEAR(d, 2.0, 1e-15);
    CHECK(!memcat_parse_double("-1", &d, err, sizeof(err)));
    CHECK(!memcat_parse_double("abc", &d, err, sizeof(err)));
    CHECK(!memcat_parse_double("1.5x", &d, err, sizeof(err)));
    CHECK(!memcat_parse_double("", &d, err, sizeof(err)));
}

static void test_thread_lists(void)
{
    unsigned *items = NULL;
    size_t count = 0;
    char err[128] = "";
    CHECK(memcat_parse_thread_list("1,2,4,6,8,10", &items, &count, 1024, err, sizeof(err)));
    CHECK_U64(count, 6);
    if (count == 6) {
        CHECK_U64(items[0], 1);
        CHECK_U64(items[1], 2);
        CHECK_U64(items[2], 4);
        CHECK_U64(items[3], 6);
        CHECK_U64(items[4], 8);
        CHECK_U64(items[5], 10);
    }
    free(items);
    items = NULL;
    count = 0;

    CHECK(memcat_parse_thread_list(" 3 , 7 ", &items, &count, 16, err, sizeof(err)));
    CHECK_U64(count, 2);
    if (count == 2) {
        CHECK_U64(items[0], 3);
        CHECK_U64(items[1], 7);
    }
    free(items);
    items = NULL;
    count = 0;

    CHECK(!memcat_parse_thread_list("", &items, &count, 16, err, sizeof(err)));
    CHECK(!memcat_parse_thread_list("0", &items, &count, 16, err, sizeof(err)));
    CHECK(!memcat_parse_thread_list("2,", &items, &count, 16, err, sizeof(err)));
    CHECK(!memcat_parse_thread_list(",2", &items, &count, 16, err, sizeof(err)));
    CHECK(!memcat_parse_thread_list("2,,4", &items, &count, 16, err, sizeof(err)));
    CHECK(!memcat_parse_thread_list("2,abc", &items, &count, 16, err, sizeof(err)));
    CHECK(!memcat_parse_thread_list("2,999", &items, &count, 16, err, sizeof(err)));
    CHECK(items == NULL && count == 0);
}

static void test_affinity_lists(void)
{
    int *items = NULL;
    size_t count = 0;
    char err[128] = "";
    CHECK(memcat_parse_affinity_list("0-3,6", &items, &count, 64, err, sizeof(err)));
    CHECK_U64(count, 5);
    if (count == 5) {
        int expected[5] = { 0, 1, 2, 3, 6 };
        for (int i = 0; i < 5; i++) {
            CHECK(items[i] == expected[i]);
        }
    }
    free(items);
    items = NULL;
    count = 0;

    CHECK(memcat_parse_affinity_list("4,2-3,2,4-4", &items, &count, 64, err, sizeof(err)));
    CHECK_U64(count, 3);
    if (count == 3) {
        CHECK(items[0] == 4);
        CHECK(items[1] == 2);
        CHECK(items[2] == 3);
    }
    free(items);
    items = NULL;
    count = 0;

    CHECK(!memcat_parse_affinity_list("", &items, &count, 64, err, sizeof(err)));
    CHECK(!memcat_parse_affinity_list("3-1", &items, &count, 64, err, sizeof(err)));
    CHECK(!memcat_parse_affinity_list("1-2-3", &items, &count, 64, err, sizeof(err)));
    CHECK(!memcat_parse_affinity_list("1,,2", &items, &count, 64, err, sizeof(err)));
    CHECK(!memcat_parse_affinity_list("64", &items, &count, 64, err, sizeof(err)));
    CHECK(!memcat_parse_affinity_list("-1", &items, &count, 64, err, sizeof(err)));
    CHECK(items == NULL && count == 0);
}

static void test_formatting(void)
{
    char buf[64];
    memcat_format_bytes(0, buf, sizeof(buf));
    CHECK(strcmp(buf, "0 B") == 0);
    memcat_format_bytes(4096, buf, sizeof(buf));
    CHECK(strcmp(buf, "4 KiB") == 0);
    memcat_format_bytes(1536, buf, sizeof(buf));
    CHECK(strcmp(buf, "1.5 KiB") == 0);
    memcat_format_bytes(268435456, buf, sizeof(buf));
    CHECK(strcmp(buf, "256 MiB") == 0);
    memcat_format_bytes(1073741824, buf, sizeof(buf));
    CHECK(strcmp(buf, "1 GiB") == 0);
    memcat_format_bytes_exact(268435456, buf, sizeof(buf));
    CHECK(strcmp(buf, "256 MiB (268435456 bytes)") == 0);
    memcat_format_bytes_compact(268435456, buf, sizeof(buf));
    CHECK(strcmp(buf, "256MiB") == 0);
    memcat_format_bytes_compact(16384, buf, sizeof(buf));
    CHECK(strcmp(buf, "16KiB") == 0);

    CHECK(memcat_gbps_to_gibps(1.073741824) == 1.0);
    CHECK_NEAR(memcat_gbps_to_gibps(1.0), 0.9313225746154785, 1e-15);
    CHECK_NEAR(memcat_gibps_to_gbps(1.0), 1.073741824, 1e-15);
    CHECK_NEAR(memcat_gbps_to_gibps(100.0), 93.13225746154785, 1e-12);
}

static void test_enum_parsing(void)
{
    memcat_kernel_t kernel = MEMCAT_KERNEL_SCALAR;
    CHECK(memcat_kernel_parse("auto", &kernel) && kernel == MEMCAT_KERNEL_AUTO);
    CHECK(memcat_kernel_parse("NEON", &kernel) && kernel == MEMCAT_KERNEL_NEON);
    CHECK(memcat_kernel_parse("scalar", &kernel) && kernel == MEMCAT_KERNEL_SCALAR);
    CHECK(memcat_kernel_parse("asm", &kernel) && kernel == MEMCAT_KERNEL_ASM);
    CHECK(memcat_kernel_parse("assembly", &kernel) && kernel == MEMCAT_KERNEL_ASM);
    CHECK(memcat_kernel_parse("sve", &kernel) && kernel == MEMCAT_KERNEL_SVE);
    CHECK(memcat_kernel_parse("sve2", &kernel) && kernel == MEMCAT_KERNEL_SVE2);
    CHECK(memcat_kernel_parse("sse2", &kernel) && kernel == MEMCAT_KERNEL_SSE2);
    CHECK(memcat_kernel_parse("avx2", &kernel) && kernel == MEMCAT_KERNEL_AVX2);
    CHECK(memcat_kernel_parse("avx512", &kernel) && kernel == MEMCAT_KERNEL_AVX512);
    CHECK(memcat_kernel_parse("avx-512", &kernel) && kernel == MEMCAT_KERNEL_AVX512);
    CHECK(memcat_kernel_parse("avx512f", &kernel) && kernel == MEMCAT_KERNEL_AVX512);
    CHECK(memcat_kernel_parse("rvv", &kernel) && kernel == MEMCAT_KERNEL_RVV);
    CHECK(memcat_kernel_parse("rvv1.0", &kernel) && kernel == MEMCAT_KERNEL_RVV);
    CHECK(memcat_kernel_parse("vsx", &kernel) && kernel == MEMCAT_KERNEL_VSX);
    CHECK(memcat_kernel_parse("sse2-asm", &kernel) && kernel == MEMCAT_KERNEL_SSE2_ASM);
    CHECK(memcat_kernel_parse("AVX2-ASM", &kernel) && kernel == MEMCAT_KERNEL_AVX2_ASM);
    CHECK(memcat_kernel_parse("avx512-asm", &kernel) && kernel == MEMCAT_KERNEL_AVX512_ASM);
    CHECK(memcat_kernel_parse("sve-asm", &kernel) && kernel == MEMCAT_KERNEL_SVE_ASM);
    CHECK(memcat_kernel_parse("sve2-asm", &kernel) && kernel == MEMCAT_KERNEL_SVE2_ASM);
    CHECK(memcat_kernel_parse("rvv-asm", &kernel) && kernel == MEMCAT_KERNEL_RVV_ASM);
    CHECK(memcat_kernel_parse("vsx-asm", &kernel) && kernel == MEMCAT_KERNEL_VSX_ASM);
    CHECK(strcmp(memcat_kernel_name(MEMCAT_KERNEL_AVX512_ASM), "avx512-asm") == 0);
    /* Every kernel id has a name that parses back to itself. */
    for (int k = MEMCAT_KERNEL_AUTO; k < MEMCAT_KERNEL_COUNT; k++) {
        memcat_kernel_t back = MEMCAT_KERNEL_COUNT;
        CHECK_MSG(memcat_kernel_parse(memcat_kernel_name((memcat_kernel_t)k), &back) &&
                      back == (memcat_kernel_t)k,
                  "kernel id %d does not round-trip", k);
    }
    CHECK(!memcat_kernel_parse("avx", &kernel));
    CHECK(!memcat_kernel_parse("sve3", &kernel));
    CHECK(strcmp(memcat_kernel_name(MEMCAT_KERNEL_NEON), "neon") == 0);
    CHECK(strcmp(memcat_kernel_name(MEMCAT_KERNEL_SSE2), "sse2") == 0);
    CHECK(strcmp(memcat_kernel_name(MEMCAT_KERNEL_AVX2), "avx2") == 0);
    CHECK(strcmp(memcat_kernel_name(MEMCAT_KERNEL_AVX512), "avx512") == 0);
    CHECK(strcmp(memcat_kernel_name(MEMCAT_KERNEL_SVE), "sve") == 0);
    CHECK(strcmp(memcat_kernel_name(MEMCAT_KERNEL_SVE2), "sve2") == 0);
    CHECK(strcmp(memcat_kernel_name(MEMCAT_KERNEL_RVV), "rvv") == 0);
    CHECK(strcmp(memcat_kernel_name(MEMCAT_KERNEL_VSX), "vsx") == 0);

    memcat_qos_t qos = MEMCAT_QOS_DEFAULT;
    CHECK(memcat_qos_parse("user-interactive", &qos) && qos == MEMCAT_QOS_USER_INTERACTIVE);
    CHECK(memcat_qos_parse("utility", &qos) && qos == MEMCAT_QOS_UTILITY);
    CHECK(memcat_qos_parse("background", &qos) && qos == MEMCAT_QOS_BACKGROUND);
    CHECK(memcat_qos_parse("default", &qos) && qos == MEMCAT_QOS_DEFAULT);
    CHECK(!memcat_qos_parse("realtime", &qos));

    memcat_units_t units = MEMCAT_UNITS_GB;
    CHECK(memcat_units_parse("gib", &units) && units == MEMCAT_UNITS_GIB);
    CHECK(memcat_units_parse("GB", &units) && units == MEMCAT_UNITS_GB);
    CHECK(!memcat_units_parse("mb", &units));

    memcat_bench_mode mode = MEMCAT_BENCH_READ;
    CHECK(memcat_bench_mode_parse("copy", &mode) && mode == MEMCAT_BENCH_COPY);
    CHECK(memcat_bench_mode_parse("WRITE", &mode) && mode == MEMCAT_BENCH_WRITE);
    CHECK(!memcat_bench_mode_parse("latency", &mode));
}

static void test_stats(void)
{
    double empty[1] = { 0.0 };
    memcat_stats s = memcat_stats_compute(empty, 0);
    CHECK_U64(s.count, 0);
    CHECK(s.median == 0.0 && s.min == 0.0 && s.max == 0.0 && s.stddev == 0.0);

    double one[1] = { 42.5 };
    s = memcat_stats_compute(one, 1);
    CHECK_U64(s.count, 1);
    CHECK(s.median == 42.5 && s.min == 42.5 && s.max == 42.5 && s.stddev == 0.0);

    double values[8] = { 2, 4, 4, 4, 5, 5, 7, 9 };
    double original[8];
    memcpy(original, values, sizeof(values));
    s = memcat_stats_compute(values, 8);
    CHECK_U64(s.count, 8);
    CHECK_NEAR(s.mean, 5.0, 1e-12);
    CHECK_NEAR(s.median, 4.5, 1e-12);
    CHECK_NEAR(s.min, 2.0, 1e-12);
    CHECK_NEAR(s.max, 9.0, 1e-12);
    CHECK_NEAR(s.stddev, 2.138089935299395, 1e-12);
    for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); i++) {
        CHECK(values[i] == original[i]); /* input is not modified */
    }

    double odd[5] = { 10, 30, 20, 50, 40 };
    s = memcat_stats_compute(odd, 5);
    CHECK_NEAR(s.median, 30.0, 1e-12);
    CHECK_NEAR(s.min, 10.0, 1e-12);
    CHECK_NEAR(s.max, 50.0, 1e-12);
    CHECK_NEAR(s.stddev, 15.811388300841896, 1e-12);
}

int main(void)
{
    RUN_TEST(test_parse_size_valid);
    RUN_TEST(test_parse_size_invalid);
    RUN_TEST(test_parse_u64_and_double);
    RUN_TEST(test_checksum_mix);
    RUN_TEST(test_thread_lists);
    RUN_TEST(test_affinity_lists);
    RUN_TEST(test_formatting);
    RUN_TEST(test_enum_parsing);
    RUN_TEST(test_stats);
    return TEST_SUMMARY();
}
