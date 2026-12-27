#include "memcat/feature.h"
#include "memcat/kernels.h"
#include "memcat/compiler.h"

#if MEMCAT_HAVE_AVX512
#include <immintrin.h>
#include <string.h>

uint64_t memcat_read_avx512(const void *buf, size_t size)
{
    const uint8_t *p = (const uint8_t *)buf;
    size_t n = size;
    __m512i a0 = _mm512_setzero_si512();
    __m512i a1 = _mm512_setzero_si512();
    __m512i a2 = _mm512_setzero_si512();
    __m512i a3 = _mm512_setzero_si512();
    __m512i a4 = _mm512_setzero_si512();
    __m512i a5 = _mm512_setzero_si512();
    __m512i a6 = _mm512_setzero_si512();
    __m512i a7 = _mm512_setzero_si512();

    while (n >= 512) {
        __m512i v0 = _mm512_loadu_si512((const void *)(p + 0));
        __m512i v1 = _mm512_loadu_si512((const void *)(p + 64));
        __m512i v2 = _mm512_loadu_si512((const void *)(p + 128));
        __m512i v3 = _mm512_loadu_si512((const void *)(p + 192));
        __m512i v4 = _mm512_loadu_si512((const void *)(p + 256));
        __m512i v5 = _mm512_loadu_si512((const void *)(p + 320));
        __m512i v6 = _mm512_loadu_si512((const void *)(p + 384));
        __m512i v7 = _mm512_loadu_si512((const void *)(p + 448));
        a0 = _mm512_xor_si512(a0, v0);
        a1 = _mm512_xor_si512(a1, v1);
        a2 = _mm512_xor_si512(a2, v2);
        a3 = _mm512_xor_si512(a3, v3);
        a4 = _mm512_xor_si512(a4, v4);
        a5 = _mm512_xor_si512(a5, v5);
        a6 = _mm512_xor_si512(a6, v6);
        a7 = _mm512_xor_si512(a7, v7);
        p += 512;
        n -= 512;
    }
    while (n >= 64) {
        a0 = _mm512_xor_si512(a0, _mm512_loadu_si512((const void *)p));
        p += 64;
        n -= 64;
    }
    __m512i x0 = _mm512_xor_si512(_mm512_xor_si512(a0, a1), _mm512_xor_si512(a2, a3));
    __m512i x1 = _mm512_xor_si512(_mm512_xor_si512(a4, a5), _mm512_xor_si512(a6, a7));
    __m512i total = _mm512_xor_si512(x0, x1);
    uint64_t lanes[8];
    _mm512_storeu_si512((void *)lanes, total);
    uint64_t sink = 0;
    for (int i = 0; i < 8; i++) {
        sink ^= lanes[i];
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

uint64_t memcat_write_avx512(void *buf, size_t size, uint64_t seed)
{
    uint8_t *p = (uint8_t *)buf;
    size_t n = size;
    __m512i pattern = _mm512_set_epi64((long long)(~seed), (long long)seed,
                                       (long long)(~seed), (long long)seed,
                                       (long long)(~seed), (long long)seed,
                                       (long long)(~seed), (long long)seed);

    while (n >= 512) {
        _mm512_storeu_si512((void *)(p + 0), pattern);
        _mm512_storeu_si512((void *)(p + 64), pattern);
        _mm512_storeu_si512((void *)(p + 128), pattern);
        _mm512_storeu_si512((void *)(p + 192), pattern);
        _mm512_storeu_si512((void *)(p + 256), pattern);
        _mm512_storeu_si512((void *)(p + 320), pattern);
        _mm512_storeu_si512((void *)(p + 384), pattern);
        _mm512_storeu_si512((void *)(p + 448), pattern);
        p += 512;
        n -= 512;
    }
    while (n >= 64) {
        _mm512_storeu_si512((void *)p, pattern);
        p += 64;
        n -= 64;
    }
    for (size_t i = 0; i < n; i++) {
        uint64_t word = ((i & 15u) < 8u) ? seed : ~seed;
        p[i] = (uint8_t)(word >> (8u * (i & 7u)));
    }
    memcat_keep(buf, size);
    return 0;
}

uint64_t memcat_copy_avx512(void *dst, const void *src, size_t size)
{
    uint8_t *MEMCAT_RESTRICT d = (uint8_t *)dst;
    const uint8_t *MEMCAT_RESTRICT s = (const uint8_t *)src;
    size_t n = size;

    while (n >= 512) {
        __m512i v0 = _mm512_loadu_si512((const void *)(s + 0));
        __m512i v1 = _mm512_loadu_si512((const void *)(s + 64));
        __m512i v2 = _mm512_loadu_si512((const void *)(s + 128));
        __m512i v3 = _mm512_loadu_si512((const void *)(s + 192));
        __m512i v4 = _mm512_loadu_si512((const void *)(s + 256));
        __m512i v5 = _mm512_loadu_si512((const void *)(s + 320));
        __m512i v6 = _mm512_loadu_si512((const void *)(s + 384));
        __m512i v7 = _mm512_loadu_si512((const void *)(s + 448));
        _mm512_storeu_si512((void *)(d + 0), v0);
        _mm512_storeu_si512((void *)(d + 64), v1);
        _mm512_storeu_si512((void *)(d + 128), v2);
        _mm512_storeu_si512((void *)(d + 192), v3);
        _mm512_storeu_si512((void *)(d + 256), v4);
        _mm512_storeu_si512((void *)(d + 320), v5);
        _mm512_storeu_si512((void *)(d + 384), v6);
        _mm512_storeu_si512((void *)(d + 448), v7);
        s += 512;
        d += 512;
        n -= 512;
    }
    while (n >= 64) {
        __m512i v = _mm512_loadu_si512((const void *)s);
        _mm512_storeu_si512((void *)d, v);
        s += 64;
        d += 64;
        n -= 64;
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
typedef int memcat_kernels_avx512_unused_translation_unit;
#endif
