/*
 * MemCat optional POWER VSX assembly backend: vsx-asm (ppc64le, ELFv2).
 *
 * Built with -DMEMCAT_ENABLE_ASM=ON when the vsx intrinsics backend is
 * compiled, selected with --kernel vsx-asm and gated at run time like vsx.
 *
 * Mirrors kernels_vsx.c: eight 128-bit accumulators, 128 bytes per main
 * iteration, then 16-byte vectors, then the scalar tail.  Uses POWER8 (ISA
 * 2.07) instructions only: lxvd2x/stxvd2x with index registers, xxlxor,
 * xxpermdi, mtvsrd/mfvsrd.  On little-endian, lxvd2x/stxvd2x swap the two
 * doublewords relative to memory; that is harmless here because read XORs
 * both halves together and copy round-trips through the same pair, and write
 * builds its pattern in the instruction's own (big-endian) element order.
 * (Compiled vec_xl/vec_xst on POWER8 add an xxswapd per access instead.)
 *
 * ELFv2 ABI: r0, r3-r12, cr0 and vs32-vs51 (v0-v19) are volatile; only those
 * are used.  Leaf functions with no TOC access, so global and local entry
 * points coincide.  No stack, no calls.
 */

#define MC_FUNC_BEGIN(name) .globl name; .type name, @function; .p2align 5; name:
#define MC_FUNC_END(name) .size name, .-name

    .abiversion 2
    .machine power8
    .text

/* r6-r12 = 16, 32, ..., 112: index registers for the unrolled accesses. */
#define MC_OFFSETS                          \
    li      6, 16;                          \
    li      7, 32;                          \
    li      8, 48;                          \
    li      9, 64;                          \
    li      10, 80;                         \
    li      11, 96;                         \
    li      12, 112

#if MEMCAT_HAVE_VSX_ASM

/* uint64_t memcat_read_vsx_asm(const void *buf, size_t size)
 * r3 = p, r4 = n; returns sink in r3. */
MC_FUNC_BEGIN(memcat_read_vsx_asm)
    MC_OFFSETS
    xxlxor  32, 32, 32
    xxlxor  33, 33, 33
    xxlxor  34, 34, 34
    xxlxor  35, 35, 35
    xxlxor  36, 36, 36
    xxlxor  37, 37, 37
    xxlxor  38, 38, 38
    xxlxor  39, 39, 39
    cmpldi  4, 128
    blt     20f
10:
    lxvd2x  40, 0, 3
    lxvd2x  41, 3, 6
    lxvd2x  42, 3, 7
    lxvd2x  43, 3, 8
    lxvd2x  44, 3, 9
    lxvd2x  45, 3, 10
    lxvd2x  46, 3, 11
    lxvd2x  47, 3, 12
    xxlxor  32, 32, 40
    xxlxor  33, 33, 41
    xxlxor  34, 34, 42
    xxlxor  35, 35, 43
    xxlxor  36, 36, 44
    xxlxor  37, 37, 45
    xxlxor  38, 38, 46
    xxlxor  39, 39, 47
    addi    3, 3, 128
    addi    4, 4, -128
    cmpldi  4, 128
    bge     10b
20:
    cmpldi  4, 16
    blt     30f
21:
    lxvd2x  40, 0, 3
    xxlxor  32, 32, 40
    addi    3, 3, 16
    addi    4, 4, -16
    cmpldi  4, 16
    bge     21b
30:
    xxlxor  32, 32, 33
    xxlxor  34, 34, 35
    xxlxor  36, 36, 37
    xxlxor  38, 38, 39
    xxlxor  32, 32, 34
    xxlxor  36, 36, 38
    xxlxor  32, 32, 36
    xxpermdi 33, 32, 32, 2          /* swap doublewords */
    mfvsrd  5, 32
    mfvsrd  6, 33
    xor     5, 5, 6                 /* sink */
    /* n < 16: at most one 64-bit word, then single bytes (unshifted). */
    cmpldi  4, 8
    blt     40f
    ld      6, 0(3)                 /* little-endian; unaligned ld is fine in LE mode */
    xor     5, 5, 6
    addi    3, 3, 8
    addi    4, 4, -8
