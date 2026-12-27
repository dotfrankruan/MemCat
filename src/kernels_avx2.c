#include "memcat/feature.h"
#include "memcat/kernels.h"
#include "memcat/compiler.h"

#if MEMCAT_HAVE_AVX2
#include <immintrin.h>
#include <string.h>

uint64_t memcat_read_avx2(const void *buf, size_t size)
{
    const uint8_t *p = (const uint8_t *)buf;
    size_t n = size;
    __m256i a0 = _mm256_setzero_si256();
    __m256i a1 = _mm256_setzero_si256();
    __m256i a2 = _mm256_setzero_si256();
    __m256i a3 = _mm256_setzero_si256();
    __m256i a4 = _mm256_setzero_si256();
    __m256i a5 = _mm256_setzero_si256();
    __m256i a6 = _mm256_setzero_si256();
    __m256i a7 = _mm256_setzero_si256();

    while (n >= 256) {
        __m256i v0 = _mm256_loadu_si256((const __m256i *)(const void *)(p + 0));
        __m256i v1 = _mm256_loadu_si256((const __m256i *)(const void *)(p + 32));
        __m256i v2 = _mm256_loadu_si256((const __m256i *)(const void *)(p + 64));
        __m256i v3 = _mm256_loadu_si256((const __m256i *)(const void *)(p + 96));
        __m256i v4 = _mm256_loadu_si256((const __m256i *)(const void *)(p + 128));
        __m256i v5 = _mm256_loadu_si256((const __m256i *)(const void *)(p + 160));
        __m256i v6 = _mm256_loadu_si256((const __m256i *)(const void *)(p + 192));
        __m256i v7 = _mm256_loadu_si256((const __m256i *)(const void *)(p + 224));
        a0 = _mm256_xor_si256(a0, v0);
        a1 = _mm256_xor_si256(a1, v1);
        a2 = _mm256_xor_si256(a2, v2);
        a3 = _mm256_xor_si256(a3, v3);
        a4 = _mm256_xor_si256(a4, v4);
        a5 = _mm256_xor_si256(a5, v5);
        a6 = _mm256_xor_si256(a6, v6);
        a7 = _mm256_xor_si256(a7, v7);
        p += 256;
        n -= 256;
    }
    while (n >= 32) {
        a0 = _mm256_xor_si256(a0, _mm256_loadu_si256((const __m256i *)(const void *)p));
        p += 32;
        n -= 32;
    }
    __m256i x0 = _mm256_xor_si256(_mm256_xor_si256(a0, a1), _mm256_xor_si256(a2, a3));
    __m256i x1 = _mm256_xor_si256(_mm256_xor_si256(a4, a5), _mm256_xor_si256(a6, a7));
    __m256i total = _mm256_xor_si256(x0, x1);
    __m128i folded = _mm_xor_si128(_mm256_castsi256_si128(total),
                                   _mm256_extracti128_si256(total, 1));
    uint64_t sink = (uint64_t)_mm_cvtsi128_si64(folded) ^
                    (uint64_t)_mm_cvtsi128_si64(_mm_unpackhi_epi64(folded, folded));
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

uint64_t memcat_write_avx2(void *buf, size_t size, uint64_t seed)
{
    uint8_t *p = (uint8_t *)buf;
    size_t n = size;
    __m256i pattern = _mm256_set_epi64x((long long)(~seed), (long long)seed,
                                        (long long)(~seed), (long long)seed);

    while (n >= 256) {
        _mm256_storeu_si256((__m256i *)(void *)(p + 0), pattern);
        _mm256_storeu_si256((__m256i *)(void *)(p + 32), pattern);
        _mm256_storeu_si256((__m256i *)(void *)(p + 64), pattern);
        _mm256_storeu_si256((__m256i *)(void *)(p + 96), pattern);
        _mm256_storeu_si256((__m256i *)(void *)(p + 128), pattern);
        _mm256_storeu_si256((__m256i *)(void *)(p + 160), pattern);
        _mm256_storeu_si256((__m256i *)(void *)(p + 192), pattern);
        _mm256_storeu_si256((__m256i *)(void *)(p + 224), pattern);
        p += 256;
        n -= 256;
    }
    while (n >= 32) {
        _mm256_storeu_si256((__m256i *)(void *)p, pattern);
        p += 32;
        n -= 32;
    }
    while (n >= 16) {
        _mm_storeu_si128((__m128i *)(void *)p, _mm256_castsi256_si128(pattern));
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

uint64_t memcat_copy_avx2(void *dst, const void *src, size_t size)
{
    uint8_t *MEMCAT_RESTRICT d = (uint8_t *)dst;
    const uint8_t *MEMCAT_RESTRICT s = (const uint8_t *)src;
    size_t n = size;

    while (n >= 256) {
        __m256i v0 = _mm256_loadu_si256((const __m256i *)(const void *)(s + 0));
        __m256i v1 = _mm256_loadu_si256((const __m256i *)(const void *)(s + 32));
        __m256i v2 = _mm256_loadu_si256((const __m256i *)(const void *)(s + 64));
        __m256i v3 = _mm256_loadu_si256((const __m256i *)(const void *)(s + 96));
        __m256i v4 = _mm256_loadu_si256((const __m256i *)(const void *)(s + 128));
        __m256i v5 = _mm256_loadu_si256((const __m256i *)(const void *)(s + 160));
        __m256i v6 = _mm256_loadu_si256((const __m256i *)(const void *)(s + 192));
        __m256i v7 = _mm256_loadu_si256((const __m256i *)(const void *)(s + 224));
        _mm256_storeu_si256((__m256i *)(void *)(d + 0), v0);
        _mm256_storeu_si256((__m256i *)(void *)(d + 32), v1);
        _mm256_storeu_si256((__m256i *)(void *)(d + 64), v2);
        _mm256_storeu_si256((__m256i *)(void *)(d + 96), v3);
        _mm256_storeu_si256((__m256i *)(void *)(d + 128), v4);
        _mm256_storeu_si256((__m256i *)(void *)(d + 160), v5);
        _mm256_storeu_si256((__m256i *)(void *)(d + 192), v6);
        _mm256_storeu_si256((__m256i *)(void *)(d + 224), v7);
        s += 256;
        d += 256;
        n -= 256;
    }
    while (n >= 32) {
        __m256i v = _mm256_loadu_si256((const __m256i *)(const void *)s);
        _mm256_storeu_si256((__m256i *)(void *)d, v);
        s += 32;
        d += 32;
        n -= 32;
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
typedef int memcat_kernels_avx2_unused_translation_unit;
#endif
