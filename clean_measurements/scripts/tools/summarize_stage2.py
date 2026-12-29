#!/usr/bin/env python3
"""Summarize the prefetcher probes (stage2, stage2b, stage2c): median, spread and counters.

The columns before `reps` describe the case; every other column is a measurement.

Usage: summarize_stage2.py RESULT_DIR OUTPUT_CSV
"""
import csv
import statistics
import sys
from collections import defaultdict
from pathlib import Path

EVENT_NAMES = {
    "cycles_per_unit": "cycles", "instr_per_unit": "instructions",
    "0xb8_per_unit": "l2_load_access", "0xb9_per_unit": "l2_load_miss",
    "0xae_per_unit": "l1d_prefetch_refill", "0xaf_per_unit": "l1d_prefetch_hit"}


def parse(text):
    return int(text) if text.lstrip("-").isdigit() else text


def load_cases(result_dir):
    """Return {case: [row, ...]} with one row per round; a case is a tuple of (column, value)."""
    cases = defaultdict(list)
    for path in sorted(Path(result_dir).glob("probe_*_round*.csv")):
        lines = path.read_text(encoding="ascii").splitlines()
        reader = csv.DictReader(line for line in lines if not line.startswith("#"))
        columns = reader.fieldnames[:reader.fieldnames.index("reps")]
        for row in reader:
            cases[tuple((c, parse(row[c])) for c in columns)].append(row)
    return cases


def summarize(cases):
    for case, rows in sorted(cases.items(), key=lambda item: [str(v).zfill(9) for _, v in item[0]]):
        times = [float(r["ns_per_unit"]) for r in rows]
        summary = dict(case, rounds=len(rows), ns_median=statistics.median(times),
                       ns_min=min(times), ns_max=max(times))
        for column, name in EVENT_NAMES.items():
            samples = [float(r[column]) for r in rows if r.get(column)]
            summary[name] = statistics.median(samples) if samples else ""
        yield summary


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    cases = load_cases(sys.argv[1])
    rows = list(summarize(cases))
    with open(sys.argv[2], "w", newline="") as output:
        writer = csv.DictWriter(output, fieldnames=rows[0].keys())
        writer.writeheader()
        for row in rows:
            writer.writerow({k: f"{v:.5f}" if isinstance(v, float) else v
                             for k, v in row.items()})
    print("cases:", len(rows), "rounds per case:", sorted({r["rounds"] for r in rows}))
    print("multiplexed rows:", sum(r["multiplexed"] != "0" for c in cases.values() for r in c))


if __name__ == "__main__":
    main()
