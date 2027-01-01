#include "memcat/feature.h"
#include "memcat/kernels.h"
#include "memcat/compiler.h"

#if MEMCAT_HAVE_RVV
#include <riscv_vector.h>
#include <stdint.h>
#include <string.h>

size_t memcat_rvv_vlen_bytes(void)
{
    return (size_t)__riscv_vsetvlmax_e8m1();
}

/* Byte-wise little-endian helpers for arbitrary (possibly strict-alignment) buffers. */
static inline uint64_t rvv_load_le64(const uint8_t *p)
{
    return (uint64_t)p[0] | ((uint64_t)p[1] << 8) | ((uint64_t)p[2] << 16) |
           ((uint64_t)p[3] << 24) | ((uint64_t)p[4] << 32) | ((uint64_t)p[5] << 40) |
           ((uint64_t)p[6] << 48) | ((uint64_t)p[7] << 56);
}

static inline void rvv_store_le64(uint8_t *p, uint64_t w)
{
    for (unsigned i = 0; i < 8; i++) {
        p[i] = (uint8_t)(w >> (8u * i));
    }
}

static uint64_t rvv_read_bytes_fallback(const uint8_t *p, size_t n)
{
    uint64_t sink = 0;
    while (n >= 8) {
        sink ^= rvv_load_le64(p);
        p += 8;
        n -= 8;
    }
    while (n > 0) {
        sink ^= (uint64_t)(*p++);
        n--;
    }
    return sink;
}

static uint64_t rvv_write_bytes_fallback(uint8_t *p, size_t n, uint64_t seed)
{
    size_t off = 0;
    while (off + 8 <= n) {
        rvv_store_le64(p + off, ((off / 8) & 1u) ? ~seed : seed);
        off += 8;
    }
    while (off < n) {
        uint64_t word = ((off & 15u) < 8u) ? seed : ~seed;
        p[off] = (uint8_t)(word >> (8u * (off & 7u)));
        off++;
    }
    return 0;
}

static void rvv_copy_bytes_fallback(uint8_t *d, const uint8_t *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        d[i] = s[i];
    }
}

uint64_t memcat_read_rvv(const void *buf, size_t size)
{
    const uint8_t *p = (const uint8_t *)buf;
    size_t n = size;
    /* Vector unit-stride accesses are only issued for naturally aligned
     * addresses; strict-alignment implementations must not fault on test
     * buffers with arbitrary offsets. */
    if (((uintptr_t)p & 7u) != 0) {
        return rvv_read_bytes_fallback(p, n);
    }

    const size_t vlmax = __riscv_vsetvlmax_e64m1();
    const size_t chunk = vlmax * 8u; /* bytes per full vector */
    vuint64m1_t a0 = __riscv_vmv_v_x_u64m1(0, vlmax);
    vuint64m1_t a1 = __riscv_vmv_v_x_u64m1(0, vlmax);
    vuint64m1_t a2 = __riscv_vmv_v_x_u64m1(0, vlmax);
    vuint64m1_t a3 = __riscv_vmv_v_x_u64m1(0, vlmax);
    vuint64m1_t a4 = __riscv_vmv_v_x_u64m1(0, vlmax);
    vuint64m1_t a5 = __riscv_vmv_v_x_u64m1(0, vlmax);
    vuint64m1_t a6 = __riscv_vmv_v_x_u64m1(0, vlmax);
    vuint64m1_t a7 = __riscv_vmv_v_x_u64m1(0, vlmax);

    while (n >= 8 * chunk) {
        vuint64m1_t v0 = __riscv_vle64_v_u64m1((const uint64_t *)(const void *)(p + 0 * chunk), vlmax);
        vuint64m1_t v1 = __riscv_vle64_v_u64m1((const uint64_t *)(const void *)(p + 1 * chunk), vlmax);
        vuint64m1_t v2 = __riscv_vle64_v_u64m1((const uint64_t *)(const void *)(p + 2 * chunk), vlmax);
        vuint64m1_t v3 = __riscv_vle64_v_u64m1((const uint64_t *)(const void *)(p + 3 * chunk), vlmax);
        vuint64m1_t v4 = __riscv_vle64_v_u64m1((const uint64_t *)(const void *)(p + 4 * chunk), vlmax);
        vuint64m1_t v5 = __riscv_vle64_v_u64m1((const uint64_t *)(const void *)(p + 5 * chunk), vlmax);
        vuint64m1_t v6 = __riscv_vle64_v_u64m1((const uint64_t *)(const void *)(p + 6 * chunk), vlmax);
        vuint64m1_t v7 = __riscv_vle64_v_u64m1((const uint64_t *)(const void *)(p + 7 * chunk), vlmax);
        a0 = __riscv_vxor_vv_u64m1(a0, v0, vlmax);
        a1 = __riscv_vxor_vv_u64m1(a1, v1, vlmax);
        a2 = __riscv_vxor_vv_u64m1(a2, v2, vlmax);
        a3 = __riscv_vxor_vv_u64m1(a3, v3, vlmax);
        a4 = __riscv_vxor_vv_u64m1(a4, v4, vlmax);
        a5 = __riscv_vxor_vv_u64m1(a5, v5, vlmax);
        a6 = __riscv_vxor_vv_u64m1(a6, v6, vlmax);
        a7 = __riscv_vxor_vv_u64m1(a7, v7, vlmax);
        p += 8 * chunk;
        n -= 8 * chunk;
    }
    while (n >= chunk) {
        a0 = __riscv_vxor_vv_u64m1(
            a0, __riscv_vle64_v_u64m1((const uint64_t *)(const void *)p, vlmax), vlmax);
        p += chunk;
        n -= chunk;
    }
    vuint64m1_t x0 = __riscv_vxor_vv_u64m1(__riscv_vxor_vv_u64m1(a0, a1, vlmax),
                                           __riscv_vxor_vv_u64m1(a2, a3, vlmax), vlmax);
    vuint64m1_t x1 = __riscv_vxor_vv_u64m1(__riscv_vxor_vv_u64m1(a4, a5, vlmax),
                                           __riscv_vxor_vv_u64m1(a6, a7, vlmax), vlmax);
    vuint64m1_t total = __riscv_vxor_vv_u64m1(x0, x1, vlmax);
    vuint64m1_t zero = __riscv_vmv_v_x_u64m1((uint64_t)0, vlmax);
    vuint64m1_t reduced = __riscv_vredxor_vs_u64m1_u64m1(total, zero, vlmax);
    uint64_t sink = __riscv_vmv_x_s_u64m1_u64(reduced);
    while (n >= 8) {
        uint64_t word;
        memcpy(&word, p, sizeof(word));
        sink ^= word;
        p += 8;
        n -= 8;
    }
    while (n > 0) {
        sink ^= (uint64_t)(*p++);
        n--;
    }
    return sink;
}

