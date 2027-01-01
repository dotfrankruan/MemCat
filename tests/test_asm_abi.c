/*
 * Calling-convention and equivalence tests for the hand-written x86-64
 * assembly kernels (built only with MEMCAT_ENABLE_ASM=ON on x86-64).
 *
 * Each kernel is called through tests/abi_check_x86.S, which plants sentinels
 * in every callee-saved register of the platform ABI (including xmm6-xmm15 on
 * Windows) and reports any register the kernel failed to preserve.  The same
 * calls also check that each assembly kernel produces exactly what its
 * intrinsics twin produces.
 */
#include "test_helpers.h"

#include "memcat/cpu_features.h"
#include "memcat/kernels.h"
#include "memcat/memory.h"

uint64_t memcat_abi_check_call(const void *fn, uint64_t a, uint64_t b, uint64_t c,
                               uint64_t *clobbered);
uint64_t memcat_abi_bad_clobber(void);

typedef struct {
    const char *name;
    memcat_kernel_t id;
    memcat_kernel_t twin;
} asm_backend;

static const asm_backend ASM_BACKENDS[] = {
    { "sse2-asm", MEMCAT_KERNEL_SSE2_ASM, MEMCAT_KERNEL_SSE2 },
    { "avx2-asm", MEMCAT_KERNEL_AVX2_ASM, MEMCAT_KERNEL_AVX2 },
    { "avx512-asm", MEMCAT_KERNEL_AVX512_ASM, MEMCAT_KERNEL_AVX512 },
};

static const size_t SIZES[] = { 0, 1, 7, 8, 15, 16, 17, 63, 64, 65, 127, 128, 129, 255, 256, 257,
                                511, 512, 513, 1000, 4096, 4099, 65536 + 77 };

#if defined(_WIN32)
static const char *const REG_NAMES[] = { "rbx", "rbp", "rdi", "rsi", "r12", "r13", "r14", "r15",
                                         "xmm6", "xmm7", "xmm8", "xmm9", "xmm10", "xmm11",
                                         "xmm12", "xmm13", "xmm14", "xmm15" };
#else
static const char *const REG_NAMES[] = { "rbx", "rbp", "r12", "r13", "r14", "r15" };
#endif

static void report_clobbers(const char *what, uint64_t mask)
{
    if (mask == 0) {
        memcat_test_checks++;
        return;
    }
    for (unsigned bit = 0; bit < sizeof(REG_NAMES) / sizeof(REG_NAMES[0]); bit++) {
        if (mask & (1ULL << bit)) {
            CHECK_MSG(false, "%s clobbered callee-saved %s", what, REG_NAMES[bit]);
        }
    }
    if (mask & (1ULL << 63)) {
        CHECK_MSG(false, "%s did not restore rsp", what);
    }
}

