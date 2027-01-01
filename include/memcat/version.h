#ifndef MEMCAT_VERSION_H
#define MEMCAT_VERSION_H

#ifndef MEMCAT_VERSION_STRING
#define MEMCAT_VERSION_STRING "0.0.0-dev"
#endif

#ifndef MEMCAT_BUILD_TYPE_NAME
#define MEMCAT_BUILD_TYPE_NAME "unspecified"
#endif

#ifndef MEMCAT_HAVE_NEON
#define MEMCAT_HAVE_NEON 0
#endif

#ifndef MEMCAT_HAVE_ASM
#define MEMCAT_HAVE_ASM 0
#endif

#ifndef MEMCAT_HAVE_SVE
#define MEMCAT_HAVE_SVE 0
#endif

#ifndef MEMCAT_HAVE_SVE2
#define MEMCAT_HAVE_SVE2 0
#endif

#ifndef MEMCAT_HAVE_SSE2
#define MEMCAT_HAVE_SSE2 0
#endif

#ifndef MEMCAT_HAVE_AVX2
#define MEMCAT_HAVE_AVX2 0
#endif

#ifndef MEMCAT_HAVE_AVX512
#define MEMCAT_HAVE_AVX512 0
#endif

#ifndef MEMCAT_HAVE_RVV
#define MEMCAT_HAVE_RVV 0
#endif

#ifndef MEMCAT_HAVE_VSX
#define MEMCAT_HAVE_VSX 0
#endif

/* Hand-written assembly twins of the intrinsics backends (MEMCAT_ENABLE_ASM). */
#ifndef MEMCAT_HAVE_SSE2_ASM
#define MEMCAT_HAVE_SSE2_ASM 0
#endif

#ifndef MEMCAT_HAVE_AVX2_ASM
#define MEMCAT_HAVE_AVX2_ASM 0
#endif

#ifndef MEMCAT_HAVE_AVX512_ASM
#define MEMCAT_HAVE_AVX512_ASM 0
#endif

#ifndef MEMCAT_HAVE_SVE_ASM
#define MEMCAT_HAVE_SVE_ASM 0
#endif

#ifndef MEMCAT_HAVE_SVE2_ASM
#define MEMCAT_HAVE_SVE2_ASM 0
#endif

#ifndef MEMCAT_HAVE_RVV_ASM
#define MEMCAT_HAVE_RVV_ASM 0
#endif

#ifndef MEMCAT_HAVE_VSX_ASM
#define MEMCAT_HAVE_VSX_ASM 0
#endif

/* Compile-time target architecture predicates (0/1). */
#ifndef MEMCAT_ARCH_IS_AARCH64
#if defined(__aarch64__) || defined(_M_ARM64)
#define MEMCAT_ARCH_IS_AARCH64 1
#else
#define MEMCAT_ARCH_IS_AARCH64 0
#endif
#endif

#ifndef MEMCAT_ARCH_IS_X86_64
#if defined(__x86_64__) || defined(_M_X64)
#define MEMCAT_ARCH_IS_X86_64 1
#else
#define MEMCAT_ARCH_IS_X86_64 0
#endif
#endif

#ifndef MEMCAT_ARCH_IS_RISCV64
#if defined(__riscv) && (__riscv_xlen == 64)
#define MEMCAT_ARCH_IS_RISCV64 1
#else
#define MEMCAT_ARCH_IS_RISCV64 0
#endif
#endif

#ifndef MEMCAT_ARCH_IS_PPC64LE
#if (defined(__powerpc64__) || defined(__ppc64__) || defined(_ARCH_PPC64)) && \
    (defined(__LITTLE_ENDIAN__) || defined(_LITTLE_ENDIAN))
#define MEMCAT_ARCH_IS_PPC64LE 1
#else
#define MEMCAT_ARCH_IS_PPC64LE 0
#endif
#endif

/* Host architecture name recorded at build time. */
#ifndef MEMCAT_HOST_ARCH
#if defined(__aarch64__) || defined(_M_ARM64)
#define MEMCAT_HOST_ARCH "aarch64"
#elif defined(__x86_64__) || defined(_M_X64)
#define MEMCAT_HOST_ARCH "x86_64"
#elif defined(__riscv) && (__riscv_xlen == 64)
#define MEMCAT_HOST_ARCH "riscv64"
#elif (defined(__powerpc64__) || defined(__ppc64__)) && defined(__LITTLE_ENDIAN__)
#define MEMCAT_HOST_ARCH "ppc64le"
#else
#define MEMCAT_HOST_ARCH "unknown"
#endif
#endif

#define MEMCAT_NAME "MemCat"
#define MEMCAT_SCHEMA "memcat.v1"

#endif /* MEMCAT_VERSION_H */
