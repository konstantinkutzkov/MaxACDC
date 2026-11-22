#!/usr/bin/env python3
"""C35, discovery (21 Nov): the 5-minute screen of set-covering, MaxACDC against MaxCDCL.

    python3 -I tools/analysis/c35_discovery.py list
    python3 -I tools/analysis/c35_discovery.py run [--jobs 6] [--max-load 4]
    python3 -I tools/analysis/c35_discovery.py report

The user, 21 Nov: "Yes, run the set-covering screen", after the encoder check (tools/analysis/c35_enccheck.py,
notes/results.md): on the MaxSAT Lib's unweighted family set-covering the counting constraints are written on every
file, and no file is solved within 3 s; in the exact tracks, 22 of its 24 instances are open. The family's 55 files
(data/mse/set-covering/, fetched on 21 Nov; unpacked next to the .gz copies, since the model check reads text),
two configurations of MaxACDC's default binary 40a3860d429f:
  maxcdcl    without switches, which searches as MaxCDCL (C35's baseline)
  maxacdc    MaxACDC's default switches
Seed 1, 300 s of CPU, 6 at a time; MaxACDC flushes its o lines. The manifest freezes the binary and the files by their
checksums. The optima are mostly unknown, so where both configurations solve an instance, their optima must agree.
Rows go to results/c35_discovery.csv, outputs to results/raw/c35_discovery/out/<config>/ (not committed); runs
already in the file are not repeated, so the same command resumes a stopped batch.

The first plan of this screen (21 Nov; the user: "Yes, download the instances and run the screen"),
generalized-ising-model with WMaxACDC and ramsey-numbers with MaxACDC, was not started: the constraints write no
clause on either family (notes/results.md, the discovery screen's check before its start).

report, per folder of the family (OR-Library's scp, scpnr, and the crafted scpcyc and scpclr): the instances each
configuration solves; the optima's agreement; where both solve and MaxCDCL needs at least 1 s, MaxACDC's CPU time over
MaxCDCL's (geometric mean); where neither solves, which has the lower best cost and the higher lower bound; then
every instance with both configurations' outcomes.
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

RES = D.RES
LABEL = "c35_discovery"
OUT_CSV = RES / f"{LABEL}.csv"
RAW = RES / "raw" / LABEL
LIMIT, SEED = 300, 1
DEFAULT = ["-acdc-encode", "-acdc-max-delay=5", "-acdc-budget=2", "-acdc-order-delay", "-acdc-order-degree=-1",
           "-acdc-gate-hard-only", "-acdc-nonstrict", "-acdc-nonstrict-budget=2"]
BINARIES = {  # name -> (source, checksum)
    "maxacdc": (RES / "raw" / "c35_hour" / "maxacdc", "40a3860d429f"),
}
SETS = {  # set -> (folder relative to the repository, {config: (binary, flags)})
    "set-covering": ("data/mse/set-covering/maxsat_instances/master_set/unweighted/set-covering",
                     {"maxcdcl": ("maxacdc", []), "maxacdc": ("maxacdc", DEFAULT)}),
}
FIELDS = D.FIELDS + ["set", "file", "enc"]


def instances(setname):
    folder = D.REPO / SETS[setname][0]
    return sorted(str(p.relative_to(D.REPO)) for p in folder.rglob("*.wcnf"))


def name_of(f):
    return Path(f).name[:-len(".wcnf")]


def load():
    runs = {}
    if OUT_CSV.exists():
        for r in csv.DictReader(open(OUT_CSV)):
            runs[(r["config"], r["file"])] = r
    return runs


def jobs(runs):
    out = []
    for setname, (_, configs) in SETS.items():
        files = sorted(instances(setname), key=lambda f: -(D.REPO / f).stat().st_size)
        out += [(setname, cfg, f) for f in files for cfg in configs if (cfg, f) not in runs]
    return out


def do_list(a):
    for s in SETS:
        print(f"{s}: {len(instances(s))} instances x {len(SETS[s][1])} configurations")
    print(f"{len(jobs(load()))} runs to do")
    return 0


def do_run(a):
    (RAW / "out").mkdir(parents=True, exist_ok=True)
    frozen = {}
    for name, (src, want) in BINARIES.items():
        dst = RAW / name
        if not dst.exists():
            shutil.copy2(src, dst)
        if D.sha(dst) != want:
            sys.exit(f"{dst} is {D.sha(dst)}, not {want}")
        frozen[name] = dst
    files = {f: D.sha(D.REPO / f) for s in SETS for f in instances(s)}
    D.check_label(RAW, dict(binaries={n: b[1] for n, b in BINARIES.items()}, limit=LIMIT, seed=SEED,
                            sets={s: {c: [b, fl] for c, (b, fl) in v[1].items()} for s, v in SETS.items()},
                            files=files))
    todo = jobs(load())
    print(f"{len(todo)} runs, up to {a.jobs} at a time", flush=True)
    P.wait_for_load(a.max_load)
    cm, t0 = D.commit(), time.time()

    def task(j):
        setname, cfg, f = j
        binary, flags = SETS[setname][1][cfg]
        sub = RAW / "out" / cfg
        sub.mkdir(parents=True, exist_ok=True)
        row = D.run_one(frozen[binary], f, flags, SEED, LIMIT, sub)
        row.update(group=LABEL, family=Path(f).parent.name, instance=name_of(f), config=cfg, seed=SEED,
                   limit=LIMIT, binary_sha=BINARIES[binary][1], commit=cm, set=setname, file=f)
        return row

    k = 0
    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        running, queue = {}, list(todo)
        while queue or running:
            while queue and len(running) < a.jobs:
                j = queue.pop(0)
                running[ex.submit(task, j)] = j
            done, _ = wait(running, return_when=FIRST_COMPLETED)
            for fut in done:
                running.pop(fut)
                row = fut.result()
                k += 1
                D.append(OUT_CSV, [row], FIELDS)
                print(f"  {k}/{len(todo)} {row['config']:8s} {row['instance']:20s} {row['status']:8s} "
                      f"{float(row['user'] or 0):6.1f} s, best {row['best'] or '-'}, lb {row['lb'] or '-'}, "
                      f"{time.time() - t0:.0f} s in all", flush=True)
    print(f"ended {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    return 0


def gmean(xs):
    return math.exp(sum(math.log(x) for x in xs) / len(xs)) if xs else float("nan")


def num(x):
    try:
        return int(x)
    except (TypeError, ValueError):
        return None


def do_report(a):
    runs = load()
    for setname, (_, configs) in SETS.items():
        base, ours = list(configs)
        allpairs = [(f, runs.get((base, f)), runs.get((ours, f))) for f in instances(setname)]
        allpairs = [(f, x, y) for f, x, y in allpairs if x and y]
        folders = sorted({Path(f).parent.name for f, _, _ in allpairs})
        for folder in folders + ["all"]:
            pairs = [(f, x, y) for f, x, y in allpairs if folder == "all" or Path(f).parent.name == folder]
            sx = {f for f, x, y in pairs if x["status"] == "ok"}
            sy = {f for f, x, y in pairs if y["status"] == "ok"}
            disagree = [f for f, x, y in pairs if f in sx & sy and x["best"] != y["best"]]
            both = [(x, y) for f, x, y in pairs if f in sx & sy and float(x["user"]) >= 1.0]
            ratio = gmean([max(float(y["user"]), 1e-9) / float(x["user"]) for x, y in both])
            neither = [(x, y) for f, x, y in pairs if f not in sx | sy]

            def cmp(key, lower):
                vals = [(num(x[key]), num(y[key])) for x, y in neither]
                vals = [(p, q) for p, q in vals if p is not None and q is not None]
                better = sum(1 for p, q in vals if (q < p if lower else q > p))
                worse = sum(1 for p, q in vals if (q > p if lower else q < p))
                return better, worse, len(vals) - better - worse

            print(f"\n{setname} / {folder} ({len(pairs)} instances): solved {base} {len(sx)}, {ours} {len(sy)}; "
                  f"only {base} {len(sx - sy)}, only {ours} {len(sy - sx)}; optima disagree {len(disagree)}")
            if both:
                print(f"  both solve, {base} at least 1 s: {len(both)}, CPU {ours} / {base} {ratio:.2f}")
            if neither:
                b, w, e = cmp("best", True)
                print(f"  neither solves ({len(neither)}): {ours}'s best cost lower {b}, higher {w}, equal {e}")
                b, w, e = cmp("lb", False)
                print(f"  neither solves: {ours}'s lower bound higher {b}, lower {w}, equal {e}")
        print(f"\nper instance ({base} / {ours}): CPU s if solved, else best cost and lower bound")
        for f, x, y in allpairs:
            cell = lambda r: (f"{float(r['user']):.1f} s" if r["status"] == "ok"  # noqa: E731
                              else f"best {r['best'] or '-'} lb {r['lb'] or '-'}")
            print(f"  {Path(f).parent.name:7s} {name_of(f):20s} {cell(x):>24s}  {cell(y):>24s}")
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
