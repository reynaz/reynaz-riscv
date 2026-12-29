#!/usr/bin/env python3
"""Predict multi-qubit gates from the 8 KiB rule and the measured cost of the q9 gate.

Rule: the L1 prefetcher stops for two interleaved streams that are in the same 8 KiB region but in
different 4 KiB pages. A gate on k targets reads 2^k streams. Extra time per cache line:
    stopped share x stop cost + (1 - stopped share) x run cost of the lowest target
Both costs come from single-qubit gates: the stop cost is q9 at start offset 0, the run cost is the
gate on the same lowest target while the prefetcher works (q7 and q8 are slow even then).
Only the difference between start offsets 0 and 4096 is predicted, because it cancels arithmetic
and L1 conflicts, which grow with the number of streams.

Usage: predict_gates.py STAGE2_SUMMARY_CSV OUTPUT_CSV
"""
import csv
import sys
from itertools import combinations

PAGE, REGION, LINE, PAIR, AMPLITUDE = 4096, 8192, 64, 16, 8
GATES = [(8, 9), (9, 10), (9, 12), (7, 12), (8, 12), (10, 12), (12, 13), (8, 9, 10), (9, 10, 11),
         (9, 10, 13), (9, 12, 13), (10, 11, 12), (12, 13, 14)]


def stopped_share(targets, offset):
    """Share of streams that have a partner in the same region but in another page.

    Runs are at most one page long and aligned to their length, so the share is the same at every
    step of a block. It is averaged over the blocks of one region cycle.
    """
    run = AMPLITUDE << min(targets)
    span = AMPLITUDE << (max(targets) + 1)
    free_bases = [b for b in range(0, span, min(run, PAGE))
                  if not any(b & (AMPLITUDE << q) for q in targets)]
    stopped = total = 0
    for base in free_bases:
        streams = [base + offset + sum(AMPLITUDE << q for q in subset)
                   for size in range(len(targets) + 1) for subset in combinations(targets, size)]
        for s in streams:
            total += 1
            stopped += any(s // REGION == o // REGION and s // PAGE != o // PAGE for o in streams)
    return stopped / total


def single_qubit_costs(summary_path):
    """Return the stop cost and {qubit: run cost} in ns per line, relative to q12."""
    with open(summary_path, newline="", encoding="ascii") as f:
        times = {(int(r["qubit"]), int(r["offset_bytes"])): float(r["ns_median"])
                 for r in csv.DictReader(f)
                 if r["test"] == "swpf" and r["prefetch_lines"] == "0"}

    def cost(qubit, offset):
        return (times[qubit, offset] - times[12, offset]) * LINE / PAIR

    return cost(9, 0), {q: cost(q, PAGE) for q in (7, 8, 9)}


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    stop_cost, run_costs = single_qubit_costs(sys.argv[1])
    print(f"stop cost {stop_cost:.1f}, run costs", {q: round(c, 1) for q, c in run_costs.items()})
    with open(sys.argv[2], "w", newline="", encoding="ascii") as f:
        writer = csv.writer(f)
        writer.writerow(["targets", "stopped_share_offset_0", "stopped_share_offset_4096",
                         "predicted_difference_ns_per_line"])
        for gate in GATES:
            shares = [stopped_share(gate, offset) for offset in (0, PAGE)]
            run_cost = run_costs.get(min(gate), 0)  # no visible cost above q9
            difference = (shares[0] - shares[1]) * (stop_cost - run_cost)
            row = ["-".join(map(str, gate)), *shares, round(difference, 1)]
            writer.writerow(row)
            print(*row)


if __name__ == "__main__":
    main()