uint64_t memcat_write_rvv(void *buf, size_t size, uint64_t seed)
{
    uint8_t *p = (uint8_t *)buf;
    size_t n = size;
    const size_t vlmax = __riscv_vsetvlmax_e64m1();
    const size_t chunk = vlmax * 8u;

    /* Requires 8-byte alignment and a vector length holding an even number of
     * 64-bit elements so the 16-byte {seed, ~seed} pattern stays aligned to
     * vector boundaries.  Very unusual VLEN=64 (vlmax=1) uses the safe tail
     * loop for the whole buffer. */
    if (((uintptr_t)p & 7u) == 0 && (vlmax & 1u) == 0 && vlmax >= 2) {
        vuint64m1_t idx = __riscv_vid_v_u64m1(vlmax);
        vuint64m1_t parity = __riscv_vand_vx_u64m1(idx, (uint64_t)1, vlmax);
        vbool64_t odd = __riscv_vmsne_vx_u64m1_b64(parity, (uint64_t)0, vlmax);
        vuint64m1_t pattern = __riscv_vmerge_vvm_u64m1(
            __riscv_vmv_v_x_u64m1(seed, vlmax), __riscv_vmv_v_x_u64m1(~seed, vlmax), odd, vlmax);

        while (n >= 8 * chunk) {
            __riscv_vse64_v_u64m1((uint64_t *)(void *)(p + 0 * chunk), pattern, vlmax);
            __riscv_vse64_v_u64m1((uint64_t *)(void *)(p + 1 * chunk), pattern, vlmax);
            __riscv_vse64_v_u64m1((uint64_t *)(void *)(p + 2 * chunk), pattern, vlmax);
            __riscv_vse64_v_u64m1((uint64_t *)(void *)(p + 3 * chunk), pattern, vlmax);
            __riscv_vse64_v_u64m1((uint64_t *)(void *)(p + 4 * chunk), pattern, vlmax);
            __riscv_vse64_v_u64m1((uint64_t *)(void *)(p + 5 * chunk), pattern, vlmax);
            __riscv_vse64_v_u64m1((uint64_t *)(void *)(p + 6 * chunk), pattern, vlmax);
            __riscv_vse64_v_u64m1((uint64_t *)(void *)(p + 7 * chunk), pattern, vlmax);
            p += 8 * chunk;
            n -= 8 * chunk;
        }
        while (n >= chunk) {
            __riscv_vse64_v_u64m1((uint64_t *)(void *)p, pattern, vlmax);
            p += chunk;
            n -= chunk;
        }
        /* chunk is a multiple of 16 bytes here, so the remaining bytes start at
         * block offset 0. */
        size_t off = 0;
        while (n >= 8) {
            uint64_t word = ((off / 8) & 1u) ? ~seed : seed;
            memcpy(p, &word, sizeof(word));
            p += 8;
            n -= 8;
            off += 8;
        }
        for (size_t i = 0; i < n; i++) {
            uint64_t word = ((off / 8) & 1u) ? ~seed : seed;
            p[i] = (uint8_t)(word >> (8u * ((off + i) & 7u)));
        }
        memcat_keep(buf, size);
        return 0;
    }

    (void)rvv_write_bytes_fallback(p, n, seed);
    memcat_keep(buf, size);
    return 0;
}

