#include "memcat/feature.h"
#include "memcat/kernels.h"
#include "memcat/cpu_features.h"
#include "memcat/util.h"

#include <stdio.h>
#include <string.h>

#if !defined(MEMCAT_HAVE_NEON)
#define MEMCAT_HAVE_NEON 0
#endif
#if !defined(MEMCAT_HAVE_ASM)
#define MEMCAT_HAVE_ASM 0
#endif

#define MEMCAT_KERNEL_EMPTY_FNS NULL, NULL, NULL

static const char *const SCALAR_DESCRIPTION =
    "portable scalar 64-bit baseline, 8x unrolled (64 B/iteration), auto-vectorization disabled";
#if MEMCAT_HAVE_NEON
static const char *const NEON_DESCRIPTION =
    "AArch64 NEON 128-bit intrinsics, 8x unrolled (128 B/iteration)";
#endif
#if MEMCAT_HAVE_ASM
static const char *const ASM_DESCRIPTION =
    "hand-written AArch64 NEON assembly, 128 B/iteration using LDP/STP q pairs";
#endif
#if MEMCAT_HAVE_SVE
static const char *const SVE_DESCRIPTION =
    "AArch64 SVE intrinsics, runtime vector length, 8 independent accumulators";
#endif
#if MEMCAT_HAVE_SVE2
static const char *const SVE2_DESCRIPTION =
    "AArch64 SVE2 intrinsics, runtime vector length, 8 accumulators, BCAX fold";
#endif
#if MEMCAT_HAVE_SSE2
static const char *const SSE2_DESCRIPTION =
    "x86-64 SSE2 intrinsics, 8x unrolled (128 B/iteration)";
#endif
#if MEMCAT_HAVE_AVX2
static const char *const AVX2_DESCRIPTION =
    "x86-64 AVX2 intrinsics, 8 accumulators (256 B/iteration)";
#endif
#if MEMCAT_HAVE_AVX512
static const char *const AVX512_DESCRIPTION =
    "x86-64 AVX-512F intrinsics, 8 accumulators (512 B/iteration)";
#endif
#if MEMCAT_HAVE_RVV
static const char *const RVV_DESCRIPTION =
    "RISC-V Vector 1.0 intrinsics, runtime vector length, 8 accumulators";
#endif
#if MEMCAT_HAVE_VSX
static const char *const VSX_DESCRIPTION =
    "POWER VSX intrinsics, 8x unrolled (128 B/iteration)";
#endif
#if MEMCAT_HAVE_SVE_ASM
static const char *const SVE_ASM_DESCRIPTION =
    "hand-written AArch64 SVE assembly, runtime vector length, 8 accumulators";
#endif
#if MEMCAT_HAVE_SVE2_ASM
static const char *const SVE2_ASM_DESCRIPTION =
    "hand-written AArch64 SVE2 assembly, runtime vector length, 8 accumulators, EOR3 fold";
#endif
#if MEMCAT_HAVE_RVV_ASM
static const char *const RVV_ASM_DESCRIPTION =
    "hand-written RISC-V RVV 1.0 assembly, runtime vector length, 8 accumulators";
#endif
#if MEMCAT_HAVE_VSX_ASM
static const char *const VSX_ASM_DESCRIPTION =
    "hand-written POWER8 VSX assembly, 8 accumulators (128 B/iteration)";
#endif
#if MEMCAT_HAVE_SSE2_ASM
static const char *const SSE2_ASM_DESCRIPTION =
    "hand-written x86-64 SSE2 assembly, 8 xmm accumulators (128 B/iteration)";
#endif
#if MEMCAT_HAVE_AVX2_ASM
static const char *const AVX2_ASM_DESCRIPTION =
    "hand-written x86-64 AVX2 assembly, 8 ymm accumulators (256 B/iteration)";
#endif
#if MEMCAT_HAVE_AVX512_ASM
static const char *const AVX512_ASM_DESCRIPTION =
    "hand-written x86-64 AVX-512F assembly, 8 zmm accumulators (512 B/iteration)";
#endif

typedef struct {
    memcat_kernel_t id;
    const char *name;
    const char *arch;
    const char *isa;
    const char *description;
    bool compiled;
    memcat_read_fn read;
    memcat_write_fn write;
    memcat_copy_fn copy;
} backend_desc;

