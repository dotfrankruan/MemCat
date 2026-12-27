#include "memcat/feature.h"
#include "memcat/kernels.h"
#include "memcat/compiler.h"

#if MEMCAT_HAVE_VSX
#include <altivec.h>
#include <stdint.h>
#include <string.h>

static inline uint64_t vsx_load_le64(const uint8_t *p)
{
    uint64_t value = 0;
    for (unsigned i = 0; i < 8; i++) {
        value |= (uint64_t)p[i] << (8u * i);
    }
    return value;
}

uint64_t memcat_read_vsx(const void *buf, size_t size)
{
    const uint8_t *p = (const uint8_t *)buf;
    size_t n = size;
    vector unsigned char a0 = vec_splats((unsigned char)0);
    vector unsigned char a1 = a0;
    vector unsigned char a2 = a0;
    vector unsigned char a3 = a0;
    vector unsigned char a4 = a0;
    vector unsigned char a5 = a0;
    vector unsigned char a6 = a0;
    vector unsigned char a7 = a0;

    while (n >= 128) {
        vector unsigned char v0 = vec_xl(0, (const unsigned char *)(const void *)(p + 0));
        vector unsigned char v1 = vec_xl(0, (const unsigned char *)(const void *)(p + 16));
        vector unsigned char v2 = vec_xl(0, (const unsigned char *)(const void *)(p + 32));
        vector unsigned char v3 = vec_xl(0, (const unsigned char *)(const void *)(p + 48));
        vector unsigned char v4 = vec_xl(0, (const unsigned char *)(const void *)(p + 64));
        vector unsigned char v5 = vec_xl(0, (const unsigned char *)(const void *)(p + 80));
        vector unsigned char v6 = vec_xl(0, (const unsigned char *)(const void *)(p + 96));
        vector unsigned char v7 = vec_xl(0, (const unsigned char *)(const void *)(p + 112));
        a0 = vec_xor(a0, v0);
        a1 = vec_xor(a1, v1);
        a2 = vec_xor(a2, v2);
        a3 = vec_xor(a3, v3);
        a4 = vec_xor(a4, v4);
        a5 = vec_xor(a5, v5);
        a6 = vec_xor(a6, v6);
        a7 = vec_xor(a7, v7);
        p += 128;
        n -= 128;
    }
    while (n >= 16) {
        a0 = vec_xor(a0, vec_xl(0, (const unsigned char *)(const void *)p));
        p += 16;
        n -= 16;
    }
    vector unsigned char x0 = vec_xor(vec_xor(a0, a1), vec_xor(a2, a3));
    vector unsigned char x1 = vec_xor(vec_xor(a4, a5), vec_xor(a6, a7));
    vector unsigned char total = vec_xor(x0, x1);
    uint64_t lanes[2];
    vec_xst(total, 0, (unsigned char *)(void *)lanes);
    uint64_t sink = lanes[0] ^ lanes[1];
    if (n >= 8) {
        sink ^= vsx_load_le64(p);
        p += 8;
        n -= 8;
    }
    while (n > 0) {
        sink ^= (uint64_t)(*p++);
        n--;
    }
    return sink;
}

uint64_t memcat_write_vsx(void *buf, size_t size, uint64_t seed)
{
    uint8_t *p = (uint8_t *)buf;
    size_t n = size;
    vector unsigned long long pat_words = { seed, ~seed };
    vector unsigned char pattern = (vector unsigned char)pat_words;

    while (n >= 128) {
        vec_xst(pattern, 0, (unsigned char *)(void *)(p + 0));
        vec_xst(pattern, 0, (unsigned char *)(void *)(p + 16));
        vec_xst(pattern, 0, (unsigned char *)(void *)(p + 32));
        vec_xst(pattern, 0, (unsigned char *)(void *)(p + 48));
        vec_xst(pattern, 0, (unsigned char *)(void *)(p + 64));
        vec_xst(pattern, 0, (unsigned char *)(void *)(p + 80));
        vec_xst(pattern, 0, (unsigned char *)(void *)(p + 96));
        vec_xst(pattern, 0, (unsigned char *)(void *)(p + 112));
        p += 128;
        n -= 128;
    }
    while (n >= 16) {
        vec_xst(pattern, 0, (unsigned char *)(void *)p);
        p += 16;
        n -= 16;
    }
    for (size_t i = 0; i < n; i++) {
        uint64_t word = (i < 8) ? seed : ~seed;
        p[i] = (uint8_t)(word >> (8u * (i & 7u)));
    }
    memcat_keep(buf, size);
    return 0;
}

uint64_t memcat_copy_vsx(void *dst, const void *src, size_t size)
{
    uint8_t *MEMCAT_RESTRICT d = (uint8_t *)dst;
    const uint8_t *MEMCAT_RESTRICT s = (const uint8_t *)src;
    size_t n = size;

    while (n >= 128) {
        vector unsigned char v0 = vec_xl(0, (const unsigned char *)(const void *)(s + 0));
        vector unsigned char v1 = vec_xl(0, (const unsigned char *)(const void *)(s + 16));
        vector unsigned char v2 = vec_xl(0, (const unsigned char *)(const void *)(s + 32));
        vector unsigned char v3 = vec_xl(0, (const unsigned char *)(const void *)(s + 48));
        vector unsigned char v4 = vec_xl(0, (const unsigned char *)(const void *)(s + 64));
        vector unsigned char v5 = vec_xl(0, (const unsigned char *)(const void *)(s + 80));
        vector unsigned char v6 = vec_xl(0, (const unsigned char *)(const void *)(s + 96));
        vector unsigned char v7 = vec_xl(0, (const unsigned char *)(const void *)(s + 112));
        vec_xst(v0, 0, (unsigned char *)(void *)(d + 0));
        vec_xst(v1, 0, (unsigned char *)(void *)(d + 16));
        vec_xst(v2, 0, (unsigned char *)(void *)(d + 32));
        vec_xst(v3, 0, (unsigned char *)(void *)(d + 48));
        vec_xst(v4, 0, (unsigned char *)(void *)(d + 64));
        vec_xst(v5, 0, (unsigned char *)(void *)(d + 80));
        vec_xst(v6, 0, (unsigned char *)(void *)(d + 96));
        vec_xst(v7, 0, (unsigned char *)(void *)(d + 112));
        s += 128;
        d += 128;
        n -= 128;
    }
    while (n >= 16) {
        vector unsigned char v = vec_xl(0, (const unsigned char *)(const void *)s);
        vec_xst(v, 0, (unsigned char *)(void *)d);
        s += 16;
        d += 16;
        n -= 16;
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
typedef int memcat_kernels_vsx_unused_translation_unit;
#endif
