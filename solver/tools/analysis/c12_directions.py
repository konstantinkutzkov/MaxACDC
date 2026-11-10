#!/usr/bin/env python3
"""C12 step 2: what the missing direction of the check gives.

  python3 tools/analysis/c12_directions.py [OLD_CSV NEW_CSV]

Reads the runner's CSVs (default results/c12_reasons.csv and
results/c12_directions.csv) and the raw outputs next to them. Five
configurations, each with the seeds 1-10:

  plain             the fork without switches            (c12_reasons: maxacdc-seedK)
  kept, one way     -acdc-fixed -acdc-keep-reasons, as before C12  (maxacdc-keep-seedK)
  new, one way      -acdc-fixed as in C12             (maxacdc-fixed-seedK)
  new, both ways    -acdc-fixed with the direction    (c12_directions: maxacdc-both-seedK)
  kept, both ways   -acdc-fixed -acdc-keep-reasons with the direction  (maxacdc-keepboth-seedK)

The one-way runs predate the direction; -acdc-one-way repeats their conflict
counts exactly, since the counts are deterministic for a given seed. The
measure is the number of conflicts; the running time is not compared.

The first table gives, per instance and configuration, medians over the seeds:
conflicts, the lookahead's cuts and the propagation conflicts (MaxCDCL's
soft_conf and hard_conf), our check's conflicts, the terms and the literals
l_v it forced, the lookahead's work per conflict (MaxCDCL's lk_ticks: watch
entries visited and clause literals scanned in the lookahead's propagation)
and our checks per conflict.

The second table compares conflicts, for the pairs in TESTS: the ratio of the
medians, the share of the 100 seed pairs in which the first configuration needs
fewer conflicts, and the two-sided Mann-Whitney p-value.
"""

import csv
import json
import re
import statistics
import sys
from collections import defaultdict
from pathlib import Path

from scipy.stats import mannwhitneyu

SOLVER = Path(__file__).resolve().parents[2]
NAME = re.compile(r"^maxacdc(-keep|-fixed|-both|-keepboth)?-seed(\d+)$")
CONFIGS = {None: "plain", "-keep": "kept, one way", "-fixed": "new, one way",
           "-both": "new, both ways", "-keepboth": "kept, both ways"}
ORDER = ["plain", "kept, one way", "new, one way", "new, both ways", "kept, both ways"]
TESTS = [("new, both ways", "new, one way", "what the direction gives"),
         ("new, both ways", "kept, one way", "whether it closes C12's gap"),
         ("kept, both ways", "new, both ways", "what the stored clauses add on top"),
         ("new, both ways", "plain", "against the fork without constraints"),
         ("kept, both ways", "plain", "against the fork without constraints")]


def raw_output(csv_path: Path, row: dict) -> str:
    name = row["instance"].replace("/", "__").lstrip("_")
    path = csv_path.parent / "raw" / csv_path.stem / row["set"] / f"{name}.{row['config']}.out"
    return path.read_text(errors="replace") if path.exists() else ""


def run_stats(text: str) -> dict:
    conflicts = re.findall(r"^c conflicts\s*: (\d+)", text, re.M)
    formatted = re.findall(r"^c Formatted Statistics: (.*)$", text, re.M)
    stats = dict(kv.split("=", 1) for kv in formatted[-1].split()) if formatted else {}
    fixed = re.findall(r"^c acdc-fixed (\{.*\})$", text, re.M)
    ours = json.loads(fixed[-1]) if fixed else {}
    c = float(conflicts[-1]) if conflicts else None
    return {
        "conflicts": c,
        "cuts": float(stats["soft_conf"]) if "soft_conf" in stats else None,
        "propagation": float(stats["hard_conf"]) if "hard_conf" in stats else None,
        "lk_ticks_per_conflict": float(stats["lk_ticks"]) / c if "lk_ticks" in stats and c else None,
        "ours": ours.get("conflicts"),
        "terms_forced": ours.get("forced"),
        "pref_forced": ours.get("forced_pref", 0) if ours else None,
        "checks_per_conflict": (ours.get("checks", 0) + ours.get("checks_pref", 0)) / c if ours and c else None,
    }


def med(values):
    values = [v for v in values if v is not None]
    return statistics.median(values) if values else None


def fmt(v, digits=0):
    return "–" if v is None else f"{v:,.{digits}f}"


def main() -> None:
    paths = [Path(p) for p in sys.argv[1:3]] if len(sys.argv) > 2 else \
        [SOLVER / "results" / "c12_reasons.csv", SOLVER / "results" / "c12_directions.csv"]
    data = defaultdict(lambda: defaultdict(list))  # instance -> configuration -> [stats]
    unsolved = 0
    for path in paths:
        for row in csv.DictReader(open(path)):
            m = NAME.match(row["config"])
            if not m:
                continue
            if row["status"] != "OPTIMUM FOUND":
                unsolved += 1
                continue
            data[row["instance"].split("/")[-1]][CONFIGS[m.group(1)]].append(run_stats(raw_output(path, row)))

    print("| instance | configuration | conflicts | lookahead cuts | propagation conflicts | our conflicts | "
          "terms forced | l_v forced | lookahead work per conflict (k ticks) | our checks per conflict |")
    print("|---|---|---:|---:|---:|---:|---:|---:|---:|---:|")
    for inst in sorted(data):
        for config in ORDER:
            runs = data[inst][config]
            if not runs:
                continue
            m = {k: med(r[k] for r in runs) for k in runs[0]}
            ticks = None if m["lk_ticks_per_conflict"] is None else m["lk_ticks_per_conflict"] / 1000
            print(f"| {inst} | {config} | {fmt(m['conflicts'])} | {fmt(m['cuts'])} | {fmt(m['propagation'])} | "
                  f"{fmt(m['ours'])} | {fmt(m['terms_forced'])} | {fmt(m['pref_forced'])} | {fmt(ticks, 1)} | "
                  f"{fmt(m['checks_per_conflict'], 1)} |")

    print()
    header = " | ".join(f"{a} / {b}: ratio, P(fewer), p" for a, b, _ in TESTS)
    print(f"| instance | {header} |")
    print("|---|" + "---|" * len(TESTS))
    for inst in sorted(data):
        cells = []
        for a, b, _ in TESTS:
            xs = [r["conflicts"] for r in data[inst][a] if r["conflicts"] is not None]
            ys = [r["conflicts"] for r in data[inst][b] if r["conflicts"] is not None]
            if not xs or not ys:
                cells.append("–")
                continue
            fewer = sum((x < y) + 0.5 * (x == y) for x in xs for y in ys) / (len(xs) * len(ys))
            p = mannwhitneyu(xs, ys, alternative="two-sided").pvalue
            cells.append(f"{statistics.median(xs) / statistics.median(ys):.2f}, {fewer:.2f}, p {p:.3f}")
        print(f"| {inst} | " + " | ".join(cells) + " |")
    if unsolved:
        print(f"\nruns without an optimum (left out): {unsolved}")


if __name__ == "__main__":
    main()
