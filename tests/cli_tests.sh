#!/bin/sh
# End-to-end CLI tests for MemCat.  Usage: cli_tests.sh <memcat> <validate_exports.py>
set -eu

BIN=${1:?usage: cli_tests.sh <memcat-binary> <validate_exports.py>}
VALIDATOR=${2:?usage: cli_tests.sh <memcat-binary> <validate_exports.py>}

TMPBASE=${TMPDIR:-/tmp}
TMP=$(mktemp -d "${TMPBASE%/}/memcat-cli.XXXXXX")
trap 'rm -rf "$TMP"' EXIT

fail() {
    echo "FAIL: $*" >&2
    exit 1
}

# expect_exit <code> <description> <command...>: the command must exit with
# <code> and print an error message on stderr.
expect_exit() {
    want=$1
    desc=$2
    shift 2
    rc=0
    "$@" >"$TMP/out" 2>"$TMP/err" || rc=$?
    [ "$rc" -eq "$want" ] || fail "$desc: expected exit $want, got $rc"
    [ -s "$TMP/err" ] || fail "$desc: expected an error message on stderr"
}

# Usage errors exit 2; runtime errors (allocation, I/O, OS calls) exit 1.
expect_fail() {
    desc=$1
    shift
    expect_exit 2 "$desc" "$@"
}

expect_runtime_fail() {
    desc=$1
    shift
    expect_exit 1 "$desc" "$@"
}

# --- version / help -----------------------------------------------------------------
"$BIN" --version | grep -q "MemCat 1.1.0" || fail "--version"
"$BIN" --help | grep -q "Usage:" || fail "--help usage"
"$BIN" --help | grep -q "memcat scale --size" || fail "--help examples"
"$BIN" --help | grep -q "memcat compare" || fail "--help compare"
"$BIN" --help | grep -q "sve2" || fail "--help backends"
"$BIN" help compare | grep -q "Help for command 'compare'" || fail "help compare"
"$BIN" help read | grep -q "Help for command 'read'" || fail "help read"
"$BIN" read --help | grep -q "Help for command 'read'" || fail "read --help"
"$BIN" read --help=1 >/dev/null 2>&1 && fail "read --help=1 should fail"

# --- usage errors -------------------------------------------------------------------
expect_fail "no arguments" "$BIN"
expect_fail "unknown command" "$BIN" frobnicate
expect_fail "unknown option" "$BIN" read --nonsense
expect_fail "positional argument" "$BIN" read 64M
expect_fail "bad size" "$BIN" read --size 12X
expect_fail "fractional byte size" "$BIN" read --size 1.2K
expect_fail "threads zero" "$BIN" read --threads 0
expect_fail "threads too large" "$BIN" read --threads 99999
expect_fail "bad align" "$BIN" read --align 24
expect_fail "bad duration" "$BIN" read --duration 0
expect_fail "negative duration" "$BIN" read --duration=-1
expect_fail "bad kernel" "$BIN" read --kernel avx
expect_fail "shared write" "$BIN" write --size 64K --shared-buffer
expect_fail "both stdout exports" "$BIN" read --size 64K --json - --csv -
expect_fail "same export file" "$BIN" read --size 64K --json "$TMP/same" --csv "$TMP/same"
expect_fail "latency threads" "$BIN" latency --size 64K --threads 2
expect_fail "latency shared" "$BIN" latency --size 64K --shared-buffer
expect_fail "latency kernel" "$BIN" latency --size 64K --kernel neon
expect_fail "latency align" "$BIN" latency --size 64K --align 64
expect_fail "sweep size" "$BIN" sweep --size 1M
expect_fail "sweep duration" "$BIN" sweep --min 4K --max 8K --duration 1
expect_fail "sweep factor 1" "$BIN" sweep --min 4K --max 8K --factor 1.0
expect_fail "sweep reversed range" "$BIN" sweep --min 8K --max 4K
expect_fail "sweep threads list" "$BIN" sweep --min 4K --max 8K --threads 1,2
expect_fail "latency sweep threads" "$BIN" sweep --mode latency --min 4K --max 8K --threads 2
expect_fail "latency sweep shared" "$BIN" sweep --mode latency --min 4K --max 8K --shared-buffer
expect_fail "scale latency mode" "$BIN" scale --mode latency --threads 1,2
expect_fail "scale bad threads" "$BIN" scale --threads 0,2
expect_fail "scale empty threads" "$BIN" scale --threads 2,
expect_fail "read sweep option" "$BIN" read --min 4K
expect_fail "read latency option" "$BIN" read --stride 64
expect_fail "info benchmark option" "$BIN" info --size 1M
expect_fail "info csv" "$BIN" info --csv "$TMP/i.csv"
expect_fail "missing value" "$BIN" read --size
expect_fail "bad units" "$BIN" read --units mb
expect_fail "bad qos" "$BIN" read --qos realtime
expect_fail "read sample option" "$BIN" read --min-sample-bytes 1M
expect_fail "read sample-time" "$BIN" read --sample-time 0.1
expect_fail "latency sweep option" "$BIN" latency --min-sample-bytes 1M
expect_fail "negative warmup time" "$BIN" read --warmup-time=-0.1
expect_fail "warmup time too large" "$BIN" read --warmup-time 4000
expect_fail "compare kernel" "$BIN" compare --kernel neon
expect_fail "compare stride" "$BIN" compare --stride 64
expect_fail "compare latency mode" "$BIN" compare --mode latency
expect_fail "scale sample option" "$BIN" scale --sample-time 0.1
expect_fail "sweep min-sample-bytes latency" "$BIN" sweep --mode latency --min 4K --max 8K --min-sample-bytes 1M
expect_fail "sweep min-sample-accesses bandwidth" "$BIN" sweep --min 4K --max 8K --min-sample-accesses 1000
expect_fail "sweep bad sample-time" "$BIN" sweep --min 4K --max 8K --sample-time=-1

