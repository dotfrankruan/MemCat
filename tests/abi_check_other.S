/*
 * Calling-convention checker for the AArch64, RISC-V and POWER assembly
 * kernels (test only).  Same interface as tests/abi_check_x86.S:
 *
 * uint64_t memcat_abi_check_call(const void *fn, uint64_t a, uint64_t b,
 *                                uint64_t c, uint64_t *clobbered);
 *
 * Plants a distinct sentinel in every callee-saved register of the platform
 * ABI, calls fn(a, b, c) and sets bit i of *clobbered for each register i
 * (numbered as in tests/test_asm_abi.c) that was not preserved; bit 63 flags
 * a changed stack pointer.  memcat_abi_bad_clobber breaks the ABI on purpose.
 *
 *   AArch64 (AAPCS64): x19-x28, x29 (bits 0-10), d8-d15 (bits 11-18)
 *   RISC-V (LP64D):    s0-s11 (bits 0-11), fs0-fs11 (bits 12-23)
 *   POWER (ELFv2):     r14-r31 (bits 0-17), f14-f31 (bits 18-35),
 *                      v20-v31 (bits 36-47)
 *
 * The checker saves the caller's copies on its own stack frame and restores
 * them before returning, so it is itself ABI-conforming.
 */

#if defined(__aarch64__)
/* ========================================================================= */
#if defined(__APPLE__)
#define MC_SYM(name) _##name
#else
#define MC_SYM(name) name
#endif
#if defined(__ARM_FEATURE_BTI_DEFAULT) && __ARM_FEATURE_BTI_DEFAULT
#define MC_BTI_C hint #34
#else
#define MC_BTI_C
#endif

