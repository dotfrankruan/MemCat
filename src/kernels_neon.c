#include "memcat/feature.h"
#include "memcat/kernels.h"

#if MEMCAT_HAVE_NEON || defined(__ARM_NEON) || defined(__aarch64__)

#include <arm_neon.h>
#include <string.h>

/*
 * NEON read kernel.
 *
 * Eight independent 128-bit XOR accumulators are fed by eight 16-byte loads
 * per iteration (128 bytes = one iteration).  Independent chains hide the
 * ALU latency and let the core issue multiple loads per cycle.  XOR is used
 * instead of addition because it is a single-cycle, low-latency operation
 * that cannot saturate on carries.
 */
uint64_t memcat_read_neon(const void *buf, size_t size)
{
    const uint8_t *p = (const uint8_t *)buf;
    size_t remaining = size;

    uint8x16_t acc0 = vdupq_n_u8(0);
    uint8x16_t acc1 = vdupq_n_u8(0);
    uint8x16_t acc2 = vdupq_n_u8(0);
    uint8x16_t acc3 = vdupq_n_u8(0);
    uint8x16_t acc4 = vdupq_n_u8(0);
    uint8x16_t acc5 = vdupq_n_u8(0);
    uint8x16_t acc6 = vdupq_n_u8(0);
    uint8x16_t acc7 = vdupq_n_u8(0);

    while (remaining >= 128) {
        uint8x16_t v0 = vld1q_u8(p + 0);
        uint8x16_t v1 = vld1q_u8(p + 16);
        uint8x16_t v2 = vld1q_u8(p + 32);
        uint8x16_t v3 = vld1q_u8(p + 48);
        uint8x16_t v4 = vld1q_u8(p + 64);
        uint8x16_t v5 = vld1q_u8(p + 80);
        uint8x16_t v6 = vld1q_u8(p + 96);
        uint8x16_t v7 = vld1q_u8(p + 112);
        acc0 = veorq_u8(acc0, v0);
        acc1 = veorq_u8(acc1, v1);
        acc2 = veorq_u8(acc2, v2);
        acc3 = veorq_u8(acc3, v3);
        acc4 = veorq_u8(acc4, v4);
        acc5 = veorq_u8(acc5, v5);
        acc6 = veorq_u8(acc6, v6);
        acc7 = veorq_u8(acc7, v7);
        p += 128;
        remaining -= 128;
    }

    while (remaining >= 16) {
        acc0 = veorq_u8(acc0, vld1q_u8(p));
        p += 16;
        remaining -= 16;
    }

    uint8x16_t folded = veorq_u8(
        veorq_u8(veorq_u8(acc0, acc1), veorq_u8(acc2, acc3)),
        veorq_u8(veorq_u8(acc4, acc5), veorq_u8(acc6, acc7)));
    uint64x2_t lanes = vreinterpretq_u64_u8(folded);
    uint64_t sink = vgetq_lane_u64(lanes, 0) ^ vgetq_lane_u64(lanes, 1);
    if (remaining >= 8) {
        uint64_t tail;
        memcpy(&tail, p, sizeof(tail));
        sink ^= tail;
        p += 8;
        remaining -= 8;
    }
    while (remaining > 0) {
        sink ^= (uint64_t)(*p++);
        remaining--;
    }
    return sink;
}

/*
 * NEON write kernel.  The 16-byte pattern { seed, ~seed } is built from a
 * runtime argument, so the compiler cannot recognise the loop as a memset or
 * bzero and replace it with a library call or DC ZVA.  Eight 16-byte stores
 * are issued per iteration (128 bytes).
 */
uint64_t memcat_write_neon(void *buf, size_t size, uint64_t seed)
{
    uint8_t *p = (uint8_t *)buf;
    size_t remaining = size;
    uint64x2_t pattern = vcombine_u64(vdup_n_u64(seed), vdup_n_u64(~seed));

    while (remaining >= 128) {
        vst1q_u64((uint64_t *)(void *)(p + 0), pattern);
        vst1q_u64((uint64_t *)(void *)(p + 16), pattern);
        vst1q_u64((uint64_t *)(void *)(p + 32), pattern);
        vst1q_u64((uint64_t *)(void *)(p + 48), pattern);
        vst1q_u64((uint64_t *)(void *)(p + 64), pattern);
        vst1q_u64((uint64_t *)(void *)(p + 80), pattern);
        vst1q_u64((uint64_t *)(void *)(p + 96), pattern);
        vst1q_u64((uint64_t *)(void *)(p + 112), pattern);
        p += 128;
        remaining -= 128;
    }

    while (remaining >= 16) {
        vst1q_u64((uint64_t *)(void *)(p), pattern);
        p += 16;
        remaining -= 16;
    }

    for (size_t i = 0; i < remaining; i++) {
        uint64_t word = (i < 8) ? seed : ~seed;
        p[i] = (uint8_t)(word >> (8u * (i & 7u)));
    }

    memcat_keep(buf, size);
    return 0;
}

/*
 * NEON copy kernel.  Eight 16-byte loads are issued before the eight stores,
 * giving the load/store units a full 128-byte block of independent work.
 */
uint64_t memcat_copy_neon(void *dst, const void *src, size_t size)
{
    uint8_t *restrict d = (uint8_t *)dst;
    const uint8_t *restrict s = (const uint8_t *)src;
    size_t remaining = size;

    while (remaining >= 128) {
        uint8x16_t v0 = vld1q_u8(s + 0);
        uint8x16_t v1 = vld1q_u8(s + 16);
        uint8x16_t v2 = vld1q_u8(s + 32);
        uint8x16_t v3 = vld1q_u8(s + 48);
        uint8x16_t v4 = vld1q_u8(s + 64);
        uint8x16_t v5 = vld1q_u8(s + 80);
        uint8x16_t v6 = vld1q_u8(s + 96);
        uint8x16_t v7 = vld1q_u8(s + 112);
        vst1q_u8(d + 0, v0);
        vst1q_u8(d + 16, v1);
        vst1q_u8(d + 32, v2);
        vst1q_u8(d + 48, v3);
        vst1q_u8(d + 64, v4);
        vst1q_u8(d + 80, v5);
        vst1q_u8(d + 96, v6);
        vst1q_u8(d + 112, v7);
        s += 128;
        d += 128;
        remaining -= 128;
    }

    while (remaining >= 16) {
        vst1q_u8(d, vld1q_u8(s));
        s += 16;
        d += 16;
        remaining -= 16;
    }

    while (remaining > 0) {
        *d++ = *s++;
        remaining--;
    }

    memcat_keep(dst, size);
    memcat_keep(src, size);
    return 0;
}

#else
typedef int memcat_kernels_neon_unused_translation_unit;
#endif
