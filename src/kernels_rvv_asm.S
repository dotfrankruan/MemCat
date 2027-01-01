/*
 * MemCat optional RISC-V RVV 1.0 assembly backend: rvv-asm.
 *
 * Built with -DMEMCAT_ENABLE_ASM=ON when the rvv intrinsics backend is
 * compiled; assembled with the same -march flags, selected with
 * --kernel rvv-asm and gated at run time exactly like rvv.
 *
 * Mirrors kernels_rvv.c: 64-bit elements, LMUL=1, VLMAX from vsetvli (runtime
 * VLEN), eight independent accumulators (v8-v15), 8 x VLEN/8 bytes per main
 * iteration.  Vector loads/stores are issued only for 8-byte-aligned pointers
 * (strict-alignment implementations may trap on misaligned vector accesses);
 * other buffers take byte-safe scalar paths with identical results.
 *
 * psABI: all vector registers and t0-t6, a0-a7 are caller-saved; only those
 * are used.  No stack, no calls.
 */

#define MC_FUNC_BEGIN(name) .globl name; .type name, @function; .p2align 2; name:
#define MC_FUNC_END(name) .size name, .-name

.text

#if MEMCAT_HAVE_RVV_ASM

/* ------------------------------------------------------------------------- */
/* uint64_t memcat_read_rvv_asm(const void *buf, size_t size)                */
/* a0 = p, a1 = n; returns sink in a0.                                        */
/* ------------------------------------------------------------------------- */
MC_FUNC_BEGIN(memcat_read_rvv_asm)
    mv      a2, a0                  /* p */
    li      a0, 0                   /* sink */
    andi    t0, a2, 7
    bnez    t0, 50f                 /* misaligned: scalar path */

    vsetvli t1, zero, e64, m1, ta, ma   /* t1 = VLMAX (elements) */
    slli    t2, t1, 3               /* chunk = VLMAX * 8 bytes */
    slli    t3, t2, 3               /* 8 * chunk */
    vmv.v.i v8, 0
    vmv.v.i v9, 0
    vmv.v.i v10, 0
    vmv.v.i v11, 0
    vmv.v.i v12, 0
    vmv.v.i v13, 0
    vmv.v.i v14, 0
    vmv.v.i v15, 0
    bltu    a1, t3, 20f
10:
    vle64.v v16, (a2)
    add     t4, a2, t2
    vle64.v v17, (t4)
    add     t4, t4, t2
    vle64.v v18, (t4)
    add     t4, t4, t2
    vle64.v v19, (t4)
    add     t4, t4, t2
    vle64.v v20, (t4)
    add     t4, t4, t2
    vle64.v v21, (t4)
    add     t4, t4, t2
    vle64.v v22, (t4)
    add     t4, t4, t2
    vle64.v v23, (t4)
    vxor.vv v8, v8, v16
    vxor.vv v9, v9, v17
    vxor.vv v10, v10, v18
    vxor.vv v11, v11, v19
    vxor.vv v12, v12, v20
    vxor.vv v13, v13, v21
    vxor.vv v14, v14, v22
    vxor.vv v15, v15, v23
    add     a2, a2, t3
    sub     a1, a1, t3
    bgeu    a1, t3, 10b
20:
    bltu    a1, t2, 30f
21:
    vle64.v v16, (a2)
    vxor.vv v8, v8, v16
    add     a2, a2, t2
    sub     a1, a1, t2
    bgeu    a1, t2, 21b
30:
    vxor.vv v8, v8, v9
    vxor.vv v10, v10, v11
    vxor.vv v12, v12, v13
    vxor.vv v14, v14, v15
    vxor.vv v8, v8, v10
    vxor.vv v12, v12, v14
    vxor.vv v8, v8, v12
    vmv.v.i v24, 0
    vredxor.vs v24, v8, v24
    vmv.x.s a0, v24
    /* Aligned tail: full 64-bit words, then bytes. */
    li      t5, 8
    bltu    a1, t5, 41f
40:
    ld      t0, 0(a2)
    xor     a0, a0, t0
    addi    a2, a2, 8
    addi    a1, a1, -8
    bgeu    a1, t5, 40b
41:
    beqz    a1, 43f
42:
    lbu     t0, 0(a2)
    xor     a0, a0, t0
    addi    a2, a2, 1
    addi    a1, a1, -1
    bnez    a1, 42b
43:
    ret

50: /* Misaligned: assemble little-endian words from bytes. */
    li      t5, 8
    bltu    a1, t5, 41b
51:
    li      t0, 0
    li      t6, 0                   /* shift */
    li      t3, 64
52:
    lbu     t1, 0(a2)
    sll     t1, t1, t6
    or      t0, t0, t1
    addi    a2, a2, 1
    addi    t6, t6, 8
    bltu    t6, t3, 52b
    xor     a0, a0, t0
    addi    a1, a1, -8
    bgeu    a1, t5, 51b
    j       41b
MC_FUNC_END(memcat_read_rvv_asm)

