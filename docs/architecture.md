# MemCat architecture (v1.1.0)

MemCat is a single C17 static core library (`memcat_core`) plus a CLI
executable (`memcat`). Optional SIMD backends are isolated in their own
translation units and compiled with per-file ISA flags. There are no
third-party runtime dependencies (libc, threads and OS APIs only).

## Directory map

```text
CMakeLists.txt                 Build, per-ISA compile checks, per-file flags, tests
cmake/toolchains/              Cross toolchains (Linux aarch64/x86_64/riscv64/ppc64le,
                               Windows MinGW, FreeBSD compile-only)
include/memcat/
  feature.h                    Feature-test macros (must be included first)
  compiler.h                   Portability macros (alignment, restrict, barriers, OS)
  version.h                    Version/build metadata, HAVE_* defaults, arch predicates
  memcat.h                     Shared enums (kernels, modes, QoS, units), unit macros
  cpu_features.h               Runtime CPU/OS feature detection result
  thread.h                     Thread + 32-bit atomic abstraction
  memory.h                     Aligned allocation and initialization/prefault
  kernels.h                    Kernel contract, backend entry points, status API
  bench.h                      Throughput benchmark config/result/run
  latency.h                    Pointer-chase chain + latency benchmark
  sweep.h                      Working-set sweep config/result/run + analysis
  scale.h                      Thread scaling
  compare.h                    Backend comparison
  platform.h                   Environment, cache, QoS, affinity, clock
  stats.h                      Median/mean/min/max/sample-stddev
  output.h                     Tables, JSON, CSV writers
  util.h                       Parsers, formatting, enum names
  cli.h                        CLI entry point
src/
  main.c, cli.c                CLI parsing, validation, dispatch, output routing
  cpu_features.c               CPUID/XGETBV, getauxval/elf_aux_info/sysctl, hwprobe
  kernels.c                    Backend table, status/reasons, AUTO policy, selection
  kernels_scalar.c             Portable scalar C17 baseline
  kernels_neon.c               AArch64 NEON intrinsics
  kernels_asm.S                Optional AArch64 NEON assembly
  kernels_sve.c                AArch64 SVE intrinsics (runtime VL)
  kernels_sve2.c               AArch64 SVE2 intrinsics (runtime VL, SVE2 fold)
  kernels_sse2.c               x86-64 SSE2 intrinsics
  kernels_avx2.c               x86-64 AVX2 intrinsics
  kernels_avx512.c             x86-64 AVX-512F intrinsics
  kernels_rvv.c                RISC-V Vector 1.0 intrinsics (runtime VLEN)
  kernels_vsx.c                POWER VSX intrinsics (ppc64le)
  memory.c                     posix_memalign/_aligned_malloc + prefault pattern
  thread.c                     pthread/Win32 threads + atomics + relax/yield
  platform.c                   OS/arch environment, cache discovery, clock, QoS, affinity
  bench.c                      Worker gate, buffers, fixed-size/duration engine
  latency.c                    Chain builder/validator, chase loop, latency worker
  sweep.c                      Size generation, adaptive samples, transition analysis
  scale.c                      Multi-run thread scaling
  compare.c                    All-available-backend comparison runner
  stats.c                      Statistics
  output.c                     Human tables, memcat.v1 JSON, CSV
  util.c                       Parsers, formatting, enum parsing
tests/                         Unit tests, CLI test script, export validator
scripts/inspect_kernels.sh     Generated-assembly inspection across architectures
docs/                          Methodology, architecture, compatibility, asm, changelog
```

## Backends and compilation model

