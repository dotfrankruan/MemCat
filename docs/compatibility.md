# MemCat v1.1.0 compatibility and validation matrix

Validation categories are kept strictly separate:

| Legend | Meaning |
| --- | --- |
| **Native** | Compiled and executed on real hardware of that architecture/OS; correctness and timing code paths run for real. |
| **Emulated** | Cross-compiled and executed under QEMU user-mode or Rosetta 2 translation. Used **only** for functional correctness (kernels, dispatch, harness, unit tests). Emulated throughput numbers are never treated as hardware performance. |
| **Compile-only** | Compiled (and for FreeBSD, archived into a static library) against the target headers/toolchain, but not executed. Catches portability/compile errors only. |
| **Untested** | Not compiled or not executed in the stated environment. |
| **Compiled + inspected** | Built into the binary and verified via `scripts/inspect_kernels.sh`; execution additionally requires CPU/OS support (runtime dispatch tested both ways where noted). |

## Architecture / OS / backend status in this release

| Arch / OS | Toolchain | scalar | NEON / asm | SVE / SVE2 | SSE2 | AVX2 | AVX-512F | RVV 1.0 | VSX | Highest validation performed |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| macOS arm64 (Apple M5, macOS 27.3.1) | Apple clang 21.0.0 | **Native** | **Native** (`neon`, `asm` with `MEMCAT_ENABLE_ASM=ON` and OFF) | **Compiled + inspected**; runtime **rejected** on M5 (sysctl reports SVE=0/SVE2=0) | n/a | n/a | n/a | n/a | n/a | Native unit tests, CLI tests, assembly inspection, ASan/UBSan (Debug), A/B timing check |
| macOS x86-64 (cross-slice on M5) | Apple clang 21 (`-DCMAKE_OSX_ARCHITECTURES=x86_64`) under Rosetta 2 | **Emulated** (Rosetta) | n/a | n/a | **Emulated** (Rosetta) | **Compiled + inspected**; runtime **rejected** (Rosetta CPUID has OSXSAVE=0/AVX=0) | **Compiled + inspected**; runtime **rejected** (no AVX-512F/OS state) | n/a | n/a | All 10 CTest tests incl. CLI + export validator under Rosetta |
| Linux arm64 (Ubuntu 24.04, QEMU user-mode) | GCC 13.3 cross + qemu-aarch64-static `-cpu max` | **Emulated** | **Emulated** (`neon`, `asm`) | **Emulated**: SVE and SVE2 kernels, multiple vector lengths (16/64/256 B for `sve-max-vq=1/4/16`) | n/a | n/a | n/a | n/a | n/a | 9/9 CTest tests under QEMU + assembly inspection; CI native arm64 job runs supported kernels natively |
| Linux x86-64 (Ubuntu 24.04, QEMU user-mode) | GCC 13.3 cross + qemu-x86_64-static `-cpu max` | **Emulated** | n/a | n/a | **Emulated** | **Emulated** | **Compiled + inspected**; QEMU `-cpu max` does not expose AVX-512F, so runtime **rejected** (not executed under emulation) | n/a | n/a | 9/9 CTest tests under QEMU; native Linux x86-64 CI job auto-runs AVX-512 when hardware supports it |
| Linux riscv64 (Ubuntu 24.04, QEMU user-mode) | GCC 13.3 cross (`-march=rv64gcv`) + qemu-riscv64-static `-cpu rv64,v=true,vext_spec=v1.0` VLEN=128/256/512/1024 bits | **Emulated** | n/a | n/a | n/a | n/a | n/a | **Emulated** across VLEN 128–1024 bits (runtime VLEN; QEMU rejects VLEN=64, so the VLMAX=1 scalar fallback is not exercised by an emulator run) | n/a | 9/9 CTest tests under QEMU + assembly inspection |
| Linux ppc64le (Ubuntu 24.04, QEMU user-mode) | GCC 13.3 cross (`-mcpu=power8 -mvsx -maltivec`) + qemu-ppc64le-static `-cpu power9` | **Emulated** | n/a | n/a | n/a | n/a | n/a | n/a | **Emulated** | 9/9 CTest tests under QEMU + assembly inspection |
| Windows x86-64 | MinGW-w64 GCC 13 (cross) | **Compile-only** locally; native CI job (MSYS2 UCRT64) | n/a | n/a | compile | compile | compile | n/a | n/a | Locally: CLI executable + all test binaries compile cleanly with `-Werror` (not executed). CI `windows-x86_64` runs native unit tests and a compare smoke test. |
| FreeBSD x86-64 | Clang 23 (`--target=x86_64-unknown-freebsd15.2`, FreeBSD 15.2 sysroot) | **Compile-only** | n/a | n/a | compile | compile | compile | n/a | n/a | `MEMCAT_COMPILE_ONLY=ON` static core library with `-Werror`; not linked or executed |
| Linux arm64 native (e.g. Raspberry Pi 5) | GCC/Clang native | Not available locally; CI native `ubuntu-24.04-arm` runs unit tests for every runtime-supported backend | | | | | | | | Native CI coverage (not local hardware) |

