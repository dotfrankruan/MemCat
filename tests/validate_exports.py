#!/usr/bin/env python3
"""Validate MemCat v1.1 JSON/CSV exports produced by tests/cli_tests.sh."""
import csv
import json
import math
import os
import statistics
import sys

GB_TO_GIB = 0.931322574615478515625


def approx(a, b, rel=1e-6, abs_tol=1e-9):
    return abs(a - b) <= max(abs_tol, rel * max(abs(a), abs(b)))


def load(directory, name):
    path = os.path.join(directory, name)
    with open(path, "r", encoding="utf-8") as handle:
        text = handle.read()
    assert text.lstrip().startswith("{"), f"{name}: JSON does not start with '{{'"
    return json.loads(text, parse_constant=reject_constant(name))


def reject_constant(name):
    """json.loads accepts NaN/Infinity by default; strict JSON does not."""

    def reject(token):
        raise AssertionError(f"{name}: invalid JSON constant {token!r}")

    return reject


def load_csv(directory, name):
    path = os.path.join(directory, name)
    with open(path, "r", newline="", encoding="utf-8") as handle:
        rows = list(csv.reader(handle))
    assert len(rows) >= 2, f"{name}: expected header and data rows"
    width = len(rows[0])
    for i, row in enumerate(rows[1:], 1):
        assert len(row) == width, f"{name}: row {i} has {len(row)} columns, expected {width}"
    assert len(set(rows[0])) == width, f"{name}: duplicate CSV column names"
    return rows[0], rows[1:]


def check_env(doc, name):
    env = doc["environment"]
    for key in ("arch", "os", "cpu_model", "compiler", "build_type", "timer"):
        assert isinstance(env[key], str) and env[key], f"{name}: empty environment.{key}"
    res = env["timer_resolution_ns"]
    assert res is None or (isinstance(res, int) and res >= 1), (
        f"{name}: bad environment.timer_resolution_ns {res!r}"
    )
    assert env["cores"]["logical"] >= 1
    assert env["page_size_bytes"] >= 1024
    assert env["cache"]["line_size_bytes"] >= 16
    assert isinstance(env["cache"]["summary"], str) and env["cache"]["summary"]
    assert doc["schema"] == "memcat.v1"
    assert doc["tool"]["name"] == "MemCat"
    assert doc["tool"]["version"] == "1.1.0"

    backends = env["backends"]
    assert len(backends) >= 10, f"{name}: expected 10 backends"
    names = [b["name"] for b in backends]
    for required in ("scalar", "neon", "asm", "sve", "sve2", "sse2", "avx2", "avx512", "rvv", "vsx",
                     "sse2-asm", "avx2-asm", "avx512-asm", "sve-asm", "sve2-asm", "rvv-asm",
                     "vsx-asm"):
        assert required in names, f"{name}: missing backend {required}"
    available = set()
    for b in backends:
        assert isinstance(b["compiled"], bool) and isinstance(b["runtime_supported"], bool)
        assert isinstance(b["available"], bool)
        assert b["available"] == (b["compiled"] and b["runtime_supported"]), b["name"]
        if b["available"]:
            available.add(b["name"])
            assert b["reason"] is None, b["name"]
        else:
            assert isinstance(b["reason"], str) and b["reason"], b["name"]
        if b["name"] in ("sve", "sve2", "rvv") and b["available"]:
            assert isinstance(b["vector_length_bytes"], int) and b["vector_length_bytes"] >= 8
    assert "scalar" in available
    assert env["default_backend"] in available
    return available


def check_stats(stats, name):
    assert stats["count"] >= 1
    assert stats["min"] <= stats["median"] + 1e-9 <= stats["max"] + 2e-9, name
    assert stats["min"] <= stats["mean"] + 1e-9 <= stats["max"] + 2e-9, name
    assert stats["min"] <= stats["max"] + 1e-12, name
    assert stats["stddev"] >= 0.0
    if stats["count"] == 1:
        assert stats["stddev"] == 0.0


