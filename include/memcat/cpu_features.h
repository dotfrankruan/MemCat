#ifndef MEMCAT_CPU_FEATURES_H
#define MEMCAT_CPU_FEATURES_H

#include "memcat/feature.h"
#include "memcat/compiler.h"

#include <stdbool.h>
#include <stdint.h>

/*
 * Result of runtime CPU/OS feature detection.  Detection only uses baseline
 * instructions and OS facilities (CPUID/XGETBV on x86, auxiliary vectors,
 * sysctl or hwprobe elsewhere); optional-ISA kernels are never executed before
 * their feature bit is confirmed here.
 */
typedef struct {
    /* x86-64 */
    bool sse2;
    bool avx2;
    bool avx512f;
    bool os_xsave;
    bool os_avx_state;   /* XCR0 XMM + YMM state enabled */
    bool os_avx512_state; /* XCR0 opmask + ZMM state enabled */
    uint64_t xcr0;

    /* AArch64 */
    bool neon; /* mandatory on AArch64 */
    bool sve;
    bool sve2;

    /* RISC-V */
    bool rvv;

    /* POWER */
    bool vsx;

    char x86_detail[192];
    char arm_detail[160];
    char riscv_detail[160];
    char power_detail[160];
} memcat_cpu_features;

void memcat_cpu_features_detect(memcat_cpu_features *out);

#endif /* MEMCAT_CPU_FEATURES_H */