uint64_t memcat_copy_rvv(void *dst, const void *src, size_t size)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    size_t n = size;
    if ((((uintptr_t)d | (uintptr_t)s) & 7u) != 0) {
        rvv_copy_bytes_fallback(d, s, n);
        memcat_keep(dst, size);
        memcat_keep(src, size);
        return 0;
    }

    const size_t vlmax = __riscv_vsetvlmax_e64m1();
    const size_t chunk = vlmax * 8u;
    while (n >= 8 * chunk) {
        vuint64m1_t v0 = __riscv_vle64_v_u64m1((const uint64_t *)(const void *)(s + 0 * chunk), vlmax);
        vuint64m1_t v1 = __riscv_vle64_v_u64m1((const uint64_t *)(const void *)(s + 1 * chunk), vlmax);
        vuint64m1_t v2 = __riscv_vle64_v_u64m1((const uint64_t *)(const void *)(s + 2 * chunk), vlmax);
        vuint64m1_t v3 = __riscv_vle64_v_u64m1((const uint64_t *)(const void *)(s + 3 * chunk), vlmax);
        vuint64m1_t v4 = __riscv_vle64_v_u64m1((const uint64_t *)(const void *)(s + 4 * chunk), vlmax);
        vuint64m1_t v5 = __riscv_vle64_v_u64m1((const uint64_t *)(const void *)(s + 5 * chunk), vlmax);
        vuint64m1_t v6 = __riscv_vle64_v_u64m1((const uint64_t *)(const void *)(s + 6 * chunk), vlmax);
        vuint64m1_t v7 = __riscv_vle64_v_u64m1((const uint64_t *)(const void *)(s + 7 * chunk), vlmax);
        __riscv_vse64_v_u64m1((uint64_t *)(void *)(d + 0 * chunk), v0, vlmax);
        __riscv_vse64_v_u64m1((uint64_t *)(void *)(d + 1 * chunk), v1, vlmax);
        __riscv_vse64_v_u64m1((uint64_t *)(void *)(d + 2 * chunk), v2, vlmax);
        __riscv_vse64_v_u64m1((uint64_t *)(void *)(d + 3 * chunk), v3, vlmax);
        __riscv_vse64_v_u64m1((uint64_t *)(void *)(d + 4 * chunk), v4, vlmax);
        __riscv_vse64_v_u64m1((uint64_t *)(void *)(d + 5 * chunk), v5, vlmax);
        __riscv_vse64_v_u64m1((uint64_t *)(void *)(d + 6 * chunk), v6, vlmax);
        __riscv_vse64_v_u64m1((uint64_t *)(void *)(d + 7 * chunk), v7, vlmax);
        s += 8 * chunk;
        d += 8 * chunk;
        n -= 8 * chunk;
    }
    while (n >= chunk) {
        vuint64m1_t v = __riscv_vle64_v_u64m1((const uint64_t *)(const void *)s, vlmax);
        __riscv_vse64_v_u64m1((uint64_t *)(void *)d, v, vlmax);
        s += chunk;
        d += chunk;
        n -= chunk;
    }
    while (n >= 8) {
        uint64_t word;
        memcpy(&word, s, sizeof(word));
        memcpy(d, &word, sizeof(word));
        s += 8;
        d += 8;
        n -= 8;
    }
    while (n > 0) {
        *d++ = *s++;
        n--;
    }
    memcat_keep(dst, size);
    memcat_keep(src, size);
    return 0;
}

#else
typedef int memcat_kernels_rvv_unused_translation_unit;
#endif
