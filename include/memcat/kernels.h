#ifndef MEMCAT_KERNELS_H
#define MEMCAT_KERNELS_H

#include "memcat/feature.h"
#include "memcat/compiler.h"
#include "memcat/memcat.h"
#include "memcat/version.h"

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
 *     Every backend returns the same sink: the XOR of every full little-endian
 *     64-bit word, followed by the XOR of the remaining 0..7 bytes.  The sink
 *     value is not part of the benchmark metric.
 *
 * write(buf, size, seed):
 *     Fills [buf, buf + size) with a repeating 16-byte block consisting of the
 *     little-endian 64-bit word `seed` followed by its bitwise complement
 *     `~seed`.  A non-trivial runtime pattern is used on purpose: it cannot be
 *     strength-reduced into memset()/bzero()/DC ZVA by the compiler.
 *
 * copy(dst, src, size):
 *     Copies size bytes from src to dst.  Regions must not overlap.
 *
 * Backend implementations live in separate translation units compiled with
 * per-file ISA flags (never global -march/-mavx flags):
 *   scalar           portable C17 64-bit baseline
 *   neon / asm       AArch64 NEON intrinsics and optional hand-written asm
 *   sve / sve2       AArch64 SVE and SVE2 (runtime vector length)
 *   sse2/avx2/avx512 x86-64 SSE2, AVX2 and AVX-512F
 *   <isa>-asm        hand-written assembly twins of sse2, avx2, avx512, sve,
 *                    sve2, rvv and vsx (src/kernels_*_asm.S, MEMCAT_ENABLE_ASM=ON)
 *   rvv              RISC-V Vector 1.0 (runtime vector length)
 *   vsx              POWER VSX (ppc64le)
 */
typedef uint64_t (*memcat_read_fn)(const void *buf, size_t size);
typedef uint64_t (*memcat_write_fn)(void *buf, size_t size, uint64_t seed);
typedef uint64_t (*memcat_copy_fn)(void *dst, const void *src, size_t size);

typedef struct {
    const char *name;        /* canonical backend name, e.g. "neon" */
    const char *description; /* short description for reports */
    memcat_read_fn read;
    memcat_write_fn write;
    memcat_copy_fn copy;
} memcat_kernel_ops;

/* Per-backend compile-time and runtime availability information. */
typedef struct {
    memcat_kernel_t id;
    const char *name;
    const char *arch;  /* "aarch64", "x86_64", "riscv64", "ppc64le", "portable" */
    const char *isa;   /* instruction-set label, e.g. "NEON", "AVX2" */
    const char *description;
    bool compiled;         /* backend object compiled into this binary */
    bool runtime_supported; /* CPU and OS support confirmed at runtime */
    bool available;        /* compiled && runtime_supported */
    uint64_t vector_length_bytes; /* SVE/RVV runtime vector length when known */
    char reason[256];      /* empty when available, otherwise why not */
} memcat_kernel_status;

/* Number of selectable non-auto backends, in a stable reporting order. */
size_t memcat_kernel_status_count(void);
void memcat_kernel_status_get(size_t index, memcat_kernel_status *out);

/* True if the backend (or AUTO) can be selected successfully on this build/machine. */
bool memcat_kernel_is_available(memcat_kernel_t kernel);

/*
 * Resolve AUTO (architecture default policy, never assuming the widest ISA is
 * fastest) or validate an explicit backend request.  On failure returns false
 * and fills err with a helpful explanation (not compiled, wrong architecture,
 * or unsupported by this CPU/OS).
 */
bool memcat_kernels_select(memcat_kernel_t requested, memcat_kernel_ops *out, char *err,
                           size_t errlen);

/* Name of the backend AUTO would pick on this build and machine. */
const char *memcat_kernel_default_name(void);

/* Raw backend entry points. */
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

#if MEMCAT_HAVE_SVE
uint64_t memcat_read_sve(const void *buf, size_t size);
uint64_t memcat_write_sve(void *buf, size_t size, uint64_t seed);
uint64_t memcat_copy_sve(void *dst, const void *src, size_t size);
size_t memcat_sve_vlen_bytes(void);
#endif

#if MEMCAT_HAVE_SVE2
uint64_t memcat_read_sve2(const void *buf, size_t size);
uint64_t memcat_write_sve2(void *buf, size_t size, uint64_t seed);
uint64_t memcat_copy_sve2(void *dst, const void *src, size_t size);
size_t memcat_sve2_vlen_bytes(void);
#endif

