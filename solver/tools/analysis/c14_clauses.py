#!/usr/bin/env python3
"""C14, way (a): what the constraints' families as permanent clauses give.

  python3 tools/analysis/c14_clauses.py [C12_REASONS_CSV C12_DIRECTIONS_CSV C14_CSV]

Reads the runner's CSVs (default results/c12_reasons.csv,
results/c12_directions.csv and results/c14_clauses.csv) and the raw outputs next
to them. The instances are those of c14_clauses: the panel of C12 without
gnp-d16_s9, whose families cannot be written. Six configurations, each with the
seeds 1-10:

  plain             the fork without switches                    (c12_reasons: maxacdc-seedK)
  kept, one way     -acdc-fixed -acdc-keep-reasons, as before C12 (maxacdc-keep-seedK)
  new, one way      -acdc-fixed -acdc-one-way                    (maxacdc-fixed-seedK)
  new, both ways    -acdc-fixed                                  (c12_directions: maxacdc-both-seedK)
  kept, both ways   -acdc-fixed -acdc-keep-reasons               (maxacdc-keepboth-seedK)
  clauses           -acdc-fixed -acdc-clauses=100000             (c14_clauses: maxacdc-clauses-seedK)

The conflict counts of the first five are deterministic for a given seed, so
they are not run again. The measure is the number of conflicts; the running time
is not compared.

The first table gives, per instance and configuration, medians over the seeds:
conflicts, the lookahead's cuts and the propagation conflicts (MaxCDCL's
soft_conf and hard_conf), our check's conflicts, the literals it forced (terms
and l_v together), the lookahead's work per conflict (lk_ticks) and, for
'clauses', the constraints written as clauses and their clauses.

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

sys.path.insert(0, str(Path(__file__).resolve().parent))
import c12_directions as d  # noqa: E402

SOLVER = d.SOLVER
NAME = re.compile(r"^maxacdc(-keep|-fixed|-both|-keepboth|-clauses)?-seed(\d+)$")
CONFIGS = {None: "plain", "-keep": "kept, one way", "-fixed": "new, one way",
           "-both": "new, both ways", "-keepboth": "kept, both ways", "-clauses": "clauses"}
ORDER = ["plain", "kept, one way", "new, one way", "new, both ways", "kept, both ways", "clauses"]
TESTS = [("clauses", "kept, both ways", "does it reach the kept clauses, or go below"),
         ("clauses", "new, both ways", "what reaching the lookahead and the rest gives"),
         ("clauses", "kept, one way", "against the state before C12"),
         ("clauses", "plain", "against the fork without constraints")]


def run_stats(text: str) -> dict:
    s = d.run_stats(text)
    fixed = re.findall(r"^c acdc-fixed (\{.*\})$", text, re.M)
    ours = json.loads(fixed[-1]) if fixed else {}
    s["events"] = (s["terms_forced"] or 0) + (s["pref_forced"] or 0) if ours else None
    s["as_clauses"] = ours.get("as_clauses")
    s["family_clauses"] = ours.get("family_clauses")
    return s


def main() -> None:
    paths = [Path(p) for p in sys.argv[1:4]] if len(sys.argv) > 3 else \
        [SOLVER / "results" / "c12_reasons.csv", SOLVER / "results" / "c12_directions.csv",
         SOLVER / "results" / "c14_clauses.csv"]
    panel = {row["instance"].split("/")[-1] for row in csv.DictReader(open(paths[-1]))}
    data = defaultdict(lambda: defaultdict(list))  # instance -> configuration -> [stats]
    unsolved = 0
    for path in paths:
        for row in csv.DictReader(open(path)):
            m = NAME.match(row["config"])
            inst = row["instance"].split("/")[-1]
            if not m or inst not in panel:
                continue
            if row["status"] != "OPTIMUM FOUND":
                unsolved += 1
                continue
            data[inst][CONFIGS[m.group(1)]].append(run_stats(d.raw_output(path, row)))

    print("| instance | configuration | conflicts | lookahead cuts | propagation conflicts | our conflicts | "
          "literals forced by our check | lookahead work per conflict (k ticks) | constraints as clauses (clauses) |")
    print("|---|---|---:|---:|---:|---:|---:|---:|---|")
    for inst in sorted(data):
        for config in ORDER:
            runs = data[inst][config]
            if not runs:
                continue
            m = {k: d.med(r[k] for r in runs) for k in runs[0]}
            ticks = None if m["lk_ticks_per_conflict"] is None else m["lk_ticks_per_conflict"] / 1000
            fam = "" if m["as_clauses"] is None or config != "clauses" else \
                f"{d.fmt(m['as_clauses'])} ({d.fmt(m['family_clauses'])})"
            print(f"| {inst} | {config} | {d.fmt(m['conflicts'])} | {d.fmt(m['cuts'])} | {d.fmt(m['propagation'])} | "
                  f"{d.fmt(m['ours'])} | {d.fmt(m['events'])} | {d.fmt(ticks, 1)} | {fam} |")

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
