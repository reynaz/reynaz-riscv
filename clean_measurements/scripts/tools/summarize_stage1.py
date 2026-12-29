#!/usr/bin/env python3
"""Summarise the stage 1 qubit sweep: median time, spread, slowdown and counters.

Usage: python3 benchmark/tools/summarize_stage1.py <result directory> <output.csv>

The result directory is the one written by "run_benchmarks.sh stage1". The ratio columns compare a
qubit with the mean of the qubits from q=12 on, within the same run.
"""
import csv
import re
import statistics
import sys
from collections import defaultdict
from pathlib import Path

FILE_PATTERN = re.compile(r"sweep_(scalar|rvv)_n(\d+)_(\d+)t_o(\d+)_round(\d+)\.csv")
EVENT_NAMES = {
    "cycles_per_pair": "cycles",
    "instr_per_pair": "instructions",
    "0xb8_per_pair": "l2_load_access",
    "0xb9_per_pair": "l2_load_miss",
    "0xae_per_pair": "l1d_prefetch_refill",
    "0xaf_per_pair": "l1d_prefetch_hit",
}
PLATEAU_FIRST_QUBIT = 12


def load_runs(result_dir):
    """Return {configuration: [{qubit: row} per run]}."""
    runs = defaultdict(list)
    for path in sorted(result_dir.glob("sweep_*.csv")):
        match = FILE_PATTERN.fullmatch(path.name)
        if not match:
            continue
        kernel, n, threads, offset, _ = match.groups()
        lines = [line for line in path.read_text().splitlines() if not line.startswith("#")]
        sweep = {int(row["qubit"]): row for row in csv.DictReader(lines)}
        for row in sweep.values():
            if row["base_offset_bytes"] != offset:
                raise SystemExit(f"ERROR: {path}: the array starts at a wrong offset")
            if row["multiplexed"] != "0":
                print(f"WARNING: {path}: q={row['qubit']} has multiplexed counters", file=sys.stderr)
        runs[kernel, int(n), int(threads), int(offset)].append(sweep)
    return runs


def time_ns(row):
    return float(row["ns_per_pair"])


def plateau_ns(sweep):
    return statistics.mean(time_ns(row) for q, row in sweep.items() if q >= PLATEAU_FIRST_QUBIT)


def summarize_qubit(sweeps, qubit):
    times = [time_ns(sweep[qubit]) for sweep in sweeps]
    ratios = [time_ns(sweep[qubit]) / plateau_ns(sweep) for sweep in sweeps]
    first_quartile, _, third_quartile = statistics.quantiles(times, n=4)
    summary = {
        "ns_median": statistics.median(times),
        "ns_min": min(times),
        "ns_max": max(times),
        "ns_iqr": third_quartile - first_quartile,
        "ratio_median": statistics.median(ratios),
        "ratio_min": min(ratios),
        "ratio_max": max(ratios),
    }
    for column, name in EVENT_NAMES.items():  # odd and even rounds count different events
        samples = [float(sweep[qubit][column]) for sweep in sweeps if sweep[qubit].get(column)]
        summary[name] = statistics.median(samples) if samples else ""
    return {name: f"{value:.5f}" if value != "" else "" for name, value in summary.items()}


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    runs = load_runs(Path(sys.argv[1]))
    if not runs:
        sys.exit(f"no stage 1 results in {sys.argv[1]}")
    rows = []
    for (kernel, n, threads, offset), sweeps in sorted(runs.items()):
        for qubit in sorted(sweeps[0]):
            rows.append({"kernel": kernel, "n": n, "threads": threads, "offset_bytes": offset,
                         "qubit": qubit, "rounds": len(sweeps), **summarize_qubit(sweeps, qubit)})
    with open(sys.argv[2], "w", newline="") as file:
        writer = csv.DictWriter(file, fieldnames=list(rows[0]), lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)
    print(f"{len(runs)} configurations, {len(rows)} rows -> {sys.argv[2]}")


if __name__ == "__main__":
    main()
