#!/usr/bin/env python3
"""C12: the reason clauses of the constraints kept or only for the analysis.

  python3 tools/analysis/c12_reasons.py [CSV]

Reads the runner's CSV (default results/c12_reasons.csv) and the raw outputs
next to it. The grid runs every instance with the seeds 1-10 in three
configurations: "maxacdc-seedK" (the fork without switches), "maxacdc-keep-
seedK" (-acdc-fixed -acdc-keep-reasons: the reason clauses kept as learned
clauses, as before C12) and "maxacdc-fixed-seedK" (-acdc-fixed: the reason
clauses only for the conflict analysis).

The first table gives, per instance and configuration, medians over the
seeds: conflicts, wall time, CPU time per conflict, and MaxCDCL's lookahead,
as calls per conflict and the share of calls that cut the node (its counters
nbLK and nbSuccLK).

The second table compares the new reasons with the kept ones, and with the
plain fork: the ratio of the medians of the conflicts and of the time, the
share of the 100 seed pairs in which the new reasons are lower, and the
two-sided Mann-Whitney p-value.
"""

import csv
import re
import statistics
import sys
from collections import defaultdict
from pathlib import Path

from scipy.stats import mannwhitneyu

SOLVER = Path(__file__).resolve().parents[2]
NAME = re.compile(r"^maxacdc(-keep|-fixed)?-seed(\d+)$")
CONFIGS = {None: "plain", "-keep": "kept reasons", "-fixed": "new reasons"}


def raw_output(csv_path: Path, row: dict) -> str:
    name = row["instance"].replace("/", "__").lstrip("_")
    path = csv_path.parent / "raw" / csv_path.stem / row["set"] / f"{name}.{row['config']}.out"
    return path.read_text(errors="replace") if path.exists() else ""


def last(pattern: str, text: str):
    found = re.findall(pattern, text, re.M)
    return float(found[-1]) if found else None


def run_stats(text: str, wall: float) -> dict:
    conflicts = last(r"^c conflicts\s*: (\d+)", text)
    cpu = last(r"^c CPU time\s*: ([\d.]+)", text)
    lk = last(r"^c nbLK: (\d+)", text)
    succ = last(r"nbSuccLK: (\d+)", text)
    return {"conflicts": conflicts, "time": wall,
            "us_per_conflict": cpu / conflicts * 1e6 if cpu and conflicts else None,
            "lk_per_conflict": lk / conflicts if lk is not None and conflicts else None,
            "lk_cut_share": succ / lk if succ is not None and lk else None}


def med(values):
    values = [v for v in values if v is not None]
    return statistics.median(values) if values else None


def compare(new, old):
    new, old = [v for v in new if v is not None], [v for v in old if v is not None]
    if not new or not old:
        return "–", "–", "–"
    wins = sum((b < a) + 0.5 * (b == a) for a in old for b in new) / (len(old) * len(new))
    p = mannwhitneyu(new, old, alternative="two-sided").pvalue
    return f"{statistics.median(new) / statistics.median(old):.2f}", f"{wins:.2f}", f"{p:.3f}"


def main() -> None:
    path = Path(sys.argv[1]) if len(sys.argv) > 1 else SOLVER / "results" / "c12_reasons.csv"
    data = defaultdict(lambda: defaultdict(list))  # instance -> config -> [stats]
    unsolved = 0
    for row in csv.DictReader(open(path)):
        m = NAME.match(row["config"])
        if not m:
            continue
        if row["status"] != "OPTIMUM FOUND":
            unsolved += 1
            continue
        data[row["instance"].split("/")[-1]][CONFIGS[m.group(1)]].append(
            run_stats(raw_output(path, row), float(row["wall_time"])))

    print("| instance | configuration | conflicts | time s | µs per conflict | lookahead calls per conflict | "
          "lookahead calls that cut |")
    print("|---|---|---:|---:|---:|---:|---:|")
    for inst in sorted(data):
        for config in ("plain", "kept reasons", "new reasons"):
            runs = data[inst][config]
            c, t = med(r["conflicts"] for r in runs), med(r["time"] for r in runs)
            us, lk, cut = (med(r[k] for r in runs) for k in ("us_per_conflict", "lk_per_conflict", "lk_cut_share"))
            print(f"| {inst} | {config} | {c:,.0f} | {t:.1f} | {us:.0f} | {lk:.2f} | {100 * cut:.0f}% |")

    print()
    print("| instance | conflicts, new / kept | P(new < kept) | p | time, new / kept | P(new < kept) | p | "
          "conflicts, new / plain | time, new / plain |")
    print("|---|---:|---:|---:|---:|---:|---:|---:|---:|")
    for inst in sorted(data):
        new, kept, plain = (data[inst][c] for c in ("new reasons", "kept reasons", "plain"))
        cr, cw, cp = compare([r["conflicts"] for r in new], [r["conflicts"] for r in kept])
        tr, tw, tp = compare([r["time"] for r in new], [r["time"] for r in kept])
        pc = compare([r["conflicts"] for r in new], [r["conflicts"] for r in plain])[0]
        pt = compare([r["time"] for r in new], [r["time"] for r in plain])[0]
        print(f"| {inst} | {cr} | {cw} | {cp} | {tr} | {tw} | {tp} | {pc} | {pt} |")
    if unsolved:
        print(f"\nruns without an optimum (left out): {unsolved}")


if __name__ == "__main__":
    main()