static const backend_desc BACKENDS[] = {
    { MEMCAT_KERNEL_SCALAR, "scalar", "portable", "scalar", SCALAR_DESCRIPTION, true,
      memcat_read_scalar, memcat_write_scalar, memcat_copy_scalar },
#if MEMCAT_HAVE_NEON
    { MEMCAT_KERNEL_NEON, "neon", "aarch64", "NEON", NEON_DESCRIPTION, true,
      memcat_read_neon, memcat_write_neon, memcat_copy_neon },
#else
    { MEMCAT_KERNEL_NEON, "neon", "aarch64", "NEON", "AArch64 NEON 128-bit intrinsics", false,
      MEMCAT_KERNEL_EMPTY_FNS },
#endif
#if MEMCAT_HAVE_ASM
    { MEMCAT_KERNEL_ASM, "asm", "aarch64", "NEON (assembly)", ASM_DESCRIPTION, true,
      memcat_read_asm, memcat_write_asm, memcat_copy_asm },
#else
    { MEMCAT_KERNEL_ASM, "asm", "aarch64", "NEON (assembly)",
      "hand-written AArch64 NEON assembly", false, MEMCAT_KERNEL_EMPTY_FNS },
#endif
#if MEMCAT_HAVE_SVE
    { MEMCAT_KERNEL_SVE, "sve", "aarch64", "SVE", SVE_DESCRIPTION, true,
      memcat_read_sve, memcat_write_sve, memcat_copy_sve },
#else
    { MEMCAT_KERNEL_SVE, "sve", "aarch64", "SVE", "AArch64 SVE intrinsics", false,
      MEMCAT_KERNEL_EMPTY_FNS },
#endif
#if MEMCAT_HAVE_SVE_ASM
    { MEMCAT_KERNEL_SVE_ASM, "sve-asm", "aarch64", "SVE (assembly)", SVE_ASM_DESCRIPTION, true,
      memcat_read_sve_asm, memcat_write_sve_asm, memcat_copy_sve_asm },
#else
    { MEMCAT_KERNEL_SVE_ASM, "sve-asm", "aarch64", "SVE (assembly)",
      "hand-written AArch64 SVE assembly", false, MEMCAT_KERNEL_EMPTY_FNS },
#endif
#if MEMCAT_HAVE_SVE2
    { MEMCAT_KERNEL_SVE2, "sve2", "aarch64", "SVE2", SVE2_DESCRIPTION, true,
      memcat_read_sve2, memcat_write_sve2, memcat_copy_sve2 },
#else
    { MEMCAT_KERNEL_SVE2, "sve2", "aarch64", "SVE2", "AArch64 SVE2 intrinsics", false,
      MEMCAT_KERNEL_EMPTY_FNS },
#endif
#if MEMCAT_HAVE_SVE2_ASM
    { MEMCAT_KERNEL_SVE2_ASM, "sve2-asm", "aarch64", "SVE2 (assembly)", SVE2_ASM_DESCRIPTION, true,
      memcat_read_sve2_asm, memcat_write_sve2_asm, memcat_copy_sve2_asm },
#else
    { MEMCAT_KERNEL_SVE2_ASM, "sve2-asm", "aarch64", "SVE2 (assembly)",
      "hand-written AArch64 SVE2 assembly", false, MEMCAT_KERNEL_EMPTY_FNS },
#endif
#if MEMCAT_HAVE_SSE2
    { MEMCAT_KERNEL_SSE2, "sse2", "x86_64", "SSE2", SSE2_DESCRIPTION, true,
      memcat_read_sse2, memcat_write_sse2, memcat_copy_sse2 },
#else
    { MEMCAT_KERNEL_SSE2, "sse2", "x86_64", "SSE2", "x86-64 SSE2 intrinsics", false,
      MEMCAT_KERNEL_EMPTY_FNS },
#endif
#if MEMCAT_HAVE_SSE2_ASM
    { MEMCAT_KERNEL_SSE2_ASM, "sse2-asm", "x86_64", "SSE2 (assembly)", SSE2_ASM_DESCRIPTION, true,
      memcat_read_sse2_asm, memcat_write_sse2_asm, memcat_copy_sse2_asm },
#else
    { MEMCAT_KERNEL_SSE2_ASM, "sse2-asm", "x86_64", "SSE2 (assembly)",
      "hand-written x86-64 SSE2 assembly", false, MEMCAT_KERNEL_EMPTY_FNS },
#endif
#if MEMCAT_HAVE_AVX2
    { MEMCAT_KERNEL_AVX2, "avx2", "x86_64", "AVX2", AVX2_DESCRIPTION, true,
      memcat_read_avx2, memcat_write_avx2, memcat_copy_avx2 },
#else
    { MEMCAT_KERNEL_AVX2, "avx2", "x86_64", "AVX2", "x86-64 AVX2 intrinsics", false,
      MEMCAT_KERNEL_EMPTY_FNS },
#endif
#if MEMCAT_HAVE_AVX2_ASM
    { MEMCAT_KERNEL_AVX2_ASM, "avx2-asm", "x86_64", "AVX2 (assembly)", AVX2_ASM_DESCRIPTION, true,
      memcat_read_avx2_asm, memcat_write_avx2_asm, memcat_copy_avx2_asm },
#else
    { MEMCAT_KERNEL_AVX2_ASM, "avx2-asm", "x86_64", "AVX2 (assembly)",
      "hand-written x86-64 AVX2 assembly", false, MEMCAT_KERNEL_EMPTY_FNS },
#endif
#if MEMCAT_HAVE_AVX512
    { MEMCAT_KERNEL_AVX512, "avx512", "x86_64", "AVX-512F", AVX512_DESCRIPTION, true,
      memcat_read_avx512, memcat_write_avx512, memcat_copy_avx512 },
#else
    { MEMCAT_KERNEL_AVX512, "avx512", "x86_64", "AVX-512F", "x86-64 AVX-512F intrinsics", false,
      MEMCAT_KERNEL_EMPTY_FNS },
#endif
#if MEMCAT_HAVE_AVX512_ASM
    { MEMCAT_KERNEL_AVX512_ASM, "avx512-asm", "x86_64", "AVX-512F (assembly)",
      AVX512_ASM_DESCRIPTION, true,
      memcat_read_avx512_asm, memcat_write_avx512_asm, memcat_copy_avx512_asm },
#else
    { MEMCAT_KERNEL_AVX512_ASM, "avx512-asm", "x86_64", "AVX-512F (assembly)",
      "hand-written x86-64 AVX-512F assembly", false, MEMCAT_KERNEL_EMPTY_FNS },
#endif
#if MEMCAT_HAVE_RVV
    { MEMCAT_KERNEL_RVV, "rvv", "riscv64", "RVV 1.0", RVV_DESCRIPTION, true,
      memcat_read_rvv, memcat_write_rvv, memcat_copy_rvv },
#else
    { MEMCAT_KERNEL_RVV, "rvv", "riscv64", "RVV 1.0", "RISC-V Vector 1.0 intrinsics", false,
      MEMCAT_KERNEL_EMPTY_FNS },
#endif
#if MEMCAT_HAVE_RVV_ASM
    { MEMCAT_KERNEL_RVV_ASM, "rvv-asm", "riscv64", "RVV 1.0 (assembly)", RVV_ASM_DESCRIPTION, true,
      memcat_read_rvv_asm, memcat_write_rvv_asm, memcat_copy_rvv_asm },
#else
    { MEMCAT_KERNEL_RVV_ASM, "rvv-asm", "riscv64", "RVV 1.0 (assembly)",
      "hand-written RISC-V RVV 1.0 assembly", false, MEMCAT_KERNEL_EMPTY_FNS },
#endif
#if MEMCAT_HAVE_VSX
    { MEMCAT_KERNEL_VSX, "vsx", "ppc64le", "VSX", VSX_DESCRIPTION, true,
      memcat_read_vsx, memcat_write_vsx, memcat_copy_vsx },
#else
    { MEMCAT_KERNEL_VSX, "vsx", "ppc64le", "VSX", "POWER VSX intrinsics", false,
      MEMCAT_KERNEL_EMPTY_FNS },
#endif
#if MEMCAT_HAVE_VSX_ASM
    { MEMCAT_KERNEL_VSX_ASM, "vsx-asm", "ppc64le", "VSX (assembly)", VSX_ASM_DESCRIPTION, true,
      memcat_read_vsx_asm, memcat_write_vsx_asm, memcat_copy_vsx_asm },
#else
    { MEMCAT_KERNEL_VSX_ASM, "vsx-asm", "ppc64le", "VSX (assembly)",
      "hand-written POWER VSX assembly", false, MEMCAT_KERNEL_EMPTY_FNS },
#endif
};

