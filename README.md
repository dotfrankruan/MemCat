# MemCat

**MemCat** is a cross-architecture memory hierarchy benchmarking suite written
in C17. It measures sequential read, sequential write, memory copy and
random-access latency across multiple SIMD backends, characterizes the memory
hierarchy with automatic working-set sweeps, measures multithreaded bandwidth
scaling, and compares every supported backend under identical conditions.

The design goal is **measurement correctness, reproducibility and portability
over impressive numbers**. Timed regions exclude allocation, initialization,
prefaulting, thread creation and warm-up; workers start from a synchronized
gate; optional SIMD kernels are compiled independently and executed only after
runtime CPU/OS feature checks; generated machine code is inspected for each
backend (see [docs/asm-inspection.md](docs/asm-inspection.md)).

Current release: **1.1.0** (see [CHANGELOG.md](CHANGELOG.md)).

## Supported platforms and backends

| Architecture | Operating systems | SIMD backends |
| --- | --- | --- |
| AArch64 (`arm64`/`aarch64`) | macOS (Apple Silicon), Linux, FreeBSD, Windows | `neon`, `asm` (optional hand-written AArch64 assembly), `sve`, `sve2`; optional assembly twins `sve-asm`, `sve2-asm` |
| x86-64 | Linux, macOS, FreeBSD, Windows | `sse2`, `avx2`, `avx512` (AVX-512F); optional hand-written assembly twins `sse2-asm`, `avx2-asm`, `avx512-asm` |
| RISC-V 64 | Linux, FreeBSD (where toolchain permits) | `rvv` (RVV 1.0, runtime vector length); optional assembly twin `rvv-asm` |
| POWER (ppc64le) | Linux, FreeBSD | `vsx`; optional assembly twin `vsx-asm` |
| any | all | `scalar` (portable C17 64-bit baseline) |

* **Compilers:** GCC and Clang (Apple Clang on macOS); MinGW-w64 GCC on
  Windows; Clang 17+ is recommended for RISC-V vector intrinsics. No
  third-party runtime dependencies.
* **Runtime dispatch:** CPUID/XGETBV on x86-64; `getauxval`/`elf_aux_info`/
  `sysctl`/`hwprobe` on ARM, RISC-V and POWER; OS support for AVX state is
  checked before AVX2/AVX-512 is allowed. Explicit requests for unavailable
  backends are rejected with a helpful reason and are never executed.
* **Per-file ISA flags:** optional-ISA backends are the only translation units
  compiled with flags such as `-msse2`, `-mavx2`, `-mavx512f`, `-march=...sve`
  or `-march=rv64gcv`. The executable and all other sources are compiled for
  the baseline architecture (on x86-64, `-march=x86-64` is passed explicitly so
  distro compilers that default to x86-64-v3 cannot leak optional instructions
  into the baseline binary).
* **`memcat info`** reports every backend's compiled, runtime-supported and
  available state, runtime vector length (SVE/RVV), reasons for unavailability
  and the AUTO default.

See [docs/compatibility.md](docs/compatibility.md) for the per-architecture,
per-OS validation matrix (native, emulated, compile-only, untested) and
[docs/architecture.md](docs/architecture.md) for the implementation.

## Features

* **Benchmarks:** sequential `read`, sequential `write`, memory `copy`,
  dependency-chained pointer-chasing `latency`, working-set `sweep`,
  multithreaded `scale`, all-backend `compare`, and environment `info`.
* **Ten backends:** portable scalar, AArch64 NEON, optional AArch64 assembly,
  AArch64 SVE, AArch64 SVE2, x86-64 SSE2, x86-64 AVX2, x86-64 AVX-512F,
  RISC-V RVV 1.0, and POWER VSX. Every backend implements read, write and copy
  with independent accumulators, loop unrolling, arbitrary alignment/tail
  handling and a checksum-identical read sink.
* **Runtime vector length:** SVE/SVE2 (`svcntb`/predicates) and RVV
  (`vsetvlmax`/`vsetvl`) never assume a fixed width.
* **Measurement controls:** aligned allocation, deterministic
  initialization/prefaulting, synchronized start gate, fixed transfer size and
  fixed-duration modes, configurable warm-up time, and sample-duration / work
  floors for sweeps.
* **Working-set sweep:** 4 KiB through 512 MiB by default (configurable
  `--min`, `--max`, `--factor`), adaptive minimum sample work, minimum sample
  duration, warm-up time, repeated samples, median/mean/min/max/stddev, raw
  samples, and heuristic candidate-transition detection that never claims a
  transition *is* a cache level.
