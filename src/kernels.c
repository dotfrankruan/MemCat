#include "memcat/feature.h"
#include "memcat/kernels.h"
#include "memcat/util.h"

#include <string.h>

#if MEMCAT_HAVE_NEON
static const char *const NEON_DESCRIPTION =
    "AArch64 NEON 128-bit intrinsics, 8x unrolled (128 B/iteration)";
#endif
static const char *const SCALAR_DESCRIPTION =
    "scalar 64-bit baseline, 8x unrolled (64 B/iteration), auto-vectorization disabled";
#if MEMCAT_HAVE_ASM
static const char *const ASM_DESCRIPTION =
    "hand-written AArch64 NEON assembly, 128 B/iteration using LDP/STP q pairs";
#endif

bool memcat_kernel_is_available(memcat_kernel_t kernel)
{
    switch (kernel) {
    case MEMCAT_KERNEL_AUTO:
    case MEMCAT_KERNEL_SCALAR:
        return true;
    case MEMCAT_KERNEL_NEON:
        return MEMCAT_HAVE_NEON != 0;
    case MEMCAT_KERNEL_ASM:
        return MEMCAT_HAVE_ASM != 0;
    }
    return false;
}

bool memcat_kernels_select(memcat_kernel_t requested, memcat_kernel_ops *out,
                           char *err, size_t errlen)
{
    memcat_kernel_t resolved = requested;
    if (requested == MEMCAT_KERNEL_AUTO) {
        resolved = (MEMCAT_HAVE_NEON != 0) ? MEMCAT_KERNEL_NEON : MEMCAT_KERNEL_SCALAR;
    }

    memset(out, 0, sizeof(*out));
    switch (resolved) {
    case MEMCAT_KERNEL_SCALAR:
        out->name = "scalar";
        out->description = SCALAR_DESCRIPTION;
        out->read = memcat_read_scalar;
        out->write = memcat_write_scalar;
        out->copy = memcat_copy_scalar;
        return true;

    case MEMCAT_KERNEL_NEON:
#if MEMCAT_HAVE_NEON
        out->name = "neon";
        out->description = NEON_DESCRIPTION;
        out->read = memcat_read_neon;
        out->write = memcat_write_neon;
        out->copy = memcat_copy_neon;
        return true;
#else
        memcat_set_error(err, errlen,
                         "kernel 'neon' is not available: this build targets a non-NEON architecture "
                         "(use --kernel scalar)");
        return false;
#endif

    case MEMCAT_KERNEL_ASM:
#if MEMCAT_HAVE_ASM
        out->name = "asm";
        out->description = ASM_DESCRIPTION;
        out->read = memcat_read_asm;
        out->write = memcat_write_asm;
        out->copy = memcat_copy_asm;
        return true;
#elif defined(__aarch64__) || defined(_M_ARM64)
        memcat_set_error(err, errlen,
                         "kernel 'asm' is not available: the optional assembly backend was not built "
                         "(configure with -DMEMCAT_ENABLE_ASM=ON)");
        return false;
#else
        memcat_set_error(err, errlen,
                         "kernel 'asm' is not available: the assembly backend requires an AArch64 target");
        return false;
#endif

    case MEMCAT_KERNEL_AUTO:
        break;
    }
    memcat_set_error(err, errlen, "unknown kernel selection");
    return false;
}
