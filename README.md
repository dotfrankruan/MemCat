# MemCat

**MemCat** is a high-performance, cross-platform memory hierarchy benchmarking
tool written in C17 for AArch64 processors. It measures sequential read,
sequential write, memory copy and random-access latency, characterizes the
memory hierarchy with automatic working-set sweeps, and measures multithreaded
bandwidth scaling.

The design goal is **measurement correctness over impressive numbers**. Every
timed region excludes allocation, initialization/prefaulting, thread creation
and warm-up; workers are released from a synchronized start gate; kernel hot
loops are inspected in generated AArch64 assembly (see
[`docs/asm-inspection.md`](docs/asm-inspection.md)).

## Target platforms

* **macOS on Apple Silicon** (developed and inspected on Apple M5), Apple
  Clang. Configurable per-worker QoS classes.
* **Linux on AArch64** (e.g. Raspberry Pi 5 / Cortex-A76), GCC and Clang.
  CPU affinity via `sched_setaffinity`.
* Scalar baseline also builds on non-NEON architectures (used for CI
  portability checks and as a fallback).
* No third-party runtime dependencies: only libc, pthreads and, on Linux, the
  standard kernel interfaces.

## Features

* **Benchmarks**: sequential read, sequential write, memory copy, random
  dependency-chained pointer-chasing latency, multithreaded scaling.
* **Backends**: ARM NEON intrinsics (128-bit, 8x unrolled, independent
  accumulators), a genuine scalar 64-bit baseline, and an optional explicitly
  enabled hand-written AArch64 assembly backend (`-DMEMCAT_ENABLE_ASM=ON`,
  `--kernel asm`).
* **Fixed transfer size** (default) and **fixed duration** (`--duration`)
  modes.
* **Working-set sweep**: 4 KiB through 512 MiB by default (configurable
  `--min`, `--max`, `--factor`), warm-up and repeated samples per point,
  median/min/max/standard deviation, heuristic candidate-transition detection
  that never claims a transition *is* a cache level.
* **Thread scaling**: any comma-separated list such as `1,2,4,6,8,10`.
* **Per-thread and aggregate reporting**, raw samples in JSON.
* **Exports**: human-readable tables, JSON (`memcat.v1`), CSV.
* **Units**: explicit distinction between GB/s (10^9 bytes/s) and GiB/s
  (2^30 bytes/s); latency always in nanoseconds.
* **Environment report**: CPU model, architecture, OS, core counts, page size,
  memory, OS-reported cache sizes/line size (including Apple Silicon
  performance/efficiency clusters), compiler version, build type, timer.
* **Tests**: unit tests for kernels (all sizes/alignments/tails), statistics,
  chain construction, sweep analysis, harness invariants, output escaping,
  end-to-end CLI tests, JSON/CSV cross-validation, and generated-assembly
  inspection.

## Building

Requirements: CMake >= 3.16, a C17 compiler (GCC or Clang; Apple Clang on
macOS), pthreads, and optionally an assembler for the AArch64 backend.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Options:

| Option | Default | Meaning |
| --- | --- | --- |
| `MEMCAT_ENABLE_ASM` | `OFF` | Build the optional AArch64 assembly backend. Requires an AArch64 target. Select it at run time with `--kernel asm`. |
| `MEMCAT_BUILD_TESTS` | `ON` | Build unit and CLI tests (CTest). |
| `MEMCAT_WARNINGS_AS_ERRORS` | `OFF` | Add `-Werror`. CI enables this. |
| `MEMCAT_NATIVE_ARCH` | `OFF` | Add `-mcpu=native` for local tuning builds. |