expect_fail "help unknown topic" "$BIN" help bogus
expect_fail "misaligned latency stride" "$BIN" latency --size 4K --stride 12
expect_fail "misaligned sweep stride" "$BIN" sweep --mode latency --min 4K --max 8K --stride 12
expect_fail "sweep passes limit" "$BIN" sweep --mode latency --min 64 --max 128 --stride 64 \
    --min-sample-accesses 2000000000
grep -q "min-sample-accesses" "$TMP/err" || fail "sweep passes limit message"
expect_fail "seed without hex digits" "$BIN" latency --size 64K --seed 0x

# --- output file safety -------------------------------------------------------------
# A failed command must leave an existing report untouched and no temp files.
echo precious >"$TMP/keep.json"
echo precious >"$TMP/keep.csv"
expect_fail "usage error keeps json" "$BIN" read --json "$TMP/keep.json" --mode read
expect_fail "usage error keeps csv" "$BIN" read --csv "$TMP/keep.csv" --align 3
expect_runtime_fail "runtime error keeps json" "$BIN" read --size 4K --json "$TMP/keep.json" \
    --csv "$TMP/no-such-dir/out.csv"
[ "$(cat "$TMP/keep.json")" = precious ] || fail "existing JSON report was modified"
[ "$(cat "$TMP/keep.csv")" = precious ] || fail "existing CSV report was modified"
ls "$TMP" | grep -q "memcat-tmp" && fail "temporary export file left behind"
# Aliased paths to the same file are rejected.
expect_fail "aliased export paths" "$BIN" read --size 4K --json "$TMP/alias.json" \
    --csv "$TMP/./alias.json"
if ln "$TMP/keep.json" "$TMP/keep-link.json" 2>/dev/null; then
    expect_fail "hard-linked export paths" "$BIN" read --size 4K --json "$TMP/keep.json" \
        --csv "$TMP/keep-link.json"
fi
# A read-only report is not replaced (unless running as root).
if [ "$(id -u 2>/dev/null || echo 0)" != 0 ]; then
    echo readonly >"$TMP/ro.json"
    chmod 444 "$TMP/ro.json"
    expect_runtime_fail "read-only report" "$BIN" read --size 4K --json "$TMP/ro.json"
    [ "$(cat "$TMP/ro.json")" = readonly ] || fail "read-only report was replaced"
    chmod 644 "$TMP/ro.json"
fi
# A successful run replaces the existing report.
"$BIN" read --size 64K --warmup 0 --json "$TMP/keep.json" >/dev/null 2>&1 ||
    fail "overwrite existing report"
grep -q '"command": "read"' "$TMP/keep.json" || fail "report not replaced"
ls "$TMP" | grep -q "memcat-tmp" && fail "temporary export file left behind after success"
# Write errors on stdout are reported (Linux/FreeBSD provide /dev/full).
if [ -w /dev/full ]; then
    expect_runtime_fail "info to full device" sh -c '"$1" info >/dev/full' sh "$BIN"
    expect_runtime_fail "help to full device" sh -c '"$1" --help >/dev/full' sh "$BIN"
    expect_runtime_fail "table to full device" sh -c '"$1" read --size 64K >/dev/full' sh "$BIN"
    expect_runtime_fail "json to full device" "$BIN" read --size 64K --json /dev/full
