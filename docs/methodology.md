# MemCat benchmark methodology (v1.1.0)

MemCat prioritises **measurement correctness and reproducibility** over
impressive numbers. This document describes exactly what is timed, what is
excluded, how statistics are computed, and which caveats apply. It applies to
all SIMD backends and all supported operating systems.

## 1. Principles

1. **Only the kernel work is inside a timed sample.** Allocation, buffer
   initialization/prefaulting, thread creation, scheduling setup, chain
   construction, warm-up and result collection are excluded.
2. **Workers start together.** All workers spin on an atomic start gate and are
   released by the main thread; the aggregate wall time is the makespan from
   the earliest worker start to the latest worker finish.
3. **No unsupported instructions are executed.** Optional-ISA kernels live in
   separate translation units compiled with per-file ISA flags and are only
   called after runtime CPU/OS feature detection succeeds.
4. **The scalar baseline is a real scalar baseline.** It is compiled with
   vectorizers disabled (and a zero-instruction opaque barrier where a compiler
   backend would otherwise widen loads/stores into SIMD).
5. **Effective application bandwidth is not physical DRAM traffic.** All
   throughput numbers are payload bytes divided by elapsed time; no claim is
   made about memory-bus bytes or hardware counters.
6. **Mean and median are distinct and labelled.** Tables, JSON and CSV state
   which statistic is shown and provide raw samples so every value can be
   recomputed.

## 2. Memory kernels

Each backend implements `read`, `write` and `copy` with the same observable
semantics:

* **read(buf, size)** loads every byte exactly once and returns a checksum
  derived from all data: the XOR of every full little-endian 64-bit word plus
  the XOR of remaining bytes. All backends return the identical checksum for
  any buffer length and alignment (validated against the scalar reference over
  sizes 0…65537 bytes and offsets 0…16 bytes).
* **write(buf, size, seed)** fills memory with a repeating 16-byte block
  `{seed, ~seed}` (little-endian). A non-trivial runtime pattern prevents the
  compiler from replacing the loop with `memset`/`bzero`/compressed-store
  shortcuts.
* **copy(dst, src, size)** copies non-overlapping regions byte-exactly. Both
  source and destination are checked with guard bytes in tests.

Backends and loop structure (see [architecture.md](architecture.md) and
[asm-inspection.md](asm-inspection.md) for generated-code details):

| Backend | Architecture | Vector width | Structure |
| --- | --- | --- | --- |
| `scalar` | portable | 64-bit GPR | 8 independent scalar accumulators, 8× unrolled |
| `neon` | AArch64 | 128-bit | 8× 16-byte loads/XORs per iteration |
| `asm` | AArch64 | 128-bit | hand-written `ldp/stp q` pairs, 8 accumulators |
| `sve` | AArch64 | runtime VL (128…2048-bit) | 8 independent SVE accumulators, `svcntb()`-driven loops |
| `sve2` | AArch64 | runtime VL | SVE2 build; read fold emits SVE2 `BCAX`/`EOR3` |
| `sse2` | x86-64 | 128-bit | 8× `xmm` operations per iteration |
| `avx2` | x86-64 | 256-bit | 8× `ymm` accumulators (256 B/iteration) |
| `avx512` | x86-64 | 512-bit | 8× `zmm` accumulators (512 B/iteration, AVX-512F) |
| `rvv` | RISC-V 64 | runtime VLEN | 8 independent `v` accumulators, `vsetvl` loops; arbitrary VLEN |
| `vsx` | POWER (ppc64le) | 128-bit | 8× VSX accumulators, `vec_xl`/`vec_xst`/`vec_xor` |

Design notes:

* **No barriers inside hot loops.** Read kernels consume loaded data into a
  returned checksum; write/copy kernels use a single compiler memory barrier
  *after* the loop (write/copy stores are observable side effects).
* **Alignment and tails.** Unaligned pointers and arbitrary lengths (including
  zero and odd sizes) are supported by every kernel. On strict-alignment
  targets (RVV) vector loads/stores are only issued for naturally aligned
  buffers; unaligned test buffers take a byte-safe path and still return the
  exact reference checksum.
* **Runtime vector length.** SVE/SVE2 use `svcntb()` and predicate-driven
  loops; RVV uses `vsetvlmax`/`vsetvl` with element-width 64 loops. Neither
  assumes a fixed vector length. RVV's unusual VLEN=64 (`vlmax=1`, odd) case
  is handled by the code's scalar pattern fallback (tested at VLEN 128–1024
  bits under QEMU; QEMU rejects VLEN=64).