#define BACKEND_COUNT (sizeof(BACKENDS) / sizeof(BACKENDS[0]))

static const backend_desc *find_backend(memcat_kernel_t id)
{
    for (size_t i = 0; i < BACKEND_COUNT; i++) {
        if (BACKENDS[i].id == id) {
            return &BACKENDS[i];
        }
    }
    return NULL;
}

static bool runtime_supported(memcat_kernel_t id, const memcat_cpu_features *f)
{
    switch (id) {
    case MEMCAT_KERNEL_SCALAR: return true;
    case MEMCAT_KERNEL_NEON: return f->neon;
    case MEMCAT_KERNEL_ASM: return f->neon;
    case MEMCAT_KERNEL_SVE: return f->sve;
    case MEMCAT_KERNEL_SVE2: return f->sve2 && f->sve;
    case MEMCAT_KERNEL_SSE2: return f->sse2;
    case MEMCAT_KERNEL_AVX2: return f->avx2;
    case MEMCAT_KERNEL_AVX512: return f->avx512f;
    case MEMCAT_KERNEL_RVV: return f->rvv;
    case MEMCAT_KERNEL_VSX: return f->vsx;
    /* Assembly twins share the runtime gate of their intrinsics backend. */
    case MEMCAT_KERNEL_SSE2_ASM: return f->sse2;
    case MEMCAT_KERNEL_AVX2_ASM: return f->avx2;
    case MEMCAT_KERNEL_AVX512_ASM: return f->avx512f;
    case MEMCAT_KERNEL_SVE_ASM: return f->sve;
    case MEMCAT_KERNEL_SVE2_ASM: return f->sve2 && f->sve;
    case MEMCAT_KERNEL_RVV_ASM: return f->rvv;
    case MEMCAT_KERNEL_VSX_ASM: return f->vsx;
    case MEMCAT_KERNEL_AUTO:
    case MEMCAT_KERNEL_COUNT:
        return false;
    }
    return false;
}

