/*
 * MemCat optional x86-64 assembly backends: sse2-asm, avx2-asm, avx512-asm.
 *
 * Built only with -DMEMCAT_ENABLE_ASM=ON on an x86-64 target and selected with
 * --kernel sse2-asm / avx2-asm / avx512-asm (or run side by side with the
 * intrinsics backends by `memcat compare`).  Each function implements the
 * contract in include/memcat/kernels.h and mirrors its intrinsics twin:
 *
 *   backend     bytes/iteration   registers
 *   sse2-asm    128 (8 x 16 B)    8 xmm accumulators, movdqu loads + pxor
 *   avx2-asm    256 (8 x 32 B)    8 ymm accumulators, vpxor with memory operand
 *   avx512-asm  512 (8 x 64 B)    8 zmm accumulators (zmm16-23), vpxorq mem
 *
 * The hot loops are identical on every OS.  Only the entry/exit glue differs:
 *
 *   System V (Linux, macOS, FreeBSD): args rdi, rsi, rdx; all vector
 *     registers are caller-saved.
 *   Windows x64 (MinGW):              args rcx, rdx, r8; xmm6-xmm15 are
 *     callee-saved, so functions that use them save/restore the low 128 bits
 *     with SEH unwind info.  Upper halves of ymm6-15 and all of zmm16-31 are
 *     volatile.
 *
 * Arguments are first copied to r9 (pointer / dst), r10 (size) and r11 (seed
 * / src), which are volatile under both ABIs.  No function touches the stack
 * on System V, calls anything, or uses non-temporal stores.  AVX functions
 * end with vzeroupper, as compiled intrinsics code does.
 *
 * AVX-512 code uses only AVX-512F instructions plus AVX (VEX 128-bit) moves,
 * matching the runtime gate (AVX-512F + AVX + OS ZMM state).
 */

#if defined(__APPLE__)
#define MC_SYM(name) _##name
#else
#define MC_SYM(name) name
#endif

/* Intel CET: mark function entries as indirect-branch targets when the
 * compiler builds with -fcf-protection, and emit the matching GNU property
 * note below so the linked binary keeps IBT/SHSTK enabled. */
#if defined(__CET__) && (__CET__ & 1) && !defined(__APPLE__) && !defined(_WIN32)
#define MC_ENDBR endbr64
#else
#define MC_ENDBR
#endif

#if defined(__APPLE__)
#define MC_FUNC_BEGIN(name) \
    .globl MC_SYM(name);    \
    .p2align 5;             \
    MC_SYM(name):
#define MC_FUNC_END(name)
#elif defined(_WIN32)
#define MC_FUNC_BEGIN(name)                       \
    .globl name;                                  \
    .def name; .scl 2; .type 32; .endef;          \
    .p2align 5;                                   \
    name:                                         \
    .seh_proc name
#define MC_FUNC_END(name) .seh_endproc
#else
#define MC_FUNC_BEGIN(name)      \
    .globl name;                 \
    .type name, @function;       \
    .p2align 5;                  \
    name:                        \
    MC_ENDBR
#define MC_FUNC_END(name) .size name, .-name
#endif

/* Argument registers. */
#if defined(_WIN32)
#define ARG1 %rcx
#define ARG2 %rdx
#define ARG3 %r8
#else
#define ARG1 %rdi
#define ARG2 %rsi
#define ARG3 %rdx
#endif

/*
 * Prologue/epilogue helpers (C preprocessor macros rather than assembler
 * macros: the Darwin assembler reads "$<digit>" inside macro bodies as a macro
 * argument).  On System V they are empty.  On Windows they save the
 * callee-saved xmm registers a function uses, with SEH unwind directives; the
 * stack adjustment keeps rsp 16-byte aligned (rsp == 8 mod 16 on entry).
 */
#if defined(_WIN32)
#define MC_PROLOGUE_NONE .seh_endprologue
#define MC_EPILOGUE_NONE

