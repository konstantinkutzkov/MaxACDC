#!/usr/bin/env python3
"""C15: the frequent-items sample of the family as clauses, at budgets of 1 to 100% of B (solver/PLAN.md, C15, step 3).

    python3 tools/analysis/c15_sample.py run [--seeds 10] [--jobs 2]
    python3 tools/analysis/c15_sample.py report

The panel of the C13 grid (tools/analysis/c13_grid.py, its machinery: /usr/bin/time -l, one row per run). Configurations:
    A          ours: -acdc-fixed -acdc-rename-map (no sample)
    C          A with the counters of the lookahead (-acdc-lookahead)
    B          A with the whole family written as clauses (-acdc-clauses=1000000); not on gnp-d16_s9
    s1 .. s100 A with -acdc-sample=k, k = 1, 5, 10, 20, 50, 100 (the cap of 4 MB never binds there); not on gnp-d16_s9
    cap1, cap4, cap16
               A with -acdc-sample=100 and a cap of 1, 4 or 16 MB; gnp-d16_s9 only, where every k hits the cap
MaxCDCL comes from the permanent store (results/maxcdcl_baseline.csv), not run here. Two jobs at a time, for the cycles.
"""
import argparse
import json
import random
import re
import statistics
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import c13_grid as g  # noqa: E402
import c16_grid as c16  # noqa: E402  (importing it patches g; patched again below)
import maxcdcl_baseline as base  # noqa: E402

DEFAULT_CSV = g.SOLVER_DIR / "results" / "c15_sample.csv"
A = ["-acdc-fixed", "-acdc-rename-map"]
BUDGETS = [1, 5, 10, 20, 50, 100]
CAPS = {"cap1": 1024, "cap4": 4096, "cap16": 16384}
CONFIGS = {"A": A, "C": A + ["-acdc-lookahead"], "B": A + ["-acdc-clauses=1000000"]}
CONFIGS.update({f"s{k}": A + [f"-acdc-sample={k}"] for k in BUDGETS})
CONFIGS.update({c: A + ["-acdc-sample=100", f"-acdc-sample-kb={kb}"] for c, kb in CAPS.items()})
DENSE = "gnp-d16_s9"
INSTANCES = dict(g.INSTANCES)
SKIP = {(DENSE, "B")} | {(DENSE, f"s{k}") for k in BUDGETS} | {(i, c) for i in INSTANCES if i != DENSE for c in CAPS}
SAMPLE_KEYS = ["b_bytes", "budget_bytes", "entries", "entries_used", "events", "uses", "replaced", "admitted", "attached",
               "evicted", "deleted", "put_back", "root_sat", "root_short", "root_gone", "removed_by_maxcdcl", "decays",
               "stored_peak", "bytes_peak"]
COLUMNS = c16.COLUMNS + ["smp_" + k for k in SAMPLE_KEYS]


def parse_run(stdout, stderr):
    out = c16.parse_run(stdout, stderr)
    out.update({"smp_" + k: "" for k in SAMPLE_KEYS})
    m = re.findall(r"^c acdc-sample (\{.*\})", stdout, re.M)
    if m:
        j = json.loads(m[-1])
        out.update({"smp_" + k: j.get(k, "") for k in SAMPLE_KEYS})
    return out


g.INSTANCES = INSTANCES
g.CONFIGS = CONFIGS
g.SKIP = SKIP
g.COLUMNS = COLUMNS
g.DEFAULT_CSV = DEFAULT_CSV
g.parse_run = parse_run


def all_rows(csv_path):
    rows = [dict(r) for r in g.read_rows(csv_path)]
    for r in base.load().values():
        if r["instance"] in INSTANCES:
            if r["path"] != INSTANCES[r["instance"]]:
                sys.exit(f"{r['instance']}: the store has the path {r['path']}")
            rows.append({**r, "config": "plain"})
    return rows


def order(inst):
    if inst == DENSE:
        return ["A", "C"] + list(CAPS)
    return ["A", "C", "B"] + [f"s{k}" for k in BUDGETS]


