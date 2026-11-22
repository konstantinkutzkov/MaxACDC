#!/usr/bin/env python3
"""C41, step 7, the first runs (21 Nov): the 5-minute screen of Biq Mac's Ising set with the constraints built into
WMaxACDC.

    python3 -I tools/analysis/c41_screen.py list
    python3 -I tools/analysis/c41_screen.py run [--jobs 6] [--max-load 4]
    python3 -I tools/analysis/c41_screen.py report

The user, 21 Nov: "Yes, start the screen". Two configurations of one frozen copy of WMaxACDC (the binary of C41's
step 3, 9a79b40c012e), run on the files without constraints (data/converted/c07/ising/<name>.wcnf):
  wmaxacdc      MaxACDC's default switches, on all 48 instances;
  wmaxacdc-t16  the same with -acdc-max-terms=16, on the 30 chains only (notes/c41_weight_classes.md: the wider cut
                catches 46% and 84% of the near misses, against 29% and 72% for the cut to 12 terms).
Seed 1, 300 s of CPU, 6 at a time. WMaxACDC flushes its o lines, so the output goes through a pipe. The manifest
freezes the binary and the 48 files by their checksums. Every solved run is checked against the optimum that the
Biq Mac library publishes (tools/analysis/c07_screen.py). Rows go to results/c41_screen.csv, outputs to
results/raw/c41_screen/out/<config>/ (not committed); runs already in the file are not repeated, so the same command
resumes a stopped batch.

report: per group, the instances solved by WMaxCDCL 2026 alone and with the constraints written into the file (C07's
screen, results/c07_screen.csv, same seed and limit; WMaxCDCL alone searches as WMaxACDC without switches, C41 step
1), by WMaxACDC with them built in, and on the chains with the wider cut; the optimum check; and, where both solve
and the reference needs at least 1 s, the CPU time as ratios (geometric means): built in against alone, built in
against the file, and the wider cut against the cut to 12 terms.
"""
import argparse
import csv
import json
import math
import shutil
import sys
import time
from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c07_screen as S  # noqa: E402
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402

RES = D.RES
LABEL = "c41_screen"
OUT_CSV = RES / f"{LABEL}.csv"
RAW = RES / "raw" / LABEL
SOURCE_BINARY = D.SOLVER / "wmaxacdc" / "code" / "simp" / "wmaxacdc"
BINARY_SHA = "9a79b40c012e"  # C41, step 3
LIMIT, SEED = 300, 1
DEFAULT = ["-acdc-encode", "-acdc-max-delay=5", "-acdc-budget=2", "-acdc-order-delay", "-acdc-order-degree=-1",
           "-acdc-gate-hard-only", "-acdc-nonstrict", "-acdc-nonstrict-budget=2"]
CONFIGS = {"wmaxacdc": DEFAULT, "wmaxacdc-t16": DEFAULT + ["-acdc-max-terms=16"]}
FIELDS = D.FIELDS + ["file", "opt", "opt_ok", "enc"]


def instances(cfg):
    names = S.instances()
    return names if cfg == "wmaxacdc" else [s for s in names if s.startswith("ising")]


def file_of(name):
    return f"{S.CONV}/{name}.wcnf"


def load():
    runs = {}
    if OUT_CSV.exists():
        for r in csv.DictReader(open(OUT_CSV)):
            runs[(r["config"], r["instance"])] = r
    return runs


def jobs(runs):
    # the larger instances first; both configurations of a chain next to each other
    order = sorted(S.instances(), key=lambda s: -(D.REPO / file_of(s)).stat().st_size)
    return [(cfg, s) for s in order for cfg in CONFIGS if s in instances(cfg) and (cfg, s) not in runs]


def do_list(a):
    print(f"{sum(len(instances(c)) for c in CONFIGS)} runs in all, {len(jobs(load()))} to do")
    return 0


