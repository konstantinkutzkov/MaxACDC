#!/usr/bin/env python3
"""C07, step 4 (20 Nov): the 5-minute screen of Biq Mac's Ising set, WMaxCDCL 2026 with and without MaxACDC's
constraints written by the external encoder.

    python3 -I tools/analysis/c07_screen.py list
    python3 -I tools/analysis/c07_screen.py run [--jobs 6] [--max-load 4]
    python3 -I tools/analysis/c07_screen.py report

The user, 20 Nov: "Yes, do step 3 and start the screen" (notes/c07_design.md, section 7). The 48 Max-Cut instances
of data/biqmac/all/mac/ising, written by tools/analysis/c07_prepare.py into data/converted/c07/ising/ twice:
  wmaxcdcl        <name>.wcnf          the formula alone (tools/acdcw.py --none)
  wmaxcdcl+acdcw  <name>.acdcw.wcnf    with MaxACDC's default constraints (tools/acdcw.py's defaults)
Both run on one frozen copy of WMaxCDCL 2026 (external/wmaxcdcl-2026/.../bin/wmaxcdcl of 5 Nov, its default build,
no switches), seed 1, 300 s of CPU each, 6 at a time, with the solver's output through a pseudo-terminal
(c19_dev.run_one with pty_stdout), so that the times of its o lines are right. The manifest freezes the binary and
the 96 files by their checksums. Rows go to results/c07_screen.csv, outputs to results/raw/c07_screen/out/<config>/
(not committed); runs already in the file are not repeated.

Every solved run is checked against the optimum that the Biq Mac library publishes (data/sets.csv, its Table 9): in
our encoding the cost is the sum of the positive couplings minus the maximum cut.

report: per group (2D tori, 3D tori, the two kinds of chains), the instances each configuration solves, the optimum
check, and where both solve and WMaxCDCL alone needs at least 1 s of CPU, the constraints' instructions, conflicts
and CPU time as ratios to WMaxCDCL alone (geometric means); where neither solves, which best cost is lower. Then the
largest ratios either way.
"""
import argparse
import csv
import math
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
LABEL = "c07_screen"
OUT_CSV = RES / f"{LABEL}.csv"
RAW = RES / "raw" / LABEL
SOURCE_BINARY = D.SOLVER / "external" / "wmaxcdcl-2026" / "src" / "WMaxCDCL2026" / "bin" / "wmaxcdcl"
LIMIT, SEED = 300, 1
SCREEN_SHA = "16ed8138176d"  # the binary of the screen of 20 Nov; later batches must use the same
CONFIGS = {"wmaxcdcl": ".wcnf", "wmaxcdcl+acdcw": ".acdcw.wcnf"}  # configuration -> file suffix
ISING = D.REPO / "data" / "biqmac" / "all" / "mac" / "ising"
CONV = "data/converted/c07/ising"  # relative to the repository
FIELDS = D.FIELDS + ["file", "opt", "opt_ok"]
NAMES = None  # a subset of the instances (tools/analysis/c07_hour.py); None: all 48


def configure(label, limit, names):
    """Another batch with the same configurations and checks: its own label, CPU limit and instances."""
    global LABEL, OUT_CSV, RAW, LIMIT, NAMES
    LABEL, LIMIT, NAMES = label, limit, sorted(names)
    OUT_CSV, RAW = RES / f"{LABEL}.csv", RES / "raw" / LABEL


def instances():
    names = sorted(p.name for p in ISING.iterdir())
    assert len(names) == 48, len(names)
    if NAMES is not None:
        assert set(NAMES) <= set(names), set(NAMES) - set(names)
        return list(NAMES)
    return names


def group(name):
    return {"t2g": "2D tori", "t3g": "3D tori"}.get(name[:3]) or ("chains 2.5" if name.startswith("ising2.5")
                                                                    else "chains 3.0")


def optima():
    """The published optimum of each instance as a cost in our encoding."""
    cut = {r["instance"].rsplit("/", 1)[-1]: int(r["value"]) for r in csv.DictReader(open(D.REPO / "data" / "sets.csv"))
           if r["set"] == "biqmac-ising"}
    out = {}
    for name in instances():
        lines = (ISING / name).read_text().split("\n")
        n, m = map(int, lines[0].split())
        pos = sum(max(0, int(ln.split()[2])) for ln in lines[1:1 + m] if ln.split()[0] != ln.split()[1])
        out[name] = pos - cut[name]
    return out


def file_of(name, cfg):
    return f"{CONV}/{name}{CONFIGS[cfg]}"


def load():
    runs = {}
    if OUT_CSV.exists():
        for r in csv.DictReader(open(OUT_CSV)):
            runs[(r["config"], r["instance"])] = r
    return runs


def jobs(runs):
    # the larger instances first, both configurations of an instance next to each other
    order = sorted(instances(), key=lambda s: -(D.REPO / file_of(s, "wmaxcdcl")).stat().st_size)
    return [(cfg, s) for s in order for cfg in CONFIGS if (cfg, s) not in runs]