fi

# --- option parsing edge cases ------------------------------------------------------
# --seed is decimal unless prefixed with 0x; a leading zero is not octal.
"$BIN" latency --size 64K --warmup 0 --seed 010 --json - 2>/dev/null |
    grep -q '"seed": "0x000000000000000a"' || fail "decimal seed with leading zero"
"$BIN" latency --size 64K --warmup 0 --seed 0x10 --json - 2>/dev/null |
    grep -q '"seed": "0x0000000000000010"' || fail "hex seed"
# Repeated options: the last value wins; --opt=value is equivalent to --opt value.
"$BIN" read --size 4K --size=64K --warmup=0 --repeats=2 --json="$TMP/dup.json" \
    >/dev/null 2>&1 || fail "repeated and inline options"
grep -q '"size_bytes_per_thread": 65536' "$TMP/dup.json" || fail "last --size should win"
grep -q '"repeats": 2' "$TMP/dup.json" || fail "inline --repeats"
# Very short samples produce a timer-resolution warning.
"$BIN" read --size 64 --warmup 0 >/dev/null 2>"$TMP/short.err" || fail "tiny read"
grep -q "shortest timed sample" "$TMP/short.err" || fail "short sample warning"

# --- successful runs with exports ----------------------------------------------------
"$BIN" read --size 1M --threads 2 --repeats 2 --warmup 1 --kernel scalar --align 64 \
    --json "$TMP/read.json" --csv "$TMP/read.csv" >"$TMP/read.txt"
grep -q "Aggregate throughput" "$TMP/read.txt" || fail "read table aggregate"
grep -q "GB/s" "$TMP/read.txt" || fail "read table GB/s"
grep -q "GiB/s" "$TMP/read.txt" || fail "read table GiB/s"
grep -q "Per-thread performance" "$TMP/read.txt" || fail "read table per-thread"
grep -q "Per-sample results" "$TMP/read.txt" || fail "read table per-sample"
grep -q "effective application bandwidth" "$TMP/read.txt" || fail "read table DRAM note"
grep -q "CLOCK_MONOTONIC" "$TMP/read.txt" || fail "read table timer"
grep -q "Elapsed mean" "$TMP/read.txt" || fail "read table elapsed mean"
grep -q "GB/s mean" "$TMP/read.txt" || fail "read table throughput mean"
grep -q "Mean" "$TMP/read.txt" || fail "read table aggregate mean"
[ -s "$TMP/read.json" ] && [ -s "$TMP/read.csv" ] || fail "read exports missing"

"$BIN" read --size 1M --threads 2 --repeats 2 --warmup 1 --kernel scalar --units gib \
    >"$TMP/read_gib.txt"
grep -q "GB/s" "$TMP/read_gib.txt" && grep -q "GiB/s" "$TMP/read_gib.txt" || fail "units gib table"

"$BIN" write --size 128K --threads 2 --duration 0.02 --repeats 1 --warmup 0 --kernel auto \
    --json "$TMP/write_dur.json" >"$TMP/write.txt"
grep -q "fixed duration" "$TMP/write.txt" || fail "write duration table"

"$BIN" copy --size 256K --threads 2 --repeats 2 --warmup 0 --kernel auto \
    --json "$TMP/copy.json" >"$TMP/copy.txt"
grep -q "copy benchmark" "$TMP/copy.txt" || fail "copy table"

"$BIN" latency --size 64K --stride 64 --passes 2 --warmup 0 --repeats 3 --seed 0x1234 \
    --json "$TMP/latency.json" --csv "$TMP/latency.csv" >"$TMP/lat.txt"
grep -q "Latency summary" "$TMP/lat.txt" || fail "latency table summary"
grep -q "Latency (ns)" "$TMP/lat.txt" || fail "latency table ns"

"$BIN" latency --size 64K --stride 64 --passes 1 --warmup 0 --repeats 2 --duration 0.02 \
    --json "$TMP/latency_dur.json" >"$TMP/latdur.txt"

"$BIN" latency --size 64K --stride 64 --passes 1 --warmup 0 --repeats 1 \
    --warmup-time 0.01 --sample-time 0.0005 --json "$TMP/latency_tuned.json" >"$TMP/lattuned.txt"
