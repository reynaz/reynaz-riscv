#!/usr/bin/env python3
"""Summarize the DRAM traffic measurement: medians and spread over the rounds.

read_ratio and write_ratio are measured bytes / bytes that the gate has to move (16 B per pair in
each direction). total_gbps is read + write traffic of the CPU.
Usage: summarize_dram.py RESULT_DIR SWEEP_CSV TRIAD_CSV
"""
import csv
import statistics
import sys
from collections import defaultdict
from pathlib import Path


def read_rows(path):
    lines = path.read_text(encoding="ascii").splitlines()
    return list(csv.DictReader(line for line in lines if not line.startswith("#")))


def write_rows(path, rows):
    with open(path, "w", newline="", encoding="ascii") as f:
        writer = csv.DictWriter(f, fieldnames=rows[0].keys())
        writer.writeheader()
        for row in rows:
            writer.writerow({k: f"{v:.4f}" if isinstance(v, float) else v for k, v in row.items()})


def spread(name, values):
    return {f"{name}_median": statistics.median(values), f"{name}_min": min(values),
            f"{name}_max": max(values)}


def summarize_sweeps(result_dir):
    cases = defaultdict(list)
    for path in Path(result_dir).glob("dram_*_round*.csv"):
        for row in read_rows(path):
            key = (row["kernel"], int(row["n"]), int(row["threads"]), int(row["qubit"]))
            cases[key].append(row)
    for key, rows in sorted(cases.items()):
        summary = dict(zip(("kernel", "n", "threads", "qubit"), key), rounds=len(rows))
        for column in ("ns_per_pair", "read_ratio", "write_ratio"):
            summary.update(spread(column, [float(r[column]) for r in rows]))
        totals = [float(r["read_gbps"]) + float(r["write_gbps"]) for r in rows]
        yield summary | spread("total_gbps", totals)


def summarize_triad(result_dir):
    cases = defaultdict(list)
    for path in Path(result_dir).glob("triad_*_round*.csv"):
        for row in read_rows(path):
            cases[int(row["threads"])].append(row)
    for threads, rows in sorted(cases.items()):
        summary = {"threads": threads, "rounds": len(rows)}
        summary.update(spread("stream_gbps", [float(r["stream_gbps"]) for r in rows]))
        totals = [float(r["read_gbps"]) + float(r["write_gbps"]) for r in rows]
        yield summary | spread("total_gbps", totals)


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    write_rows(sys.argv[2], list(summarize_sweeps(sys.argv[1])))
    write_rows(sys.argv[3], list(summarize_triad(sys.argv[1])))


if __name__ == "__main__":
    main()