/* ------------------------------------------------------------------------- */
/* uint64_t memcat_write_rvv_asm(void *buf, size_t size, uint64_t seed)      */
/* a0 = p, a1 = n, a2 = seed.                                                 */
/* ------------------------------------------------------------------------- */
MC_FUNC_BEGIN(memcat_write_rvv_asm)
    not     a3, a2                  /* ~seed */
    li      a4, 0                   /* byte offset inside the 16-byte block phase */
    andi    t0, a0, 7
    bnez    t0, 50f
    vsetvli t1, zero, e64, m1, ta, ma
    andi    t0, t1, 1               /* need an even VLMAX >= 2 */
    bnez    t0, 50f
    li      t0, 2
    bltu    t1, t0, 50f
    slli    t2, t1, 3
    slli    t3, t2, 3
    /* pattern v8[i] = (i odd) ? ~seed : seed */
    vid.v   v16
    vand.vi v16, v16, 1
    vmsne.vi v0, v16, 0
    vmv.v.x v8, a2
    vmerge.vxm v8, v8, a3, v0
    bltu    a1, t3, 20f
10:
    vse64.v v8, (a0)
    add     t4, a0, t2
    vse64.v v8, (t4)
    add     t4, t4, t2
    vse64.v v8, (t4)
    add     t4, t4, t2
    vse64.v v8, (t4)
    add     t4, t4, t2
    vse64.v v8, (t4)
    add     t4, t4, t2
    vse64.v v8, (t4)
    add     t4, t4, t2
    vse64.v v8, (t4)
    add     t4, t4, t2
    vse64.v v8, (t4)
    add     a0, a0, t3
    sub     a1, a1, t3
    bgeu    a1, t3, 10b
20:
    bltu    a1, t2, 30f
21:
    vse64.v v8, (a0)
    add     a0, a0, t2
    sub     a1, a1, t2
    bgeu    a1, t2, 21b
30: /* Remaining bytes start at block offset 0: aligned words, then bytes. */
    li      t5, 8
    bltu    a1, t5, 50f
31:
    andi    t0, a4, 8
    mv      t1, a2
    beqz    t0, 32f
    mv      t1, a3
32:
    sd      t1, 0(a0)
    addi    a0, a0, 8
    addi    a4, a4, 8
    addi    a1, a1, -8
    bgeu    a1, t5, 31b

50: /* Byte loop: byte i of the pattern is (((i/8)&1) ? ~seed : seed) >> 8*(i&7). */
    beqz    a1, 53f
51:
    andi    t0, a4, 8
    mv      t1, a2
    beqz    t0, 52f
    mv      t1, a3
52:
    andi    t0, a4, 7
    slli    t0, t0, 3
    srl     t1, t1, t0
    sb      t1, 0(a0)
    addi    a0, a0, 1
    addi    a4, a4, 1
    addi    a1, a1, -1
    bnez    a1, 51b
53:
    li      a0, 0
    ret
MC_FUNC_END(memcat_write_rvv_asm)

/* ------------------------------------------------------------------------- */
/* uint64_t memcat_copy_rvv_asm(void *dst, const void *src, size_t size)     */
/* a0 = d, a1 = s, a2 = n.                                                    */
/* ------------------------------------------------------------------------- */
MC_FUNC_BEGIN(memcat_copy_rvv_asm)
    or      t0, a0, a1
    andi    t0, t0, 7
    bnez    t0, 50f
    vsetvli t1, zero, e64, m1, ta, ma
    slli    t2, t1, 3
    slli    t3, t2, 3
    bltu    a2, t3, 20f
10:
    vle64.v v16, (a1)
    add     t4, a1, t2
    vle64.v v17, (t4)
    add     t4, t4, t2
    vle64.v v18, (t4)
    add     t4, t4, t2
    vle64.v v19, (t4)
    add     t4, t4, t2
    vle64.v v20, (t4)
    add     t4, t4, t2
    vle64.v v21, (t4)
    add     t4, t4, t2
    vle64.v v22, (t4)
    add     t4, t4, t2
    vle64.v v23, (t4)
    vse64.v v16, (a0)
    add     t4, a0, t2
    vse64.v v17, (t4)
    add     t4, t4, t2
    vse64.v v18, (t4)
    add     t4, t4, t2
    vse64.v v19, (t4)
    add     t4, t4, t2
    vse64.v v20, (t4)
    add     t4, t4, t2
    vse64.v v21, (t4)
    add     t4, t4, t2
    vse64.v v22, (t4)
    add     t4, t4, t2
    vse64.v v23, (t4)
    add     a1, a1, t3
    add     a0, a0, t3
    sub     a2, a2, t3
    bgeu    a2, t3, 10b
20:
    bltu    a2, t2, 30f
21:
    vle64.v v16, (a1)
    vse64.v v16, (a0)
    add     a1, a1, t2
    add     a0, a0, t2
    sub     a2, a2, t2
    bgeu    a2, t2, 21b
30:
    li      t5, 8
    bltu    a2, t5, 50f
31:
    ld      t0, 0(a1)
    sd      t0, 0(a0)
    addi    a1, a1, 8
    addi    a0, a0, 8
    addi    a2, a2, -8
    bgeu    a2, t5, 31b
50:
    beqz    a2, 52f
51:
    lbu     t0, 0(a1)
    sb      t0, 0(a0)
    addi    a1, a1, 1
    addi    a0, a0, 1
    addi    a2, a2, -1
    bnez    a2, 51b
52:
    li      a0, 0
    ret
MC_FUNC_END(memcat_copy_rvv_asm)

#endif /* MEMCAT_HAVE_RVV_ASM */

.section .note.GNU-stack,"",@progbits