static bool is_asm_backend(memcat_kernel_t id)
{
    return id == MEMCAT_KERNEL_ASM || id == MEMCAT_KERNEL_SSE2_ASM ||
           id == MEMCAT_KERNEL_AVX2_ASM || id == MEMCAT_KERNEL_AVX512_ASM ||
           id == MEMCAT_KERNEL_SVE_ASM || id == MEMCAT_KERNEL_SVE2_ASM ||
           id == MEMCAT_KERNEL_RVV_ASM || id == MEMCAT_KERNEL_VSX_ASM;
}

static void build_reason(const backend_desc *b, const memcat_cpu_features *f, char *buf,
                         size_t buflen)
{
    buf[0] = '\0';
    if (!b->compiled) {
        if (is_asm_backend(b->id) && strcmp(b->arch, MEMCAT_HOST_ARCH) == 0) {
            snprintf(buf, buflen,
                     "the optional %s assembly backend was not built (configure with "
                     "-DMEMCAT_ENABLE_ASM=ON%s)",
                     b->arch, b->id == MEMCAT_KERNEL_ASM ? "" :
                     "; requires the matching intrinsics backend to be compiled");
        } else if (strcmp(b->arch, "portable") == 0) {
            snprintf(buf, buflen, "not compiled in this build");
        } else if (strcmp(b->arch, MEMCAT_HOST_ARCH) != 0) {
            snprintf(buf, buflen, "requires %s; this build targets %s", b->arch,
                     MEMCAT_HOST_ARCH);
        } else {
            snprintf(buf, buflen,
                     "not compiled in this build (ISA/toolchain check failed or backend "
                     "disabled at configure time)");
        }
        return;
    }
    if (runtime_supported(b->id, f)) {
        return;
    }
    const char *detail = "";
    switch (b->id) {
    case MEMCAT_KERNEL_NEON:
    case MEMCAT_KERNEL_ASM:
        detail = f->arm_detail[0] != '\0' ? f->arm_detail : "AArch64 baseline not detected";
        break;
    case MEMCAT_KERNEL_SVE:
    case MEMCAT_KERNEL_SVE2:
    case MEMCAT_KERNEL_SVE_ASM:
    case MEMCAT_KERNEL_SVE2_ASM:
        detail = f->arm_detail[0] != '\0' ? f->arm_detail : "SVE not reported by OS";
        break;
    case MEMCAT_KERNEL_SSE2:
    case MEMCAT_KERNEL_AVX2:
    case MEMCAT_KERNEL_AVX512:
    case MEMCAT_KERNEL_SSE2_ASM:
    case MEMCAT_KERNEL_AVX2_ASM:
    case MEMCAT_KERNEL_AVX512_ASM:
        detail = f->x86_detail[0] != '\0' ? f->x86_detail : "x86 CPUID/XGETBV not available";
        break;
    case MEMCAT_KERNEL_RVV:
    case MEMCAT_KERNEL_RVV_ASM:
        detail = f->riscv_detail[0] != '\0' ? f->riscv_detail : "RVV not reported by OS";
        break;
    case MEMCAT_KERNEL_VSX:
    case MEMCAT_KERNEL_VSX_ASM:
        detail = f->power_detail[0] != '\0' ? f->power_detail : "VSX not reported by OS";
        break;
    default:
        break;
    }
    snprintf(buf, buflen, "not supported by this CPU/OS: %s",
             detail[0] != '\0' ? detail : "feature bit not present");
}