def check_samples_vs_aggregate(doc, name):
    res = doc["results"]
    agg = res["aggregate"]
    samples = res["samples"]
    assert len(samples) == agg["gbps"]["count"], name
    raw = [s["aggregate_gbps"] for s in samples]
    assert approx(agg["gbps"]["median"], statistics.median(raw), rel=1e-8), name
    assert approx(agg["gbps"]["mean"], statistics.mean(raw), rel=1e-8), name
    assert approx(agg["gbps"]["min"], min(raw)), name
    assert approx(agg["gbps"]["max"], max(raw)), name
    for s in samples:
        assert s["total_bytes"] == sum(w["bytes"] for w in s["workers"]), name
        assert s["wall_elapsed_ns"] >= max(w["elapsed_ns"] for w in s["workers"]), name
        expected_gbps = s["total_bytes"] / s["wall_elapsed_ns"]
        assert approx(s["aggregate_gbps"], expected_gbps), name
        assert approx(s["aggregate_gibps"], expected_gbps * GB_TO_GIB), name
        assert approx(s["aggregate_bytes_per_sec"], expected_gbps * 1e9), name
    for key in ("median", "mean", "min", "max", "stddev"):
        assert approx(agg["gibps"][key], agg["gbps"][key] * GB_TO_GIB), name


def check_per_thread(doc, name):
    res = doc["results"]
    samples = res["samples"]
    for t, thread in enumerate(res["per_thread"]):
        assert thread["thread"] == t
        check_stats(thread["gbps"], f"{name} per_thread gbps")
        check_stats(thread["gibps"], f"{name} per_thread gibps")
        assert approx(thread["gibps"]["median"], thread["gbps"]["median"] * GB_TO_GIB)
        assert approx(thread["gibps"]["mean"], thread["gbps"]["mean"] * GB_TO_GIB)
        elapsed_ms = [s["workers"][t]["elapsed_ns"] / 1e6 for s in samples]
        gbps = [s["workers"][t]["bytes"] / s["workers"][t]["elapsed_ns"] for s in samples]
        elapsed = thread["elapsed_ms"]
        for key in ("median", "mean", "min", "max", "stddev"):
            assert key in elapsed, f"{name}: elapsed_ms.{key} missing"
        assert approx(elapsed["median"], statistics.median(elapsed_ms), rel=1e-8)
        assert approx(elapsed["mean"], statistics.mean(elapsed_ms), rel=1e-8)
        assert approx(elapsed["min"], min(elapsed_ms), rel=1e-8)
        assert approx(elapsed["max"], max(elapsed_ms), rel=1e-8)
        assert approx(thread["gbps"]["median"], statistics.median(gbps), rel=1e-8)
        assert approx(thread["gbps"]["mean"], statistics.mean(gbps), rel=1e-8)
        assert approx(thread["gbps"]["min"], min(gbps), rel=1e-8)
        assert approx(thread["gbps"]["max"], max(gbps), rel=1e-8)


