#!/bin/sh
# Inspect generated assembly for MemCat's memory kernels across architectures.
#
# Usage: scripts/inspect_kernels.sh <path-to-memcat-binary> [--dump]
#
# Requires python3 (analysis only; MemCat itself has no Python dependency).
# Disassembles the linked executable with llvm-objdump/objdump and checks that
# each compiled backend uses its intended SIMD instructions while the scalar
# baseline stays scalar.  Exits non-zero if any check fails.
set -eu

BIN=${1:?usage: inspect_kernels.sh <memcat-binary> [--dump]}
DUMP=${2:-}
if [ ! -f "$BIN" ]; then
    echo "inspect_kernels: binary not found: $BIN" >&2
    exit 1
fi
if ! command -v python3 >/dev/null 2>&1; then
    echo "inspect_kernels: python3 is required for assembly analysis" >&2
    exit 2
fi

python3 - "$BIN" "$DUMP" <<'PY'
import os
import re
import shutil
import subprocess
import sys
import tempfile

binary, dump = sys.argv[1], (sys.argv[2] if len(sys.argv) > 2 else "")

def run(cmd):
    try:
        return subprocess.run(cmd, capture_output=True, text=True, timeout=120)
    except Exception:
        return None

# --- determine architecture from the file header / disassembler --------------
arch = "unknown"
file_out = ""
if shutil.which("file"):
    r = run(["file", binary])
    if r is not None:
        file_out = r.stdout.lower()
if "x86-64" in file_out or "x86_64" in file_out or "amd64" in file_out:
    arch = "x86_64"
elif "aarch64" in file_out or "arm64" in file_out:
    arch = "aarch64"
elif "riscv" in file_out:
    arch = "riscv64"
elif "powerpc" in file_out or "ppc64" in file_out:
    arch = "ppc64le"

candidates = []
if os.environ.get("OBJDUMP"):
    candidates.append(os.environ["OBJDUMP"].split())
if arch == "x86_64" and shutil.which("x86_64-linux-gnu-objdump"):
    candidates.append(["x86_64-linux-gnu-objdump"])
if arch == "aarch64" and shutil.which("aarch64-linux-gnu-objdump"):
    candidates.append(["aarch64-linux-gnu-objdump"])
if arch == "riscv64" and shutil.which("riscv64-linux-gnu-objdump"):
    candidates.append(["riscv64-linux-gnu-objdump"])
if arch == "ppc64le" and shutil.which("powerpc64le-linux-gnu-objdump"):
    candidates.append(["powerpc64le-linux-gnu-objdump"])
# When the 'file' utility is unavailable (minimal containers), try all common
# cross-architecture disassemblers; the first one that yields kernel symbols wins.
for tool in ("x86_64-linux-gnu-objdump", "aarch64-linux-gnu-objdump",
             "riscv64-linux-gnu-objdump", "powerpc64le-linux-gnu-objdump"):
    if shutil.which(tool) and [tool] not in candidates:
        candidates.append([tool])
if shutil.which("llvm-objdump"):
    candidates.append(["llvm-objdump"])
if shutil.which("xcrun"):
    candidates.append(["xcrun", "llvm-objdump"])
if shutil.which("objdump"):
    candidates.append(["objdump"])

FUNC_RE = re.compile(
    r"^([0-9a-fA-F]+) <_?(memcat_(?:read|write|copy)_"
    r"(?:scalar|neon|asm|sve2_asm|sve_asm|sve2|sve|sse2_asm|avx2_asm|avx512_asm|sse2|avx2|avx512|"
    r"rvv_asm|vsx_asm|rvv|vsx))>:\s*$")
LABEL_RE = re.compile(r"^[0-9a-fA-F]+ <.*>:\s*$")

def extract_functions(text):
    funcs = {}
    current = None
    for raw in text.splitlines():
        line = raw.rstrip("\n")
        m = FUNC_RE.match(line)
        if m:
            current = m.group(2)
            funcs[current] = []
            continue
        if current is not None and (LABEL_RE.match(line) or line.strip() == ""):
            current = None
            continue
        if current is not None:
            # Drop address and raw instruction bytes (GNU objdump without/with bytes).
            body = line
            body = re.sub(r"^\s*[0-9a-fA-F]+:\s*", "", body)
            body = re.sub(r"^(?:[0-9a-fA-F]{2}\s+)+", "", body)
            funcs[current].append(body.strip())
    return funcs

