#!/usr/bin/env python3
"""C33, step 5 (19 Nov): variant 13 on C24's five instances (solver/PLAN.md, C33; notes/c33_design.md).

    python3 -I tools/analysis/c33_runs.py list
    python3 -I tools/analysis/c33_runs.py run [--jobs 6] [--max-load 4]
    python3 -I tools/analysis/c33_runs.py report

Two configurations (the user, 19 Nov: "Let us then also run the two instances with a second option where we will
accept more constraints", then "Yes"):
  ns_b2  variant 13: the reference (the current settings with budget 2) with the non-strict constraints at a budget
         of 2 of their own (-acdc-nonstrict -acdc-nonstrict-budget=2); on all five instances
  ns_b4  the current settings with budget 4 and the non-strict constraints at a budget of 4 of their own; on
         random_support-90_s2 and gnp-d16-120_s1 only (on the reg4 graphs budget 2 already keeps every constraint of
         both kinds, so budget 4 would repeat ns_b2's runs)
Seeds 1 to 4, an hour of CPU each, at most --jobs at a time, the longest first by the reference's times. The
references are the batch of 19 Nov (results/c26_phases.csv, binary 5b04745e47b7): maxacdc_b2 for ns_b2 and
maxacdc_b4 for ns_b4. Without -acdc-nonstrict the binary of these runs (d909a7561ef6) repeats that binary's search
(maxacdc/FORK.md, C33). New rows go to results/c33_runs.csv, the complete outputs to results/raw/c33_runs/out/<config>/
(not committed), with the binary frozen there; runs already in the file are not repeated.

report: per pair the CPU time of each configuration and its reference, when each first holds the cost both of them
reach, and C24's win rule for ns_b2 against maxacdc_b2 and ns_b4 against maxacdc_b4 (c26_phases.compare).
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

RES = D.RES
LABEL = "c33_runs"
OUT_CSV = RES / f"{LABEL}.csv"
RAW = RES / "raw" / LABEL
BINARY_SHA = "d909a7561ef6"
LIMIT = C26.LIMIT
SEEDS = C26.SEEDS
TWO = tuple(p for p in C26.INSTANCES if "random_support" in p or "gnp-d16" in p)


def ns(k):
    return ["-acdc-nonstrict", f"-acdc-nonstrict-budget={k}"]


CONFIGS = {"ns_b2": C26.budget(2) + ns(2), "ns_b4": C26.budget(4) + ns(4)}
WHERE = {"ns_b2": C26.INSTANCES, "ns_b4": TWO}
REFERENCE = {"ns_b2": "maxacdc_b2", "ns_b4": "maxacdc_b4"}
C26.NAMES.update(ns_b2="variant 13 (budget 2 for each kind)", ns_b4="budget 4 for each kind")


def load():
    """The runs keyed by (configuration, instance, seed): ours and the batch of 19 Nov."""
    runs = {}
    for f in (RES / "c26_phases.csv", OUT_CSV):
        if f.exists():
            for r in csv.DictReader(open(f)):
                runs[(r["config"], r["instance"], int(r["seed"]))] = r
    return runs


def jobs(runs):
    """The runs still to do, the longest first by their reference's CPU time."""
    todo = []
    for cfg, where in WHERE.items():
        for p in where:
            for s in SEEDS:
                if (cfg, p, s) in runs:
                    continue
                ref = runs.get((REFERENCE[cfg], p, s))
                todo.append((-float(ref["user"]) if ref else 0.0, cfg, p, s))
    todo.sort()
    return [(cfg, p, s) for _, cfg, p, s in todo]


def do_list(a):
    runs = load()
    todo = jobs(runs)
    done = sum(1 for cfg, where in WHERE.items() for p in where for s in SEEDS if (cfg, p, s) in runs)
    print(f"{done} runs done, {len(todo)} to do:")
    for cfg, p, s in todo:
        ref = runs.get((REFERENCE[cfg], p, s))
        print(f"  {cfg} {C26.short(p):24s} s{s}  (reference {float(ref['user']):.0f} s)" if ref else
              f"  {cfg} {C26.short(p):24s} s{s}")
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
    D.check_label(RAW, dict(binary=bsha, limit=LIMIT, configs=CONFIGS, instances={k: list(v) for k, v in WHERE.items()},
                            seeds=SEEDS))
    runs = load()
    todo = jobs(runs)
    print(f"{len(todo)} runs ({bsha}), up to {a.jobs} at a time", flush=True)
    P.wait_for_load(a.max_load)
    cm, t0 = D.commit(), time.time()

    def task(j):
        cfg, p, s = j
        sub = RAW / "out" / cfg
        sub.mkdir(parents=True, exist_ok=True)
        row = D.run_one(frozen, p, CONFIGS[cfg], s, LIMIT, sub)
        row.update(group=LABEL, family=C26.family(p), instance=p, config=cfg, seed=s, limit=LIMIT, binary_sha=bsha,
                   commit=cm)
        return row

    k = 0
    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        running = {}
        queue = list(todo)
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
                print(f"  {k}/{len(todo)} {row['config']:6s} {C26.short(row['instance']):24s} s{row['seed']} "
                      f"{row['status']:8s} {float(row['user'] or 0):7.1f} s, best {row['best'] or '-'}, "
                      f"{time.time() - t0:.0f} s in all", flush=True)
    return 0


def do_report(a):
    runs = load()
    for cfg, where in WHERE.items():
        ref = REFERENCE[cfg]
        print(f"\n{C26.NAMES[cfg]} against {C26.NAMES[ref]}: CPU seconds (* not solved within the hour), "
              f"and when each first holds the cost both reach")
        for p in where:
            for s in SEEDS:
                x, y = runs.get((cfg, p, s)), runs.get((ref, p, s))
                if x is None or y is None:
                    print(f"  {C26.short(p):24s} s{s}: not run yet")
                    continue
                common = max(int(x["best"]), int(y["best"])) if x["best"] and y["best"] else None
                tx = C26.reach(x, common) if common is not None else None
                ty = C26.reach(y, common) if common is not None else None
                mark = lambda r: "" if r["status"] == "ok" else "*"  # noqa: E731
                print(f"  {C26.short(p):24s} s{s}: {float(x['user']):7.0f}{mark(x):1s} against "
                      f"{float(y['user']):7.0f}{mark(y):1s}; best {x['best']} / {y['best']}; cost {common} first at "
                      f"{tx if tx is None else round(tx, 1)} / {ty if ty is None else round(ty, 1)} s")
        na, nb, n, groups, verdict = C26.compare(cfg, ref, runs, instances=where, seeds=SEEDS)
        m, se = P.spread(groups)
        print(f"  solved {na} / {nb} of {n} pairs; geometric mean of the time ratios {m:.2f} "
              f"(two standard errors: {m * pow(2.718281828, -2 * se):.2f} to {m * pow(2.718281828, 2 * se):.2f}); "
              f"{verdict}")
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
