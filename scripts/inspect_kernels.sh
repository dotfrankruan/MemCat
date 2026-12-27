#!/bin/sh
# Inspect generated AArch64 assembly for MemCat's memory kernels.
#
# Usage: scripts/inspect_kernels.sh <path-to-memcat-binary> [--dump]
#
# Extracts every memcat_{read,write,copy}_{neon,scalar,asm} function from the
# linked executable and verifies that the hot loops use the intended
# instructions:
#   * neon / asm   : 128-bit NEON loads/stores (ldp/ldr q, stp/str q) and
#                    vector XOR accumulation for reads (8 independent chains).
#   * scalar       : only general-purpose 64-bit loads/stores (ldp/ldr/stp/str x)
#                    and scalar XOR; no vector registers at all.
#   * no calls (bl) inside any kernel.
# Exits non-zero if any compiled-in backend fails these checks.
set -eu

BIN=${1:?usage: inspect_kernels.sh <memcat-binary> [--dump]}
DUMP=${2:-}

if [ ! -f "$BIN" ]; then
    echo "inspect_kernels: binary not found: $BIN" >&2
    exit 1
fi

# Pick a disassembler.
OBJDUMP=${OBJDUMP:-}
if [ -z "$OBJDUMP" ]; then
    if command -v llvm-objdump >/dev/null 2>&1; then
        OBJDUMP=llvm-objdump
    elif command -v xcrun >/dev/null 2>&1 && xcrun --find llvm-objdump >/dev/null 2>&1; then
        OBJDUMP="xcrun llvm-objdump"
    elif command -v objdump >/dev/null 2>&1; then
        OBJDUMP=objdump
    else
        echo "inspect_kernels: no objdump/llvm-objdump found; set OBJDUMP" >&2
        exit 2
    fi
fi

TMPBASE=${TMPDIR:-/tmp}
WORK=$(mktemp -d "${TMPBASE%/}/memcat-inspect.XXXXXX")
trap 'rm -rf "$WORK"' EXIT

# shellcheck disable=SC2086
$OBJDUMP -d --no-show-raw-insn "$BIN" >"$WORK/full.dis" 2>"$WORK/objdump.err" || {
    echo "inspect_kernels: disassembly failed:" >&2
    cat "$WORK/objdump.err" >&2
    exit 2
}

# Extract each kernel function body into its own file (without the label line).
awk -v dir="$WORK" '
    /^[0-9a-fA-F]+ <_?memcat_(read|write|copy)_(neon|scalar|asm)>:/ {
        name = $0
        sub(/^[0-9a-fA-F]+ </, "", name)
        sub(/>:.*/, "", name)
        sub(/^_/, "", name)
        cur = name
        next
    }
    cur != "" && /^[0-9a-fA-F]+ <.*>:/ { cur = "" }
    cur != "" && /^[[:space:]]*$/ { cur = "" }
    cur != "" { print > (dir "/" cur ".dis") }
' "$WORK/full.dis"

failures=0
fail() {
    echo "FAIL: $*" >&2
    failures=$((failures + 1))
}