40:
    cmpldi  4, 0
    beq     42f
41:
    lbz     6, 0(3)
    xor     5, 5, 6
    addi    3, 3, 1
    addic.  4, 4, -1
    bne     41b
42:
    mr      3, 5
    blr
MC_FUNC_END(memcat_read_vsx_asm)

/* uint64_t memcat_write_vsx_asm(void *buf, size_t size, uint64_t seed)
 * r3 = p, r4 = n, r5 = seed. */
MC_FUNC_BEGIN(memcat_write_vsx_asm)
    MC_OFFSETS
    not     0, 5                    /* r0 = ~seed */
    mtvsrd  32, 5
    mtvsrd  33, 0
    xxpermdi 32, 32, 33, 0          /* dw0 = seed (lower address), dw1 = ~seed */
    cmpldi  4, 128
    blt     20f
10:
    stxvd2x 32, 0, 3
    stxvd2x 32, 3, 6
    stxvd2x 32, 3, 7
    stxvd2x 32, 3, 8
    stxvd2x 32, 3, 9
    stxvd2x 32, 3, 10
    stxvd2x 32, 3, 11
    stxvd2x 32, 3, 12
    addi    3, 3, 128
    addi    4, 4, -128
    cmpldi  4, 128
    bge     10b
20:
    cmpldi  4, 16
    blt     30f
21:
    stxvd2x 32, 0, 3
    addi    3, 3, 16
    addi    4, 4, -16
    cmpldi  4, 16
    bge     21b
30: /* n < 16 at block offset 0: bytes 0-7 from seed, 8-15 from ~seed. */
    mr      6, 5
    cmpldi  4, 8
    blt     40f
    std     5, 0(3)
    addi    3, 3, 8
    addi    4, 4, -8
    mr      6, 0
40:
    cmpldi  4, 0
    beq     42f
41:
    stb     6, 0(3)
    srdi    6, 6, 8
    addi    3, 3, 1
    addic.  4, 4, -1
    bne     41b
42:
    li      3, 0
    blr
MC_FUNC_END(memcat_write_vsx_asm)

/* uint64_t memcat_copy_vsx_asm(void *dst, const void *src, size_t size)
 * r3 = d, r4 = s, r5 = n. */
MC_FUNC_BEGIN(memcat_copy_vsx_asm)
    MC_OFFSETS
    cmpldi  5, 128
    blt     20f
10:
    lxvd2x  32, 0, 4
    lxvd2x  33, 4, 6
    lxvd2x  34, 4, 7
    lxvd2x  35, 4, 8
    lxvd2x  36, 4, 9
    lxvd2x  37, 4, 10
    lxvd2x  38, 4, 11
    lxvd2x  39, 4, 12
    stxvd2x 32, 0, 3
    stxvd2x 33, 3, 6
    stxvd2x 34, 3, 7
    stxvd2x 35, 3, 8
    stxvd2x 36, 3, 9
    stxvd2x 37, 3, 10
    stxvd2x 38, 3, 11
    stxvd2x 39, 3, 12
    addi    4, 4, 128
    addi    3, 3, 128
    addi    5, 5, -128
    cmpldi  5, 128
    bge     10b
20:
    cmpldi  5, 16
    blt     30f
21:
    lxvd2x  32, 0, 4
    stxvd2x 32, 0, 3
    addi    4, 4, 16
    addi    3, 3, 16
    addi    5, 5, -16
    cmpldi  5, 16
    bge     21b
30:
    cmpldi  5, 0
    beq     32f
31:
    lbz     6, 0(4)
    stb     6, 0(3)
    addi    4, 4, 1
    addi    3, 3, 1
    addic.  5, 5, -1
    bne     31b
32:
    li      3, 0
    blr
MC_FUNC_END(memcat_copy_vsx_asm)

#endif /* MEMCAT_HAVE_VSX_ASM */

    .section .note.GNU-stack,"",@progbits