#define MC_PROLOGUE_XMM6_7(mov)                      \
    subq $40, %rsp; .seh_stackalloc 40;              \
    mov %xmm6, 0(%rsp); .seh_savexmm %xmm6, 0;       \
    mov %xmm7, 16(%rsp); .seh_savexmm %xmm7, 16;     \
    .seh_endprologue
#define MC_EPILOGUE_XMM6_7(mov)                      \
    mov 0(%rsp), %xmm6;                              \
    mov 16(%rsp), %xmm7;                             \
    addq $40, %rsp

#define MC_SAVE(n, off) movaps %xmm##n, off(%rsp); .seh_savexmm %xmm##n, off
#define MC_LOAD(n, off) movaps off(%rsp), %xmm##n
#define MC_PROLOGUE_XMM6_15                                          \
    subq $168, %rsp; .seh_stackalloc 168;                            \
    MC_SAVE(6, 0); MC_SAVE(7, 16); MC_SAVE(8, 32); MC_SAVE(9, 48);   \
    MC_SAVE(10, 64); MC_SAVE(11, 80); MC_SAVE(12, 96);               \
    MC_SAVE(13, 112); MC_SAVE(14, 128); MC_SAVE(15, 144);            \
    .seh_endprologue
#define MC_EPILOGUE_XMM6_15                                          \
    MC_LOAD(6, 0); MC_LOAD(7, 16); MC_LOAD(8, 32); MC_LOAD(9, 48);   \
    MC_LOAD(10, 64); MC_LOAD(11, 80); MC_LOAD(12, 96);               \
    MC_LOAD(13, 112); MC_LOAD(14, 128); MC_LOAD(15, 144);            \
    addq $168, %rsp
#else
#define MC_PROLOGUE_NONE
#define MC_EPILOGUE_NONE
#define MC_PROLOGUE_XMM6_7(mov)
#define MC_EPILOGUE_XMM6_7(mov)
#define MC_PROLOGUE_XMM6_15
#define MC_EPILOGUE_XMM6_15
#endif

.text

/*
 * Shared read tail: fold remaining full 64-bit words, then single bytes, into
 * rax.  Inputs: r9 = p, r10 = bytes left.  Clobbers rcx.
 */
#define MC_READ_TAIL                                  \
    cmpq $8, %r10; jb 2f;                             \
1:  xorq (%r9), %rax; addq $8, %r9; subq $8, %r10;    \
    cmpq $8, %r10; jae 1b;                            \
2:  testq %r10, %r10; jz 4f;                          \
3:  movzbl (%r9), %ecx; xorq %rcx, %rax;              \
    incq %r9; decq %r10; jnz 3b;                      \
4:

/*
 * Shared write tail for fewer than 16 bytes at 16-byte block offset 0:
 * bytes 0-7 come from seed, bytes 8-15 from ~seed (little-endian).
 * Inputs: r9 = p, r10 = bytes left (< 16), r11 = seed.  Clobbers rax.
 */
#define MC_WRITE_TAIL                                 \
    movq %r11, %rax; cmpq $8, %r10; jb 2f;            \
    movq %r11, (%r9); addq $8, %r9; subq $8, %r10;    \
    notq %rax;                                        \
2:  testq %r10, %r10; jz 4f;                          \
3:  movb %al, (%r9); shrq $8, %rax;                   \
    incq %r9; decq %r10; jnz 3b;                      \
4:

/* Shared copy tail: byte loop.  r9 = dst, r11 = src, r10 = bytes left. */
#define MC_COPY_TAIL                                  \
    testq %r10, %r10; jz 2f;                          \
1:  movzbl (%r11), %eax; movb %al, (%r9);             \
    incq %r11; incq %r9; decq %r10; jnz 1b;           \
2:

#if MEMCAT_HAVE_SSE2_ASM
/* ========================================================================= */
/* SSE2                                                                      */
/* ========================================================================= */