# Count destination vector registers (qN) on 128-bit load/store instructions.
count_q_regs() {
    mode=$1
    file=$2
    awk -v mode="$mode" '
        BEGIN { n = 0 }
        {
            line = $0
            if (mode == "load" && line ~ /(^|[[:space:]])(ldp|ldr)[[:space:]]+q[0-9]/) {
                sub(/\[.*/, "", line)
                while (match(line, /q[0-9]+/)) { n++; line = substr(line, RSTART + RLENGTH) }
            } else if (mode == "store" && line ~ /(^|[[:space:]])(stp|str)[[:space:]]+q[0-9]/) {
                sub(/\[.*/, "", line)
                while (match(line, /q[0-9]+/)) { n++; line = substr(line, RSTART + RLENGTH) }
            }
        }
        END { print n + 0 }
    ' "$file"
}

# Count destination GPRs (xN) on scalar load/store instructions.
count_x_regs() {
    mode=$1
    file=$2
    awk -v mode="$mode" '
        BEGIN { n = 0 }
        {
            line = $0
            if (mode == "load" && line ~ /(^|[[:space:]])(ldp|ldr)[[:space:]]+x[0-9]/) {
                sub(/\[.*/, "", line)
                while (match(line, /x[0-9]+/)) { n++; line = substr(line, RSTART + RLENGTH) }
            } else if (mode == "store" && line ~ /(^|[[:space:]])(stp|str)[[:space:]]+x[0-9]/) {
                sub(/\[.*/, "", line)
                while (match(line, /x[0-9]+/)) { n++; line = substr(line, RSTART + RLENGTH) }
            }
        }
        END { print n + 0 }
    ' "$file"
}

count_vector_any() {
    awk '
        BEGIN { n = 0 }
        {
            line = $0
            if (line ~ /(^|[[:space:]])q[0-9]+([,[:space:]]|$)/ ||
                line ~ /(^|[[:space:]])v[0-9]+(\.[0-9]+[a-z]*)?([,[:space:]]|$)/ ||
                line ~ /movi\.[0-9]+[a-z]/) {
                n++
            }
        }
        END { print n + 0 }
    ' "$1"
}

count_scale() {
    scale=$1
    file=$2
    awk -v scale="$scale" '
        BEGIN { n = 0 }
        {
            if (scale == "vector" && $0 ~ /eor/ && $0 ~ /(^|[[:space:]])v[0-9]+(\.[0-9]+[a-z]*)?([,[:space:]]|$)/) n++
            if (scale == "scalar" && $0 ~ /(^|[[:space:]])eor[[:space:]]+x[0-9]/) n++
        }
        END { print n + 0 }
    ' "$file"
}

count_calls() {
    awk 'BEGIN { n = 0 } $0 ~ /(^|[[:space:]])bl([[:space:]]|$)/ { n++ } END { print n + 0 }' "$1"
}

NEON_FOUND=0
ASM_FOUND=0

# --- NEON intrinsics backend --------------------------------------------------------
if [ -f "$WORK/memcat_read_neon.dis" ]; then
    NEON_FOUND=1
    for fn in read write copy; do
        file="$WORK/memcat_${fn}_neon.dis"
        if [ ! -f "$file" ]; then
            fail "memcat_${fn}_neon missing from binary"
            continue
        fi
        qload=$(count_q_regs load "$file")
        qstore=$(count_q_regs store "$file")
        vxor=$(count_scale vector "$file")
        calls=$(count_calls "$file")
        case "$fn" in
        read)
            [ "$qload" -ge 8 ] || fail "neon read: expected >= 8 vector load registers, got $qload"
            [ "$vxor" -ge 8 ] || fail "neon read: expected >= 8 vector XORs, got $vxor"
            [ "$qstore" -eq 0 ] || fail "neon read: unexpected vector stores ($qstore)"
            ;;
        write)
            [ "$qstore" -ge 8 ] || fail "neon write: expected >= 8 vector store registers, got $qstore"
            [ "$qload" -eq 0 ] || fail "neon write: unexpected vector loads ($qload)"
            ;;
        copy)
            [ "$qload" -ge 8 ] || fail "neon copy: expected >= 8 vector load registers, got $qload"
            [ "$qstore" -ge 8 ] || fail "neon copy: expected >= 8 vector store registers, got $qstore"
            ;;
        esac
        [ "$calls" -eq 0 ] || fail "neon $fn: unexpected call instructions ($calls)"
        printf 'ok   neon   %-5s  vector loads=%d stores=%d xor=%d calls=%d\n' \
            "$fn" "$qload" "$qstore" "$vxor" "$calls"
    done
else
    echo "skip neon backend (not compiled in)"
fi

# --- Scalar baseline ----------------------------------------------------------------
if [ -f "$WORK/memcat_read_scalar.dis" ]; then
    for fn in read write copy; do
        file="$WORK/memcat_${fn}_scalar.dis"
        if [ ! -f "$file" ]; then
            fail "memcat_${fn}_scalar missing from binary"
            continue
        fi
        xload=$(count_x_regs load "$file")
        xstore=$(count_x_regs store "$file")
        sxor=$(count_scale scalar "$file")
        vec=$(count_vector_any "$file")
        calls=$(count_calls "$file")
        case "$fn" in
        read)
            [ "$xload" -ge 8 ] || fail "scalar read: expected >= 8 scalar load registers, got $xload"
            [ "$sxor" -ge 8 ] || fail "scalar read: expected >= 8 scalar XORs, got $sxor"
            [ "$xstore" -eq 0 ] || fail "scalar read: unexpected scalar stores ($xstore)"
            ;;
        write)
            [ "$xstore" -ge 8 ] || fail "scalar write: expected >= 8 scalar store registers, got $xstore"
            [ "$xload" -eq 0 ] || fail "scalar write: unexpected scalar loads ($xload)"
            ;;
        copy)
            [ "$xload" -ge 8 ] || fail "scalar copy: expected >= 8 scalar load registers, got $xload"
            [ "$xstore" -ge 8 ] || fail "scalar copy: expected >= 8 scalar store registers, got $xstore"
            ;;
        esac
        [ "$vec" -eq 0 ] || fail "scalar $fn: found $vec vector instructions/registers (must be scalar)"
        [ "$calls" -eq 0 ] || fail "scalar $fn: unexpected call instructions ($calls)"
        printf 'ok   scalar %-5s  scalar loads=%d stores=%d xor=%d vector-insns=%d calls=%d\n' \
            "$fn" "$xload" "$xstore" "$sxor" "$vec" "$calls"
    done
