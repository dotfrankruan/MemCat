# Generated-code inspection (v1.1.0)

MemCat's correctness claim includes the generated machine code: every SIMD
hot loop must contain the instructions we think it contains, and the portable
scalar baseline must remain scalar. This page records the actual inspection of
the v1.1.0 builds and explains how to reproduce it.

## Builds inspected

| Target | Compiler / toolchain | Build | Execution status | Disassembler |
| --- | --- | --- | --- | --- |
| macOS arm64, Apple M5 (macOS 27.3.1, Darwin 27.3.0) | Apple clang 21.0.0 (clang-2100.5.3.3) | Release, `-DMEMCAT_ENABLE_ASM=ON` | Native | `xcrun llvm-objdump` |
| macOS x86-64 cross-slice on M5 | Apple clang 21 (`-DCMAKE_OSX_ARCHITECTURES=x86_64`) | Release, asm OFF | Rosetta 2 (SSE2 executed; AVX2/AVX-512 runtime-rejected) | `xcrun llvm-objdump` |
| Linux aarch64 (Ubuntu 24.04, QEMU user-mode) | GCC 13.3 cross (`aarch64-linux-gnu-gcc`), asm ON, SVE/SVE2 | Release | Emulated (`qemu-aarch64-static -cpu max`, multiple VLENs) | `aarch64-linux-gnu-objdump` |
| Linux x86-64 (Ubuntu 24.04, QEMU user-mode) | GCC 13.3 cross (`x86_64-linux-gnu-gcc`), SSE2/AVX2/AVX-512 compiled | Release | Emulated (SSE2/AVX2 executed; AVX-512 runtime-rejected by QEMU) | `x86_64-linux-gnu-objdump` |
| Linux riscv64 (Ubuntu 24.04, QEMU user-mode) | GCC 13.3 cross (`riscv64-linux-gnu-gcc -march=rv64gcv`) | Release | Emulated (VLEN 128/256/512/1024) | `riscv64-linux-gnu-objdump` |
| Linux ppc64le (Ubuntu 24.04, QEMU user-mode) | GCC 13.3 cross (`powerpc64le-linux-gnu-gcc -mcpu=power8 -mvsx -maltivec`) | Release | Emulated (`qemu-ppc64le-static -cpu power9`) | `powerpc64le-linux-gnu-objdump` |