def validate_all(directory):
    # --- read: fixed size, 2 threads, 2 repeats, scalar ---
    doc = load(directory, "read.json")
    check_env(doc, "read")
    assert doc["command"] == "read"
    cfg = doc["config"]
    assert cfg["benchmark"] == "read" and cfg["run_mode"] == "fixed transfer size"
    assert cfg["threads"] == 2 and cfg["kernel"] == "scalar"
    assert cfg["size_bytes_per_thread"] == 1048576
    assert cfg["inner_iterations"] == 1 and cfg["repeats"] == 2 and cfg["warmup"] == 1
    assert cfg["warmup_time_seconds"] == 0
    assert cfg["min_sample_duration_seconds"] == 0
    assert cfg["alignment_bytes"] == 64 and cfg["buffer_placement"] == "separate buffer per worker"
    assert "10^9" in cfg["units"]["bandwidth_decimal"]
    assert "2^30" in cfg["units"]["bandwidth_binary"]
    assert cfg["units"]["latency"] == "ns"
    assert cfg["duration_seconds"] is None
    res = doc["results"]
    assert res["bytes_per_worker_per_sample"] == 1048576
    assert res["bytes_per_worker_is_fixed"] is True
    assert res["allocated_bytes_total"] == 2 * 1048576
    assert len(res["per_thread"]) == 2
    for t, thread in enumerate(res["per_thread"]):
        assert thread["thread"] == t and thread["bytes_per_sample"] == 1048576
        assert thread["cpu"] is None
        assert thread["gbps"]["median"] > 0
    check_stats(res["aggregate"]["gbps"], "read aggregate")
    assert res["aggregate"]["gbps"]["count"] == 2
    check_samples_vs_aggregate(doc, "read")
    check_per_thread(doc, "read")
    for s in res["samples"]:
        assert s["total_bytes"] == 2 * 1048576
        for w in s["workers"]:
            assert w["bytes"] == 1048576
    header, rows = load_csv(directory, "read.csv")
    assert len(rows) == 4
    col = {name: i for i, name in enumerate(header)}
    for name in ("warmup_time_seconds", "min_sample_duration_seconds",
                 "thread_elapsed_ms_median", "thread_elapsed_ms_mean",
                 "thread_gbps_median", "thread_gbps_mean", "thread_gibps_median",
                 "thread_gibps_mean"):
        assert name in col, f"read.csv missing {name}"
    for row in rows:
        assert row[col["command"]] == "read"
        assert row[col["kernel"]] == "scalar"
        assert int(row[col["threads"]]) == 2
        assert int(row[col["total_bytes"]]) == 2 * 1048576
        assert float(row[col["warmup_time_seconds"]]) == 0.0
        assert float(row[col["min_sample_duration_seconds"]]) == 0.0
        gbps = float(row[col["aggregate_gbps"]])
        gibps = float(row[col["aggregate_gibps"]])
        assert approx(gibps, gbps * GB_TO_GIB)
        thread_gbps = int(row[col["thread_bytes"]]) / int(row[col["thread_elapsed_ns"]])
        assert approx(float(row[col["thread_gbps"]]), thread_gbps)
        t = int(row[col["thread"]])
        tr = res["per_thread"][t]
        assert approx(float(row[col["thread_gbps_median"]]), tr["gbps"]["median"])
        assert approx(float(row[col["thread_gbps_mean"]]), tr["gbps"]["mean"])
        assert approx(float(row[col["thread_elapsed_ms_median"]]), tr["elapsed_ms"]["median"])
        assert approx(float(row[col["thread_elapsed_ms_mean"]]), tr["elapsed_ms"]["mean"])

    # --- write: fixed duration ---
    doc = load(directory, "write_dur.json")
    check_env(doc, "write_dur")
    assert doc["command"] == "write"
    cfg = doc["config"]
    assert cfg["benchmark"] == "write" and cfg["run_mode"] == "fixed duration"
    assert approx(cfg["duration_seconds"], 0.02)
    assert cfg["duration_ns"] == 20000000
    assert cfg["min_sample_duration_seconds"] is None
    res = doc["results"]
    assert res["bytes_per_worker_is_fixed"] is False
    assert res["aggregate"]["gbps"]["count"] == 1
    for s in res["samples"]:
        assert s["total_bytes"] > 0
        for w in s["workers"]:
            assert w["elapsed_ns"] >= 20000000, w
            assert w["bytes"] > 0
    check_samples_vs_aggregate(doc, "write_dur")
    check_per_thread(doc, "write_dur")

    # --- copy: payload accounting, separate buffers ---
    doc = load(directory, "copy.json")
    check_env(doc, "copy")
    assert doc["command"] == "copy"
    cfg = doc["config"]
    assert cfg["benchmark"] == "copy" and cfg["threads"] == 2
    assert cfg["size_bytes_per_thread"] == 262144
    res = doc["results"]
    assert res["bytes_per_worker_per_sample"] == 262144
    assert res["allocated_bytes_total"] == 2 * 2 * 262144
    for s in res["samples"]:
        assert s["total_bytes"] == 2 * 262144
    check_samples_vs_aggregate(doc, "copy")

    # --- latency: fixed size ---
    doc = load(directory, "latency.json")
    check_env(doc, "latency")
    assert doc["command"] == "latency"
    cfg = doc["config"]
    assert cfg["stride_bytes"] == 64 and cfg["nodes"] == 1024
    assert cfg["passes"] == 2 and cfg["accesses_per_sample"] == 2048
    assert cfg["seed"] == "0x0000000000001234"
    assert cfg["run_mode"] == "fixed transfer size"
    assert cfg["warmup_time_seconds"] == 0
    assert cfg["min_sample_duration_seconds"] == 0
    assert cfg["qos"]["class"] == "default"
    assert cfg["cpu"] is None
    assert "requested" in cfg["affinity"] and "applied" in cfg["affinity"]
    res = doc["results"]
    assert res["latency_ns"]["count"] == 3
    vals = [s["latency_ns"] for s in res["samples"]]
    assert approx(res["latency_ns"]["median"], statistics.median(vals), rel=1e-9)
    assert approx(res["latency_ns"]["mean"], statistics.mean(vals), rel=1e-9)
    for s in res["samples"]:
        assert s["accesses"] == 2048
        assert approx(s["latency_ns"], s["elapsed_ns"] / 2048)
    assert approx(res["median_accesses_per_second"], 1e9 / res["latency_ns"]["median"], rel=1e-6)
    header, rows = load_csv(directory, "latency.csv")
    assert len(rows) == 3
    col = {name: i for i, name in enumerate(header)}
    for name in ("cpu", "qos", "qos_applied", "affinity_requested", "affinity_applied",
                 "warmup_time_seconds", "min_sample_duration_seconds"):
        assert name in col, f"latency.csv missing {name}"
    for row in rows:
        assert int(row[col["accesses"]]) == 2048
        assert approx(float(row[col["latency_ns"]]),
                      int(row[col["elapsed_ns"]]) / 2048.0)

    # --- latency: fixed duration ---
    doc = load(directory, "latency_dur.json")
    assert doc["config"]["run_mode"] == "fixed duration"
    assert doc["config"]["duration_ns"] == 20000000
    assert doc["config"]["min_sample_duration_seconds"] is None
    assert doc["results"]["latency_ns"]["count"] == 2
    for s in doc["results"]["samples"]:
        assert s["accesses"] > 0 and s["elapsed_ns"] >= 20000000
        assert approx(s["latency_ns"], s["elapsed_ns"] / s["accesses"])

    # --- latency: warm-up time + minimum sample duration floor ---
    doc = load(directory, "latency_tuned.json")
    cfg = doc["config"]
    assert approx(cfg["warmup_time_seconds"], 0.01)
    assert approx(cfg["min_sample_duration_seconds"], 0.0005)
    assert cfg["passes"] == 1 and cfg["accesses_per_sample"] == 1024
    for s in doc["results"]["samples"]:
        assert s["elapsed_ns"] >= 500000
        assert s["accesses"] >= 1024
        assert approx(s["latency_ns"], s["elapsed_ns"] / s["accesses"])

    # --- sweep: bandwidth ---
    doc = load(directory, "sweep.json")
    check_env(doc, "sweep")
    assert doc["command"] == "sweep"
    cfg = doc["config"]
    assert cfg["metric"] == "bandwidth" and cfg["mode"] == "read"
    assert cfg["min_size_bytes"] == 65536 and cfg["max_size_bytes"] == 524288
    assert cfg["threads"] == 1 and cfg["kernel"] == "scalar"
    assert cfg["timed_samples_per_point"] == 2 and cfg["warmup_samples_per_point"] == 1
    assert approx(cfg["warmup_time_seconds"], 0.01)
    assert approx(cfg["min_sample_duration_seconds"], 0.0002)
    assert cfg["min_sample_bytes_per_worker"] == 8 * 1024 * 1024
    assert cfg["min_sample_accesses"] == 0
    res = doc["results"]
    points = res["points"]
    assert [p["size_bytes"] for p in points] == [65536, 131072, 262144, 524288]
    assert [p["inner_iterations"] for p in points] == [128, 64, 32, 16]
    assert points[0]["change_pct_from_previous"] is None
    flagged = 0
    for p in points:
        check_stats(p["bandwidth_gbps"], "sweep bandwidth_gbps")
        check_stats(p["bandwidth_gibps"], "sweep bandwidth_gibps")
        assert p["latency_ns"] is None
        for key in ("median", "mean", "min", "max", "stddev"):
            assert approx(p["bandwidth_gibps"][key], p["bandwidth_gbps"][key] * GB_TO_GIB)
        assert len(p["raw_values"]) == 2
        assert approx(p["bandwidth_gbps"]["median"], statistics.median(p["raw_values"]), rel=1e-9)
        assert approx(p["bandwidth_gbps"]["mean"], statistics.mean(p["raw_values"]), rel=1e-9)
        if p["potential_boundary"]:
            flagged += 1
            assert p["change_pct_from_previous"] <= -cfg["bandwidth_drop_threshold_pct"] + 1e-9
    assert len(res["potential_boundaries"]) == flagged
    heuristic = res["transition_heuristic"]
    assert "not every transition" in heuristic["caveat"].lower()
    header, rows = load_csv(directory, "sweep.csv")
    assert len(rows) == 4
    col = {name: i for i, name in enumerate(header)}
    for row, p in zip(rows, points):
        assert int(row[col["size_bytes"]]) == p["size_bytes"]
        assert approx(float(row[col["median_gbps"]]), p["bandwidth_gbps"]["median"], rel=1e-6)
        assert approx(float(row[col["mean_gbps"]]), p["bandwidth_gbps"]["mean"], rel=1e-6)
        assert approx(float(row[col["median_gibps"]]), p["bandwidth_gibps"]["median"], rel=1e-6)
        assert approx(float(row[col["mean_gibps"]]), p["bandwidth_gibps"]["mean"], rel=1e-6)
        assert row[col["median_latency_ns"]] == ""
        assert row[col["mean_latency_ns"]] == ""
        assert approx(float(row[col["warmup_time_seconds"]]), 0.01)
        assert approx(float(row[col["min_sample_duration_seconds"]]), 0.0002)
        assert int(row[col["min_sample_bytes"]]) == 8 * 1024 * 1024
        assert row[col["potential_boundary"]] == ("1" if p["potential_boundary"] else "0")

    # --- sweep: latency ---
    doc = load(directory, "sweep_lat.json")
    cfg = doc["config"]
    assert cfg["metric"] == "latency" and cfg["mode"] == "latency"
    assert cfg["stride_bytes"] == 64 and cfg["passes_configured"] == 1
    assert approx(cfg["warmup_time_seconds"], 0.01)
    assert approx(cfg["min_sample_duration_seconds"], 0.0001)
    assert cfg["min_sample_accesses"] == 262144
    assert cfg["min_sample_bytes_per_worker"] == 0
    res = doc["results"]
    points = res["points"]
    assert [p["size_bytes"] for p in points] == [4096, 8192, 16384]
    assert [p["inner_iterations"] for p in points] == [4096, 2048, 1024]
    for p in points:
        assert p["bandwidth_gbps"] is None and p["bandwidth_gibps"] is None
        check_stats(p["latency_ns"], "sweep_lat point")
        assert approx(p["latency_ns"]["median"], statistics.median(p["raw_values"]), rel=1e-9)
        assert approx(p["latency_ns"]["mean"], statistics.mean(p["raw_values"]), rel=1e-9)
    header, rows = load_csv(directory, "sweep_lat.csv")
    assert len(rows) == 3
    col = {name: i for i, name in enumerate(header)}
    for row, p in zip(rows, points):
        assert row[col["median_gbps"]] == ""
        assert row[col["mean_gbps"]] == ""
        assert approx(float(row[col["median_latency_ns"]]), p["latency_ns"]["median"], rel=1e-6)
        assert approx(float(row[col["mean_latency_ns"]]), p["latency_ns"]["mean"], rel=1e-6)
        assert int(row[col["min_sample_accesses"]]) == 262144
        assert int(row[col["min_sample_bytes"]]) == 0

    # --- scale: with baseline ---
    doc = load(directory, "scale.json")
    check_env(doc, "scale")
    assert doc["command"] == "scale"
    cfg = doc["config"]
    assert cfg["mode"] == "read" and cfg["thread_counts"] == [1, 2, 4]
    assert cfg["size_bytes_per_thread"] == 131072
    assert approx(cfg["warmup_time_seconds"], 0.005)
    res = doc["results"]
    assert res["baseline_threads"] == 1
    runs = res["runs"]
    assert [r["threads"] for r in runs] == [1, 2, 4]
    base = runs[0]["aggregate"]["gbps"]["median"]
    for r in runs:
        assert r["has_baseline"] is True
        assert approx(r["speedup"], r["aggregate"]["gbps"]["median"] / base)
        assert approx(r["efficiency_pct"], r["speedup"] / r["threads"] * 100.0)
        assert len(r["per_thread"]) == r["threads"]
        summary = r["per_thread_summary"]
        per_thread_medians = [t["gbps"]["median"] for t in r["per_thread"]]
        assert approx(summary["median_gbps"], statistics.median(per_thread_medians), rel=1e-9)
        assert summary["min_gbps"] <= summary["median_gbps"] + 1e-9 <= summary["max_gbps"] + 2e-9
        assert approx(summary["median_gibps"], summary["median_gbps"] * GB_TO_GIB)
        assert len(r["samples"]) == 1
        assert approx(r["aggregate"]["gibps"]["median"],
                      r["aggregate"]["gbps"]["median"] * GB_TO_GIB)
        assert "mean" in r["per_thread"][0]["elapsed_ms"]
    assert runs[0]["speedup"] == 1.0
    assert runs[0]["efficiency_pct"] == 100.0
    header, rows = load_csv(directory, "scale.csv")
    assert len(rows) == 3
    col = {name: i for i, name in enumerate(header)}
    assert "warmup_time_seconds" in col
    for row, r in zip(rows, runs):
        assert int(row[col["threads"]]) == r["threads"]
        assert approx(float(row[col["aggregate_gbps"]]), r["aggregate"]["gbps"]["median"], rel=1e-6)
        assert approx(float(row[col["speedup"]]), r["speedup"], rel=1e-6)
        assert approx(float(row[col["warmup_time_seconds"]]), 0.005)

    # --- scale: without a 1-thread baseline (copy payload accounting) ---
    doc = load(directory, "scale_nobase.json")
    cfg = doc["config"]
    assert cfg["mode"] == "copy" and cfg["thread_counts"] == [2, 4]
    res = doc["results"]
    assert res["baseline_threads"] is None
    for r in res["runs"]:
        assert r["speedup"] is None and r["efficiency_pct"] is None
        assert r["has_baseline"] is False
        assert r["allocated_bytes_total"] == r["threads"] * 2 * 65536

    # --- compare ---
    def check_compare(name, expected_mode, repeats, threads):
        doc = load(directory, name)
        available = check_env(doc, name)
        assert doc["command"] == "compare"
        cfg = doc["config"]
        assert cfg["benchmark"] == "compare" and cfg["mode"] == expected_mode
        assert cfg["threads"] == threads and cfg["repeats"] == repeats
        assert approx(cfg["warmup_time_seconds"], 0.005 if name == "compare.json" else 0.002)
        res = doc["results"]
        assert res["scalar_baseline"] == "scalar"
        entries = res["entries"]
        assert len(entries) >= 10
        assert res["executed_kernel_count"] == sum(1 for e in entries if e["executed"])
        executed_names = {e["kernel"] for e in entries if e["executed"]}
        assert executed_names == available, f"{name}: executed {executed_names} != available {available}"
        scalar = next(e for e in entries if e["kernel"] == "scalar")
        assert scalar["executed"] and scalar["speedup_vs_scalar"] == 1.0
        base = res["scalar_median_gbps"]
        assert approx(base, scalar["aggregate"]["gbps"]["median"])
        for e in entries:
            if e["executed"]:
                assert e["available"] and e["skip_reason"] is None
                assert e["aggregate"]["gbps"]["count"] == repeats
                assert e["checksum_matches_scalar"] is True
                assert approx(e["speedup_vs_scalar"],
                              e["aggregate"]["gbps"]["median"] / base)
                assert approx(e["median_gbps"], e["aggregate"]["gbps"]["median"])
                assert len(e["per_thread"]) == threads
                assert "mean" in e["per_thread"][0]["elapsed_ms"]
                # checksum consistency with scalar
                assert e["checksum"] == scalar["checksum"]
                if expected_mode == "read":
                    # The read sink of non-zero data must not cancel to zero
                    # (compare.json uses repeats=2, an even pass count).
                    assert int(e["checksum"], 16) != 0, f"{name}: zero read checksum"
            else:
                assert not e["available"]
                assert isinstance(e["skip_reason"], str) and e["skip_reason"]
                assert e["aggregate"] is None and e["samples"] is None
                assert e["speedup_vs_scalar"] is None
        header, rows = load_csv(directory, "compare.csv" if name == "compare.json" else "compare_copy.csv")
        col = {n: i for i, n in enumerate(header)}
        skipped = sum(1 for e in entries if not e["executed"])
        expected_rows = sum(e["aggregate"]["gbps"]["count"] * threads
                            for e in entries if e["executed"]) + skipped
        assert len(rows) == expected_rows, f"{name}: CSV rows {len(rows)} != {expected_rows}"
        for row in rows:
            if row[col["executed"]] == "0":
                assert row[col["skip_reason"]] != ""
                assert row[col["aggregate_gbps"]] == ""
            else:
                assert row[col["executed"]] == "1"
                assert row[col["checksum_matches_scalar"]] == "1"
                gbps = float(row[col["aggregate_gbps"]])
                assert approx(float(row[col["aggregate_gibps"]]), gbps * GB_TO_GIB)

    check_compare("compare.json", "read", 2, 1)
    check_compare("compare_copy.json", "copy", 1, 1)

    # --- info and stdout modes ---
    for name in ("info.json", "info_stdout.json"):
        doc = load(directory, name)
        check_env(doc, name)
        assert doc["command"] == "info"
        assert doc["results"]["default_backend"] == doc["environment"]["default_backend"]
        assert len(doc["results"]["notes"]) >= 3
    doc = load(directory, "read_stdout.json")
    assert doc["command"] == "read" and doc["results"]["aggregate"]["gbps"]["count"] == 1
    header, rows = load_csv(directory, "read_stdout.csv")
    assert header[0] == "tool_version" and len(rows) == 1
    assert "thread_gbps_mean" in header and "warmup_time_seconds" in header

    print("validate_exports: all checks passed")


if __name__ == "__main__":
    validate_all(sys.argv[1])
