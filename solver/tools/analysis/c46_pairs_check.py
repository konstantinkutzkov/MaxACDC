#!/usr/bin/env python3
"""C46, step 2 (22 Nov): WMaxACDC's hybrid pair sets, checked: how much memory they save, and which searches change.

    python3 -I tools/analysis/c46_pairs_check.py run [--jobs 6] [--max-load 4]
    python3 -I tools/analysis/c46_pairs_check.py report

The user, 22 Nov: "OK, implement the hybrid with lists sorted by id and let's see if the memory usage drops enough".
With -acdc-encode, findAMOs keeps each soft literal's partners as an array of positions while that takes no more bytes
than a bitmap over all positions, and as the bitmap from then on; the grouping reads each set in the order of the
positions (PLAN.md, C46). The release binaries before (dd94a748f925, C46 step 1) and after (173424e9c77b).

memory: 20 s each, the baseline (the new binary without switches) and the default switches before and after, on the
seven dense mpe networks of C43 and C44 (where the lists reached 90 million entries), three Ising chains, two tori, and
the qcp and drmx-atmostk files of C46's memory check.
search: the default switches before and after, 300 s, on instances that both solve: four mpe networks (as C45's
check), two tori and two chains of 100 spins of the Ising set, the qcp and drmx-atmostk files, and four small mpe files
that got a PB constraint in C35's encoder check (where the groups enter the search). And the baseline before and after
on two of them (its code path must not change).

report: memory per instance (peak MiB of the baseline, before, after; the ratios to the baseline); search per instance
(the outputs without the lines that depend on time, the new `c amo sets` line and the statistics line after "Solved by
simplification": identical or the first difference; conflicts; the groups, `c amos`; CPU time before and after).
Rows go to results/c46_pairs_check.csv, outputs to results/raw/c46s2/out/<group>/<run>/.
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
LABEL = "c46_pairs_check"
OUT_CSV = RES / f"{LABEL}.csv"
RAW = RES / "raw" / "c46s2"
SCRATCH = Path("/private/tmp/claude-501/-Users-konstantin-kutzkov-Desktop/d58b9551-3073-4746-9302-3291e9ec83bb/"
               "scratchpad/c46s2_pre")
BINARIES = {  # tag -> (source, checksum)
    "pre": (SCRATCH / "wmaxacdc_release_dd94a748f925", "dd94a748f925"),
    "new": (D.SOLVER / "wmaxacdc" / "code" / "simp" / "wmaxacdc_release", "173424e9c77b"),
}
DEFAULT = ["-acdc-encode", "-acdc-max-delay=5", "-acdc-budget=2", "-acdc-order-delay", "-acdc-order-degree=-1",
           "-acdc-gate-hard-only", "-acdc-nonstrict", "-acdc-nonstrict-budget=2"]
RUNS = {  # run -> (binary tag, flags)
    "base": ("new", []),
    "base-pre": ("pre", []),
    "pre": ("pre", DEFAULT),
    "new": ("new", DEFAULT),
}
MPE = "data/mse/mpe/maxsat_instances/master_set/weighted/mpe"
ISING = "data/converted/c07/ising"
QCP = "data/mse/qcp/maxsat_instances/master_set/weighted/qcp"
DRMX = "data/mse/drmx-atmostk_wt/maxsat_instances/master_set/weighted/drmx-atmostk"
SMALL = [f"{QCP}/file_qc_wcnf_N10_H60_4.wcnf.gz", f"{QCP}/file_qc_wcnf_N10_H60_0.wcnf.gz",
         f"{DRMX}/drmx-am32-outof-70-esortn-w.wcnf.gz", f"{DRMX}/drmx-am32-outof-70-ecardn-w.wcnf.gz"]
MEMORY = ([f"{MPE}/random-net-50-5_network-{k}.net.wcnf" for k in (1, 2, 3, 5, 6, 8)]
          + [f"{MPE}/random-net-40-5_network-7.net.wcnf"]
          + [f"{ISING}/{n}.wcnf" for n in ("ising2.5-300_6666", "ising2.5-150_5555", "ising3.0-100_7777",
                                           "t2g20_7777", "t3g6_5555")]
          + SMALL)
SEARCH = ([f"{MPE}/random-net-{n}.net.wcnf" for n in ("30-6_network-9", "40-5_network-6", "30-5_network-10",
                                                       "180-1_network-3")]
          + [f"{ISING}/{n}.wcnf" for n in ("t2g20_7777", "t3g5_6666", "ising3.0-100_7777", "ising2.5-100_6666")]
          + SMALL
          + [f"{MPE}/random-net-{n}.net.wcnf.gz" for n in ("20-5_network-8", "20-6_network-2", "20-6_network-6",
                                                          "40-3_network-8")])
BASE_SEARCH = [f"{MPE}/random-net-30-5_network-10.net.wcnf", f"{ISING}/t3g5_6666.wcnf"]
LIMITS = {"memory": 20, "search": 300}
SEED = 1
JOBS = ([("search", f, run) for f in SEARCH for run in ("pre", "new")]
        + [("search", f, run) for f in BASE_SEARCH for run in ("base-pre", "base")]
        + [("memory", f, run) for f in MEMORY for run in ("base", "pre", "new")])
FIELDS = D.FIELDS + ["kind", "run", "file", "lb_trace", "enc"]
TIMED = re.compile(r"CPU time|/sec|sec\)|Memory|MB|Build Date|Git |time|Time")


def load():
    runs = {}
    if OUT_CSV.exists():
        for r in csv.DictReader(open(OUT_CSV)):
            runs[(r["kind"], r["file"], r["run"])] = r
    return runs


def out_dir(kind, run):
    return RAW / "out" / kind / run


def do_run(a):
    dst = {}
    for tag, (src, sha) in BINARIES.items():
        d = RAW / f"wmaxacdc_release_{tag}"
        d.parent.mkdir(parents=True, exist_ok=True)
        if not d.exists():
            shutil.copy2(src, d)
        if D.sha(d) != sha:
            sys.exit(f"{d} is {D.sha(d)}, not {sha}")
        dst[tag] = d
    files = {f: D.sha(D.REPO / f) for f in sorted(set(MEMORY + SEARCH))}
    D.check_label(RAW, dict(binaries={t: b[1] for t, b in BINARIES.items()}, limits=LIMITS, seed=SEED,
                            runs={r: [t, fl] for r, (t, fl) in RUNS.items()}, files=files))
    runs = load()
    jobs = [j for j in JOBS if j not in runs]
    print(f"{len(jobs)} runs, up to {a.jobs} at a time ({time.strftime('%Y-%m-%d %H:%M:%S')})", flush=True)
    P.wait_for_load(a.max_load)
    cm, t0 = D.commit(), time.time()

    def task(j):
        kind, f, run = j
        tag, flags = RUNS[run]
        sub = out_dir(kind, run)
        sub.mkdir(parents=True, exist_ok=True)
        row = D.run_one(dst[tag], f, flags, SEED, LIMITS[kind], sub)
        row.update(group=LABEL, family=kind, instance=Path(f).name, config=run, seed=SEED, limit=LIMITS[kind],
                   binary_sha=BINARIES[tag][1], commit=cm, kind=kind, run=run, file=f)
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
                print(f"  {k}/{len(jobs)} {row['kind']:6s} {row['run']:8s} {row['instance'][:40]:40s} {row['status']:8s} "
                      f"{float(row['user'] or 0):6.1f} s, conflicts {row['conflicts']}, "
                      f"{int(row['rss'] or 0) / 2**20:.0f} MiB ({time.strftime('%H:%M:%S')})", flush=True)
    print(f"ended {time.strftime('%Y-%m-%d %H:%M:%S')}, {time.time() - t0:.0f} s", flush=True)
    return 0


def kept(path):
    out, prev = [], ""
    for ln in open(path, errors="replace"):
        ln = ln.rstrip("\n")
        skip = TIMED.search(ln) or ln.startswith("c amo sets:") or (
            ln.startswith("c nbLK:") and prev == "c Solved by simplification")
        prev = ln
        if not skip:
            out.append(ln)
    return out


def grab(path, pat):
    m = re.findall(pat, open(path, errors="replace").read(), re.M)
    return m[-1] if m else "-"


def do_report(a):
    runs = load()
    mib = lambda r: int(r["rss"]) / 2**20  # noqa: E731
    print("memory (release, 20 s, peak MiB):")
    print("| instance | baseline | before | after | before / baseline | after / baseline | pair sets after |")
    print("|---|---:|---:|---:|---:|---:|---|")
    for f in MEMORY:
        b, x, y = (runs.get(("memory", f, r)) for r in ("base", "pre", "new"))
        if not (b and x and y):
            continue
        name = D.raw_name(f, SEED)
        sets = grab(out_dir("memory", "new") / name, r"^c amo sets: (.*)$")
        print(f"| {Path(f).name} | {mib(b):.0f} | {mib(x):.0f} | {mib(y):.0f} | {mib(x) / mib(b):.2f} | "
              f"{mib(y) / mib(b):.2f} | {sets} |")
    print("\nsearch (release, 300 s):")
    print("| instance | runs | outputs | conflicts | groups (c amos) | CPU s | peak MiB |")
    print("|---|---|---|---|---|---|---|")
    pairs = [(f, "pre", "new") for f in SEARCH] + [(f, "base-pre", "base") for f in BASE_SEARCH]
    same = 0
    for f, r1, r2 in pairs:
        x, y = runs.get(("search", f, r1)), runs.get(("search", f, r2))
        if not (x and y):
            continue
        name = D.raw_name(f, SEED)
        p1, p2 = out_dir("search", r1) / name, out_dir("search", r2) / name
        lx, ly = kept(p1), kept(p2)
        if lx == ly:
            note = f"identical ({len(lx)} lines)"
            same += 1
        else:
            i = next((i for i, (u, v) in enumerate(zip(lx, ly)) if u != v), min(len(lx), len(ly)))
            note = f"differ at kept line {i}: {(lx[i] if i < len(lx) else '-')[:90]} / {(ly[i] if i < len(ly) else '-')[:90]}"
        pat = r"^c amos (\d+)"
        am = f"{grab(p1, pat)} / {grab(p2, pat)}"
        cf = x["conflicts"] if x["conflicts"] == y["conflicts"] else f"{x['conflicts']} / {y['conflicts']}"
        print(f"| {Path(f).name} | {r1} / {r2} | {note} | {cf} ({x['status']} / {y['status']}) | {am} | "
              f"{float(x['user']):.1f} / {float(y['user']):.1f} | {mib(x):.0f} / {mib(y):.0f} |")
    print(f"\nidentical outputs: {same} of {len(pairs)}")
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