Run the checks locally (the script requires `python3`; MemCat itself has no
Python dependency):

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DMEMCAT_ENABLE_ASM=ON
cmake --build build
sh scripts/inspect_kernels.sh build/memcat          # summary + assertions
sh scripts/inspect_kernels.sh build/memcat --dump   # also print each function
```

When `file` is unavailable (e.g. minimal containers) the script infers the
architecture from the disassembly and tries the common cross objdump tools.
`OBJDUMP` may be set to override tool selection.

## What the script checks

The script extracts every `memcat_{read,write,copy}_<backend>` function from
the linked executable and checks:

| Backend | Architecture | Requirements |
| --- | --- | --- |
| `scalar` | all | At least 8 scalar loads/XORs (read), stores (write), loads+stores (copy); **zero** vector registers/instructions anywhere in each function; no memory-library calls. |
| `neon`, `asm` | AArch64 | At least 8 `q` load registers (read), `q` store registers (write), or both (copy); at least 8 `eor.16b` for read; **no** `eor3`/`bcax`/`xar` (optional SHA3/SVE2 ternary instructions). No calls. |
| `sve`, `sve2` | AArch64 | SVE `z`-register loads/stores (`ldr z`/`ld1*`) and XORs (`eor z.*`); SVE2 read must contain at least one `bcax`/`eor3`; **SVE1 must contain none**. No calls. |
| `sse2` | x86-64 | `xmm` only (no `ymm`/`zmm`, **no VEX/EVEX instructions**), at least 8 vector memory operations (16 for copy), at least 8 `pxor`/`xorps`/`xorpd` for read. No calls. |
| `avx2` | x86-64 | `ymm` (no `zmm`), at least 8 vector memory operations (16 for copy), at least 8 `vpxor`/`vxorps`/`vxorpd` for read. No calls. |
| `avx512` | x86-64 | `zmm`, at least 8 vector memory operations (16 for copy), at least 8 `vpxor*`/`vxorps`/`vxorpd` for read. No calls. |
| `rvv` | RISC-V | `vsetvli`, at least 8 `vle*.v` (read/copy), 8 `vse*.v` (write/copy), 8 `vxor.vv` (read). No calls. |
| `vsx` | POWER | `lxvd2x`/`lxv` loads, `stxvd2x`/`stxv` stores, `xxlxor` (read). No calls. |

Counts include the vector tail loop and trailing-word handling (hence 9 or more
where the hot loop itself uses exactly 8 vector registers), so thresholds are
`>= 8` rather than equality. Memory-operand forms such as `vpxor (%rdi), %ymm4,
%ymm4` are counted as both vector memory operations and XORs on x86-64.

### Observed summary

macOS arm64, Apple clang 21 (native build):

```text
ok   neon    read  vector loads=9 stores=0 xor=17 sha3-ternary=0 calls=0
ok   neon    write vector loads=0 stores=9 xor=0 sha3-ternary=0 calls=0
ok   neon    copy  vector loads=9 stores=9 xor=0 sha3-ternary=0 calls=0
ok   asm     read  vector loads=9 stores=0 xor=17 sha3-ternary=0 calls=0
ok   asm     write vector loads=0 stores=9 xor=0 sha3-ternary=0 calls=0
ok   asm     copy  vector loads=9 stores=9 xor=0 sha3-ternary=0 calls=0
ok   sve     read  SVE loads=14 stores=1 xor=23 bcax/eor3=0 calls=0
ok   sve     write SVE loads=0 stores=11 xor=12 bcax/eor3=0 calls=0
ok   sve     copy  SVE loads=12 stores=12 xor=0 bcax/eor3=0 calls=0
ok   sve2    read  SVE loads=14 stores=1 xor=19 bcax/eor3=8 calls=0
ok   sve2    write SVE loads=0 stores=11 xor=12 bcax/eor3=0 calls=0
ok   sve2    copy  SVE loads=12 stores=12 xor=0 bcax/eor3=0 calls=0
ok   scalar  read  scalar loads=9 stores=0 xor=17 vector-insns=0 calls=0
ok   scalar  write scalar loads=0 stores=11 xor=0 vector-insns=0 calls=0
ok   scalar  copy  scalar loads=9 stores=9 xor=0 vector-insns=0 calls=0
inspect_kernels: all compiled-in backends verified (arch=aarch64, tool=xcrun llvm-objdump)
```

Other inspected builds (all pass, tool shown in final line):

| Build | Backends verified | Representative counts |
| --- | --- | --- |
| macOS x86-64 Rosetta, Apple clang 21 | scalar, sse2, avx2, avx512 | sse2 read `xmm=74 vector-mem=18 xor=46 vex=0`; avx2 read `ymm-reg-lines=27 vector-mem=17 xor=24`; avx512 read `zmm-reg-lines=26 vector-mem=17 xor=11`; scalar `vector-register lines=0` |
| Linux aarch64 GCC 13.3 | neon, asm, sve, sve2, scalar | neon read `loads=15 xor=23 sha3-ternary=0`; sve read `loads=12 xor=19 bcax/eor3=0`; sve2 read `loads=12 xor=15 bcax/eor3=2` |
| Linux x86-64 GCC 13.3 | scalar, sse2, avx2, avx512 | sse2 read `xmm=52 vector-mem=15 xor=24`; avx2 read `ymm-reg-lines=33 vector-mem=15 xor=22`; avx512 read `zmm-reg-lines=37 vector-mem=15 xor=18` |
| Linux riscv64 GCC 13.3 | scalar, rvv | rvv read `vsetvli=1 vle=9 vse=0 vxor=16`; write `vsetvli=1 vse=9`; copy `vsetvli=1 vle=9 vse=9`; scalar `vector-insns=0` |
| Linux ppc64le GCC 13.3 | scalar, vsx | vsx read `loads=15 xxlxor=22`; write `stores=22`; copy `loads=22 stores=22`; scalar `vsx/vector-insns=0` |

## Hot loops (excerpts from the linked executables)

Addresses and raw instruction bytes are omitted; every instruction below is
from the build named in its heading.

### AArch64 NEON intrinsics (`src/kernels_neon.c`, Apple clang)

`memcat_read_neon` — 128 bytes per iteration, eight independent 128-bit XOR
accumulators fed by four `ldp q` pairs:

```asm
ldp   q16, q17, [x0]
ldp   q18, q19, [x0, #0x20]
ldp   q20, q21, [x0, #0x40]
eor.16b v0, v16, v0
eor.16b v2, v17, v2
ldp   q16, q17, [x0, #0x60]
eor.16b v3, v18, v3
eor.16b v4, v19, v4
eor.16b v5, v20, v5
eor.16b v6, v21, v6
add   x0, x0, #0x80
eor.16b v7, v16, v7
eor.16b v1, v17, v1
b.hi  <loop>
```

`memcat_write_neon` — four 128-bit paired stores per 128 bytes. The pattern
is the runtime value `{seed, ~seed}`; the compiler cannot turn this into
`memset`/`bzero`/DC ZVA:

```asm
stp   q0, q0, [x9]
stp   q0, q0, [x9, #0x20]
stp   q0, q0, [x9, #0x40]
stp   q0, q0, [x9, #0x60]
add   x9, x9, #0x80
b.hi  <loop>
```

`memcat_copy_neon` — four 128-bit paired loads followed by four paired stores
per 128 bytes:

```asm
ldp   q0, q1, [x9]
ldp   q2, q3, [x9, #0x20]
ldp   q4, q5, [x9, #0x40]
ldp   q6, q7, [x9, #0x60]
add   x9, x9, #0x80
stp   q0, q1, [x8]
stp   q2, q3, [x8, #0x20]
stp   q4, q5, [x8, #0x40]
stp   q6, q7, [x8, #0x60]
add   x8, x8, #0x80
b.hi  <loop>
```

### Scalar baseline (`src/kernels_scalar.c`)

The scalar translation unit is compiled with auto-vectorization disabled
(`-fno-vectorize -fno-slp-vectorize` for Clang; `-fno-tree-vectorize
-fno-tree-slp-vectorize -fno-tree-loop-distribute-patterns` for GCC).

`memcat_read_scalar` — four 64-bit paired loads and eight independent scalar
XORs per 64 bytes:

```asm
ldp   x16, x17, [x0]
eor   x8, x16, x8
eor   x15, x17, x15
ldp   x16, x17, [x0, #0x10]
eor   x14, x16, x14
eor   x13, x17, x13
ldp   x16, x17, [x0, #0x20]
eor   x12, x16, x12
eor   x11, x17, x11
ldp   x16, x17, [x0, #0x30]
eor   x10, x16, x10
eor   x9, x17, x9
add   x0, x0, #0x40
b.hi  <loop>
```

`memcat_write_scalar` — four 64-bit paired stores per 64 bytes:

```asm
stp   x2, x8, [x9]
stp   x2, x8, [x9, #0x10]
stp   x2, x8, [x9, #0x20]
stp   x2, x8, [x9, #0x30]
add   x9, x9, #0x40
b.hi  <loop>
```

`memcat_copy_scalar` — four 64-bit paired loads and four 64-bit paired stores
per 64 bytes:

```asm
ldp   x11, x12, [x9]
ldp   x13, x14, [x9, #0x10]
ldp   x15, x16, [x9, #0x20]
ldp   x17, x3, [x9, #0x30]
stp   x11, x12, [x8]
stp   x13, x14, [x8, #0x10]
stp   x15, x16, [x8, #0x20]
stp   x17, x3, [x8, #0x30]
add   x9, x9, #0x40
add   x8, x8, #0x40
b.hi  <loop>
```

A finding worth recording: before the opaque zero-instruction barrier
(`scalar_opaque_u64`) was added to the scalar copy loads, Clang's AArch64
backend widened the pure 64-bit copy loop into `ldp q`/`stp q` pairs even with
loop and SLP vectorization disabled at the IR level. Disabling the vectorizers
alone was therefore not sufficient. The empty inline-asm constraint ties each
loaded word to a general-purpose register and prevents the backend widening
without emitting any extra instruction in the hot loop. The inspection script
asserts every scalar function contains zero vector registers/instructions on
all architectures.

### Optional x86-64 assembly backends (`src/kernels_x86_asm.S`)

`sse2-asm`, `avx2-asm` and `avx512-asm` are hand-written twins of the
intrinsics backends, built with `-DMEMCAT_ENABLE_ASM=ON`. Their purpose is a
side-by-side control: the instruction stream is fixed in source, so `compare`
shows whether a compiler's code generation for the intrinsics costs or gains
anything on a given machine. They keep the intrinsics design (8 independent
accumulators, 128/256/512 bytes per iteration, identical tails and checksum)
and pass the same `inspect_kernels.sh` instruction checks as their twins.

The AVX2 and AVX-512 read loops fold each load into its accumulator with a
memory-operand XOR, which is what GCC and Clang emit for the intrinsics:

```asm
vpxor   0x0(%r9), %ymm0, %ymm0        # avx2-asm, 8 per 256 B
...
vpxorq  0x40(%r9), %zmm17, %zmm17     # avx512-asm, 8 per 512 B (zmm16-23)
```

Portability and ABI:

* One source assembles to ELF (Linux/FreeBSD), Mach-O (macOS, `_` symbol
  prefix) and COFF (MinGW). Entry glue maps System V (`rdi, rsi, rdx`) or
  Windows x64 (`rcx, rdx, r8`) arguments into `r9/r10/r11`, so the loops are
  identical on every OS.
* On Windows, functions that use `xmm6`-`xmm15` save and restore them with SEH
  unwind directives. AVX-512 uses `zmm16`-`zmm23`, which are volatile on both
  ABIs, so it needs no saves.
* AVX functions end with `vzeroupper`. ELF objects carry `endbr64` and a
  `.note.gnu.property` when built with `-fcf-protection`, so CET (IBT/SHSTK)
  stays enabled for the linked binary.
* `tests/test_asm_abi.c` calls every kernel through `tests/abi_check_x86.S`,
  which plants sentinels in all callee-saved registers of the platform ABI and
  fails on any clobber; a deliberately broken function checks that the
  checker itself catches clobbers. The same test compares each kernel's result
  and memory output byte for byte with its intrinsics twin.

### Optional SVE, SVE2, RVV and VSX assembly backends

`sve-asm`, `sve2-asm` (`src/kernels_sve_asm.S`), `rvv-asm`
(`src/kernels_rvv_asm.S`) and `vsx-asm` (`src/kernels_vsx_asm.S`) complete
the set, so every SIMD backend has a hand-written twin. Each keeps its
intrinsics twin's design and passes the same instruction checks:

* **SVE/SVE2:** runtime vector length from `cntb`, eight accumulators, eight
  `ld1b` per 8 x VL bytes using `[x, #k, mul vl]` addressing, `eorv` to reduce
  the 64-bit lanes. `sve2-asm` folds the accumulators with `eor3` (SVE2), and
  `sve-asm` contains no SVE2 instructions. Write and copy finish the last
  partial vector with one `whilelo`-predicated store.
* **RVV:** `vsetvli e64, m1` gives VLMAX at run time; eight accumulators in
  `v8`-`v15`; `vredxor.vs` reduction. Vector accesses are issued only for
  8-byte-aligned pointers, as in the intrinsics backend.
* **VSX:** POWER8 `lxvd2x`/`stxvd2x` with index registers and `xxlxor`.
  Compiled `vec_xl`/`vec_xst` on POWER8 add an `xxswapd` per access to fix
  little-endian element order; the assembly skips it because XOR folding and
  copies don't depend on element order, and write builds its pattern in the
  instruction's own element order.

`tests/abi_check_other.S` provides the callee-saved register checker for
AArch64 (`x19`-`x29`, `d8`-`d15`), RISC-V (`s0`-`s11`, `fs0`-`fs11`) and POWER
ELFv2 (`r14`-`r31`, `f14`-`f31`, `v20`-`v31`). CI runs `test_asm_abi` and
`test_kernels` under QEMU at SVE VL 16/64/256 bytes, RVV VLEN 128-1024 bits
and POWER9 (POWER8 was checked locally with a static musl build).

### Optional AArch64 assembly backend (`src/kernels_asm.S`)

`memcat_read_asm` — four `ldp q` pairs and eight `eor.16b` into eight
accumulators per 128 bytes:

```asm
ldp   q16, q17, [x2]
ldp   q18, q19, [x2, #0x20]
ldp   q20, q21, [x2, #0x40]
ldp   q22, q23, [x2, #0x60]
eor.16b v0, v0, v16
eor.16b v1, v1, v17
eor.16b v2, v2, v18
eor.16b v3, v3, v19
eor.16b v4, v4, v20
eor.16b v5, v5, v21
eor.16b v6, v6, v22
eor.16b v7, v7, v23
add   x2, x2, #0x80
b.hs  <loop>
```

`memcat_write_asm` — four paired 128-bit stores per 128 bytes (after building
`v0 = { seed, ~seed }`):

```asm
stp   q0, q0, [x4]
stp   q0, q0, [x4, #0x20]
stp   q0, q0, [x4, #0x40]
stp   q0, q0, [x4, #0x60]
add   x4, x4, #0x80
b.hs  <loop>
```

`memcat_copy_asm` — four 128-bit paired loads and stores per 128 bytes:

```asm
ldp   q16, q17, [x4]
ldp   q18, q19, [x4, #0x20]
ldp   q20, q21, [x4, #0x40]
ldp   q22, q23, [x4, #0x60]
stp   q16, q17, [x3]
stp   q18, q19, [x3, #0x20]
stp   q20, q21, [x3, #0x40]
stp   q22, q23, [x3, #0x60]
add   x4, x4, #0x80
add   x3, x3, #0x80
b.hs  <loop>
```

### AArch64 SVE and SVE2 (`src/kernels_sve.c`, `src/kernels_sve2.c`)

SVE loops advance by eight runtime vectors (`addvl x0, x0, #0x8`) and fold
with `eor z*.d`; the vector length is whatever the CPU implements (tested at
16/64/256-byte VLs under QEMU, where GCC uses predicated `ld1*` loads and
Apple clang emits `ldr z`/`str z`). Apple clang build, `memcat_read_sve2` hot
loop:

```asm
ldr   z16, [x0]
ldr   z17, [x0, #0x1, mul vl]
ldr   z18, [x0, #0x2, mul vl]
ldr   z19, [x0, #0x3, mul vl]
ldr   z20, [x0, #0x4, mul vl]
ldr   z21, [x0, #0x5, mul vl]
ldr   z22, [x0, #0x6, mul vl]
ldr   z23, [x0, #0x7, mul vl]
eor   z6.d, z6.d, z16.d
eor   z7.d, z7.d, z17.d
eor   z4.d, z4.d, z18.d
eor   z5.d, z5.d, z19.d
addvl x0, x0, #0x8
eor   z2.d, z2.d, z20.d
eor   z3.d, z3.d, z21.d
eor   z1.d, z1.d, z22.d
eor   z0.d, z0.d, z23.d
b.hs  <loop>
```

SVE2 read fold (Apple clang emits `bcax`/`eor3`; GCC folds the XOR tree into
`eor3`):

```asm
eor3  z6.d, z6.d, z4.d, z5.d
eor3  z6.d, z6.d, z2.d, z0.d
bcax  z6.d, z6.d, z16.d, z16.d
```

**Finding (fixed):** Apple clang compiled with its default CPU target (Apple
Silicon) emitted optional FEAT_SHA3 `eor3.16b` instructions in baseline NEON
and SVE1 code, even though those backends are runtime-gated only on NEON/SVE
and could SIGILL on CPUs without SHA3. CMake now compiles AArch64 NEON/SVE/SVE2
files with `-mcpu=generic` under Apple clang (combined with the requested
`-march=...`), and `scripts/inspect_kernels.sh` fails if NEON, asm or SVE1
functions contain any `eor3`/`bcax`/`xar`; only SVE2 may (and must, for read)
contain them.

### x86-64 SSE2, AVX2, AVX-512F (`src/kernels_sse2.c`, `avx2.c`, `avx512.c`)

The x86 backends are separate translation units compiled with `-msse2`,
`-mavx2` and `-mavx512f` respectively (MSVC: x64 baseline, `/arch:AVX2`,
`/arch:AVX512`). Apple clang build excerpts (GCC cross build verifies the same
instruction requirements):

`memcat_read_sse2` — eight 128-bit loads and eight `pxor` per 128 bytes:

```asm
movdqu (%rdi), %xmm8
pxor   %xmm8, %xmm7
movdqu 0x10(%rdi), %xmm8
pxor   %xmm8, %xmm2
...       # eight independent xmm accumulators
```

`memcat_read_avx2` — memory-operand `vpxor` into eight `ymm` accumulators per
256 bytes:

```asm
vpxor (%rdi), %ymm4, %ymm4
vpxor 0x20(%rdi), %ymm0, %ymm0
vpxor 0x40(%rdi), %ymm2, %ymm2
vpxor 0x60(%rdi), %ymm3, %ymm3
vpxor 0x80(%rdi), %ymm5, %ymm5
vpxor 0xa0(%rdi), %ymm6, %ymm6
vpxor 0xc0(%rdi), %ymm7, %ymm7
vpxor 0xe0(%rdi), %ymm1, %ymm1
addq  $0x100, %rdi
addq  $-0x100, %rsi
```

`memcat_read_avx512` — memory-operand `vpxorq` into eight `zmm` accumulators
per 512 bytes:

```asm
vpxorq (%rdi), %zmm7, %zmm7
vpxorq 0x40(%rdi), %zmm1, %zmm1
vpxorq 0x80(%rdi), %zmm0, %zmm0
vpxorq 0xc0(%rdi), %zmm2, %zmm2
vpxorq 0x100(%rdi), %zmm3, %zmm3
vpxorq 0x140(%rdi), %zmm5, %zmm5
vpxorq 0x180(%rdi), %zmm6, %zmm6
vpxorq 0x1c0(%rdi), %zmm4, %zmm4
addq   $0x200, %rdi
```

The scalar x86 build contains no `xmm`/`ymm`/`zmm` registers. AVX-512F code is
compiled and inspected, but locally no AVX-512F CPU or emulator was available
to execute it; runtime rejection is tested on CPUs/QEMU without AVX-512F, and
the kernel tests run automatically wherever runtime detection reports it.

### RISC-V RVV 1.0 (`src/kernels_rvv.c`, GCC)

Compiled per-file with `-march=rv64gcv`. Runtime vector length is discovered
with `vsetvli a4, zero, e64, m1, ta, ma`; the loop issues eight `vle64.v`/
`vse64.v` per iteration and computes `vxor.vv` into eight accumulators.
`memcat_read_rvv`:

```asm
vsetvli a4, zero, e64, m1, ta, ma
...
vle64.v v15, (a5)
vle64.v v11, (a2)
vle64.v v14, (t6)
vle64.v v13, (t5)
vle64.v v12, (t4)
vle64.v v10, (a6)
vle64.v v9, (t3)
vle64.v v8, (a7)
vxor.vv v24, v24, v15
vxor.vv v31, v31, v14
vxor.vv v27, v27, v13
vxor.vv v30, v30, v12
vxor.vv v25, v25, v11
vxor.vv v29, v29, v10
vxor.vv v26, v26, v9
vxor.vv v28, v28, v8
```

`memcat_copy_rvv`:

```asm
vle64.v v31, (a3)
...
vle64.v v24, (s5)
vse64.v v31, (a5)
...
vse64.v v24, (a7)
```

Vector accesses are only issued for naturally aligned buffers; unaligned or
odd-length cases take a byte-safe scalar path (still returning the identical
checksum). The scalar RISC-V build contains zero vector instructions.

### POWER VSX (`src/kernels_vsx.c`, GCC, ppc64le)

Compiled per-file with `-mcpu=power8 -mvsx -maltivec`. Eight `lxvd2x` loads,
eight `xxlxor`, and eight `stxvd2x` stores per 128 bytes. `memcat_read_vsx`:

```asm
lxvd2x  vs6, r10, r9
lxvd2x  vs7, r31, r9
lxvd2x  vs8, r12, r9
lxvd2x  vs9, r11, r9
lxvd2x  vs10, r3, r9
lxvd2x  vs11, r5, r9
lxvd2x  vs12, r6, r9
lxvd2x  vs0, r7, r9
addi    r9, r9, 128
xxlxor  vs5, vs5, vs6
xxlxor  vs4, vs4, vs7
xxlxor  vs33, vs33, vs8
xxlxor  vs2, vs2, vs9
xxlxor  vs1, vs1, vs10
xxlxor  vs3, vs3, vs11
xxlxor  vs13, vs13, vs12
xxlxor  vs32, vs32, vs0
```

`memcat_copy_vsx` uses the same eight `lxvd2x` + eight `stxvd2x` pattern.
The scalar POWER build contains no VSX/vector instructions.

## Dead-code elimination and barriers

* Read kernels return a checksum computed from every loaded vector (XOR-folded
  lanes plus trailing words/bytes), so the loads are observable.
* Write and copy kernels use runtime data (a non-trivial 128-bit write pattern
  and caller-supplied pointers) and a single compiler barrier
  (`memcat_keep`, an empty `asm volatile` with a `"memory"` clobber) **after**
  the loop. There is no barrier, fence, or function call inside any hot loop.
* The benchmark harness stores every kernel's return value (the per-pass read
  checksum) in the result, folding the workers' values with an
  order-dependent rotate-and-XOR so repeated passes never cancel out, and the
  assembly backend lives in a separate translation unit.
* `scripts/inspect_kernels.sh` checks for memory-library calls (`memcpy`,
  `memset`, `bzero`, `bcopy`, `memmove`) in every kernel function on every
  architecture.

## Scope and caveats

* Inspection is registered as a CTest (`inspect_kernels`) for Release-type
  builds on AArch64, x86-64, RISC-V and POWER POSIX toolchains (skipped in
  Debug/sanitizer builds and on Windows, where the script's tooling is not
  available; Windows codegen is compile-checked and its kernels are exercised
  by native tests in CI).
* Thresholds verify the presence of the intended unrolled vector work, not
  exact instruction counts; compiler versions legitimately vary counts (for
  example GCC AArch64 NEON shows 15 loads vs Apple clang's 9 due to different
  tail/peel vectorization). Re-run the script after changing compilers, flags
  or kernel code.
* Emulated builds verify instruction selection/codegen and functional
  correctness under QEMU; they are not hardware performance evidence.
