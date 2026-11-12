#!/usr/bin/env python3
"""The grid of C16, step 5: what do the constraints gain when MaxCDCL's replacements no longer switch them off? (solver/PLAN.md, C16)

    python3 tools/analysis/c16_grid.py run    [--seeds 30] [--jobs 4] [--binary COPY] [--csv results/c16_grid.csv] ...
    python3 tools/analysis/c16_grid.py report [--csv results/c16_grid.csv]

It is the grid of C13 (tools/analysis/c13_grid.py: the same panel, `-rnd-seed`, /usr/bin/time -l for the instructions
retired, resumable rows) with other configurations. The headline measure is the instructions retired of the whole run;
the conflicts and the counters of the switch are recorded in every run.

Configurations (the fork, maxacdc/code/simp/maxacdc):
    check     -acdc-fixed: the constraints in the main search only (A)
    check_rn  -acdc-fixed -acdc-rename-map: the same, the constraints kept through MaxCDCL's replacements
    c13       -acdc-fixed -acdc-lookahead: and in the first phase of the lookahead (C13)
    c13_rn    -acdc-fixed -acdc-lookahead -acdc-rename-map
Reading: check_rn against check, and c13_rn against c13, is what the switch changes, with the same seed. The runs
without the switch are made again with this binary, whose counters add a few tenths of a percent of instructions,
so that both sides carry them.
"""
import argparse
import csv
import json
import math
import random
import re
import statistics
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import c13_grid as g  # noqa: E402

DEFAULT_CSV = g.SOLVER_DIR / "results" / "c16_grid.csv"
C13_CSV = g.SOLVER_DIR / "results" / "c13_grid.csv"
CONFIGS = {
    "check": ["-acdc-fixed"],
    "check_rn": ["-acdc-fixed", "-acdc-rename-map"],
    "c13": ["-acdc-fixed", "-acdc-lookahead"],
    "c13_rn": ["-acdc-fixed", "-acdc-lookahead", "-acdc-rename-map"],
}
PAIRS = [("check", "check_rn"), ("c13", "c13_rn")]
EXTRA = ["pc_checks_pref", "ren_check_gone_own", "ren_check_gone_term", "ren_lk_cons_sum", "ren_lk_live_sum",
         "ren_lk_satisfied_sum", "ren_lk_gone_own_sum", "ren_lk_gone_term_sum", "ren_rebuilds", "ren_rebuild_seconds",
         "ren_events"]
COLUMNS = g.COLUMNS + EXTRA

_parse_run = g.parse_run


def parse_run(stdout, stderr):
    out = _parse_run(stdout, stderr)
    out.update({k: "" for k in EXTRA})
    f = re.findall(r"^c acdc-fixed (\{.*\})", stdout, re.M)
    if f:
        out["pc_checks_pref"] = json.loads(f[-1]).get("checks_pref", "")
    m = re.findall(r"^c acdc-rename (\{.*\})", stdout, re.M)
    if m:
        j = json.loads(m[-1])
        for col, key in [("ren_check_gone_own", "check_gone_own"), ("ren_check_gone_term", "check_gone_term"),
                         ("ren_lk_cons_sum", "lk_cons_sum"), ("ren_lk_live_sum", "lk_live_sum"),
                         ("ren_lk_satisfied_sum", "lk_satisfied_sum"), ("ren_lk_gone_own_sum", "lk_gone_own_sum"),
                         ("ren_lk_gone_term_sum", "lk_gone_term_sum"), ("ren_rebuilds", "rebuilds"),
                         ("ren_rebuild_seconds", "rebuild_seconds"), ("ren_events", "events_total")]:
            out[col] = j.get(key, "")
    return out


# the C13 grid's machinery, with this grid's configurations, columns and parser
g.CONFIGS = CONFIGS
g.SKIP = set()
g.COLUMNS = COLUMNS
g.DEFAULT_CSV = DEFAULT_CSV
g.parse_run = parse_run


# ---- the report -------------------------------------------------------------------------------------------------

def gm(xs):
    return math.exp(sum(math.log(x) for x in xs) / len(xs))


def per_seed(rows, measure):
    """{(instance, config): {seed: value}} of the solved runs."""
    data = {}
    for r in rows:
        if r["status"] == "ok" and r[measure] != "":
            data.setdefault((r["instance"], r["config"]), {})[int(r["seed"])] = float(r[measure])
    return data


def cell(data, inst, off, on, rng):
    a, b = data.get((inst, on), {}), data.get((inst, off), {})
    seeds = sorted(set(a) & set(b))
    if not seeds:
        return None
    va, vb = [a[s] for s in seeds], [b[s] for s in seeds]
    ratio, lo, hi = g.ratio_ci(va, vb, rng)
    paired = [x / y for x, y in zip(va, vb)]
    return dict(n=len(seeds), ratio=ratio, lo=lo, hi=hi, paired=gm(paired), lower=sum(p < 1 for p in paired),
                med_off=statistics.median(vb), med_on=statistics.median(va))