* **Compiler flags are per backend.** Only `kernels_<isa>.c` is compiled with
  its ISA flag (`-msse2`, `-mavx2`, `-mavx512f`, `-march=...sve`, … or MSVC
  `/arch:...`). The executable and other translation units are explicitly
  compiled for the baseline ISA (`-march=x86-64` on x86-64) and never receive
  optional ISA flags. CMake runs a compile test per ISA and disables a
  backend cleanly if the toolchain cannot build it.

## 3. Runtime dispatch

`--kernel auto` is the default. AUTO policy is deliberately conservative and
never assumes the widest ISA is the fastest:

| Host architecture | AUTO order |
| --- | --- |
| AArch64 | `neon` (preserved from v1.0) → `scalar` |
| x86-64 | `avx2` → `sse2` → `scalar` |
| RISC-V 64 | `rvv` → `scalar` |
| POWER ppc64le | `vsx` → `scalar` |
| other | `scalar` |

SVE/SVE2 and AVX-512 are never chosen by AUTO; select them explicitly or use
`memcat compare` to see which backend is fastest on the current machine.

Runtime detection (only baseline instructions/OS interfaces are used):

* **x86-64**: CPUID leaf 1 (SSE2, OSXSAVE, AVX) and leaf 7 EBX (AVX2, AVX-512F)
  plus `XGETBV(0)`; AVX2 requires XCR0 XMM+YMM state (0x6), AVX-512F requires
  XCR0 opmask+ZMM state (0xE6). XGETBV is executed only when CPUID reports
  OSXSAVE. On non-x86 the CPUID instructions are not compiled into the binary.
* **AArch64**: NEON is mandatory. SVE/SVE2 bits come from
  `getauxval(AT_HWCAP/AT_HWCAP2)` on Linux, `elf_aux_info` on FreeBSD, and
  `sysctl hw.optional.arm.FEAT_SVE/FEAT_SVE2` (with alternate keys) on macOS.
  Windows ARM64 uses `IsProcessorFeaturePresent` where the SDK exposes an SVE
  query; SVE2 is reported unsupported there.
* **RISC-V**: Linux `riscv_hwprobe(RISCV_HWPROBE_KEY_IMA_EXT_0)` V bit,
  falling back to `getauxval(AT_HWCAP)` bit 21; FreeBSD `elf_aux_info(AT_HWCAP)`.
* **POWER**: `getauxval(AT_HWCAP)` / `elf_aux_info(AT_HWCAP)`
  `PPC_FEATURE_HAS_VSX`.

`memcat info` lists every backend with **compiled**, **runtime_supported**,
**available**, runtime vector length (SVE/RVV), and a reason when unavailable.
Explicit requests for unavailable backends are rejected before any kernel
runs; e.g. `kernel 'avx512' is not available: not supported by this CPU/OS:
CPUID ... AVX-512F=0 ...`.

## 4. Allocation, initialization and prefaulting

* Buffers are allocated with `posix_memalign` (POSIX) or `_aligned_malloc`
  (Windows), aligned to `max(64, OS-reported cache line)` by default
  (`--align` overrides; power of two ≥ 16).
* Every byte is written with a deterministic non-zero SplitMix64-derived
  pattern before timing, initializing the buffer and prefaulting every page.
  Private buffers are initialized by their owning worker (first-touch NUMA and
  page-table setup); shared source buffers are initialized by the main thread.
* Sweep points, scale runs and compare backends each allocate fresh buffers;
  all allocation/initialization is excluded from that run's timed samples.
* Default placement is one private buffer per worker (read/write:
  `threads × size`; copy: `2 × threads × size`). `--shared-buffer` is
  available for read (one shared source) and copy (shared source + one private
  destination per worker); shared writes are rejected as a data race.
* Total memory footprint is reported (`allocated_bytes_total`), and a warning
  is printed when it exceeds 75% of OS-reported physical memory.

## 5. Clock and worker synchronization

* Clock: `CLOCK_MONOTONIC_RAW` where available (Linux, macOS),
  `CLOCK_MONOTONIC` on FreeBSD, and `QueryPerformanceCounter` (converted to
  nanoseconds without overflow) on Windows. Timestamps are in nanoseconds, but
  the clock's real resolution is platform-dependent (typically 1 ns on
  Linux/macOS, often 100 ns for QueryPerformanceCounter). The timer name and
  its reported resolution (`clock_getres` / `QueryPerformanceFrequency`,
  `timer_resolution_ns` in JSON) are recorded in every report.
