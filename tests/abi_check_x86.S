/*
 * Calling-convention checker for the x86-64 assembly kernels (test only).
 *
 * uint64_t memcat_abi_check_call(const void *fn, uint64_t a, uint64_t b,
 *                                uint64_t c, uint64_t *clobbered);
 *
 * Loads a distinct sentinel into every callee-saved register of the platform
 * ABI, calls fn(a, b, c), and then compares each register with its sentinel.
 * Bit i of *clobbered is set when register i (see tests/test_asm_abi.c) was
 * not preserved; bit 63 is set when rsp changed.  Returns fn's return value.
 *
 *   System V: rbx rbp r12 r13 r14 r15                       (bits 0-5)
 *   Windows:  rbx rbp rdi rsi r12 r13 r14 r15 (bits 0-7), xmm6-xmm15 (bits 8-17,
 *             both 64-bit halves checked)
 */

#if defined(__APPLE__)
#define MC_SYM(name) _##name
#else
#define MC_SYM(name) name
#endif

#define SENT(n) $(0x5EB7100000000000 + (n))

.text
.globl MC_SYM(memcat_abi_check_call)
.p2align 4
MC_SYM(memcat_abi_check_call):

#if defined(_WIN32)
    /* rcx = fn, rdx = a, r8 = b, r9 = c, [rsp+40] = clobbered */
    pushq   %rbx
    pushq   %rbp
    pushq   %rdi
    pushq   %rsi
    pushq   %r12
    pushq   %r13
    pushq   %r14
    pushq   %r15
    /* 8 pushes + return address: rsp == 0 mod 16 after subtracting 200.
     * [rsp+0..31] shadow space, [rsp+32..191] caller xmm6-15, [rsp+192] rsp copy. */
    subq    $200, %rsp
    movaps  %xmm6, 32(%rsp)
    movaps  %xmm7, 48(%rsp)
    movaps  %xmm8, 64(%rsp)
    movaps  %xmm9, 80(%rsp)
    movaps  %xmm10, 96(%rsp)
    movaps  %xmm11, 112(%rsp)
    movaps  %xmm12, 128(%rsp)
    movaps  %xmm13, 144(%rsp)
    movaps  %xmm14, 160(%rsp)
    movaps  %xmm15, 176(%rsp)

    movq    %rcx, %rax              /* fn */
    movq    %rdx, %rcx              /* a */
    movq    %r8, %rdx               /* b */
    movq    %r9, %r8                /* c */

#define LOADX(n) movq SENT(0x100 + n), %r10; movq %r10, %xmm##n;              \
                 movq SENT(0x200 + n), %r10; movq %r10, %xmm0; pslldq $8, %xmm0; \
                 por %xmm0, %xmm##n
    LOADX(6)
    LOADX(7)
    LOADX(8)
    LOADX(9)
    LOADX(10)
    LOADX(11)
    LOADX(12)
    LOADX(13)
    LOADX(14)
    LOADX(15)
    movq    SENT(0), %rbx
    movq    SENT(1), %rbp
    movq    SENT(2), %rdi
    movq    SENT(3), %rsi
    movq    SENT(4), %r12
    movq    SENT(5), %r13
    movq    SENT(6), %r14
    movq    SENT(7), %r15
    movq    %rsp, 192(%rsp)

    callq   *%rax

    /* rax = fn result (kept); r11 = mask; r10 scratch. */
    xorl    %r11d, %r11d
#define CHECKG(reg, n, bit) movq SENT(n), %r10; cmpq %r10, reg; je 1f; btsq $bit, %r11; 1:
    CHECKG(%rbx, 0, 0)
    CHECKG(%rbp, 1, 1)
    CHECKG(%rdi, 2, 2)
    CHECKG(%rsi, 3, 3)
    CHECKG(%r12, 4, 4)
    CHECKG(%r13, 5, 5)
    CHECKG(%r14, 6, 6)
    CHECKG(%r15, 7, 7)
    /* low half: movq; high half: shift down into xmm0 then movq */
