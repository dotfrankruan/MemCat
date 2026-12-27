#!/usr/bin/env python3
"""Validate MemCat JSON/CSV exports produced by tests/cli_tests.sh."""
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
    return json.loads(text)


def load_csv(directory, name):
    path = os.path.join(directory, name)
    with open(path, "r", newline="", encoding="utf-8") as handle:
        rows = list(csv.reader(handle))
    assert len(rows) >= 2, f"{name}: expected header and data rows"
    width = len(rows[0])
    for i, row in enumerate(rows[1:], 1):
        assert len(row) == width, f"{name}: row {i} has {len(row)} columns, expected {width}"
    return rows[0], rows[1:]


def check_env(doc, name):
    env = doc["environment"]
    for key in ("arch", "os", "cpu_model", "compiler", "build_type", "timer"):
        assert isinstance(env[key], str) and env[key], f"{name}: empty environment.{key}"
    assert env["cores"]["logical"] >= 1
    assert env["page_size_bytes"] >= 1024
    assert env["cache"]["line_size_bytes"] >= 16
    assert isinstance(env["cache"]["summary"], str) and env["cache"]["summary"]
    assert doc["schema"] == "memcat.v1"
    assert doc["tool"]["name"] == "MemCat"


def check_stats(stats, name):
    assert stats["count"] >= 1
    assert stats["min"] <= stats["median"] + 1e-9 <= stats["max"] + 2e-9, name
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
    assert approx(agg["gbps"]["median"], statistics.median(raw), rel=1e-9), name
    assert approx(agg["gbps"]["min"], min(raw)), name
    assert approx(agg["gbps"]["max"], max(raw)), name
    for s in samples:
        assert s["total_bytes"] == sum(w["bytes"] for w in s["workers"]), name
        assert s["wall_elapsed_ns"] >= max(w["elapsed_ns"] for w in s["workers"]), name
        expected_gbps = s["total_bytes"] / s["wall_elapsed_ns"]
        assert approx(s["aggregate_gbps"], expected_gbps), name
        assert approx(s["aggregate_gibps"], expected_gbps * GB_TO_GIB), name
        assert approx(s["aggregate_bytes_per_sec"], expected_gbps * 1e9), name
    for key in ("gbps", "gibps"):
        assert approx(agg["gibps"]["median"], agg["gbps"]["median"] * GB_TO_GIB), name
        assert approx(agg["gibps"]["stddev"], agg["gbps"]["stddev"] * GB_TO_GIB), name


