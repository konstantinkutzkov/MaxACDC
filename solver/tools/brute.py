#!/usr/bin/env python3
"""Exact optimum of a small instance, by enumerating all assignments.

  brute.py instance.wcnf [--format auto|wcnf|cnf|maxcut] [--max-vars 22]

Prints one JSON object:
- status: OPTIMUM or UNSATISFIABLE;
- score and cost of an optimum;
- assignment: the optimal assignment with the smallest index, as a list of
  0/1 values;
- num_optima: the number of optimal assignments;
- cut: for Max-Cut input only.

The enumeration is bit-sliced. Bit i of a Python integer stands for the
assignment in which variable v has the value of bit v of i. So a clause is one
OR of variable columns, and the scores of all 2^n assignments are summed in
binary counters made of such integers. With n = 22 and 120 clauses, this
takes about 0.3 s.
"""

from __future__ import annotations

import argparse
import json
import sys

from wcnf import Instance, read


def _column(v: int, n: int) -> int:
    """Bit i is bit v of i, for 0 <= i < 2^n."""
    half = 1 << v
    pattern = ((1 << half) - 1) << half  # one period: half zeros, then half ones
    length = 2 * half
    while length < (1 << n):
        pattern |= pattern << length
        length *= 2
    return pattern


def _add(planes: list[int], mask: int, b: int) -> None:
    """Adds 2^b at every assignment in mask to the counters, whose bit b is
    planes[b]."""
    carry = mask
    while carry:
        while len(planes) <= b:
            planes.append(0)
        planes[b], carry = planes[b] ^ carry, planes[b] & carry
        b += 1


def solve(inst: Instance, max_vars: int = 22) -> dict:
    n = inst.num_vars
    if n > max_vars:
        raise ValueError(f"{n} variables; brute force allows at most {max_vars}")
    full = (1 << (1 << n)) - 1
    columns = [_column(v, n) for v in range(n)]

    def clause_mask(lits: tuple[int, ...]) -> int:
        mask = 0
        for l in lits:
            column = columns[abs(l) - 1]
            mask |= column if l > 0 else full ^ column
        return mask

    feasible = full
    for lits in inst.hard:
        feasible &= clause_mask(lits)
    if not feasible:
        return {"status": "UNSATISFIABLE"}

    planes: list[int] = []
    for w, lits in inst.soft:
        mask = clause_mask(lits)
        b = 0
        while w:
            if w & 1:
                _add(planes, mask, b)
            w >>= 1
            b += 1

    # The maximum over the feasible assignments, from the highest bit down.
    candidates, score = feasible, 0
    for b in reversed(range(len(planes))):
        hit = candidates & planes[b]
        if hit:
            candidates = hit
            score |= 1 << b
    index = (candidates & -candidates).bit_length() - 1
    result = {
        "status": "OPTIMUM",
        "score": score,
        "cost": inst.total_soft_weight() - score,
        "assignment": [(index >> v) & 1 for v in range(n)],
        "num_optima": candidates.bit_count(),
    }
    if inst.cut_offset is not None:
        result["cut"] = score - inst.cut_offset
    return result


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("instance", help='instance file, or "-" for standard input')
    parser.add_argument("--format", default="auto", choices=("auto", "wcnf", "cnf", "maxcut"))
    parser.add_argument("--max-vars", type=int, default=22)
    args = parser.parse_args(argv)
    print(json.dumps(solve(read(args.instance, args.format), args.max_vars)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