#define CHECKX(n, bit) movq %xmm##n, %r10; movq SENT(0x100 + n), %rcx; cmpq %rcx, %r10; \
                       jne 2f; movdqa %xmm##n, %xmm0; psrldq $8, %xmm0; movq %xmm0, %r10;  \
                       movq SENT(0x200 + n), %rcx; cmpq %rcx, %r10; je 3f;                   \
                       2: btsq $bit, %r11; 3:
    CHECKX(6, 8)
    CHECKX(7, 9)
    CHECKX(8, 10)
    CHECKX(9, 11)
    CHECKX(10, 12)
    CHECKX(11, 13)
    CHECKX(12, 14)
    CHECKX(13, 15)
    CHECKX(14, 16)
    CHECKX(15, 17)
    cmpq    %rsp, 192(%rsp)
    je      4f
    btsq    $63, %r11
4:
    movq    304(%rsp), %rcx         /* clobbered (5th argument) */
    movq    %r11, (%rcx)

    movaps  32(%rsp), %xmm6
    movaps  48(%rsp), %xmm7
    movaps  64(%rsp), %xmm8
    movaps  80(%rsp), %xmm9
    movaps  96(%rsp), %xmm10
    movaps  112(%rsp), %xmm11
    movaps  128(%rsp), %xmm12
    movaps  144(%rsp), %xmm13
    movaps  160(%rsp), %xmm14
    movaps  176(%rsp), %xmm15
    addq    $200, %rsp
    popq    %r15
    popq    %r14
    popq    %r13
    popq    %r12
    popq    %rsi
    popq    %rdi
    popq    %rbp
    popq    %rbx
    ret

#else
    /* rdi = fn, rsi = a, rdx = b, rcx = c, r8 = clobbered */
    pushq   %rbx
    pushq   %rbp
    pushq   %r12
    pushq   %r13
    pushq   %r14
    pushq   %r15
    /* 6 pushes + return address: rsp == 0 mod 16 after subtracting 24.
     * [rsp+0] clobbered pointer, [rsp+8] rsp copy. */
    subq    $24, %rsp
    movq    %r8, 0(%rsp)

    movq    %rdi, %rax              /* fn */
    movq    %rsi, %rdi              /* a */
    movq    %rdx, %rsi              /* b */
    movq    %rcx, %rdx              /* c */
    movq    SENT(0), %rbx
    movq    SENT(1), %rbp
    movq    SENT(4), %r12
    movq    SENT(5), %r13
    movq    SENT(6), %r14
    movq    SENT(7), %r15
    movq    %rsp, 8(%rsp)

    callq   *%rax

    xorl    %r11d, %r11d
#define CHECKG(reg, n, bit) movq SENT(n), %r10; cmpq %r10, reg; je 1f; btsq $bit, %r11; 1:
    CHECKG(%rbx, 0, 0)
    CHECKG(%rbp, 1, 1)
    CHECKG(%r12, 4, 2)
    CHECKG(%r13, 5, 3)
    CHECKG(%r14, 6, 4)
    CHECKG(%r15, 7, 5)
    cmpq    %rsp, 8(%rsp)
    je      4f
    btsq    $63, %r11
4:
    movq    0(%rsp), %rcx
    movq    %r11, (%rcx)

    addq    $24, %rsp
    popq    %r15
    popq    %r14
    popq    %r13
    popq    %r12
    popq    %rbp
    popq    %rbx
    ret
#endif

/*
 * Negative control: violates the ABI on purpose by overwriting rbx, r15 and
 * (Windows) the high half of xmm15.  Safe to call only through
 * memcat_abi_check_call, which restores the caller's registers afterwards.
 */
.globl MC_SYM(memcat_abi_bad_clobber)
.p2align 4
MC_SYM(memcat_abi_bad_clobber):
    movq    $1, %rbx
    movq    $2, %r15
#if defined(_WIN32)
    movq    $3, %rax
    movq    %rax, %xmm0
    pslldq  $8, %xmm0
    pxor    %xmm0, %xmm15
#endif
    xorl    %eax, %eax
    ret

#if defined(__APPLE__)
.subsections_via_symbols
#elif !defined(_WIN32)
.section .note.GNU-stack,"",@progbits
#endif
