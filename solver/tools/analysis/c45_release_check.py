#!/usr/bin/env python3
"""C45 (22 Nov): the release builds against the debug builds, same search?

    python3 -I tools/analysis/c45_release_check.py run [--jobs 6] [--max-load 4]
    python3 -I tools/analysis/c45_release_check.py report

The user, 22 Nov: "Yes, we should use release build from now on unless the debug mode is really necessary" (to the
question whether to switch timed runs to release builds and check that the search stays the same). Until then every
binary was built by the default target (`-D DEBUG`, asserts on; mtl/template.mk); `make r` builds `<exec>_release`
with `-D NDEBUG`. The question: does the release build give the same search as the debug build, in both configurations
of both solvers, and how much faster is it? Instances that both configurations solved in 5 to 60 s in earlier batches,
from the families we run: for MaxACDC three Max-Cut spin glasses of the MaxSAT Lib (HanLin), one Biq Mac Max-Cut
(rudy pm1s_100.9, converted) and one maxone instance; for WMaxACDC four mpe networks (one with one parent per node)
and two Biq Mac Ising tori (converted, C07). Each instance: debug and release, without switches (the baseline's code
path) and with MaxACDC's default switches; seed 1, 300 s; 6 at a time.

report: per instance and configuration, whether the two outputs agree line for line once the lines that depend on
time are left out (as tools/analysis/c44_amo_check.py) and three kinds of line that are not the search: the debug
build's own check of the model at the end ("c solution checked against the original DIMACS file ..."), the warning
that this check prints when it rereads the file ("c WARNING! DIMACS header mismatch ..."), and the statistics line
right after "c Solved by simplification" of a hardening solver that stops in simplification (its counters are set
only in initialization(), core/InitAndRecover.cc, so it prints whatever the memory holds; C44's check met the same
line). Each excluded line is counted. Then the conflicts of both, CPU time release / debug, and peak memory of both
builds; then the geometric mean of the CPU ratio per solver and configuration.
Rows go to results/c45_release_check.csv, outputs to results/raw/c45_release_check/out/<build>/<solver>-<config>/.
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
LABEL = "c45_release_check"
OUT_CSV = RES / f"{LABEL}.csv"
RAW = RES / "raw" / LABEL
BINARIES = {  # (solver, build) -> (source, checksum)
    ("maxacdc", "debug"): (D.SOLVER / "maxacdc" / "code" / "simp" / "maxacdc", "f34dd45b7d08"),
    ("maxacdc", "release"): (D.SOLVER / "maxacdc" / "code" / "simp" / "maxacdc_release", "4eca837ae693"),
    ("wmaxacdc", "debug"): (D.SOLVER / "wmaxacdc" / "code" / "simp" / "wmaxacdc", "4d83a77b704d"),
    ("wmaxacdc", "release"): (D.SOLVER / "wmaxacdc" / "code" / "simp" / "wmaxacdc_release", "de89587f3d97"),
}
DEFAULT = ["-acdc-encode", "-acdc-max-delay=5", "-acdc-budget=2", "-acdc-order-delay", "-acdc-order-degree=-1",
           "-acdc-gate-hard-only", "-acdc-nonstrict", "-acdc-nonstrict-budget=2"]
CONFIGS = {"base": [], "acdc": DEFAULT}
MSE = "data/mse"
MPE = f"{MSE}/mpe/maxsat_instances/master_set/weighted/mpe"
INSTANCES = {  # solver -> files relative to the repository
    "maxacdc": [
        f"{MSE}/maxcut/maxsat_instances/master_set/unweighted/maxcut/spinGlass/HanLin/spinglass5_2.pm3.wcnf",
        f"{MSE}/maxcut/maxsat_instances/master_set/unweighted/maxcut/spinGlass/HanLin/spinglass5_4.pm3.wcnf",
        f"{MSE}/maxcut/maxsat_instances/master_set/unweighted/maxcut/spinGlass/HanLin/spinglass5_8.pm3.wcnf",
        "data/converted/data/biqmac/all/mac/rudy/pm1s_100.9.wcnf",
        f"{MSE}/maxone/maxsat_instances/master_set/unweighted/maxone/structured/dp07s07.shuffled.cnf.wcnf",
    ],
    "wmaxacdc": [
        f"{MPE}/random-net-30-6_network-9.net.wcnf",
        f"{MPE}/random-net-40-5_network-6.net.wcnf",
        f"{MPE}/random-net-30-5_network-10.net.wcnf",
        f"{MPE}/random-net-180-1_network-3.net.wcnf",
        "data/converted/c07/ising/t2g20_7777.wcnf",
        "data/converted/c07/ising/t3g5_6666.wcnf",
    ],
}
SEED, LIMIT = 1, 300
JOBS = [(solver, f, cfg, build) for solver in INSTANCES for f in INSTANCES[solver] for cfg in CONFIGS
        for build in ("debug", "release")]
FIELDS = D.FIELDS + ["solver", "build", "file", "lb_trace", "enc"]
TIMED = re.compile(r"CPU time|/sec|sec\)|Memory|MB|Build Date|Git |time|Time")


def load():
    runs = {}
    if OUT_CSV.exists():
        for r in csv.DictReader(open(OUT_CSV)):
            runs[(r["solver"], r["file"], r["config"], r["build"])] = r
    return runs


def out_dir(solver, cfg, build):
    return RAW / "out" / build / f"{solver}-{cfg}"


def do_run(a):
    dst = {}
    for key, (src, sha) in BINARIES.items():
        d = RAW / f"{key[0]}_{key[1]}"
        d.parent.mkdir(parents=True, exist_ok=True)
        if not d.exists():
            shutil.copy2(src, d)
        if D.sha(d) != sha:
            sys.exit(f"{d} is {D.sha(d)}, not {sha}")
        dst[key] = d
    files = {f: D.sha(D.REPO / f) for fs in INSTANCES.values() for f in fs}
    D.check_label(RAW, dict(binaries={f"{k[0]}_{k[1]}": v[1] for k, v in BINARIES.items()}, limit=LIMIT, seed=SEED,
                            configs=CONFIGS, files=files))
    runs = load()
    jobs = [j for j in JOBS if j not in runs]
    print(f"{len(jobs)} runs, up to {a.jobs} at a time ({time.strftime('%Y-%m-%d %H:%M:%S')})", flush=True)
    P.wait_for_load(a.max_load)
    cm, t0 = D.commit(), time.time()

    def task(j):
        solver, f, cfg, build = j
        sub = out_dir(solver, cfg, build)
        sub.mkdir(parents=True, exist_ok=True)
        row = D.run_one(dst[(solver, build)], f, CONFIGS[cfg], SEED, LIMIT, sub)
        row.update(group=LABEL, family=solver, instance=Path(f).name, config=cfg, seed=SEED, limit=LIMIT,
                   binary_sha=BINARIES[(solver, build)][1], commit=cm, solver=solver, build=build, file=f)
        return row

    k = 0
    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        running, queue = {}, list(jobs)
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
                print(f"  {k}/{len(jobs)} {row['solver']:8s} {row['build']:7s} {row['config']:4s} {row['instance'][:40]:40s} "
                      f"{row['status']:8s} {float(row['user'] or 0):6.1f} s, best {row['best'] or '-'}, conflicts "
                      f"{row['conflicts']}, {int(row['rss'] or 0) / 2**20:.0f} MiB ({time.strftime('%H:%M:%S')})",
                      flush=True)
    print(f"ended {time.strftime('%Y-%m-%d %H:%M:%S')}, {time.time() - t0:.0f} s", flush=True)
    return 0


NOT_SEARCH = ("c solution checked against the original DIMACS file", "c WARNING! DIMACS header mismatch")


def kept(path, skipped=None):
    out, prev = [], ""
    for ln in open(path, errors="replace"):
        ln = ln.rstrip("\n")
        if TIMED.search(ln):
            continue
        kind = next((k for k in NOT_SEARCH if ln.startswith(k)), None)
        if kind is None and ln.startswith("c nbLK:") and prev == "c Solved by simplification":
            kind = "statistics after 'Solved by simplification'"
        prev = ln
        if kind is not None:
            if skipped is not None:
                skipped[kind] = skipped.get(kind, 0) + 1
            continue
        out.append(ln)
    return out


def gmean(xs):
    return math.exp(sum(math.log(x) for x in xs) / len(xs)) if xs else float("nan")


def do_report(a):
    runs = load()
    print("| solver | instance | configuration | outputs without time lines | conflicts | CPU s: debug / release "
          "| release / debug | peak MiB: debug / release |")
    print("|---|---|---|---|---:|---|---:|---|")
    ratios, same, total = {}, 0, 0
    skipped_debug, skipped_release = {}, {}
    for solver in INSTANCES:
        for f in INSTANCES[solver]:
            for cfg in CONFIGS:
                x, y = runs.get((solver, f, cfg, "debug")), runs.get((solver, f, cfg, "release"))
                if not (x and y):
                    continue
                name = f"{f.replace('/', '_')}.s{SEED}.out"
                lx = kept(out_dir(solver, cfg, "debug") / name, skipped_debug)
                ly = kept(out_dir(solver, cfg, "release") / name, skipped_release)
                total += 1
                if lx == ly:
                    same += 1
                    note = f"identical ({len(lx)} lines)"
                else:
                    i = next((i for i, (p, q) in enumerate(zip(lx, ly)) if p != q), min(len(lx), len(ly)))
                    note = (f"differ at kept line {i}: {lx[i] if i < len(lx) else '-'} / "
                            f"{ly[i] if i < len(ly) else '-'}")
                ux, uy = float(x["user"]), float(y["user"])
                q = uy / ux
                if x["status"] == "ok" and y["status"] == "ok":
                    ratios.setdefault((solver, cfg), []).append(q)
                cf = x["conflicts"] if x["conflicts"] == y["conflicts"] else f"{x['conflicts']} / {y['conflicts']}"
                print(f"| {solver} | {Path(f).name} | {cfg} | {note} | {cf} | {ux:.1f} / {uy:.1f} | {q:.3f} | "
                      f"{int(x['rss']) / 2**20:.0f} / {int(y['rss']) / 2**20:.0f} |")
    print(f"\nidentical outputs: {same} of {total}")
    print(f"lines left out, debug: {skipped_debug}; release: {skipped_release}")
    for (solver, cfg), v in sorted(ratios.items()):
        print(f"{solver} {cfg}: release / debug CPU time {gmean(v):.3f} (geometric mean of {len(v)}; "
              f"{min(v):.3f} to {max(v):.3f})")
    allv = [q for v in ratios.values() for q in v]
    print(f"all: {gmean(allv):.3f} over {len(allv)}")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    p = sub.add_parser("run")
    p.add_argument("--jobs", type=int, default=6)
    p.add_argument("--max-load", type=float, default=4.0)
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
