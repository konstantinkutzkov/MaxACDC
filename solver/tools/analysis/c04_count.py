#!/usr/bin/env python3
"""C04, step 1: the counts of the fork's -acdc-count switch, per set.

  python3 tools/analysis/c04_count.py [RAW_DIR]

Reads the last "c acdc-count {...}" line of every raw output in RAW_DIR
(default results/raw/c04_count/), or "c c04 {...}" from runs before 7 Nov,
when the switch was -c04-count; sums the counters per set and prints:
- the bound conflicts among all conflicts;
- among them, those whose refuted literal ℓ is a literal of an auxiliary
  variable (a p_c or a cardinality variable), which give no constraint;
- for an original ℓ: how often ℓ is a decision, the mean size of β, and
  how the constraint C(ℓ) stands right after the backjump: violated (the
  branch would be pruned at once), tight (its open terms would be forced; the
  number of forced literals per tight constraint), or loose, and among the
  loose ones those that could still act later (slack below the open terms).
"""

import json
import os
import sys
from pathlib import Path

SOLVER = Path(__file__).resolve().parents[2]
PREFIXES = ("c acdc-count ", "c c04 ")  # the count line, and its name before 7 Nov
KEYS = ("conflicts", "bound_conflicts", "aux", "original", "decision", "beta_sum", "violated", "tight",
        "forced", "loose", "slack_sum", "could_later")


def pct(a, b):
    return f"{100 * a / b:.0f}%" if b else "–"


def row(name, runs, s):
    orig = s["original"]
    return (f"| {name} | {runs} | {s['conflicts']:,} | {pct(s['bound_conflicts'], s['conflicts'])} | "
            f"{pct(s['aux'], s['bound_conflicts'])} | {pct(s['decision'], orig)} | "
            f"{s['beta_sum'] / orig if orig else 0:.1f} | {pct(s['violated'], orig)} | {pct(s['tight'], orig)} | "
            f"{s['forced'] / s['tight'] if s['tight'] else 0:.1f} | {pct(s['loose'], orig)} | "
            f"{pct(s['could_later'], s['loose'])} |")


def main() -> None:
    raw = Path(sys.argv[1]) if len(sys.argv) > 1 else SOLVER / "results" / "raw" / "c04_count"
    print("| set | runs | conflicts | bound conflicts | ℓ auxiliary | ℓ a decision | mean size of β | "
          "violated | tight | forced per tight | loose | loose, could act later |")
    print("|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|")
    total, total_runs, missing = dict.fromkeys(KEYS, 0), 0, 0
    for set_dir in sorted(p for p in raw.iterdir() if p.is_dir()):
        sums, runs = dict.fromkeys(KEYS, 0), 0
        for name in sorted(os.listdir(set_dir)):  # the names start with "..", so no glob
            lines = [l for l in (set_dir / name).read_text(errors="replace").splitlines()
                     if l.startswith(PREFIXES)]
            if not lines:
                missing += 1
                continue
            counts = json.loads(lines[-1].split(" ", 2)[2])
            runs += 1
            for k in KEYS:
                sums[k] += counts[k]
                total[k] += counts[k]
        total_runs += runs
        print(row(set_dir.name, runs, sums))
    print(row("all", total_runs, total))
    print(f"\nruns without a count line: {missing}")


if __name__ == "__main__":
    main()
