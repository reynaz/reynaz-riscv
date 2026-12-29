#!/usr/bin/env python3
"""Check the load addresses of block_probe against an independent description of the patterns.

Reads the trace that a -DTRACE build writes to stderr.
Usage: python3 check_block_patterns.py trace.txt
"""
import sys


def block_starts(p, count):
    starts = [k * p["period"] for k in range(count)]
    if p["hop"]:  # inside a window: first by the position modulo hop, then ascending
        starts.sort(key=lambda s: (s // p["window"], s % p["window"] % p["hop"], s))
    return starts


def expected_loads(p, total):
    streams = [x for bit, x in ((1, 0), (2, p["distance"])) if p["streams"] & bit]
    block = [i + x for i in range(0, p["distance"], 8) for x in streams]
    count, rest = divmod(total, len(block))
    if rest or not count:
        return None
    return [p["offset"] + s + x for s in block_starts(p, count) for x in block]


def main():
    cases = []
    with open(sys.argv[1], encoding="ascii") as f:
        for line in f:
            if line.startswith("case "):
                fields = line.split()
                cases.append(({k: int(v) for k, v in (x.split("=") for x in fields[2:])}, []))
            else:
                cases[-1][1].append(int(line))
    wrong = [p for p, loads in cases if loads != expected_loads(p, len(loads))]
    print(f"{len(cases)} cases checked, {len(wrong)} wrong")
    for p in wrong[:10]:
        print(p)
    sys.exit(bool(wrong) or not cases)


if __name__ == "__main__":
    main()