* **Scheduling controls:** Linux `sched_setaffinity`, FreeBSD
  `cpuset_setaffinity`, Windows `SetThreadAffinityMask` (CPUs 0–63), and macOS
  QoS classes. Latency benchmarks run on a dedicated thread so the same
  supported scheduling controls apply. macOS has **no strict CPU affinity**;
  `--affinity` there warns and is ignored, and the report says so.
* **Statistics done explicitly:** mean and median are reported and labelled
  separately for aggregate and per-thread statistics; JSON/CSV/tables are
  cross-validated from the same data.
* **Outputs:** human-readable tables, `memcat.v1` JSON, RFC-4180 CSV, with
  both GB/s (10^9 B/s) and GiB/s (2^30 B/s) and latency in ns.
* **Portability layer:** threads, atomics, clocks, aligned memory, topology,
  caches, memory size, affinity and QoS are abstracted for Linux, macOS,
  FreeBSD and Windows.
* **Tests & CI:** unit tests for kernels, dispatch, chains, statistics,
  harness invariants, outputs, CLI end-to-end tests, JSON/CSV cross-validation,
  generated-assembly inspection, native and cross/QEMU CI jobs.

## Building

Requirements: CMake ≥ 3.21, a C17 compiler (GCC/Clang; Apple Clang on macOS;
MSVC/clang-cl or MinGW on Windows), threads, and optionally `python3` for the
optional assembly-inspection test/script (not a runtime dependency).

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
sh scripts/inspect_kernels.sh build/memcat
```

Options:

| Option | Default | Meaning |
| --- | --- | --- |
| `MEMCAT_ENABLE_ASM` | `OFF` | Build the optional hand-written assembly backends for the target: AArch64 `asm` (NEON), `sve-asm`, `sve2-asm`; x86-64 `sse2-asm`, `avx2-asm`, `avx512-asm`; RISC-V `rvv-asm`; POWER `vsx-asm`. Each `<isa>-asm` is built only when its intrinsics backend is compiled. Requires GCC/Clang/MinGW (not MSVC). |
| `MEMCAT_ENABLE_AVX512` | `ON` | Probe and build the x86-64 AVX-512F backend when the toolchain supports it. |
| `MEMCAT_ENABLE_SVE` | `ON` | Probe and build AArch64 SVE and SVE2 backends when the toolchain supports them. |
| `MEMCAT_ENABLE_RVV` | `ON` | Probe and build the RISC-V RVV 1.0 backend when the toolchain supports it. |
| `MEMCAT_ENABLE_VSX` | `ON` | Probe and build the POWER VSX backend when the toolchain supports it. |
| `MEMCAT_BUILD_TESTS` | `ON` | Build unit and CLI tests. |
| `MEMCAT_WARNINGS_AS_ERRORS` | `OFF` | Add `-Werror` (GCC/Clang) or `/WX` (MSVC). CI enables this. |
| `MEMCAT_NATIVE_ARCH` | `OFF` | Add `-mtune=native` (when supported) for local scheduling tuning; never enables optional ISA extensions for the whole executable, so per-backend ISA isolation is preserved. |
| `MEMCAT_COMPILE_ONLY` | `OFF` | Build only the `memcat_core` static library (no executable/tests) for compile-only cross validation with sysroots. |
| `MEMCAT_REQUIRE_BACKENDS` | empty | Semicolon-separated backends that must be compiled (e.g. `sse2;avx2;avx512`); configuration fails if a probe drops one. CI sets this per job. |

`cmake --install build` installs the `memcat` executable and the README,
LICENSE and CHANGELOG. Global ISA flags such as `-mavx2` in `CMAKE_C_FLAGS`
are rejected at configure time on x86-64 (and warned about on AArch64/RISC-V)
because they would leak optional instructions into the baseline code.

Each backend is probed with `check_c_source_compiles` using its own flag set.
If the probe fails, the backend is reported as not compiled (with a reason in
`memcat info`) and the build continues. On AArch64 the SVE probe uses
`-march=armv8.2-a+sve`; SVE2 uses `-march=armv8.5-a+sve2` (or `armv9-a+sve2`);
RVV uses `-march=rv64gcv`; VSX uses `-mcpu=power8 -mvsx -maltivec`. MSVC uses
`/arch:AVX2` and `/arch:AVX512`.

### Cross-compilation and compile-only builds

Toolchain files are provided in `cmake/toolchains/`:

* `linux-aarch64.cmake`, `linux-x86_64.cmake`, `linux-riscv64.cmake`,
  `linux-ppc64le.cmake` — GCC cross toolchains with `CMAKE_CROSSCOMPILING_EMULATOR`
  set to `qemu-*-static` so CTest runs unit tests under QEMU user-mode
  (functional correctness only; emulated throughput is never real hardware
  performance).
* `windows-x86_64-mingw.cmake` — MinGW-w64 cross build (compile-only unless run
  under Wine; CI also runs a native MSYS2 UCRT64 Windows job).
* `freebsd-x86_64-clang.cmake` — compile-only static-library validation
  against a FreeBSD sysroot (`base.txz` headers/libs extracted):
  `MEMCAT_FREEBSD_SYSROOT=/path/to/sysroot cmake ... -DMEMCAT_COMPILE_ONLY=ON`.

Example Linux AArch64 cross build with QEMU tests:

```bash
cmake -S . -B build-arm -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/linux-aarch64.cmake \
  -DMEMCAT_ENABLE_ASM=ON -DMEMCAT_WARNINGS_AS_ERRORS=ON