disasm = None
used_tool = None
for cand in candidates:
    r = run(cand + ["-d", "--no-show-raw-insn", binary])
    if r is None or r.returncode != 0:
        continue
    funcs = extract_functions(r.stdout)
    if funcs:
        disasm = r.stdout
        used_tool = " ".join(cand)
        break
if disasm is None:
    sys.stderr.write("inspect_kernels: no usable disassembler found (tried %s)\n" % candidates)
    sys.exit(2)

funcs = extract_functions(disasm)
if arch == "unknown":
    # Fallback inference from instruction syntax.
    sample = "\n".join(sum(funcs.values(), []))
    if re.search(r"%[xyz]mm\d", sample):
        arch = "x86_64"
    elif re.search(r"\bz\d+\.", sample) or "ldp" in sample or "stp" in sample:
        arch = "aarch64"
    elif "vsetvli" in sample or "vle64" in sample:
        arch = "riscv64"
    elif "lxvd2x" in sample or "xxlxor" in sample or "std" in sample:
        arch = "ppc64le"

failures = 0
def fail(msg):
    global failures
    failures += 1
    sys.stderr.write("FAIL: %s\n" % msg)

def count_lines(lines, pattern):
    rx = re.compile(pattern, re.IGNORECASE)
    return sum(1 for line in lines if rx.search(line))

def count_matches(lines, pattern):
    rx = re.compile(pattern, re.IGNORECASE)
    return sum(len(rx.findall(line)) for line in lines)

def bad_calls(lines):
    rx_call = re.compile(r"(^|\s)(bl|blx|callq?|jal|jalr|bctrl|bctrlrl)\b", re.IGNORECASE)
    rx_lib = re.compile(r"(memcpy|memset|bzero|bcopy|memmove)", re.IGNORECASE)
    return sum(1 for line in lines if rx_call.search(line) and rx_lib.search(line))

def sve_mem_regs(lines, prefix):
    # Count SVE z registers on ld1*/st1* instructions (LLVM and GNU syntax).
    rx = re.compile(r"\b(" + prefix + r"r|" + prefix + r"1[bhwd]?)\b.*\bz\d+", re.IGNORECASE)
    n = 0
    for line in lines:
        if rx.search(line):
            n += max(1, len(re.findall(r"\bz\d+\b", line, re.IGNORECASE)))
    return n

def x86_has(lines, reg):
    rx = re.compile(r"%" + reg + r"\d+", re.IGNORECASE)
    return sum(1 for line in lines if rx.search(line))

def x86_mem(lines, reg):
    # Vector load/store or vector ALU op with a memory operand (AT&T syntax uses '(').
    rx_op = re.compile(
        r"\b(v?mov\w*|v?pxor\w*|v?xorps|v?xorpd|v?pternlog\w*|v?por\w*|v?pand\w*|v?lddqu)\b",
        re.IGNORECASE)
    rx_reg = re.compile(r"%" + reg + r"\d+", re.IGNORECASE)
    return sum(1 for line in lines if "(" in line and rx_op.search(line) and rx_reg.search(line))

def report(status, backend, fn, detail):
    print("%-4s %-10s %-5s %s" % (status, backend, fn, detail))

def check_common_calls(backend, fn, lines):
    c = bad_calls(lines)
    if c:
        fail("%s %s: %d call(s) to memory library routines" % (backend, fn, c))
    return c

BACKENDS = ["neon", "asm", "sve", "sve2", "scalar", "sse2", "avx2", "avx512", "rvv", "vsx",
            "sse2_asm", "avx2_asm", "avx512_asm", "sve_asm", "sve2_asm", "rvv_asm", "vsx_asm"]
FUNCTIONS = ["read", "write", "copy"]
seen_any = False