/* uint64_t memcat_read_sse2_asm(const void *buf, size_t size) */
MC_FUNC_BEGIN(memcat_read_sse2_asm)
    MC_PROLOGUE_XMM6_15
    movq    ARG1, %r9
    movq    ARG2, %r10
    pxor    %xmm0, %xmm0
    pxor    %xmm1, %xmm1
    pxor    %xmm2, %xmm2
    pxor    %xmm3, %xmm3
    pxor    %xmm4, %xmm4
    pxor    %xmm5, %xmm5
    pxor    %xmm6, %xmm6
    pxor    %xmm7, %xmm7
    cmpq    $128, %r10
    jb      20f
    .p2align 4
10:
    movdqu  0(%r9), %xmm8
    movdqu  16(%r9), %xmm9
    movdqu  32(%r9), %xmm10
    movdqu  48(%r9), %xmm11
    movdqu  64(%r9), %xmm12
    movdqu  80(%r9), %xmm13
    movdqu  96(%r9), %xmm14
    movdqu  112(%r9), %xmm15
    pxor    %xmm8, %xmm0
    pxor    %xmm9, %xmm1
    pxor    %xmm10, %xmm2
    pxor    %xmm11, %xmm3
    pxor    %xmm12, %xmm4
    pxor    %xmm13, %xmm5
    pxor    %xmm14, %xmm6
    pxor    %xmm15, %xmm7
    addq    $128, %r9
    subq    $128, %r10
    cmpq    $128, %r10
    jae     10b
20:
    cmpq    $16, %r10
    jb      30f
21:
    movdqu  (%r9), %xmm8
    pxor    %xmm8, %xmm0
    addq    $16, %r9
    subq    $16, %r10
    cmpq    $16, %r10
    jae     21b
30:
    pxor    %xmm1, %xmm0
    pxor    %xmm3, %xmm2
    pxor    %xmm5, %xmm4
    pxor    %xmm7, %xmm6
    pxor    %xmm2, %xmm0
    pxor    %xmm6, %xmm4
    pxor    %xmm4, %xmm0
    movq    %xmm0, %rax
    pshufd  $0x4e, %xmm0, %xmm1
    movq    %xmm1, %rcx
    xorq    %rcx, %rax
    MC_READ_TAIL
    MC_EPILOGUE_XMM6_15
    ret
MC_FUNC_END(memcat_read_sse2_asm)

/* uint64_t memcat_write_sse2_asm(void *buf, size_t size, uint64_t seed) */
MC_FUNC_BEGIN(memcat_write_sse2_asm)
    MC_PROLOGUE_NONE
    movq    ARG1, %r9
    movq    ARG2, %r10
    movq    ARG3, %r11
    movq    %r11, %xmm0
    movq    %r11, %rax
    notq    %rax
    movq    %rax, %xmm1
    punpcklqdq %xmm1, %xmm0         /* xmm0 = { seed, ~seed } */
    cmpq    $128, %r10
    jb      20f
    .p2align 4
10:
    movdqu  %xmm0, 0(%r9)
    movdqu  %xmm0, 16(%r9)
    movdqu  %xmm0, 32(%r9)
    movdqu  %xmm0, 48(%r9)
    movdqu  %xmm0, 64(%r9)
    movdqu  %xmm0, 80(%r9)
    movdqu  %xmm0, 96(%r9)
    movdqu  %xmm0, 112(%r9)
    addq    $128, %r9
    subq    $128, %r10
    cmpq    $128, %r10
    jae     10b
20:
    cmpq    $16, %r10
    jb      30f
21:
    movdqu  %xmm0, (%r9)
    addq    $16, %r9
    subq    $16, %r10
    cmpq    $16, %r10
    jae     21b
30:
    MC_WRITE_TAIL
    xorl    %eax, %eax
    MC_EPILOGUE_NONE
    ret
MC_FUNC_END(memcat_write_sse2_asm)

/* uint64_t memcat_copy_sse2_asm(void *dst, const void *src, size_t size) */
MC_FUNC_BEGIN(memcat_copy_sse2_asm)
    MC_PROLOGUE_XMM6_7(movaps)
    movq    ARG1, %r9
    movq    ARG2, %r11
    movq    ARG3, %r10
    cmpq    $128, %r10
    jb      20f
    .p2align 4