cmake --build build-arm
ctest --test-dir build-arm --output-on-failure
sh scripts/inspect_kernels.sh build-arm/memcat
```

## Quick start

```bash
memcat read --size 256M --threads 4
memcat write --size 256M --threads 10
memcat copy --size 256M
memcat latency --size 64M
memcat sweep --min 4K --max 512M
memcat scale --size 256M --threads 1,2,4,6,8,10
memcat compare --size 256M --mode read
```

More examples:

```bash
memcat info                                     # environment + backend availability
memcat read --size 256M --threads 8 --duration 2 --repeats 3 --kernel asm --json out.json
memcat read --size 256M --kernel avx2           # explicit backend (rejected with reason if unavailable)
memcat compare --mode copy --size 256M --threads 4 --json compare.json --csv compare.csv
memcat latency --size 64M --passes 8 --repeats 5 --stride 128 --seed 0x1234
memcat latency --size 64M --qos user-interactive # macOS scheduling hint (dedicated benchmark thread)
memcat latency --size 64M --affinity 0           # Linux/FreeBSD/Windows pinning (first listed CPU)
memcat sweep --mode latency --min 4K --max 256M --factor 1.5 --stride 64 --repeats 5
memcat sweep --min 4K --max 512M --min-sample-bytes 16M --sample-time 0.001 --warmup-time 0.1
memcat scale --mode copy --size 128M --threads 1,2,4,6,8,10 --qos user-interactive
memcat read --size 64M --threads 4 --json -     # JSON only on stdout, no table
```

By default `--size` is the working-set size **per thread** for
`read`/`write`/`copy`/`scale`/`compare` (so `--size 256M --threads 4`
allocates 1 GiB for read/write and 2 GiB for copy). For `latency` and latency
sweeps it is a single chain. Total allocated bytes are printed in the
configuration section and included in bench/scale/compare JSON.

Run `memcat --help` or `memcat <command> --help` for the full option reference.

## Commands and options

| Command | Purpose |
| --- | --- |
| `read` | Sequential read bandwidth (all bytes loaded and XOR-folded into a checksum). |
| `write` | Sequential write bandwidth (non-trivial runtime 128-bit pattern; not memset/bzero/DC ZVA). |
| `copy` | Memory copy bandwidth (private source/destination per worker unless `--shared-buffer`). |
| `latency` | Random-access latency via a single dependency-chained pointer-chase cycle on a dedicated thread. |
| `sweep` | Working-set size sweep, `--mode read|write|copy|latency` (default `read`). |
| `scale` | Throughput across a list of thread counts, `--mode read|write|copy`. |
| `compare` | Runs every compiled+runtime-supported backend under identical configuration, reports speedup and checksum agreement, lists unavailable backends and reasons. |
| `info` | CPU, OS, cache, memory, compiler, timer, default backend and full backend availability table. |

Frequently used options:

* `--size <size>`: working set. Suffixes `B`, `K`/`KiB`, `M`/`MiB`, `G`/`GiB`,
  `T`/`TiB` are binary (1024^n); `KB`, `MB`, `GB`, `TB` are decimal (1000^n).
  Fractional values such as `1.5M` are accepted when they resolve to whole
  bytes. `256M` means 256 MiB = 268435456 bytes.
* `--threads <n|list>`: single worker count for direct commands/sweep/compare;
  comma list for `scale` (sorted and de-duplicated; default `1,2,4`). Latency
  is single-threaded (`--threads 1`).
* `--duration <seconds>`: fixed-duration mode for direct benchmarks/scale.
  Sweep uses fixed-work samples with adaptive work and time floors instead.
* `--repeats <n>`, `--warmup <n>`, `--warmup-time <seconds>`: timed samples,
  untimed warm-up passes/samples, and an additional minimum warm-up wall time
  per worker/sweep point. Defaults: direct commands 1 repeat, 1 warm-up,
  0 s warm-up time; sweep 5 repeats, 2 warm-up samples, 0.05 s warm-up time.
* `--sample-time <seconds>`: minimum wall duration of each fixed-work timed
  sample (latency or sweep; sweep default 0.0005 s; extra passes are counted).
* `--min-sample-bytes <size>` (bandwidth sweep, default 8M; 0 = one pass) and
  `--min-sample-accesses <n>` (latency sweep, default 262144): minimum sample
  work floors.
* `--kernel auto|scalar|neon|asm|sve|sve2|sse2|avx2|avx512|rvv|vsx|<isa>-asm`
  (`sse2-asm`, `avx2-asm`, `avx512-asm`, `sve-asm`, `sve2-asm`, `rvv-asm`, `vsx-asm`):
  backend selection. Aliases `assembly`, `avx-512`, `avx512f`, `avx512f-asm`,
  `rvv1.0`, `riscv-v`, `power-vsx` are accepted. Default `auto` uses the
  architecture policy below and never picks an assembly backend. `asm` and the
  `*-asm` backends require `-DMEMCAT_ENABLE_ASM=ON`. Not valid for `compare`,
  which runs every available backend, so intrinsics and assembly twins appear
  side by side.
* `--align <size>`: buffer alignment (power of two; default max(64, reported
  cache line)).
* `--units gb|gib`: primary table bandwidth unit. JSON and CSV always contain
  both GB/s and GiB/s.
* `--qos default|user-interactive|user-initiated|utility|background`: macOS
  per-worker QoS (also on the latency benchmark thread). Only `default` is
  valid on Linux/FreeBSD/Windows.
* `--affinity <list>`: CPU pinning, e.g. `0-3,6`. Linux `sched_setaffinity`,
  FreeBSD `cpuset_setaffinity`, Windows `SetThreadAffinityMask` (CPUs 0–63).
  Worker `i` uses `cpus[i % count]`; latency uses the first listed CPU and
  reports the actual CPU. On macOS warns, is ignored and is reported
  unsupported (never claimed as affinity).
* `--shared-buffer`: share the source buffer across workers (read, or copy
  with private destinations). Shared writes are rejected. Default is a
  separate buffer per worker.
* `--json <path|->`, `--csv <path|->`: exports. File paths keep the table on
  stdout; `-` suppresses the table and writes only that export to stdout.
* Latency options: `--stride <size>` (default OS-reported cache line),
  `--passes <n>` (default 4), `--seed <n>` decimal or `0x` hex (default
  `0x9e3779b97f4a7c15`).
* Sweep options: `--min`, `--max`, `--factor`, `--mode`,
  `--bw-drop-threshold <pct>` (default 15), `--lat-jump-threshold <pct>`
  (default 25), plus latency options with `--mode latency`.

## Runtime dispatch and AUTO policy

`auto` is deliberately conservative and **does not assume the widest ISA is
fastest**:

| Host | AUTO preference |
| --- | --- |
| AArch64 | `neon` → `scalar` (existing default preserved) |
| x86-64 | `avx2` → `sse2` → `scalar` |
| RISC-V 64 | `rvv` → `scalar` |
| POWER ppc64le | `vsx` → `scalar` |
| other | `scalar` |

SVE/SVE2 and AVX-512 are opt-in; use `memcat compare` to measure which backend
is actually fastest on a given machine (clock behaviour, vector-length
startup, core type and memory limits mean the widest ISA is not always best).

Runtime checks (never execute unsupported instructions):

* **x86-64:** CPUID leaves 1 and 7 plus `XGETBV(0)` (executed only when CPUID
  reports OSXSAVE). AVX2 requires CPUID AVX2, AVX, OSXSAVE and XCR0 XMM+YMM
  state (`0x6`); AVX-512F requires CPUID AVX-512F plus XCR0 opmask+ZMM state
  (`0xE6`).
* **AArch64:** NEON is baseline; SVE/SVE2 come from `getauxval` on Linux,
  `elf_aux_info` on FreeBSD, `hw.optional.arm.FEAT_SVE`/`FEAT_SVE2` sysctl on
  macOS, and `IsProcessorFeaturePresent` where available on Windows.
* **RISC-V:** Linux `riscv_hwprobe` key `IMA_EXT_0` V bit (fallback
  `getauxval(AT_HWCAP)` bit 21); FreeBSD `elf_aux_info(AT_HWCAP)`.
* **POWER:** `PPC_FEATURE_HAS_VSX` from `getauxval`/`elf_aux_info`.

`memcat info` prints a table of every backend with `Compiled`, `Runtime`,
`Available`, `VLEN(B)` and `Notes`/reasons, plus the AUTO default. JSON
`environment.backends` carries the same data. Explicit `--kernel` requests for
unavailable backends fail before running with, for example:

```text
memcat: error: kernel 'avx512' is not available: not supported by this CPU/OS:
CPUID max_leaf=13 SSE2=1 OSXSAVE=1 AVX=1 XCR0=0x21f YMM-state=1 AVX2=1 AVX-512F=0 ZMM-state=0
```

## Output

### Human-readable tables

Every run prints **Configuration** (mode, kernel, threads, working set, bytes
transferred, placement, alignment, warm-up and warm-up time, sample time
floor, QoS/affinity, units), **Environment** (CPU, arch with compiled backends
and AUTO default, cores/clusters, OS, page size, memory, OS-reported cache
summary, compiler, build type, timer), **Results**, and **Notes**.

* `read`/`write`/`copy`: aggregate table with Median, **Mean**, Min, Max,
  StdDev (both GB/s and GiB/s); per-thread table with Bytes/sample, Elapsed
  median, **Elapsed mean**, GB/s median, **GB/s mean**, GiB/s median;
  per-sample aggregate table.
* `latency`: latency median, **mean**, min, max, stddev in ns, median access
  rate, per-sample accesses/elapsed/latency.
* `sweep`: row per size with Median, **Mean**, Min, Max, StdDev, change vs
  previous size, candidate flag, plus list of potential transitions and
  caveats.
* `scale`: per-thread median (explicitly the median across workers of each
  worker's median), aggregate median/min/max/stddev, speedup and efficiency.
* `compare`: per-backend aggregate median (primary and secondary units),
  **mean**, min, max, stddev, speedup vs scalar and checksum agreement, plus
  the unavailable-backends list with reasons.
* `info`: environment and detailed backend availability table.

### JSON (`memcat.v1`)

Every JSON document has `schema`, `tool` (`MemCat` `1.1.0`),
`generated_at_utc`, `environment` (including `default_backend` and
`backends[]`), `config`, and `results`.

* Throughput statistics always appear as `*_gbps` (10^9 bytes/s) and
  `*_gibps` (2^30 bytes/s), each containing `median`, `mean`, `min`, `max`,
  `stddev`, `count`.
* Raw samples (per repeat and per worker for throughput modes) are included.
* Per-thread entries include `bytes_per_sample`, `elapsed_ms` with
  `median`, **`mean`**, `min`, `max`, `stddev`, and `gbps`/`gibps` statistics.
* Latency JSON includes chain geometry, scheduling controls, raw samples and
  statistics.
* Sweep JSON records sampling controls (`warmup_time_seconds`,
  `min_sample_duration_seconds`, `min_sample_bytes_per_worker`,
  `min_sample_accesses`), per-point statistics, raw values,
  `change_pct_from_previous` (`null` for the first point),
  `potential_boundary`, `near_reported_cache`, and the heuristic caveat.
* Scale JSON embeds full per-thread/sample data per run plus
  `per_thread_summary` (median across workers of per-worker medians).
* Compare JSON lists every backend with `compiled`, `runtime_supported`,
  `available`, `executed`, `skip_reason`; executed entries embed full
  aggregate/per-thread/sample data, `speedup_vs_scalar`,
  `checksum_matches_scalar` and checksum.
* `bytes_basis` states that throughput is payload-based effective application
  bandwidth, not physical DRAM traffic.

### CSV

CSV exports repeat compact environment metadata (`tool_version`, `command`,
`arch`, `os`, `cpu_model`, `compiler`) on every row, quote fields per RFC 4180
and use explicit unit/statistic column names.

* `read`/`write`/`copy`: one row per (sample, thread); includes raw sample
  values plus `thread_elapsed_ms_median`, `thread_elapsed_ms_mean`,
  `thread_gbps_median`, `thread_gbps_mean`, `thread_gibps_median`,
  `thread_gibps_mean`, `warmup_time_seconds`, `min_sample_duration_seconds`.
* `latency`: one row per sample; includes CPU, QoS, affinity flags, warm-up
  time and minimum sample duration.
* `sweep`: one row per size with median AND mean columns (`median_gbps`,
  `mean_gbps`, `median_gibps`, `mean_gibps`, `median_latency_ns`,
  `mean_latency_ns`), thresholds, boundary flag, cache context and sampling
  controls.
* `scale`: one row per (run, sample) with aggregate stats, per-thread summary
  median/min/max, speedup/efficiency and warm-up time.
* `compare`: rows per (backend, sample, thread) for executed backends and one
  row per skipped backend with `skip_reason`; includes speedup and checksum
  agreement columns.

### GB/s versus GiB/s and payload versus DRAM

* **GB/s** = 10^9 bytes/s; **GiB/s** = 2^30 bytes/s;
  `1 GiB/s = 1.073741824 GB/s`; `1 GB/s = 0.931322574615478515625 GiB/s`.
* **Latency** is always ns.
* All bandwidth values are **effective application bandwidth on payload
  bytes**: read = bytes read, write = bytes written, copy = bytes copied
  counted **once** (not read + written). Physical DRAM/L2 traffic can differ
  (copy ≈ 2× payload plus write-allocate/RFO; writebacks, prefetchers,
  compression, ECC and caches all matter). MemCat does not read hardware
  performance counters and never labels effective bandwidth as DRAM traffic.

## Methodology summary

The full methodology is in [docs/methodology.md](docs/methodology.md). Key
points:

* **Excluded from timing:** allocation, initialization and page prefaulting,
  thread creation, QoS/affinity setup, chain construction, warm-up, output.
* **Start gate & timing:** atomic ready/go/done gate with spin-yield waiting;
  monotonic clock (`CLOCK_MONOTONIC_RAW`, `CLOCK_MONOTONIC`, or
  `QueryPerformanceCounter`); per-thread elapsed = own end − start; aggregate
  wall = latest end − earliest start; aggregate throughput = total payload
  bytes / wall.
* **Kernels:** 8 independent accumulators/unrolled vectors, read checksums
  prevent dead-code elimination, write/copy use a runtime pattern and one
  compiler barrier after the loop; no barrier or call inside hot loops.
* **Warm-up & sampling floors (v1.1):** `--warmup-time` extends untimed
  warm-up to a minimum wall duration; `--sample-time` extends fixed-work
  samples with extra passes until a minimum duration is met (all extra passes
  are counted); sweeps use configurable `--min-sample-bytes` /
  `--min-sample-accesses` work floors. Defaults: direct benchmarks warm-up
  time 0; sweep warm-up time 0.05 s, minimum sample duration 0.5 ms, minimum
  sample bytes 8 MiB or 262144 dependent loads.
* **Statistics:** median and mean are computed separately and labelled;
  standard deviation is sample stddev (n − 1, 0 for n = 1); raw samples are
  retained. Per-thread statistics are over that worker's repeated samples;
  aggregate statistics are over aggregate per-sample values.
* **Latency:** single-cycle random permutation over stride-sized slots
  (default cache line), Fisher–Yates/SplitMix64 seed, single serial volatile
  pointer-chase chain unrolled 8×, latency = elapsed ns / dependent loads.
  Runs on a dedicated benchmark thread so supported QoS/affinity controls
  apply; no independent chains or MLP.
* **Sweep transitions:** geometric sizes rounded to ≤ ~1.6% relative
  granularity; candidate flag for median bandwidth drop ≥ threshold (default
  15%) or median latency increase ≥ threshold (default 25%) between adjacent
  sizes. Transitions are heuristic candidates, **not** confirmed cache levels.
  OS-reported cache sizes inside an interval are context only. macOS default
  QoS can migrate workers mid-sweep; use `--qos` and warm-up time.
* **Scale:** each thread count is a fresh run with its own allocation,
  initialization, warm-up and synchronized samples; speedup/efficiency refer
  to the 1-thread run when present.
* **Compare:** runs all available backends sequentially under one identical
  configuration; reports per-backend aggregate/per-thread stats, raw samples,
  speedup vs scalar and checksum agreement; unavailable backends are never
  executed.

## Platform behavior

| Capability | Linux | macOS | FreeBSD | Windows |
| --- | --- | --- | --- | --- |
| Timer | `CLOCK_MONOTONIC_RAW` | `CLOCK_MONOTONIC_RAW` | `CLOCK_MONOTONIC` | `QueryPerformanceCounter` |
| Threads/atomics | pthreads + `__atomic` | pthreads + `__atomic` | pthreads + `__atomic` | Win32 threads + `Interlocked` (MSVC) / `__atomic` (GCC/Clang) |
| Aligned alloc | `posix_memalign` | `posix_memalign` | `posix_memalign` | `_aligned_malloc` |
| CPU affinity | `sched_setaffinity` | **not supported** (warning; never claimed) | `cpuset_setaffinity` | `SetThreadAffinityMask` (CPUs 0–63) |
| Scheduling hint | `--qos default` only | `pthread_set_qos_class_self_np` | `--qos default` only | `--qos default` only |
| Cache info | sysfs cache index | sysctl incl. perflevel clusters | sysctl cache keys | `GetLogicalProcessorInformationEx` |
| CPU/memory info | `/proc/cpuinfo`, device-tree, `/etc/os-release`, sysconf | sysctl + uname | sysctl + uname | `GetNativeSystemInfo`, `GlobalMemoryStatusEx`, registry, `RtlGetVersion` |
| Runtime ISA detection | `getauxval`, `riscv_hwprobe`, CPUID/XGETBV | sysctl, CPUID/XGETBV | `elf_aux_info`, CPUID/XGETBV | CPUID/XGETBV, `IsProcessorFeaturePresent` |

Missing/unavailable capabilities are reported explicitly (`n/a`/`null`/reason
strings); MemCat never invents cache sizes, affinity or feature support.
Details and exact validation status are in
[docs/compatibility.md](docs/compatibility.md).

## Reproducibility and limitations

* **No PMU/counter access:** physical DRAM traffic is not measured; only
  effective application payload bandwidth.
* **Latency is a single dependency chain:** average load-to-use latency, no
  MLP, no tail distribution; prefetchers/TLB/page walks affect large chains.
* **No non-temporal stores/cache hints:** kernels use ordinary cached
  load/store instructions; writes may incur write-allocate/RFO traffic.
* **Emulation is correctness-only:** QEMU/Rosetta results must never be read
  as hardware performance. See the compatibility matrix for validation type.
* **AVX-512:** compiled and inspected locally; locally no AVX-512F hardware
  or emulator was available to execute it (runtime rejection tested; the same
  unit tests run automatically on AVX-512-capable machines/CI).
* **macOS:** no strict CPU affinity; default QoS can migrate workers between
  P and E cores, including mid-sweep; OS-reported cache L2 values are shared
  cluster sizes. Use `--qos`, `--warmup-time`, `--sample-time` for steadier
  measurements.
* **Scheduling/skew:** start gate removes deliberate stagger, but OS wake-up
  skew remains inside aggregate makespan; oversubscription (> logical CPUs)
  warns and time-slices. Thread counts larger than available CPUs can share
  CPUs round-robin with `--affinity`.
* **Small buffers / tiny chains:** function-call and loop overhead remains
  part of tiny-buffer throughput; sweeps apply work/time floors, but direct
  tiny runs are still noisier. Frequency ramp-up is reduced, not eliminated.
* **Memory pressure:** total allocation is reported; >75% of OS-reported RAM
  triggers a warning; swaps/compression/allocation failures make results
  unreliable.
* **Huge pages / NUMA:** ordinary 4 KiB/16 KiB pages; no huge-page requests or
  NUMA policy (CPU affinity only). Multi-socket NUMA is not managed.
* **Windows:** affinity limited to CPUs 0–63 (no processor-group spanning);
  non-default QoS unsupported; MSVC scalar baseline uses unoptimized functions
  to guarantee scalar codegen.
* **FreeBSD:** compile-only validated in this release; runtime behavior not
  exercised locally.
* **Sweep transitions:** heuristic only; thresholds configurable; check raw
  samples and OS topology before interpreting.
* **Service/VM noise:** hosted runners and shared machines are noisy; do not
  compare absolute numbers across machines without recording the environment.

Reproducibility checklist:

1. Record `memcat info`/JSON environment with results (CPU, OS, compiler,
   backend, vector length, cache summary, timer).
2. Use Release builds; note CMake options (`MEMCAT_ENABLE_ASM`, etc.).
3. Use mains power/quiet machine; avoid thermal throttling.
4. Choose scheduling deliberately: macOS `--qos`; Linux/FreeBSD/Windows
   `--affinity` and verify reported actual CPU.
5. Use `--warmup-time` and `--sample-time`/work floors, multiple `--repeats`,
   and inspect median/mean/min/max/stddev/raw samples.
6. State units (GB/s vs GiB/s), payload basis, kernel, mode and thread count.
7. Use `memcat compare` on the target machine rather than assuming the widest
   ISA is fastest.

## Validation, tests and CI

Local test commands:

```bash
ctest --test-dir build --output-on-failure
sh scripts/inspect_kernels.sh build/memcat
```

Test suite:

| Test | Coverage |
| --- | --- |
| `test_util` | size/number/list parsers, suffix rules, formatting, kernel enum/aliases, GB/s↔GiB/s, statistics |
| `test_kernels` | every runtime-supported backend over 32 sizes × 11 offsets (aligned and misaligned): read checksum vs scalar reference, write pattern + canaries, copy + canaries, cross-backend checksum agreement; status/selection/rejection matrix, vector-length reporting, cross-arch rejection |
| `test_platform` | environment collection, monotonic clock, QoS behavior per platform, affinity pinning/restore or unsupported errors, backend flags consistent with build |
| `test_bench` | harness invariants for read/write/copy, separate/shared buffers, fixed-size/fixed-duration, inner iterations, warm-up time + sample-duration floor, validation errors, QoS/affinity runs |
| `test_latency` | chain build/validation, deterministic offsets, chase semantics, non-multiple sizes, fixed-size/duration, warm-up/sample floor, latency scheduling (macOS QoS / Linux affinity / validation) |
| `test_sweep` | size generation, transition analysis with cache context, bandwidth/latency sweeps, configurable sampling floors, validation |
| `test_scale` | scaling runs, copy accounting, duration mode, no-baseline behavior, warm-up time, validation |
| `test_output` | table contents, JSON/CSV structure, escaping/quoting, row counts, backend listings, compare output |
| `cli_tests` | end-to-end CLI: help/version, error exit codes, all commands incl. compare, new timing options, stdout modes, platform QoS/affinity, unsupported-kernel rejection; `tests/validate_exports.py` cross-validates JSON/CSV numbers, mean vs median, sampling controls, scheduler fields, backends and compare |
| `inspect_kernels` | generated-assembly verification for every compiled backend (AArch64, x86-64, RISC-V, POWER) |

CI (`.github/workflows/ci.yml`):

* **Linux arm64 native** (`ubuntu-24.04-arm`): GCC and Clang with assembly
  backend ON, GCC with it OFF; unit + CLI tests, assembly inspection, sanitizer
  job (Clang ASan + UBSan).
* **Linux x86-64 native** (`ubuntu-latest`): GCC and Clang scalar/SSE2/AVX2/
  AVX-512 (runtime-supported kernels execute; unavailable rejected).
* **Cross/QEMU correctness** (`ubuntu-24.04-arm`): Linux AArch64 (GCC, asm +
  SVE/SVE2 with multiple SVE vector lengths), Linux x86-64 (QEMU `-cpu max`,
  AVX2; AVX-512 compiled/inspected), Linux RISC-V RVV (multiple VLEN), Linux
  POWER VSX. Emulated correctness only.
* **macOS arm64** (`macos-15`, `workflow_dispatch`): Apple Clang, asm ON and
  OFF, tests, assembly inspection, CLI smoke test. Gated behind manual
  dispatch because GitHub-hosted macOS runners were capacity-constrained and
  queued jobs were auto-cancelled; local Apple M5 validation covers it.
* **Windows x86-64** (`windows-latest`, MSYS2 UCRT64): native MinGW-w64
  build, unit tests and compare smoke test; locally verified compile-only.
* **Windows MinGW-w64 cross** (`ubuntu-latest`): compile-only CLI + tests
  build with `-Werror`.
* **FreeBSD x86-64** (`ubuntu-latest`): compile-only static-library build
  against a FreeBSD 15.2 sysroot with Clang.

Exact per-architecture/OS validation status and the local A/B regression check
against v1.0.0 are in [docs/compatibility.md](docs/compatibility.md).
Generated-code inspection details are in
[docs/asm-inspection.md](docs/asm-inspection.md).

## Project structure

```text
CMakeLists.txt                 CMake build, ISA probes, per-file flags, tests
cmake/toolchains/              Cross/QEMU/compile-only toolchain files
include/memcat/                Public headers (kernels, bench, latency, sweep,
                               scale, compare, cpu_features, thread, platform,
                               output, cli, ...)