## Runtime detection and rejection evidence

Detection code is compiled only for the matching target architecture and only
uses baseline instructions or OS APIs. Verified behavior:

* **Apple M5 macOS arm64**: `memcat info` reports compiled `scalar, neon, asm,
  sve, sve2`; runtime supported `scalar, neon, asm`; SVE/SVE2 rejected with
  `not supported by this CPU/OS: macOS sysctl hw.optional.arm.FEAT_SVE/FEAT_SVE2:
  NEON=1 SVE=0 SVE2=0`. SVE/SVE2 functions are present in the binary and
  verified by assembly inspection, but no SVE instruction is executed.
* **Rosetta 2 x86-64 build on M5**: CPUID/XGETBV reports `OSXSAVE=0 AVX=0`;
  SSE2 executes; AVX2 and AVX-512 are rejected before any call.
* **QEMU x86-64 `-cpu max`**: CPUID reports `AVX2=1 AVX-512F=0`; SSE2 and AVX2
  execute and pass all kernel tests; AVX-512 is rejected before any call.
* **QEMU AArch64**, **QEMU RISC-V** and **QEMU POWER**: available bits are
  exposed via `AT_HWCAP`/`hwprobe`/`elf_aux_info`; SVE2, RVV and VSX kernels
  execute and pass all tests; explicit requests for cross-architecture
  backends (e.g. `--kernel avx2` on AArch64, `--kernel neon` on x86-64) are
  rejected with `requires <arch>; this build targets <arch>`.
* **Unavailable backend rejection** is exercised by `tests/test_kernels.c`,
  `tests/test_platform.c`, and `tests/cli_tests.sh` on every platform.

## Generated-code inspection

`scripts/inspect_kernels.sh` disassembles the linked executable and checks
every compiled backend that is present:

* AArch64: NEON/asm `q` loads/stores + `eor.16b`; SVE/SVE2 `ld1*/ldr z` /
  `st1*/str z` + `eor z` and SVE2 `bcax` or `eor3` (GCC emits `eor3` from the
  XOR tree, Clang emits explicit `bcax`); scalar uses only `x` registers.
* x86-64: scalar has no `xmm/ymm/zmm` registers; SSE2 uses `xmm`/`pxor`;
  AVX2 uses `ymm`/`vpxor`; AVX-512 uses `zmm`/`vpxor*`/`vpternlog*` (memory
  operands folded into vector XORs are counted as vector memory operations);
  no calls to `memcpy`/`memset`/`bzero`/`memmove`.
* RISC-V: scalar has no vector instructions; RVV uses `vsetvli`, `vle64.v`,
  `vse64.v`, `vxor.vv` (runtime vector-length code).
* POWER: scalar has no VSX/vector registers; VSX uses `lxvd2x`/`lxv`,
  `stxvd2x`/`stxv`, `xxlxor`.

Observed counts and excerpts are recorded in
[asm-inspection.md](asm-inspection.md).

## Existing AArch64 backend regression check

v1.0.0 and v1.1.0 were built in Release mode on the same Apple M5 (macOS
27.3.1) and measured in 3 alternating rounds (`--size 64M --threads 1
--repeats 5 --warmup 2 --qos user-interactive`). Medians of three runs:

| Mode | Kernel | v1.0.0 GB/s | v1.1.0 GB/s | Delta |
| --- | --- | ---: | ---: | ---: |
| read | scalar | 78.03 | 71.82 | −8.0% |
| read | neon | 75.48 | 78.66 | +4.2% |
| read | asm | 78.09 | 82.92 | +6.2% |
| write | scalar | 81.12 | 88.20 | +8.7% |
| write | neon | 90.15 | 87.91 | −2.5% |
| write | asm | 89.18 | 89.70 | +0.6% |
| copy | scalar | 49.84 | 56.67 | +13.7% |
| copy | neon | 55.62 | 54.80 | −1.5% |
| copy | asm | 53.87 | 56.29 | +4.5% |

The existing scalar/NEON/asm hot loops are unchanged; deltas are within
±14% run-to-run variability on a shared Apple Silicon machine (background
load, frequency and QoS scheduling cause per-round scatter; medians shift
between repeated checks). No systematic regression was observed. These are
local sanity-check numbers, not hardware performance claims.

## Not validated in this environment

* Native execution on LM Linux AArch64 hardware (Raspberry Pi 5/Cortex-A76):
  covered by native GitHub Actions arm64 runners when available; local
  validation is QEMU user-mode only.
* Native AVX-512 execution: no AVX-512 hardware or emulator exposing
  AVX-512F was available locally. The backend is compiled, disassembled,
  unit-tested automatically whenever the runtime reports AVX-512F, and
  runtime rejection is verified on CPUs without AVX-512F.
* Windows runtime execution locally (compiled with MinGW-w64; CI job runs
  natively on `windows-latest`), and FreeBSD runtime execution (compile-only
  with a FreeBSD 15.2 sysroot).
* macOS GitHub-hosted CI runners are capacity-constrained; the macOS job is
  available via `workflow_dispatch` and all macOS validation listed above was
  run locally on Apple M5.
