#ifndef MEMCAT_KERNELS_H
#define MEMCAT_KERNELS_H

#include "memcat/feature.h"
#include "memcat/memcat.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Memory kernel contract
 * ----------------------
 * Buffers may have arbitrary alignment and size (including odd sizes and
 * zero), although benchmark buffers are aligned and large.
 *
 * read(buf, size):
 *     Reads every byte in [buf, buf + size) exactly once.  Returns a sink
 *     value derived from all loaded data so the loads cannot be eliminated.
 *     All backends return the same sink: the XOR of every full little-endian
 *     64-bit word, followed by the XOR of the remaining 0..7 bytes.  The
 *     sink value is not part of the benchmark metric.
 *
 * write(buf, size, seed):
 *     Fills [buf, buf + size) with a repeating 16-byte block consisting of the
 *     little-endian 64-bit word `seed` followed by its bitwise complement
 *     `~seed`.  A non-trivial runtime pattern is used on purpose: it cannot be
 *     strength-reduced into memset()/bzero()/DC ZVA by the compiler.
 *
 * copy(dst, size):
 *     Copies size bytes from src to dst.  Regions must not overlap.
 *
 * read/write/copy are implemented in three independent backends:
 *   - neon:   C17 with ARM NEON intrinsics (128-bit vectors, unrolled)
 *   - scalar: C17 scalar baseline compiled with auto-vectorization disabled
 *   - asm:    hand-written AArch64 NEON assembly (only when built with
 *             -DMEMCAT_ENABLE_ASM=ON)
 */
typedef uint64_t (*memcat_read_fn)(const void *buf, size_t size);
typedef uint64_t (*memcat_write_fn)(void *buf, size_t size, uint64_t seed);
typedef uint64_t (*memcat_copy_fn)(void *dst, const void *src, size_t size);

typedef struct {
    const char *name;        /* "neon", "scalar" or "asm" */
    const char *description; /* short description for reports */
    memcat_read_fn read;
    memcat_write_fn write;
    memcat_copy_fn copy;
} memcat_kernel_ops;

/* True if the backend is compiled into this binary and usable on this CPU. */
bool memcat_kernel_is_available(memcat_kernel_t kernel);

/*
 * Resolve AUTO (NEON when available, otherwise scalar) or validate an explicit
 * backend request.  On failure returns false and fills err.
 */
bool memcat_kernels_select(memcat_kernel_t requested, memcat_kernel_ops *out,
                           char *err, size_t errlen);

/* Raw backend entry points (used by tests and the dispatcher). */
uint64_t memcat_read_scalar(const void *buf, size_t size);
uint64_t memcat_write_scalar(void *buf, size_t size, uint64_t seed);
uint64_t memcat_copy_scalar(void *dst, const void *src, size_t size);

#if MEMCAT_HAVE_NEON
uint64_t memcat_read_neon(const void *buf, size_t size);
uint64_t memcat_write_neon(void *buf, size_t size, uint64_t seed);
uint64_t memcat_copy_neon(void *dst, const void *src, size_t size);
#endif

#if MEMCAT_HAVE_ASM
uint64_t memcat_read_asm(const void *buf, size_t size);
uint64_t memcat_write_asm(void *buf, size_t size, uint64_t seed);
uint64_t memcat_copy_asm(void *dst, const void *src, size_t size);
#endif

/* Compiler barrier that keeps memory side effects without touching hot loops. */
static inline void memcat_keep(const void *ptr, size_t size)
{
#if defined(__GNUC__) || defined(__clang__)
    __asm__ __volatile__("" : : "r"(ptr), "r"(size) : "memory");
#else
    (void)ptr;
    (void)size;
#endif
}

#endif /* MEMCAT_KERNELS_H */