10:
    movdqu  0(%r11), %xmm0
    movdqu  16(%r11), %xmm1
    movdqu  32(%r11), %xmm2
    movdqu  48(%r11), %xmm3
    movdqu  64(%r11), %xmm4
    movdqu  80(%r11), %xmm5
    movdqu  96(%r11), %xmm6
    movdqu  112(%r11), %xmm7
    movdqu  %xmm0, 0(%r9)
    movdqu  %xmm1, 16(%r9)
    movdqu  %xmm2, 32(%r9)
    movdqu  %xmm3, 48(%r9)
    movdqu  %xmm4, 64(%r9)
    movdqu  %xmm5, 80(%r9)
    movdqu  %xmm6, 96(%r9)
    movdqu  %xmm7, 112(%r9)
    addq    $128, %r11
    addq    $128, %r9
    subq    $128, %r10
    cmpq    $128, %r10
    jae     10b
20:
    cmpq    $16, %r10
    jb      30f
21:
    movdqu  (%r11), %xmm0
    movdqu  %xmm0, (%r9)
    addq    $16, %r11
    addq    $16, %r9
    subq    $16, %r10
    cmpq    $16, %r10
    jae     21b
30:
    MC_COPY_TAIL
    xorl    %eax, %eax
    MC_EPILOGUE_XMM6_7(movaps)
    ret
MC_FUNC_END(memcat_copy_sse2_asm)
#endif /* MEMCAT_HAVE_SSE2_ASM */

#if MEMCAT_HAVE_AVX2_ASM
/* ========================================================================= */
/* AVX2                                                                      */
/* ========================================================================= */

/* uint64_t memcat_read_avx2_asm(const void *buf, size_t size) */
MC_FUNC_BEGIN(memcat_read_avx2_asm)
    MC_PROLOGUE_XMM6_7(vmovaps)
    movq    ARG1, %r9
    movq    ARG2, %r10
    vpxor   %xmm0, %xmm0, %xmm0     /* VEX.128 zeroing clears the full ymm */
    vpxor   %xmm1, %xmm1, %xmm1
    vpxor   %xmm2, %xmm2, %xmm2
    vpxor   %xmm3, %xmm3, %xmm3
    vpxor   %xmm4, %xmm4, %xmm4
    vpxor   %xmm5, %xmm5, %xmm5
    vpxor   %xmm6, %xmm6, %xmm6
    vpxor   %xmm7, %xmm7, %xmm7
    cmpq    $256, %r10
    jb      20f
    .p2align 4
10:
    vpxor   0(%r9), %ymm0, %ymm0
    vpxor   32(%r9), %ymm1, %ymm1
    vpxor   64(%r9), %ymm2, %ymm2
    vpxor   96(%r9), %ymm3, %ymm3
    vpxor   128(%r9), %ymm4, %ymm4
    vpxor   160(%r9), %ymm5, %ymm5
    vpxor   192(%r9), %ymm6, %ymm6
    vpxor   224(%r9), %ymm7, %ymm7
    addq    $256, %r9
    subq    $256, %r10
    cmpq    $256, %r10
    jae     10b
20:
    cmpq    $32, %r10
    jb      30f
21:
    vpxor   (%r9), %ymm0, %ymm0
    addq    $32, %r9
    subq    $32, %r10
    cmpq    $32, %r10
    jae     21b
30:
    vpxor   %ymm1, %ymm0, %ymm0
    vpxor   %ymm3, %ymm2, %ymm2
    vpxor   %ymm5, %ymm4, %ymm4
    vpxor   %ymm7, %ymm6, %ymm6
    vpxor   %ymm2, %ymm0, %ymm0
    vpxor   %ymm6, %ymm4, %ymm4
    vpxor   %ymm4, %ymm0, %ymm0
    vextracti128 $1, %ymm0, %xmm1
    vpxor   %xmm1, %xmm0, %xmm0
    vmovq   %xmm0, %rax
    vpextrq $1, %xmm0, %rcx
    xorq    %rcx, %rax
    vzeroupper
    MC_READ_TAIL
    MC_EPILOGUE_XMM6_7(vmovaps)
    ret