| Backend | Source | Compile flags (GCC/Clang) | Compile flag (MSVC) | Runtime gate |
| --- | --- | --- | --- | --- |
| `scalar` | `kernels_scalar.c` | auto-vectorization disabled per file | function-level `optimize("", off)` | always |
| `neon` | `kernels_neon.c` | AArch64 baseline | n/a | AArch64 baseline |
| `asm` | `kernels_asm.S` | AArch64 baseline (`-DMEMCAT_ENABLE_ASM=ON`) | n/a | AArch64 baseline |
| `sve` | `kernels_sve.c` | `-march=armv8.2-a+sve` (or `armv8-a+sve`) | not built | `AT_HWCAP` SVE / sysctl / FreeBSD auxv |
| `sve2` | `kernels_sve2.c` | `-march=armv8.5-a+sve2` (or `armv9-a+sve2`) | not built | SVE2 + SVE bits |
| `sse2` | `kernels_sse2.c` | `-msse2` | x64 baseline | CPUID.1:EDX.SSE2 |
| `avx2` | `kernels_avx2.c` | `-mavx2` | `/arch:AVX2` | CPUID.1 AVX+OSXSAVE, XCR0 0x6, leaf7 EBX.AVX2 |
| `avx512` | `kernels_avx512.c` | `-mavx512f` | `/arch:AVX512` | CPUID.1 AVX+OSXSAVE, XCR0 0xE6, leaf7 EBX.AVX-512F |
| `sse2-asm` | `kernels_x86_asm.S` | x86-64 (`-DMEMCAT_ENABLE_ASM=ON`, needs `sse2`) | not built | same as `sse2` |
| `avx2-asm` | `kernels_x86_asm.S` | x86-64 (`-DMEMCAT_ENABLE_ASM=ON`, needs `avx2`) | not built | same as `avx2` |
| `avx512-asm` | `kernels_x86_asm.S` | x86-64 (`-DMEMCAT_ENABLE_ASM=ON`, needs `avx512`) | not built | same as `avx512` |
| `sve-asm` | `kernels_sve_asm.S` | SVE flags (`-DMEMCAT_ENABLE_ASM=ON`, needs `sve`) | n/a | same as `sve` |
| `sve2-asm` | `kernels_sve_asm.S` | SVE2 flags (`-DMEMCAT_ENABLE_ASM=ON`, needs `sve2`) | n/a | same as `sve2` |
| `rvv-asm` | `kernels_rvv_asm.S` | RVV flags (`-DMEMCAT_ENABLE_ASM=ON`, needs `rvv`) | n/a | same as `rvv` |
| `vsx-asm` | `kernels_vsx_asm.S` | VSX flags (`-DMEMCAT_ENABLE_ASM=ON`, needs `vsx`) | n/a | same as `vsx` |
| `rvv` | `kernels_rvv.c` | `-march=rv64gcv` (or `rv64gcv1p0`) | n/a | `riscv_hwprobe` V or `AT_HWCAP` V bit |
| `vsx` | `kernels_vsx.c` | `-mcpu=power8 -mvsx -maltivec` (or power9) | n/a | `AT_HWCAP` `PPC_FEATURE_HAS_VSX` |

Key points:

* CMake detects the target architecture (including single-slice
  `CMAKE_OSX_ARCHITECTURES` cross builds) and runs `check_c_source_compiles`
  with each candidate flag set. Only when a probe succeeds is the backend's
  source file added with those `COMPILE_OPTIONS`; all other files and the CLI
  never receive optional ISA flags. On x86-64 GCC/Clang builds every
  translation unit is explicitly compiled with `-march=x86-64` (plain SSE2
  baseline) so distro toolchains defaulting to x86-64-v3 or newer cannot leak
  optional instructions into baseline code. Under Apple Clang, AArch64
  NEON/SVE/SVE2 sources are compiled with `-mcpu=generic` plus the requested
  `-march=...` so baseline NEON and SVE1 never pick up host-specific optional
  extensions such as SHA3 `EOR3` (see [asm-inspection.md](asm-inspection.md)).
* `MEMCAT_HAVE_<BACKEND>` (0/1) compile definitions tell `kernels.c` which
  backends are compiled and let disabled backend files compile to empty
  translation units.
* `kernels.c` owns a single backend descriptor table. It builds status
  records (`compiled`, `runtime_supported`, `available`, `reason`,
  `vector_length_bytes`) for `memcat info`, JSON `environment.backends`,
  `compare`, and explicit `--kernel` validation.
* Runtime feature detection lives in `cpu_features.c`. It is only compiled
  into the binary for the target architecture; no foreign-architecture
  detection instructions (e.g. CPUID on AArch64) exist in the executable.
* AUTO policy (never picks SVE/SVE2/AVX-512 automatically, does not assume
  widest = fastest): AArch64 → NEON → scalar; x86-64 → AVX2 → SSE2 → scalar;
  RISC-V → RVV → scalar; POWER → VSX → scalar; else scalar.

## Kernel design

All backends implement the contract in `include/memcat/kernels.h`:

* `read` returns the XOR of every little-endian 64-bit word plus trailing
  bytes. Independent vector accumulators avoid dependency chains; reads are
  folded once after the loop. Because the checksum depends on every loaded
  byte, dead-code elimination is impossible without a barrier in the loop.
* `write` fills with a repeating 16-byte runtime block `{seed, ~seed}`. The
  runtime pattern prevents `memset`/zero-store idioms. A single compiler
  memory barrier (`memcat_keep`) follows the loop.
* `copy` moves 8 independent vectors per iteration (128 B for 128-bit SIMD,
  256 B for AVX2, 512 B for AVX-512F, 8×VL for SVE/RVV) and uses a barrier
  after the loop.
* All backends handle arbitrary alignment and tails. RVV restricts vector
  loads/stores to naturally aligned pointers and falls back to byte-safe
  scalar code otherwise, to avoid strict-alignment traps; the reference
  checksum is identical either way.
* SVE/SVE2 use `svcntb()` and predicate loops; RVV uses `vsetvlmax`/`vsetvl`
  with 64-bit elements. Both are validated at multiple vector lengths under
  emulation.

## Threading, synchronization and atomics

`thread.h`/`thread.c` abstract:

* Thread creation/join: POSIX `pthread_create`/`pthread_join`; Windows
  `CreateThread`/`WaitForSingleObject`/`CloseHandle`.
