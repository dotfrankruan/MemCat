#include "memcat/feature.h"
#include "memcat/cpu_features.h"
#include "memcat/util.h"

#include <stdio.h>
#include <string.h>

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#define MEMCAT_CPU_X86 1
#else
#define MEMCAT_CPU_X86 0
#endif

#if defined(__aarch64__) || defined(_M_ARM64)
#define MEMCAT_CPU_AARCH64 1
#else
#define MEMCAT_CPU_AARCH64 0
#endif

#if defined(__riscv)
#define MEMCAT_CPU_RISCV 1
#else
#define MEMCAT_CPU_RISCV 0
#endif

#if defined(__powerpc64__) || defined(__powerpc__) || defined(_ARCH_PPC64) || defined(_ARCH_PPC)
#define MEMCAT_CPU_POWER 1
#else
#define MEMCAT_CPU_POWER 0
#endif

#if defined(_WIN32)
#include <windows.h>
#endif

#if MEMCAT_CPU_X86
#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <cpuid.h>
#endif
#endif

#if MEMCAT_OS_LINUX
#include <sys/auxv.h>
#include <unistd.h>
#endif

#if MEMCAT_OS_FREEBSD
#include <sys/auxv.h>
#endif

#if MEMCAT_OS_MACOS
#include <sys/sysctl.h>
#endif

/* ------------------------------------------------------------------------- */
/* x86-64: CPUID + XGETBV                                                     */
/* ------------------------------------------------------------------------- */

#if MEMCAT_CPU_X86

static void x86_cpuid(uint32_t leaf, uint32_t subleaf, uint32_t regs[4])
{
#if defined(_MSC_VER)
    int out[4];
    __cpuidex(out, (int)leaf, (int)subleaf);
    regs[0] = (uint32_t)out[0];
    regs[1] = (uint32_t)out[1];
    regs[2] = (uint32_t)out[2];
    regs[3] = (uint32_t)out[3];
#else
    __get_cpuid_count(leaf, subleaf, &regs[0], &regs[1], &regs[2], &regs[3]);
#endif
}

static uint64_t x86_xgetbv0(void)
{
#if defined(_MSC_VER)
    return (uint64_t)_xgetbv(0);
#else
    uint32_t eax = 0;
    uint32_t edx = 0;
    __asm__ __volatile__("xgetbv" : "=a"(eax), "=d"(edx) : "c"(0));
    return ((uint64_t)edx << 32) | eax;
#endif
}

static void detect_x86(memcat_cpu_features *out)
{
    uint32_t max_leaf_regs[4] = { 0, 0, 0, 0 };
    x86_cpuid(0, 0, max_leaf_regs);
    const uint32_t max_leaf = max_leaf_regs[0];

    uint32_t leaf1[4] = { 0, 0, 0, 0 };
    if (max_leaf >= 1) {
        x86_cpuid(1, 0, leaf1);
    }
    const uint32_t ecx1 = leaf1[2];
    const uint32_t edx1 = leaf1[3];

    out->sse2 = (edx1 & (1u << 26)) != 0;
    out->os_xsave = (ecx1 & (1u << 27)) != 0;
    const bool avx = (ecx1 & (1u << 28)) != 0;
    if (out->os_xsave) {
        out->xcr0 = x86_xgetbv0();
    }
    out->os_avx_state = out->os_xsave && ((out->xcr0 & 0x6u) == 0x6u);
    out->os_avx512_state = out->os_xsave && ((out->xcr0 & 0xE6u) == 0xE6u);

    uint32_t leaf7[4] = { 0, 0, 0, 0 };
    if (max_leaf >= 7) {
        x86_cpuid(7, 0, leaf7);
    }
    const uint32_t ebx7 = leaf7[1];
    const bool avx2_cpu = (ebx7 & (1u << 5)) != 0;
    const bool avx512f_cpu = (ebx7 & (1u << 16)) != 0;

    out->avx2 = avx2_cpu && avx && out->os_avx_state;
    out->avx512f = avx512f_cpu && avx && out->os_avx512_state;

    snprintf(out->x86_detail, sizeof(out->x86_detail),
             "CPUID max_leaf=%u SSE2=%d OSXSAVE=%d AVX=%d XCR0=0x%llx YMM-state=%d "
             "AVX2=%d AVX-512F=%d ZMM-state=%d",
             (unsigned)max_leaf, out->sse2 ? 1 : 0, out->os_xsave ? 1 : 0, avx ? 1 : 0,
             (unsigned long long)out->xcr0, out->os_avx_state ? 1 : 0, out->avx2 ? 1 : 0,
             out->avx512f ? 1 : 0, out->os_avx512_state ? 1 : 0);
}

