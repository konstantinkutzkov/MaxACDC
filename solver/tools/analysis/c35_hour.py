#!/usr/bin/env python3
"""C35, stage 2 (20 Nov): hour runs on the instances that are hard for MaxCDCL (solver/PLAN.md, C35, the dataset plan).

    python3 -I tools/analysis/c35_hour.py list
    python3 -I tools/analysis/c35_hour.py run [--jobs 6] [--max-load 4] [--trail]
    python3 -I tools/analysis/c35_hour.py report

The user, 20 Nov: "Yes, start the run for the 23 hard instances that should take up to 8 hours with 6 cores". The
instances are those that MaxCDCL did not solve in stage 1's 5-minute screen (results/c35_screen.csv): toolBarTeam's
t6pm3-8888 and t7pm3-9999, the 20 bipartite instances of the screen, and HanLin's spinglass5_6. MaxCDCL (the fork
without switches) and MaxACDC (its default), seed 1, 3,600 s of CPU each, at most --jobs at a time, the expected
hardest first. New rows go to results/c35_hour.csv, the complete outputs to results/raw/c35_hour/out/<config>/ (not
committed), with the binary frozen there; runs already in the file are not repeated.

--trail (20 Nov, when the batch was resumed after its stop at 19 of 46; the user: "make sure ... everything necessary
is recorded such that we won't have to repeat the same expensive runs"): MaxCDCL's runs also write their conflict trail
to results/raw/c35_hour/trails/ (the switch only reads, so the search is the same as without it; 17 Nov, C20). From a
whole hour's trail, C39's conflict share can be scored for a trial of any length without another run.

report: per instance both results (solved, CPU time, best cost, and when each first holds the cost both reach).
"""
import argparse
import csv
import shutil
import sys
import time
from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402
import c26_phases as C26  # noqa: E402
import c35_screen as SCR  # noqa: E402

RES = D.RES
LABEL = "c35_hour"
OUT_CSV = RES / f"{LABEL}.csv"
RAW = RES / "raw" / LABEL
BINARY_SHA = SCR.BINARY_SHA
LIMIT, SEED = 3600, 1
CONFIGS = SCR.CONFIGS


def trail_of(p):
    return RAW / "trails" / (Path(p).name.replace(".wcnf", "") + ".trail")


def instances():
    """The instances MaxCDCL did not solve in the screen, in the screen's order (the expected hardest first)."""
    rows = {(r["config"], r["instance"]): r for r in csv.DictReader(open(SCR.OUT_CSV))}
    out = [p for p in SCR.instances() if rows[("maxcdcl", p)]["status"] != "ok"]
    assert len(out) == 23, len(out)
    return out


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
        print(f"  {SCR.family(p):12s} {Path(p).name}")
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

    (RAW / "trails").mkdir(parents=True, exist_ok=True)

    def task(j):
        cfg, p = j
        sub = RAW / "out" / cfg
        sub.mkdir(parents=True, exist_ok=True)
        extra = [f"-acdc-conflict-trail={trail_of(p)}"] if a.trail and cfg == "maxcdcl" else []
        row = D.run_one(frozen, p, CONFIGS[cfg] + extra, SEED, LIMIT, sub)
        row.update(group=LABEL, family=SCR.family(p), instance=p, config=cfg, seed=SEED, limit=LIMIT, binary_sha=bsha,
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
                      f"{float(row['user'] or 0):7.1f} s, best {row['best'] or '-'}, {time.time() - t0:.0f} s in all",
                      flush=True)
    return 0


def do_report(a):
    runs = load()
    print("instance | MaxCDCL: status, s, best | MaxACDC: status, s, best | the cost both reach, first held at (MaxCDCL / MaxACDC)")
    for p in instances():
        x, y = runs.get(("maxcdcl", p)), runs.get(("maxacdc", p))

        def cell(r):
            return "-" if r is None else f"{r['status']}, {float(r['user'] or 0):.0f}, {r['best'] or '-'}"
        common = ""
        if x and y and x["best"] and y["best"]:
            c = max(int(x["best"]), int(y["best"]))
            tx, ty = C26.reach(x, c), C26.reach(y, c)
            common = f"{c}: {tx if tx is None else round(tx)} / {ty if ty is None else round(ty)} s"
        print(f"  {SCR.family(p):11s} {Path(p).name:34s} | {cell(x):24s} | {cell(y):24s} | {common}")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    sub.add_parser("list")
    p = sub.add_parser("run")
    p.add_argument("--jobs", type=int, default=6)
    p.add_argument("--max-load", type=float, default=4.0)
    p.add_argument("--binary", default=str(D.REPO / "solver" / "maxacdc" / "code" / "simp" / "maxacdc"))
    p.add_argument("--trail", action="store_true", help="MaxCDCL's runs also write their conflict trail")
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"list": do_list, "run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