else
    fail "scalar backend missing from binary"
fi

# --- Optional assembly backend ------------------------------------------------------
if [ -f "$WORK/memcat_read_asm.dis" ]; then
    ASM_FOUND=1
    for fn in read write copy; do
        file="$WORK/memcat_${fn}_asm.dis"
        if [ ! -f "$file" ]; then
            fail "memcat_${fn}_asm missing from binary"
            continue
        fi
        qload=$(count_q_regs load "$file")
        qstore=$(count_q_regs store "$file")
        vxor=$(count_scale vector "$file")
        calls=$(count_calls "$file")
        case "$fn" in
        read)
            [ "$qload" -ge 8 ] || fail "asm read: expected >= 8 vector load registers, got $qload"
            [ "$vxor" -ge 8 ] || fail "asm read: expected >= 8 vector XORs, got $vxor"
            [ "$qstore" -eq 0 ] || fail "asm read: unexpected vector stores ($qstore)"
            ;;
        write)
            [ "$qstore" -ge 8 ] || fail "asm write: expected >= 8 vector store registers, got $qstore"
            [ "$qload" -eq 0 ] || fail "asm write: unexpected vector loads ($qload)"
            ;;
        copy)
            [ "$qload" -ge 8 ] || fail "asm copy: expected >= 8 vector load registers, got $qload"
            [ "$qstore" -ge 8 ] || fail "asm copy: expected >= 8 vector store registers, got $qstore"
            ;;
        esac
        [ "$calls" -eq 0 ] || fail "asm $fn: unexpected call instructions ($calls)"
        printf 'ok   asm    %-5s  vector loads=%d stores=%d xor=%d calls=%d\n' \
            "$fn" "$qload" "$qstore" "$vxor" "$calls"
    done
else
    echo "skip asm backend (not built; configure with -DMEMCAT_ENABLE_ASM=ON)"
fi

if [ "$DUMP" = "--dump" ]; then
    for f in "$WORK"/memcat_*.dis; do
        [ -f "$f" ] || continue
        echo "===== $(basename "$f" .dis) ====="
        cat "$f"
    done
fi

if [ "$failures" -ne 0 ]; then
    echo "inspect_kernels: $failures check(s) failed" >&2
    exit 1
fi
echo "inspect_kernels: all compiled-in backends verified (NEON=$NEON_FOUND ASM=$ASM_FOUND)"