#endif /* MEMCAT_CPU_X86 */

/* ------------------------------------------------------------------------- */
/* AArch64: NEON (baseline), SVE, SVE2                                        */
/* ------------------------------------------------------------------------- */

#if MEMCAT_CPU_AARCH64
#ifndef MEMCAT_HWCAP_SVE
#define MEMCAT_HWCAP_SVE (1UL << 22)
#endif
#ifndef MEMCAT_HWCAP2_SVE2
#define MEMCAT_HWCAP2_SVE2 (1UL << 1)
#endif

#if MEMCAT_OS_MACOS
static bool sysctl_int_flag(const char *name, bool *out)
{
    int value = 0;
    size_t len = sizeof(value);
    if (sysctlbyname(name, &value, &len, NULL, 0) != 0) {
        return false;
    }
    *out = value != 0;
    return true;
}
#endif

static void detect_aarch64(memcat_cpu_features *out)
{
    out->neon = true;
    const char *basis = "AArch64 baseline";
#if MEMCAT_OS_LINUX
    basis = "Linux getauxval(AT_HWCAP/AT_HWCAP2)";
    unsigned long hwcap = getauxval(AT_HWCAP);
    unsigned long hwcap2 = getauxval(AT_HWCAP2);
    out->sve = (hwcap & MEMCAT_HWCAP_SVE) != 0;
    out->sve2 = (hwcap2 & MEMCAT_HWCAP2_SVE2) != 0;
#elif MEMCAT_OS_FREEBSD
    basis = "FreeBSD elf_aux_info(AT_HWCAP/AT_HWCAP2)";
    unsigned long hwcap = 0;
    unsigned long hwcap2 = 0;
    size_t len = sizeof(hwcap);
    if (elf_aux_info(AT_HWCAP, &hwcap, (int)len) != 0) {
        hwcap = 0;
    }
    if (elf_aux_info(AT_HWCAP2, &hwcap2, (int)sizeof(hwcap2)) != 0) {
        hwcap2 = 0;
    }
    out->sve = (hwcap & MEMCAT_HWCAP_SVE) != 0;
    out->sve2 = (hwcap2 & MEMCAT_HWCAP2_SVE2) != 0;
#elif MEMCAT_OS_MACOS
    basis = "macOS sysctl hw.optional.arm.FEAT_SVE/FEAT_SVE2";
    bool sve = false;
    bool sve2 = false;
    (void)sysctl_int_flag("hw.optional.arm.FEAT_SVE", &sve);
    (void)sysctl_int_flag("hw.optional.arm.FEAT_SVE2", &sve2);
    if (!sve) {
        (void)sysctl_int_flag("hw.optional.sve", &sve);
    }
    if (!sve2) {
        (void)sysctl_int_flag("hw.optional.sve2", &sve2);
    }
    out->sve = sve;
    out->sve2 = sve2;
#elif MEMCAT_OS_WINDOWS
    basis = "Windows IsProcessorFeaturePresent";
#if defined(PF_ARM_SVE_INSTRUCTIONS_AVAILABLE)
    out->sve = IsProcessorFeaturePresent(PF_ARM_SVE_INSTRUCTIONS_AVAILABLE) != 0;
#else
    out->sve = false;
#endif
    out->sve2 = false; /* no distinct SVE2 feature query in the Windows SDK */
#else
    out->sve = false;
    out->sve2 = false;
#endif
    if (out->sve2) {
        out->sve = true;
    }
    snprintf(out->arm_detail, sizeof(out->arm_detail), "%s: NEON=1 SVE=%d SVE2=%d", basis,
             out->sve ? 1 : 0, out->sve2 ? 1 : 0);
}
#endif /* MEMCAT_CPU_AARCH64 */

/* ------------------------------------------------------------------------- */
/* RISC-V: RVV 1.0                                                            */
/* ------------------------------------------------------------------------- */