Example with the assembly backend enabled:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DMEMCAT_ENABLE_ASM=ON
cmake --build build --parallel
sh scripts/inspect_kernels.sh build/memcat
```

## Quick start

```bash
memcat read --size 256M --threads 4
memcat write --size 256M --threads 10
memcat copy --size 256M
memcat latency --size 64M
memcat sweep --min 4K --max 512M
memcat scale --size 256M --threads 1,2,4,6,8,10
```

More examples:

```bash
memcat info
memcat read --size 256M --threads 8 --duration 2 --repeats 3 --kernel asm --json out.json
memcat copy --size 256M --threads 4 --csv copy.csv
memcat latency --size 64M --passes 8 --repeats 5 --stride 128 --seed 0x1234
memcat sweep --mode latency --min 4K --max 256M --factor 1.5 --stride 64 --repeats 5
memcat scale --mode copy --size 128M --threads 1,2,4,6,8,10 --qos user-interactive
memcat sweep --min 4K --max 512M --mode read --units gib --json sweep.json --csv sweep.csv
memcat read --size 64M --threads 4 --json -          # JSON only on stdout, no table
```

By default, `--size` is the working-set size **per thread** for
`read`/`write`/`copy`/`scale` (so `--size 256M --threads 4` allocates 1 GiB for
read/write, 2 GiB for copy). For `latency` and latency sweeps, the working set
is a single chain (the chain buffer uses the effective chain size). Total
allocated bytes are printed in the configuration section of throughput
benchmarks and included in bench/scale JSON exports.

Run `memcat --help` or `memcat <command> --help` for the complete option
reference.

## Commands and options

| Command | Purpose |
| --- | --- |
| `read` | Sequential read bandwidth (all bytes loaded and folded into a sink). |
| `write` | Sequential write bandwidth (non-trivial runtime 128-bit pattern; not memset/bzero/DC ZVA). |
| `copy` | Memory copy bandwidth (separate source and destination per worker unless `--shared-buffer`). |
| `latency` | Random-access latency via one dependency-chained pointer-chase cycle. |
| `sweep` | Working-set size sweep, `--mode read|write|copy|latency` (default `read`). |
| `scale` | Same throughput benchmark across a list of thread counts, `--mode read|write|copy`. |
| `info` | Print detected environment/build information (no benchmark). |

Frequently used options (see `--help` for everything and defaults):

* `--size <size>`: working set. Suffixes `B`, `K`/`KiB`, `M`/`MiB`, `G`/`GiB`,
  `T`/`TiB` are binary (1024^n); `KB`, `MB`, `GB`, `TB` are decimal (1000^n).
  Fractional values such as `1.5M` are accepted when they resolve to whole
  bytes. `256M` therefore means 256 MiB = 268435456 bytes.
* `--threads <n|list>`: single worker count for `read`/`write`/`copy`/`sweep`,
  comma list for `scale` (sorted and de-duplicated; default `1,2,4`).
* `--duration <seconds>`: fixed-duration mode. Each timed sample runs until
  its own deadline; bytes are counted from completed kernel passes.
* `--repeats <n>`, `--warmup <n>`: timed samples and untimed warm-up
  (defaults: `read`/`write`/`copy`/`latency`/`scale` 1 warm-up and 1 sample;
  `sweep` 2 warm-up and 5 timed samples per point).
* `--kernel auto|neon|scalar|asm`: default `auto` (NEON on AArch64, scalar
  elsewhere). `asm` requires the build option.
* `--align <size>`: buffer alignment (power of two; default
  `max(64, OS-reported cache line size)`).
* `--units gb|gib`: primary bandwidth column unit in tables. JSON and CSV
  always contain both GB/s and GiB/s values.
* `--qos default|user-interactive|user-initiated|utility|background`: macOS
  per-worker QoS. Only `default` is valid on Linux.
* `--affinity <list>`: Linux CPU pinning, e.g. `--affinity 0-3,6`. Worker `i`
  is pinned to `cpus[i % count]`. On macOS this prints a warning and is
  ignored (see [Platform behavior](#threads-qos-and-cpu-affinity)).
* `--shared-buffer`: share the source buffer across workers (read, and copy
  with private destinations). Shared writes are rejected. Default is a
  separate buffer per worker.
* `--json <path|->`, `--csv <path|->`: write exports. A file path keeps the
  human table on stdout; `-` suppresses the table and writes only the export
  to stdout.
* Latency options: `--stride <size>` (default OS-reported cache line),
  `--passes <n>` (default 4), `--seed <n>` decimal or `0x` hex (default
  `0x9e3779b97f4a7c15`).
* Sweep options: `--min`, `--max`, `--factor`, `--mode`,
  `--bw-drop-threshold <pct>` (default 15), `--lat-jump-threshold <pct>`
  (default 25), plus latency options when `--mode latency`.

## Output

### Human-readable tables

Each run prints:

1. **Configuration** (mode, kernel, threads, working set, bytes transferred,
   placement, alignment, warm-up, QoS/affinity, units).
2. **Environment** (CPU, architecture, cores/clusters, OS, page size, memory,
   OS-reported cache summary, compiler, build type, timer).
3. **Results**:
   * `read`/`write`/`copy`: aggregate median/min/max/stddev in both GB/s and
     GiB/s, per-thread medians, per-sample aggregates.
   * `latency`: latency median/min/max/stddev in ns, per-sample results.
   * `sweep`: one row per size with median/min/max/stddev, change relative to
     the previous size, heuristic flag, and a list of potential transitions.
   * `scale`: per-thread median, aggregate median with min/max/stddev, speedup
     and efficiency relative to the 1-thread run when present.
4. **Notes**: unit definitions, effective-bandwidth vs physical-DRAM caveats,
   and sweep-transition caveats.

### JSON (`memcat.v1`)

Every JSON document has `schema`, `tool`, `command`, `generated_at_utc`,
`environment`, `config`, and `results`. Guarantees:

* Throughput statistics are always emitted twice: `*_gbps` (10^9 bytes/s) and
  `*_gibps` (2^30 bytes/s), with explicit unit strings.
* Raw samples (per repeat, and per worker for throughput modes) are included
  alongside summary statistics, so medians/min/max/stddev are recomputable.
* Latency samples include `accesses`, `elapsed_ns` and `latency_ns`.
* Sweep points include raw values, summary stats, `change_pct_from_previous`
  (`null` for the first point), `potential_boundary`, and
  `near_reported_cache` (context only).
* `results.bytes_basis` states that bandwidth is payload-based effective
  application bandwidth, not physical DRAM traffic.

### CSV

CSV exports repeat compact environment metadata columns (`tool_version`,
`command`, `arch`, `os`, `cpu_model`, `compiler`) on every row, quote fields
per RFC 4180 when needed, and use explicit column names such as
`aggregate_gbps`, `aggregate_gibps`, `median_gbps`, `median_gibps`,
`median_latency_ns`, `potential_boundary`.

* `read`/`write`/`copy`: one row per (sample, thread), with both aggregate and
  per-thread values.
* `latency`: one row per sample.
* `sweep`: one row per working-set size (both unit columns present; irrelevant
  metric columns are empty).
* `scale`: one row per (thread-count run, sample) with aggregate stats,
  per-thread summary and speedup/efficiency (empty when no 1-thread baseline).

### GB/s versus GiB/s

* **GB/s** (decimal) = 10^9 bytes/s. Because 1 byte/ns = 10^9 bytes/s, a byte
  count divided by an elapsed time in nanoseconds is numerically GB/s.
* **GiB/s** (binary) = 2^30 bytes/s = 1073741824 bytes/s.
* `1 GiB/s = 1.073741824 GB/s`; `1 GB/s = 0.931322574615478515625 GiB/s`.

The table's primary unit is selected with `--units`; tables that show a single
throughput column label it explicitly, and the `read`/`write`/`copy` aggregate
and per-thread tables show both units side by side. Latency is always in ns.

## Measurement methodology

### Memory kernels

| Backend | Read | Write | Copy |
| --- | --- | --- | --- |
| `neon` | 8 independent 128-bit XOR accumulators; 8 x 16-byte loads per 128 B iteration | 8 x 16-byte stores per 128 B iteration of a runtime 128-bit `{seed, ~seed}` pattern | 8 x 16-byte loads then 8 x 16-byte stores per 128 B iteration |
| `scalar` | 8 independent 64-bit XOR accumulators; 8 x 64-bit loads per 64 B iteration | 8 x 64-bit stores per 64 B iteration | 8 x 64-bit loads then 8 x 64-bit stores per 64 B iteration |
| `asm` | hand-written AArch64 NEON: 4 `ldp q` + 8 `eor.16b` per 128 B | 4 `stp q` pairs per 128 B | 4 `ldp q` + 4 `stp q` per 128 B |

Details:

* Buffers may be unaligned/odd-sized; kernels handle 16-byte and 64-bit tails
  and trailing bytes safely (checked by unit tests over many sizes and
  offsets).
* **Read sink**: all backends return the XOR of every little-endian 64-bit
  word plus trailing bytes, so loads cannot be removed and all three backends
  produce identical checksums. The benchmark XORs returns into a result
  checksum.
* **Write pattern**: repeating 16-byte block `{seed, ~seed}` in little-endian
  memory. Because the pattern is runtime data and non-trivial, the compiler
  cannot replace it with `memset`/`bzero`/DC ZVA. The default seed is
  `0x0123456789abcdef`; private workers mix in their index.
* **No dead-code elimination**: read checksums consume loaded data; write and
  copy use runtime pointers/data and a **single compiler barrier after the
  loop** (`memcat_keep`: empty `asm volatile` with memory clobber). There is no
  fence, barrier or call inside any hot loop.
* **Scalar baseline**: compiled with auto-vectorization disabled per
  translation unit (`-fno-vectorize -fno-slp-vectorize` on Clang;
  `-fno-tree-vectorize -fno-tree-slp-vectorize
  -fno-tree-loop-distribute-patterns` on GCC). Clang's AArch64 backend still
  widened the pure 64-bit copy loop to 128-bit `ldp q`/`stp q` pairs; a
  zero-instruction opaque inline-asm constraint on the loaded words prevents
  that without adding instructions (documented in
  [`docs/asm-inspection.md`](docs/asm-inspection.md), which also contains
  actual inspected assembly excerpts and an automated checker,
  `scripts/inspect_kernels.sh`).
* **Optional assembly backend**: lives in its own translation unit
  (`src/kernels_asm.S`), uses only caller-saved registers (`v0-v7`,
  `v16-v23`), and is built only with `-DMEMCAT_ENABLE_ASM=ON` on AArch64.

### Allocation, initialization and prefaulting

* Buffers are allocated with `posix_memalign` at the requested alignment
  (default: max(64, cache line size); e.g. 128 bytes on Apple M5, 64 bytes on
  many Linux AArch64 systems).
* Every byte of every buffer is written with a deterministic non-zero
  SplitMix64-derived pattern before timing. This both initializes data and
  prefaults all pages. For private buffers the owning worker performs this
  initialization (Linux first-touch NUMA behavior and page-table setup happen
  in the right thread). For shared source buffers it happens in the main
  thread before workers start.
* Allocation, initialization, thread creation, QoS/affinity setup and warm-up
  all occur **before** a worker signals readiness for the first timed sample;
  none of it is inside a timed region.

### Synchronized start and timing

* The clock is `clock_gettime(CLOCK_MONOTONIC_RAW)` when available, otherwise
  `CLOCK_MONOTONIC`; values are monotonically non-decreasing nanoseconds.
* Workers synchronize with an atomic start gate (epoch-based `ready` / `go` /
  `done` counters with `yield`/`sched_yield` spinning). The main thread waits
  until all workers are ready and spinning, then releases the gate. Each
  worker records its own `t_start` immediately after observing the release and
  `t_end` after finishing; the main thread joins per-worker slots.
* **Per-thread elapsed** = `t_end - t_start`; **per-thread throughput** =
  payload bytes / per-thread elapsed.
* **Aggregate wall time** = latest worker `t_end` minus earliest worker
  `t_start` (the synchronized makespan). **Aggregate throughput** = total
  payload bytes of all workers / wall time. For one thread this equals the
  single worker's throughput exactly.
* Thread start skew, scheduler delays after the gate, and final-pass overshoot
  in duration mode are therefore inside the aggregate measurement, while
  thread creation and warm-up are not.
* `--duration` mode batches kernel passes (`~1 MiB` of work per clock check for
  throughput, `>= 65536` accesses per check for latency) so clock-call
  overhead does not distort tiny-buffer measurements; every completed pass is
  counted and the real elapsed time is used.
* In fixed-duration mode each worker stops after its own `duration` deadline;
  per-worker byte counts can differ slightly and are reported individually.

### Warm-up and repeated samples

* `read`/`write`/`copy`/`scale` fixed-size: each timed sample is one pass over
  the worker's buffer; warm-up = `--warmup` untimed passes.
* Fixed-duration: warm-up = `--warmup` untimed passes; each timed sample is a
  full duration window.
* `latency` fixed-size: each timed sample is `--passes` full traversals of the
  chain; warm-up = `--warmup * --passes` untimed traversals.
* `sweep`: each point is run with `--warmup` untimed samples and `--repeats`
  timed samples; see [Working-set sweep](#working-set-sweep).

### Statistics

For each set of timed samples (aggregate throughput per sample for
throughput modes, per-thread throughput per thread, or latency per sample for
latency mode), MemCat reports:

* **median** (middle value, or mean of the two middle values for even counts),
* **minimum**, **maximum**,
* **standard deviation** using the sample convention (n - 1 denominator; 0 for
  a single sample),
* mean and sample count (in JSON).

Raw values are retained so every statistic can be recomputed. The aggregate
statistics are computed across timed samples of the aggregate metric, not by
averaging per-thread statistics.

### Effective application bandwidth vs physical DRAM traffic

All throughput numbers are **effective application bandwidth on payload
bytes**:

* **read**: payload bytes read by the kernel.
* **write**: payload bytes written by the kernel.
* **copy**: payload bytes copied, counted **once** (not read + written).
  Physical DRAM/L2 traffic for a copy includes both the read and the write
  (roughly 2x payload, plus possible write-allocate/read-for-ownership when
  full-line writes are not detected, and any writeback traffic).

Physical DRAM traffic can differ from payload bytes in both directions
because of caches, write-back/write-allocate policies, prefetching, hardware
compression (for example on Apple Silicon), ECC, page-table walks and
translation caches. MemCat does **not** read performance counters; it reports
application-visible payload throughput and never labels it as DRAM or memory-bus
bandwidth.

### Latency methodology

* A single-cycle random permutation is built over `floor(size / stride)` nodes,
  where each node is one `stride`-byte slot (default: OS-reported cache line
  size; e.g. 128 B on Apple M5) holding an 8-byte pointer to the next node.
  Effective working set = `nodes * stride` (reported alongside the requested
  size).
* The permutation is produced by a Fisher-Yates shuffle driven by SplitMix64
  from `--seed` (deterministic, and validated in tests to be a single cycle
  covering every node exactly once). Chain construction writes every node, so
  it also prefaults the buffer.
* The measurement is one serial chain: `p = *(volatile uintptr_t *)p`. It is
  unrolled 8x only to amortize loop overhead; the loads remain strictly
  address-dependent (no independent chains, no memory-level parallelism).
* Every byte of every node slot is touched once per pass (one dependent load
  per node), so the latency reported is `elapsed_ns / dependent_loads`.
* Latency is single-threaded by definition. `--threads` must be 1 for
  `latency` and latency sweeps. `--kernel` does not apply (it is scalar
  dependent loads).
* Caveats: hardware prefetchers may learn something from any access stream;
  TLB misses and page walks are part of what is measured at large working
  sets; the metric is average latency along the chain, not a latency
  distribution or a tail metric.

## Memory hierarchy characterization

### Working-set sweep

`memcat sweep --min 4K --max 512M` runs the chosen mode (`read` by default;
`--mode write|copy|latency`) at geometrically increasing working-set sizes:

* **Size generation**: starts at `--min`, multiplies by `--factor` (default
  2.0), rounds intermediate sizes to a power-of-two multiple of at most ~1.6%
  of the size (rounded down, capped at 1 MiB) so factors behave predictably,
  and always ends exactly at `--max`. `--min` and `--max` are inclusive.
  Factors below the rounding granularity still advance strictly (no infinite
  loop or duplicates).
* **Adaptive sample work** (the sweep uses fixed-work samples rather than
  `--duration`):
  * bandwidth sweeps: each worker repeats the kernel in a timed sample until
    at least 8 MiB of payload has been transferred (e.g. 128 inner passes at
    64 KiB, 1 pass at >= 8 MiB). This keeps sub-microsecond passes from being
    dominated by clock-call overhead. Kernel-call overhead per pass remains
    part of tiny-buffer throughput and is reported (`Iter` column / JSON
    `inner_iterations`).
  * latency sweeps: each timed sample performs at least 262144 dependent loads
    by raising the effective passes per sample when the chain is small. The
    configured `--passes` is a lower bound.
* **Warm-up and repeats**: `--warmup` untimed samples (default 2) and
  `--repeats` timed samples (default 5) per point. Buffer allocation,
  initialization, chain construction and warm-up are excluded per point.
* **Reported statistics**: per point, the median with minimum, maximum,
  standard deviation (and mean/count/raw values in JSON) of the aggregate
  throughput (GB/s and GiB/s) or latency (ns).
* **Candidate transition detection** (heuristic): moving from size `S[i-1]`
  to `S[i]`, MemCat computes the signed percentage change of the median
  metric. A bandwidth drop of at least `--bw-drop-threshold` percent (default
  15) or a latency increase of at least `--lat-jump-threshold` percent
  (default 25) marks a **candidate** transition (`*` in tables). For context,
  OS-reported cache capacities that lie between the two sizes are printed;
  they are never used to decide the flag.
* **What it does not claim**: a candidate transition is *not* asserted to be
  a specific cache level or even a cache boundary. Throughput drops and
  latency jumps can come from cache capacity, associativity/conflict misses,
  prefetchers, TLB reach, page size, frequency/thermal behaviour, shared
  cluster topology, thread contention, OS scheduling or noise. Not every
  reported cache size produces a transition, and not every transition
  corresponds to a reported cache. Inspect raw samples and OS cache topology
  before drawing conclusions. Sweep results depend on stride, alignment,
  inner iterations and thread count.
* **macOS scheduling note**: with the default QoS class, macOS may migrate the
  benchmark worker between efficiency and performance cores partway through a
  sweep. That can create apparent steps in throughput that have nothing to do
  with cache capacity (and small points near the start can run before CPU
  frequency has fully ramped). Choose a QoS class explicitly (for example
  `--qos user-interactive` to bias toward performance cores) and increase
  `--warmup` for steadier comparisons. On Linux, use `--affinity` to keep a
  single-threaded sweep on one CPU.

### OS-reported cache information

MemCat reads cache data from the OS; it does not infer it from timings:

* **macOS**: `hw.l1icachesize`, `hw.l1dcachesize`, `hw.l2cachesize`,
  `hw.l3cachesize`, `hw.cachelinesize`, plus `hw.perflevel0.*` and
  `hw.perflevel1.*` (physical core counts, names, L1I/L1D/L2). On Apple
  Silicon (e.g. M5) the generic `hw.l2cachesize` reflects one cluster while
  performance and efficiency clusters have different shared L2 sizes; MemCat
  reports both clusters separately and labels everything OS-reported.
* **Linux**: `/sys/devices/system/cpu/cpu0/cache/index*/{level,type,size,coherency_line_size}`.
  Missing entries are reported as `n/a`; values may be per-core or shared
  depending on the platform.
* The cache line size sets the default alignment and pointer-chase stride.
  On Apple Silicon the inspected cache line is 128 bytes; Linux AArch64
  systems commonly report 64 bytes.

## Threads, QoS and CPU affinity

* **Separate buffers by default**: each worker owns its source (and
  destination for copy) buffer, so aggregate throughput is not limited by
  false sharing or deliberate contention. Memory footprint = `threads * size`
  for read/write and `2 * threads * size` for copy.
* **Shared source buffer** (`--shared-buffer`):
  * `read`: all workers read the same source buffer (shared read-only lines).
  * `copy`: all workers read the same source and write to **private**
    destinations (to avoid racing writes); allocated memory is
    `size + threads * size`.
  * `write`: rejected; concurrent writes to one buffer would be a data race.
* **Linux CPU affinity**: `--affinity 0-3,6` parses CPU ids/ranges (ids/ranges
  are de-duplicated, order preserved). Each worker calls
  `sched_setaffinity` on itself; worker `i` uses `cpus[i % count]`. The actual
  CPU (`sched_getcpu`) is reported per thread (table `CPU` column, JSON
  `cpu`, CSV `cpu`). A failure to pin aborts the run with an error. CPU ids
  must be allowed by the process affinity mask/cpuset. If there are fewer
  listed CPUs than workers, CPUs are shared round-robin.
* **macOS QoS**: `--qos user-interactive|user-initiated|utility|background`
  calls `pthread_set_qos_class_self_np` in each worker before readiness; the
  default class is not overridden. QoS is a scheduling hint that biases
  P-core/E-core placement and priority; it is **not** a reservation or hard
  guarantee, and thread migration remains possible.
* **macOS has no strict CPU affinity**: MemCat does not claim otherwise.
  `--affinity` on macOS produces a warning, is ignored, and the report states
  that workers are not pinned and that strict CPU affinity is unsupported
  (`affinity.requested=false`, `affinity.applied=false` in JSON). Use `--qos`
  to influence P/E-core scheduling.
* **QoS on Linux**: only `--qos default` is accepted; other classes fail with
  a usage error instead of being silently ignored.

## Reproducibility and limitations

### Reproducibility checklist

1. Build in Release (`-O3`) with the same compiler and backend; record
   `memcat info` / JSON `environment` alongside results.
2. Use a quiet machine: close other CPU/memory-heavy processes, keep the
   machine on power (no low-power/battery throttling), and avoid thermal
   saturation during long sweeps.
3. On macOS, choose QoS deliberately. Default QoS may place workers on
   efficiency cores or migrate them; `--qos user-interactive` biases toward
   performance cores (subject to availability). There is no core pinning.
4. On Linux, pin workers with `--affinity` to CPUs in the same cluster when
   measuring per-core caches, or across clusters when measuring DRAM; check
   the reported actual CPUs.
5. Run repeated samples (`--repeats`) and inspect min/median/max/stddev and
   raw JSON samples; do not rely on a single run.
6. For working sets smaller than a few MiB, remember that warm-up is short and
   the buffer remains cache-resident; use the sweep command for hierarchy
   characterization and increase `--warmup` if frequency ramp matters.
7. State whether numbers are GB/s or GiB/s (MemCat JSON/CSV always give both).
8. State the kernel backend and thread count; results are not comparable
   across backends without noting this.

### Limitations

* **No hardware performance counters**: MemCat cannot measure DRAM bytes,
  cache miss counts, bandwidth saturation at the memory controller, or
  memory-bus utilization. Effective application bandwidth is what is measured.
* **Single dependency chain latency**: no memory-level parallelism, no tail
  latency, no latency-under-load measurement.
* **Non-temporal / cache-control instructions** (e.g. DC ZVA, cache hints) are
  not used in kernels, so writes may incur write-allocate/RFO traffic that a
  specialized streaming store would avoid. Results describe ordinary cached
  load/store behavior.
* **Fixed-size mode with tiny buffers** (tens of KiB or less) is dominated by
  function-call, timer resolution and scheduling noise; use sweeps or larger
  sizes. Latency for very small chains uses adaptive passes in sweeps, but
  direct `latency --size 4K` samples can still be very short.
* **Warm-up is pass-based, not time-based**: a single warm-up pass over a
  64 KiB buffer is very short. Increase `--warmup` when CPU frequency ramp-up
  or page-table warming matters. In a sweep, the first few (small) points can
  still be affected by frequency ramp-up or QoS migration before later points;
  a warm-up run or a larger `--warmup` helps.
* **Thread start skew**: the gate synchronizes workers, but OS wake-up still
  introduces skew. Aggregate time spans earliest worker start to latest
  worker finish, which includes skew; run-to-run variance grows for tiny
  samples with many oversubscribed threads.
* **Oversubscription**: warning is printed when `--threads` exceeds online
  logical CPUs; results then include context-switching and time-slicing.
* **Transparent huge pages / page size**: MemCat uses ordinary aligned
  allocations and does not request explicit huge pages. macOS uses 16 KiB
  pages and Linux commonly 4 KiB; TLB behavior differs and is not controlled.
* **NUMA**: no NUMA binding/allocation policy is implemented (Linux affinity
  only pins CPUs). On single-socket AArch64 systems (Apple Silicon, Raspberry
  Pi 5) this is not a concern, but it would matter on multi-socket systems.
* **Apple Silicon specifics**: P/E-core scheduling, shared cluster L2 caches
  and memory compression are outside MemCat's control; default QoS results may
  mix core types. OS-reported L2 values are shared-cluster sizes.
* **Sweep transition heuristics**: thresholds are adjustable and deliberately
  conservative, but transitions remain candidates, not identifications.
* **Latency sweep cost**: latency sweeps at large sizes with 5 repeats and
  warm-up perform many dependent loads and can take seconds to tens of seconds
  at the largest points; reduce `--repeats`/`--max` for quick checks.
* **Allocation failures and memory pressure**: multi-thread copy multiplies
  memory by `2 * threads`; error messages include requested totals and suggest
  smaller sizes, fewer threads, or `--shared-buffer` for read/copy. A warning
  is printed when the total allocation exceeds 75% of OS-reported physical
  memory, because swapping/compression then makes measurements noisy or slow.
* **Endianness/ISA**: targets little-endian AArch64 (Apple Silicon macOS,
  Linux AArch64). The scalar fallback builds elsewhere, but NEON/asm code and
  cache discovery are AArch64-focused.
* **`info` and cache data** come from OS interfaces; containers or restricted
  environments may hide sysfs/procfs entries (`n/a` is shown).

## Assembly verification

Generated AArch64 assembly was inspected for all three backends in a Release
build on Apple M5 with Apple Clang 21.0.0. `scripts/inspect_kernels.sh`
automates the verification and CTest runs it on AArch64 builds. It checks:

* NEON and assembly hot loops use 128-bit `ldp/ldr q` and `stp/str q` and
  8x vector XOR accumulation for reads.
* The scalar baseline contains **no** vector registers/instructions (64-bit
  `ldp/ldr/stp/str x` and scalar `eor` only), with no calls.
* No `bl` calls exist inside any kernel.

Excerpts, observed counts and the scalar-copy widening finding are documented
in [`docs/asm-inspection.md`](docs/asm-inspection.md).

## Testing and CI

Local tests:

```bash
ctest --test-dir build --output-on-failure
```

Test suite:

| Test | Coverage |
| --- | --- |
| `test_util` | size/double/list parsers, suffix rules, formatting, enum parsing, GB/s<->GiB/s conversions, statistics (median/min/max/mean/sample stddev) |
| `test_kernels` | all compiled-in backends on 32 sizes x 10 unaligned offsets: read sink, write pattern + canaries, copy + canaries, NEON/asm agreement, kernel selection errors |
| `test_platform` | environment collection, monotonic clock, QoS behavior per platform, Linux affinity pinning and restore, unsupported-platform errors |
| `test_bench` | harness invariants for read/write/copy, separate/shared buffers, fixed-size/fixed-duration, inner iterations, validation errors, QoS runs (macOS), affinity runs (Linux) |
| `test_latency` | chain build/validation, deterministic permutation offsets, chase semantics, non-multiple sizes, fixed-size/fixed-duration runs, validation |
| `test_sweep` | size generation (factor 2, 1.5, rounding, non-power ranges, invalid inputs), transition analysis (synthetic bandwidth/latency with cache context), bandwidth and latency sweeps |
| `test_scale` | scaling runs, copy accounting, duration mode, no-baseline behavior, validation |
| `test_output` | table contents, JSON/CSV structure, escaping/quoting, row counts |
| `cli_tests` | end-to-end CLI: help/version, error exit codes, all commands, exports, stdout modes, platform-specific QoS/affinity, optional asm build, plus `tests/validate_exports.py` deep cross-validation of JSON/CSV numbers |
| `inspect_kernels` | generated-assembly checks on AArch64 builds (`scripts/inspect_kernels.sh`) |

GitHub Actions (`.github/workflows/ci.yml`) runs on every push and pull
request:

* Linux arm64 (`ubuntu-24.04-arm`) with GCC and Clang, assembly backend ON,
  and GCC with it OFF.
* Linux x86-64 scalar fallback with GCC and Clang (portability and scalar
  baseline checks).
* Linux arm64 Clang ASan + UBSan build with all tests.

The workflow also defines the macOS arm64 job (`macos-15`, Apple Clang,
assembly backend ON and OFF, CLI smoke test and generated-assembly
inspection). It runs on `workflow_dispatch` (`gh workflow run CI --ref main`)
because GitHub-hosted macOS runners can be capacity-constrained; on ordinary
push/PR runs it is skipped so runner queueing does not block CI. The same
macOS build and all tests were verified locally on Apple M5 (see
[`docs/asm-inspection.md`](docs/asm-inspection.md)).

## Project structure

```text
CMakeLists.txt              CMake build, warnings, optional asm, tests
include/memcat/             Public headers (feature macros, kernels, bench,
                            latency, sweep, scale, platform, output, cli)
src/
  kernels.c                 Backend dispatcher
  kernels_neon.c            NEON intrinsics kernels (128-bit, 8x unrolled)
  kernels_scalar.c          Scalar 64-bit baseline (auto-vectorization off)
  kernels_asm.S             Optional hand-written AArch64 NEON assembly
  memory.c                  Aligned allocation, deterministic init/prefault
  platform.c                CPU/OS/cache discovery, clock, QoS, affinity
  bench.c                   Throughput benchmark harness (gates, buffers)
  latency.c                 Pointer-chase chain, chase loop, latency harness
  sweep.c                   Size generation, sweep engine, transition analysis
  scale.c                   Thread-count scaling runs
  stats.c                   Statistics (median/min/max/mean/stddev)
  util.c                    Parsers, formatting, enums
  output.c                  Tables, JSON (memcat.v1), CSV
  cli.c, main.c             CLI parsing, validation, dispatch
tests/                      Unit tests, CLI test script, export validator
scripts/inspect_kernels.sh  Generated-assembly verification
docs/asm-inspection.md      Observed assembly inspection and findings
.github/workflows/ci.yml    CI matrix
```

## License

MIT License. See [`LICENSE`](LICENSE).