* 32-bit acquire/release counters used by the start gate: GCC/Clang `__atomic`
  builtins (including clang-cl and MinGW); MSVC `Interlocked*` intrinsics.
* `memcat_cpu_relax()` per architecture (`yield`, `pause`, POWER `or 27,27,27`,
  RISC-V `nop`, `_mm_pause`/`YieldProcessor` on MSVC) and
  `memcat_thread_yield()` (`sched_yield` / `SwitchToThread`).

The benchmark start gate in `bench.c` is a four-counter protocol
(`ready`/`go`/`done`/`abort`) aligned to cache lines. Warm-up and timed
samples run per worker; the main thread coordinates epochs. A worker error sets
`abort` and all wait loops exit; the first error message is reported.

The latency benchmark runs on one dedicated thread created by
`memcat_thread_create`, so QoS/affinity are applied on that thread before warm-
up and thread creation stays outside the measured region.

## Platform abstraction

`platform.c` provides:

* **OS/CPU/cache/memory information**: macOS/FreeBSD `sysctlbyname`
  (including Apple `hw.perflevel0/1` cluster L1/L2); Linux sysfs
  `/sys/devices/system/cpu/cpu0/cache` + `/proc/cpuinfo` + `/proc/device-tree/model`
  + `/etc/os-release` + `sysconf`; Windows `GetNativeSystemInfo`,
  `GlobalMemoryStatusEx`, `GetLogicalProcessorInformationEx`,
  `RtlGetVersion` and registry CPU brand string. Missing data is reported as
  `n/a`/`null`, never invented.
* **Monotonic clock**: `CLOCK_MONOTONIC_RAW` (Linux/macOS),
  `CLOCK_MONOTONIC` (FreeBSD), `QueryPerformanceCounter` (Windows, overflow-
  safe ns conversion).
* **Aligned memory**: `posix_memalign`/`free` or `_aligned_malloc`/
  `_aligned_free` on Windows.
* **CPU affinity**: Linux `sched_setaffinity`; FreeBSD
  `cpuset_setaffinity(CPU_LEVEL_WHICH, CPU_WHICH_TID, -1, ...)`; Windows
  `SetThreadAffinityMask` (CPUs 0–63; `GetCurrentProcessorNumber` reported);
  macOS reports strict affinity unsupported and the CLI warns/ignores
  `--affinity`.
* **Scheduling hints**: macOS `pthread_set_qos_class_self_np`; other OSes
  accept only `--qos default` and reject non-default classes with a clear
  usage error.
* **Timer/compiler/build strings** in `environment`.

## Benchmark and result model

* `memcat_bench_config` → `memcat_bench_run` → `memcat_bench_result`:
  throughput benchmarks with per-sample/per-worker raw data, aggregate and
  per-thread statistics, and scheduling/buffer metadata.
* `memcat_latency_config` → `memcat_latency_run` → `memcat_latency_result`:
  chain geometry, raw latency samples, statistics, scheduling metadata.
* `memcat_sweep_config` → `memcat_sweep_run` → `memcat_sweep_result`:
  per-size points with raw samples and statistics plus heuristic transition
  analysis (`memcat_sweep_analyze`).
* `memcat_scale_config` → `memcat_scale_run` → `memcat_scale_result`:
  embedded `memcat_bench_result` per thread count plus speedup/efficiency.
* `memcat_compare_config` (base bench config) → `memcat_compare_run` →
  `memcat_compare_result`: embedded `memcat_bench_result` per executed backend,
  skip reasons for unavailable backends, speedup and checksum agreement.

`output.c` writes all formats directly from these structures:

* Human tables include configuration, environment, results and explicit
  methodology notes.
* JSON (`memcat.v1`): every document has `schema`, `tool`, `command`,
  `generated_at_utc`, `environment` (including `backends` and
  `default_backend`), `config`, and `results`. Throughput statistics always
  appear as both `*_gbps` (10^9 B/s) and `*_gibps` (2^30 B/s). Raw samples are
  included so medians/means/min/max/stddev are recomputable.
* CSV: RFC 4180 quoting, metadata columns repeated on each row, explicit unit
  column names, header/row counts and cross-format values validated by tests.

## Error handling and portability

* Usage errors exit with code 2; runtime/allocation failures exit with code 1.
* Unsupported or uncompiled kernel requests are rejected *before* any buffer
  allocation or kernel call, with a reason listing the failed compilation
  check or the CPUID/XGETRV/auxv/sysctl evidence.
* `--json -` / `--csv -` suppress the human table so stdout is machine
  readable; output files are opened before long runs to fail early on bad
  paths.
* Memory allocation failures include requested sizes and suggestions; a
  warning is printed when total allocation exceeds 75% of physical memory.
* Windows/MinGW requires `__USE_MINGW_ANSI_STDIO=1` for C99 formats (set by
  CMake and `feature.h`); MSVC scalar kernels use function-level
  `#pragma optimize("", off)` to preserve the scalar baseline.
* `MEMCAT_COMPILE_ONLY=ON` builds only `memcat_core` (no link) for
  header/portability validation against sysroots such as FreeBSD.
