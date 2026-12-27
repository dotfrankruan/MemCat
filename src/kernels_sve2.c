#include "memcat/feature.h"
#include "memcat/kernels.h"
#include "memcat/compiler.h"

#if MEMCAT_HAVE_SVE2
#include <arm_sve.h>
#include <string.h>

/* Runtime vector length in bytes (SVE VL is a multiple of 16 bytes). */
size_t memcat_sve2_vlen_bytes(void)
{
    return (size_t)svcntb();
}

uint64_t memcat_read_sve2(const void *buf, size_t size)
{
    const uint8_t *p = (const uint8_t *)buf;
    size_t n = size;
    const svbool_t pg = svptrue_b8();
    const size_t vl = (size_t)svcntb();

    svuint8_t a0 = svdup_u8(0);
    svuint8_t a1 = svdup_u8(0);
    svuint8_t a2 = svdup_u8(0);
    svuint8_t a3 = svdup_u8(0);
    svuint8_t a4 = svdup_u8(0);
    svuint8_t a5 = svdup_u8(0);
    svuint8_t a6 = svdup_u8(0);
    svuint8_t a7 = svdup_u8(0);

    while (n >= 8 * vl) {
        svuint8_t v0 = svld1_u8(pg, p + 0 * vl);
        svuint8_t v1 = svld1_u8(pg, p + 1 * vl);
        svuint8_t v2 = svld1_u8(pg, p + 2 * vl);
        svuint8_t v3 = svld1_u8(pg, p + 3 * vl);
        svuint8_t v4 = svld1_u8(pg, p + 4 * vl);
        svuint8_t v5 = svld1_u8(pg, p + 5 * vl);
        svuint8_t v6 = svld1_u8(pg, p + 6 * vl);
        svuint8_t v7 = svld1_u8(pg, p + 7 * vl);
        a0 = sveor_u8_x(pg, a0, v0);
        a1 = sveor_u8_x(pg, a1, v1);
        a2 = sveor_u8_x(pg, a2, v2);
        a3 = sveor_u8_x(pg, a3, v3);
        a4 = sveor_u8_x(pg, a4, v4);
        a5 = sveor_u8_x(pg, a5, v5);
        a6 = sveor_u8_x(pg, a6, v6);
        a7 = sveor_u8_x(pg, a7, v7);
        p += 8 * vl;
        n -= 8 * vl;
    }
    while (n >= vl) {
        a0 = sveor_u8_x(pg, a0, svld1_u8(pg, p));
        p += vl;
        n -= vl;
    }

    svuint8_t x0 = sveor_u8_x(pg, sveor_u8_x(pg, a0, a1), sveor_u8_x(pg, a2, a3));
    svuint8_t x1 = sveor_u8_x(pg, sveor_u8_x(pg, a4, a5), sveor_u8_x(pg, a6, a7));
    svuint8_t total = sveor_u8_x(pg, x0, x1);
    /* BCAX (SVE2 bitwise ternary) with zero operands preserves the value while
     * ensuring this backend genuinely executes an SVE2 instruction. */
    svuint8_t zero = svdup_u8(0);
    total = svbcax_u8(total, zero, zero);

    uint8_t lanes[256] = { 0 };
    svst1_u8(pg, lanes, total);
    uint64_t sink = 0;
    for (size_t i = 0; i + 8 <= vl; i += 8) {
        uint64_t word;
        memcpy(&word, lanes + i, sizeof(word));
        sink ^= word;
    }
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

uint64_t memcat_write_sve2(void *buf, size_t size, uint64_t seed)
{
    uint8_t *p = (uint8_t *)buf;
    size_t n = size;
    const svbool_t pg = svptrue_b8();
    const size_t vl = (size_t)svcntb();

    uint8_t block[16];
    for (size_t i = 0; i < 8; i++) {
        block[i] = (uint8_t)(seed >> (8u * i));
        block[8 + i] = (uint8_t)((~seed) >> (8u * i));
    }
    svuint8_t pattern = svld1rq_u8(pg, block);

    while (n >= 8 * vl) {
        svst1_u8(pg, p + 0 * vl, pattern);
        svst1_u8(pg, p + 1 * vl, pattern);
        svst1_u8(pg, p + 2 * vl, pattern);
        svst1_u8(pg, p + 3 * vl, pattern);
        svst1_u8(pg, p + 4 * vl, pattern);
        svst1_u8(pg, p + 5 * vl, pattern);
        svst1_u8(pg, p + 6 * vl, pattern);
        svst1_u8(pg, p + 7 * vl, pattern);
        p += 8 * vl;
        n -= 8 * vl;
    }
    while (n >= vl) {
        svst1_u8(pg, p, pattern);
        p += vl;
        n -= vl;
    }
    for (size_t i = 0; i < n; i++) {
        uint64_t word = ((i & 15u) < 8u) ? seed : ~seed;
        p[i] = (uint8_t)(word >> (8u * (i & 7u)));
    }
    memcat_keep(buf, size);
    return 0;
}

uint64_t memcat_copy_sve2(void *dst, const void *src, size_t size)
{
    uint8_t *MEMCAT_RESTRICT d = (uint8_t *)dst;
    const uint8_t *MEMCAT_RESTRICT s = (const uint8_t *)src;
    size_t n = size;
    const svbool_t pg = svptrue_b8();
    const size_t vl = (size_t)svcntb();

    while (n >= 8 * vl) {
        svuint8_t v0 = svld1_u8(pg, s + 0 * vl);
        svuint8_t v1 = svld1_u8(pg, s + 1 * vl);
        svuint8_t v2 = svld1_u8(pg, s + 2 * vl);
        svuint8_t v3 = svld1_u8(pg, s + 3 * vl);
        svuint8_t v4 = svld1_u8(pg, s + 4 * vl);
        svuint8_t v5 = svld1_u8(pg, s + 5 * vl);
        svuint8_t v6 = svld1_u8(pg, s + 6 * vl);
        svuint8_t v7 = svld1_u8(pg, s + 7 * vl);
        svst1_u8(pg, d + 0 * vl, v0);
        svst1_u8(pg, d + 1 * vl, v1);
        svst1_u8(pg, d + 2 * vl, v2);
        svst1_u8(pg, d + 3 * vl, v3);
        svst1_u8(pg, d + 4 * vl, v4);
        svst1_u8(pg, d + 5 * vl, v5);
        svst1_u8(pg, d + 6 * vl, v6);
        svst1_u8(pg, d + 7 * vl, v7);
        s += 8 * vl;
        d += 8 * vl;
        n -= 8 * vl;
    }
    while (n >= vl) {
        svuint8_t v = svld1_u8(pg, s);
        svst1_u8(pg, d, v);
        s += vl;
        d += vl;
        n -= vl;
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
typedef int memcat_kernels_sve2_unused_translation_unit;
#endif