#if MEMCAT_CPU_RISCV
#if MEMCAT_OS_LINUX
#include <sys/syscall.h>
#ifndef MEMCAT_RISCV_HWPROBE_KEY_IMA_EXT_0
#define MEMCAT_RISCV_HWPROBE_KEY_IMA_EXT_0 4
#endif
#ifndef MEMCAT_RISCV_HWPROBE_IMA_V
#define MEMCAT_RISCV_HWPROBE_IMA_V (1ULL << 2)
#endif
typedef struct {
    int64_t key;
    int64_t value;
} memcat_riscv_hwprobe_pair;

static int riscv_hwprobe_ima_v(bool *supported)
{
#ifdef __NR_riscv_hwprobe
    memcat_riscv_hwprobe_pair pair;
    pair.key = MEMCAT_RISCV_HWPROBE_KEY_IMA_EXT_0;
    pair.value = 0;
    long rc = syscall(__NR_riscv_hwprobe, &pair, (size_t)1, (size_t)0, NULL, 0u);
    if (rc != 0 || pair.key < 0) {
        return -1;
    }
    *supported = (pair.value & (int64_t)MEMCAT_RISCV_HWPROBE_IMA_V) != 0;
    return 0;
#else
    (void)supported;
    return -1;
#endif
}
#endif

static void detect_riscv(memcat_cpu_features *out)
{
    const char *basis = "not detected";
#if MEMCAT_OS_LINUX
    bool supported = false;
    if (riscv_hwprobe_ima_v(&supported) == 0) {
        out->rvv = supported;
        basis = "Linux riscv_hwprobe(RISCV_HWPROBE_KEY_IMA_EXT_0)";
    } else {
        unsigned long hwcap = getauxval(AT_HWCAP);
        out->rvv = (hwcap & (1UL << ('v' - 'a'))) != 0;
        basis = "Linux getauxval(AT_HWCAP) V bit";
    }
#elif MEMCAT_OS_FREEBSD
    unsigned long hwcap = 0;
    if (elf_aux_info(AT_HWCAP, &hwcap, (int)sizeof(hwcap)) == 0) {
        out->rvv = (hwcap & (1UL << ('v' - 'a'))) != 0;
    }
    basis = "FreeBSD elf_aux_info(AT_HWCAP) V bit";
#else
    out->rvv = false;
    basis = "RVV runtime detection unavailable on this OS";
#endif
    snprintf(out->riscv_detail, sizeof(out->riscv_detail), "%s: RVV=%d", basis,
             out->rvv ? 1 : 0);
}
#endif /* MEMCAT_CPU_RISCV */

/* ------------------------------------------------------------------------- */
/* POWER: VSX                                                                 */
/* ------------------------------------------------------------------------- */

#if MEMCAT_CPU_POWER
#ifndef MEMCAT_PPC_FEATURE_HAS_VSX
#define MEMCAT_PPC_FEATURE_HAS_VSX 0x00000080u
#endif

static void detect_power(memcat_cpu_features *out)
{
    const char *basis = "not detected";
#if MEMCAT_OS_LINUX
    unsigned long hwcap = getauxval(AT_HWCAP);
    out->vsx = (hwcap & MEMCAT_PPC_FEATURE_HAS_VSX) != 0;
    basis = "Linux getauxval(AT_HWCAP) PPC_FEATURE_HAS_VSX";
#elif MEMCAT_OS_FREEBSD
    unsigned long hwcap = 0;
    if (elf_aux_info(AT_HWCAP, &hwcap, (int)sizeof(hwcap)) == 0) {
        out->vsx = (hwcap & MEMCAT_PPC_FEATURE_HAS_VSX) != 0;
    }
    basis = "FreeBSD elf_aux_info(AT_HWCAP) PPC_FEATURE_HAS_VSX";
#else
    out->vsx = false;
    basis = "VSX runtime detection unavailable on this OS";
#endif
    snprintf(out->power_detail, sizeof(out->power_detail), "%s: VSX=%d", basis,
             out->vsx ? 1 : 0);
}
#endif /* MEMCAT_CPU_POWER */

void memcat_cpu_features_detect(memcat_cpu_features *out)
{
    memset(out, 0, sizeof(*out));
#if MEMCAT_CPU_X86
    detect_x86(out);
#endif
#if MEMCAT_CPU_AARCH64
    detect_aarch64(out);
#endif
#if MEMCAT_CPU_RISCV
    detect_riscv(out);
#endif
#if MEMCAT_CPU_POWER
    detect_power(out);
#endif
}