* `read`, `write`, `copy`, `latency`, `scale` and `compare` warn on stderr
  when the shortest timed sample is under 1000 timer ticks or 10 µs,
  whichever is longer; such samples are dominated by clock-read and call
  overhead. Sweeps use their own sample-duration floor (`--sample-time`).
* Each timed sample uses an atomic start gate (`ready`/`go`/`done`/`abort`
  counters with `yield`/`pause`/`SwitchToThread`/`sched_yield` spinning). The
  main thread waits for all workers to become ready, then releases the go
  epoch. Each worker records `t_start` immediately after observing the release
  and `t_end` after completing the sample work. Thread creation, QoS and
  affinity setup, buffer initialization and warm-up all occur before the worker
  signals readiness for the first timed sample.
* **Per-thread elapsed** = `t_end - t_start`; per-thread throughput = that
  worker's payload bytes / its own elapsed time.
* **Aggregate wall elapsed** = latest worker `t_end` − earliest worker
  `t_start` (the synchronized makespan, including start skew). Aggregate
  throughput = sum of all workers' payload bytes / wall elapsed. For one
  thread this equals the worker's own throughput exactly.
* Throughput conversion: because 1 byte/ns = 1 GB/s, throughput in GB/s is
  exactly `bytes / elapsed_ns`; GiB/s is `GB/s / 1.073741824`.

## 6. Run modes, warm-up and sampling floors

* **Fixed transfer size** (default): each timed sample performs
  `inner_iterations` kernel passes over each worker's buffer (normally 1;
  sweeps increase it adaptively). `--min-sample-duration` equivalent for
  sweep is `--sample-time`: if set, after the nominal passes the worker keeps
  running additional batches until `elapsed >= min_sample_duration_ns`.
  Actual bytes and elapsed time are counted per worker, so workers may finish
  different numbers of passes; `bytes_per_worker_is_fixed` in JSON is `true`
  only when neither fixed-duration nor a sample-time floor applies.
* **Fixed duration** (`--duration`): workers run batches of kernel passes
  (about 1 MiB of payload per clock check) until their own deadline. Actual
  bytes and elapsed time are recorded; bytes differ slightly across workers.
* **Warm-up**: `--warmup N` performs N untimed warm-up passes/samples
  (`latency`: `N × --passes` traversals in fixed-size mode; fixed-duration:
  N passes). `--warmup-time <sec>` adds a wall-clock floor: the worker keeps
  performing untimed passes until at least that much time has elapsed since
  warm-up began. This reduces CPU frequency ramp-up and cold-start bias.
  Defaults: direct benchmarks 0 s; sweep 0.05 s per point.
* **Latency** fixed-size: each sample performs `--passes` full chain
  traversals; `--sample-time` extends the sample with extra traversals until
  the time floor is met, counting every dependent load.

Why these controls exist: a single 4 KiB pass at 100 GB/s is ~40 ns, shorter
than timer/scheduler noise; tiny latency chains have microsecond-scale
samples. Sweeps therefore combine a **work floor** (`--min-sample-bytes`,
default 8 MiB per worker; or `--min-sample-accesses`, default 262144 dependent
loads) with a **time floor** (`--sample-time`, default 0.5 ms for both
bandwidth and latency sweeps) and a **warm-up floor** (`--warmup-time`, default
50 ms per sweep point).
Sweep defaults are:
`warmup=2`, `repeats=5`, `warmup_time=0.05 s`, `min_sample_duration=0.0005 s`
(0.5 ms, applied to both bandwidth and latency sweeps unless overridden),
`min_sample_bytes=8 MiB`, `min_sample_accesses=262144`.

## 7. Statistics: mean vs median

For every set of timed samples MemCat computes:

* **median** — middle value (mean of two middle values for even counts);
* **mean** — arithmetic average;
* **minimum**, **maximum**;
* **standard deviation** — sample standard deviation with `n − 1`
  denominator (0 for a single sample);
* **count**.

Where statistics appear:

* **Aggregate** (per run): statistics across timed samples of the aggregate
  throughput (`aggregate.gbps` and `aggregate.gibps`, both containing median,
  mean, min, max, stddev, count), plus wall elapsed time statistics.
  Human tables show Median, Mean, Min, Max, StdDev separately.
* **Per-thread** (`per_thread[i]`): over repeated samples for worker `i`:
  * `elapsed_ms`: **median, mean**, min, max, stddev;
  * `gbps` / `gibps`: **median, mean**, min, max, stddev;
  * `bytes_per_sample`: mean payload bytes per sample (constant when no
    sample-time floor/duration).
  Table columns explicitly say "Elapsed med", "Elapsed mean", "GB/s med",
  "GB/s mean", "GiB/s med"; JSON contains all fields; CSV exports summary
  columns `thread_elapsed_ms_median`, `thread_elapsed_ms_mean`,
  `thread_gbps_median`, `thread_gbps_mean`, `thread_gibps_median`,
  `thread_gibps_mean` alongside the raw per-sample `thread_gbps`/`thread_gibps`.
