#ifndef MEMCAT_COMPILER_H
#define MEMCAT_COMPILER_H

#include "memcat/feature.h"

/*
 * Small compiler portability shims shared by all backends and platform code.
 * Kept free of C library dependencies beyond <stddef.h>/<stdint.h>.
 */

#if defined(_MSC_VER) && !defined(__clang__)
#define MEMCAT_ALIGNAS(n) __declspec(align(n))
#define MEMCAT_RESTRICT __restrict
#define MEMCAT_NOINLINE __declspec(noinline)
#else
#define MEMCAT_ALIGNAS(n) _Alignas(n)
#define MEMCAT_RESTRICT restrict
#define MEMCAT_NOINLINE __attribute__((noinline))
#endif

#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#define MEMCAT_COMPILER_BARRIER() _ReadWriteBarrier()
#elif defined(__GNUC__) || defined(__clang__)
#define MEMCAT_COMPILER_BARRIER() __asm__ __volatile__("" ::: "memory")
#else
#define MEMCAT_COMPILER_BARRIER() ((void)0)
#endif

#if defined(_WIN32)
#define MEMCAT_OS_WINDOWS 1
#else
#define MEMCAT_OS_WINDOWS 0
#endif

#if defined(__APPLE__)
#define MEMCAT_OS_MACOS 1
#else
#define MEMCAT_OS_MACOS 0
#endif

#if defined(__linux__)
#define MEMCAT_OS_LINUX 1
#else
#define MEMCAT_OS_LINUX 0
#endif

#if defined(__FreeBSD__)
#define MEMCAT_OS_FREEBSD 1
#else
#define MEMCAT_OS_FREEBSD 0
#endif

#endif /* MEMCAT_COMPILER_H */
