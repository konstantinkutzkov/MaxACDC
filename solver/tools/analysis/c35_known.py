#!/usr/bin/env python3
"""C35 (20 Nov): a 5-minute screen of two known families where an early MaxACDC cut the work, routing and maxone.

    python3 -I tools/analysis/c35_known.py list
    python3 -I tools/analysis/c35_known.py run --binary results/raw/c35_hour/maxacdc [--jobs 6] [--max-load 4]
    python3 -I tools/analysis/c35_known.py report

The user, 20 Nov: "Let us try to find some *already known* instances where MaxACDC would work"; on this screen and a
look at MQLib's instance list: "Yes, start both". In the pilot of 15 Nov (C18 step 5: every constraint, 60 s, seed 1)
MaxACDC needed 0.54 of MaxCDCL's instructions on the 10 routing instances that take MaxCDCL at least a second (0.32 of
its conflicts), and 0.78 on 16 such maxone instances. Both families are from the MaxSAT Evaluation (MaxSAT Lib,
unweighted, with hard clauses), all on disk:
  - routing (30): pbo-routing, 996 to 4,028 variables;
  - maxone (140): 80 3sat and 60 structured.
Two configurations, as in C35's screen (tools/analysis/c35_screen.py), seed 1, 300 s of CPU each, binary 40a3860d429f
(the one of C35's screen and hour runs):
  maxcdcl  MaxCDCL's default version (the fork without switches), the benchmark
  maxacdc  MaxACDC's default since 19 Nov (both kinds of constraint at a budget of 2 each)
New rows go to results/c35_known.csv, the outputs to results/raw/c35_known/out/<config>/ (not committed), with the
binary frozen there; runs already in the file are not repeated.

report: per family, the instances each solver solves, the optimum agreement where both solve, and on the instances
that MaxCDCL needs at least 1 s of CPU for, MaxACDC's instructions, conflicts and CPU time as ratios to MaxCDCL's
(geometric means); then the instances with the largest ratios either way.
"""
import argparse
import csv
import math
import shutil
import sys
import time
from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402
import c35_screen as SCR  # noqa: E402

RES = D.RES
LABEL = "c35_known"
OUT_CSV = RES / f"{LABEL}.csv"
RAW = RES / "raw" / LABEL
BINARY_SHA = SCR.BINARY_SHA
LIMIT, SEED = 300, 1
CONFIGS = SCR.CONFIGS
DIRS = {"routing": "data/mse/routing/maxsat_instances/master_set/unweighted/routing",
        "maxone": "data/mse/maxone/maxsat_instances/master_set/unweighted/maxone"}


def instances():
    """The 170 instances, relative to the repository."""
    out = []
    for d in DIRS.values():
        out += sorted(str(p.relative_to(D.REPO)) for p in (D.REPO / d).rglob("*.wcnf"))
    assert len(out) == 170, len(out)
    return out


def family(p):
    if "/routing/" in p:
        return "routing"
    return "maxone/" + Path(p).parent.name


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
    fams = {}
    for p in insts:
        fams[family(p)] = fams.get(family(p), 0) + 1
    print(f"{len(insts)} instances {fams}, {len(todo)} runs to do (of {2 * len(insts)})")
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
                print(f"  {k}/{len(todo)} {row['config']:8s} {Path(row['instance']).name:40s} {row['status']:8s} "
                      f"{float(row['user'] or 0):6.1f} s, best {row['best'] or '-'}, {time.time() - t0:.0f} s in all",
                      flush=True)
    return 0


def gmean(xs):
    return math.exp(sum(math.log(x) for x in xs) / len(xs)) if xs else float("nan")


def do_report(a):
    runs = load()
    fams = sorted({family(p) for p in instances()})
    print("| family | instances | solved: MaxCDCL / MaxACDC | only MaxCDCL / only MaxACDC | optimum differs | "
          "MaxCDCL at least 1 s, both solve | instructions | conflicts | CPU time |")
    print("|---|---:|---|---|---:|---:|---:|---:|---:|")
    detail = []
    for fam in fams + ["all"]:
        ps = [p for p in instances() if fam == "all" or family(p) == fam]
        xs = [(p, runs.get(("maxcdcl", p)), runs.get(("maxacdc", p))) for p in ps]
        xs = [(p, x, y) for p, x, y in xs if x and y]
        sx = [p for p, x, y in xs if x["status"] == "ok"]
        sy = [p for p, x, y in xs if y["status"] == "ok"]
        both = [(p, x, y) for p, x, y in xs if x["status"] == "ok" and y["status"] == "ok"]
        diff = [p for p, x, y in both if x["best"] != y["best"]]
        slow = [(p, x, y) for p, x, y in both if float(x["user"] or 0) >= 1.0]

        def ratio(key):
            return gmean([max(float(y[key] or 0), 1e-9) / max(float(x[key] or 0), 1e-9) for _, x, y in slow])
        print(f"| {fam} | {len(xs)} | {len(sx)} / {len(sy)} | {len(set(sx) - set(sy))} / {len(set(sy) - set(sx))} | "
              f"{len(diff)} | {len(slow)} | {ratio('instructions'):.2f} | {ratio('conflicts'):.2f} | "
              f"{ratio('user'):.2f} |")
        if fam != "all":
            detail += [(float(y["instructions"]) / float(x["instructions"]), fam, Path(p).name, float(x["user"]),
                        float(y["user"])) for p, x, y in slow]
            for p in diff:
                print(f"  optimum differs on {Path(p).name}")
    detail.sort()
    print("\nlargest gains and losses (MaxCDCL at least 1 s; instructions ratio, CPU seconds MaxCDCL / MaxACDC):")
    for d in detail[:8] + [None] + detail[-5:]:
        print("  ..." if d is None else "  {:5.2f}  {:18s} {:44s} {:7.1f} / {:7.1f}".format(*d))
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    sub.add_parser("list")
    p = sub.add_parser("run")
    p.add_argument("--jobs", type=int, default=6)
    p.add_argument("--max-load", type=float, default=4.0)
    p.add_argument("--binary", default=str(RES / "raw" / "c35_hour" / "maxacdc"))
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"list": do_list, "run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