* **Latency**: statistics of per-sample latency (median, mean, min, max,
  stddev) plus each sample's accesses/elapsed_ns/latency_ns.
* **Sweep point**: statistics of per-sample aggregate throughput or latency
  (median, mean, min, max, stddev) plus raw sample values. Tables show Median,
  Mean, Min, Max, StdDev; CSV includes both median and mean columns.
* **Scale**: per-thread summary is explicitly the *median across workers of
  each worker's median throughput* (`per_thread_median_gbps`, min/max across
  workers, plus the corresponding GiB/s fields). Full per-thread mean/median
  statistics and raw samples are embedded in each run in JSON.
* **Compare**: same aggregate/per-thread statistics per backend as a normal
  benchmark run.

All JSON/CSV/human outputs are generated from the same result structures and
tested by `tests/validate_exports.py` for cross-format numerical consistency.

## 8. Units and traffic basis

* **GB/s** = 10^9 bytes/s; **GiB/s** = 2^30 bytes/s;
  `1 GiB/s = 1.073741824 GB/s`, `1 GB/s = 0.931322574615478515625 GiB/s`.
  JSON and CSV always export both; tables use the `--units` primary unit
  (read/write/copy/compare tables additionally show the secondary unit or both
  in aggregate rows).
* **Latency** is always nanoseconds per dependent load.
* **Payload basis**: read = payload bytes read; write = payload bytes written;
  copy = payload bytes copied **once** (not read + write). Physical DRAM/L2
  traffic is not measured: copy moves roughly twice the payload across the
  memory hierarchy, writes may incur write-allocate/read-for-ownership, and
  writebacks, prefetching, compression, ECC and caches all affect physical
  traffic.

## 9. Latency benchmark

* Builds a single-cycle random permutation over `floor(size / stride)` slots
  (default stride = OS-reported cache line size; `--stride` overrides).
  Effective working set = `nodes × stride` (rounded down; reported).
* Permutation: Fisher–Yates shuffle using SplitMix64 from `--seed`
  (deterministic; chain validation checks single-cycle coverage in tests).
  Chain construction writes every node, prefaulting the buffer, and is
  excluded from timing.
* Chase: one serial dependency chain `p = *(volatile uintptr_t *)p`, unrolled
  8× only to amortize loop overhead. No independent chains/MLP.
* Latency = elapsed ns / dependent loads (average along the chain).
* Runs on a dedicated benchmark thread so scheduling controls can be applied
  before warm-up: macOS `--qos` (`pthread_set_qos_class_self_np`), and CPU
  pinning via `--affinity` on Linux (`sched_setaffinity`), FreeBSD
  (`cpuset_setaffinity`) and Windows (`SetThreadAffinityMask`, CPUs 0-63). On
  macOS `--affinity` warns and is ignored (no strict affinity API); it is
  reported as unsupported. Latency is single-threaded; `--threads` must be 1.
* `--warmup-time` and `--sample-time` apply as described in §6; latency sweep
  samples use `--min-sample-accesses` (default 262144) as the work floor.

## 10. Working-set sweep

* Sizes: geometric from `--min` to `--max` (inclusive, default 4 KiB…512 MiB),
  multiplying by `--factor` (default 2.0) with intermediate sizes rounded to a
  power-of-two multiple of at most ~1.6% of the size (capped at 1 MiB);
  `--max` is always included exactly.
* Per point: fresh allocation/initialization/chain, `--warmup` untimed
  samples, `--repeats` timed samples; warm-up continues until `--warmup-time`
  (default 0.05 s) has elapsed as well.
* Bandwidth sweeps: nominal inner passes = `ceil(--min-sample-bytes / size)`
  (minimum 1; 0 means one pass); each timed sample is extended until
  `--sample-time` (default 0.5 ms) elapses. Kernel-call overhead per pass
  remains part of tiny-buffer throughput and `inner_iterations` is reported.
* Latency sweeps: nominal passes = `max(--passes, ceil(--min-sample-accesses /
  nodes))`; each timed sample is extended until `--sample-time` elapses.
