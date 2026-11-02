#!/usr/bin/env python3
"""Check a solver's output against its instance.

  check.py instance.wcnf output.txt [--format ...] [--brute] [--max-vars 22]

The output must follow the MaxSAT Evaluation format:
- exactly one "s" line;
- a solution has an "o" line and "v" lines;
- the "v" lines give each variable exactly one value, either as DIMACS
  literals or as one 0/1 string;
- the hard clauses hold;
- the last "o" line equals the cost of the assignment;
- a "c score" line, if present, equals its score.

With --brute, check.py also compares with the exact optimum from brute.py:
"s OPTIMUM FOUND" needs the optimal cost, and "s UNSATISFIABLE" needs
infeasible hard clauses. It prints OK or FAIL with the reasons, and exits with
0 or 1.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

import brute
from wcnf import Instance, evaluate, read

STATUSES = ("OPTIMUM FOUND", "UNSATISFIABLE", "UNKNOWN", "SATISFIABLE")


def parse_assignment(v_tokens: list[str], num_vars: int) -> tuple[list[int] | None, list[str]]:
    """Returns the assignment given by the merged "v" lines, and any errors."""
    if len(v_tokens) == 1 and set(v_tokens[0]) <= {"0", "1"} and len(v_tokens[0]) == num_vars:
        return [int(c) for c in v_tokens[0]], []
    values: list[int | None] = [None] * num_vars
    errors = []
    for token in v_tokens:
        try:
            lit = int(token)
        except ValueError:
            return None, [f"v line: '{token}' is not a literal"]
        if lit == 0 or abs(lit) > num_vars:
            return None, [f"v line: literal {lit} out of range"]
        v = abs(lit) - 1
        value = 1 if lit > 0 else 0
        if values[v] is not None and values[v] != value:
            errors.append(f"v line: variable {v + 1} gets both values")
        values[v] = value
    missing = [v + 1 for v, value in enumerate(values) if value is None]
    if missing:
        errors.append(f"v line: {len(missing)} variables without a value, e.g. {missing[0]}")
    if errors:
        return None, errors
    return [int(value) for value in values], []


def check_output(inst: Instance, output: str, optimum: dict | None = None) -> list[str]:
    """Returns the list of errors; empty means the output is correct."""
    errors: list[str] = []
    statuses, costs, v_tokens, scores = [], [], [], []
    for line in output.splitlines():
        if line.startswith("s "):
            statuses.append(line[2:].strip())
        elif line.startswith("o "):
            costs.append(line[2:].strip())
        elif line.startswith("v"):
            v_tokens += line[1:].split()
        elif line.startswith("c score "):
            scores.append(line[len("c score "):].strip())
    if len(statuses) != 1:
        return [f"expected exactly one s line, found {len(statuses)}"]
    status = statuses[0]
    if status not in STATUSES:
        return [f"unknown status '{status}'"]

    has_v = any(line.startswith("v") for line in output.splitlines())
    if status == "OPTIMUM FOUND" and (not has_v or not costs):
        errors.append("s OPTIMUM FOUND without o and v lines")
    if has_v:
        assignment, v_errors = parse_assignment(v_tokens, inst.num_vars)
        errors += v_errors
        if assignment is not None:
            hard_ok, score, cost = evaluate(inst, assignment)
            if not hard_ok:
                errors.append("the assignment violates a hard clause")
            if not costs:
                errors.append("a v line without an o line")
            elif costs[-1] != str(cost):
                errors.append(f"the last o line says {costs[-1]}, the assignment costs {cost}")
            if scores and scores[-1] != str(score):
                errors.append(f"c score says {scores[-1]}, the assignment scores {score}")
            if optimum is not None and status == "OPTIMUM FOUND" and optimum["status"] == "OPTIMUM" \
                    and cost != optimum["cost"]:
                errors.append(f"claims an optimum of cost {cost}, the optimum costs {optimum['cost']}")
    if optimum is not None:
        if status == "UNSATISFIABLE" and optimum["status"] != "UNSATISFIABLE":
            errors.append("claims UNSATISFIABLE, but the hard clauses are satisfiable")
        if status == "OPTIMUM FOUND" and optimum["status"] == "UNSATISFIABLE":
            errors.append("claims an optimum, but the hard clauses are unsatisfiable")
    return errors


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("instance")
    parser.add_argument("output", help='solver output, or "-" for standard input')
    parser.add_argument("--format", default="auto", choices=("auto", "wcnf", "cnf", "maxcut"))
    parser.add_argument("--brute", action="store_true", help="compare with the exact optimum")
    parser.add_argument("--max-vars", type=int, default=22)
    args = parser.parse_args(argv)
    inst = read(args.instance, args.format)
    output = sys.stdin.read() if args.output == "-" else Path(args.output).read_text()
    optimum = brute.solve(inst, args.max_vars) if args.brute else None
    errors = check_output(inst, output, optimum)
    if errors:
        print("FAIL: " + "; ".join(errors))
        return 1
    print("OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