#if MEMCAT_HAVE_SSE2
uint64_t memcat_read_sse2(const void *buf, size_t size);
uint64_t memcat_write_sse2(void *buf, size_t size, uint64_t seed);
uint64_t memcat_copy_sse2(void *dst, const void *src, size_t size);
#endif

#if MEMCAT_HAVE_AVX2
uint64_t memcat_read_avx2(const void *buf, size_t size);
uint64_t memcat_write_avx2(void *buf, size_t size, uint64_t seed);
uint64_t memcat_copy_avx2(void *dst, const void *src, size_t size);
#endif

#if MEMCAT_HAVE_AVX512
uint64_t memcat_read_avx512(const void *buf, size_t size);
uint64_t memcat_write_avx512(void *buf, size_t size, uint64_t seed);
uint64_t memcat_copy_avx512(void *dst, const void *src, size_t size);
#endif

#if MEMCAT_HAVE_SSE2_ASM
uint64_t memcat_read_sse2_asm(const void *buf, size_t size);
uint64_t memcat_write_sse2_asm(void *buf, size_t size, uint64_t seed);
uint64_t memcat_copy_sse2_asm(void *dst, const void *src, size_t size);
#endif

#if MEMCAT_HAVE_AVX2_ASM
uint64_t memcat_read_avx2_asm(const void *buf, size_t size);
uint64_t memcat_write_avx2_asm(void *buf, size_t size, uint64_t seed);
uint64_t memcat_copy_avx2_asm(void *dst, const void *src, size_t size);
#endif

#if MEMCAT_HAVE_AVX512_ASM
uint64_t memcat_read_avx512_asm(const void *buf, size_t size);
uint64_t memcat_write_avx512_asm(void *buf, size_t size, uint64_t seed);
uint64_t memcat_copy_avx512_asm(void *dst, const void *src, size_t size);
#endif

#if MEMCAT_HAVE_SVE_ASM
uint64_t memcat_read_sve_asm(const void *buf, size_t size);
uint64_t memcat_write_sve_asm(void *buf, size_t size, uint64_t seed);
uint64_t memcat_copy_sve_asm(void *dst, const void *src, size_t size);
#endif

#if MEMCAT_HAVE_SVE2_ASM
uint64_t memcat_read_sve2_asm(const void *buf, size_t size);
uint64_t memcat_write_sve2_asm(void *buf, size_t size, uint64_t seed);
uint64_t memcat_copy_sve2_asm(void *dst, const void *src, size_t size);
#endif

#if MEMCAT_HAVE_RVV_ASM
uint64_t memcat_read_rvv_asm(const void *buf, size_t size);
uint64_t memcat_write_rvv_asm(void *buf, size_t size, uint64_t seed);
uint64_t memcat_copy_rvv_asm(void *dst, const void *src, size_t size);
#endif

#if MEMCAT_HAVE_VSX_ASM
uint64_t memcat_read_vsx_asm(const void *buf, size_t size);
uint64_t memcat_write_vsx_asm(void *buf, size_t size, uint64_t seed);
uint64_t memcat_copy_vsx_asm(void *dst, const void *src, size_t size);
#endif

#if MEMCAT_HAVE_RVV
uint64_t memcat_read_rvv(const void *buf, size_t size);
uint64_t memcat_write_rvv(void *buf, size_t size, uint64_t seed);
uint64_t memcat_copy_rvv(void *dst, const void *src, size_t size);
size_t memcat_rvv_vlen_bytes(void);
#endif

#if MEMCAT_HAVE_VSX
uint64_t memcat_read_vsx(const void *buf, size_t size);
uint64_t memcat_write_vsx(void *buf, size_t size, uint64_t seed);
uint64_t memcat_copy_vsx(void *dst, const void *src, size_t size);
#endif

/* Compiler barrier that keeps memory side effects without touching hot loops. */
static inline void memcat_keep(const void *ptr, size_t size)
{
#if defined(_MSC_VER) && !defined(__clang__)
    (void)ptr;
    (void)size;
    _ReadWriteBarrier();
#elif defined(__GNUC__) || defined(__clang__)
    __asm__ __volatile__("" : : "r"(ptr), "r"(size) : "memory");
#else
    (void)ptr;
    (void)size;
#endif
}

#endif /* MEMCAT_KERNELS_H */