def do_report(a):
    rows = g.read_rows(a.csv)
    rng = random.Random(1)
    ok = [r for r in rows if r["status"] == "ok"]
    print(f"{len(rows)} runs in {a.csv}, {len(ok)} solved; seeds {min(int(r['seed']) for r in rows)} to "
          f"{max(int(r['seed']) for r in rows)}\n")
    bad = [r for r in rows if r["status"] != "ok"]
    if bad:
        print("NOT SOLVED:", g.collections_count(bad), "\n")
    # exactness: one optimum per instance, in every configuration
    for i in g.INSTANCES:
        opt = {r["optimum"] for r in ok if r["instance"] == i}
        if len(opt) > 1:
            print(f"OPTIMA DIFFER on {i}: {sorted(opt)}")
    # the guards with the switch on, and the cost of the rebuilds
    on_rows = [r for r in ok if r["config"].endswith("_rn")]
    leaks = sum(int(r[k]) for r in on_rows for k in ("ren_check_gone_own", "ren_check_gone_term", "ren_lk_gone_own_sum", "ren_lk_gone_term_sum")
                if r[k] != "")
    rs = [float(r["ren_rebuild_seconds"]) for r in on_rows if r["ren_rebuild_seconds"] != ""]
    rb = [int(r["ren_rebuilds"]) for r in on_rows if r["ren_rebuilds"] != ""]
    if on_rows:
        print(f"With the switch: {len(on_rows)} runs; guard hits {leaks}; rebuilds per run {min(rb)} to {max(rb)}; "
              f"rebuild time per run at most {max(rs) * 1000:.2f} ms, median {statistics.median(rs) * 1000:.2f} ms\n")
    # the runs without the switch against the C13 grid's rows: the same search?
    if Path(C13_CSV).exists():
        old = {(r["instance"], r["config"], int(r["seed"])): r for r in g.read_rows(C13_CSV) if r["status"] == "ok"}
        same = tot = 0
        for r in ok:
            k = (r["instance"], r["config"], int(r["seed"]))
            if r["config"] in ("check", "c13") and k in old:
                tot += 1
                same += all(r[c] == old[k][c] for c in ("conflicts", "decisions", "propagations", "optimum"))
        print(f"Without the switch, conflicts, decisions and propagations equal the C13 grid's in {same} of {tot} runs\n")
    for measure, unit, scale in (("instructions", "billions of instructions", 1e9), ("conflicts", "thousands of conflicts", 1e3)):
        data = per_seed(rows, measure)
        print(f"{measure.capitalize()} ({unit})\n")
        print("| instance | n | check | check_rn | check_rn / check | c13 | c13_rn | c13_rn / c13 |")
        print("|---|---:|---:|---:|---|---:|---:|---|")
        geo = {p: [] for p in PAIRS}
        for i in g.INSTANCES:
            cells, meds = [], []
            n = 0
            for off, on in PAIRS:
                c = cell(data, i, off, on, rng)
                if c is None:
                    cells.append(("", "", ""))
                    continue
                n = max(n, c["n"])
                geo[(off, on)].append(c["ratio"])
                star = "" if c["lo"] <= 1 <= c["hi"] else " *"
                cells.append((f"{c['med_off'] / scale:,.2f}", f"{c['med_on'] / scale:,.2f}",
                              f"{c['ratio']:.2f} [{c['lo']:.2f}, {c['hi']:.2f}]{star}, {c['lower']}/{c['n']} lower"))
            print(f"| {i} | {n} | {cells[0][0]} | {cells[0][1]} | {cells[0][2]} | {cells[1][0]} | {cells[1][1]} | {cells[1][2]} |")
        print("\nMedians; ratios of medians with a 95% bootstrap interval (* excludes 1), and the seeds in which the "
              "switch gave the lower value. Geometric mean over the instances of the ratios of medians: "
              + ", ".join(f"{on} / {off} {gm(v):.2f}" for (off, on), v in geo.items() if v) + "\n")
    # how much of the work the old code skipped, in the runs without the switch (the counters work in both modes)
    print("What the old code skipped (runs without the switch, medians over the seeds)\n")
    print("| instance | check calls skipped, check | constraint-calls lost, c13 | satisfied, c13 |")
    print("|---|---:|---:|---:|")
    for i in g.INSTANCES:
        sk, lost, sat = [], [], []
        for r in ok:
            if r["instance"] != i or r["ren_check_gone_own"] == "":
                continue
            calls = int(r["pc_checks"]) + int(r["pc_checks_pref"]) + int(r["ren_check_gone_own"])
            skipped = int(r["ren_check_gone_own"]) + int(r["ren_check_gone_term"])
            if r["config"] == "check" and calls:
                sk.append(skipped / calls)
            if r["config"] == "c13" and int(r["ren_lk_cons_sum"]):
                n = int(r["ren_lk_cons_sum"])
                lost.append((int(r["ren_lk_gone_own_sum"]) + int(r["ren_lk_gone_term_sum"])) / n)
                sat.append(int(r["ren_lk_satisfied_sum"]) / n)
        f = lambda v: f"{100 * statistics.median(v):.1f}% (max {100 * max(v):.1f}%)" if v else ""
        print(f"| {i} | {f(sk)} | {f(lost)} | {f(sat)} |")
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
    r.add_argument("--instances", nargs="+", default=list(g.INSTANCES), choices=list(g.INSTANCES))
    r.add_argument("--configs", nargs="+", default=list(CONFIGS), choices=list(CONFIGS))
    r.add_argument("--dry-run", action="store_true")
    p = sub.add_parser("report")
    p.add_argument("--csv", default=str(DEFAULT_CSV))
    a = ap.parse_args(argv[1:])
    return g.do_run(a) if a.cmd == "run" else do_report(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
