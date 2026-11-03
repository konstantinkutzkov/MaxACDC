#!/usr/bin/env python3
"""A stand-in for msolver in the harness tests.

  fake_solver.py [--bug=KIND] instance.wcnf

It solves by brute force and prints the MaxSAT Evaluation output, with a
short "c stats" line as msolver prints it. --bug injects a fault:
- drop4: ignores clauses of length 4, so its claimed optimum can be wrong;
- unknown: prints "s UNKNOWN";
- crash: exits with code 3 if a hard clause has 3 or more literals;
- sleep: sleeps for a minute first.
"""

import json
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import brute  # noqa: E402
from wcnf import Instance, evaluate, read  # noqa: E402


def main() -> int:
    args = sys.argv[1:]
    bug = args.pop(0)[len("--bug="):] if args and args[0].startswith("--bug=") else None
    if bug == "sleep":
        time.sleep(60)
    inst = read(args[0])
    if bug == "crash" and any(len(lits) >= 3 for lits in inst.hard):
        return 3
    if bug == "unknown":
        print("s UNKNOWN")
        return 0
    solved = inst
    if bug == "drop4":
        solved = Instance(num_vars=inst.num_vars,
                          hard=[lits for lits in inst.hard if len(lits) != 4],
                          soft=[(w, lits) for w, lits in inst.soft if len(lits) != 4])
    result = brute.solve(solved)
    if result["status"] == "UNSATISFIABLE":
        print("c stats " + json.dumps({"status": "UNSATISFIABLE", "nodes": 1}))
        print("s UNSATISFIABLE")
        return 0
    assignment = result["assignment"]
    _, score, cost = evaluate(inst, assignment)  # the true cost, so o matches v
    print(f"o {cost}")
    print("c stats " + json.dumps({"status": "OPTIMUM FOUND", "score": score, "cost": cost, "nodes": 1}))
    print("s OPTIMUM FOUND")
    print("v " + " ".join(str(v + 1) if value else str(-(v + 1)) for v, value in enumerate(assignment)))
    print(f"c score {score}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