def do_list(a):
    todo = jobs(load())
    print(f"{len(instances())} instances x {len(CONFIGS)} configurations, {len(todo)} runs to do")
    return 0


def do_run(a):
    (RAW / "out").mkdir(parents=True, exist_ok=True)
    frozen = RAW / "wmaxcdcl"
    if not frozen.exists():
        shutil.copy2(SOURCE_BINARY, frozen)
    if D.sha(frozen) != SCREEN_SHA:
        sys.exit(f"{frozen} is {D.sha(frozen)}, not the screen's binary {SCREEN_SHA}")
    bsha = D.sha(frozen)
    files = {file_of(s, c): D.sha(D.REPO / file_of(s, c)) for s in instances() for c in CONFIGS}
    D.check_label(RAW, dict(binary=bsha, limit=LIMIT, seed=SEED, configs=CONFIGS, pty=True, files=files))
    opt = optima()
    todo = jobs(load())
    print(f"{len(todo)} runs ({bsha}), up to {a.jobs} at a time", flush=True)
    P.wait_for_load(a.max_load)
    cm, t0 = D.commit(), time.time()

    def task(j):
        cfg, s = j
        sub = RAW / "out" / cfg
        sub.mkdir(parents=True, exist_ok=True)
        row = D.run_one(frozen, file_of(s, cfg), [], SEED, LIMIT, sub, pty_stdout=True)
        ok = row["status"] == "ok"
        row.update(group=LABEL, family=group(s), instance=s, config=cfg, seed=SEED, limit=LIMIT, binary_sha=bsha,
                   commit=cm, file=file_of(s, cfg), opt=opt[s], opt_ok=(str(row["best"]) == str(opt[s])) if ok else "")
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
                D.append(OUT_CSV, [row], FIELDS)
                print(f"  {k}/{len(todo)} {row['config']:15s} {row['instance']:20s} {row['status']:8s} "
                      f"{float(row['user'] or 0):6.1f} s, best {row['best'] or '-'}"
                      f"{'' if row['opt_ok'] in ('', True) else ' NOT THE PUBLISHED OPTIMUM'}, "
                      f"{time.time() - t0:.0f} s in all", flush=True)
    return 0


def gmean(xs):
    return math.exp(sum(math.log(x) for x in xs) / len(xs)) if xs else float("nan")


def do_report(a):
    runs = load()
    groups = ["2D tori", "3D tori", "chains 2.5", "chains 3.0"]
    print("| group | instances | solved: alone / with the constraints | only alone / only with | optimum wrong | "
          "both solve, alone at least 1 s | instructions | conflicts | CPU time | neither: lower best, alone / with |")
    print("|---|---:|---|---|---:|---:|---:|---:|---:|---|")
    detail = []
    for grp in groups + ["all"]:
        ss = [s for s in instances() if grp == "all" or group(s) == grp]
        xs = [(s, runs.get(("wmaxcdcl", s)), runs.get(("wmaxcdcl+acdcw", s))) for s in ss]
        xs = [(s, x, y) for s, x, y in xs if x and y]
        sx = {s for s, x, y in xs if x["status"] == "ok"}
        sy = {s for s, x, y in xs if y["status"] == "ok"}
        wrong = sum(1 for _, x, y in xs for r in (x, y) if r["opt_ok"] == "False")
        slow = [(s, x, y) for s, x, y in xs if s in sx & sy and float(x["user"] or 0) >= 1.0]
        neither = [(s, x, y) for s, x, y in xs if s not in sx | sy and x["best"] and y["best"]]
        lx = sum(1 for _, x, y in neither if int(x["best"]) < int(y["best"]))
        ly = sum(1 for _, x, y in neither if int(y["best"]) < int(x["best"]))

        def ratio(key):
            return gmean([max(float(y[key] or 0), 1e-9) / max(float(x[key] or 0), 1e-9) for _, x, y in slow])
        print(f"| {grp} | {len(xs)} | {len(sx)} / {len(sy)} | {len(sx - sy)} / {len(sy - sx)} | {wrong} | {len(slow)} | "
              f"{ratio('instructions'):.2f} | {ratio('conflicts'):.2f} | {ratio('user'):.2f} | {lx} / {ly} |")
        if grp != "all":
            detail += [(float(y["instructions"]) / float(x["instructions"]), s, float(x["user"]), float(y["user"]))
                       for s, x, y in slow]
    detail.sort()
    if detail:
        print("\nlargest gains and losses (both solve, alone at least 1 s; instructions ratio, CPU s alone / with):")
        for d in detail[:6] + [None] + detail[-4:]:
            print("  ..." if d is None else "  {:5.2f}  {:22s} {:7.1f} / {:7.1f}".format(*d))
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    sub.add_parser("list")
    p = sub.add_parser("run")
    p.add_argument("--jobs", type=int, default=6)
    p.add_argument("--max-load", type=float, default=4.0)
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"list": do_list, "run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