for backend in BACKENDS:
    present = [fn for fn in FUNCTIONS if ("memcat_%s_%s" % (fn, backend)) in funcs]
    if not present:
        continue
    seen_any = True
    for fn in FUNCTIONS:
        name = "memcat_%s_%s" % (fn, backend)
        if name not in funcs:
            fail("%s missing from binary (other %s functions present)" % (name, backend))
            continue
        lines = funcs[name]
        calls = check_common_calls(backend, fn, lines)
        # Hand-written twins (<isa>_asm) must pass the same instruction checks
        # as the intrinsics backend for their ISA.  ("asm" alone is the
        # AArch64 NEON assembly backend and keeps its own name.)
        isa = backend[:-4] if backend.endswith("_asm") else backend

        if arch == "aarch64":
            if backend in ("neon", "asm"):
                qload = 0
                qstore = 0
                for line in lines:
                    before = line.split("[", 1)[0]
                    if re.search(r"\b(ldp|ldr)\s+q\d", line, re.IGNORECASE):
                        qload += len(re.findall(r"\bq\d+\b", before))
                    if re.search(r"\b(stp|str)\s+q\d", line, re.IGNORECASE):
                        qstore += len(re.findall(r"\bq\d+\b", before))
                vxor = count_lines(lines, r"\beor\b.*\bv\d+")
                # Baseline NEON is gated only on AArch64; it must not contain
                # optional SHA3/SVE2 ternary instructions (EOR3/BCAX/XAR).
                sha3 = count_lines(lines, r"\b(eor3|bcax|xar)\b")
                ok = sha3 == 0
                if fn == "read":
                    ok = ok and qload >= 8 and vxor >= 8
                elif fn == "write":
                    ok = ok and qstore >= 8
                else:
                    ok = ok and qload >= 8 and qstore >= 8
                detail = "vector loads=%d stores=%d xor=%d sha3-ternary=%d" % (
                    qload, qstore, vxor, sha3)
            elif isa in ("sve", "sve2"):
                loads = sve_mem_regs(lines, "ld")
                stores = sve_mem_regs(lines, "st")
                vxor = count_matches(lines, r"\beor\b[^\n]*\bz\d+")
                vxor_lines = count_lines(lines, r"\beor\b.*\bz\d+")
                bcax = count_lines(lines, r"\bbcax\b")
                eor3 = count_lines(lines, r"\beor3\b|\bxar\b")
                ok = True
                if fn == "read":
                    ok = loads >= 8 and vxor >= 8
                elif fn == "write":
                    ok = stores >= 8
                else:
                    ok = loads >= 8 and stores >= 8
                if isa == "sve2" and fn == "read" and (bcax + eor3) < 1:
                    ok = False
                # SVE (without SVE2) is gated on FEAT_SVE only; code compiled
                # for SVE1 must not contain SVE2/SHA3 ternary instructions.
                if isa == "sve" and (bcax + eor3) != 0:
                    ok = False
                detail = "SVE loads=%d stores=%d xor=%d bcax/eor3=%d" % (
                    loads, stores, vxor_lines, bcax + eor3)
            else:  # scalar AArch64
                vec = count_lines(lines, r"\b[qvz]\d+\b|\bmovi\.|\b(ld1|st1|ptrue|whilelo|whilelt|cntb|bcax)\b")
                xload = 0
                xstore = 0
                for line in lines:
                    before = line.split("[", 1)[0]
                    if re.search(r"\b(ldp|ldr)\s+x\d", line, re.IGNORECASE):
                        xload += len(re.findall(r"\bx\d+\b", before))
                    if re.search(r"\b(stp|str)\s+x\d", line, re.IGNORECASE):
                        xstore += len(re.findall(r"\bx\d+\b", before))
                sxor = count_lines(lines, r"\beor\s+x\d")
                ok = vec == 0 and calls == 0
                if fn == "read":
                    ok = ok and xload >= 8 and sxor >= 8
                elif fn == "write":
                    ok = ok and xstore >= 8
                else:
                    ok = ok and xload >= 8 and xstore >= 8
                detail = "scalar loads=%d stores=%d xor=%d vector-insns=%d" % (xload, xstore, sxor, vec)

        elif arch == "x86_64":
            vec_any = count_lines(lines, r"%[xyz]mm\d|\bk[0-7]\b")
            xmm = count_lines(lines, r"%xmm\d")
            ymm = count_lines(lines, r"%ymm\d")
            zmm = count_lines(lines, r"%zmm\d")
            if isa == "scalar":
                ok = (xmm + ymm + zmm) == 0 and calls == 0
                detail = "vector-register lines=%d" % (xmm + ymm + zmm)
            elif isa == "sse2":
                mem = x86_mem(lines, "xmm")
                # Baseline SSE2 XOR may be encoded as pxor, xorps or xorpd.
                xor = count_lines(lines, r"\b(pxor|xorps|xorpd)\b.*%xmm")
                # No VEX/EVEX-encoded instructions are allowed in the
                # baseline SSE2 backend (they require AVX/AVX-512 support).
                vex = count_lines(lines, r"^\s*v[a-z0-9]+\b")
                ok = xmm > 0 and ymm == 0 and zmm == 0 and vex == 0
                need = 8 if fn in ("read", "write") else 16
                ok = ok and mem >= need
                if fn == "read":
                    ok = ok and xor >= 8
                detail = "xmm=%d ymm=%d zmm=%d vector-mem=%d xor=%d vex=%d" % (
                    xmm, ymm, zmm, mem, xor, vex)
            elif isa == "avx2":
                mem = x86_mem(lines, "ymm")
                xor = count_lines(lines, r"\b(vpxor|vxorps|vxorpd)\b.*%ymm")
                ok = ymm > 0 and zmm == 0
                need = 8 if fn in ("read", "write") else 16
                ok = ok and mem >= need
                if fn == "read":
                    ok = ok and xor >= 8
                detail = "ymm-reg-lines=%d zmm=%d vector-mem=%d xor=%d" % (ymm, zmm, mem, xor)
            else:  # avx512
                mem = x86_mem(lines, "zmm")
                xor = count_lines(lines, r"\b(vpxorq|vpxord|vpxor|vxorps|vxorpd)\b.*%zmm")
                ok = zmm > 0
                need = 8 if fn in ("read", "write") else 16
                ok = ok and mem >= need
                if fn == "read":
                    ok = ok and xor >= 8
                detail = "zmm-reg-lines=%d vector-mem=%d xor=%d" % (zmm, mem, xor)

        elif arch == "riscv64":
            if isa == "scalar":
                vec = count_lines(lines, r"\bvsetvli\b|\bv(set|le|se|xor|mv|red|mset|msne|merge|id|and|slide|rgather)|\bv[0-9]+\b")
                ok = vec == 0 and calls == 0
                detail = "vector-insns=%d" % vec
            else:  # rvv
                vset = count_lines(lines, r"\bvsetv?li\b")
                loads = count_lines(lines, r"\bvle(?:8|16|32|64)\.v\b")
                stores = count_lines(lines, r"\bvse(?:8|16|32|64)\.v\b")
                xor = count_lines(lines, r"\bvxor\.vv\b")
                ok = vset >= 1
                if fn == "read":
                    ok = ok and loads >= 8 and xor >= 8
                elif fn == "write":
                    ok = ok and stores >= 8
                else:
                    ok = ok and loads >= 8 and stores >= 8
                detail = "vsetvli=%d vle=%d vse=%d vxor=%d" % (vset, loads, stores, xor)

        else:  # ppc64le
            if isa == "scalar":
                vec = count_lines(lines, r"\bvs\d+\b|\bv\d+\b|\bxxlxor\b|\blxvd2x\b|\bstxvd2x\b|\blxv\b|\bstxv\b|\bxxmr\b")
                ok = vec == 0 and calls == 0
                detail = "vsx/vector-insns=%d" % vec
            else:  # vsx
                loads = count_lines(lines, r"\b(lxvd2x|lxv)\b")
                stores = count_lines(lines, r"\b(stxvd2x|stxv)\b")
                xor = count_lines(lines, r"\bxxlxor\b")
                ok = True
                if fn == "read":
                    ok = loads >= 8 and xor >= 8
                elif fn == "write":
                    ok = stores >= 8
                else:
                    ok = loads >= 8 and stores >= 8
                detail = "vsx loads=%d stores=%d xxlxor=%d" % (loads, stores, xor)

        report("ok  " if ok else "FAIL", backend, fn, detail + " calls=%d" % calls)
        if not ok:
            fail("%s %s (%s) failed instruction checks: %s" % (backend, fn, arch, detail))

if not seen_any:
    fail("no memcat kernel functions found in disassembly")
    sys.exit(1)

if dump == "--dump":
    for backend in BACKENDS:
        for fn in FUNCTIONS:
            name = "memcat_%s_%s" % (fn, backend)
            if name in funcs:
                print("===== %s =====" % name)
                for line in funcs[name]:
                    print("  " + line)

if failures:
    sys.stderr.write("inspect_kernels: %d check(s) failed (arch=%s, tool=%s)\n" % (failures, arch, used_tool))
    sys.exit(1)
print("inspect_kernels: all compiled-in backends verified (arch=%s, tool=%s)" % (arch, used_tool))
PY
