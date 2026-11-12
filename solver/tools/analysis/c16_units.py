#!/usr/bin/env python3
"""C16, step 6: what do the units of the constraints with a negative bound change? (solver/PLAN.md, C16, step 6)

    python3 tools/analysis/c16_units.py run --configs ours                                   # the current binary
    python3 tools/analysis/c16_units.py run --configs ours_old --binary OLD --instances ...  # the C16 grid's binary
    python3 tools/analysis/c16_units.py report

The seven instances of our datasets that have such constraints and take more than a second (results/c14_families.csv,
skip_negative; the times of results/c04_compare.csv). The machinery of the C13 grid (tools/analysis/c13_grid.py).
MaxCDCL is not run here: its numbers come from the permanent store, results/maxcdcl_baseline.csv
(tools/analysis/maxcdcl_baseline.py), which runs it once per instance and seed.

Configurations:
    ours      -acdc-fixed -acdc-rename-map, with the units (C16, step 6)
    ours_old  the same switches with the binary of the C16 grid (sha256 dd3dbe228c52), which drops these constraints.
              For p2500 these runs are the C16 grid's (config check_rn) and are not made again.
"""
import argparse
import json
import random
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import c13_grid as g  # noqa: E402
import c16_grid as c16  # noqa: E402  (importing it patches g; patched again below)
import maxcdcl_baseline as base  # noqa: E402

DEFAULT_CSV = g.SOLVER_DIR / "results" / "c16_units.csv"
INSTANCES = {
    "p2500": "data/converted/data/borchers/100varprobs/2satprobs/p2500.cnf.wcnf",
    "p2600": "data/converted/data/borchers/100varprobs/2satprobs/p2600.cnf.wcnf",
    "random_support_s2": "data/generated/paper-random_support/paper-random_support_s2.wcnf",
    "random_support_s5": "data/generated/paper-random_support/paper-random_support_s5.wcnf",
    "random_support_s7": "data/generated/paper-random_support/paper-random_support_s7.wcnf",
    "random_support_s8": "data/generated/paper-random_support/paper-random_support_s8.wcnf",
    "random_support_s9": "data/generated/paper-random_support/paper-random_support_s9.wcnf",
}
CONFIGS = {"ours": ["-acdc-fixed", "-acdc-rename-map"], "ours_old": ["-acdc-fixed", "-acdc-rename-map"]}
UNIT_COLUMNS = ["units_init", "units_gone", "units_rebuild"]
COLUMNS = c16.COLUMNS + UNIT_COLUMNS


def parse_run(stdout, stderr):
    out = c16.parse_run(stdout, stderr)
    out.update({k: "" for k in UNIT_COLUMNS})
    f = re.findall(r"^c acdc-fixed (\{.*\})", stdout, re.M)
    if f:
        j = json.loads(f[-1])
        out["units_init"], out["units_gone"] = j.get("units_init", ""), j.get("units_gone", "")
    m = re.findall(r"^c acdc-rename (\{.*\})", stdout, re.M)
    if m:
        out["units_rebuild"] = json.loads(m[-1]).get("units_rebuild", "")
    return out


g.INSTANCES = INSTANCES
g.CONFIGS = CONFIGS
g.SKIP = set()
g.COLUMNS = COLUMNS
g.DEFAULT_CSV = DEFAULT_CSV
g.parse_run = parse_run


def all_rows(csv_path):
    """The runs of this script, MaxCDCL's from the store (config plain), and p2500's runs without the units from the
    C16 grid (config ours_old)."""
    rows = [dict(r) for r in g.read_rows(csv_path)]
    for r in base.load().values():
        if r["instance"] in INSTANCES:
            if r["path"] != INSTANCES[r["instance"]]:
                sys.exit(f"{r['instance']}: the store has the path {r['path']}")
            rows.append({**r, "config": "plain"})
    for r in g.read_rows(g.SOLVER_DIR / "results" / "c16_grid.csv"):
        if r["instance"] == "p2500" and r["config"] == "check_rn":
            rows.append({**r, "config": "ours_old"})
    return rows


def do_report(a):
    rows = all_rows(a.csv)
    ok = [r for r in rows if r["status"] == "ok"]
    print(f"{len(rows)} runs ({len(ok)} solved), MaxCDCL from the store")
    bad = [r for r in rows if r["status"] != "ok"]
    if bad:
        print("NOT SOLVED:", sorted({(r["instance"], r["config"], r["status"]) for r in bad}))
    for i in INSTANCES:
        opt = {r["optimum"] for r in ok if r["instance"] == i}
        if len(opt) > 1:
            print(f"OPTIMA DIFFER on {i}: {sorted(opt)}")
    units = {i: sorted({r.get("units_init", "") for r in ok if r["instance"] == i and r["config"] == "ours"})
             for i in INSTANCES}
    print("units at the start (ours):", units, "\n")
    rng = random.Random(1)
    for measure in ("instructions", "conflicts"):
        data = c16.per_seed(rows, measure)
        print(f"{measure.capitalize()}: ratio of medians over the seeds, 95% bootstrap interval (* excludes 1), "
              "seeds in which ours is lower (paired)\n")
        print("| instance | ours / MaxCDCL | ours / ours without the units |")
        print("|---|---|---|")
        geo = {"plain": [], "ours_old": []}
        for i in INSTANCES:
            cells = []
            for off in ("plain", "ours_old"):
                c = c16.cell(data, i, off, "ours", rng)
                if c is None:
                    cells.append("")
                    continue
                geo[off].append(c["ratio"])
                star = "" if c["lo"] <= 1 <= c["hi"] else " *"
                cells.append(f"{c['ratio']:.2f} [{c['lo']:.2f}, {c['hi']:.2f}]{star}, {c['lower']}/{c['n']} lower")
            print(f"| {i} | {cells[0]} | {cells[1]} |")
        print("\nGeometric mean over the instances: "
              + ", ".join(f"ours / {'MaxCDCL' if k == 'plain' else 'without the units'} {c16.gm(v):.3f}"
                          for k, v in geo.items() if v) + "\n")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("run")
    r.add_argument("--seeds", type=int, default=30)
    r.add_argument("--seed-start", type=int, default=1)
    r.add_argument("--jobs", type=int, default=4)
    r.add_argument("--timeout", type=float, default=1800)
    r.add_argument("--csv", default=str(DEFAULT_CSV))
    r.add_argument("--binary", default=str(g.DEFAULT_BINARY))
    r.add_argument("--instances", nargs="+", default=list(INSTANCES), choices=list(INSTANCES))
    r.add_argument("--configs", nargs="+", default=["ours"], choices=list(CONFIGS))
    r.add_argument("--dry-run", action="store_true")
    p = sub.add_parser("report")
    p.add_argument("--csv", default=str(DEFAULT_CSV))
    a = ap.parse_args(argv[1:])
    return g.do_run(a) if a.cmd == "run" else do_report(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
