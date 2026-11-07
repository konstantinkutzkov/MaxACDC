#!/usr/bin/env python3
"""C04, step 4: the fork without and with the constraints of -acdc-fixed.

  python3 tools/analysis/c04_compare.py [CSV ...]

Reads the runner's CSV files (default results/c04_compare.csv) and the raw
outputs next to them (results/raw/NAME/), and compares the configuration
"maxacdc" (the fork without switches, the baseline) with "maxacdc-fixed".
Several CSV files, such as the two parts of step 4, are read as one.

The first table gives, per set, the solved runs and PAR-2 of both
configurations, the instances that only one of them solved, and, on the
instances that both left unsolved at the timeout, how the best cost of the
constraints compares (lower is better).

The second table covers the instances that both solved: the median ratio,
with the constraints over without, of the conflicts, the decisions and the
wall time, and on how many instances the constraints gave fewer conflicts and
a lower time. Its last two columns are from the runs with the constraints:
the mean number of constraints per instance, and the runs in which a
constraint forced a literal or caused a conflict.

The conflicts and decisions are MaxCDCL's own statistics, the last
"c conflicts" and "c decisions" lines of a run, which the fork also prints
when the runner stops it at the timeout (since 7 Nov).
"""

import csv
import json
import re
import statistics
import sys
from collections import defaultdict
from pathlib import Path

SOLVER = Path(__file__).resolve().parents[2]
BASE, FIXED = "maxacdc", "maxacdc-fixed"
SOLVED = ("OPTIMUM FOUND", "UNSATISFIABLE")


def raw_output(csv_path: Path, row: dict) -> str:
    """The raw output of a run, named as tools/run.py names it."""
    name = row["instance"].replace("/", "__").lstrip("_")
    path = csv_path.parent / "raw" / csv_path.stem / row["set"] / f"{name}.{row['config']}.out"
    return path.read_text(errors="replace") if path.exists() else ""


def last_int(pattern: str, text: str):
    found = re.findall(pattern, text, re.M)
    return int(found[-1]) if found else None


def read_runs(paths: list[Path]) -> dict:
    """runs[set][instance][config] = the run's row, with its counts."""
    runs = defaultdict(lambda: defaultdict(dict))
    for path in paths:
        timeout = None
        for row in csv.DictReader(open(path)):
            out = raw_output(path, row)
            row["solved"] = row["status"] in SOLVED
            row["wall"] = float(row["wall_time"])
            row["timeout_s"] = float(row["timeout"])
            row["cost_int"] = int(row["cost"]) if row["cost"] else None
            row["conflicts"] = last_int(r"^c conflicts\s*: (\d+)", out)
            row["decisions"] = last_int(r"^c decisions\s*: (\d+)", out)
            acdc = re.findall(r"^c acdc-fixed (\{.*\})", out, re.M)
            row["acdc"] = json.loads(acdc[-1]) if acdc else None
            runs[row["set"]][row["instance"]][row["config"]] = row
    return runs


def ratio(a, b):
    return a / b if a is not None and b else None


def fmt_ratio(values: list) -> str:
    values = [v for v in values if v is not None]
    return f"{statistics.median(values):.2f}" if values else "–"


def main() -> None:
    paths = [Path(p) for p in sys.argv[1:]] or [SOLVER / "results" / "c04_compare.csv"]
    runs = read_runs(paths)

    print("| set | instances | solved, without / with | PAR-2 s, without / with | only without | only with | "
          "both unsolved: with better / same / worse |")
    print("|---|---:|---:|---:|---:|---:|---:|")
    totals = defaultdict(float)
    second = []
    missing = 0
    for set_name in sorted(runs):
        pairs = [(i, r[BASE], r[FIXED]) for i, r in sorted(runs[set_name].items()) if BASE in r and FIXED in r]
        missing += sum(1 for r in runs[set_name].values() if not (BASE in r and FIXED in r))
        n = len(pairs)
        solved_b = sum(b["solved"] for _, b, _ in pairs)
        solved_f = sum(f["solved"] for _, _, f in pairs)
        par2_b = sum(b["wall"] if b["solved"] else 2 * b["timeout_s"] for _, b, _ in pairs)
        par2_f = sum(f["wall"] if f["solved"] else 2 * f["timeout_s"] for _, _, f in pairs)
        only_b = sum(b["solved"] and not f["solved"] for _, b, f in pairs)
        only_f = sum(f["solved"] and not b["solved"] for _, b, f in pairs)
        better = same = worse = 0
        for _, b, f in pairs:
            if b["solved"] or f["solved"] or b["cost_int"] is None or f["cost_int"] is None:
                continue
            better += f["cost_int"] < b["cost_int"]
            same += f["cost_int"] == b["cost_int"]
            worse += f["cost_int"] > b["cost_int"]
        for key, value in (("n", n), ("sb", solved_b), ("sf", solved_f), ("pb", par2_b), ("pf", par2_f),
                           ("ob", only_b), ("of", only_f), ("better", better), ("same", same),
                           ("worse", worse)):
            totals[key] += value
        print(f"| {set_name} | {n} | {solved_b} / {solved_f} | {par2_b:,.0f} / {par2_f:,.0f} | {only_b} | "
              f"{only_f} | {better} / {same} / {worse} |")

        both = [(b, f) for _, b, f in pairs if b["solved"] and f["solved"]]
        fewer = sum(1 for b, f in both if b["conflicts"] is not None and f["conflicts"] is not None
                    and f["conflicts"] < b["conflicts"])
        faster = sum(1 for b, f in both if f["wall"] < b["wall"])
        acdc = [f["acdc"] for _, _, f in pairs if f["acdc"]]
        acted = sum(1 for a in acdc if a["forced"] or a["conflicts"])
        constraints = statistics.mean(a["constraints"] for a in acdc) if acdc else 0
        second.append(f"| {set_name} | {len(both)} | {fmt_ratio([ratio(f['conflicts'], b['conflicts']) for b, f in both])} | "
                      f"{fmt_ratio([ratio(f['decisions'], b['decisions']) for b, f in both])} | "
                      f"{fmt_ratio([ratio(f['wall'], b['wall']) for b, f in both])} | {fewer} | {faster} | "
                      f"{constraints:,.0f} | {acted} / {len(acdc)} |")
    t = totals
    print(f"| all | {t['n']:.0f} | {t['sb']:.0f} / {t['sf']:.0f} | {t['pb']:,.0f} / {t['pf']:,.0f} | "
          f"{t['ob']:.0f} | {t['of']:.0f} | {t['better']:.0f} / {t['same']:.0f} / {t['worse']:.0f} |")

    print()
    print("| set | both solved | conflicts, with / without (median) | decisions, with / without (median) | "
          "time, with / without (median) | fewer conflicts with | faster with | constraints per instance | "
          "runs in which they acted |")
    print("|---|---:|---:|---:|---:|---:|---:|---:|---:|")
    for line in second:
        print(line)
    if missing:
        print(f"\ninstances without both runs: {missing}")


if __name__ == "__main__":
    main()