MC_FUNC_END(memcat_read_avx2_asm)

/* uint64_t memcat_write_avx2_asm(void *buf, size_t size, uint64_t seed) */
MC_FUNC_BEGIN(memcat_write_avx2_asm)
    MC_PROLOGUE_NONE
    movq    ARG1, %r9
    movq    ARG2, %r10
    movq    ARG3, %r11
    movq    %r11, %rax
    notq    %rax
    vmovq   %r11, %xmm0
    vmovq   %rax, %xmm1
    vpunpcklqdq %xmm1, %xmm0, %xmm0
    vinserti128 $1, %xmm0, %ymm0, %ymm0   /* ymm0 = { seed, ~seed } x 2 */
    cmpq    $256, %r10
    jb      20f
    .p2align 4
10:
    vmovdqu %ymm0, 0(%r9)
    vmovdqu %ymm0, 32(%r9)
    vmovdqu %ymm0, 64(%r9)
    vmovdqu %ymm0, 96(%r9)
    vmovdqu %ymm0, 128(%r9)
    vmovdqu %ymm0, 160(%r9)
    vmovdqu %ymm0, 192(%r9)
    vmovdqu %ymm0, 224(%r9)
    addq    $256, %r9
    subq    $256, %r10
    cmpq    $256, %r10
    jae     10b
20:
    cmpq    $32, %r10
    jb      25f
21:
    vmovdqu %ymm0, (%r9)
    addq    $32, %r9
    subq    $32, %r10
    cmpq    $32, %r10
    jae     21b
25:
    cmpq    $16, %r10
    jb      30f
    vmovdqu %xmm0, (%r9)
    addq    $16, %r9
    subq    $16, %r10
30:
    vzeroupper
    MC_WRITE_TAIL
    xorl    %eax, %eax
    MC_EPILOGUE_NONE
    ret
MC_FUNC_END(memcat_write_avx2_asm)

/* uint64_t memcat_copy_avx2_asm(void *dst, const void *src, size_t size) */
MC_FUNC_BEGIN(memcat_copy_avx2_asm)
    MC_PROLOGUE_XMM6_7(vmovaps)
    movq    ARG1, %r9
    movq    ARG2, %r11
    movq    ARG3, %r10
    cmpq    $256, %r10
    jb      20f
    .p2align 4
10:
    vmovdqu 0(%r11), %ymm0
    vmovdqu 32(%r11), %ymm1
    vmovdqu 64(%r11), %ymm2
    vmovdqu 96(%r11), %ymm3
    vmovdqu 128(%r11), %ymm4
    vmovdqu 160(%r11), %ymm5
    vmovdqu 192(%r11), %ymm6
    vmovdqu 224(%r11), %ymm7
    vmovdqu %ymm0, 0(%r9)
    vmovdqu %ymm1, 32(%r9)
    vmovdqu %ymm2, 64(%r9)
    vmovdqu %ymm3, 96(%r9)
    vmovdqu %ymm4, 128(%r9)
    vmovdqu %ymm5, 160(%r9)
    vmovdqu %ymm6, 192(%r9)
    vmovdqu %ymm7, 224(%r9)
    addq    $256, %r11
    addq    $256, %r9
    subq    $256, %r10
    cmpq    $256, %r10
    jae     10b
20:
    cmpq    $32, %r10
    jb      30f
21:
    vmovdqu (%r11), %ymm0
    vmovdqu %ymm0, (%r9)
    addq    $32, %r11
    addq    $32, %r9
    subq    $32, %r10
    cmpq    $32, %r10
    jae     21b
30:
    vzeroupper
    MC_COPY_TAIL
    xorl    %eax, %eax
    MC_EPILOGUE_XMM6_7(vmovaps)
    ret
