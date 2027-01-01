#include "test_helpers.h"

#include "memcat/kernels.h"
#include "memcat/memory.h"
#include "memcat/version.h"

static const size_t TEST_SIZES[] = {
    0, 1, 2, 3, 7, 8, 9, 15, 16, 17, 31, 32, 33, 47, 63, 64, 65, 96, 127,
    128, 129, 255, 256, 257, 1000, 1023, 1024, 4095, 4096, 4097, 65536, 65537,
};
/* Offsets from a 64-byte-aligned base.  Write/copy tests add WRITE_GUARD, so
 * both 8-byte-aligned (0, 8, 16, 64) and misaligned destinations are covered;
 * some backends (RVV) only take their vector path for aligned pointers. */
static const size_t TEST_OFFSETS[] = { 0, 1, 2, 3, 5, 7, 8, 13, 15, 16, 64 };
#define WRITE_GUARD 8u /* canary bytes before each write/copy destination */

static uint64_t ref_read_words(const uint8_t *p, size_t n)
{
    uint64_t sink = 0;
    size_t i = 0;
    while (i + 8 <= n) {
        uint64_t word = 0;
        for (size_t b = 0; b < 8; b++) {
            word |= (uint64_t)p[i + b] << (8u * b);
        }
        sink ^= word;
        i += 8;
    }
    while (i < n) {
        sink ^= (uint64_t)p[i++];
    }
    return sink;
}

static uint8_t write_block_byte(uint64_t seed, size_t index)
{
    uint64_t word = ((index & 15u) < 8u) ? seed : ~seed;
    return (uint8_t)(word >> (8u * (index & 7u)));
}

typedef struct {
    char name[32];
    memcat_read_fn read;
    memcat_write_fn write;
    memcat_copy_fn copy;
} kernel_entry;

static size_t collect_kernels(kernel_entry *out, size_t max)
{
    size_t count = 0;
    size_t status_count = memcat_kernel_status_count();
    for (size_t i = 0; i < status_count && count < max; i++) {
        memcat_kernel_status st;
        memcat_kernel_status_get(i, &st);
        if (!st.available) {
            continue;
        }
        memcat_kernel_ops ops;
        char err[256] = "";
        if (!memcat_kernels_select(st.id, &ops, err, sizeof(err))) {
            CHECK_MSG(false, "available backend %s failed selection: %s", st.name, err);
            continue;
        }
        snprintf(out[count].name, sizeof(out[count].name), "%s", ops.name);
        out[count].read = ops.read;
        out[count].write = ops.write;
        out[count].copy = ops.copy;
        count++;
    }
    return count;
}

static void fill_random(uint8_t *p, size_t n, uint64_t seed)
{
    uint64_t state = seed;
    for (size_t i = 0; i < n; i++) {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        p[i] = (uint8_t)(state >> 33);
    }
}

static void test_read(const kernel_entry *k, const uint8_t *src, size_t src_cap)
{
    for (size_t si = 0; si < sizeof(TEST_SIZES) / sizeof(TEST_SIZES[0]); si++) {
        size_t size = TEST_SIZES[si];
        for (size_t oi = 0; oi < sizeof(TEST_OFFSETS) / sizeof(TEST_OFFSETS[0]); oi++) {
            size_t offset = TEST_OFFSETS[oi];
            if (offset + size > src_cap) {
                continue;
            }
            const uint8_t *p = src + offset;
            uint64_t got = k->read(p, size);
            uint64_t expected = ref_read_words(p, size);
            CHECK_MSG(got == expected, "%s read size=%" PRIu64 " offset=%" PRIu64
                      " got=%016" PRIx64 " expected=%016" PRIx64, k->name,
                      (uint64_t)size, (uint64_t)offset, got, expected);
        }
    }
}

