/*
 * MemCat optional AArch64 assembly backend.
 *
 * Built only when -DMEMCAT_ENABLE_ASM=ON on an AArch64 target and selected
 * explicitly at run time with --kernel asm.
 *
 * AAPCS64 register usage:
 *   x0-x7, x9-x15   caller-saved (arguments, temporaries)
 *   v0-v7, v16-v31  caller-saved SIMD registers (v8-v15 are callee-saved and
 *                   deliberately never touched)
 *
 * The loops mirror the NEON intrinsics kernels: 128 bytes per iteration using
 * 128-bit loads/stores.  No barrier is placed inside a hot loop; stores are
 * ordered by normal same-thread memory ordering and thread completion is
 * synchronized by the caller (pthread join / atomic release-acquire).
 */

#if defined(__APPLE__)
#define MC_SYM(name) _##name
#define MC_DECL(name) .globl MC_SYM(name)
#define MC_END(name)
#else
#define MC_SYM(name) name
#define MC_DECL(name) .globl name; .type name, %function
#define MC_END(name) .size name, .-name
#endif

.text

/* ------------------------------------------------------------------------- */
/* uint64_t memcat_read_asm(const void *buf, size_t size)                    */
/* Returns XOR of all bytes.                                                 */
/* ------------------------------------------------------------------------- */
.p2align 4
MC_DECL(memcat_read_asm)
MC_SYM(memcat_read_asm):
    mov     x2, x0                  /* p = buf */
    add     x3, x0, x1              /* end = buf + size */
    movi    v0.16b, #0
    movi    v1.16b, #0
    movi    v2.16b, #0
    movi    v3.16b, #0
    movi    v4.16b, #0
    movi    v5.16b, #0
    movi    v6.16b, #0
    movi    v7.16b, #0
    mov     x5, #0                  /* scalar tail sink */
    b       12f

.p2align 4
11:
    ldp     q16, q17, [x2, #0]
    ldp     q18, q19, [x2, #32]
    ldp     q20, q21, [x2, #64]
    ldp     q22, q23, [x2, #96]
    eor     v0.16b, v0.16b, v16.16b
    eor     v1.16b, v1.16b, v17.16b
    eor     v2.16b, v2.16b, v18.16b
    eor     v3.16b, v3.16b, v19.16b
    eor     v4.16b, v4.16b, v20.16b
    eor     v5.16b, v5.16b, v21.16b
    eor     v6.16b, v6.16b, v22.16b
    eor     v7.16b, v7.16b, v23.16b
    add     x2, x2, #128
12:
    sub     x4, x3, x2
    cmp     x4, #128
    b.hs    11b

    b       14f
.p2align 4
13:
    ldr     q16, [x2], #16
    eor     v0.16b, v0.16b, v16.16b
14:
    sub     x4, x3, x2
    cmp     x4, #16
    b.hs    13b

    /* Optional trailing 64-bit word, then trailing bytes. */
    sub     x4, x3, x2
    cmp     x4, #8
    b.lo    16f
    ldr     x6, [x2], #8
    eor     x5, x5, x6
    b       16f
15:
    ldrb    w6, [x2], #1
    eor     x5, x5, x6
16:
    cmp     x2, x3
    b.lo    15b

    /* Fold the eight 128-bit accumulators into one 128-bit value. */
    eor     v0.16b, v0.16b, v1.16b
    eor     v2.16b, v2.16b, v3.16b
    eor     v4.16b, v4.16b, v5.16b
    eor     v6.16b, v6.16b, v7.16b
    eor     v0.16b, v0.16b, v2.16b
    eor     v4.16b, v4.16b, v6.16b
    eor     v0.16b, v0.16b, v4.16b
    ext     v1.16b, v0.16b, v0.16b, #8
    eor     v0.16b, v0.16b, v1.16b  /* XOR-fold the two 64-bit lanes */
    fmov    x0, d0
    eor     x0, x0, x5
    ret
MC_END(memcat_read_asm)

/* ------------------------------------------------------------------------- */
/* uint64_t memcat_write_asm(void *buf, size_t size, uint64_t seed)          */
/* Fills with repeating 16-byte block { seed, ~seed } (little-endian).       */
/* ------------------------------------------------------------------------- */
.p2align 4
MC_DECL(memcat_write_asm)
MC_SYM(memcat_write_asm):
    sub     sp, sp, #32
    mvn     x3, x2                  /* hi = ~seed */
    stp     x2, x3, [sp]            /* byte pattern for the tail */
    dup     v0.2d, x2
    ins     v0.d[1], x3
    mov     x4, x0                  /* p = buf */
    add     x1, x0, x1              /* end = buf + size */
    b       22f

.p2align 4
21:
    stp     q0, q0, [x4, #0]
    stp     q0, q0, [x4, #32]
    stp     q0, q0, [x4, #64]
    stp     q0, q0, [x4, #96]
    add     x4, x4, #128
22:
    sub     x5, x1, x4
    cmp     x5, #128
    b.hs    21b

    b       24f
.p2align 4
23:
    str     q0, [x4], #16
24:
    sub     x5, x1, x4
    cmp     x5, #16
    b.hs    23b

    mov     x6, #0
    b       26f
25:
    ldrb    w7, [sp, x6]
    strb    w7, [x4], #1
    add     x6, x6, #1
26:
    cmp     x4, x1
    b.lo    25b

    add     sp, sp, #32
    mov     x0, #0
    ret
MC_END(memcat_write_asm)

/* ------------------------------------------------------------------------- */
/* uint64_t memcat_copy_asm(void *dst, const void *src, size_t size)         */
/* Non-overlapping regions.                                                  */
/* ------------------------------------------------------------------------- */
.p2align 4
MC_DECL(memcat_copy_asm)
MC_SYM(memcat_copy_asm):
    mov     x3, x0                  /* d = dst */
    mov     x4, x1                  /* s = src */
    add     x5, x0, x2              /* d_end = dst + size */
    b       32f

.p2align 4
31:
    ldp     q16, q17, [x4, #0]
    ldp     q18, q19, [x4, #32]
    ldp     q20, q21, [x4, #64]
    ldp     q22, q23, [x4, #96]
    stp     q16, q17, [x3, #0]
    stp     q18, q19, [x3, #32]
    stp     q20, q21, [x3, #64]
    stp     q22, q23, [x3, #96]
    add     x4, x4, #128
    add     x3, x3, #128
32:
    sub     x6, x5, x3
    cmp     x6, #128
    b.hs    31b

    b       34f
.p2align 4
33:
    ldr     q16, [x4], #16
    str     q16, [x3], #16
34:
    sub     x6, x5, x3
    cmp     x6, #16
    b.hs    33b

    b       36f
35:
    ldrb    w7, [x4], #1
    strb    w7, [x3], #1
36:
    cmp     x3, x5
    b.lo    35b

    mov     x0, #0
    ret
MC_END(memcat_copy_asm)

#if !defined(__APPLE__)
.section .note.GNU-stack,"",%progbits
#else
.subsections_via_symbols
#endif