src/
  kernels.c                    Backend descriptor table, status/reasons, AUTO, select
  kernels_scalar.c             Portable scalar baseline
  kernels_neon.c               AArch64 NEON intrinsics
  kernels_asm.S                Optional AArch64 NEON assembly
  kernels_sve.c, kernels_sve2.c AArch64 SVE / SVE2 (runtime VL)
  kernels_sse2.c, kernels_avx2.c, kernels_avx512.c  x86-64 SIMD
  kernels_x86_asm.S            x86-64 SSE2/AVX2/AVX-512F hand-written assembly twins
  kernels_sve_asm.S            AArch64 SVE/SVE2 hand-written assembly twins
  kernels_rvv_asm.S            RISC-V RVV 1.0 hand-written assembly twin
  kernels_vsx_asm.S            POWER8 VSX hand-written assembly twin
  kernels_rvv.c                RISC-V RVV 1.0 (runtime VLEN)
  kernels_vsx.c                POWER VSX (ppc64le)
  cpu_features.c               CPUID/XGETBV, auxv, sysctl, hwprobe detection
  thread.c                     Thread/atomic abstraction (pthreads/Win32)
  memory.c                     Aligned allocation, initialization/prefault
  platform.c                   Environment, caches, clock, affinity, QoS
  bench.c, latency.c, sweep.c, scale.c, compare.c  Benchmark engines
  stats.c, util.c, output.c    Statistics, parsers, tables/JSON/CSV
  cli.c, main.c                CLI
tests/                         Unit tests, CLI tests, export validator
scripts/inspect_kernels.sh     Multi-architecture assembly inspection
docs/                          architecture, methodology, compatibility, asm-inspection
.github/workflows/ci.yml       CI matrix
CHANGELOG.md                   Release history
```

## License

GNU Affero General Public License v3.0 (AGPL-3.0). See [LICENSE](LICENSE).
