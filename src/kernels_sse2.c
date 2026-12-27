#include "memcat/feature.h"
#include "memcat/kernels.h"
#include "memcat/compiler.h"

#if MEMCAT_HAVE_SSE2
#include <emmintrin.h>
#include <string.h>

uint64_t memcat_read_sse2(const void *buf, size_t size)
{
    const uint8_t *p = (const uint8_t *)buf;
    size_t n = size;
    __m128i a0 = _mm_setzero_si128();
    __m128i a1 = _mm_setzero_si128();
    __m128i a2 = _mm_setzero_si128();
    __m128i a3 = _mm_setzero_si128();
    __m128i a4 = _mm_setzero_si128();
    __m128i a5 = _mm_setzero_si128();
    __m128i a6 = _mm_setzero_si128();
    __m128i a7 = _mm_setzero_si128();

    while (n >= 128) {
        __m128i v0 = _mm_loadu_si128((const __m128i *)(const void *)(p + 0));
        __m128i v1 = _mm_loadu_si128((const __m128i *)(const void *)(p + 16));
        __m128i v2 = _mm_loadu_si128((const __m128i *)(const void *)(p + 32));
        __m128i v3 = _mm_loadu_si128((const __m128i *)(const void *)(p + 48));
        __m128i v4 = _mm_loadu_si128((const __m128i *)(const void *)(p + 64));
        __m128i v5 = _mm_loadu_si128((const __m128i *)(const void *)(p + 80));
        __m128i v6 = _mm_loadu_si128((const __m128i *)(const void *)(p + 96));
        __m128i v7 = _mm_loadu_si128((const __m128i *)(const void *)(p + 112));
        a0 = _mm_xor_si128(a0, v0);
        a1 = _mm_xor_si128(a1, v1);
        a2 = _mm_xor_si128(a2, v2);
        a3 = _mm_xor_si128(a3, v3);
        a4 = _mm_xor_si128(a4, v4);
        a5 = _mm_xor_si128(a5, v5);
        a6 = _mm_xor_si128(a6, v6);
        a7 = _mm_xor_si128(a7, v7);
        p += 128;
        n -= 128;
    }
    while (n >= 16) {
        a0 = _mm_xor_si128(a0, _mm_loadu_si128((const __m128i *)(const void *)p));
        p += 16;
        n -= 16;
    }
    __m128i x0 = _mm_xor_si128(_mm_xor_si128(a0, a1), _mm_xor_si128(a2, a3));
    __m128i x1 = _mm_xor_si128(_mm_xor_si128(a4, a5), _mm_xor_si128(a6, a7));
    __m128i total = _mm_xor_si128(x0, x1);
    uint64_t lo = (uint64_t)_mm_cvtsi128_si64(total);
    uint64_t hi = (uint64_t)_mm_cvtsi128_si64(_mm_unpackhi_epi64(total, total));
    uint64_t sink = lo ^ hi;
    if (n >= 8) {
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

uint64_t memcat_write_sse2(void *buf, size_t size, uint64_t seed)
{
    uint8_t *p = (uint8_t *)buf;
    size_t n = size;
    __m128i pattern = _mm_set_epi64x((long long)(~seed), (long long)seed);

    while (n >= 128) {
        _mm_storeu_si128((__m128i *)(void *)(p + 0), pattern);
        _mm_storeu_si128((__m128i *)(void *)(p + 16), pattern);
        _mm_storeu_si128((__m128i *)(void *)(p + 32), pattern);
        _mm_storeu_si128((__m128i *)(void *)(p + 48), pattern);
        _mm_storeu_si128((__m128i *)(void *)(p + 64), pattern);
        _mm_storeu_si128((__m128i *)(void *)(p + 80), pattern);
        _mm_storeu_si128((__m128i *)(void *)(p + 96), pattern);
        _mm_storeu_si128((__m128i *)(void *)(p + 112), pattern);
        p += 128;
        n -= 128;
    }
    while (n >= 16) {
        _mm_storeu_si128((__m128i *)(void *)p, pattern);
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

uint64_t memcat_copy_sse2(void *dst, const void *src, size_t size)
{
    uint8_t *MEMCAT_RESTRICT d = (uint8_t *)dst;
    const uint8_t *MEMCAT_RESTRICT s = (const uint8_t *)src;
    size_t n = size;

    while (n >= 128) {
        __m128i v0 = _mm_loadu_si128((const __m128i *)(const void *)(s + 0));
        __m128i v1 = _mm_loadu_si128((const __m128i *)(const void *)(s + 16));
        __m128i v2 = _mm_loadu_si128((const __m128i *)(const void *)(s + 32));
        __m128i v3 = _mm_loadu_si128((const __m128i *)(const void *)(s + 48));
        __m128i v4 = _mm_loadu_si128((const __m128i *)(const void *)(s + 64));
        __m128i v5 = _mm_loadu_si128((const __m128i *)(const void *)(s + 80));
        __m128i v6 = _mm_loadu_si128((const __m128i *)(const void *)(s + 96));
        __m128i v7 = _mm_loadu_si128((const __m128i *)(const void *)(s + 112));
        _mm_storeu_si128((__m128i *)(void *)(d + 0), v0);
        _mm_storeu_si128((__m128i *)(void *)(d + 16), v1);
        _mm_storeu_si128((__m128i *)(void *)(d + 32), v2);
        _mm_storeu_si128((__m128i *)(void *)(d + 48), v3);
        _mm_storeu_si128((__m128i *)(void *)(d + 64), v4);
        _mm_storeu_si128((__m128i *)(void *)(d + 80), v5);
        _mm_storeu_si128((__m128i *)(void *)(d + 96), v6);
        _mm_storeu_si128((__m128i *)(void *)(d + 112), v7);
        s += 128;
        d += 128;
        n -= 128;
    }
    while (n >= 16) {
        __m128i v = _mm_loadu_si128((const __m128i *)(const void *)s);
        _mm_storeu_si128((__m128i *)(void *)d, v);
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
typedef int memcat_kernels_sse2_unused_translation_unit;
#endif