static void test_write(const kernel_entry *k, uint8_t *buf, size_t cap)
{
    const uint64_t seeds[] = { 0x0123456789ABCDEFULL, 0, UINT64_MAX, 0xA5A5A5A5A5A5A5A5ULL };
    for (size_t si = 0; si < sizeof(TEST_SIZES) / sizeof(TEST_SIZES[0]); si++) {
        size_t size = TEST_SIZES[si];
        for (size_t oi = 0; oi < sizeof(TEST_OFFSETS) / sizeof(TEST_OFFSETS[0]); oi++) {
            size_t offset = WRITE_GUARD + TEST_OFFSETS[oi];
            if (offset + size + 4 > cap) {
                continue;
            }
            uint64_t seed = seeds[(si + oi) % (sizeof(seeds) / sizeof(seeds[0]))];
            memset(buf, 0xCC, cap);
            (void)k->write(buf + offset, size, seed);
            bool ok = true;
            for (size_t i = 0; i < cap && ok; i++) {
                uint8_t expected = 0xCC;
                if (i >= offset && i < offset + size) {
                    expected = write_block_byte(seed, i - offset);
                }
                if (buf[i] != expected) {
                    ok = false;
                    CHECK_MSG(false, "%s write size=%" PRIu64 " offset=%" PRIu64
                              " seed=%016" PRIx64 " mismatch at %" PRIu64
                              ": got=%02x expected=%02x", k->name, (uint64_t)size,
                              (uint64_t)offset, seed, (uint64_t)i, buf[i], expected);
                }
            }
            if (ok) {
                memcat_test_checks++;
            }
        }
    }
}

static void test_copy(const kernel_entry *k, const uint8_t *src, uint8_t *dst,
                      size_t cap)
{
    for (size_t si = 0; si < sizeof(TEST_SIZES) / sizeof(TEST_SIZES[0]); si++) {
        size_t size = TEST_SIZES[si];
        for (size_t oi = 0; oi < sizeof(TEST_OFFSETS) / sizeof(TEST_OFFSETS[0]); oi++) {
            size_t offset = WRITE_GUARD + TEST_OFFSETS[oi];
            if (offset + size + 4 > cap) {
                continue;
            }
            memset(dst, 0x5A, cap);
            (void)k->copy(dst + offset, src + offset, size);
            bool ok = true;
            for (size_t i = 0; i < cap && ok; i++) {
                uint8_t expected = 0x5A;
                if (i >= offset && i < offset + size) {
                    expected = src[i];
                }
                if (dst[i] != expected) {
                    ok = false;
                    CHECK_MSG(false, "%s copy size=%" PRIu64 " offset=%" PRIu64
                              " mismatch at %" PRIu64 ": got=%02x expected=%02x", k->name,
                              (uint64_t)size, (uint64_t)offset, (uint64_t)i, dst[i],
                              expected);
                }
            }
            if (ok) {
                memcat_test_checks++;
            }
        }
    }
}

static bool expected_compiled(memcat_kernel_t id)
{
    switch (id) {
    case MEMCAT_KERNEL_SCALAR: return true;
    case MEMCAT_KERNEL_NEON: return MEMCAT_HAVE_NEON != 0;
    case MEMCAT_KERNEL_ASM: return MEMCAT_HAVE_ASM != 0;
    case MEMCAT_KERNEL_SVE: return MEMCAT_HAVE_SVE != 0;
    case MEMCAT_KERNEL_SVE2: return MEMCAT_HAVE_SVE2 != 0;
    case MEMCAT_KERNEL_SSE2: return MEMCAT_HAVE_SSE2 != 0;
    case MEMCAT_KERNEL_AVX2: return MEMCAT_HAVE_AVX2 != 0;
    case MEMCAT_KERNEL_AVX512: return MEMCAT_HAVE_AVX512 != 0;
    case MEMCAT_KERNEL_RVV: return MEMCAT_HAVE_RVV != 0;
    case MEMCAT_KERNEL_VSX: return MEMCAT_HAVE_VSX != 0;
    case MEMCAT_KERNEL_SSE2_ASM: return MEMCAT_HAVE_SSE2_ASM != 0;
    case MEMCAT_KERNEL_AVX2_ASM: return MEMCAT_HAVE_AVX2_ASM != 0;
    case MEMCAT_KERNEL_AVX512_ASM: return MEMCAT_HAVE_AVX512_ASM != 0;
    case MEMCAT_KERNEL_SVE_ASM: return MEMCAT_HAVE_SVE_ASM != 0;
    case MEMCAT_KERNEL_SVE2_ASM: return MEMCAT_HAVE_SVE2_ASM != 0;
    case MEMCAT_KERNEL_RVV_ASM: return MEMCAT_HAVE_RVV_ASM != 0;
    case MEMCAT_KERNEL_VSX_ASM: return MEMCAT_HAVE_VSX_ASM != 0;
    default: return false;
    }
}

