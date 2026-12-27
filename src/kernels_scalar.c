#include "memcat/feature.h"
#include "memcat/kernels.h"

#include <string.h>

/*
 * Scalar baseline kernels.
 *
 * This translation unit is compiled with auto-vectorization explicitly
 * disabled (see CMakeLists.txt: -fno-vectorize/-fno-slp-vectorize for Clang,
 * -fno-tree-vectorize/-fno-tree-slp-vectorize for GCC), so these loops stay
 * scalar and provide an honest non-SIMD reference.  Eight independent 64-bit
 * operations per iteration (64 bytes) provide instruction-level parallelism.
 *
 * __builtin_memcpy with a compile-time constant size lowers to a single
 * 64-bit load/store on AArch64 without requiring the pointer to be aligned at
 * the C type level, so the kernels are safe for arbitrary pointer alignment.
 */
static inline uint64_t load_u64(const uint8_t *p)
{
    uint64_t value;
    memcpy(&value, p, sizeof(value));
    return value;
}

static inline void store_u64(uint8_t *p, uint64_t value)
{
    memcpy(p, &value, sizeof(value));
}

/*
 * Zero-instruction opaque barrier.  LLVM's AArch64 backend merges adjacent
 * 64-bit loads and stores in a pure copy loop into 128-bit NEON pairs even
 * when loop/SLP vectorization is disabled.  Tying each loaded word to a GPR
 * with an empty inline-asm constraint prevents that widening, so the scalar
 * baseline really executes 64-bit LDP/STP pairs.  No machine instruction is
 * added inside the loop.
 */
static inline uint64_t scalar_opaque_u64(uint64_t value)
{
#if defined(__GNUC__) || defined(__clang__)
    __asm__ __volatile__("" : "+r"(value));
#endif
    return value;
}

#if defined(_MSC_VER) && !defined(__clang__)
/* MSVC has no per-loop auto-vectorization switch; compile the scalar baseline
 * functions without optimization so this backend stays a portable scalar
 * reference on MSVC as well. */
#pragma optimize("", off)
#endif

uint64_t memcat_read_scalar(const void *buf, size_t size)
{
    const uint8_t *p = (const uint8_t *)buf;
    size_t remaining = size;

    uint64_t a0 = 0, a1 = 0, a2 = 0, a3 = 0;
    uint64_t a4 = 0, a5 = 0, a6 = 0, a7 = 0;

    while (remaining >= 64) {
        a0 ^= load_u64(p + 0);
        a1 ^= load_u64(p + 8);
        a2 ^= load_u64(p + 16);
        a3 ^= load_u64(p + 24);
        a4 ^= load_u64(p + 32);
        a5 ^= load_u64(p + 40);
        a6 ^= load_u64(p + 48);
        a7 ^= load_u64(p + 56);
        p += 64;
        remaining -= 64;
    }
    while (remaining >= 8) {
        a0 ^= load_u64(p);
        p += 8;
        remaining -= 8;
    }

    uint64_t sink = a0 ^ a1 ^ a2 ^ a3 ^ a4 ^ a5 ^ a6 ^ a7;
    while (remaining > 0) {
        sink ^= (uint64_t)(*p++);
        remaining--;
    }
    return sink;
}

uint64_t memcat_write_scalar(void *buf, size_t size, uint64_t seed)
{
    uint8_t *p = (uint8_t *)buf;
    size_t remaining = size;
    uint64_t lo = seed;
    uint64_t hi = ~seed;

    while (remaining >= 64) {
        store_u64(p + 0, lo);
        store_u64(p + 8, hi);
        store_u64(p + 16, lo);
        store_u64(p + 24, hi);
        store_u64(p + 32, lo);
        store_u64(p + 40, hi);
        store_u64(p + 48, lo);
        store_u64(p + 56, hi);
        p += 64;
        remaining -= 64;
    }
    while (remaining >= 16) {
        store_u64(p + 0, lo);
        store_u64(p + 8, hi);
        p += 16;
        remaining -= 16;
    }
    size_t block_offset = 0;
    if (remaining >= 8) {
        store_u64(p, lo);
        p += 8;
        remaining -= 8;
        block_offset = 8;
    }

    for (size_t i = 0; i < remaining; i++) {
        size_t byte_index = block_offset + i;
        uint64_t word = (byte_index < 8) ? seed : ~seed;
        p[i] = (uint8_t)(word >> (8u * (byte_index & 7u)));
    }

    memcat_keep(buf, size);
    return 0;
}

uint64_t memcat_copy_scalar(void *dst, const void *src, size_t size)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    size_t remaining = size;

    while (remaining >= 64) {
        uint64_t v0 = scalar_opaque_u64(load_u64(s + 0));
        uint64_t v1 = scalar_opaque_u64(load_u64(s + 8));
        uint64_t v2 = scalar_opaque_u64(load_u64(s + 16));
        uint64_t v3 = scalar_opaque_u64(load_u64(s + 24));
        uint64_t v4 = scalar_opaque_u64(load_u64(s + 32));
        uint64_t v5 = scalar_opaque_u64(load_u64(s + 40));
        uint64_t v6 = scalar_opaque_u64(load_u64(s + 48));
        uint64_t v7 = scalar_opaque_u64(load_u64(s + 56));
        store_u64(d + 0, v0);
        store_u64(d + 8, v1);
        store_u64(d + 16, v2);
        store_u64(d + 24, v3);
        store_u64(d + 32, v4);
        store_u64(d + 40, v5);
        store_u64(d + 48, v6);
        store_u64(d + 56, v7);
        s += 64;
        d += 64;
        remaining -= 64;
    }
    while (remaining >= 8) {
        store_u64(d, load_u64(s));
        s += 8;
        d += 8;
        remaining -= 8;
    }
    while (remaining > 0) {
        *d++ = *s++;
        remaining--;
    }

    memcat_keep(dst, size);
    memcat_keep(src, size);
    return 0;
}

#if defined(_MSC_VER) && !defined(__clang__)
#pragma optimize("", on)
#endif