.text
.globl MC_SYM(memcat_abi_check_call)
.p2align 4
MC_SYM(memcat_abi_check_call):
    MC_BTI_C
    /* Frame: [0] x29,x30  [16..95] x19-x28  [96..159] d8-d15  [160] x4  [168] sp copy */
    sub     sp, sp, #176
    stp     x29, x30, [sp, #0]
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    stp     x23, x24, [sp, #48]
    stp     x25, x26, [sp, #64]
    stp     x27, x28, [sp, #80]
    stp     d8, d9, [sp, #96]
    stp     d10, d11, [sp, #112]
    stp     d12, d13, [sp, #128]
    stp     d14, d15, [sp, #144]
    str     x4, [sp, #160]
    mov     x9, sp
    str     x9, [sp, #168]

    mov     x16, x0                 /* fn */
    mov     x0, x1
    mov     x1, x2
    mov     x2, x3
#define SENT(reg, n) movz reg, #0x5EB7, lsl #48; movk reg, #(n)
    SENT(x19, 0)
    SENT(x20, 1)
    SENT(x21, 2)
    SENT(x22, 3)
    SENT(x23, 4)
    SENT(x24, 5)
    SENT(x25, 6)
    SENT(x26, 7)
    SENT(x27, 8)
    SENT(x28, 9)
    SENT(x29, 10)
#define SENTD(n, k) SENT(x9, k); fmov d##n, x9
    SENTD(8, 11)
    SENTD(9, 12)
    SENTD(10, 13)
    SENTD(11, 14)
    SENTD(12, 15)
    SENTD(13, 16)
    SENTD(14, 17)
    SENTD(15, 18)

    blr     x16

    mov     x10, #0                 /* mask */
#define CHECKX(reg, n) SENT(x9, n); cmp reg, x9; b.eq 1f; mov x11, #1; lsl x11, x11, #(n); orr x10, x10, x11; 1:
#define CHECKD(dn, n)  fmov x12, d##dn; SENT(x9, n); cmp x12, x9; b.eq 1f; mov x11, #1; lsl x11, x11, #(n); orr x10, x10, x11; 1:
    CHECKX(x19, 0)
    CHECKX(x20, 1)
    CHECKX(x21, 2)
    CHECKX(x22, 3)
    CHECKX(x23, 4)
    CHECKX(x24, 5)
    CHECKX(x25, 6)
    CHECKX(x26, 7)
    CHECKX(x27, 8)
    CHECKX(x28, 9)
    CHECKX(x29, 10)
    CHECKD(8, 11)
    CHECKD(9, 12)
    CHECKD(10, 13)
    CHECKD(11, 14)
    CHECKD(12, 15)
    CHECKD(13, 16)
    CHECKD(14, 17)
    CHECKD(15, 18)
    mov     x9, sp
    ldr     x11, [sp, #168]
    cmp     x9, x11
    b.eq    2f
    orr     x10, x10, #(1 << 63)
2:
    ldr     x11, [sp, #160]
    str     x10, [x11]

    ldp     x19, x20, [sp, #16]
    ldp     x21, x22, [sp, #32]
    ldp     x23, x24, [sp, #48]
    ldp     x25, x26, [sp, #64]
    ldp     x27, x28, [sp, #80]
    ldp     d8, d9, [sp, #96]
    ldp     d10, d11, [sp, #112]
    ldp     d12, d13, [sp, #128]
    ldp     d14, d15, [sp, #144]
    ldp     x29, x30, [sp, #0]
    add     sp, sp, #176
    ret

.globl MC_SYM(memcat_abi_bad_clobber)
.p2align 4
MC_SYM(memcat_abi_bad_clobber):
    MC_BTI_C
    mov     x19, #1
    mov     x28, #2
    fmov    d15, x19
    mov     x0, #0
    ret

#if defined(__APPLE__)
.subsections_via_symbols
#else
.section .note.GNU-stack,"",%progbits
#endif

#elif defined(__riscv) && __riscv_xlen == 64
/* ========================================================================= */
.text
.globl memcat_abi_check_call
.p2align 2
memcat_abi_check_call:
    /* Frame (208 B, 16-aligned): ra, s0-s11, fs0-fs11, a4, sp copy */
    addi    sp, sp, -224
    sd      ra, 0(sp)
    sd      s0, 8(sp)
    sd      s1, 16(sp)
    sd      s2, 24(sp)
    sd      s3, 32(sp)
    sd      s4, 40(sp)
    sd      s5, 48(sp)
    sd      s6, 56(sp)
    sd      s7, 64(sp)
    sd      s8, 72(sp)
    sd      s9, 80(sp)
    sd      s10, 88(sp)
    sd      s11, 96(sp)
    fsd     fs0, 104(sp)
    fsd     fs1, 112(sp)
    fsd     fs2, 120(sp)
    fsd     fs3, 128(sp)
    fsd     fs4, 136(sp)
    fsd     fs5, 144(sp)
    fsd     fs6, 152(sp)
    fsd     fs7, 160(sp)
    fsd     fs8, 168(sp)
    fsd     fs9, 176(sp)
    fsd     fs10, 184(sp)
    fsd     fs11, 192(sp)
    sd      a4, 200(sp)
    sd      sp, 208(sp)

    mv      t6, a0                  /* fn */
    mv      a0, a1
    mv      a1, a2
    mv      a2, a3
    li      t5, 0x5EB7000000000000
#define SENT(reg, n) addi reg, t5, n
    SENT(s0, 0)
    SENT(s1, 1)
    SENT(s2, 2)
    SENT(s3, 3)
    SENT(s4, 4)
    SENT(s5, 5)
    SENT(s6, 6)
    SENT(s7, 7)
    SENT(s8, 8)
    SENT(s9, 9)
    SENT(s10, 10)
    SENT(s11, 11)
#define SENTF(f, n) addi t0, t5, n; fmv.d.x f, t0
    SENTF(fs0, 12)
    SENTF(fs1, 13)
    SENTF(fs2, 14)
    SENTF(fs3, 15)
    SENTF(fs4, 16)
    SENTF(fs5, 17)
    SENTF(fs6, 18)
    SENTF(fs7, 19)
    SENTF(fs8, 20)
    SENTF(fs9, 21)
    SENTF(fs10, 22)
    SENTF(fs11, 23)

    jalr    t6

    li      t5, 0x5EB7000000000000
    li      t4, 0                   /* mask */
#define CHECKX(reg, n) addi t0, t5, n; beq reg, t0, 1f; li t1, 1; slli t1, t1, n; or t4, t4, t1; 1:
#define CHECKF(f, n) fmv.x.d t2, f; addi t0, t5, n; beq t2, t0, 1f; li t1, 1; slli t1, t1, n; or t4, t4, t1; 1:
    CHECKX(s0, 0)
    CHECKX(s1, 1)
    CHECKX(s2, 2)
    CHECKX(s3, 3)
    CHECKX(s4, 4)
    CHECKX(s5, 5)
    CHECKX(s6, 6)
    CHECKX(s7, 7)
    CHECKX(s8, 8)
    CHECKX(s9, 9)
    CHECKX(s10, 10)
    CHECKX(s11, 11)
    CHECKF(fs0, 12)
    CHECKF(fs1, 13)
    CHECKF(fs2, 14)
    CHECKF(fs3, 15)
    CHECKF(fs4, 16)
    CHECKF(fs5, 17)
    CHECKF(fs6, 18)
    CHECKF(fs7, 19)
    CHECKF(fs8, 20)
    CHECKF(fs9, 21)
    CHECKF(fs10, 22)
    CHECKF(fs11, 23)
    ld      t0, 208(sp)
    beq     t0, sp, 2f
    li      t1, 1
    slli    t1, t1, 63
    or      t4, t4, t1
2:
    ld      t0, 200(sp)
    sd      t4, 0(t0)

    ld      ra, 0(sp)
    ld      s0, 8(sp)
    ld      s1, 16(sp)
    ld      s2, 24(sp)
    ld      s3, 32(sp)
    ld      s4, 40(sp)
    ld      s5, 48(sp)
    ld      s6, 56(sp)
    ld      s7, 64(sp)
    ld      s8, 72(sp)
    ld      s9, 80(sp)
    ld      s10, 88(sp)
    ld      s11, 96(sp)
    fld     fs0, 104(sp)
    fld     fs1, 112(sp)
    fld     fs2, 120(sp)
    fld     fs3, 128(sp)
    fld     fs4, 136(sp)
    fld     fs5, 144(sp)
    fld     fs6, 152(sp)
    fld     fs7, 160(sp)
    fld     fs8, 168(sp)
    fld     fs9, 176(sp)
    fld     fs10, 184(sp)
    fld     fs11, 192(sp)
    addi    sp, sp, 224
    ret

.globl memcat_abi_bad_clobber
.p2align 2
memcat_abi_bad_clobber:
    li      s0, 1
    li      s11, 2
    fmv.d.x fs11, s0
    li      a0, 0
    ret

.section .note.GNU-stack,"",@progbits

#elif defined(__powerpc64__) && defined(__LITTLE_ENDIAN__)
/* ========================================================================= */
    .abiversion 2
    .machine power8
    .text
    .globl memcat_abi_check_call
    .p2align 4
memcat_abi_check_call:
    /*
     * Frame (560 B, 16-aligned):
     *   0   back chain      16  LR save (caller's frame convention: 16(r1) of ours unused)
     *   32  r7 (clobbered ptr)   40 r1 copy
     *   48  r14-r31 (18 x 8)     192 f14-f31 (18 x 8)   336 v20-v31 (12 x 16)
     */
    mflr    0
    std     0, 16(1)
    stdu    1, -560(1)
    std     7, 32(1)
    std     14, 48(1)
    std     15, 56(1)
    std     16, 64(1)
    std     17, 72(1)
    std     18, 80(1)
    std     19, 88(1)
    std     20, 96(1)
    std     21, 104(1)
    std     22, 112(1)
    std     23, 120(1)
    std     24, 128(1)
    std     25, 136(1)
    std     26, 144(1)
    std     27, 152(1)
    std     28, 160(1)
    std     29, 168(1)
    std     30, 176(1)
    std     31, 184(1)
#define SAVEF(f, off) stfd f, off(1)
    SAVEF(14, 192)
    SAVEF(15, 200)
    SAVEF(16, 208)
    SAVEF(17, 216)
    SAVEF(18, 224)
    SAVEF(19, 232)
    SAVEF(20, 240)
    SAVEF(21, 248)
    SAVEF(22, 256)
    SAVEF(23, 264)
    SAVEF(24, 272)
    SAVEF(25, 280)
    SAVEF(26, 288)
    SAVEF(27, 296)
    SAVEF(28, 304)
    SAVEF(29, 312)
    SAVEF(30, 320)
    SAVEF(31, 328)
#define SAVEV(v, off) li 11, off; stvx v, 1, 11
    SAVEV(20, 336)
    SAVEV(21, 352)
    SAVEV(22, 368)
    SAVEV(23, 384)
    SAVEV(24, 400)
    SAVEV(25, 416)
    SAVEV(26, 432)
    SAVEV(27, 448)
    SAVEV(28, 464)
    SAVEV(29, 480)
    SAVEV(30, 496)
    SAVEV(31, 512)
    std     1, 40(1)

    mtctr   3                       /* fn (kernels do not use the TOC) */
    mr      12, 3                   /* ELFv2: r12 = entry address at global entry */
    mr      3, 4
    mr      4, 5
    mr      5, 6
    lis     10, 0x5EB7
    sldi    10, 10, 32              /* r10 = 0x5EB7000000000000 (sentinel base) */
#define SENT(reg, n) addi reg, 10, n
    SENT(14, 0)
    SENT(15, 1)
    SENT(16, 2)
    SENT(17, 3)
    SENT(18, 4)
    SENT(19, 5)
    SENT(20, 6)
    SENT(21, 7)
    SENT(22, 8)
    SENT(23, 9)
    SENT(24, 10)
    SENT(25, 11)
    SENT(26, 12)
    SENT(27, 13)
    SENT(28, 14)
    SENT(29, 15)
    SENT(30, 16)
    SENT(31, 17)
    /* f14-f31: sentinels 18-35.  v20-v31 (vs52-vs63): sentinel in dw0 and dw1. */
#define SENTF(f, n) addi 9, 10, n; mtvsrd f, 9
    SENTF(14, 18)
    SENTF(15, 19)
    SENTF(16, 20)
    SENTF(17, 21)
    SENTF(18, 22)
    SENTF(19, 23)
    SENTF(20, 24)
    SENTF(21, 25)
    SENTF(22, 26)
    SENTF(23, 27)
    SENTF(24, 28)
    SENTF(25, 29)
    SENTF(26, 30)
    SENTF(27, 31)
    SENTF(28, 32)
    SENTF(29, 33)
    SENTF(30, 34)
    SENTF(31, 35)
#define SENTV(vs, n) addi 9, 10, n; mtvsrd vs, 9; xxpermdi vs, vs, vs, 0
    SENTV(52, 36)
    SENTV(53, 37)
    SENTV(54, 38)
    SENTV(55, 39)
    SENTV(56, 40)
    SENTV(57, 41)
    SENTV(58, 42)
    SENTV(59, 43)
    SENTV(60, 44)
    SENTV(61, 45)
    SENTV(62, 46)
    SENTV(63, 47)

    bctrl

    lis     10, 0x5EB7
    sldi    10, 10, 32
    li      8, 0                    /* mask */
#define SETBIT(n) li 9, 1; sldi 9, 9, n; or 8, 8, 9
#define CHECKX(reg, n) addi 9, 10, n; cmpld reg, 9; beq 1f; SETBIT(n); 1:
#define CHECKF(f, n) mfvsrd 11, f; addi 9, 10, n; cmpld 11, 9; beq 1f; SETBIT(n); 1:
#define CHECKV(vs, n) mfvsrd 11, vs; addi 9, 10, n; cmpld 11, 9; bne 2f; \
                      xxpermdi 32, vs, vs, 2; mfvsrd 11, 32; cmpld 11, 9; beq 3f; 2: SETBIT(n); 3:
    CHECKX(14, 0)
    CHECKX(15, 1)
    CHECKX(16, 2)
    CHECKX(17, 3)
    CHECKX(18, 4)
    CHECKX(19, 5)
    CHECKX(20, 6)
    CHECKX(21, 7)
    CHECKX(22, 8)
    CHECKX(23, 9)
    CHECKX(24, 10)
    CHECKX(25, 11)
    CHECKX(26, 12)
    CHECKX(27, 13)
    CHECKX(28, 14)
    CHECKX(29, 15)
    CHECKX(30, 16)
    CHECKX(31, 17)
    CHECKF(14, 18)
    CHECKF(15, 19)
    CHECKF(16, 20)
    CHECKF(17, 21)
    CHECKF(18, 22)
    CHECKF(19, 23)
    CHECKF(20, 24)
    CHECKF(21, 25)
    CHECKF(22, 26)
    CHECKF(23, 27)
    CHECKF(24, 28)
    CHECKF(25, 29)
    CHECKF(26, 30)
    CHECKF(27, 31)
    CHECKF(28, 32)
    CHECKF(29, 33)
    CHECKF(30, 34)
    CHECKF(31, 35)
    CHECKV(52, 36)
    CHECKV(53, 37)
    CHECKV(54, 38)
    CHECKV(55, 39)
    CHECKV(56, 40)
    CHECKV(57, 41)
    CHECKV(58, 42)
    CHECKV(59, 43)
    CHECKV(60, 44)
    CHECKV(61, 45)
    CHECKV(62, 46)
    CHECKV(63, 47)
    ld      9, 40(1)
    cmpld   9, 1
    beq     4f
    li      9, 1
    sldi    9, 9, 63
    or      8, 8, 9
4:
    ld      9, 32(1)
    std     8, 0(9)

    ld      14, 48(1)
    ld      15, 56(1)
    ld      16, 64(1)
    ld      17, 72(1)
    ld      18, 80(1)
    ld      19, 88(1)
    ld      20, 96(1)
    ld      21, 104(1)
    ld      22, 112(1)
    ld      23, 120(1)
    ld      24, 128(1)
    ld      25, 136(1)
    ld      26, 144(1)
    ld      27, 152(1)
    ld      28, 160(1)
    ld      29, 168(1)
    ld      30, 176(1)
    ld      31, 184(1)
#define LOADF(f, off) lfd f, off(1)
    LOADF(14, 192)
    LOADF(15, 200)
    LOADF(16, 208)
    LOADF(17, 216)
    LOADF(18, 224)
    LOADF(19, 232)
    LOADF(20, 240)
    LOADF(21, 248)
    LOADF(22, 256)
    LOADF(23, 264)
    LOADF(24, 272)
    LOADF(25, 280)
    LOADF(26, 288)
    LOADF(27, 296)
    LOADF(28, 304)
    LOADF(29, 312)
    LOADF(30, 320)
    LOADF(31, 328)
#define LOADV(v, off) li 11, off; lvx v, 1, 11
    LOADV(20, 336)
    LOADV(21, 352)
    LOADV(22, 368)
    LOADV(23, 384)
    LOADV(24, 400)
    LOADV(25, 416)
    LOADV(26, 432)
    LOADV(27, 448)
    LOADV(28, 464)
    LOADV(29, 480)
    LOADV(30, 496)
    LOADV(31, 512)
    addi    1, 1, 560
    ld      0, 16(1)
    mtlr    0
    blr

    .globl memcat_abi_bad_clobber
    .p2align 4
memcat_abi_bad_clobber:
    li      14, 1
    li      31, 2
    mtvsrd  63, 14                  /* v31 */
    li      3, 0
    blr

    .section .note.GNU-stack,"",@progbits
#endif