MC_FUNC_END(memcat_copy_avx2_asm)
#endif /* MEMCAT_HAVE_AVX2_ASM */

#if MEMCAT_HAVE_AVX512_ASM
/* ========================================================================= */
/* AVX-512F                                                                  */
/* ========================================================================= */

/* uint64_t memcat_read_avx512_asm(const void *buf, size_t size) */
MC_FUNC_BEGIN(memcat_read_avx512_asm)
    MC_PROLOGUE_NONE
    movq    ARG1, %r9
    movq    ARG2, %r10
    vpxorq  %zmm16, %zmm16, %zmm16
    vpxorq  %zmm17, %zmm17, %zmm17
    vpxorq  %zmm18, %zmm18, %zmm18
    vpxorq  %zmm19, %zmm19, %zmm19
    vpxorq  %zmm20, %zmm20, %zmm20
    vpxorq  %zmm21, %zmm21, %zmm21
    vpxorq  %zmm22, %zmm22, %zmm22
    vpxorq  %zmm23, %zmm23, %zmm23
    cmpq    $512, %r10
    jb      20f
    .p2align 4
10:
    vpxorq  0(%r9), %zmm16, %zmm16
    vpxorq  64(%r9), %zmm17, %zmm17
    vpxorq  128(%r9), %zmm18, %zmm18
    vpxorq  192(%r9), %zmm19, %zmm19
    vpxorq  256(%r9), %zmm20, %zmm20
    vpxorq  320(%r9), %zmm21, %zmm21
    vpxorq  384(%r9), %zmm22, %zmm22
    vpxorq  448(%r9), %zmm23, %zmm23
    addq    $512, %r9
    subq    $512, %r10
    cmpq    $512, %r10
    jae     10b
20:
    cmpq    $64, %r10
    jb      30f
21:
    vpxorq  (%r9), %zmm16, %zmm16
    addq    $64, %r9
    subq    $64, %r10
    cmpq    $64, %r10
    jae     21b
30:
    vpxorq  %zmm17, %zmm16, %zmm16
    vpxorq  %zmm19, %zmm18, %zmm18
    vpxorq  %zmm21, %zmm20, %zmm20
    vpxorq  %zmm23, %zmm22, %zmm22
    vpxorq  %zmm18, %zmm16, %zmm16
    vpxorq  %zmm22, %zmm20, %zmm20
    vpxorq  %zmm20, %zmm16, %zmm16
    /* Horizontal XOR of the eight 64-bit lanes with AVX-512F shuffles:
     * swap 256-bit halves, then 128-bit pairs, then qwords in each lane. */
    vshufi64x2 $0x4e, %zmm16, %zmm16, %zmm17
    vpxorq  %zmm17, %zmm16, %zmm16
    vshufi64x2 $0xb1, %zmm16, %zmm16, %zmm17
    vpxorq  %zmm17, %zmm16, %zmm16
    vpshufd $0x4e, %zmm16, %zmm17
    vpxorq  %zmm17, %zmm16, %zmm16
    vmovdqa64 %zmm16, %zmm0
    vmovq   %xmm0, %rax
    vzeroupper
    MC_READ_TAIL
    MC_EPILOGUE_NONE
    ret
MC_FUNC_END(memcat_read_avx512_asm)

/* uint64_t memcat_write_avx512_asm(void *buf, size_t size, uint64_t seed) */
MC_FUNC_BEGIN(memcat_write_avx512_asm)
    MC_PROLOGUE_NONE
    movq    ARG1, %r9
    movq    ARG2, %r10
    movq    ARG3, %r11
    movq    %r11, %rax
    notq    %rax
    vmovq   %r11, %xmm0
    vmovq   %rax, %xmm1
    vpunpcklqdq %xmm1, %xmm0, %xmm0
    vshufi64x2 $0x00, %zmm0, %zmm0, %zmm0   /* zmm0 = { seed, ~seed } x 4 */
    cmpq    $512, %r10
    jb      20f
    .p2align 4