def do_report(a):
    rows = all_rows(a.csv)
    ours = [r for r in rows if r["config"] != "plain"]
    print(f"{len(ours)} runs of ours ({sum(r['status'] == 'ok' for r in ours)} solved); MaxCDCL from the store")
    for i in INSTANCES:
        opt = {r["optimum"] for r in rows if r["instance"] == i and r["status"] == "ok"}
        if len(opt) > 1:
            print(f"OPTIMA DIFFER on {i}: {sorted(opt)}")
    rng = random.Random(1)
    for measure in ("instructions", "cycles", "conflicts"):
        data = c16.per_seed(rows, measure)
        for off, name in (("plain", "MaxCDCL"), ("A", "ours without the sample (A)")):
            print(f"\n{measure.capitalize()} against {name}: ratio of medians over the seeds, 95% bootstrap interval "
                  f"(* excludes 1), seeds lower (paired)\n")
            cfgs = ["A", "C", "B"] + [f"s{k}" for k in BUDGETS]
            print("| instance | " + " | ".join(cfgs) + " |")
            print("|---|" + "---|" * len(cfgs))
            geo = {c: [] for c in cfgs}
            for i in INSTANCES:
                if i == DENSE:
                    continue
                cells = []
                for c in cfgs:
                    x = None if c == off else c16.cell(data, i, off, c, rng)
                    if x is None:
                        cells.append("")
                        continue
                    geo[c].append(x["ratio"])
                    star = "" if x["lo"] <= 1 <= x["hi"] else "*"
                    cells.append(f"{x['ratio']:.2f}{star} ({x['lower']}/{x['n']})")
                print(f"| {i} | " + " | ".join(cells) + " |")
            print("| geometric mean | " + " | ".join(f"{c16.gm(v):.3f}" if v else "" for v in geo.values()) + " |")
            d = [(c, c16.cell(data, DENSE, off, c, rng)) for c in order(DENSE) if c != off]
            print(f"{DENSE}: " + ", ".join(f"{c} {x['ratio']:.2f}" + ("" if x["lo"] <= 1 <= x["hi"] else "*")
                                           for c, x in d if x))
    print("\nInstructions per cycle (median over the seeds):\n")
    for i in INSTANCES:
        line = []
        for c in order(i):
            rr = [r for r in ours if r["instance"] == i and r["config"] == c and r["status"] == "ok"
                  and r["cycles"] and r["instructions"]]
            if rr:
                line.append(f"{c} {statistics.median(float(r['instructions']) / float(r['cycles']) for r in rr):.2f}")
        print(f"  {i}: " + ", ".join(line))
    print("\nThe sample's peak memory against B's (median over the seeds), and the clauses it stored at the peak:\n")
    for i in INSTANCES:
        line = []
        for c in order(i):
            rr = [r for r in ours if r["instance"] == i and r["config"] == c and r["status"] == "ok" and r["smp_b_bytes"]]
            if rr:
                frac = statistics.median(float(r["smp_bytes_peak"]) / float(r["smp_b_bytes"]) for r in rr)
                peak = statistics.median(float(r["smp_bytes_peak"]) for r in rr)
                st = statistics.median(float(r["smp_stored_peak"]) for r in rr)
                line.append(f"{c} {frac:.3f} of B ({peak / 1024:.0f} KB, {st:.0f} clauses)")
        if line:
            print(f"  {i}: " + "; ".join(line))
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("run")
    r.add_argument("--seeds", type=int, default=10)
    r.add_argument("--seed-start", type=int, default=1)
    r.add_argument("--jobs", type=int, default=2)
    r.add_argument("--timeout", type=float, default=1800)
    r.add_argument("--csv", default=str(DEFAULT_CSV))
    r.add_argument("--binary", default=str(g.DEFAULT_BINARY))
    r.add_argument("--instances", nargs="+", default=list(INSTANCES), choices=list(INSTANCES))
    r.add_argument("--configs", nargs="+", default=list(CONFIGS), choices=list(CONFIGS))
    r.add_argument("--dry-run", action="store_true")
    p = sub.add_parser("report")
    p.add_argument("--csv", default=str(DEFAULT_CSV))
    a = ap.parse_args(argv[1:])
    return g.do_run(a) if a.cmd == "run" else do_report(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