static void test_backend(const asm_backend *b, uint8_t *src, uint8_t *dst_asm, uint8_t *dst_ref,
                         size_t cap)
{
    memcat_kernel_ops as;
    memcat_kernel_ops ref;
    char err[256] = "";
    if (!memcat_kernel_is_available(b->id)) {
        printf("  %-10s skipped (not available on this build/CPU)\n", b->name);
        return;
    }
    CHECK_MSG(memcat_kernels_select(b->id, &as, err, sizeof(err)), "%s: %s", b->name, err);
    CHECK_MSG(memcat_kernels_select(b->twin, &ref, err, sizeof(err)), "%s twin: %s", b->name,
              err);
    if (as.read == NULL || ref.read == NULL) {
        return;
    }
    char what[96];
    for (size_t si = 0; si < sizeof(SIZES) / sizeof(SIZES[0]); si++) {
        for (size_t off = 0; off < 3; off++) {
            const size_t size = SIZES[si];
            const size_t o = off * 7; /* 0, 7, 14: aligned and misaligned */
            if (o + size + 64 > cap) {
                continue;
            }
            uint64_t mask = 0;

            snprintf(what, sizeof(what), "%s read size=%" PRIu64 " off=%" PRIu64, b->name,
                     (uint64_t)size, (uint64_t)o);
            uint64_t got = memcat_abi_check_call((const void *)as.read,
                                                 (uint64_t)(uintptr_t)(src + o), size, 0, &mask);
            report_clobbers(what, mask);
            CHECK_MSG(got == ref.read(src + o, size), "%s: result differs from twin", what);

            const uint64_t seed = 0x0123456789ABCDEFULL ^ (uint64_t)(size * 31u + o);
            memset(dst_asm, 0xA5, cap);
            memset(dst_ref, 0xA5, cap);
            snprintf(what, sizeof(what), "%s write size=%" PRIu64 " off=%" PRIu64, b->name,
                     (uint64_t)size, (uint64_t)o);
            mask = 0;
            (void)memcat_abi_check_call((const void *)as.write,
                                        (uint64_t)(uintptr_t)(dst_asm + o), size, seed, &mask);
            report_clobbers(what, mask);
            (void)ref.write(dst_ref + o, size, seed);
            CHECK_MSG(memcmp(dst_asm, dst_ref, cap) == 0, "%s: memory differs from twin", what);

            memset(dst_asm, 0x5A, cap);
            memset(dst_ref, 0x5A, cap);
            snprintf(what, sizeof(what), "%s copy size=%" PRIu64 " off=%" PRIu64, b->name,
                     (uint64_t)size, (uint64_t)o);
            mask = 0;
            (void)memcat_abi_check_call((const void *)as.copy, (uint64_t)(uintptr_t)(dst_asm + o),
                                        (uint64_t)(uintptr_t)(src + o), size, &mask);
            report_clobbers(what, mask);
            (void)ref.copy(dst_ref + o, src + o, size);
            CHECK_MSG(memcmp(dst_asm, dst_ref, cap) == 0, "%s: memory differs from twin", what);
        }
    }
    printf("  %-10s ABI + equivalence checks done\n", b->name);
}

int main(void)
{
    const size_t cap = 65536 + 512;
    uint8_t *src = NULL;
    uint8_t *a = NULL;
    uint8_t *r = NULL;
    CHECK(memcat_aligned_alloc(64, cap, (void **)&src) == 0);
    CHECK(memcat_aligned_alloc(64, cap, (void **)&a) == 0);
    CHECK(memcat_aligned_alloc(64, cap, (void **)&r) == 0);
    if (src != NULL && a != NULL && r != NULL) {
        uint64_t x = 0x9E3779B97F4A7C15ULL;
        for (size_t i = 0; i < cap; i++) {
            x ^= x << 13;
            x ^= x >> 7;
            x ^= x << 17;
            src[i] = (uint8_t)x;
        }
        for (size_t i = 0; i < sizeof(ASM_BACKENDS) / sizeof(ASM_BACKENDS[0]); i++) {
            test_backend(&ASM_BACKENDS[i], src, a, r, cap);
        }

        /* The checker reports nothing for compiler-generated code ... */
        uint64_t mask = 0;
        uint64_t got = memcat_abi_check_call((const void *)memcat_read_scalar,
                                             (uint64_t)(uintptr_t)src, 4096, 0, &mask);
        report_clobbers("scalar (compiler-generated reference)", mask);
        CHECK(got == memcat_read_scalar(src, 4096));

        /* ... and does catch a function that breaks the ABI on purpose. */
        mask = 0;
        (void)memcat_abi_check_call((const void *)memcat_abi_bad_clobber, 0, 0, 0, &mask);
#if defined(_WIN32)
        const uint64_t expected = (1ULL << 0) | (1ULL << 7) | (1ULL << 17); /* rbx r15 xmm15 */
#else
        const uint64_t expected = (1ULL << 0) | (1ULL << 5); /* rbx r15 */
#endif
        CHECK_MSG(mask == expected, "negative control: mask %016" PRIx64 ", expected %016" PRIx64,
                  mask, expected);
    }
    memcat_aligned_free(src);
    memcat_aligned_free(a);
    memcat_aligned_free(r);
    return TEST_SUMMARY();
}
