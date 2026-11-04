#!/usr/bin/env python3
"""The checks of the T18 section in notes/results.md. Run in solver/:

  python3 tools/analysis/t18_checks.py results/t18_stage1.csv results/t18_stage2.csv

- Costs: every run in both stages that found an optimum must report the same
  cost for its instance.
- Repeatability: stage 2 repeats both configurations of stage 1. On the runs
  that both stages solved the node counts must agree, and the search times
  show the timing noise. The runs that only one stage solved are listed.
"""
import csv
import statistics
import sys
from collections import defaultdict

SOLVED = ("OPTIMUM FOUND", "UNSATISFIABLE")


def load(path):
    with open(path, newline="") as f:
        return list(csv.DictReader(f))


def solved(r):
    return r["status"] in SOLVED


def cost_check(rows):
    costs = defaultdict(set)
    for r in rows:
        if r["status"] == "OPTIMUM FOUND":
            costs[r["instance"]].add(r["cost"])
    differ = {i: c for i, c in costs.items() if len(c) > 1}
    print(f"costs: {len(costs)} instances with an optimum, {len(differ)} with different costs")
    for i, c in differ.items():
        print(f"  {i}: {sorted(c)}")


def repeat_check(stage1, stage2):
    first = {(r["instance"], r["config"]): r for r in stage1}
    ratios, differ, both, single = [], 0, 0, []
    for b in stage2:
        a = first.get((b["instance"], b["config"]))
        if a is None:
            continue
        if solved(a) and solved(b):
            both += 1
            differ += a["nodes"] != b["nodes"]
            ta, tb = float(a["time_search"]), float(b["time_search"])
            if ta >= 1.0:
                ratios.append(tb / ta)
        elif solved(a) or solved(b):
            stage, r = ("stage 1", a) if solved(a) else ("stage 2", b)
            single.append(f"  solved only in {stage}, in {float(r['wall_time']):.1f} s: {b['config']} {b['instance']}")
    print(f"repeatability: {both} runs solved in both stages, {differ} with different node counts")
    q = statistics.quantiles(ratios, n=20)
    print(f"  search time in stage 2 / stage 1 over the {len(ratios)} of them that searched for at least 1 s: "
          f"median {statistics.median(ratios):.2f}, 5% {q[0]:.2f}, 95% {q[-1]:.2f}")
    print("\n".join(single))


def main():
    stage1, stage2 = load(sys.argv[1]), load(sys.argv[2])
    cost_check(stage1 + stage2)
    repeat_check(stage1, stage2)


if __name__ == "__main__":
    main()
