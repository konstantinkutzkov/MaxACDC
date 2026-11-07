#!/usr/bin/env python3
"""C10, step 1: how much the fork's search varies with the random seed.

  python3 tools/analysis/c10_seeds.py [CSV]

Reads the runner's CSV (default results/c10_seeds.csv) and the raw outputs
next to it. The grid runs every instance without and with -acdc-fixed, each
with the seeds 1-10 as configurations "maxacdc-seedK" and
"maxacdc-fixed-seedK". Prints one row per instance and measure (conflicts,
wall time):

- without and with the constraints: the median over the seeds, and the range
  (min-max) as a factor max/min, which is the spread of the search alone;
- the ratio of the medians, with over without;
- P(with < without): over all 100 pairs of a seed without and a seed with, the
  share in which the run with the constraints is lower (ties count half);
- the two-sided Mann-Whitney p-value of the difference;
- the ratio of the single runs of the pilot (results/c04_compare.csv, default
  seed), if the instance is there.
"""

import csv
import re
import statistics
import sys
from collections import defaultdict
from pathlib import Path

from scipy.stats import mannwhitneyu

SOLVER = Path(__file__).resolve().parents[2]
NAME = re.compile(r"^maxacdc(-fixed)?-seed(\d+)$")


def raw_output(csv_path: Path, row: dict) -> str:
    name = row["instance"].replace("/", "__").lstrip("_")
    path = csv_path.parent / "raw" / csv_path.stem / row["set"] / f"{name}.{row['config']}.out"
    return path.read_text(errors="replace") if path.exists() else ""


def conflicts(text: str):
    found = re.findall(r"^c conflicts\s*: (\d+)", text, re.M)
    return int(found[-1]) if found else None


def pilot_ratios(path: Path) -> dict:
    """instance -> (conflict ratio, time ratio) of the pilot's single runs."""
    if not path.exists():
        return {}
    runs = defaultdict(dict)
    for row in csv.DictReader(open(path)):
        runs[row["instance"]][row["config"]] = (conflicts(raw_output(path, row)), float(row["wall_time"]),
                                                row["status"])
    out = {}
    for inst, r in runs.items():
        if "maxacdc" in r and "maxacdc-fixed" in r and r["maxacdc"][2] == r["maxacdc-fixed"][2] == "OPTIMUM FOUND":
            (cb, tb, _), (cf, tf, _) = r["maxacdc"], r["maxacdc-fixed"]
            out[inst] = (cf / cb if cb and cf else None, tf / tb)
    return out


def main() -> None:
    path = Path(sys.argv[1]) if len(sys.argv) > 1 else SOLVER / "results" / "c10_seeds.csv"
    data = defaultdict(lambda: {"without": {"conflicts": [], "time": []}, "with": {"conflicts": [], "time": []}})
    unsolved = 0
    for row in csv.DictReader(open(path)):
        m = NAME.match(row["config"])
        if not m:
            continue
        if row["status"] != "OPTIMUM FOUND":
            unsolved += 1
            continue
        side = data[row["instance"]]["with" if m.group(1) else "without"]
        side["conflicts"].append(conflicts(raw_output(path, row)))
        side["time"].append(float(row["wall_time"]))
    pilot = pilot_ratios(SOLVER / "results" / "c04_compare.csv")

    print("| instance | measure | without: median (spread) | with: median (spread) | with / without | "
          "P(with < without) | p | pilot: with / without |")
    print("|---|---|---:|---:|---:|---:|---:|---:|")
    for inst in sorted(data):
        for k, measure in enumerate(("conflicts", "time")):
            a, b = data[inst]["without"][measure], data[inst]["with"][measure]
            if not a or not b:
                continue
            wins = sum((y < x) + 0.5 * (y == x) for x in a for y in b) / (len(a) * len(b))
            p = mannwhitneyu(b, a, alternative="two-sided").pvalue
            fmt = (lambda v: f"{v:,.0f}") if measure == "conflicts" else (lambda v: f"{v:.1f} s")
            ratio = pilot.get(inst, (None, None))[k]
            print(f"| {inst.split('/')[-1]} | {measure} | {fmt(statistics.median(a))} ({max(a) / min(a):.2f}×, n={len(a)}) | "
                  f"{fmt(statistics.median(b))} ({max(b) / min(b):.2f}×, n={len(b)}) | "
                  f"{statistics.median(b) / statistics.median(a):.2f} | {wins:.2f} | {p:.3f} | "
                  f"{'–' if ratio is None else f'{ratio:.2f}'} |")
    if unsolved:
        print(f"\nruns without an optimum (left out): {unsolved}")


if __name__ == "__main__":
    main()