grep -q "Sample time floor" "$TMP/lattuned.txt" || fail "latency sample time floor table"
grep -q "Warm-up time" "$TMP/lattuned.txt" || fail "latency warm-up time table"

"$BIN" sweep --min 64K --max 512K --factor 2 --repeats 2 --warmup 1 --kernel scalar \
    --min-sample-bytes 8M --sample-time 0.0002 --warmup-time 0.01 \
    --json "$TMP/sweep.json" --csv "$TMP/sweep.csv" >"$TMP/sweep.txt"
grep -q "working-set sweep" "$TMP/sweep.txt" || fail "sweep table title"
grep -q "Potential transitions" "$TMP/sweep.txt" || fail "sweep transitions section"
grep -q "NOT proof of a specific cache level" "$TMP/sweep.txt" || fail "sweep caveat"
grep -q "Sample time floor" "$TMP/sweep.txt" || fail "sweep sample time floor"
grep -q "Warm-up time" "$TMP/sweep.txt" || fail "sweep warm-up time"
grep -q "Mean" "$TMP/sweep.txt" || fail "sweep mean column"

"$BIN" sweep --mode latency --min 4K --max 16K --factor 2 --stride 64 --passes 1 \
    --repeats 1 --warmup 0 --min-sample-accesses 262144 --sample-time 0.0001 --warmup-time 0.01 \
    --json "$TMP/sweep_lat.json" --csv "$TMP/sweep_lat.csv" >"$TMP/sweeplat.txt"
grep -q "working-set sweep (latency)" "$TMP/sweeplat.txt" || fail "latency sweep table"

"$BIN" scale --size 128K --threads 4,1,2,2 --repeats 1 --warmup 0 --kernel scalar \
    --warmup-time 0.005 --json "$TMP/scale.json" --csv "$TMP/scale.csv" >"$TMP/scale.txt"
grep -q "thread scaling (read)" "$TMP/scale.txt" || fail "scale table title"
grep -q "Speedup" "$TMP/scale.txt" || fail "scale table speedup"
grep -q "Efficiency" "$TMP/scale.txt" || fail "scale table efficiency"

"$BIN" scale --mode copy --size 64K --threads 2,4 --repeats 1 --warmup 0 --kernel scalar \
    --json "$TMP/scale_nobase.json" >"$TMP/scale_nobase.txt"
grep -q "no 1-thread run" "$TMP/scale_nobase.txt" || fail "scale no-baseline note"

"$BIN" compare --mode read --size 256K --threads 1 --warmup 0 --repeats 2 \
    --warmup-time 0.005 --json "$TMP/compare.json" --csv "$TMP/compare.csv" \
    >"$TMP/compare.txt"
grep -q "backend comparison (read)" "$TMP/compare.txt" || fail "compare table title"
grep -q "Speedup" "$TMP/compare.txt" || fail "compare speedup"
grep -q "Unavailable backends" "$TMP/compare.txt" || fail "compare skipped section"
grep -q "scalar" "$TMP/compare.txt" || fail "compare scalar row"

"$BIN" compare --mode copy --size 128K --repeats 1 --warmup 0 --warmup-time 0.002 \
    --json "$TMP/compare_copy.json" --csv "$TMP/compare_copy.csv" >"$TMP/compare_copy.txt"

"$BIN" info --json "$TMP/info.json" >"$TMP/info.txt"
grep -q "Cache (OS-reported)" "$TMP/info.txt" || fail "info cache"
grep -q "Compiler:" "$TMP/info.txt" || fail "info compiler"
grep -q "Backend availability" "$TMP/info.txt" || fail "info backends"
grep -q "Default backend selected by --kernel auto" "$TMP/info.txt" || fail "info default backend"
"$BIN" info --json - >"$TMP/info_stdout.json"

# Explicitly requested unsupported/uncompiled backends must be rejected with a reason.
if command -v python3 >/dev/null 2>&1; then
    UNAVAIL=$(python3 - "$TMP/info.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
for b in d["environment"]["backends"]:
    if not b["available"]:
        print(b["name"])
        break
PY
)
    if [ -n "$UNAVAIL" ]; then
        expect_fail "unsupported kernel $UNAVAIL" "$BIN" read --size 64K --warmup 0 --repeats 1 --kernel "$UNAVAIL"
        grep -q "not available" "$TMP/err" || fail "unsupported kernel should explain why"
    fi
