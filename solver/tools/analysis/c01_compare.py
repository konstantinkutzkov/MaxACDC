#!/usr/bin/env python3
"""C01: the unchanged MaxACDC fork against MaxCDCL in the finished T20 runs.

  python3 tools/analysis/c01_compare.py

Reads results/c01_fork.csv and, for MaxCDCL, the progress log and the raw
outputs of the stopped T20 run (results/raw/t20_baselines/). Prints per set:
the instances run by both, those solved by both or by only one, the cost
mismatches among the instances both solved, and the median ratio of the
fork's time to MaxCDCL's on those instances.
"""

import csv
import re
import statistics as st
from pathlib import Path

SOLVER = Path(__file__).resolve().parents[2]
RAW = SOLVER / "results" / "raw" / "t20_baselines"
LINE = re.compile(r"^\[\d+/\d+\] (\S+) (\S+) maxcdcl: ([A-Z ]+), ([\d.]+) s$")
SOLVED = ("OPTIMUM FOUND", "UNSATISFIABLE")


def last_cost(path: Path):
    cost = None
    if path.exists():
        for line in path.read_text(errors="replace").splitlines():
            if line.startswith("o "):
                cost = int(line.split()[1])
    return cost


def main() -> None:
    t20 = {}
    for line in (RAW / "progress.log").read_text().splitlines():
        m = LINE.match(line)
        if m:
            set_name, inst, status, wall = m.groups()
            name = inst.replace("/", "__").lstrip("_")
            t20[inst] = (set_name, status, float(wall), last_cost(RAW / set_name / f"{name}.maxcdcl.out"))
    with open(SOLVER / "results" / "c01_fork.csv", newline="") as f:
        fork = {r["instance"]: r for r in csv.DictReader(f)}

    print("| set | both ran | both solved | fork only | MaxCDCL only | cost mismatches | median time ratio |")
    print("|---|---:|---:|---:|---:|---:|---:|")
    sets = dict.fromkeys(v[0] for v in t20.values())
    for s in sets:
        common = [i for i, v in t20.items() if v[0] == s and i in fork]
        both = [i for i in common if t20[i][1] in SOLVED and fork[i]["status"] in SOLVED]
        fork_only = sum(fork[i]["status"] in SOLVED and t20[i][1] not in SOLVED for i in common)
        t20_only = sum(t20[i][1] in SOLVED and fork[i]["status"] not in SOLVED for i in common)
        mismatches = sum(str(t20[i][3]) != fork[i]["cost"] for i in both if fork[i]["status"] == "OPTIMUM FOUND")
        ratios = [float(fork[i]["wall_time"]) / max(t20[i][2], 0.01) for i in both]
        ratio = f"{st.median(ratios):.2f}" if ratios else "–"
        print(f"| {s} | {len(common)} | {len(both)} | {fork_only} | {t20_only} | {mismatches} | {ratio} |")


if __name__ == "__main__":
    main()
