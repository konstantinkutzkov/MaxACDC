#!/usr/bin/env python3
"""C35, stage 1 (20 Nov): a 5-minute screen of Tier 1, MaxCDCL against MaxACDC (solver/PLAN.md, C35, the dataset plan).

    python3 -I tools/analysis/c35_screen.py list
    python3 -I tools/analysis/c35_screen.py run [--jobs 6] [--max-load 4]
    python3 -I tools/analysis/c35_screen.py report

The user, 20 Nov: "We should focus on difficult datasets, this is where the approach can make a difference"; on the
plan: "yes". Tier 1, hard and sparse, 45 instances:
  - the evaluation's maxcut/bipartite, every fifth of the 100 by number (20): 140 vertices, 630 edges;
  - the evaluation's spin glasses toolBarTeam t3pm3 to t7pm3 (5): 6-regular 3D tori, 27 to 343 vertices;
  - the evaluation's spin glasses HanLin spinglass5_* (10): 125 vertices, 6-regular;
  - Biq Mac's pm1s_100.0 to pm1s_100.9 (10): 100 vertices, degree about 8, +-1 weights.
Two configurations, seed 1, 300 s of CPU each, at most --jobs at a time:
  maxcdcl  MaxCDCL's default version (the fork without switches; with the fixes of C22 and C33, which leave its
           search unchanged where it did not fail), the benchmark
  maxacdc  MaxACDC's default since 19 Nov: both kinds of constraint at a budget of 2 each (C33)
New rows go to results/c35_screen.csv, the complete outputs to results/raw/c35_screen/out/<config>/ (not committed),
with the binary frozen there; runs already in the file are not repeated.

report: per instance both results (solved, CPU time, best cost), and the instances that are hard for MaxCDCL
(unsolved in 300 s) with MaxACDC's result next to them: stage 2's candidates.
"""
import argparse
import csv
import re
import shutil
import sys
import time
from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402

RES = D.RES
LABEL = "c35_screen"
OUT_CSV = RES / f"{LABEL}.csv"
RAW = RES / "raw" / LABEL
BINARY_SHA = "40a3860d429f"
LIMIT, SEED = 300, 1
M = "data/mse/maxcut/maxsat_instances/master_set/unweighted/maxcut/"
DEFAULT = ["-acdc-encode", "-acdc-max-delay=5", "-acdc-budget=2", "-acdc-order-delay", "-acdc-order-degree=-1",
           "-acdc-gate-hard-only", "-acdc-nonstrict", "-acdc-nonstrict-budget=2"]
CONFIGS = {"maxcdcl": [], "maxacdc": DEFAULT}


def instances():
    """The 45 instances, relative to the repository, the expected hardest first."""
    def num(p):
        return int(re.search(r"-(\d+)\.wcnf$", p).group(1))
    bip = sorted((str(Path(p).relative_to(D.REPO)) for p in (D.REPO / M / "bipartite").glob("*.wcnf")), key=num)
    tori = [f"{M}spinGlass/toolBarTeam/t{k}pm3-{k + 2}{k + 2}{k + 2}{k + 2}.spn.wcnf" for k in (7, 6, 5, 4, 3)]
    han = [f"{M}spinGlass/HanLin/spinglass5_{k}.pm3.wcnf" for k in range(1, 11)]
    pm1s = [f"data/converted/data/biqmac/all/mac/rudy/pm1s_100.{k}.wcnf" for k in range(10)]
    out = tori[:2] + bip[::5] + tori[2:] + han + pm1s
    for p in out:
        assert (D.REPO / p).exists(), p
    return out


def family(p):
    for k in ("bipartite", "toolBarTeam", "HanLin", "pm1s"):
        if k in p:
            return k
    return "other"


def load():
    runs = {}
    if OUT_CSV.exists():
        for r in csv.DictReader(open(OUT_CSV)):
            runs[(r["config"], r["instance"])] = r
    return runs


def jobs(runs):
    return [(cfg, p) for p in instances() for cfg in CONFIGS if (cfg, p) not in runs]


def do_list(a):
    insts, todo = instances(), jobs(load())
    print(f"{len(insts)} instances, {len(todo)} runs to do (of {2 * len(insts)}):")
    for p in insts:
        print(f"  {family(p):12s} {Path(p).name}")
    return 0


def do_run(a):
    (RAW / "out").mkdir(parents=True, exist_ok=True)
    frozen = RAW / "maxacdc"
    bsha = D.sha(a.binary)
    if bsha != BINARY_SHA:
        sys.exit(f"{a.binary} is {bsha}; this label is {BINARY_SHA}")
    if frozen.exists() and D.sha(frozen) != bsha:
        sys.exit(f"{frozen} holds another binary; a label belongs to one binary")
    if not frozen.exists():
        shutil.copy2(a.binary, frozen)
    D.check_label(RAW, dict(binary=bsha, limit=LIMIT, seed=SEED, configs=CONFIGS, instances=instances()))
    todo = jobs(load())
    print(f"{len(todo)} runs ({bsha}), up to {a.jobs} at a time", flush=True)
    P.wait_for_load(a.max_load)
    cm, t0 = D.commit(), time.time()

    def task(j):
        cfg, p = j
        sub = RAW / "out" / cfg
        sub.mkdir(parents=True, exist_ok=True)
        row = D.run_one(frozen, p, CONFIGS[cfg], SEED, LIMIT, sub)
        row.update(group=LABEL, family=family(p), instance=p, config=cfg, seed=SEED, limit=LIMIT, binary_sha=bsha,
                   commit=cm)
        return row

    k = 0
    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        running, queue = {}, list(todo)
        while queue or running:
            while queue and len(running) < a.jobs:
                j = queue.pop(0)
                running[ex.submit(task, j)] = j
            done, _ = wait(running, return_when=FIRST_COMPLETED)
            for f in done:
                running.pop(f)
                row = f.result()
                k += 1
                D.append(OUT_CSV, [row], D.FIELDS)
                print(f"  {k}/{len(todo)} {row['config']:8s} {Path(row['instance']).name:34s} {row['status']:8s} "
                      f"{float(row['user'] or 0):6.1f} s, best {row['best'] or '-'}, {time.time() - t0:.0f} s in all",
                      flush=True)
    return 0


def do_report(a):
    runs = load()
    print("instance | MaxCDCL: status, s, best | MaxACDC: status, s, best")
    hard = []
    for p in instances():
        x, y = runs.get(("maxcdcl", p)), runs.get(("maxacdc", p))

        def cell(r):
            return "-" if r is None else f"{r['status']}, {float(r['user'] or 0):.0f}, {r['best'] or '-'}"
        print(f"  {family(p):11s} {Path(p).name:34s} | {cell(x):24s} | {cell(y)}")
        if x is not None and x["status"] != "ok":
            hard.append((p, x, y))
    print(f"\nhard for MaxCDCL (not solved in {LIMIT} s): {len(hard)}; MaxACDC solves {sum(1 for _, _, y in hard if y and y['status'] == 'ok')} of them")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    sub.add_parser("list")
    p = sub.add_parser("run")
    p.add_argument("--jobs", type=int, default=6)
    p.add_argument("--max-load", type=float, default=4.0)
    p.add_argument("--binary", default=str(D.REPO / "solver" / "maxacdc" / "code" / "simp" / "maxacdc"))
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"list": do_list, "run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