static void test_selection(void)
{
    char err[256] = "";
    memcat_kernel_ops ops;
    CHECK(memcat_kernels_select(MEMCAT_KERNEL_AUTO, &ops, err, sizeof(err)));
    CHECK(ops.read != NULL && ops.write != NULL && ops.copy != NULL);
    CHECK(strcmp(ops.name, memcat_kernel_default_name()) == 0);
    CHECK(memcat_kernel_is_available(MEMCAT_KERNEL_SCALAR));
    CHECK(memcat_kernel_is_available(MEMCAT_KERNEL_AUTO));

    size_t count = memcat_kernel_status_count();
    CHECK(count >= 10);
    size_t available = 0;
    for (size_t i = 0; i < count; i++) {
        memcat_kernel_status st;
        memcat_kernel_status_get(i, &st);
        CHECK(st.name != NULL && st.arch != NULL && st.isa != NULL && st.description != NULL);
        CHECK(st.compiled == expected_compiled(st.id));
        CHECK(st.available == (st.compiled && st.runtime_supported));
        if (!st.compiled) {
            CHECK(st.reason[0] != '\0');
        }
        if (st.compiled && !st.runtime_supported) {
            CHECK(st.reason[0] != '\0');
            CHECK(strstr(st.reason, "not supported") != NULL);
        }
        if (st.available) {
            available++;
            CHECK(st.reason[0] == '\0');
            CHECK(memcat_kernel_is_available(st.id));
            err[0] = '\0';
            const bool selected = memcat_kernels_select(st.id, &ops, err, sizeof(err));
            CHECK(selected);
            CHECK(selected && ops.name != NULL && st.name != NULL &&
                  strcmp(ops.name, st.name) == 0);
            if (st.id == MEMCAT_KERNEL_SVE || st.id == MEMCAT_KERNEL_SVE2 ||
                st.id == MEMCAT_KERNEL_SVE_ASM || st.id == MEMCAT_KERNEL_SVE2_ASM) {
                CHECK(st.vector_length_bytes >= 16 && (st.vector_length_bytes % 16) == 0);
            }
            if (st.id == MEMCAT_KERNEL_RVV || st.id == MEMCAT_KERNEL_RVV_ASM) {
                CHECK(st.vector_length_bytes >= 8);
                CHECK((st.vector_length_bytes & (st.vector_length_bytes - 1)) == 0);
            }
        } else {
            CHECK(!memcat_kernel_is_available(st.id));
            err[0] = '\0';
            CHECK(!memcat_kernels_select(st.id, &ops, err, sizeof(err)));
            CHECK(err[0] != '\0');
        }
    }
    CHECK(available >= 1);

    /* Cross-architecture requests must be rejected with a helpful reason. */
#if MEMCAT_ARCH_IS_AARCH64
    err[0] = '\0';
    CHECK(!memcat_kernels_select(MEMCAT_KERNEL_AVX2, &ops, err, sizeof(err)));
    CHECK(strstr(err, "requires x86_64") != NULL);
    err[0] = '\0';
    CHECK(!memcat_kernels_select(MEMCAT_KERNEL_RVV, &ops, err, sizeof(err)));
    CHECK(strstr(err, "requires riscv64") != NULL);
#elif MEMCAT_ARCH_IS_X86_64
    err[0] = '\0';
    CHECK(!memcat_kernels_select(MEMCAT_KERNEL_NEON, &ops, err, sizeof(err)));
    CHECK(strstr(err, "requires aarch64") != NULL);
    err[0] = '\0';
    CHECK(!memcat_kernels_select(MEMCAT_KERNEL_VSX, &ops, err, sizeof(err)));
    CHECK(strstr(err, "requires ppc64le") != NULL);
#endif

#if !MEMCAT_HAVE_ASM
#if defined(__aarch64__)
    err[0] = '\0';
    CHECK(!memcat_kernels_select(MEMCAT_KERNEL_ASM, &ops, err, sizeof(err)));
    CHECK(strstr(err, "MEMCAT_ENABLE_ASM=ON") != NULL);
#endif
#endif
#if MEMCAT_ARCH_IS_X86_64 && !MEMCAT_HAVE_AVX2_ASM
    err[0] = '\0';
    CHECK(!memcat_kernels_select(MEMCAT_KERNEL_AVX2_ASM, &ops, err, sizeof(err)));
    CHECK(strstr(err, "MEMCAT_ENABLE_ASM=ON") != NULL);
#endif
#if MEMCAT_ARCH_IS_AARCH64
    err[0] = '\0';
    CHECK(!memcat_kernels_select(MEMCAT_KERNEL_SSE2_ASM, &ops, err, sizeof(err)));
    CHECK(strstr(err, "requires x86_64") != NULL);
#endif
#if MEMCAT_ARCH_IS_X86_64
    err[0] = '\0';
    CHECK(!memcat_kernels_select(MEMCAT_KERNEL_VSX_ASM, &ops, err, sizeof(err)));
    CHECK(strstr(err, "requires ppc64le") != NULL);
#endif
}

