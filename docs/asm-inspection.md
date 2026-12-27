# AArch64 assembly inspection

MemCat's correctness claim includes the generated machine code: the hot loops
must execute the instructions we think they execute. This page records an
actual inspection of the release build and explains how to reproduce it.

## Build inspected

| Field | Value |
| --- | --- |
| Machine | Apple M5 (arm64), 10 cores (4 performance + 6 efficiency) |
| OS | macOS 27.3.1 (Darwin 27.3.0) |
| Compiler | Apple clang 21.0.0 (clang-2100.5.3.3) |
| Build | CMake Release (`-O3 -DNDEBUG`), `-DMEMCAT_ENABLE_ASM=ON` |
| Disassembler | `xcrun llvm-objdump -d --no-show-raw-insn` |

Run the same checks locally:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DMEMCAT_ENABLE_ASM=ON
cmake --build build
sh scripts/inspect_kernels.sh build/memcat          # summary + assertions
sh scripts/inspect_kernels.sh build/memcat --dump   # also print each function
```

The script extracts `memcat_{read,write,copy}_{neon,scalar,asm}` from the
linked executable and asserts:

* NEON and assembly read: at least 8 vector load registers (`ldp/ldr q`) and
  8 vector XORs (`eor.16b`), and no `bl` calls.
* NEON and assembly write: at least 8 vector store registers (`stp/str q`), and
  no calls.
* NEON and assembly copy: at least 8 vector load registers and 8 vector store
  registers, no calls.

The checks intentionally do not forbid every incidental vector load/store in a
whole function (for example, a different compiler version may use a vector load
in the byte-tail setup of the write kernel); they verify that the unrolled
128-byte work is present and that there are no calls. On the build below the
write/read kernels happen to have no incidental vector load/store at all, as
the counts show.
* Scalar read: at least 8 scalar load registers (`ldp/ldr x`) and 8 scalar
  XORs; scalar write: at least 8 scalar store registers (`stp/str x`); scalar
  copy: at least 8 scalar load and 8 scalar store registers. **No vector
  registers or vector instructions** anywhere in any scalar kernel. No calls.

Observed summary for the build above:

```text
ok   neon   read   vector loads=9 stores=0 xor=14 calls=0
ok   neon   write  vector loads=0 stores=9 xor=0 calls=0
ok   neon   copy   vector loads=9 stores=9 xor=0 calls=0
ok   scalar read   scalar loads=9 stores=0 xor=17 vector-insns=0 calls=0
ok   scalar write  scalar loads=0 stores=11 xor=0 vector-insns=0 calls=0
ok   scalar copy   scalar loads=9 stores=9 xor=0 vector-insns=0 calls=0
ok   asm    read   vector loads=9 stores=0 xor=17 calls=0
ok   asm    write  vector loads=0 stores=9 xor=0 calls=0
ok   asm    copy   vector loads=9 stores=9 xor=0 calls=0
inspect_kernels: all compiled-in backends verified (NEON=1 ASM=1)
```

The load/store counts include the 16-byte tail loop and the trailing 8-byte
word handling, so they are 9 rather than 8; the hot loops contain exactly
eight 128-bit registers (four `ldp q` or four `stp q` pairs) per iteration.

## Hot loops (excerpts from the linked executable)

Addresses and branch target annotations are omitted for readability; every
instruction below is from the inspected binary.

### NEON intrinsics backend (`src/kernels_neon.c`)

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
eor.16b v7, v16, v7
eor.16b v1, v17, v1
add   x0, x0, #0x80
sub   x1, x1, #0x80
cmp   x1, #0x7f
b.hi  <loop>
```

`memcat_write_neon` — four 128-bit paired stores per 128 bytes. The pattern
is a runtime 128-bit value `{seed, ~seed}`; the compiler cannot turn this into
`memset`/`bzero`/DC ZVA:

```asm
stp   q0, q0, [x9]
stp   q0, q0, [x9, #0x20]
stp   q0, q0, [x9, #0x40]
stp   q0, q0, [x9, #0x60]
add   x9, x9, #0x80
sub   x10, x10, #0x80
cmp   x10, #0x7f
b.hi  <loop>
```

`memcat_copy_neon` — four 128-bit loads followed by four 128-bit paired
stores per 128 bytes:

```asm
ldp   q0, q1, [x9]
ldp   q2, q3, [x9, #0x20]
ldp   q4, q5, [x9, #0x40]
ldp   q6, q7, [x9, #0x60]
stp   q0, q1, [x8]
stp   q2, q3, [x8, #0x20]
stp   q4, q5, [x8, #0x40]
add   x9, x9, #0x80
stp   q6, q7, [x8, #0x60]
add   x8, x8, #0x80
sub   x10, x10, #0x80
cmp   x10, #0x7f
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
sub   x1, x1, #0x40
cmp   x1, #0x3f
b.hi  <loop>
```

`memcat_write_scalar` — four 64-bit paired stores per 64 bytes:

```asm
stp   x2, x8, [x9]
stp   x2, x8, [x9, #0x10]
stp   x2, x8, [x9, #0x20]
stp   x2, x8, [x9, #0x30]
add   x9, x9, #0x40
sub   x10, x10, #0x40
cmp   x10, #0x3f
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
sub   x10, x10, #0x40
cmp   x10, #0x3f
b.hi  <loop>
```

A finding worth recording: before the opaque zero-instruction barrier
(`scalar_opaque_u64`) was added to the scalar copy loads, Clang's AArch64
backend widened the pure 64-bit copy loop into `ldp q`/`stp q` pairs even with
loop and SLP vectorization disabled at the IR level. Disabling the vectorizers
alone was therefore not sufficient. The empty inline-asm constraint ties each
loaded word to a general-purpose register and prevents the backend widening
without emitting any extra instruction in the hot loop. Re-run
`scripts/inspect_kernels.sh` after changing compiler or flags.

### Optional assembly backend (`src/kernels_asm.S`)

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
sub   x4, x3, x2
cmp   x4, #0x80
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
sub   x5, x1, x4
cmp   x5, #0x80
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
sub   x6, x5, x3
cmp   x6, #0x80
b.hs  <loop>
```

## Dead-code elimination and barriers

* Read kernels return a checksum computed from every loaded vector (XOR-folded
  lanes plus trailing words/bytes), so the loads are observable.
* Write and copy kernels use runtime data (a non-trivial 128-bit write pattern
  and caller-supplied pointers) and a single compiler barrier
  (`memcat_keep`, an empty `asm volatile` with a `"memory"` clobber) **after**
  the loop. There is no barrier, fence, or function call inside any hot loop.
* The benchmark harness folds kernel return values into a checksum stored in
  the result, and the assembly backend lives in a separate translation unit.

## Other architectures

On non-AArch64 builds the NEON and assembly sources are not compiled in;
`--kernel auto` resolves to the scalar baseline and
`scripts/inspect_kernels.sh` is skipped by CTest. The scalar backend is still
compiled without auto-vectorization so it remains a scalar baseline on x86-64
as well.
