#!/usr/bin/env python3
"""A stand-in for an external Max-SAT solver in the runner tests.

  fake_external.py [--sleep] instance.wcnf

Like the solvers of recent MaxSAT Evaluations, it reads only the 2022 WCNF
format, prints an "o" line for each better solution and the optimal
assignment as one 0/1 string on the "v" line, and exits with 30 for an
optimum and 20 for unsatisfiable hard clauses. It solves by brute force. With
--sleep, it prints the trivial bound and waits; SIGTERM makes it print
"s UNKNOWN" and exit.
"""

import signal
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import brute  # noqa: E402
from wcnf import read  # noqa: E402


def on_term(*_) -> None:
    print("s UNKNOWN", flush=True)
    sys.exit(0)


def main() -> int:
    sleep = "--sleep" in sys.argv[1:]
    path = next(a for a in sys.argv[1:] if not a.startswith("--"))
    with open(path) as f:
        if any(line.startswith("p ") for line in f):
            print("c this solver reads only the 2022 WCNF format")
            return 2
    inst = read(path, "wcnf")
    if sleep:
        signal.signal(signal.SIGTERM, on_term)
        print(f"o {inst.total_soft_weight()}", flush=True)
        time.sleep(60)
    result = brute.solve(inst)
    if result["status"] == "UNSATISFIABLE":
        print("s UNSATISFIABLE")
        return 20
    print(f"o {inst.total_soft_weight()}")
    print(f"o {result['cost']}")
    print("s OPTIMUM FOUND")
    print("v " + "".join(str(value) for value in result["assignment"]))
    return 30


if __name__ == "__main__":
    sys.exit(main())