* Transition heuristic: between adjacent sizes, compute signed % change of the
  median metric. Bandwidth: mark candidate if drop ≥ `--bw-drop-threshold`
  (default 15%). Latency: mark candidate if increase ≥ `--lat-jump-threshold`
  (default 25%). OS-reported cache capacities inside the interval are printed
  as context only.
* **Not cache-level identification**: transitions may reflect capacity,
  associativity, prefetchers, TLB reach, page size, frequency, QoS migration,
  cluster sharing, contention or noise. Small points near the start of a sweep
  can still be affected by frequency ramp-up even with warm-up time; increase
  `--warmup-time` or run a warm-up benchmark first. On macOS, default QoS may
  migrate workers between P and E cores mid-sweep; use `--qos`.

## 11. Thread scaling and backend comparison

* `scale` runs the same configuration for each strictly increasing,
  de-duplicated thread count with fresh buffers and warm-up. Speedup and
  efficiency are relative to the 1-thread run when present. Each thread count
  is a separate run.
* `compare` runs every compiled + runtime-supported backend under one
  identical configuration (mode, size, threads, warm-up, timing, alignment,
  placement) with fresh buffers. It reports aggregate statistics and raw
  samples, per-thread statistics, speedup vs the scalar median, and checksum
  agreement with scalar. The checksum is each worker's last kernel return
  value in the final sample (one full pass over its buffer), folded in worker
  order with a rotate-and-XOR, so it is independent of how many passes a
  backend ran and never cancels to zero. For `read` it is the XOR-of-words
  sink, which every backend must reproduce exactly; `write` and `copy`
  kernels return 0 (their memory contents are verified in unit tests). Unavailable backends are listed with their reason and
  are never executed. Because the widest ISA is not always fastest (clock
  down-binning, frequency, vector-length startup, etc.), compare is the
  recommended way to pick `--kernel` on a new machine.

## 12. Scheduling and OS behavior

* **macOS**: QoS via `pthread_set_qos_class_self_np` (default = no override).
  QoS biases P/E-core placement but is a hint, not a hard guarantee. Strict
  CPU affinity is **not supported**; `--affinity` warns, is ignored, and
  reports `requested=false/applied=false`.
* **Linux**: `sched_setaffinity`; worker `i` is pinned to `cpus[i % count]`
  (latency uses the first listed CPU); actual CPU is obtained with
  `sched_getcpu`. Non-default `--qos` is rejected with a usage error.
* **FreeBSD**: `cpuset_setaffinity(CPU_LEVEL_WHICH, CPU_WHICH_TID, …)`; actual
  CPU from `sched_getcpu`; `--qos` unsupported beyond default.
* **Windows**: `SetThreadAffinityMask` for CPUs 0–63 with
  `GetCurrentProcessorNumber` reported; processor groups beyond 64 logical
  CPUs are not pinned (requesting CPU id ≥ 64 fails with a clear error);
  `--qos` unsupported beyond default.
* Failure to apply a requested and supported setting aborts the run with an
  error (never silently ignored). Unsupported platform capabilities are
  reported explicitly.

## 13. Reproducibility checklist

1. Use a quiet machine, mains power, no thermal throttling; record `memcat
   info`/JSON environment with every result.
2. On macOS choose QoS explicitly (`--qos user-interactive` biases P-cores;
   `utility`/`background` bias E-cores) and remember there is no pinning.
3. On Linux/FreeBSD/Windows pin workers deliberately for cache/TLB or DRAM
   experiments and check reported actual CPUs.
4. Use `--warmup-time` (and `--warmup`) to move past frequency ramp-up; use
   `--sample-time`/`--min-sample-bytes`/`--min-sample-accesses` so samples are
   long enough to dominate clock/scheduler noise.
5. Run several `--repeats` and inspect median, mean, min, max, stddev and raw
   samples; do not rely on one run.
6. State backend, thread count, mode (fixed size/duration), units (GB/s or
   GiB/s) and payload-vs-DRAM basis when comparing numbers.
7. Do not compare emulated (QEMU) throughput with native hardware; emulation is
   used only for functional correctness under CI/local validation.

## 14. Validation categories

* **Native validation** — compiled and executed on real hardware of that
  architecture/OS (e.g. Apple M5 macOS arm64; native CI runners).
* **Emulated validation** — cross-compiled and executed under QEMU user-mode
  or Rosetta for deterministic correctness only; never treated as hardware
  performance.
* **Compile-only validation** — headers/compile checks (and optionally static
  library build) without execution; catches portability/compiler errors only.
* **Untested** — not compiled or executed in the current environment.

See [compatibility.md](compatibility.md) for the exact status of every
architecture/OS/backend combination in v1.1.0.
