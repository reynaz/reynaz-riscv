#!/usr/bin/env python3
"""Check the load addresses of prefetch_probe against an independent description of each test.

Reads the trace that a -DTRACE build writes to stderr. Random region orders are not predicted;
the script checks the pattern inside a region and that no region is visited twice.
Usage: python3 check_patterns.py trace.txt
"""
import sys


def expected_block(p, count):
    """Offsets of one block, relative to the block base; None entries never occur."""
    test = p["test"]
    if test == "stride":
        return list(range(0, p["region"], p["stride"]))
    if test == "runs":
        return list(range(0, p["run"], 8))
    if test == "streams":
        streams = [0, p["distance"]] if p["distance"] else [0]
        return [p["offset"] + i + d for i in range(0, p["run"], 8) for d in streams]
    if test == "period":
        return [p["offset"] + i + d for i in range(0, p["run"], 8) for d in (0, p["distance"])]
    if test == "load_sites":
        d = p["distance"]
        return [p["offset"] + i + x for i in range(0, d, 8) for x in (0, d)]
    if test == "lookahead":
        streams = [0, p["distance"]] if p["distance"] else [0]
        train = [i * p["stride"] + d for i in range(p["trained"]) for d in streams]
        first = p["trained"] or 8
        probe = (first + p["ahead"] - 1) * p["stride"] if p["ahead"] else 0
        return [p["offset"] + a for a in train + [probe]]
    raise ValueError(test)


def block_step(p):
    return {
        "runs": p["run"] + p["gap"],
        "streams": 16384,
        "period": p["distance"] + p["run"] + p["gap"],
        "load_sites": 2 * p["distance"],
    }.get(p["test"])


def check_case(p, trace):
    block = expected_block(p, len(trace))
    if not trace or len(trace) % len(block):
        return f"{len(trace)} loads do not divide into blocks of {len(block)}"
    bases = []
    for b in range(0, len(trace), len(block)):
        base = trace[b] - block[0]
        bases.append(base)
        if trace[b:b + len(block)] != [base + x for x in block]:
            return f"wrong pattern in block {b // len(block)}"
    step = block_step(p)
    if step:
        if bases != [k * step for k in range(len(bases))]:
            return "blocks are not consecutive"
    else:
        size = p["region"] or 32768
        if any(x % size for x in bases) or len(set(bases)) != len(bases):
            return "regions are misaligned or repeated"
    return None


def main():
    cases, params, trace = 0, None, []
    errors = []

    def close():
        nonlocal cases
        if params is None:
            return
        cases += 1
        error = check_case(params, trace)
        if error:
            errors.append(f"{params}: {error}")

    with open(sys.argv[1], encoding="ascii") as f:
        for line in f:
            if line.startswith("case "):
                close()
                fields = line.split()
                params = {"test": fields[1]}
                params.update((k, int(v)) for k, v in (x.split("=") for x in fields[2:]))
                trace = []
            else:
                trace.append(int(line))
    close()
    print(f"{cases} cases checked, {len(errors)} wrong")
    print("\n".join(errors[:10]))
    sys.exit(bool(errors) or not cases)


if __name__ == "__main__":
    main()