static memcat_kernel_t auto_choice(const memcat_cpu_features *f)
{
#if defined(__aarch64__) || defined(_M_ARM64)
    if (MEMCAT_HAVE_NEON && f->neon) {
        return MEMCAT_KERNEL_NEON;
    }
#elif defined(__x86_64__) || defined(_M_X64)
    if (MEMCAT_HAVE_AVX2 && f->avx2) {
        return MEMCAT_KERNEL_AVX2;
    }
    if (MEMCAT_HAVE_SSE2 && f->sse2) {
        return MEMCAT_KERNEL_SSE2;
    }
#elif defined(__riscv) && (__riscv_xlen == 64)
    if (MEMCAT_HAVE_RVV && f->rvv) {
        return MEMCAT_KERNEL_RVV;
    }
#elif (defined(__powerpc64__) || defined(__ppc64__) || defined(_ARCH_PPC64)) && \
    defined(__LITTLE_ENDIAN__)
    if (MEMCAT_HAVE_VSX && f->vsx) {
        return MEMCAT_KERNEL_VSX;
    }
#endif
    (void)f;
    return MEMCAT_KERNEL_SCALAR;
}

const char *memcat_kernel_default_name(void)
{
    memcat_cpu_features f;
    memcat_cpu_features_detect(&f);
    const backend_desc *b = find_backend(auto_choice(&f));
    return b != NULL ? b->name : "scalar";
}

size_t memcat_kernel_status_count(void)
{
    return BACKEND_COUNT;
}

void memcat_kernel_status_get(size_t index, memcat_kernel_status *out)
{
    memset(out, 0, sizeof(*out));
    if (index >= BACKEND_COUNT) {
        return;
    }
    memcat_cpu_features f;
    memcat_cpu_features_detect(&f);
    const backend_desc *b = &BACKENDS[index];
    out->id = b->id;
    out->name = b->name;
    out->arch = b->arch;
    out->isa = b->isa;
    out->description = b->description;
    out->compiled = b->compiled;
    out->runtime_supported = runtime_supported(b->id, &f);
    out->available = out->compiled && out->runtime_supported;
    if (out->available) {
#if MEMCAT_HAVE_SVE
        if (b->id == MEMCAT_KERNEL_SVE || b->id == MEMCAT_KERNEL_SVE_ASM) {
            out->vector_length_bytes = memcat_sve_vlen_bytes();
        }
#endif
#if MEMCAT_HAVE_SVE2
        if (b->id == MEMCAT_KERNEL_SVE2 || b->id == MEMCAT_KERNEL_SVE2_ASM) {
            out->vector_length_bytes = memcat_sve2_vlen_bytes();
        }
#endif
#if MEMCAT_HAVE_RVV
        if (b->id == MEMCAT_KERNEL_RVV || b->id == MEMCAT_KERNEL_RVV_ASM) {
            out->vector_length_bytes = memcat_rvv_vlen_bytes();
        }
#endif
    } else {
        build_reason(b, &f, out->reason, sizeof(out->reason));
    }
}

bool memcat_kernel_is_available(memcat_kernel_t kernel)
{
    if (kernel == MEMCAT_KERNEL_AUTO) {
        return true;
    }
    const backend_desc *b = find_backend(kernel);
    if (b == NULL || !b->compiled) {
        return false;
    }
    memcat_cpu_features f;
    memcat_cpu_features_detect(&f);
    return runtime_supported(kernel, &f);
}

bool memcat_kernels_select(memcat_kernel_t requested, memcat_kernel_ops *out, char *err,
                           size_t errlen)
{
    memset(out, 0, sizeof(*out));
    memcat_cpu_features f;
    memcat_cpu_features_detect(&f);

    memcat_kernel_t resolved = requested;
    if (requested == MEMCAT_KERNEL_AUTO) {
        resolved = auto_choice(&f);
    }
    const backend_desc *b = find_backend(resolved);
    if (b == NULL || b->id == MEMCAT_KERNEL_AUTO) {
        memcat_set_error(err, errlen, "unknown kernel selection");
        return false;
    }
    if (!b->compiled || !runtime_supported(b->id, &f)) {
        char reason[256];
        build_reason(b, &f, reason, sizeof(reason));
        memcat_set_error(err, errlen, "kernel '%s' is not available: %s", b->name, reason);
        return false;
    }
    out->name = b->name;
    out->description = b->description;
    out->read = b->read;
    out->write = b->write;
    out->copy = b->copy;
    return true;
}