fi

# stdout export modes suppress the human table
"$BIN" read --size 1M --kernel scalar --warmup 0 --repeats 1 --json - >"$TMP/read_stdout.json"
"$BIN" read --size 1M --kernel scalar --warmup 0 --repeats 1 --csv - >"$TMP/read_stdout.csv"
head -c 1 "$TMP/read_stdout.json" | grep -q '{' || fail "json stdout prefix"
head -c 12 "$TMP/read_stdout.csv" | grep -q 'tool_version' || fail "csv stdout prefix"

# --- optional asm backend -----------------------------------------------------------
if "$BIN" read --size 64K --kernel asm --warmup 0 --repeats 1 --json "$TMP/asm.json" \
    >"$TMP/asm.txt" 2>"$TMP/asm.err"; then
    grep -q '"kernel": "asm"' "$TMP/asm.json" || fail "asm kernel name in JSON"
else
    grep -q "not available" "$TMP/asm.err" || fail "asm failure should explain unavailability"
fi

# --- platform-specific behavior -----------------------------------------------------
OSNAME=$(uname -s)
if [ "$OSNAME" = "Darwin" ]; then
    "$BIN" read --size 64K --warmup 0 --repeats 1 --kernel scalar --qos utility \
        --json "$TMP/qos.json" >"$TMP/qos.txt"
    "$BIN" latency --size 64K --stride 64 --passes 1 --warmup 0 --repeats 1 --qos utility \
        --json "$TMP/latency_qos.json" >"$TMP/latency_qos.txt"
    grep -q "applied on the benchmark thread" "$TMP/latency_qos.txt" || fail "latency qos table"
    "$BIN" read --size 64K --warmup 0 --repeats 1 --kernel scalar --affinity 0-3 \
        --json "$TMP/aff.json" >"$TMP/aff.txt" 2>"$TMP/aff.err"
    grep -q "not supported on macOS" "$TMP/aff.err" || fail "macOS affinity warning"
    if command -v python3 >/dev/null 2>&1; then
        python3 - "$TMP" <<'PY'
import json, os, sys
d = sys.argv[1]
q = json.load(open(os.path.join(d, "qos.json")))
assert q["config"]["qos"]["class"] == "utility"
assert q["config"]["qos"]["applied"] is True
a = json.load(open(os.path.join(d, "aff.json")))
assert a["config"]["affinity"]["requested"] is False
assert a["config"]["affinity"]["applied"] is False
assert "not supported on macOS" in a["config"]["affinity"]["note"]
assert a["results"]["per_thread"][0]["cpu"] is None
lq = json.load(open(os.path.join(d, "latency_qos.json")))
assert lq["config"]["qos"]["class"] == "utility"
assert lq["config"]["qos"]["applied"] is True
assert lq["config"]["cpu"] is None
PY
    fi
else
    expect_fail "linux qos" "$BIN" read --size 64K --qos utility
    if command -v python3 >/dev/null 2>&1; then
        CPU=$(python3 -c 'import os; c=sorted(os.sched_getaffinity(0)); print(c[0] if c else "")')
        if [ -n "$CPU" ]; then
            "$BIN" read --size 64K --warmup 0 --repeats 1 --kernel scalar --affinity "$CPU" \
                --json "$TMP/aff.json" >"$TMP/aff.txt"
            "$BIN" latency --size 64K --stride 64 --passes 1 --warmup 0 --repeats 1 \
                --affinity "$CPU" --json "$TMP/latency_aff.json" >"$TMP/latency_aff.txt"
            python3 - "$TMP" "$CPU" <<'PY'
import json, os, sys
d, cpu = sys.argv[1], int(sys.argv[2])
a = json.load(open(os.path.join(d, "aff.json")))
assert a["config"]["affinity"]["requested"] is True
assert a["config"]["affinity"]["applied"] is True
assert a["config"]["affinity"]["cpus"] == [cpu]
assert a["results"]["per_thread"][0]["cpu"] == cpu
la = json.load(open(os.path.join(d, "latency_aff.json")))
assert la["config"]["affinity"]["applied"] is True
assert la["config"]["cpu"] == cpu
PY
        fi
    fi
fi

# --- export validation --------------------------------------------------------------
if command -v python3 >/dev/null 2>&1; then
    python3 "$VALIDATOR" "$TMP"
else
    echo "python3 not found; skipping JSON/CSV deep validation"
fi

echo "cli_tests: all checks passed"