10:
    vmovdqu64 %zmm0, 0(%r9)
    vmovdqu64 %zmm0, 64(%r9)
    vmovdqu64 %zmm0, 128(%r9)
    vmovdqu64 %zmm0, 192(%r9)
    vmovdqu64 %zmm0, 256(%r9)
    vmovdqu64 %zmm0, 320(%r9)
    vmovdqu64 %zmm0, 384(%r9)
    vmovdqu64 %zmm0, 448(%r9)
    addq    $512, %r9
    subq    $512, %r10
    cmpq    $512, %r10
    jae     10b
20:
    cmpq    $64, %r10
    jb      25f
21:
    vmovdqu64 %zmm0, (%r9)
    addq    $64, %r9
    subq    $64, %r10
    cmpq    $64, %r10
    jae     21b
25:
    /* Fewer than 64 bytes: 16-byte blocks keep the {seed, ~seed} phase. */
    cmpq    $16, %r10
    jb      30f
26:
    vmovdqu %xmm0, (%r9)
    addq    $16, %r9
    subq    $16, %r10
    cmpq    $16, %r10
    jae     26b
30:
    vzeroupper
    MC_WRITE_TAIL
    xorl    %eax, %eax
    MC_EPILOGUE_NONE
    ret
MC_FUNC_END(memcat_write_avx512_asm)

/* uint64_t memcat_copy_avx512_asm(void *dst, const void *src, size_t size) */
MC_FUNC_BEGIN(memcat_copy_avx512_asm)
    MC_PROLOGUE_NONE
    movq    ARG1, %r9
    movq    ARG2, %r11
    movq    ARG3, %r10
    cmpq    $512, %r10
    jb      20f
    .p2align 4
10:
    vmovdqu64 0(%r11), %zmm16
    vmovdqu64 64(%r11), %zmm17
    vmovdqu64 128(%r11), %zmm18
    vmovdqu64 192(%r11), %zmm19
    vmovdqu64 256(%r11), %zmm20
    vmovdqu64 320(%r11), %zmm21
    vmovdqu64 384(%r11), %zmm22
    vmovdqu64 448(%r11), %zmm23
    vmovdqu64 %zmm16, 0(%r9)
    vmovdqu64 %zmm17, 64(%r9)
    vmovdqu64 %zmm18, 128(%r9)
    vmovdqu64 %zmm19, 192(%r9)
    vmovdqu64 %zmm20, 256(%r9)
    vmovdqu64 %zmm21, 320(%r9)
    vmovdqu64 %zmm22, 384(%r9)
    vmovdqu64 %zmm23, 448(%r9)
    addq    $512, %r11
    addq    $512, %r9
    subq    $512, %r10
    cmpq    $512, %r10
    jae     10b
20:
    cmpq    $64, %r10
    jb      30f
21:
    vmovdqu64 (%r11), %zmm16
    vmovdqu64 %zmm16, (%r9)
    addq    $64, %r11
    addq    $64, %r9
    subq    $64, %r10
    cmpq    $64, %r10
    jae     21b
30:
    vzeroupper
    MC_COPY_TAIL
    xorl    %eax, %eax
    MC_EPILOGUE_NONE
    ret
MC_FUNC_END(memcat_copy_avx512_asm)
#endif /* MEMCAT_HAVE_AVX512_ASM */

#if defined(__APPLE__)
.subsections_via_symbols
#elif !defined(_WIN32)
.section .note.GNU-stack,"",@progbits
#if defined(__CET__)
/* GNU property note: this object supports the CET features the compiler was
 * asked for (bit 0 IBT via endbr64 at every entry, bit 1 SHSTK since every
 * function returns with a plain ret). */
.section .note.gnu.property,"a"
.p2align 3
.long 4                 /* n_namesz */
.long 16                /* n_descsz */
.long 5                 /* NT_GNU_PROPERTY_TYPE_0 */
.asciz "GNU"
.long 0xc0000002        /* GNU_PROPERTY_X86_FEATURE_1_AND */
.long 4
.long __CET__
.p2align 3
#endif
#endif
