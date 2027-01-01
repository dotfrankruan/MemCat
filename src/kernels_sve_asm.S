/*
 * MemCat optional AArch64 SVE / SVE2 assembly backends: sve-asm, sve2-asm.
 *
 * Built with -DMEMCAT_ENABLE_ASM=ON when the matching SVE / SVE2 intrinsics
 * backend is compiled; assembled with the same -march flags, selected with
 * --kernel sve-asm / sve2-asm and gated at run time exactly like sve / sve2.
 *
 * Both mirror the intrinsics kernels: runtime vector length (CNTB), eight
 * independent accumulators, 8 x VL bytes per main-loop iteration, then single
 * vectors, then the scalar read tail.  Only SVE2 adds anything: sve2-asm folds
 * the accumulators with EOR3 (SVE2 three-way XOR), so it genuinely executes an
 * SVE2 instruction; sve-asm contains no SVE2 instructions.
 *
 * write/copy finish the final partial vector with one WHILELO-predicated
 * store (or load+store), the idiomatic SVE tail; the bytes written are
 * identical to the intrinsics kernels' scalar tails.  The read tail stays
 * scalar because the checksum contract XORs trailing bytes unshifted.
 *
 * AAPCS64: only z0-z7, z16-z23 (caller-saved; z8-z15 hold callee-saved d8-d15
 * and are never touched), p0-p1 and x0-x11 are used.  No stack, no calls.
 */

#if defined(__APPLE__)
#define MC_SYM(name) _##name
#define MC_FUNC_BEGIN(name) .globl _##name; .p2align 5; _##name: MC_BTI_C
#define MC_FUNC_END(name)
#else
#define MC_SYM(name) name
#define MC_FUNC_BEGIN(name) .globl name; .type name, %function; .p2align 5; name: MC_BTI_C
#define MC_FUNC_END(name) .size name, .-name
#endif

/* Branch Target Identification landing pads when the toolchain builds with
 * -mbranch-protection (the kernels are called through function pointers). */
#if defined(__ARM_FEATURE_BTI_DEFAULT) && __ARM_FEATURE_BTI_DEFAULT
#define MC_BTI_C hint #34
#else
#define MC_BTI_C
#endif

.text

/*
 * Scalar read tail, shared by both backends: x2 = p, x3 = bytes left,
 * x0 = running sink.  Full 64-bit words, then single bytes (unshifted).
 */
#define MC_READ_TAIL                        \
    cmp     x3, #8;                         \
    b.lo    2f;                             \
1:  ldr     x4, [x2], #8;                   \
    eor     x0, x0, x4;                     \
    sub     x3, x3, #8;                     \
    cmp     x3, #8;                         \
    b.hs    1b;                             \
2:  cbz     x3, 4f;                         \
3:  ldrb    w4, [x2], #1;                   \
    eor     x0, x0, x4;                     \
    subs    x3, x3, #1;                     \
    b.ne    3b;                             \
4:

/*
 * Main read loops (identical for sve-asm and sve2-asm).
 * In: x0 = buf, x1 = size.  Out: z0 = XOR of all full vectors (not yet
 * folded across accumulators for SVE2), x2 = p, x3 = bytes left.
 */
#define MC_SVE_READ_LOOPS                   \
    ptrue   p0.b;                           \
    cntb    x9;                  /* VL */   \
    lsl     x10, x9, #3;         /* 8 VL */ \
    mov     x2, x0;                         \
    mov     x3, x1;                         \
    mov     z0.d, #0;                       \
    mov     z1.d, #0;                       \
    mov     z2.d, #0;                       \
    mov     z3.d, #0;                       \
    mov     z4.d, #0;                       \
    mov     z5.d, #0;                       \
    mov     z6.d, #0;                       \
    mov     z7.d, #0;                       \
    cmp     x3, x10;                        \
    b.lo    20f;                            \