def do_run(a):
    (RAW / "out").mkdir(parents=True, exist_ok=True)
    frozen = RAW / "wmaxacdc"
    if not frozen.exists():
        shutil.copy2(SOURCE_BINARY, frozen)
    if D.sha(frozen) != BINARY_SHA:
        sys.exit(f"{frozen} is {D.sha(frozen)}, not the binary of C41's step 3 {BINARY_SHA}")
    files = {file_of(s): D.sha(D.REPO / file_of(s)) for s in S.instances()}
    D.check_label(RAW, dict(binary=BINARY_SHA, limit=LIMIT, seed=SEED, configs=CONFIGS, files=files))
    opt = S.optima()
    todo = jobs(load())
    print(f"{len(todo)} runs ({BINARY_SHA}), up to {a.jobs} at a time", flush=True)
    P.wait_for_load(a.max_load)
    cm, t0 = D.commit(), time.time()

    def task(j):
        cfg, s = j
        sub = RAW / "out" / cfg
        sub.mkdir(parents=True, exist_ok=True)
        row = D.run_one(frozen, file_of(s), CONFIGS[cfg], SEED, LIMIT, sub)
        ok = row["status"] == "ok"
        row.update(group=LABEL, family=S.group(s), instance=s, config=cfg, seed=SEED, limit=LIMIT,
                   binary_sha=BINARY_SHA, commit=cm, file=file_of(s), opt=opt[s],
                   opt_ok=(str(row["best"]) == str(opt[s])) if ok else "")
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
                print(f"  {k}/{len(todo)} {row['config']:13s} {row['instance']:20s} {row['status']:8s} "
                      f"{float(row['user'] or 0):6.1f} s, best {row['best'] or '-'}"
                      f"{'' if row['opt_ok'] in ('', True) else ' NOT THE PUBLISHED OPTIMUM'}, "
                      f"{time.time() - t0:.0f} s in all", flush=True)
    print(f"ended {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    return 0


def gmean(xs):
    return math.exp(sum(math.log(x) for x in xs) / len(xs)) if xs else float("nan")


def ratio(pairs):
    """CPU time of the second run over the first, where both solve and the first needs at least 1 s."""
    xs = [max(float(y["user"]), 1e-9) / float(x["user"]) for x, y in pairs
          if x and y and x["status"] == "ok" and y["status"] == "ok" and float(x["user"]) >= 1.0]
    return gmean(xs), len(xs)


def do_report(a):
    mine = load()
    c07 = {(r["config"], r["instance"]): r for r in csv.DictReader(open(RES / "c07_screen.csv"))}
    cols = [("alone", lambda s: c07.get(("wmaxcdcl", s))), ("file", lambda s: c07.get(("wmaxcdcl+acdcw", s))),
            ("built in", lambda s: mine.get(("wmaxacdc", s))), ("built in, 16 terms", lambda s: mine.get(("wmaxacdc-t16", s)))]
    print("| group | instances | solved: alone / file / built in / built in, 16 terms | optimum wrong | "
          "CPU built in / alone | built in / file | 16 terms / 12 |")
    print("|---|---:|---|---:|---|---|---|")
    for grp in ["2D tori", "3D tori", "chains 2.5", "chains 3.0", "all"]:
        ss = [s for s in S.instances() if grp == "all" or S.group(s) == grp]
        solved = []
        for _, get in cols:
            rows = [get(s) for s in ss]
            solved.append("-" if all(r is None for r in rows) else str(sum(1 for r in rows if r and r["status"] == "ok")))
        wrong = sum(1 for s in ss for cfg in CONFIGS for r in [mine.get((cfg, s))] if r and r["opt_ok"] == "False")
        r1 = ratio([(c07.get(("wmaxcdcl", s)), mine.get(("wmaxacdc", s))) for s in ss])
        r2 = ratio([(c07.get(("wmaxcdcl+acdcw", s)), mine.get(("wmaxacdc", s))) for s in ss])
        r3 = ratio([(mine.get(("wmaxacdc", s)), mine.get(("wmaxacdc-t16", s))) for s in ss])
        fmt = lambda r: "-" if not r[1] else f"{r[0]:.2f} ({r[1]})"  # noqa: E731
        print(f"| {grp} | {len(ss)} | {' / '.join(solved)} | {wrong} | {fmt(r1)} | {fmt(r2)} | {fmt(r3)} |")
    print("\nper instance where any solves (CPU s: alone / file / built in / 16 terms; - not solved):")
    for s in S.instances():
        rows = [get(s) for _, get in cols]
        if any(r and r["status"] == "ok" for r in rows):
            cells = [("-" if not r or r["status"] != "ok" else f"{float(r['user']):.1f}") for r in rows]
            print(f"  {s:20s} " + " / ".join(cells))
    enc = [json.loads(r["enc"]) for r in mine.values() if r.get("enc")]
    if enc:
        print(f"\nthe encoder: {len(enc)} runs, at most {max(e.get('time', 0) for e in enc):.2f} s; clauses written "
              f"{min(e['clauses'] for e in enc)} to {max(e['clauses'] for e in enc)}")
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
