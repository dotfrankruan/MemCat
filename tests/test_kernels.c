#include "test_helpers.h"

#include "memcat/kernels.h"
#include "memcat/memory.h"

static const size_t TEST_SIZES[] = {
    0, 1, 2, 3, 7, 8, 9, 15, 16, 17, 31, 32, 33, 47, 63, 64, 65, 96, 127,
    128, 129, 255, 256, 257, 1000, 1023, 1024, 4095, 4096, 4097, 65536, 65537,
};
static const size_t TEST_OFFSETS[] = { 0, 1, 2, 3, 5, 7, 8, 13, 15, 16 };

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
    const char *name;
    memcat_read_fn read;
    memcat_write_fn write;
    memcat_copy_fn copy;
} kernel_entry;

static size_t collect_kernels(kernel_entry *out, size_t max)
{
    size_t count = 0;
    if (count < max) {
        out[count++] = (kernel_entry){
            "scalar", memcat_read_scalar, memcat_write_scalar, memcat_copy_scalar,
        };
    }
#if MEMCAT_HAVE_NEON
    if (count < max) {
        out[count++] = (kernel_entry){
            "neon", memcat_read_neon, memcat_write_neon, memcat_copy_neon,
        };
    }
#endif
#if MEMCAT_HAVE_ASM
    if (count < max) {
        out[count++] = (kernel_entry){
            "asm", memcat_read_asm, memcat_write_asm, memcat_copy_asm,
        };
    }
#endif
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
            CHECK_MSG(got == expected, "%s read size=%zu offset=%zu got=%016" PRIx64
                      " expected=%016" PRIx64, k->name, size, offset, got, expected);
        }
    }
}

static void test_write(const kernel_entry *k, uint8_t *buf, size_t cap)
{
    const uint64_t seeds[] = { 0x0123456789ABCDEFULL, 0, UINT64_MAX, 0xA5A5A5A5A5A5A5A5ULL };
    for (size_t si = 0; si < sizeof(TEST_SIZES) / sizeof(TEST_SIZES[0]); si++) {
        size_t size = TEST_SIZES[si];
        for (size_t oi = 0; oi < sizeof(TEST_OFFSETS) / sizeof(TEST_OFFSETS[0]); oi++) {
            size_t offset = 4 + TEST_OFFSETS[oi];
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
                    CHECK_MSG(false, "%s write size=%zu offset=%zu seed=%016" PRIx64
                              " mismatch at %zu: got=%02x expected=%02x", k->name, size,
                              offset, seed, i, buf[i], expected);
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
            size_t offset = 4 + TEST_OFFSETS[oi];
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
                    CHECK_MSG(false, "%s copy size=%zu offset=%zu mismatch at %zu: "
                              "got=%02x expected=%02x", k->name, size, offset, i,
                              dst[i], expected);
                }
            }
            if (ok) {
                memcat_test_checks++;
            }
        }
    }
}

static void test_selection(void)
{
    char err[256] = "";
    memcat_kernel_ops ops;
    CHECK(memcat_kernels_select(MEMCAT_KERNEL_AUTO, &ops, err, sizeof(err)));
    CHECK(ops.read != NULL && ops.write != NULL && ops.copy != NULL);
#if MEMCAT_HAVE_NEON
    CHECK(strcmp(ops.name, "neon") == 0);
#else
    CHECK(strcmp(ops.name, "scalar") == 0);
#endif
    CHECK(memcat_kernels_select(MEMCAT_KERNEL_SCALAR, &ops, err, sizeof(err)));
    CHECK(strcmp(ops.name, "scalar") == 0);
    CHECK(memcat_kernel_is_available(MEMCAT_KERNEL_SCALAR));
    CHECK(memcat_kernel_is_available(MEMCAT_KERNEL_AUTO));

#if MEMCAT_HAVE_NEON
    CHECK(memcat_kernels_select(MEMCAT_KERNEL_NEON, &ops, err, sizeof(err)));
    CHECK(strcmp(ops.name, "neon") == 0);
#else
    err[0] = '\0';
    CHECK(!memcat_kernels_select(MEMCAT_KERNEL_NEON, &ops, err, sizeof(err)));
    CHECK(err[0] != '\0');
#endif
#if MEMCAT_HAVE_ASM
    CHECK(memcat_kernels_select(MEMCAT_KERNEL_ASM, &ops, err, sizeof(err)));
    CHECK(strcmp(ops.name, "asm") == 0);
#else
    err[0] = '\0';
    CHECK(!memcat_kernels_select(MEMCAT_KERNEL_ASM, &ops, err, sizeof(err)));
    CHECK(err[0] != '\0');
#endif
}

static void test_backends_agree(const uint8_t *src, size_t cap)
{
#if MEMCAT_HAVE_NEON && MEMCAT_HAVE_ASM
    for (size_t si = 0; si < sizeof(TEST_SIZES) / sizeof(TEST_SIZES[0]); si++) {
        size_t size = TEST_SIZES[si];
        for (size_t oi = 0; oi < sizeof(TEST_OFFSETS) / sizeof(TEST_OFFSETS[0]); oi++) {
            size_t offset = TEST_OFFSETS[oi];
            if (offset + size > cap) {
                continue;
            }
            uint64_t a = memcat_read_neon(src + offset, size);
            uint64_t b = memcat_read_asm(src + offset, size);
            CHECK_MSG(a == b, "neon/asm read disagreement size=%zu offset=%zu", size, offset);
        }
    }
#else
    (void)src;
    (void)cap;
#endif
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
        free(src);
        free(dst);
        return TEST_SUMMARY();
    }
    CHECK(((uintptr_t)src % 64u) == 0);
    CHECK(((uintptr_t)dst % 64u) == 0);
    fill_random(src, cap, 0xC0FFEEULL);
    memset(dst, 0, cap);

    kernel_entry kernels[3];
    size_t kernel_count = collect_kernels(kernels, 3);
    CHECK(kernel_count >= 1);
    for (size_t k = 0; k < kernel_count; k++) {
        test_read(&kernels[k], src, cap);
        test_write(&kernels[k], dst, cap);
        test_copy(&kernels[k], src, dst, cap);
    }
    test_backends_agree(src, cap);
    test_selection();

    free(src);
    free(dst);
    return TEST_SUMMARY();
}