def validate_all(directory):
    # --- read: fixed size, 2 threads, 2 repeats, separate buffers, scalar kernel ---
    doc = load(directory, "read.json")
    check_env(doc, "read")
    assert doc["command"] == "read"
    cfg = doc["config"]
    assert cfg["benchmark"] == "read" and cfg["run_mode"] == "fixed transfer size"
    assert cfg["threads"] == 2 and cfg["kernel"] == "scalar"
    assert cfg["size_bytes_per_thread"] == 1048576
    assert cfg["inner_iterations"] == 1 and cfg["repeats"] == 2 and cfg["warmup"] == 1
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
        check_stats(thread["gbps"], "read per_thread gbps")
        check_stats(thread["gibps"], "read per_thread gibps")
        assert approx(thread["gibps"]["median"], thread["gbps"]["median"] * GB_TO_GIB)
        assert thread["gbps"]["median"] > 0
    check_stats(res["aggregate"]["gbps"], "read aggregate")
    assert res["aggregate"]["gbps"]["count"] == 2
    check_samples_vs_aggregate(doc, "read")
    for s in res["samples"]:
        assert s["total_bytes"] == 2 * 1048576
        for w in s["workers"]:
            assert w["bytes"] == 1048576
    header, rows = load_csv(directory, "read.csv")
    assert len(rows) == 4, f"read.csv: expected 4 rows, got {len(rows)}"
    col = {name: i for i, name in enumerate(header)}
    for row in rows:
        assert row[col["command"]] == "read"
        assert row[col["kernel"]] == "scalar"
        assert int(row[col["threads"]]) == 2
        assert int(row[col["total_bytes"]]) == 2 * 1048576
        gbps = float(row[col["aggregate_gbps"]])
        gibps = float(row[col["aggregate_gibps"]])
        assert approx(gibps, gbps * GB_TO_GIB)
        assert approx(float(row[col["thread_gbps"]]),
                      int(row[col["thread_bytes"]]) / int(row[col["thread_elapsed_ns"]]))

    # --- write: fixed duration ---
    doc = load(directory, "write_dur.json")
    check_env(doc, "write_dur")
    assert doc["command"] == "write"
    cfg = doc["config"]
    assert cfg["benchmark"] == "write" and cfg["run_mode"] == "fixed duration"
    assert approx(cfg["duration_seconds"], 0.02)
    assert cfg["duration_ns"] == 20000000
    res = doc["results"]
    assert res["bytes_per_worker_is_fixed"] is False
    assert res["aggregate"]["gbps"]["count"] == 1
    for s in res["samples"]:
        assert s["total_bytes"] > 0
        for w in s["workers"]:
            assert w["elapsed_ns"] >= 20000000, w
            assert w["bytes"] > 0
    check_samples_vs_aggregate(doc, "write_dur")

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
    res = doc["results"]
    assert res["latency_ns"]["count"] == 3
    vals = [s["latency_ns"] for s in res["samples"]]
    assert approx(res["latency_ns"]["median"], statistics.median(vals), rel=1e-9)
    for s in res["samples"]:
        assert s["accesses"] == 2048
        assert approx(s["latency_ns"], s["elapsed_ns"] / 2048)
    assert approx(res["median_accesses_per_second"], 1e9 / res["latency_ns"]["median"], rel=1e-6)
    header, rows = load_csv(directory, "latency.csv")
    assert len(rows) == 3
    col = {name: i for i, name in enumerate(header)}
    for row in rows:
        assert int(row[col["accesses"]]) == 2048
        assert approx(float(row[col["latency_ns"]]),
                      int(row[col["elapsed_ns"]]) / 2048.0)

    # --- latency: fixed duration ---
    doc = load(directory, "latency_dur.json")
    assert doc["config"]["run_mode"] == "fixed duration"
    assert doc["config"]["duration_ns"] == 20000000
    assert doc["results"]["latency_ns"]["count"] == 2
    for s in doc["results"]["samples"]:
        assert s["accesses"] > 0 and s["elapsed_ns"] >= 20000000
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
        assert approx(p["bandwidth_gibps"]["median"], p["bandwidth_gbps"]["median"] * GB_TO_GIB)
        assert len(p["raw_values"]) == 2
        assert approx(p["bandwidth_gbps"]["median"], statistics.median(p["raw_values"]), rel=1e-9)
        band = p["bandwidth_gbps"]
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
        assert approx(float(row[col["median_gibps"]]), p["bandwidth_gibps"]["median"], rel=1e-6)
        assert row[col["median_latency_ns"]] == ""
        assert row[col["potential_boundary"]] == ("1" if p["potential_boundary"] else "0")

    # --- sweep: latency ---
    doc = load(directory, "sweep_lat.json")
    cfg = doc["config"]
    assert cfg["metric"] == "latency" and cfg["mode"] == "latency"
    assert cfg["stride_bytes"] == 64 and cfg["passes_configured"] == 1
    res = doc["results"]
    points = res["points"]
    assert [p["size_bytes"] for p in points] == [4096, 8192, 16384]
    assert [p["inner_iterations"] for p in points] == [4096, 2048, 1024]
    for p in points:
        assert p["bandwidth_gbps"] is None and p["bandwidth_gibps"] is None
        check_stats(p["latency_ns"], "sweep_lat point")
        assert approx(p["latency_ns"]["median"], statistics.median(p["raw_values"]), rel=1e-9)
    header, rows = load_csv(directory, "sweep_lat.csv")
    assert len(rows) == 3
    col = {name: i for i, name in enumerate(header)}
    for row in rows:
        assert row[col["median_gbps"]] == ""
        assert float(row[col["median_latency_ns"]]) > 0

    # --- scale: with baseline ---
    doc = load(directory, "scale.json")
    check_env(doc, "scale")
    assert doc["command"] == "scale"
    cfg = doc["config"]
    assert cfg["mode"] == "read" and cfg["thread_counts"] == [1, 2, 4]
    assert cfg["size_bytes_per_thread"] == 131072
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
    assert runs[0]["speedup"] == 1.0
    assert runs[0]["efficiency_pct"] == 100.0
    header, rows = load_csv(directory, "scale.csv")
    assert len(rows) == 3
    col = {name: i for i, name in enumerate(header)}
    for row, r in zip(rows, runs):
        assert int(row[col["threads"]]) == r["threads"]
        assert approx(float(row[col["aggregate_gbps"]]), r["aggregate"]["gbps"]["median"], rel=1e-6)
        assert approx(float(row[col["speedup"]]), r["speedup"], rel=1e-6)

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

    # --- info and stdout modes ---
    for name in ("info.json", "info_stdout.json"):
        doc = load(directory, name)
        check_env(doc, name)
        assert doc["command"] == "info"
    doc = load(directory, "read_stdout.json")
    assert doc["command"] == "read" and doc["results"]["aggregate"]["gbps"]["count"] == 1
    header, rows = load_csv(directory, "read_stdout.csv")
    assert header[0] == "tool_version" and len(rows) == 1

    print("validate_exports: all checks passed")


if __name__ == "__main__":
    validate_all(sys.argv[1])