static void test_backends_agree(const uint8_t *src, size_t cap)
{
    size_t status_count = memcat_kernel_status_count();
    for (size_t si = 0; si < sizeof(TEST_SIZES) / sizeof(TEST_SIZES[0]); si++) {
        size_t size = TEST_SIZES[si];
        for (size_t oi = 0; oi < sizeof(TEST_OFFSETS) / sizeof(TEST_OFFSETS[0]); oi++) {
            size_t offset = TEST_OFFSETS[oi];
            if (offset + size > cap) {
                continue;
            }
            uint64_t reference = memcat_read_scalar(src + offset, size);
            CHECK(reference == ref_read_words(src + offset, size));
            for (size_t i = 0; i < status_count; i++) {
                memcat_kernel_status st;
                memcat_kernel_status_get(i, &st);
                if (!st.available) {
                    continue;
                }
                memcat_kernel_ops ops;
                char err[256] = "";
                if (memcat_kernels_select(st.id, &ops, err, sizeof(err))) {
                    uint64_t got = ops.read(src + offset, size);
                    CHECK_MSG(got == reference, "%s read sink differs from scalar "
                              "(size=%" PRIu64 " offset=%" PRIu64 "): %016" PRIx64
                              " vs %016" PRIx64, st.name, (uint64_t)size,
                              (uint64_t)offset, got, reference);
                }
            }
        }
    }
}

int main(void)
{
    const size_t cap = 131072 + 256;
    uint8_t *src = NULL;
    uint8_t *dst = NULL;
    int rc = memcat_aligned_alloc(64, cap, (void **)&src);
    CHECK(rc == 0 && src != NULL);
    rc = memcat_aligned_alloc(64, cap, (void **)&dst);
    CHECK(rc == 0 && dst != NULL);
    if (src == NULL || dst == NULL) {
        memcat_aligned_free(src);
        memcat_aligned_free(dst);
        return TEST_SUMMARY();
    }
    CHECK(((uintptr_t)src % 64u) == 0);
    CHECK(((uintptr_t)dst % 64u) == 0);
    fill_random(src, cap, 0xC0FFEEULL);
    memset(dst, 0, cap);

    kernel_entry kernels[MEMCAT_KERNEL_COUNT];
    size_t kernel_count = collect_kernels(kernels, MEMCAT_KERNEL_COUNT);
    CHECK(kernel_count >= 1);
    for (size_t k = 0; k < kernel_count; k++) {
        test_read(&kernels[k], src, cap);
        test_write(&kernels[k], dst, cap);
        test_copy(&kernels[k], src, dst, cap);
    }
    test_backends_agree(src, cap);
    test_selection();

    memcat_aligned_free(src);
    memcat_aligned_free(dst);
    return TEST_SUMMARY();
}