10: ld1b    {z16.b}, p0/z, [x2];            \
    ld1b    {z17.b}, p0/z, [x2, #1, mul vl];\
    ld1b    {z18.b}, p0/z, [x2, #2, mul vl];\
    ld1b    {z19.b}, p0/z, [x2, #3, mul vl];\
    ld1b    {z20.b}, p0/z, [x2, #4, mul vl];\
    ld1b    {z21.b}, p0/z, [x2, #5, mul vl];\
    ld1b    {z22.b}, p0/z, [x2, #6, mul vl];\
    ld1b    {z23.b}, p0/z, [x2, #7, mul vl];\
    eor     z0.d, z0.d, z16.d;              \
    eor     z1.d, z1.d, z17.d;              \
    eor     z2.d, z2.d, z18.d;              \
    eor     z3.d, z3.d, z19.d;              \
    eor     z4.d, z4.d, z20.d;              \
    eor     z5.d, z5.d, z21.d;              \
    eor     z6.d, z6.d, z22.d;              \
    eor     z7.d, z7.d, z23.d;              \
    add     x2, x2, x10;                    \
    sub     x3, x3, x10;                    \
    cmp     x3, x10;                        \
    b.hs    10b;                            \
20: cmp     x3, x9;                         \
    b.lo    30f;                            \
21: ld1b    {z16.b}, p0/z, [x2];            \
    eor     z0.d, z0.d, z16.d;              \
    add     x2, x2, x9;                     \
    sub     x3, x3, x9;                     \
    cmp     x3, x9;                         \
    b.hs    21b;                            \
30:

/*
 * write: x0 = buf, x1 = size, x2 = seed.  Pattern z0 = { seed, ~seed, ... }
 * (ZIP1 of two splats).  The final partial vector starts at a 16-byte block
 * boundary (VL is a multiple of 16), so the predicated store keeps the phase.
 */
#define MC_SVE_WRITE                        \
    ptrue   p0.b;                           \
    cntb    x9;                             \
    lsl     x10, x9, #3;                    \
    mvn     x4, x2;                         \
    mov     z16.d, x2;                      \
    mov     z17.d, x4;                      \
    zip1    z0.d, z16.d, z17.d;             \
    mov     x2, x0;                         \
    mov     x3, x1;                         \
    cmp     x3, x10;                        \
    b.lo    20f;                            \
10: st1b    {z0.b}, p0, [x2];               \
    st1b    {z0.b}, p0, [x2, #1, mul vl];   \
    st1b    {z0.b}, p0, [x2, #2, mul vl];   \
    st1b    {z0.b}, p0, [x2, #3, mul vl];   \
    st1b    {z0.b}, p0, [x2, #4, mul vl];   \
    st1b    {z0.b}, p0, [x2, #5, mul vl];   \
    st1b    {z0.b}, p0, [x2, #6, mul vl];   \
    st1b    {z0.b}, p0, [x2, #7, mul vl];   \
    add     x2, x2, x10;                    \
    sub     x3, x3, x10;                    \
    cmp     x3, x10;                        \
    b.hs    10b;                            \
20: cmp     x3, x9;                         \
    b.lo    30f;                            \
21: st1b    {z0.b}, p0, [x2];               \
    add     x2, x2, x9;                     \
    sub     x3, x3, x9;                     \
    cmp     x3, x9;                         \
    b.hs    21b;                            \
30: whilelo p1.b, xzr, x3;                  \
    st1b    {z0.b}, p1, [x2];               \
    mov     x0, #0;                         \
    ret

/* copy: x0 = dst, x1 = src, x2 = size. */
#define MC_SVE_COPY                         \
    ptrue   p0.b;                           \
    cntb    x9;                             \
    lsl     x10, x9, #3;                    \
    mov     x3, x2;                         \
    cmp     x3, x10;                        \
    b.lo    20f;                            \
10: ld1b    {z16.b}, p0/z, [x1];            \
    ld1b    {z17.b}, p0/z, [x1, #1, mul vl];\
    ld1b    {z18.b}, p0/z, [x1, #2, mul vl];\
    ld1b    {z19.b}, p0/z, [x1, #3, mul vl];\
    ld1b    {z20.b}, p0/z, [x1, #4, mul vl];\
    ld1b    {z21.b}, p0/z, [x1, #5, mul vl];\
    ld1b    {z22.b}, p0/z, [x1, #6, mul vl];\
    ld1b    {z23.b}, p0/z, [x1, #7, mul vl];\
    st1b    {z16.b}, p0, [x0];              \
    st1b    {z17.b}, p0, [x0, #1, mul vl];  \
    st1b    {z18.b}, p0, [x0, #2, mul vl];  \
    st1b    {z19.b}, p0, [x0, #3, mul vl];  \
    st1b    {z20.b}, p0, [x0, #4, mul vl];  \
    st1b    {z21.b}, p0, [x0, #5, mul vl];  \
    st1b    {z22.b}, p0, [x0, #6, mul vl];  \
    st1b    {z23.b}, p0, [x0, #7, mul vl];  \
    add     x1, x1, x10;                    \
    add     x0, x0, x10;                    \
    sub     x3, x3, x10;                    \
    cmp     x3, x10;                        \
    b.hs    10b;                            \
20: cmp     x3, x9;                         \
    b.lo    30f;                            \
21: ld1b    {z16.b}, p0/z, [x1];            \
    st1b    {z16.b}, p0, [x0];              \
    add     x1, x1, x9;                     \
    add     x0, x0, x9;                     \
    sub     x3, x3, x9;                     \
    cmp     x3, x9;                         \
    b.hs    21b;                            \
30: whilelo p1.b, xzr, x3;                  \
    ld1b    {z16.b}, p1/z, [x1];            \
    st1b    {z16.b}, p1, [x0];              \
    mov     x0, #0;                         \
    ret

#if MEMCAT_HAVE_SVE_ASM
/* uint64_t memcat_read_sve_asm(const void *buf, size_t size) */
MC_FUNC_BEGIN(memcat_read_sve_asm)
    MC_SVE_READ_LOOPS
    eor     z0.d, z0.d, z1.d
    eor     z2.d, z2.d, z3.d
    eor     z4.d, z4.d, z5.d
    eor     z6.d, z6.d, z7.d
    eor     z0.d, z0.d, z2.d
    eor     z4.d, z4.d, z6.d
    eor     z0.d, z0.d, z4.d
    eorv    d0, p0, z0.d            /* XOR of all 64-bit lanes */
    fmov    x0, d0
    MC_READ_TAIL
    ret
MC_FUNC_END(memcat_read_sve_asm)

/* uint64_t memcat_write_sve_asm(void *buf, size_t size, uint64_t seed) */
MC_FUNC_BEGIN(memcat_write_sve_asm)
    MC_SVE_WRITE
MC_FUNC_END(memcat_write_sve_asm)

/* uint64_t memcat_copy_sve_asm(void *dst, const void *src, size_t size) */
MC_FUNC_BEGIN(memcat_copy_sve_asm)
    MC_SVE_COPY
MC_FUNC_END(memcat_copy_sve_asm)
#endif /* MEMCAT_HAVE_SVE_ASM */

#if MEMCAT_HAVE_SVE2_ASM
/* uint64_t memcat_read_sve2_asm(const void *buf, size_t size) */
MC_FUNC_BEGIN(memcat_read_sve2_asm)
    MC_SVE_READ_LOOPS
    /* SVE2 EOR3 folds three vectors per instruction: 8 -> 1 in 4 steps. */
    eor3    z0.d, z0.d, z1.d, z2.d
    eor3    z3.d, z3.d, z4.d, z5.d
    eor3    z6.d, z6.d, z7.d, z0.d
    eor     z0.d, z6.d, z3.d
    eorv    d0, p0, z0.d
    fmov    x0, d0
    MC_READ_TAIL
    ret
MC_FUNC_END(memcat_read_sve2_asm)

/* uint64_t memcat_write_sve2_asm(void *buf, size_t size, uint64_t seed) */
MC_FUNC_BEGIN(memcat_write_sve2_asm)
    MC_SVE_WRITE
MC_FUNC_END(memcat_write_sve2_asm)

/* uint64_t memcat_copy_sve2_asm(void *dst, const void *src, size_t size) */
MC_FUNC_BEGIN(memcat_copy_sve2_asm)
    MC_SVE_COPY
MC_FUNC_END(memcat_copy_sve2_asm)
#endif /* MEMCAT_HAVE_SVE2_ASM */

#if defined(__APPLE__)
.subsections_via_symbols
#else
.section .note.GNU-stack,"",%progbits
#if defined(__ARM_FEATURE_BTI_DEFAULT) && __ARM_FEATURE_BTI_DEFAULT
/* GNU property note: GNU_PROPERTY_AARCH64_FEATURE_1_AND with BTI (bit 0);
 * PAC (bit 1) is also set when return addresses are signed elsewhere, since
 * these leaf functions never spill x30. */
.section .note.gnu.property,"a"
.p2align 3
.long 4
.long 16
.long 5
.asciz "GNU"
.long 0xc0000000
.long 4
#if defined(__ARM_FEATURE_PAC_DEFAULT) && __ARM_FEATURE_PAC_DEFAULT
.long 3
#else
.long 1
#endif
.p2align 3
#endif
#endif
